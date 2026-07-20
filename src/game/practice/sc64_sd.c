#include <ultra64.h>                       /* OSIntMask, osSetIntMask, OS_IM_NONE */
#include "config.h"
/* VANILLA-PURE translation-unit gate. */
#if PRACTICE_ROM
#if PRACTICE_ENABLE_GHOSTS

#include "sc64_sd.h"
#include "../../../include/macros.h"        /* ALIGNED8 */

/* ---------------------------------------------------------------------------
   SC64 SD-card sector I/O.

   Protocol verified against the official SummerCart64 firmware
   (sw/bootloader/src/sc64.c, github.com/Polprzewodnikowy/SummerCart64):

     Registers (PI cart space, phys 0x1FFF_0000 -> KSEG1 uncached 0xBFFF_0000):
        +0x00  SCR   status/command : write cmd id (low byte), poll bit31 BUSY,
                                      bit30 = command ERROR
        +0x04  DATA0 argument / result 0
        +0x08  DATA1 argument / result 1
        +0x10  KEY   lock/unlock

     Data buffer (phys 0x1FFE_0000 -> KSEG1 0xBFFE_0000), 8 KiB = 16 sectors.

     Commands (1-byte ids):
        'i' SD_CARD_OP   arg0=0, arg1=op (1=INIT)
        'I' SD_SECTOR_SET arg0=start LBA
        's' SD_READ      arg0=cart dest address, arg1=sector count
        'S' SD_WRITE     arg0=cart src address,  arg1=sector count

   The SD DMA target/source is a CART address, so we stage through the 8 KiB
   buffer and copy buffer<->RDRAM by hand (PI word access, like sc64_debug.c).
   All register access is PI-idle-gated + IRQ-masked per word. The busy poll
   re-enables IRQs between reads (an SD op can take milliseconds) and is
   timeout-bounded so a missing SC64 / emulator never hangs.
   --------------------------------------------------------------------------- */

#define SC64_REG_BASE   0xBFFF0000u
#define SC64_BUF_BASE   0xBFFE0000u
#define SC64_BUF_SECTORS 16          /* 8 KiB / 512                            */

#define SCR_OFF   0x00u
#define DATA0_OFF 0x04u
#define DATA1_OFF 0x08u
#define KEY_OFF   0x10u

#define SCR_BUSY  0x80000000u
#define SCR_ERROR 0x40000000u

#define KEY_RESET    0x00000000u
#define KEY_UNLOCK_1 0x5F554E4Cu
#define KEY_UNLOCK_2 0x4F434B5Fu
#define KEY_LOCK     0xFFFFFFFFu

#define CMD_SD_OP    0x69u   /* 'i' */
#define CMD_SD_SECT  0x49u   /* 'I' */
#define CMD_SD_READ  0x73u   /* 's' */
#define CMD_SD_WRITE 0x53u   /* 'S' */

#define SD_OP_INIT       1u
#define SD_OP_GET_STATUS 2u
#define SD_STATUS_INITIALIZED 0x02u   /* SD_CARD_STATUS_INITIALIZED = bit1 */

#define SD_BUF_PHYS  0x1FFE0000u   /* buffer address as the SC64 sees it (cart) */

#define PI_STATUS_REG  (*(volatile u32 *) 0xA4600010u)
#define PI_STATUS_BUSY 0x03u

#define SD_POLL_TIMEOUT 2000000     /* generous; SD ops finish well within this */

static void pi_wait(void) {
    while (PI_STATUS_REG & PI_STATUS_BUSY) {
    }
}

static void sc64_w(u32 off, u32 val) {
    OSIntMask saved = osSetIntMask(OS_IM_NONE);
    pi_wait();
    *(volatile u32 *) (SC64_REG_BASE + off) = val;
    pi_wait();
    osSetIntMask(saved);
}

static u32 sc64_r(u32 off) {
    OSIntMask saved;
    u32 val;
    saved = osSetIntMask(OS_IM_NONE);
    pi_wait();
    val = *(volatile u32 *) (SC64_REG_BASE + off);
    osSetIntMask(saved);
    return val;
}

static u32 sc64_buf_r(u32 off) {
    OSIntMask saved;
    u32 val;
    saved = osSetIntMask(OS_IM_NONE);
    pi_wait();
    val = *(volatile u32 *) (SC64_BUF_BASE + off);
    osSetIntMask(saved);
    return val;
}

static void sc64_buf_w(u32 off, u32 val) {
    OSIntMask saved = osSetIntMask(OS_IM_NONE);
    pi_wait();
    *(volatile u32 *) (SC64_BUF_BASE + off) = val;
    pi_wait();
    osSetIntMask(saved);
}

void sc64_sd_unlock(void) {
    sc64_w(KEY_OFF, KEY_RESET);
    sc64_w(KEY_OFF, KEY_UNLOCK_1);
    sc64_w(KEY_OFF, KEY_UNLOCK_2);
}

void sc64_sd_lock(void) {
    sc64_w(KEY_OFF, KEY_RESET);
    sc64_w(KEY_OFF, KEY_LOCK);
}

/* Run one command. Returns 0 on success, or SC64_SD_ERR_TIMEOUT / the SC64
   error code (>0) on failure. rsp0/rsp1 may be NULL. */
static s32 sc64_cmd(u8 id, u32 a0, u32 a1, u32 *rsp0, u32 *rsp1) {
    u32 sr;
    s32 timeout = SD_POLL_TIMEOUT;

    sc64_w(DATA0_OFF, a0);
    sc64_w(DATA1_OFF, a1);
    sc64_w(SCR_OFF, (u32) id);

    do {
        sr = sc64_r(SCR_OFF);
        if (--timeout <= 0) {
            return SC64_SD_ERR_TIMEOUT;
        }
    } while (sr & SCR_BUSY);

    if (sr & SCR_ERROR) {
        return (s32) (sc64_r(DATA0_OFF) & 0xFFFF) + SC64_SD_ERR_BASE;
    }
    if (rsp0) *rsp0 = sc64_r(DATA0_OFF);
    if (rsp1) *rsp1 = sc64_r(DATA1_OFF);
    return SC64_SD_OK;
}

s32 sc64_sd_init(void) {
    s32 timeout = 256;
    u32 st = 0;
    s32 err;
    sc64_sd_unlock();
    err = sc64_cmd(CMD_SD_OP, 0u, SD_OP_INIT, NULL, NULL);
    if (err != SC64_SD_OK) return err;
    /* SD_CARD_OP_INIT returning OK does NOT guarantee the card is ready for sector
       reads (per the official SC64 firmware: callers must check the status). When the
       SC64 SD-menu launched us it pre-initialized the card, but a USB-loader boot
       (sc64deployer upload) does NOT — so without this the first read fails NOREAD.
       Poll GET_STATUS until the card reports INITIALIZED (bounded). */
    while (--timeout > 0) {
        err = sc64_cmd(CMD_SD_OP, 0u, SD_OP_GET_STATUS, &st, NULL);
        if (err != SC64_SD_OK) return err;
        if (st & SD_STATUS_INITIALIZED) return SC64_SD_OK;
    }
    return SC64_SD_OK;   /* fall through; a still-failing read returns the real error */
}

/* Read `count` sectors starting at `lba` into RDRAM `dst`. */
s32 sc64_sd_read(u32 lba, u32 count, void *dst) {
    u8 *d = (u8 *) dst;
    while (count > 0) {
        u32 chunk = (count > SC64_BUF_SECTORS) ? SC64_BUF_SECTORS : count;
        u32 bytes = chunk * 512u;
        u32 i;
        s32 err;

        err = sc64_cmd(CMD_SD_SECT, lba, 0u, NULL, NULL);
        if (err != SC64_SD_OK) return err;
        err = sc64_cmd(CMD_SD_READ, SD_BUF_PHYS, chunk, NULL, NULL);
        if (err != SC64_SD_OK) return err;

        /* copy the staged sectors out of the cart buffer (word by word) */
        for (i = 0; i < bytes; i += 4) {
            u32 w = sc64_buf_r(i);
            d[i + 0] = (u8) (w >> 24);
            d[i + 1] = (u8) (w >> 16);
            d[i + 2] = (u8) (w >> 8);
            d[i + 3] = (u8) w;
        }

        d     += bytes;
        lba   += chunk;
        count -= chunk;
    }
    return SC64_SD_OK;
}

/* Write `count` sectors from RDRAM `src` to the card starting at `lba`. */
s32 sc64_sd_write(u32 lba, u32 count, const void *src) {
    const u8 *s = (const u8 *) src;
    while (count > 0) {
        u32 chunk = (count > SC64_BUF_SECTORS) ? SC64_BUF_SECTORS : count;
        u32 bytes = chunk * 512u;
        u32 i;
        s32 err;

        /* stage into the cart buffer first */
        for (i = 0; i < bytes; i += 4) {
            u32 w = ((u32) s[i + 0] << 24) | ((u32) s[i + 1] << 16)
                  | ((u32) s[i + 2] << 8) | (u32) s[i + 3];
            sc64_buf_w(i, w);
        }

        err = sc64_cmd(CMD_SD_SECT, lba, 0u, NULL, NULL);
        if (err != SC64_SD_OK) return err;
        err = sc64_cmd(CMD_SD_WRITE, SD_BUF_PHYS, chunk, NULL, NULL);
        if (err != SC64_SD_OK) return err;

        s     += bytes;
        lba   += chunk;
        count -= chunk;
    }
    return SC64_SD_OK;
}

/* ---------------------------------------------------------------------------
   Safe read-only self-test: init the card, read the boot sector (LBA 0) and
   check the 0x55AA signature. NO writes — proves the SC64 SD stack works
   before any file write can touch the card. Returns SC64_SD_TEST_*.
   --------------------------------------------------------------------------- */
ALIGNED8 static u8 sSdTestSector[512];

s32 sc64_sd_selftest(void) {
    s32 err = sc64_sd_init();
    if (err != SC64_SD_OK) return SC64_SD_TEST_INIT_FAIL;
    err = sc64_sd_read(0u, 1u, sSdTestSector);
    if (err != SC64_SD_OK) return SC64_SD_TEST_READ_FAIL;
    if (sSdTestSector[510] != 0x55 || sSdTestSector[511] != 0xAA) {
        return SC64_SD_TEST_NO_SIG;
    }
    return SC64_SD_TEST_OK;
}

#endif /* PRACTICE_ENABLE_GHOSTS */
#endif /* PRACTICE_ROM */
