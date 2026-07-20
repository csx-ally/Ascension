#include <ultra64.h>
#include "config.h"

/* EMU-only: the online relay + anti-cheat lives entirely in the PJ64 build. On the
   console (SC64) build the online transport is sc64_usb.c and there are no emulator
   savestates to guard against, so none of this is compiled in. */
#if PRACTICE_ROM
#if PRACTICE_ENABLE_GHOSTS
#if PRACTICE_EMU

#include "ghost_relay.h"

/* The ROM touches the relay through the UNCACHED alias so the DLL (which doesn't
   model the cache) sees every write immediately — same trick as GHOST_MBX. */
#define GHOST_RELAY ((volatile GhostRelay *) (0xA0000000u | GREL_PHYS))

/* Anti-cheat liveness: the DLL must keep advancing acDllNonce. If it stalls for
   more than this many ticks the plugin is gone / not ours -> recording is refused. */
#define GREL_AC_STALL_MAX 30

static u32 sAcLastNonce;
static s32 sAcStall;
static s32 sAcInit;
static s32 sAcAlive;
static u32 sRxFrameLen;   /* full payload length of the frame peeked by rx_ready */

void ghost_relay_init(void) {
    volatile GhostRelay *r = GHOST_RELAY;
    r->daemonUp = 0;
    r->txHead = 0;
    r->txTail = 0;
    r->rxHead = 0;
    r->rxTail = 0;
    r->acRomEcho = 0;
    /* Leave acFlags / acDllNonce / dllAlive to the DLL. Publish magic LAST so the
       DLL never sees half-initialised ring indices. */
    r->magic = GREL_MAGIC;
    sAcInit  = 0;
    sAcAlive = 0;
    sAcStall = 0;
}

/* Once per frame (EMU). Re-init if the magic vanished (e.g. a savestate rewound
   RDRAM past our init), then track the DLL's nonce: advancing = our plugin is
   alive; stalled = missing/forged. Echo it so the DLL can see the ROM is live. */
void ghost_relay_tick(void) {
    volatile GhostRelay *r = GHOST_RELAY;
    u32 nonce;
    if (r->magic != GREL_MAGIC) {
        ghost_relay_init();
        return;
    }
    nonce = r->acDllNonce;
    if (!sAcInit) {
        sAcInit = 1;
        sAcLastNonce = nonce;
        sAcStall = 0;
    } else if (nonce != sAcLastNonce) {
        sAcStall = 0;
        sAcAlive = 1;
        sAcLastNonce = nonce;
    } else {
        if (sAcStall < 0x40000000) sAcStall++;
        if (sAcStall > GREL_AC_STALL_MAX) sAcAlive = 0;
    }
    r->acRomEcho = nonce;
}

s32 ghost_relay_present(void) {
    return (GHOST_RELAY->magic == GREL_MAGIC) ? 1 : 0;
}

s32 ghost_relay_savestate_seen(void) {
    volatile GhostRelay *r = GHOST_RELAY;
    if (r->magic != GREL_MAGIC) return 0;
    return (r->acFlags & GREL_AC_SAVESTATE) ? 1 : 0;
}

/* Recording / upload may proceed only when our plugin is proven alive and no
   emulator savestate has been seen this session. */
s32 ghost_relay_ac_ok(void) {
    if (!sAcAlive) return 0;
    if (ghost_relay_savestate_seen()) return 0;
    return 1;
}

/* ---- TX ring (ROM produces, DLL consumes) ------------------------------- */
s32 ghost_relay_tx(u8 type, const void *src, u32 len) {
    volatile GhostRelay *r = GHOST_RELAY;
    const u8 *s = (const u8 *) src;
    u32 head, tail, used, freeb, need, i;
    if (r->magic != GREL_MAGIC) return GREL_ERR;
    head = r->txHead;
    tail = r->txTail;
    used = tail - head;                 /* wrap-safe (mod 2^32) */
    if (used > GREL_TX_CAP) return GREL_ERR;
    freeb = GREL_TX_CAP - used;
    need = GREL_HDR + len;
    if (need > GREL_TX_CAP) return GREL_ERR;   /* never fits this ring */
    if (freeb < need)       return GREL_AGAIN; /* full now — retry later */
    r->tx[(tail + 0u) & GREL_TX_MASK] = type;
    r->tx[(tail + 1u) & GREL_TX_MASK] = (u8) (len >> 16);
    r->tx[(tail + 2u) & GREL_TX_MASK] = (u8) (len >> 8);
    r->tx[(tail + 3u) & GREL_TX_MASK] = (u8) (len);
    for (i = 0; i < len; i++) {
        r->tx[(tail + GREL_HDR + i) & GREL_TX_MASK] = s[i];
    }
    r->txTail = tail + need;            /* publish only after the bytes are in */
    return GREL_OK;
}

/* ---- RX ring (DLL produces, ROM consumes) ------------------------------- */
s32 ghost_relay_rx_ready(u8 *type, u32 *len) {
    volatile GhostRelay *r = GHOST_RELAY;
    u32 head, tail, avail, l;
    if (r->magic != GREL_MAGIC) return 0;
    head = r->rxHead;
    tail = r->rxTail;
    avail = tail - head;
    if (avail < GREL_HDR) return 0;
    l = ((u32) r->rx[(head + 1u) & GREL_RX_MASK] << 16)
      | ((u32) r->rx[(head + 2u) & GREL_RX_MASK] << 8)
      |  (u32) r->rx[(head + 3u) & GREL_RX_MASK];
    if (avail < GREL_HDR + l) return 0;        /* whole frame not in yet */
    sRxFrameLen = l;
    if (type) *type = r->rx[head & GREL_RX_MASK];
    if (len)  *len  = l;
    return 1;
}

s32 ghost_relay_rx(void *dst, u32 len) {
    volatile GhostRelay *r = GHOST_RELAY;
    u8 *d = (u8 *) dst;
    u32 head = r->rxHead;
    u32 take = (len < sRxFrameLen) ? len : sRxFrameLen;
    u32 i;
    for (i = 0; i < take; i++) {
        d[i] = r->rx[(head + GREL_HDR + i) & GREL_RX_MASK];
    }
    /* Consume the WHOLE frame regardless of how many bytes the caller copied out
       (mirrors sc64_usb_rx: a partial read still retires the packet). */
    r->rxHead = head + GREL_HDR + sRxFrameLen;
    return GREL_OK;
}

#endif /* PRACTICE_EMU */
#endif /* PRACTICE_ENABLE_GHOSTS */
#endif /* PRACTICE_ROM */
