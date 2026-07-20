#ifndef PRACTICE_SC64_USB_H
#define PRACTICE_SC64_USB_H

#include "../../../include/types.h"

/* ---------------------------------------------------------------------------
   SC64 USB FIFO — the bidirectional data channel to the PC bridge daemon.

   Command IDs + semantics verified against the official SummerCart64 firmware
   (sw/bootloader/src/sc64.c, github.com/Polprzewodnikowy/SummerCart64):

     'M' USB_WRITE        arg0 = src address, arg1 = (type<<24)|(len&0xFFFFFF)
     'm' USB_READ         arg0 = dst address, arg1 = len
     'u' USB_READ_STATUS  rsp0: bit31 = busy, [7:0] = datatype; rsp1 = length
     'U' USB_WRITE_STATUS rsp0: bit31 = busy
     'v' IDENTIFIER       rsp0 = 'SCv2'

   We stage data through the SC64's 8 KiB cart buffer (0x1FFE0000) and copy it
   word-by-word to/from RDRAM, exactly like sc64_sd.c — so a single tx/rx is
   capped at 8 KiB and the bridge protocol chunks larger payloads.

   All calls block on PI and are IRQ-masked per word; use only at menu / tick
   points, never deep inside a gameplay frame's hot path.
   --------------------------------------------------------------------------- */

#define SC64_USB_OK           0
#define SC64_USB_ERR_TIMEOUT  (-1)
#define SC64_USB_ERR_CMD      (-2)
#define SC64_USB_ERR_TOOBIG   (-3)

/* Max bytes per single tx/rx (the staging buffer size). */
#define SC64_USB_CHUNK 8192u

/* True (1) if an SC64 is present (identifier == 'SCv2'). Cached after first call. */
s32 sc64_usb_present(void);

/* Send `len` (<= SC64_USB_CHUNK) bytes from RDRAM `src` to the PC with datatype
   `type`. Blocks until the previous write drains. 0 = ok. */
s32 sc64_usb_tx(u8 type, const void *src, u32 len);

/* Non-blocking-ish poll: is a USB packet from the PC waiting?
   On a waiting packet returns 1 and sets *type/*len; 0 = nothing (or busy);
   <0 = command error. */
s32 sc64_usb_rx_ready(u8 *type, u32 *len);

/* Read `len` (<= SC64_USB_CHUNK) bytes of a waiting packet into RDRAM `dst`.
   Call only after sc64_usb_rx_ready() returned 1. 0 = ok. */
s32 sc64_usb_rx(void *dst, u32 len);

#endif /* PRACTICE_SC64_USB_H */
