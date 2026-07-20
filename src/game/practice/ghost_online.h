#ifndef PRACTICE_GHOST_ONLINE_H
#define PRACTICE_GHOST_ONLINE_H

#include "../../../include/types.h"

/* ---------------------------------------------------------------------------
   Online mode (P2): the ROM-side end of the SC64 USB bridge to the database.

   Over SC64 the message type rides in the USB datatype byte and the data is the
   raw payload (the SC64/USB layer already frames + checksums) — so the ROM needs
   no extra frame/CRC. Control payloads are compact binary (no JSON parsing on
   the N64). Bulk .uhg blobs (P3/P4) will chunk through gGhostPlayback.

   P2 implements ONLINE on/off + PING/PONG so the menu can show whether the
   bridge daemon is connected and the account is linked.
   --------------------------------------------------------------------------- */

/* Message types = the SC64 USB datatype byte. Keep in sync with the daemon
   (tools/ghost_bridge/src/protocol.rs MsgType). */
#define GO_MSG_PING            1u
#define GO_MSG_PONG            2u
#define GO_MSG_LIST            3u
#define GO_MSG_LIST_RESULT     4u
#define GO_MSG_META            5u
#define GO_MSG_META_RESULT     6u
#define GO_MSG_DOWNLOAD        7u
#define GO_MSG_DATA            8u
#define GO_MSG_UPLOAD          9u
#define GO_MSG_UPLOAD_ACK     10u
#define GO_MSG_PROFILE        11u
#define GO_MSG_PROFILE_RESULT 12u
#define GO_MSG_DELETE         13u
#define GO_MSG_DELETE_ACK     14u

/* PONG payload flags (byte 0). */
#define GO_PONG_LINKED  0x01u   /* daemon has a valid account/bridge token */
#define GO_PONG_ONLINE  0x02u   /* daemon reached the API (DB online)       */
#define GO_PONG_BANNED  0x04u   /* the linked account is banned             */

/* gGhostOnlineStatus values (drives the menu status line). Browsing/download/race
   work in LINKED, BANNED and GUEST; only LINKED may upload. */
#define GHOST_ONLINE_OFF        0   /* ONLINE toggle is off                       */
#define GHOST_ONLINE_CONNECTING 1   /* pinging, no answer yet                     */
#define GHOST_ONLINE_NODAEMON   2   /* no daemon / SC64 USB not answering / DB down */
#define GHOST_ONLINE_GUEST      3   /* daemon up, not logged in -> browse only    */
#define GHOST_ONLINE_LINKED     4   /* linked + online -> full (upload too)       */
#define GHOST_ONLINE_BANNED     5   /* linked but banned -> browse only           */
#define GHOST_ONLINE_NOLINK     GHOST_ONLINE_GUEST  /* back-compat alias          */

#define GHOST_ONLINE_USER_MAX 31

extern s32  gGhostOnline;                  /* ONLINE toggle (under GHOSTS)        */
extern s32  gGhostOnlineStatus;            /* GHOST_ONLINE_*                      */
extern char gGhostOnlineUser[GHOST_ONLINE_USER_MAX + 1]; /* linked username       */

void ghost_online_toggle_changed(void);    /* menu onChange for the ONLINE toggle */
void ghost_online_tick(void);              /* pump once per frame (practice_main) */
void ghost_online_render(void);            /* status overlay line                 */

/* P3 — upload. ghost_file_save() calls _upload_begin() (instead of an SD/EMU write)
   when ONLINE is on: it streams the staged .uhg in `buf[0..len]` over USB to the
   daemon, which dedups + POSTs it. Async (chunked over ticks); the result shows in
   the overlay. _uploading() is 1 while an upload is in flight or its result is still
   on screen (so the local SAVE overlay stays quiet). */
void ghost_online_upload_begin(const u8 *buf, u32 len);
s32  ghost_online_uploading(void);

/* P4a — DB browse, lazy per stage/star, in one of two SCOPES. The browser opens in
   GLOBAL scope (the whole region DB: best run per player, times thinned to 0.1s apart so the
   N64 RAM isn't flooded). C-Down opens YOUR profile and C-Up opens the hovered player's
   profile (PROFILE scope: that player's own ghosts, every run). Either way it is fetched in
   three steps so the ROM holds just the current view in RAM (cleared between views). Each
   request is GO_MSG_LIST with payload [u8 region, u8 mode, u8 level, u8 starMask, u8 scope,
   u8 nameLen(<=15), char name[nameLen]] (name = the PROFILE player; empty in GLOBAL, and
   empty in PROFILE means the logged-in account = "my ghosts"). The daemon answers in the
   same streamed LIST_RESULT (header + DATA pulls into gGhostPlayback). Modes + body layout:
     GO_BROWSE_STAGES  the stages with ghosts:
                         [u16 n] then n x { u8 level, u16 count }
     GO_BROWSE_STARS   the star-sets for `level`:
                         [u16 n] then n x { u8 starMask, u16 count }
     GO_BROWSE_GHOSTS  the actual times for `level`+`starMask` (cap 256):
                         [u16 n] then n x { u8 courseId, u8 level, u8 starMask, u16 time,
                                            u8 method, u32 ghostId, u8 nameLen(<=15),
                                            char name[nameLen] }
   (all multi-byte big-endian). `level` is the EFFECTIVE level (gCurrLevelNum, or the
   course fallback) so the Bowser fights BOW1/2/3 stay split from the BIT* stages. */
#define GO_BROWSE_STAGES 0u
#define GO_BROWSE_STARS  1u
#define GO_BROWSE_GHOSTS 2u

/* Browse scope (request byte 4). Keep in sync with the daemon (bridge.rs GB_SCOPE_*). */
#define GO_SCOPE_GLOBAL  0u   /* whole region DB, best run per player, 0.1s-spaced times */
#define GO_SCOPE_PROFILE 1u   /* one player's own ghosts (name, or you if empty)        */

#define GO_LS_IDLE  0
#define GO_LS_WAIT  1   /* request sent, awaiting the length header        */
#define GO_LS_READY 2   /* list in gGhostPlayback, len set                 */
#define GO_LS_ERR   3
#define GO_LS_RECV  4   /* header seen, pulling the body chunks (>8 KiB ok)*/

void ghost_online_browse_begin(u8 region, u8 mode, u8 level, u8 starMask,
                               u8 scope, const char *name); /* GO_MSG_LIST */
s32  ghost_online_list_state(void);        /* GO_LS_*                          */
u32  ghost_online_list_len(void);          /* bytes of result in gGhostPlayback */
void ghost_online_list_reset(void);        /* back to idle (after parsing)      */

/* P4b — download a DB ghost into gGhostPlayback (RAM only, no SD), then the browser
   runs ghost_file_load_finish() on it for live replay/race. ROM-pull paced (the SC64
   holds only one PC->N64 packet at a time): the ROM requests each chunk.
   Daemon flow: GO_MSG_DOWNLOAD[u32 id] -> header GO_MSG_DOWNLOAD[u32 len] -> then a
   GO_MSG_DATA chunk per ROM pull request. */
#define GO_DS_IDLE  0
#define GO_DS_REQ   1   /* request sent, awaiting the length header */
#define GO_DS_DATA  2   /* pulling chunks                          */
#define GO_DS_READY 3   /* full .uhg in gGhostPlayback, len set     */
#define GO_DS_ERR   4

void ghost_online_download_begin(u32 id);  /* send GO_MSG_DOWNLOAD[id] */
s32  ghost_online_download_state(void);    /* GO_DS_*                  */
u32  ghost_online_download_len(void);      /* .uhg bytes in gGhostPlayback */
void ghost_online_download_reset(void);

/* P5b — delete one of your own DB ghosts (Z+C-Down hold in the online browser).
   Server enforces ownership (or admin). */
#define GO_XS_IDLE 0
#define GO_XS_WAIT 1
#define GO_XS_OK   2
#define GO_XS_ERR  3
void ghost_online_delete_begin(u32 id);
s32  ghost_online_delete_state(void);
void ghost_online_delete_reset(void);

#endif /* PRACTICE_GHOST_ONLINE_H */
