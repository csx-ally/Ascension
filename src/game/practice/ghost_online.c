#include <ultra64.h>
#include "config.h"
#if PRACTICE_ROM
#if PRACTICE_ENABLE_GHOSTS

#include "ghost_online.h"
#include "ghost.h"           /* gGhostBackend, GHOST_BACKEND_SC64 */
#include "sc64_usb.h"        /* sc64_usb_present/tx/rx (console transport) */
#if PRACTICE_EMU
#include "ghost_relay.h"     /* EMU transport: the PJ64 DLL relays over loopback */
#endif
#include "practice_gfx.h"    /* pgfx_str, pgfx_strw */

/* ---------------------------------------------------------------------------
   Transport abstraction. The whole online protocol below is transport-agnostic:
   on the console it rides the SC64 USB FIFO; on EMU it rides the GhostRelay RDRAM
   rings that the PJ64 DLL forwards to the daemon over a loopback socket. Picking
   the backend per call keeps a single set of upload/list/download state machines.
   go_link_tx may return GO_TX_AGAIN (EMU ring momentarily full) — callers that
   stream (upload) just retry next tick; a one-shot request can't fill a 16 KB ring.
   --------------------------------------------------------------------------- */
#define GO_TX_AGAIN (-4)   /* == GREL_AGAIN; never returned by the SC64 path */

static s32 go_link_present(void) {
#if PRACTICE_EMU
    if (gGhostBackend == GHOST_BACKEND_EMU) return ghost_relay_present();
#endif
    return sc64_usb_present();
}
static s32 go_link_tx(u8 type, const void *src, u32 len) {
#if PRACTICE_EMU
    if (gGhostBackend == GHOST_BACKEND_EMU) return ghost_relay_tx(type, src, len);
#endif
    return sc64_usb_tx(type, src, len);
}
static s32 go_link_rx_ready(u8 *type, u32 *len) {
#if PRACTICE_EMU
    if (gGhostBackend == GHOST_BACKEND_EMU) return ghost_relay_rx_ready(type, len);
#endif
    return sc64_usb_rx_ready(type, len);
}
static s32 go_link_rx(void *dst, u32 len) {
#if PRACTICE_EMU
    if (gGhostBackend == GHOST_BACKEND_EMU) return ghost_relay_rx(dst, len);
#endif
    return sc64_usb_rx(dst, len);
}

/* ---------------------------------------------------------------------------
   Online mode P2: ONLINE on/off + a PING/PONG heartbeat so the menu can show
   the bridge/link state. SC64 backend only here (EMU online = P6).

   The heartbeat: every GO_PING_INTERVAL frames send a PING; the daemon answers
   with a PONG carrying { flags, nameLen, name[] }. No answer within
   GO_PONG_TIMEOUT frames -> "no daemon". All transport is async/polled — never
   busy-wait inside the frame (the SC64 commands are bounded + only run here).
   --------------------------------------------------------------------------- */

#define GO_PING_INTERVAL 60    /* ~2 s @30fps between heartbeats               */
#define GO_PONG_TIMEOUT  120   /* ~4 s with no PONG -> NODAEMON                 */
#define GO_RX_MAX        64    /* control payloads (PONG) are tiny             */

s32  gGhostOnline       = 0;
s32  gGhostOnlineStatus = GHOST_ONLINE_OFF;
char gGhostOnlineUser[GHOST_ONLINE_USER_MAX + 1] = { 0 };

static s32 sPingTimer;   /* frames until the next PING (0 = send now)          */
static s32 sWaitTimer;   /* frames left waiting for a PONG (-1 = not waiting)  */
static u8  sRxBuf[GO_RX_MAX];

static s32 sDbgTx = 99;   /* last PING tx return code (drives the NODAEMON path) */

/* P3 upload state machine. */
#define GO_UP_IDLE 0
#define GO_UP_SEND 1   /* streaming header + DATA chunks                       */
#define GO_UP_WAIT 2   /* all sent, awaiting UPLOAD_ACK                        */
#define GO_UP_DONE 3   /* result on screen for a few seconds                   */

#define GO_UP_CHUNKS_PER_TICK 8     /* up to 64 KiB/tick -> ~150 KiB in 3 ticks */
#define GO_UP_ACK_TIMEOUT     900   /* ~30 s @30fps for the server round-trip   */
#define GO_UP_DONE_HOLD       150   /* ~5 s to show the result                  */

static const u8 *sUpBuf;     /* the staged .uhg (gGhostPlayback)               */
static u32 sUpLen;
static u32 sUpOff;
static s32 sUpState = GO_UP_IDLE;
static s32 sUpHdrSent;
static s32 sUpAckWait;       /* frames left waiting for ACK                    */
static s32 sUpHold;          /* frames left showing the result                 */
static s32 sUpResult;        /* GO_ACK_* (-1 = pending)                        */

/* UPLOAD_ACK status byte (daemon -> ROM). */
#define GO_ACK_OK      0
#define GO_ACK_DUP     1
#define GO_ACK_ERR     2
#define GO_ACK_BLOCKED 3   /* banned / not logged in -> upload refused locally */

s32 ghost_online_uploading(void) {
    return (sUpState != GO_UP_IDLE);
}

void ghost_online_upload_begin(const u8 *buf, u32 len) {
    /* Uploads need a logged-in, non-banned account. Banned/guest are read-only
       (browse/race) — refuse the upload locally with a message. */
    if (gGhostOnlineStatus != GHOST_ONLINE_LINKED) {
        sUpResult = GO_ACK_BLOCKED;
        sUpState  = GO_UP_DONE;
        sUpHold   = GO_UP_DONE_HOLD;
        return;
    }
    sUpBuf      = buf;
    sUpLen      = len;
    sUpOff      = 0;
    sUpHdrSent  = 0;
    sUpResult   = -1;
    sUpAckWait  = GO_UP_ACK_TIMEOUT;
    sUpState    = GO_UP_SEND;
}

/* P4a — DB list. */
#define GO_LIST_TIMEOUT 300   /* ~10 s for the daemon to answer */
static s32 sListState = GO_LS_IDLE;
static u32 sListLen;
static u32 sListOff;     /* bytes received so far while GO_LS_RECV */
static s32 sListWait;

s32 ghost_online_list_state(void) { return sListState; }
u32 ghost_online_list_len(void)   { return sListLen; }
void ghost_online_list_reset(void) { sListState = GO_LS_IDLE; sListLen = 0; sListOff = 0; }

/* Ask the daemon for the next list chunk (same ROM-pull pacing as a download). */
static void list_pull(void) {
    u8 one[1];
    one[0] = 0;
    if (go_link_tx((u8) GO_MSG_DATA, one, 1u) != SC64_USB_OK) sListState = GO_LS_ERR;
}

/* Modal browse: [region, mode, level, starMask, scope, nameLen, name]. mode selects the
   lazy hierarchy level (stages / stars / ghosts); scope selects GLOBAL (whole DB, 3%-spaced)
   vs PROFILE (one player = `name`, or the logged-in account if name is NULL/empty). Same
   GO_LS_* result path for all modes. */
void ghost_online_browse_begin(u8 region, u8 mode, u8 level, u8 starMask,
                               u8 scope, const char *name) {
    u8 req[6 + 15];
    u32 nl = 0, i, total;
    if (name != NULL) { while (name[nl] != '\0' && nl < 15u) nl++; }
    req[0] = region;
    req[1] = mode;
    req[2] = level;
    req[3] = starMask;
    req[4] = scope;
    req[5] = (u8) nl;
    for (i = 0; i < nl; i++) req[6 + i] = (u8) name[i];
    total = 6u + nl;
    sListLen = 0;
    if (go_link_tx((u8) GO_MSG_LIST, req, total) == SC64_USB_OK) {
        sListState = GO_LS_WAIT;
        sListWait  = GO_LIST_TIMEOUT;
    } else {
        sListState = GO_LS_ERR;
    }
}

/* P4b — download. */
#define GO_DL_TIMEOUT 1800   /* ~60 s ceiling for a whole download */
static s32 sDlState = GO_DS_IDLE;
static u32 sDlLen, sDlOff;
static s32 sDlWait;

s32 ghost_online_download_state(void) { return sDlState; }
u32 ghost_online_download_len(void)   { return sDlLen; }
void ghost_online_download_reset(void) { sDlState = GO_DS_IDLE; sDlLen = 0; sDlOff = 0; }

void ghost_online_download_begin(u32 id) {
    u8 req[4];
    req[0] = (u8) (id >> 24);
    req[1] = (u8) (id >> 16);
    req[2] = (u8) (id >> 8);
    req[3] = (u8) id;
    sDlLen = 0;
    sDlOff = 0;
    if (go_link_tx((u8) GO_MSG_DOWNLOAD, req, 4u) == SC64_USB_OK) {
        sDlState = GO_DS_REQ;
        sDlWait  = GO_DL_TIMEOUT;
    } else {
        sDlState = GO_DS_ERR;
    }
}

/* Ask the daemon for the next chunk (ROM-pull pacing). */
static void dl_pull(void) {
    u8 one[1];
    one[0] = 0;
    if (go_link_tx((u8) GO_MSG_DATA, one, 1u) != SC64_USB_OK) sDlState = GO_DS_ERR;
}

/* P5b — delete. */
#define GO_DEL_TIMEOUT 600   /* ~20 s */
static s32 sDelState = GO_XS_IDLE;
static s32 sDelWait;

s32 ghost_online_delete_state(void) { return sDelState; }
void ghost_online_delete_reset(void) { sDelState = GO_XS_IDLE; }

void ghost_online_delete_begin(u32 id) {
    u8 req[4];
    req[0] = (u8) (id >> 24);
    req[1] = (u8) (id >> 16);
    req[2] = (u8) (id >> 8);
    req[3] = (u8) id;
    if (go_link_tx((u8) GO_MSG_DELETE, req, 4u) == SC64_USB_OK) {
        sDelState = GO_XS_WAIT;
        sDelWait  = GO_DEL_TIMEOUT;
    } else {
        sDelState = GO_XS_ERR;
    }
}

static void handle_pong(const u8 *p, u32 len) {
    u32 flags, nameLen, i;
    if (len < 2) {
        gGhostOnlineStatus = GHOST_ONLINE_NOLINK;
        gGhostOnlineUser[0] = '\0';
        return;
    }
    flags   = p[0];
    nameLen = p[1];
    if (nameLen > GHOST_ONLINE_USER_MAX) nameLen = GHOST_ONLINE_USER_MAX;
    if (2u + nameLen > len)              nameLen = (len >= 2u) ? (len - 2u) : 0u;
    for (i = 0; i < nameLen; i++) gGhostOnlineUser[i] = (char) p[2u + i];
    gGhostOnlineUser[nameLen] = '\0';

    if (!(flags & GO_PONG_ONLINE)) {
        gGhostOnlineStatus = GHOST_ONLINE_NODAEMON;     /* daemon up but DB unreachable */
    } else if (flags & GO_PONG_BANNED) {
        gGhostOnlineStatus = GHOST_ONLINE_BANNED;       /* browse/race only             */
    } else if (flags & GO_PONG_LINKED) {
        gGhostOnlineStatus = GHOST_ONLINE_LINKED;       /* full (upload too)            */
    } else {
        gGhostOnlineStatus = GHOST_ONLINE_GUEST;        /* not logged in -> browse only */
    }
}

void ghost_online_toggle_changed(void) {
    if (gGhostOnline) {
        gGhostOnlineStatus = GHOST_ONLINE_CONNECTING;
        sPingTimer = 0;     /* ping on the next tick */
        sWaitTimer = -1;
        gGhostOnlineUser[0] = '\0';
    } else {
        gGhostOnlineStatus = GHOST_ONLINE_OFF;
    }
}

static void upload_fail(void) {
    sUpResult = GO_ACK_ERR;
    sUpState  = GO_UP_DONE;
    sUpHold   = GO_UP_DONE_HOLD;
}

/* Stream the staged .uhg: a 4-byte length header, then DATA chunks. Sends up to
   GO_UP_CHUNKS_PER_TICK chunks per call so a ~150 KB ghost goes out in a few ticks
   without stalling the frame for long. */
static void upload_drive(void) {
    s32 n;
    if (!sUpHdrSent) {
        u8 hdr[4];
        s32 tr;
        hdr[0] = (u8) (sUpLen >> 24);
        hdr[1] = (u8) (sUpLen >> 16);
        hdr[2] = (u8) (sUpLen >> 8);
        hdr[3] = (u8) sUpLen;
        tr = go_link_tx((u8) GO_MSG_UPLOAD, hdr, 4u);
        if (tr == GO_TX_AGAIN) return;                       /* ring full — retry next tick */
        if (tr != SC64_USB_OK) { upload_fail(); return; }
        sUpHdrSent = 1;
    }
    for (n = 0; n < GO_UP_CHUNKS_PER_TICK && sUpOff < sUpLen; n++) {
        u32 chunk = sUpLen - sUpOff;
        s32 tr;
        if (chunk > SC64_USB_CHUNK) chunk = SC64_USB_CHUNK;
        tr = go_link_tx((u8) GO_MSG_DATA, sUpBuf + sUpOff, chunk);
        if (tr == GO_TX_AGAIN) break;                        /* ring full — resume next tick */
        if (tr != SC64_USB_OK) { upload_fail(); return; }
        sUpOff += chunk;
    }
    if (sUpOff >= sUpLen) {
        sUpState   = GO_UP_WAIT;
        sUpAckWait = GO_UP_ACK_TIMEOUT;
    }
}

void ghost_online_tick(void) {
    u8  type = 0;
    u32 len  = 0;
    s32 r;

    if (!gGhostOnline) {
        gGhostOnlineStatus = GHOST_ONLINE_OFF;
        return;
    }
    /* Console = SC64 USB; EMU = the PJ64 DLL relay (GhostRelay rings). Either way,
       "present" means the transport is up; the PONG heartbeat below decides linked. */
    if (!go_link_present()) {
        gGhostOnlineStatus = GHOST_ONLINE_NODAEMON;
        return;
    }

    /* Drain one incoming packet per tick, routing it to the right buffer by type. */
    r = go_link_rx_ready(&type, &len);
    if (r == 1) {
        if (type == GO_MSG_LIST_RESULT && sListState == GO_LS_WAIT) {
            /* Now a [u32 BE length] header (like a download); the body streams in as
               GO_MSG_DATA chunks (ROM-pull paced) into gGhostPlayback, so the list is
               no longer bounded by the 8 KiB single-packet limit. */
            u8 hdr[4];
            if (len < 4 || go_link_rx(hdr, 4u) != SC64_USB_OK) {
                sListState = GO_LS_ERR;
            } else {
                sListLen = ((u32) hdr[0] << 24) | ((u32) hdr[1] << 16) | ((u32) hdr[2] << 8) | hdr[3];
                sListOff = 0;
                if (sListLen == 0 || sListLen > GHOST_PLAYBACK_CAP) {
                    sListState = GO_LS_ERR;
                } else {
                    sListState = GO_LS_RECV;
                    sListWait  = GO_LIST_TIMEOUT;   /* refresh: streaming may take longer */
                    list_pull();
                }
            }
        } else if (type == GO_MSG_DATA && sListState == GO_LS_RECV) {
            if (len > SC64_USB_CHUNK || sListOff + len > GHOST_PLAYBACK_CAP) {
                sListState = GO_LS_ERR;
            } else if (go_link_rx(gGhostPlayback + sListOff, len) != SC64_USB_OK) {
                sListState = GO_LS_ERR;
            } else {
                sListOff += len;
                sListWait = GO_LIST_TIMEOUT;        /* progress -> refresh the timeout */
                if (sListOff >= sListLen) sListState = GO_LS_READY;
                else                      list_pull();
            }
        } else if (type == GO_MSG_DOWNLOAD && sDlState == GO_DS_REQ) {
            /* length header [u32 BE]; 0 = not found / error */
            u8 hdr[4];
            if (len < 4 || go_link_rx(hdr, 4u) != SC64_USB_OK) {
                sDlState = GO_DS_ERR;
            } else {
                sDlLen = ((u32) hdr[0] << 24) | ((u32) hdr[1] << 16) | ((u32) hdr[2] << 8) | hdr[3];
                sDlOff = 0;
                if (sDlLen == 0 || sDlLen > GHOST_PLAYBACK_CAP) {
                    sDlState = GO_DS_ERR;
                } else {
                    sDlState = GO_DS_DATA;
                    dl_pull();
                }
            }
        } else if (type == GO_MSG_DATA && sDlState == GO_DS_DATA) {
            if (len > SC64_USB_CHUNK || sDlOff + len > GHOST_PLAYBACK_CAP) {
                sDlState = GO_DS_ERR;
            } else if (go_link_rx(gGhostPlayback + sDlOff, len) != SC64_USB_OK) {
                sDlState = GO_DS_ERR;
            } else {
                sDlOff += len;
                if (sDlOff >= sDlLen) sDlState = GO_DS_READY;
                else                  dl_pull();
            }
        } else {
            u32 n = (len > GO_RX_MAX) ? GO_RX_MAX : len;
            if (go_link_rx(sRxBuf, n) == SC64_USB_OK) {
                if (type == GO_MSG_PONG) {
                    handle_pong(sRxBuf, n);
                    sWaitTimer = -1;   /* the daemon answered */
                } else if (type == GO_MSG_UPLOAD_ACK) {
                    sUpResult = (n >= 1) ? (s32) sRxBuf[0] : GO_ACK_ERR;
                    sUpState  = GO_UP_DONE;
                    sUpHold   = GO_UP_DONE_HOLD;
                } else if (type == GO_MSG_DELETE_ACK) {
                    sDelState = (n >= 1 && sRxBuf[0] == GO_ACK_OK) ? GO_XS_OK : GO_XS_ERR;
                }
            }
        }
    }

    /* While an upload is in flight it owns the channel (no PING interleave, which
       would corrupt the daemon's chunk reassembly). */
    if (sUpState == GO_UP_SEND) { upload_drive(); return; }
    if (sUpState == GO_UP_WAIT) {
        if (sUpAckWait > 0) { sUpAckWait--; if (sUpAckWait == 0) upload_fail(); }
        return;
    }
    if (sUpState == GO_UP_DONE) {
        if (sUpHold > 0) { sUpHold--; if (sUpHold == 0) sUpState = GO_UP_IDLE; }
        /* fall through to the heartbeat so the link line stays current */
    }

    /* A list or download in flight owns the channel (suppress the heartbeat); time
       out if the daemon never answers. */
    if (sListState == GO_LS_WAIT || sListState == GO_LS_RECV) {
        if (sListWait > 0) { sListWait--; if (sListWait == 0) sListState = GO_LS_ERR; }
        return;
    }
    if (sDlState == GO_DS_REQ || sDlState == GO_DS_DATA) {
        if (sDlWait > 0) { sDlWait--; if (sDlWait == 0) sDlState = GO_DS_ERR; }
        return;
    }
    if (sDelState == GO_XS_WAIT) {
        if (sDelWait > 0) { sDelWait--; if (sDelWait == 0) sDelState = GO_XS_ERR; }
        return;
    }

    /* Heartbeat cadence. */
    if (sPingTimer > 0) {
        sPingTimer--;
    } else {
        /* 4-byte payload (not zero-length): cfg_translate_address errors a 0-length
           DMA, and this guarantees the daemon receives a PING packet. */
        {
            static const u8 ping[4] = { 'P', 'I', 'N', 'G' };
            sDbgTx = go_link_tx((u8) GO_MSG_PING, ping, 4u);
        }
        if (sDbgTx == SC64_USB_OK) {
            if (sWaitTimer < 0) sWaitTimer = GO_PONG_TIMEOUT;
        } else {
            gGhostOnlineStatus = GHOST_ONLINE_NODAEMON;
        }
        sPingTimer = GO_PING_INTERVAL;
    }

    /* No PONG within the window -> daemon not answering. */
    if (sWaitTimer > 0) {
        sWaitTimer--;
        if (sWaitTimer == 0) {
            gGhostOnlineStatus = GHOST_ONLINE_NODAEMON;
            sWaitTimer = -1;
        }
    }
}

void ghost_online_render(void) {
    static char line[8 + GHOST_ONLINE_USER_MAX + 1];
    const char *msg;

    if (!gGhostOnline) return;

    /* An in-flight / just-finished upload takes the status line. */
    if (sUpState != GO_UP_IDLE) {
        const char *um;
        if (sUpState == GO_UP_DONE) {
            um = (sUpResult == GO_ACK_OK)      ? "UPLOADED OK"
               : (sUpResult == GO_ACK_DUP)     ? "ALREADY IN DATABASE"
               : (sUpResult == GO_ACK_BLOCKED) ? "CANNOT UPLOAD"
               :                                 "UPLOAD FAILED";
        } else {
            um = "UPLOADING...";
        }
        pgfx_str(12, 222, um);
        return;
    }

    switch (gGhostOnlineStatus) {
        case GHOST_ONLINE_LINKED: {
            const char *pfx = "ONLINE: ";
            s32 i = 0, j = 0;
            while (pfx[i] != '\0') { line[j++] = pfx[i++]; }
            i = 0;
            while (gGhostOnlineUser[i] != '\0' && j < (s32) sizeof(line) - 1) {
                line[j++] = gGhostOnlineUser[i++];
            }
            line[j] = '\0';
            msg = line;
            break;
        }
        case GHOST_ONLINE_BANNED:   msg = "ONLINE: BANNED";     break;
        case GHOST_ONLINE_GUEST:    msg = "ONLINE: GUEST";      break;
        case GHOST_ONLINE_NODAEMON: msg = "ONLINE: BRIDGE NOT FOUND"; break;
        default:                    msg = "ONLINE: CONNECTING"; break;
    }
    pgfx_str(12, 222, msg);
}

#endif /* PRACTICE_ENABLE_GHOSTS */
#endif /* PRACTICE_ROM */
