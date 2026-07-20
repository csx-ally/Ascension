#include <ultra64.h>
#include "config.h"
/* VANILLA-PURE translation-unit gate (same as sc64_sd.c). */
#if PRACTICE_ROM
#if PRACTICE_ENABLE_GHOSTS

#include "sc64_usb.h"
#include "sc64_sd.h"   /* sc64_sd_unlock() — the SCR command interface needs the cart unlocked */

/* Registers + buffer. USB DMA commands take the PHYSICAL cart address of the 8 KiB
   data buffer (0x1FFE0000); the controller's cfg_translate_address() masks it with
   0x1FFFFFFF and maps that BRAM range to its internal 0x05000000 itself — so we
   pass 0x1FFE0000, NOT the internal address. (cfg.c also errors a length-0 DMA, so
   never call a USB command with len==0.) Confirmed against sw/controller/src/cfg.c. */
#define SC64_REG_BASE  0xBFFF0000u
#define SC64_BUF_BASE  0xBFFE0000u   /* N64 cart alias — staging copy in/out         */
#define USB_BUF_PHYS   0x1FFE0000u   /* physical cart addr the USB DMA cmd takes      */

#define SCR_OFF   0x00u
#define DATA0_OFF 0x04u
#define DATA1_OFF 0x08u

#define SCR_BUSY  0x80000000u
#define SCR_ERROR 0x40000000u

#define CMD_USB_WRITE   0x4Du   /* 'M' */
#define CMD_USB_READ    0x6Du   /* 'm' */
#define CMD_USB_RSTATUS 0x75u   /* 'u' */
#define CMD_USB_WSTATUS 0x55u   /* 'U' */
#define CMD_IDENTIFIER  0x76u   /* 'v' */

#define USB_BUSY_BIT    0x80000000u   /* bit31 of the status rsp0 */
#define ID_SCV2         0x53437632u   /* 'SCv2' */

#define PI_STATUS_REG  (*(volatile u32 *) 0xA4600010u)
#define PI_STATUS_BUSY 0x03u

/* A USB op (especially a write drain) can take a little while; keep it bounded so
   a missing SC64 / emulator never hangs the frame. */
#define USB_POLL_TIMEOUT 1000000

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

/* One SCR command (mirrors sc64_sd.c's sc64_cmd). 0 = ok, <0 = timeout/error. */
static s32 usb_cmd(u8 id, u32 a0, u32 a1, u32 *rsp0, u32 *rsp1) {
    u32 sr;
    s32 timeout = USB_POLL_TIMEOUT;

    sc64_w(DATA0_OFF, a0);
    sc64_w(DATA1_OFF, a1);
    sc64_w(SCR_OFF, (u32) id);

    do {
        sr = sc64_r(SCR_OFF);
        if (--timeout <= 0) return SC64_USB_ERR_TIMEOUT;
    } while (sr & SCR_BUSY);

    if (sr & SCR_ERROR) return SC64_USB_ERR_CMD;
    if (rsp0) *rsp0 = sc64_r(DATA0_OFF);
    if (rsp1) *rsp1 = sc64_r(DATA1_OFF);
    return SC64_USB_OK;
}

static s32 sUsbInit;     /* 0 = not probed, 1 = present, -1 = absent */

s32 sc64_usb_present(void) {
    u32 id = 0;
    s32 rc;
    if (sUsbInit != 0) return (sUsbInit > 0);
    sc64_sd_unlock();
    rc = usb_cmd(CMD_IDENTIFIER, 0u, 0u, &id, NULL);
    if (rc == SC64_USB_OK && id == ID_SCV2) {
        sUsbInit = 1;
    } else {
        sUsbInit = -1;
    }
    return (sUsbInit > 0);
}

/* Wait until a previous USB write has finished draining to the host. */
static s32 usb_write_drain(void) {
    s32 timeout = USB_POLL_TIMEOUT;
    u32 st;
    do {
        if (usb_cmd(CMD_USB_WSTATUS, 0u, 0u, &st, NULL) != SC64_USB_OK) return SC64_USB_ERR_CMD;
        if (--timeout <= 0) return SC64_USB_ERR_TIMEOUT;
    } while (st & USB_BUSY_BIT);
    return SC64_USB_OK;
}

s32 sc64_usb_tx(u8 type, const void *src, u32 len) {
    const u8 *s = (const u8 *) src;
    u32 i;
    s32 err;

    if (len > SC64_USB_CHUNK) return SC64_USB_ERR_TOOBIG;
    err = usb_write_drain();
    if (err != SC64_USB_OK) return err;

    /* Stage into the cart buffer, big-endian word packing (so the bytes leave in
       N64 order). Pad the final partial word with zeros — only `len` bytes ship. */
    for (i = 0; i < len; i += 4) {
        u32 b0 = s[i];
        u32 b1 = (i + 1 < len) ? s[i + 1] : 0u;
        u32 b2 = (i + 2 < len) ? s[i + 2] : 0u;
        u32 b3 = (i + 3 < len) ? s[i + 3] : 0u;
        sc64_buf_w(i, (b0 << 24) | (b1 << 16) | (b2 << 8) | b3);
    }

    err = usb_cmd(CMD_USB_WRITE, USB_BUF_PHYS,
                  ((u32) type << 24) | (len & 0xFFFFFFu), NULL, NULL);
    if (err != SC64_USB_OK) return err;
    return usb_write_drain();
}

s32 sc64_usb_rx_ready(u8 *type, u32 *len) {
    u32 rsp0 = 0, rsp1 = 0;
    s32 err = usb_cmd(CMD_USB_RSTATUS, 0u, 0u, &rsp0, &rsp1);
    if (err != SC64_USB_OK) return err;
    if (rsp0 & USB_BUSY_BIT) return 0;       /* a read DMA is still in flight */
    if (rsp1 == 0) return 0;                 /* nothing waiting               */
    if (type) *type = (u8) (rsp0 & 0xFFu);
    if (len)  *len  = rsp1;
    return 1;
}

s32 sc64_usb_rx(void *dst, u32 len) {
    u8 *d = (u8 *) dst;
    s32 timeout = USB_POLL_TIMEOUT;
    u32 i, rsp0 = 0;
    s32 err;

    if (len > SC64_USB_CHUNK) return SC64_USB_ERR_TOOBIG;

    /* Kick the DMA USB FIFO -> cart buffer, then wait for it to complete. */
    err = usb_cmd(CMD_USB_READ, USB_BUF_PHYS, len, NULL, NULL);
    if (err != SC64_USB_OK) return err;
    do {
        if (usb_cmd(CMD_USB_RSTATUS, 0u, 0u, &rsp0, NULL) != SC64_USB_OK) return SC64_USB_ERR_CMD;
        if (--timeout <= 0) return SC64_USB_ERR_TIMEOUT;
    } while (rsp0 & USB_BUSY_BIT);

    /* Copy out of the cart buffer (big-endian word unpack), exactly `len` bytes. */
    for (i = 0; i < len; i += 4) {
        u32 w = sc64_buf_r(i);
        d[i] = (u8) (w >> 24);
        if (i + 1 < len) d[i + 1] = (u8) (w >> 16);
        if (i + 2 < len) d[i + 2] = (u8) (w >> 8);
        if (i + 3 < len) d[i + 3] = (u8) w;
    }
    return SC64_USB_OK;
}

#endif /* PRACTICE_ENABLE_GHOSTS */
#endif /* PRACTICE_ROM */
