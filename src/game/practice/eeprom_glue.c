#include "config.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM

/* eeprom_glue.c
 *
 * Replacement copies of the libultra osEeprom* functions carrying the
 * 16-kbit EEPROM support (the settings block lives at byte 512+, beyond a
 * 4k part). The lib/src originals are the verbatim n64decomp/master code
 * again (including the original 2.0D SI-semaphore leak); the patch pipeline
 * redirects each entry here (tools/practice_hooks.py, kind="j").
 *
 * Practice deltas vs vanilla (1:1 the former in-source hooks):
 *   - osEepromProbe: report EEPROM_TYPE_16K for 16k parts (2.0H backport),
 *   - osEepromRead/Write: drop the 4k block bound (16k = 256 blocks, the u8
 *     address can't exceed 255) + RELEASE the SI access on the error path
 *     (the vanilla leak deadlocked the whole SI bus),
 *   - osEepromLongRead/LongWrite: drop the 4k bound (address > 0x40).
 *
 * ⚠ NEVER revert these to 4k-only (memory: sc64_save_type) — the cart runs
 *   with --save-type eeprom16k and the settings persistence needs it.
 */

#include <ultra64.h>
#include "macros.h"
#include "lib/src/libultra_internal.h"
#include "lib/src/controller.h"

/* lib-internal symbols (all non-static; controller.h has the timer queue) */
extern s32 __osEepStatus(OSMesgQueue *mq, OSContStatus *data);
extern void __osPackEepReadData(u8 address);
extern void __osPackEepWriteData(u8 address, u8 *buffer);

/* osEepromProbe replacement: detect 16k parts. */
s32 practice_osEepromProbe(OSMesgQueue *mq) {
    s32 ret = 0;
    OSContStatus status;

    __osSiGetAccess();
    ret = __osEepStatus(mq, &status);
    /* practice: 16k support (backport of the libultra 2.0H behaviour) */
    if (ret == 0 && (status.type & CONT_EEPROM) != 0) {
        ret = (status.type & CONT_EEP16K) ? EEPROM_TYPE_16K : EEPROM_TYPE_4K;
    } else {
        ret = 0;
    }
    __osSiRelAccess();
    return ret;
}

/* osEepromRead replacement: no 4k bound + SI release on the error path. */
s32 practice_osEepromRead(OSMesgQueue *mq, u8 address, u8 *buffer) {
    s32 ret = 0;
    s32 i = 0;
    u8 *ptr = (u8 *) &__osEepPifRam.ramarray;
    OSContStatus sdata;
    __OSContEepromFormat eepromformat;

    /* practice: no static block bound — a 16k part has 256 blocks (address is
       u8, so it can't exceed 255 anyway); 4k callers never pass > 63 */

    __osSiGetAccess();
    ret = __osEepStatus(mq, &sdata);
    /* practice: accept 16k parts (type 0xC000) — and RELEASE the SI access on
       the error path (the 2.0D leak here deadlocked the whole SI bus) */
    if (ret != 0 || (sdata.type & CONT_EEPROM) == 0) {
        __osSiRelAccess();
        return CONT_NO_RESPONSE_ERROR;
    }

    while (sdata.status & CONT_EEPROM_BUSY) {
        __osEepStatus(mq, &sdata);
    }
    __osPackEepReadData(address);

    ret = __osSiRawStartDma(OS_WRITE, &__osEepPifRam);
    osRecvMesg(mq, NULL, OS_MESG_BLOCK);

    for (i = 0; i < ARRAY_COUNT(__osEepPifRam.ramarray) + 1; i++) {
        __osEepPifRam.ramarray[i] = CONT_CMD_NOP;
    }
    __osEepPifRam.pifstatus = 0;

    ret = __osSiRawStartDma(OS_READ, &__osEepPifRam);
    __osContLastCmd = CONT_CMD_READ_EEPROM;
    osRecvMesg(mq, NULL, OS_MESG_BLOCK);

    for (i = 0; i < 4; i++) {
        ptr++;
    }

    eepromformat = *(__OSContEepromFormat *) ptr;
    ret = CHNL_ERR(eepromformat);

    if (ret == 0) {
        for (i = 0; i < 8; i++) {
            *buffer++ = eepromformat.data[i];
        }
    }

    __osSiRelAccess();
    return ret;
}

/* osEepromWrite replacement: no 4k bound + SI release on the error path. */
s32 practice_osEepromWrite(OSMesgQueue *mq, u8 address, u8 *buffer) {
    s32 ret = 0;
    s32 i;
    u8 *ptr = (u8 *) &__osEepPifRam.ramarray;
    __OSContEepromFormat eepromformat;
    OSContStatus sdata;

    /* practice: no static block bound (16k = 256 blocks, address is u8) */

    __osSiGetAccess();
    ret = __osEepStatus(mq, &sdata);
    /* practice: accept 16k parts + release the SI access on error (leak fix) */
    if (ret != 0 || (sdata.type & CONT_EEPROM) == 0) {
        __osSiRelAccess();
        return CONT_NO_RESPONSE_ERROR;
    }

    while (sdata.status & CONT_EEPROM_BUSY) {
        __osEepStatus(mq, &sdata);
    }

    __osPackEepWriteData(address, buffer);

    ret = __osSiRawStartDma(OS_WRITE, &__osEepPifRam);
    osRecvMesg(mq, NULL, OS_MESG_BLOCK);

    for (i = 0; i < ARRAY_COUNT(__osEepPifRam.ramarray) + 1; i++) {
        __osEepPifRam.ramarray[i] = CONT_CMD_NOP;
    }

    __osEepPifRam.pifstatus = 0;
    ret = __osSiRawStartDma(OS_READ, &__osEepPifRam);
    __osContLastCmd = CONT_CMD_WRITE_EEPROM;
    osRecvMesg(mq, NULL, OS_MESG_BLOCK);

    for (i = 0; i < 4; i++) {
        ptr++;
    }

    eepromformat = *(__OSContEepromFormat *) ptr;
    ret = CHNL_ERR(eepromformat);
    __osSiRelAccess();
    return ret;
}

/* osEepromLongRead replacement: 16k parts have 256 blocks (address is u8,
   max 255) — the 4k bound is dropped, everything else is vanilla. */
s32 practice_osEepromLongRead(OSMesgQueue *mq, u8 address, u8 *buffer, s32 nbytes) {
    s32 status = 0;

    while (nbytes > 0) {
        status = osEepromRead(mq, address, buffer);
        if (status != 0) {
            return status;
        }

        nbytes -= EEPROM_BLOCK_SIZE;
        address++;
        buffer += EEPROM_BLOCK_SIZE;
        osSetTimer(&__osEepromTimer, 12000 * osClockRate / 1000000, 0, &__osEepromTimerQ, __osEepromTimerMsg);
        osRecvMesg(&__osEepromTimerQ, NULL, OS_MESG_BLOCK);
    }

    return status;
}

/* osEepromLongWrite replacement: same 4k-bound drop as LongRead. */
s32 practice_osEepromLongWrite(OSMesgQueue *mq, u8 address, u8 *buffer, int nbytes) {
    s32 result = 0;

    while (nbytes > 0) {
        result = osEepromWrite(mq, address, buffer);
        if (result != 0) {
            return result;
        }

        nbytes -= EEPROM_BLOCK_SIZE;
        address++;
        buffer += EEPROM_BLOCK_SIZE;
        osSetTimer(&__osEepromTimer, 12000 * osClockRate / 1000000, 0, &__osEepromTimerQ, __osEepromTimerMsg);
        osRecvMesg(&__osEepromTimerQ, NULL, OS_MESG_BLOCK);
    }

    return result;
}

#endif /* PRACTICE_ROM */
