#ifndef GHOST_RELAY_H
#define GHOST_RELAY_H

/* ---------------------------------------------------------------------------
   Ghost Online Relay + Anti-Cheat mailbox — SHARED between the N64 ROM (EMU
   build) and the PJ64 RSP-wrapper DLL (pj64_ghost_bridge/rsp_wrapper.c).

   Two jobs, one fixed RDRAM struct (GhostRelay @ GREL_PHYS):

   1) ONLINE RELAY (EMU online mode). The ROM's ghost_online.c speaks the same
      compact message protocol it uses over SC64 USB, but on EMU the messages
      ride two byte-FIFO rings in RDRAM. The DLL drains the TX ring and forwards
      each message to the PC bridge daemon over a loopback TCP socket; daemon
      replies come back over the socket and the DLL pushes them into the RX ring.
      So the ROM gets the exact same transport surface (tx / rx_ready / rx) and
      all the upload/list/download/profile/delete state machines are reused.

   2) ANTI-CHEAT (EMU savestate lock). Emulator savestates are a recording-cheat
      vector (rewind to a good spot, record a "clean" ghost). A plugin can't stop
      PJ64 from taking a savestate, but it CAN detect one and lock recording for
      the rest of the session (until the emulator is restarted = DLL reloaded):
        - LOAD detection: the DLL writes an ever-incrementing nonce into acDllNonce
          every frame and remembers (in its own process memory) the last value it
          wrote. If RDRAM ever reads back a DIFFERENT value than it just wrote, the
          emulator rewound RDRAM = a savestate was loaded -> set GREL_AC_SAVESTATE.
        - SAVE detection: the DLL watches the emulator's save-state directory for a
          new/updated *.pj* file -> set GREL_AC_SAVESTATE.
      The flag is sticky for the DLL's lifetime. The ROM reads acFlags + the live
      nonce: recording (and online upload) require the DLL to be alive (nonce
      advancing — proves OUR plugin is loaded) AND no savestate seen. Remove the
      DLL or swap in a dummy RSP plugin and the nonce stops advancing -> the ROM
      refuses to record.

   Byte order: identical convention to ghost_mbx.h. The u32 control fields are
   word-aligned (byte-order-stable across the host's MemoryBswaped quirk); the
   ring byte arrays are accessed by the DLL via the ^3-swapped byte helpers
   (rd8/wr8) and by the ROM through the UNCACHED alias as plain bytes, which
   round-trips exactly like gGhostPlayback does today.
   --------------------------------------------------------------------------- */

/* 'G''R''L''1' — written by the ROM at init (last, after the rings are cleared). */
#define GREL_MAGIC 0x47524C31u

/* Physical RDRAM base. Lives in the gap between the GhostMbx (0x538000, ~2 KB)
   and GHOST_BASE (0x540000). KSEG0 = 0x80000000|phys, UNCACHED = 0xA0000000|phys.
   Size below = 64 B header + 16 KB TX + 8 KB RX = 0x6040 -> ends 0x53F040 < 0x540000. */
#define GREL_PHYS  0x00539000u

/* Ring capacities (power of two -> cheap masking). */
#define GREL_TX_CAP  0x4000u    /* 16 KiB  ROM -> DLL (online requests/upload)   */
#define GREL_RX_CAP  0x2000u    /*  8 KiB  DLL -> ROM (results/download chunks)  */
#define GREL_TX_MASK (GREL_TX_CAP - 1u)
#define GREL_RX_MASK (GREL_RX_CAP - 1u)

/* Per-message ring header: [type(1)][len(3, big-endian)] then payload[len]. */
#define GREL_HDR 4u

/* anti-cheat status flags (acFlags, DLL -> ROM). Sticky once set. */
#define GREL_AC_SAVESTATE 0x01u  /* an emulator savestate was made/loaded this session */

/* ghost_relay_tx() return codes (ROM side). */
#define GREL_OK     0
#define GREL_AGAIN  (-4)   /* TX ring full right now — caller retries next tick */
#define GREL_ERR    (-2)

typedef struct GhostRelay_s {
    unsigned magic;       /* GREL_MAGIC (ROM writes at init, published last)      */
    unsigned dllAlive;    /* DLL bumps every service tick (simple presence mark)  */
    unsigned daemonUp;    /* 1 = the DLL's TCP link to the bridge daemon is open  */
    unsigned acFlags;     /* GREL_AC_* — sticky savestate-seen, etc. (DLL -> ROM) */
    unsigned acDllNonce;  /* DLL increments every tick (savestate-LOAD detector)  */
    unsigned acRomEcho;   /* ROM echoes acDllNonce back (proves the ROM is live)  */
    unsigned txHead;      /* DLL advances after consuming a TX message            */
    unsigned txTail;      /* ROM advances after producing a TX message            */
    unsigned rxHead;      /* ROM advances after consuming an RX message           */
    unsigned rxTail;      /* DLL advances after producing an RX message           */
    unsigned resv[6];     /* pad the header to 16 words -> tx[] is word-aligned   */
    unsigned char tx[GREL_TX_CAP];
    unsigned char rx[GREL_RX_CAP];
} GhostRelay;

#ifndef GREL_DLL   /* ROM side only: function prototypes use N64 types. */
#include "../../../include/types.h"

void ghost_relay_init(void);              /* clear rings + publish magic (lazy)   */
void ghost_relay_tick(void);              /* once/frame: anti-cheat liveness/echo */
s32  ghost_relay_present(void);           /* relay initialised (DLL transport up) */
s32  ghost_relay_ac_ok(void);             /* DLL alive AND no savestate seen      */
s32  ghost_relay_savestate_seen(void);    /* GREL_AC_SAVESTATE latched            */

/* Transport surface mirrored on sc64_usb_*: */
s32  ghost_relay_tx(u8 type, const void *src, u32 len);  /* OK / AGAIN / ERR      */
s32  ghost_relay_rx_ready(u8 *type, u32 *len);           /* 1 = a full msg waits  */
s32  ghost_relay_rx(void *dst, u32 len);                 /* consume the whole msg */
#endif /* GREL_DLL */

#endif /* GHOST_RELAY_H */
