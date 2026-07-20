#include "config.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM
#if PRACTICE_ENABLE_GHOSTS

#include "ghost.h"
#include "timer.h"          /* gTimerMode, TIMER_*, gTimerAcc (run boundary) */
#include "savestates.h"     /* ghost_startstate_save / _load */
#include "practice_gfx.h"   /* record/replay overlay */
#include "level_reset.h"    /* gResetMode, RESET_MODE_* (WARP excluded) */
#include "sc64_sd.h"        /* SC64_SD_TEST_* (SD self-test overlay) */
#include "ghost_fs.h"       /* gfs_* (.uhg save/load) */
#include "ghost_mbx.h"      /* EMU PJ64 plugin bridge mailbox */
#include "ghost_online.h"   /* ONLINE upload (P3): stream the staged .uhg over USB */
#if PRACTICE_EMU
#include "ghost_relay.h"    /* EMU anti-cheat: savestate lock (ghost_relay_ac_ok) */
#endif
#include "savefile_edit.h"  /* ghost_stage_capture / _set (B: world-config) */
#include "sc64_debug.h"     /* TEMP: ghost subarea crash log (DEBUG=0 -> stubs) */
#include "../game_init.h"   /* gPlayer1/3Controller, gGlobalTimer */
#include "../area.h"         /* gWarpTransition, WARP_TRANSITION_* (fade fix) */
#include "../level_update.h" /* sWarpDest, PLAY_MODE_* (race warp diag) */
#include "../save_file.h"    /* save_file_get_flags, SAVE_FLAG_HAVE_*_CAP (cap gate) */
#include "../../../include/level_table.h"   /* LEVEL_CASTLE* (record-gate) */
#include "../../../include/object_fields.h" /* oPosX/Y/Z (warp re-anchor) */
#include "../../../include/PR/os_cont.h"    /* A_BUTTON / B_BUTTON / *_JPAD (save popup) */
#include "../../../include/sounds.h"         /* SOUND_MENU_* (popup SFX) */
#include "../../audio/external.h"            /* play_sound, SEQ_PLAYER_SFX */
#include "../../audio/internal.h"            /* struct SequenceChannel (freqScale) */
#include "../../audio/load.h"                /* gSequencePlayers, gSequenceChannelNone */

extern void shade_screen(void);            /* ingame_menu.c: dim the screen */
extern void create_dl_ortho_matrix(void);  /* ingame_menu.c: 2D ortho for shade */

extern struct MarioState *gMarioState;
extern u32  set_mario_action(struct MarioState *, u32 action, u32 actionArg); /* mario.c */
extern void adjust_analog_stick(struct Controller *controller);  /* game_init.c */
extern s16  gCurrLevelNum;                                       /* area-change guard */
extern s16  gCurrAreaIndex;
extern s16  gCurrCourseNum;
extern s16  gCurrActNum;
extern s32  gPracticeEntryNode;   /* practice_main.c: captured entrance node */
extern s32  gPracticeEntryArg;
extern s32  gPracticeSkipActSel;  /* practice_main.c: skip act selector (warp) */
extern s32  gPracticeEntryOther;  /* practice_main.c: 1 = entered via OTHER warp */
extern s32  gPracticeStageWarp;   /* practice_main.c: 1 = fresh STAGE-SELECT entry */
extern void practice_request_levelsel_warp(s16 level, s16 area, s16 node, s16 arg);

/* ACT_UNINITIALIZED (Mario not spawned yet) — Mario action defines */
#ifndef ACT_UNINITIALIZED
#define ACT_UNINITIALIZED 0x00000000
#endif
/* Fade-teleport actions (interaction.c fading warps). Both STATIONARY, so a
   position snap during them is safe (no spawn-launch movement to fight). */
#ifndef ACT_TELEPORT_FADE_OUT
#define ACT_TELEPORT_FADE_OUT 0x00001336
#endif
#ifndef ACT_TELEPORT_FADE_IN
#define ACT_TELEPORT_FADE_IN  0x00001337
#endif
#ifndef MARIO_TELEPORTING
#define MARIO_TELEPORTING     0x00000080   /* m->flags bit: gates the warp fade render */
#endif
#ifndef ACT_FLAG_AIR
#define ACT_FLAG_AIR          0x00000800   /* action flag: airborne (race ghost jump/land sound) */
#endif

/* Compile-time guards: the fixed buffer sizing in ghost.h assumes these exact
   record sizes. A negative array size = build error if they ever drift. */
typedef char ghost_input_size_check[(sizeof(GhostInput) == 4)  ? 1 : -1];
typedef char ghost_xform_size_check[(sizeof(GhostXform) == 24) ? 1 : -1];
typedef char ghost_areaevt_size_check[(sizeof(GhostAreaEvt) == 8) ? 1 : -1];

/* ---------------------------------------------------------------------------
   Persisted settings (defaults). gGhostsEnabled defaults OFF so the feature
   is opt-in and costs nothing until the player turns it on. Order of these in
   the EEPROM block is fixed by sByteFields[] in practice_settings.c.
   --------------------------------------------------------------------------- */
s32 gGhostsEnabled   = 0;
s32 gGhostRecordOn   = 0;   /* RECORD GHOST sub-toggle (under GHOSTS): gates recording */
s32 gGhostSaveMode   = GHOST_SAVE_MANUAL;
s32 gGhostRaceRender = GHOST_RENDER_CONSOLE;   /* default RACE RENDER = CONSOLE (2D billboard, near-vanilla-free). FULL (3D Mario) is opt-in and costs real lag at geometry spots. */
s32 gGhostFullTransp = 0;   /* Bug#2: FULL-render race-puppet TRANSPARENCY 0..224 (0 = solid, the
                               default + current look; higher = more see-through). render alpha =
                               255 - this. Only meaningful when gGhostRaceRender == GHOST_RENDER_FULL;
                               a non-zero value re-enables the vanish-dither transparent bucket on the
                               full 3D puppet (costs fillrate, opt-in). Persisted in the settings
                               reserve tail (default 0 -> legacy saves read as solid). */
s32 gGhostReplayRender = GHOST_REPLAY_RENDER_FULL;   /* RESERVED/unused — the REPLAY RENDER toggle was removed (replay is ALWAYS the FULL look). Kept only as a persisted settings byte so the settings block layout (and the user's saved prefs) don't need another version-bump reset. */
#if PRACTICE_EMU
s32 gGhostBackend    = GHOST_BACKEND_EMU;   /* EMU build: CONNECTION = EMU */
#else
s32 gGhostBackend    = GHOST_BACKEND_SC64;  /* N64 build: CONNECTION = N64 */
#endif
s32 gGhostHud        = 0;   /* ghost stats overlay OFF by default (perf); toggle: GHOSTS > GHOST HUD
                              (now actually gates the overlay render + un-idle, not just menu rows) */
s32 gGTimer          = 1;   /* show ghost time by default */
s32 gGLag            = 0;
s32 gGSpeed          = 0;
s32 gGWKFrames       = 0;

/* GMISCT defaults: ALL on. The static initializer must hold MA_COUNT (32)
   ones — these are the boot defaults snapshotted before settings_load runs,
   so they have to be set at program-load time (not in a frame hook). */
s32 gGhostMiscAll = 1;
s32 gGhostMiscAct[MA_COUNT] = {
    1,1,1,1,1, 1,1,1,1,1, 1,1,1,1,1,
    1,1,1,1,1, 1,1,1,1,1, 1,1,1,1,1,
    1,   /* MA_CAPSWITCH */
    1    /* MA_PURPLESWITCH */
};

/* M3 SD self-test result (set by the GHOSTS > SD TEST menu action). */
s32 gGhostSdStatus = 0;
s32 gGhostFsCount  = -2;   /* FAT32 mount/list: -2 not run, -1 fail, >=0 count */
s32 gGhostWrStatus = 0;    /* FAT32 write test: 0 not run, 1 OK, 2-5 fail */
s32 gGhostSaveRes  = 99;   /* .uhg save: 99 not run, 0 OK, <0 fail */
s32 gGhostLoadRes  = 99;   /* .uhg load: 99 not run, 0 OK, <0 fail */

/* SD DIAGNOSTIC popup (GHOSTS > SD TEST) — a one-screen readout of the whole SD
   path so an offline browse/save failure can be pinpointed on hardware. */
static s32 sSdDiagQ      = 0;    /* 1 = popup showing */
static s32 sSdDiagHold   = 0;    /* frames before A/B can dismiss (eats menu-close A) */
static s32 sSdDiagUsb    = 0;    /* sc64_usb_present -> on a real SC64? */
static s32 sSdDiagBackend = 0;   /* gGhostBackend snapshot (0 N64 / 1 EMU) */
static s32 sSdDiagOnline = 0;    /* gGhostOnline snapshot */
static s32 sSdDiagSd     = 0;    /* derived SD HW category (SC64_SD_TEST_*) */
static s32 sSdDiagInitErr = 0;   /* RAW sc64_sd_init return (0 = OK) */
static s32 sSdDiagReadErr = 0;   /* RAW sc64_sd_read return (0 = OK; 100+firmware err) */
static s32 sSdDiagMount  = 0;    /* gfs_mount==GFS_OK (FAT32 mount, backend-gated) */
static s32 sSdDiagCount  = -1;   /* files in the ghost dir, -1 = not listed */

/* EMU PJ64 ghost-bridge mailbox at the fixed slot 0x80538000 (gap between
   GHOST_GROUP0_COPY end 0x80535378 and GHOST_BASE 0x80540000). UNCACHED alias
   (0xA0538000) so the plugin DLL — reading the emulator's RDRAM directly —
   sees writes without a cache flush. Keep GMBX_PHYS in ghost_mbx.h = 0x00538000. */
#define GHOST_MBX ((volatile GhostMbx *) 0xA0538000u)
s32 gMbxState   = 0;    /* 0 idle, 1 waiting for the DLL */
s32 gMbxResult  = 99;   /* 99 none, 0 DONE, -1 ERR, -2 timeout */
s32 gMbxCmd     = 0;    /* last submitted command (for result capture) */
u32 gMbxLoadLen = 0;    /* LOAD: bytes read back (browser load) */
static u32 sMbxSeq = 0;
static s32 sMbxWaitFrames = 0;

/* Arm a mailbox request (async): fill fields, set PENDING, bump seq LAST.
   dataPhys = PHYSICAL RDRAM addr of the data buffer (KSEG0/1 & 0x1FFFFFFF). */
void ghost_mbx_submit(u32 cmd, u32 dataPhys, u32 dataLen) {
    volatile GhostMbx *m = GHOST_MBX;
    m->magic    = GMBX_MAGIC;
    m->command  = cmd;
    m->region   = (u32) (u8) GHOST_REGION_STR[0];
    m->index    = 0;
    m->dataPhys = dataPhys;
    m->dataLen  = dataLen;
    m->count    = 0;
    m->errCode  = 0;
    m->status   = GMBX_ST_PENDING;
    m->seq      = ++sMbxSeq;
    gMbxCmd     = (s32) cmd;
    gMbxState   = 1;
    gMbxResult  = 99;
    sMbxWaitFrames = 0;
}

/* Per-frame: poll the DLL's result for an armed request (the plugin services it
   between frames in DoRspCycles, so we must NOT busy-wait). */
void ghost_mbx_tick(void) {
    volatile GhostMbx *m = GHOST_MBX;
    u32 st;
    if (gMbxState != 1) return;
    st = m->status;
    if (st == GMBX_ST_DONE) {
        gMbxResult = 0;
        gMbxState  = 0;
        if (gMbxCmd == (s32) GMBX_CMD_LOAD)      gMbxLoadLen = m->dataLen;
        else if (gMbxCmd == (s32) GMBX_CMD_SAVE) gGhostSaveRes = 0;
    } else if (st == GMBX_ST_ERR)      { gMbxResult = -1; gMbxState = 0;
                                         if (gMbxCmd == (s32) GMBX_CMD_SAVE) gGhostSaveRes = -1; }
    else if (++sMbxWaitFrames > 300)   { gMbxResult = -2; gMbxState = 0;
                                         if (gMbxCmd == (s32) GMBX_CMD_SAVE) gGhostSaveRes = -2; }
}

/* ---------------------------------------------------------------------------
   Runtime state. Streams are indexed by LOGIC FRAME (gGlobalTimer delta) so
   replay reproduces every engine step — including the frames of a level-entry
   intro dialog, where the timer (gTimerAcc) freezes but game frames keep
   running. The on-screen count shows the TIMER frame count (gTimerAcc) so it
   stays aligned with the displayed time.
   --------------------------------------------------------------------------- */
static s32 sGhostMode = GHOST_IDLE;

/* recording */
static s32 sRecActive  = 0;   /* 1 while capturing */
static u32 sRecFrames  = 0;   /* stream length (logic frames) */
static u32 sLastGt     = 0;   /* gGlobalTimer at last captured frame */
static u32 sDispFrames = 0;   /* frozen timer-frame count shown after a run */
static s32 sStartOk    = 0;   /* StartState snapshot succeeded */
static u16 sPrevBtn    = 0;   /* previous frame's real buttonDown */
static u16 sRecStartPrevBtn = 0; /* buttonDown the frame before record frame 0 */
static u16 sRecCarryMask = 0; /* buttons held over from before frame 0 (e.g. C-right
                                 from the L+C reset chord) — filtered OUT of the
                                 recording until released so a leftover hold isn't
                                 baked into the replay; a bit clears once let go. */
/* User request 2026-06-25: the ACTION buttons A/B/Z/R may be BUFFERED across the
   reset — if you hold A while resetting to start a fresh recording, the new run
   records A held from frame 0 (so the replay holds A too). Only these four are
   exempt from the carry filter; the CAMERA C-buttons (and L=reset / Start / D-pad)
   are still filtered out until released, so a held camera angle or the reset chord
   never leaks into the recording. */
#define GHOST_REC_BUFFER_BTNS  (A_BUTTON | B_BUTTON | Z_TRIG | R_TRIG)
static s32 sPrevActive = 0;   /* previous frame's timer-active state (edge arm) */

/* replay */
static u32 sPlayIdx    = 0;   /* next stream index to inject */
static u32 sPlayLastGt = 0;   /* gGlobalTimer at last injected frame */
static u16 sInjPrevBtn = 0;   /* previous injected buttonDown (for buttonPressed) */
static s32 sDesyncFrame = -1; /* >=0 = desync detected at that frame */
static s16 sPlayLevel  = -1;  /* level/area at replay start (cross-area guard) */
static s16 sPlayArea   = -1;
static u16 sWarpMusic  = 0xFFFF; /* last stable bg music track (re-asserted across warps) */


/* record context (captured at arm; written into the .uhg header) */
static s16 sRecLevel = 0, sRecArea = 0, sRecAct = 1, sRecCourse = 0;
static s16 sRecNode = 0, sRecArg = 0;
static u16 sRecTimeFrames = 0;
static s16 sRecMethod = 0;   /* TIMING at record (gTimerDisplayMode: 0 ALWAYS/1 XCAM/2 GRAB/3 GRABX) */
static u32 sRecStars = 0;   /* stars grabbed this run: bit0-5=acts1-6, bit6=100coin, bit7=pipe */

/* M4.0 area-change events: appended live during capture, serialized into the
   .uhg, expanded back on load. sEvtLast* hold the last (level,area) emitted so a
   new event is only appended the frame the ghost actually crosses an area
   boundary. sEvtCount is the live count (live recording) OR the loaded count. */
static s32 sEvtCount     = 0;
static s16 sEvtLastLevel = -1;
static s16 sEvtLastArea  = -1;

/* Mario sound-event stream (race ghost audio): appended live during capture
   (ghost_notify_sound), serialized after the area stream, expanded on load. The
   race replays them at the ghost's position so its real SFX play. sSndPlayCursor
   walks the stream as the puppet advances. */
static s32 sSndCount      = 0;   /* live (recording) OR loaded sound-event count */
static s32 sSndPlayCursor = 0;   /* race: next sound-event index to consider */

/* post-run SAVE flow (A): after a recording finishes we wait ~1 s of star-dance,
   then either autosave (GHOST_SAVE_ALWAYS) or pop a "SAVE GHOST?" prompt that
   pauses the game exactly like the DPAD-down menu. */
#define GHOST_SAVE_GRACE 30          /* ~1 s @30fps before the popup / autosave */
/* Bowser stages have no star dance — they fade out and warp away almost instantly
   after the grab, so a 1 s grace let ghost_on_level_reset clear the offer before
   the prompt ever popped. Use a short ~0.2 s grace there so the SAVE?/REPLAY?
   prompt appears (and freezes the game) before the warp-out. */
#define GHOST_BOWSER_GRACE 6
#define GHOST_IS_BOWSER(lvl) ((lvl) == LEVEL_BITDW || (lvl) == LEVEL_BITFS || (lvl) == LEVEL_BITS)
static s32 sSaveQ     = 0;           /* 0 idle, 1 grace countdown, 2 prompt up */
static s32 sSaveDelay = 0;           /* frames left in the grace countdown */
static s32 sSaveSel   = 0;           /* prompt cursor: 0 = YES, 1 = NO */

/* REPLAY? popup: ~1 s after a replay finishes, offer to replay again (same look /
   controls as SAVE GHOST?). YES = ghost_request_replay, NO = dismiss. */
static s32 sReplayQ     = 0;         /* 0 idle, 1 grace countdown, 2 prompt up */
static s32 sReplayDelay = 0;
static s32 sReplaySel   = 0;         /* 0 = YES, 1 = NO */

/* After REPLAY? is declined (NO), the game resumes its normal course-exit and
   fades out. Keep the dark-blue ghost look on Mario through that whole fade —
   until he actually warps out of the level (ghost_on_level_reset clears this). */
static s32 sTintHold    = 0;

/* RACE RESULT popup: armed the frame YOUR run finishes during a race
   (timer goes DONE). Compares your time to the ghost's (header timeFrames) for
   WIN/TIE/LOSE, then offers "RACE AGAIN?" (YES = ghost_request_race, NO = exit). */
static s32 sResultQ      = 0;        /* 0 idle, 1 grace countdown, 2 prompt up */
static s32 sResultDelay  = 0;
static s32 sResultSel    = 0;        /* 0 = YES (race again), 1 = NO */
static s32 sResultKind   = 0;        /* 0 = WIN, 1 = TIE, 2 = LOSE */
static s32 sResultReason = 0;        /* 0 = on time, 1 = wrong star, 2 = death */
static u16 sMyTimeFrames = 0;        /* your finish time (frames) for the popup */
static u32 sRaceMyStarBit = 0;       /* bit of the EXIT star you grabbed in a
                                        race (0-6); read at the timer-DONE edge for
                                        the correct-star check. 0 = none grabbed yet */
static u32 sRaceMyStars = 0;         /* Bug#3: ALL stars you grabbed this race run
                                        (acts + 100-coin). Win requires this to cover
                                        the ghost's full target set, not just one. */

/* CANNOT RECORD GHOST popup: shown once at a run start when the player has Ghosts
   ON in a recordable spot but a record-blocking SETTING is on (Timer/Section off,
   DEFINE COIN/RED on). Lists the offending settings; dismiss with A/B/START. */
#define GBLK_TIMER   0x01
#define GBLK_SECTION 0x02
#define GBLK_DEFCOIN 0x04
#define GBLK_DEFRED  0x08
#define GBLK_TXT     0x10
#define GBLK_WARP    0x20   /* L-RESET mode = WARP (a warp-reset entry isn't a clean run start) */
#define GBLK_CAPSW   0x40   /* TOTWC/VCUTM: cap switch not pressed this run */
#define GBLK_CAPSTAR 0x80   /* TOTWC/VCUTM: the stage star was not grabbed */
#define GBLK_CAPSET  0x100  /* cap-switch stage: STAGE>CAP SWITCH not UNPRESS/PRAC */
#define GBLK_SAVESTATE 0x200 /* EMU: an emulator savestate was used this session -> restart EMU */
#define GBLK_NODLL   0x400  /* EMU: the Ghost Bridge anti-cheat plugin isn't running */
static s32 sBlockedQ     = 0;        /* 0 idle, 1 grace countdown, 2 prompt up */
static s32 sBlockedDelay = 0;        /* frames left in the grace countdown */
static s32 sBlockedWhy   = 0;        /* GBLK_* bitmask of offending settings */

/* analog-stick edge state shared by the YES/NO popups (-1 L, +1 R, 0 center) */
static s32 sPopStickDir = 0;

/* ghost world-config (B): the STAGE settings (+ savefile star count) captured
   with the run so a replay re-simulates in the same world. While a ghost plays,
   the live STAGE settings are overridden (RAM only) and the user's are restored
   on the next level reset — see ghost_world_apply_override / _unapply. */
static u8  sRecStage[GHOST_STAGE_N];   /* live recording's settings (-> .uhg) */
static u8  sLoadStage[GHOST_STAGE_N];  /* file-loaded ghost's settings */
static u8  sUserStage[GHOST_STAGE_N];  /* user's settings, parked during override */
static s32 sStageOverride = 0;         /* 1 while a ghost's world-config is forced */
static u16 sRecStarCount  = 0;         /* savefile star count at record time (-> header) */
/* active-SaveFile swap (B): the ghost's save (star flags) is forced for the
   replay so a star grab re-reads the ghost's star count; the user's is parked and
   restored, and EEPROM persistence is blocked while swapped (no corruption). */
static u8  sRecSaveFile[GHOST_SAVEFILE_MAX];      /* live recording's save (-> .uhg) */
static u8  sLoadSaveFile[GHOST_SAVEFILE_MAX];     /* file-loaded ghost's save */
static u8  sUserSaveFile[GHOST_SAVEFILE_MAX * 2]; /* user's save (both copies), parked */
static s8  sUserSaveModified = 0;                 /* user's gSaveFileModified, parked */
extern s8  gSaveFileModified;                     /* save_file.c: gates EEPROM write */

/* file-loaded replay: warp into the ghost's level first, then restore. These
   survive ghost_on_level_reset (the warp triggers it) so the pending replay
   isn't wiped before it can run. */
static s32 sFromFile      = 0;   /* current recording came from a .uhg */
static s32 sPendingReplay = 0;   /* 1 = waiting for the warp to reach the level */
static s32 sRaceReq       = 0;   /* pending warp arrival starts a RACE (not a replay).
                                    Survives the warp-in ghost_on_level_reset, like
                                    sPendingReplay, so the arrival handoff knows the mode. */
static s32 sPendingTimer  = 0;   /* warp/load timeout */
static s32 sPendingSettle = 0;   /* frames to let the fresh area finish spawning */
static u32 sLoadedFrames  = 0;   /* frame count of the loaded ghost */
static u32 sLoadedSig     = 0;   /* Bug#3: .uhg signature of the loaded opponent — used to prove
                                    gGhostPlayback still holds IT (not a saved your-run) before a
                                    StartState reload. A content hash, so a frameCount collision
                                    with your saved race-run still differs. */
static s32 sLoadedEvtCount = 0;  /* AREACHG count of the loaded ghost — kept
                                    across the race warp's ghost_on_level_reset
                                    (which zeroes sEvtCount), like sLoadedFrames. */
static u32 sLoadedStars   = 0;   /* loaded ghost's grabbed-star bitmask (header
                                    .stars) — drives the race puppet's end star-dance. */
static s32 sLoadedSndCount = 0;  /* loaded ghost's sound-event count — kept across the
                                    race warp's ghost_on_level_reset (zeroes sSndCount). */
static s16 sLoadedMethod  = 0;   /* loaded ghost's TIMING method (header .method) */
/* during a race the TIMING method (gTimerDisplayMode) is LOCKED to the
   ghost's so the time comparison is fair. sUserMethod parks yours at race start;
   sRaceMethod is the locked method (>=0 while a race owns it, -1 otherwise).
   Changing gTimerDisplayMode mid-race (menu) != sRaceMethod aborts the race. */
static s16 sUserMethod    = 0;
static s16 sRaceMethod    = -1;   /* gTimerDisplayMode (timer.h) is the locked method */
/* an L-reset during a SAME-TRY race restarts in place (no warp), so the normal
   L-reset's music restart + spawn fade are skipped. The L-reset hook sets these; the
   RACE_SETUP handler plays them via practice_race_respawn_fx AFTER the StartState
   restore (the restore's practice_cancel_pending_warp would kill an earlier fade). */
static s32 sRaceFxPending  = 0;
static s32 sRaceFxWhite    = 0;
/* an L-reset re-race/replay of a FILE ghost must NOT use the slow level-select
   CHANGE_LEVEL warp (black reload, no instant fade, music gap). sLResetInstant routes
   the file branch of ghost_request_race/replay to the INSTANT CHANGE_AREA reset (the
   normal L-reset's fade) + a music restart instead. */
static s32 sLResetInstant  = 0;
/* frames at race start to keep the camera cutscene cancelled, so your C-button
   camera input works from frame 1 through the spawn/intro (covers a re-trigger from the
   spawn action). Set at RACE_SETUP, counted down in RACING. */
static s32 sRaceCamFree    = 0;
/* PARALLEL race-recording — capture YOUR live run while racing a FILE ghost so
   it can be saved as a new .uhg. Writes the gGhost*2 buffers (the opponent keeps the
   normal gGhost* buffers + sSndCount, untouched). YOUR run reuses sRecFrames (frame
   count) + sEvtCount (area-event count) — both free during a race because the puppet
   snapshotted the opponent's counts into sPup at ghost_race_start — but needs its OWN
   sound counter (sRaceSnd), since ghost_race_sound reads the LIVE sSndCount each frame.
   Metadata (sRecLevel/Stars/Method/Stage/...) is set to YOUR context at race start; the
   saved time comes from sMyTimeFrames (sRecTimeFrames stays the opponent's, for the
   live WIN/LOSE compare). Only armed for sFromFile races — a same-try race's opponent
   lives in the sRec fields + gGhostXform, which a parallel record would corrupt. */
static s32 sRaceRec       = 0;   /* 1 = capturing YOUR run during a race */
static s32 sRaceSndReplaying = 0;/* 1 while ghost_race_sound emits the opponent's SFX (don't capture them) */
static u8  sLoadedFlags   = 0;   /* loaded ghost's header flags (GHOST_FLAG_*) */
static s32 sRaceSnd       = 0;   /* your race-run's sound-event count (-> gGhostSndEvt2) */
static s32 sRaceSaveReady = 0;   /* 1 = a finished, saveable race-run is in the gGhost*2 buffers */
static s32 sRacePostSave  = 0;   /* RACE AGAIN choice deferred behind the save flow: 0 none, 1 re-race, 2 exit */
static s32 sSaveIsRace    = 0;   /* 1 = the in-progress SAVE GHOST? flow saves the race-run (gGhost*2) */
static s16 sLoadLevel = 0, sLoadArea = 0, sLoadAct = 1, sLoadNode = 0, sLoadArg = 0;

s32 ghost_get_mode(void)   { return sGhostMode; }
u32 ghost_rec_frames(void) { return sRecFrames; }
/* a replay is live (input-injection re-sim or its load handoff) — L-reset uses
   this to RESTART the replay (like a race) instead of dropping it. */
s32 ghost_replay_active(void) {
    return (sGhostMode == GHOST_REPLAYING || sGhostMode == GHOST_REPLAY_LOAD);
}

/* GHOST SOUNDS toggle (menu: GHOSTS > GHOST SOUNDS). 0 = NORMAL, 1 = PITCH. */
s32 gGhostSoundPitch = 1;   /* default GHOST SOUNDS = PITCH */

/* PRE-detour on synthesis_execute (asm/practice_trampolines.s): runs on the
   audio thread right AFTER update_game_sound set the SFX channel freqScales and
   right BEFORE synthesis_execute's own process_sequences reads them into the
   notes. Forcing Mario's three SFX banks (ACTION/MOVING/VOICE = channels 0/1/2)
   to freqScale 2.0 here doubles the pitch of every sound Mario makes (jump,
   damage, crawl, voice, ...). Absolute set (not multiply) so repeat calls per
   audio frame don't compound. Tiny + race-free (all sequential on this thread). */
/* Mirror of audio/external.c's sound tables for the RACE-ghost PITCH isolation. A
   bank's current sound (sCurrentSound[bank][0] -> a sSoundBanks slot) carries the
   position pointer (.x) play_sound was given; the ghost plays at
   ghost_render_sound_pos and YOU at Mario's, so that pointer says whose sound a
   channel holds — letting us pitch ONLY the ghost's. Layout matches
   SoundCharacteristics (0x1C); the size guard trips the build if it ever drifts. */
struct GhostSndChar { f32 *x, *y, *z; f32 distance; u32 priority, soundBits;
                      u8 soundStatus, freshness, prev, next; };
typedef char ghost_sndchar_size_check[(sizeof(struct GhostSndChar) == 0x1C) ? 1 : -1];
extern struct GhostSndChar sSoundBanks[SOUND_BANK_COUNT][40];
extern u8 sCurrentSound[SOUND_BANK_COUNT][1];

void practice_ghost_pitch_enforce(void) {
    struct SequenceChannel *ch;
    s32 b;
    /* GHOST SOUND mode (gGhostSoundPitch): 0 NORMAL, 1 PITCH (2x), 2 OFF (mute).
       The base freqScale/volume are re-set by update_game_sound each frame, so these
       overrides drop the moment the ghost context ends. */
    if (gGhostSoundPitch == 0) return;                          /* NORMAL */
    if (ghost_playback_tint_active()) {
        /* REPLAY: the on-screen Mario IS the ghost re-sim — pitch/mute its whole SFX. */
        for (b = SOUND_BANK_ACTION; b <= SOUND_BANK_VOICE; b++) {   /* 0,1,2 */
            ch = gSequencePlayers[SEQ_PLAYER_SFX].channels[b];
            if (IS_SEQUENCE_CHANNEL_VALID(ch)) {
                if (gGhostSoundPitch == 1) ch->freqScale = 2.0f;   /* PITCH */
                else                       ch->volume    = 0.0f;   /* OFF: mute the ghost */
            }
        }
    } else if (gGhostSoundPitch == 1 && sGhostMode == GHOST_RACING) {
        /* RACE: pitch ONLY the channels whose current sound is at the GHOST's
           position, so YOUR own SFX (a different position) stay normal. OFF in a race
           is handled by ghost_race_sound simply not playing the ghost's sounds. */
        f32 *gp = ghost_render_sound_pos();
        for (b = SOUND_BANK_ACTION; b <= SOUND_BANK_VOICE; b++) {
            u8 slot = sCurrentSound[b][0];
            if (slot != 0xFF && sSoundBanks[b][slot].x == gp) {
                ch = gSequencePlayers[SEQ_PLAYER_SFX].channels[b];
                if (IS_SEQUENCE_CHANNEL_VALID(ch)) ch->freqScale = 2.0f;
            }
        }
    }
}

/* 1 while a REPLAY is rendering the real (re-sim) Mario, so mario_colors.c +
   render_glue.c give him the dark-blue dithered ghost look. Replay only — a
   RACE keeps the live Mario normal and tints its separate ghost object. */
s32 ghost_playback_tint_active(void) {
    if (!gGhostsEnabled) return 0;
    if (sGhostMode == GHOST_REPLAYING || sGhostMode == GHOST_REPLAY_LOAD) return 1;
    /* Recording stops at the star grab, so the replay re-sim ends BEFORE the star
       dance — which then plays live with normal Mario. Keep the ghost look through
       the post-replay window (star-dance grace + REPLAY? prompt) so the dance/end
       animation stays tinted. */
    if (sReplayQ != 0) return 1;
    /* REPLAY? was declined: hold the look through the course-exit fade until the
       warp out of the level actually happens (cleared in ghost_on_level_reset). */
    if (sTintHold) return 1;
    return 0;
}


s32 ghost_hud_active(void) {
    if (!gGhostsEnabled) return 0;
    if (!gGhostHud) return 0;   /* GHOST HUD off -> the ghost stats overlay idles (zero cost) */
    if (gGhostSdStatus != 0 || gGhostWrStatus != 0) return 1;   /* SD/FS test overlay */
    if (gGhostSaveRes != 99 || gGhostLoadRes != 99) return 1;   /* file save/load overlay */
    return (sGhostMode != GHOST_IDLE || sRecFrames > 0) ? 1 : 0;
}

/* ghost_init removed — dead code: zero callers; the statics it cleared are zero at
   program load and re-cleared by ghost_on_level_reset. */

/* Fingerprint of Mario's VISIBLE state (position + action). Deliberately does
   NOT include gRandomSeed16: harmless non-Mario RNG (particles, distant idle
   AI) can advance the seed differently without changing the replayed run, which
   would false-flag a desync. This watchdog only catches real trajectory drift. */
static u32 ghost_state_hash(void) {
    union { f32 f; u32 u; } x, y, z;
    struct MarioState *m = gMarioState;
    if (m == NULL) return 0;
    x.f = m->pos[0];
    y.f = m->pos[1];
    z.f = m->pos[2];
    return (x.u * 2654435761u) ^ (y.u * 2246822519u) ^ (z.u * 3266489917u)
         ^ m->action;
}

/* Append the current frame's input + transform + state hash to the streams.
   Pure reads + a few small stores; zero render cost. */
static void ghost_capture_frame(void) {
    GhostInput *in;
    GhostXform *xf;
    struct MarioState *m = gMarioState;
    struct Object *mo;
    /* during a parallel race-recording, write YOUR run to the gGhost*2 buffers
       so the opponent's gGhost* (read by the puppet) stays intact. Otherwise the normal
       live buffers. */
    GhostInput   *inBuf = sRaceRec ? gGhostInput2   : gGhostInput;
    GhostXform   *xfBuf = sRaceRec ? gGhostXform2   : gGhostXform;
    GhostAreaEvt *evBuf = sRaceRec ? gGhostAreaEvt2 : gGhostAreaEvt;

    if (sRecFrames >= GHOST_REC_MAX_FRAMES) return;   /* buffer full */
    if (m == NULL || m->marioObj == NULL) return;
    mo = m->marioObj;

    in = &inBuf[sRecFrames];
    in->rawStickX  = (s8) gPlayer1Controller->rawStickX;
    in->rawStickY  = (s8) gPlayer1Controller->rawStickY;
    /* Filter out buttons still held over from before frame 0 (e.g. C-right/L from
       the reset chord) so the leftover hold doesn't leak into the recording. A
       carry bit clears the moment it's released, so a fresh re-press counts again. */
    sRecCarryMask &= (u16) gPlayer1Controller->buttonDown;
    in->buttonDown = (u16) (gPlayer1Controller->buttonDown & ~sRecCarryMask);

    xf = &xfBuf[sRecFrames];
    xf->pos[0]    = m->pos[0];
    xf->pos[1]    = m->pos[1];
    xf->pos[2]    = m->pos[2];
    xf->faceYaw   = mo->header.gfx.angle[1];
    xf->animID    = mo->header.gfx.animInfo.animID;
    xf->animFrame = mo->header.gfx.animInfo.animFrame;
    xf->flags     = 0;   /* cutscene / cap / invisible bits */
    xf->fadeOpacity = (u8) m->fadeWarpOpacity;   /* warp/teleport fade visual (replayed) */
    xf->action    = m->action;

    gGhostCrc[sRecFrames] = ghost_state_hash();

    /* log an area-change event the first frame a new (level,area) holds.
       The event's frame = this capture's index (sRecFrames, pre-increment), so a
       later linear scan maps any ghost index back to its area. sEvtLast* update
       even when the list is full so the check can't spin after an (unreachable)
       overflow. */
    {
        s16 lvl = gCurrLevelNum, ar = gCurrAreaIndex;
        if (lvl != sEvtLastLevel || ar != sEvtLastArea) {
            if (sEvtCount < GHOST_AREAEVT_MAX) {
                evBuf[sEvtCount].frame = sRecFrames;
                evBuf[sEvtCount].level = (u16) lvl;
                evBuf[sEvtCount].area  = (u16) ar;
                sEvtCount++;
            }
            sEvtLastLevel = lvl;
            sEvtLastArea  = ar;
        }
    }

    sRecFrames++;
}

/* Overwrite the live controller with a recorded input, reproducing exactly what
   read_controller_inputs/adjust_analog_stick would have produced. Runs inside
   practice_main_update, before area_update_objects -> Mario reads the injection.
   gPlayer3Controller is the engine's mirror of player 1 (game_init.c). */
static void ghost_inject_input(const GhostInput *src) {
    struct Controller *c = gPlayer1Controller;
    u16 newBtn = src->buttonDown;

    c->rawStickX   = src->rawStickX;
    c->rawStickY   = src->rawStickY;
    /* engine formula: newly-pressed = bits set now that were clear last frame.
       sInjPrevBtn is the previous INJECTED buttonDown (read_controller_inputs
       overwrote c->buttonDown with live input this frame, so we can't use it). */
    c->buttonPressed = newBtn & (newBtn ^ sInjPrevBtn);
    c->buttonDown    = newBtn;
    adjust_analog_stick(c);   /* exact stickX/Y/Mag processing */
    sInjPrevBtn = newBtn;

    gPlayer3Controller->rawStickX    = c->rawStickX;
    gPlayer3Controller->rawStickY    = c->rawStickY;
    gPlayer3Controller->stickX       = c->stickX;
    gPlayer3Controller->stickY       = c->stickY;
    gPlayer3Controller->stickMag     = c->stickMag;
    gPlayer3Controller->buttonPressed = c->buttonPressed;
    gPlayer3Controller->buttonDown   = c->buttonDown;
}

/* Compare the live state to the recorded fingerprint for stream index idx. */
static void ghost_check_desync(u32 idx) {
    if (sFromFile) return;       /* loaded ghosts carry no per-frame CRC */
    if (sDesyncFrame >= 0) return;             /* already flagged */
    if (idx >= GHOST_REC_MAX_FRAMES) return;
    if (ghost_state_hash() != gGhostCrc[idx]) {
        sDesyncFrame = (s32) idx;
    }
}

/* B: force the ghost's recorded world-config (STAGE settings + active SaveFile)
   for the duration of a replay, parking the user's so they restore when done. The
   SaveFile is applied BEFORE the stage flags so stage_reapply's star refresh reads
   the ghost's save. EEPROM persistence is blocked every frame while overridden
   (ghost_block_save_persist), so the RAM swap can never reach the user's EEPROM. */
static void ghost_world_apply_override(const u8 *stage, const u8 *savefile) {
    if (!sStageOverride) {
        ghost_stage_capture(sUserStage);
        ghost_savefile_park(sUserSaveFile);
        sUserSaveModified = gSaveFileModified;
    }
    ghost_savefile_apply(savefile);   /* ghost's save first */
    ghost_stage_set(stage);           /* then the stage flags on top + star refresh */
    sStageOverride = 1;
}
static void ghost_world_unapply(void) {
    if (!sStageOverride) return;
    ghost_savefile_unpark(sUserSaveFile);
    gSaveFileModified = sUserSaveModified;
    ghost_stage_set(sUserStage);      /* restore user's stage (RAM reapply) */
    sStageOverride = 0;
}
/* While a ghost's save is swapped in, keep the EEPROM-dirty flag clear so a
   save_file_do_save fired during the run (e.g. the star-exit "save?" dialog)
   writes nothing — the user's saved file stays untouched. */
static void ghost_block_save_persist(void) {
    if (sStageOverride) gSaveFileModified = 0;
}

/* Menu trigger: replay the in-RAM recording. Takes effect next frame in
   ghost_update (the menu is open now, so gameplay/ghost_update is frozen). */
static void gcpy(u8 *d, const u8 *s, u32 n);   /* defined further down (used by the helper below) */

/* Bug#3 (Path B): a file race with RECORD GHOST on overwrites the opponent's StartState
   in sGhostStart with YOUR parallel race-run (RACE_SETUP, below) so your run stays
   saveable. After ABORTING that race (a STAGE/SaveFile/DEFINE menu change or a savestate
   load), the opponent's StartState is gone from RAM, so the NEXT fresh menu-race/replay
   would restore YOUR run's anchor (freed spawn-cutscene + your aimed camera) -> a
   desynced/mis-anchored race AND a bugged replay camera. The raw opponent .uhg is still
   staged in gGhostPlayback (an abort never saves, so it isn't re-staged), so re-copy its
   StartState back into sGhostStart before a FRESH (non-L-reset) file race/replay. Guarded
   so it only runs while the buffer still holds THIS loaded opponent — a save would have
   re-staged gGhostPlayback with a different frameCount, in which case we leave sGhostStart
   untouched (no worse than the previous behavior). */
static void ghost_reload_opponent_startstate(void) {
    GhostHeader *h = (GhostHeader *) gGhostPlayback;
    if (!sFromFile) return;
    if (h->magic != GHOST_MAGIC || h->ver != GHOST_FMT_VER) return;
    if (h->region != GHOST_REGION) return;
    if (h->startLen != ghost_startstate_size()) return;   /* incompatible build */
    if (h->frameCount != sLoadedFrames) return;           /* buffer no longer the opponent */
    if (h->sig != sLoadedSig) return;                     /* ...and content-hash must match the loaded
                                                             opponent — a save-during-race re-stages
                                                             gGhostPlayback with YOUR run (different sig
                                                             even if the frame count happens to collide),
                                                             so this rejects copying the wrong StartState. */
    gcpy((u8 *) ghost_startstate_ptr(),
         gGhostPlayback + (u32) sizeof(GhostHeader), h->startLen);
}

void ghost_request_replay(void) {
    extern s8 sTimerRunning;   /* level_update.c: in-game race/slide timer */
    s32 instant = sLResetInstant;   /* L-reset -> instant CHANGE_AREA file reload */
    sLResetInstant = 0;
    /* Double-popup guard: a re-entry from the ghost browser can fire while the PREVIOUS
       run's post-run offer (REPLAY?/SAVE?/RACE result/CANNOT RECORD) is still armed but
       FROZEN -- the menu pauses ghost_save_flow_tick, and the grace phase (queue==1) slips
       past the menu-open gate (ghost_prompt_active checks ==2 only). Without this, the stale
       offer would pop the instant the menu closes, freeze the game on top of the new replay's
       reload, and a NO would run ghost_on_level_reset MID-RE-ENTRY (sPendingReplay still set)
       and corrupt the run. Drop every stale popup NOW so the fresh replay starts clean. This
       same single funnel covers the browser pick, REPLAY?-YES, RACE-AGAIN?-YES and the L-reset
       re-replay/re-race. ghost_cancel_prompts only zeroes the queue/delay statics -- it does NOT
       touch sPendingReplay/sStageOverride/sGhostMode -- so the run armed below is unaffected. */
    ghost_cancel_prompts();
    if (sRecFrames == 0 && !sFromFile) return;
    /* Bug#3 (Path B): restore the opponent's StartState before a fresh file replay so a
       prior race's parallel-record clobber can't leave a bugged (your-run) replay camera. */
    if (sFromFile && !instant) ghost_reload_opponent_startstate();
    sRecActive   = 0;   /* stop any in-progress recording (replay what we have) */
    ghost_race_stop();  /* a replay ends any active race (drop its puppet) */
    sDesyncFrame = -1;

    /* Music: clear the in-game race/slide timer before the replay (re)starts. The
       BOB koopa-race music bugfix (BUGFIX_KOOPA_RACE_MUSIC, level_update.c /
       engine_glue.c) re-forces the SLIDE sequence on EVERY BOB spawn while this
       flag is set. A leftover-TRUE from a previously played race (the recorded run
       or a prior replay) would make the replay's warp-in/reset spawn start on race
       music instead of the level music. With it cleared, the spawn plays the level
       music, the StartState restore re-asserts the recorded track, and the re-sim
       starts the race music live (obj_begin_race) only when the run reaches Koopa —
       i.e. the music tracks what's actually happening, frame for frame. */
    sTimerRunning = 0;

    /* B: re-create the recorded world. File ghost -> its saved settings; an
       in-place "Replay Last" -> the live recording's settings. Applied before the
       (file) warp so the freshly-loaded level spawns with the ghost's config. */
    ghost_world_apply_override(sFromFile ? sLoadStage : sRecStage, sFromFile ? sLoadSaveFile : sRecSaveFile);

    if (sFromFile) {
        /* A file ghost must be replayed in a FRESHLY loaded level (the restore
           is incompatible with the current played-on / L-reset area). Warp into
           the ghost's level+area, then the pending-replay logic in ghost_update
           restores once we arrive. The warp triggers ghost_on_level_reset, which
           is why sPendingReplay / sLoad* must survive it. */
        sPendingReplay = 1;
        sPendingTimer  = 1200;   /* generous warp/load timeout (~40 s of frames) */
        sPendingSettle = 2;      /* small area-stability buffer (pool is kept fresh now) */
        if (instant) {
            /* L-reset re-replay -> INSTANT CHANGE_AREA reload (spawn fade) +
               music restart, not the slow level-select CHANGE_LEVEL warp. */
            extern void practice_fast_area_reset_to(s16 area, s16 warpNode, s16 arg, s16 whiteFade);
            if (gCurrentArea != NULL) {
                u16 cur = get_current_background_music();
                if (cur != (u16) -1) play_music(SEQ_PLAYER_LEVEL, cur, 0);
            }
            practice_fast_area_reset_to(sLoadArea, sLoadNode, sLoadArg, (s16) sRaceFxWhite);
        } else {
            gCurrActNum         = (sLoadAct >= 1 && sLoadAct <= 6) ? sLoadAct : 1;
            gPracticeSkipActSel = 1;
            practice_request_levelsel_warp(sLoadLevel, sLoadArea, sLoadNode, sLoadArg);
        }
        sGhostMode = GHOST_IDLE;   /* warp resets us; sPendingReplay drives it */
    } else {
        sGhostMode = GHOST_REPLAY_LOAD;   /* same-try: direct restore */
    }
}

/* Menu trigger: RACE the loaded/last ghost. SETUP is the EXACT replay
   path — warp + ghost_world_apply_override + StartState-restore for a bit-exact,
   fair start anchor — but with NO input injection: the player drives the real
   Mario while a render-only puppet (ghost_race.c) replays the recorded xform.
   sRaceReq routes the warp arrival to GHOST_RACE_SETUP instead of REPLAY_LOAD. */
void ghost_request_race(void) {
    extern s8 sTimerRunning;   /* level_update.c: in-game race/slide timer */
    extern s32 practice_cancel_pending_warp(void);   /* engine_glue.c */
    s32 instant = sLResetInstant;   /* L-reset -> instant CHANGE_AREA file reload */
    sLResetInstant = 0;
    /* Double-popup guard: drop any stale frozen post-run popup before the re-race, so an
       old REPLAY?/RACE-result offer (frozen while the menu was open) can't resurface on top
       of the new race and corrupt it. Same rationale as ghost_request_replay above. */
    ghost_cancel_prompts();
    if (sRecFrames == 0 && !sFromFile) return;
    /* Bug#3 (Path B): restore the opponent's StartState before a FRESH (menu) file race so
       a prior race's parallel-record clobber of sGhostStart can't desync this race's anchor
       or a replay started after it. L-reset re-races (instant) keep the current behavior. */
    if (sFromFile && !instant) ghost_reload_opponent_startstate();
    /* a re-race after a DEATH / pipe / pit / star exit was paused ON TOP of that
       warp + fade (still armed). Drop it so the re-race owns the warp instead of
       fighting the leftover one (strictly conditional — a no-op if nothing is pending). */
    practice_cancel_pending_warp();
    sRecActive   = 0;
    sDesyncFrame = -1;
    sTimerRunning = 0;   /* same race/slide-music reset as the replay path */
    /* park YOUR timing method so it restores when the race ends — only on a
       FRESH race (sRaceMethod < 0); a re-race keeps the original parked value (the
       warp-in reset already restored gTimerDisplayMode to it). */
    if (sRaceMethod < 0) sUserMethod = (s16) gTimerDisplayMode;

    ghost_world_apply_override(sFromFile ? sLoadStage : sRecStage,
                               sFromFile ? sLoadSaveFile : sRecSaveFile);

    sRaceReq = 1;
    if (sFromFile) {
        sPendingReplay = 1;     /* shared warp-arrival machinery (sRaceReq picks RACE) */
        sPendingTimer  = 1200;
        sPendingSettle = 2;
        if (instant) {
            /* L-reset re-race -> INSTANT CHANGE_AREA reload to the ghost's start
               area (the normal L-reset's spawn fade) + restart the music from the top,
               NOT the slow level-select CHANGE_LEVEL warp (black reload / music gap).
               The pending-replay block + freshArea=1 (sFromFile) re-establish the race
               after the reload, exactly like the level-sel path. */
            extern void practice_fast_area_reset_to(s16 area, s16 warpNode, s16 arg, s16 whiteFade);
            if (gCurrentArea != NULL) {
                u16 cur = get_current_background_music();
                if (cur != (u16) -1) play_music(SEQ_PLAYER_LEVEL, cur, 0);
            }
            practice_fast_area_reset_to(sLoadArea, sLoadNode, sLoadArg, (s16) sRaceFxWhite);
        } else {
            gCurrActNum         = (sLoadAct >= 1 && sLoadAct <= 6) ? sLoadAct : 1;
            gPracticeSkipActSel = 1;
            practice_request_levelsel_warp(sLoadLevel, sLoadArea, sLoadNode, sLoadArg);
        }
        sGhostMode = GHOST_IDLE;   /* warp resets us; sPendingReplay + sRaceReq drive it */
    } else {
        sGhostMode = GHOST_RACE_SETUP;   /* same-try: direct restore, no warp */
    }
}

/* the L-reset hook (level_reset.c) arms the re-race/replay spawn FX. white =
   reset_fade_is_white from the L-reset (main area = white). Two paths:
   - SAME-TRY restarts in place (no warp) -> the RACE_SETUP/REPLAY_LOAD handler plays a
     standalone music restart + fade (sRaceFxPending) AFTER the StartState restore.
   - FILE re-races via a warp; sLResetInstant swaps its slow CHANGE_LEVEL warp for the
     INSTANT CHANGE_AREA reset, which carries the fade + music itself. */
void ghost_race_set_restart_fx(s32 white) {
    sRaceFxWhite   = white;
    sLResetInstant = 1;                 /* file branch -> instant CHANGE_AREA reset */
    sRaceFxPending = sFromFile ? 0 : 1; /* same-try -> standalone fade after restore */
}

/* ---------------------------------------------------------------------------
   .uhg save / load. The StartState + both streams live in separate RAM
   regions, so we stage the whole file through the playback buffer. byte-copy
   (no libc dep); only runs at menu points.
   --------------------------------------------------------------------------- */
static void gcpy(u8 *d, const u8 *s, u32 n) {
    u32 i;
    for (i = 0; i < n; i++) d[i] = s[i];
}

/* Legitimacy signature: a keyed hash over the run-defining bytes (StartState
   + input stream). NOTE: this public tree ships placeholder keys — official
   release builds use different private keys, so ghosts saved by a self-built
   ROM are not accepted by the official online service. */
#define GHOST_SIG_KEY  0x00000000u
#define GHOST_SIG_KEY2 0x00000000u
static u32 ghost_sign(const u8 *data, u32 len) {
    u32 h = 0x811C9DC5u ^ GHOST_SIG_KEY;
    u32 i;
    for (i = 0; i < len; i++) {
        h ^= data[i];
        h *= 16777619u;
        h = (h << 13) | (h >> 19);
    }
    return h ^ GHOST_SIG_KEY2;
}

/* Level number -> short FAT-8.3-safe abbreviation (<=5 chars, no spaces): with the
   "<REGION>_" prefix this stays within the 8-char name limit ("US_COTMC"=8). Used
   for the saved .uhg filename and as the browser display label. */
const char *ghost_level_abbr(s16 lvl) {
    if (lvl == LEVEL_BOB)   return "BOB";
    if (lvl == LEVEL_WF)    return "WF";
    if (lvl == LEVEL_JRB)   return "JRB";
    if (lvl == LEVEL_CCM)   return "CCM";
    if (lvl == LEVEL_BBH)   return "BBH";
    if (lvl == LEVEL_HMC)   return "HMC";
    if (lvl == LEVEL_LLL)   return "LLL";
    if (lvl == LEVEL_SSL)   return "SSL";
    if (lvl == LEVEL_DDD)   return "DDD";
    if (lvl == LEVEL_SL)    return "SL";
    if (lvl == LEVEL_WDW)   return "WDW";
    if (lvl == LEVEL_TTM)   return "TTM";
    if (lvl == LEVEL_THI)   return "THI";
    if (lvl == LEVEL_TTC)   return "TTC";
    if (lvl == LEVEL_RR)    return "RR";
    if (lvl == LEVEL_PSS)   return "PSS";
    if (lvl == LEVEL_COTMC) return "COTMC";
    if (lvl == LEVEL_VCUTM) return "VCUTM";
    if (lvl == LEVEL_SA)    return "SA";
    if (lvl == LEVEL_TOTWC) return "TOTWC";
    if (lvl == LEVEL_WMOTR) return "WMOTR";
    if (lvl == LEVEL_BITDW) return "BITDW";
    if (lvl == LEVEL_BITFS) return "BITFS";
    if (lvl == LEVEL_BITS)  return "BITS";
    if (lvl == LEVEL_BOWSER_1) return "BOW1";
    if (lvl == LEVEL_BOWSER_2) return "BOW2";
    if (lvl == LEVEL_BOWSER_3) return "BOW3";
    return "LVL";
}

/* Next free "<GHOST_DIR_ABS>/<LEVEL>/G####.UHG" — ghosts are sorted into a per-level
   subfolder (WF, BOB, CCM, BITDW, BOW3, WMOTR, ...) so the SD is browsable in a file
   manager (user request 2026-06-25). The numbering is PER-FOLDER (each level's folder
   has its own G0001+). The level is the just-recorded run's (sRecLevel). The folder is
   created on demand. The in-ROM browser recurses these folders. Uses the playback
   buffer as scratch (the SAVE stages into it only AFTER this returns). */
const char *ghost_save_path(void) {
    static char buf[32];
    static char dir[20];
    GfsEntry *list = (GfsEntry *) gGhostPlayback;
    s32 total = 0, i, maxN = 0, k, num;
    const char *p;
    const char *abbr = ghost_level_abbr(sRecLevel);
    s32 cap = (s32) (GHOST_PLAYBACK_CAP / sizeof(GfsEntry));
    if (cap > 256) cap = 256;
    /* build the level subfolder "<GHOST_DIR_ABS>/<ABBR>" */
    k = 0;
    for (p = GHOST_DIR_ABS "/"; *p; p++) dir[k++] = *p;
    for (p = abbr; *p; p++) dir[k++] = *p;
    dir[k] = '\0';
    if (gfs_mount() == GFS_OK) {
        gfs_mkdir_p(dir);   /* ensure the level folder exists */
        if (gfs_list_dir(dir, list, cap, &total) == GFS_OK) {
            for (i = 0; i < total; i++) {
                if (list[i].name[0] == 'G') {
                    s32 n = 0;
                    for (k = 1; k <= 4 && list[i].name[k] >= '0' && list[i].name[k] <= '9'; k++)
                        n = n * 10 + (list[i].name[k] - '0');
                    if (n > maxN) maxN = n;
                }
            }
        }
    }
    num = maxN + 1;
    k = 0;
    for (p = dir; *p; p++) buf[k++] = *p;
    buf[k++] = '/';
    buf[k++] = 'G';
    buf[k++] = (char) ('0' + (num / 1000) % 10);
    buf[k++] = (char) ('0' + (num / 100) % 10);
    buf[k++] = (char) ('0' + (num / 10) % 10);
    buf[k++] = (char) ('0' + num % 10);
    for (p = ".UHG"; *p; p++) buf[k++] = *p;
    buf[k] = '\0';
    return buf;
}

/* Valid "act + 100 Coins" combos per main course (1..15): bitmask of allowed act
   bits (bit0=act1 .. bit5=act6). On the 15 main stages only these 100-coin combos
   may be recorded/uploaded; the server enforces the same. Secret/Bowser stages are
   unaffected. Keep in sync with VALID_100C in packages/shared. */
static const u8 sValid100c[16] = {
    0,                       /* 0 unused */
    (1 << 3),                /* 1 BOB act4 */
    (1 << 3),                /* 2 WF act4 */
    (1 << 3),                /* 3 JRB act4 */
    (1 << 0) | (1 << 2),     /* 4 CCM act1, act3 */
    (1 << 3),                /* 5 BBH act4 */
    (1 << 1),                /* 6 HMC act2 */
    (1 << 4),                /* 7 LLL act5 */
    (1 << 5),                /* 8 SSL act6 */
    (1 << 2),                /* 9 DDD act3 */
    (1 << 4),                /* 10 SL act5 */
    (1 << 2) | (1 << 4),     /* 11 WDW act3, act5 */
    (1 << 2),                /* 12 TTM act3 */
    (1 << 4),                /* 13 THI act5 */
    (1 << 3),                /* 14 TTC act4 */
    (1 << 1) | (1 << 5)      /* 15 RR act2, act6 */
};

/* 1 = this (course, stars) is a legal recording. Only main-stage 100-coin runs are
   restricted to the canonical combos; everything else is allowed. */
static s32 ghost_combo_ok(s32 course, u32 stars) {
    u32 acts, allowed;
    if (course < 1 || course > 15) return 1;     /* only the 15 main stages */
    if (!(stars & 0x40u)) return 1;              /* pure act star -> ok */
    acts    = stars & 0x3Fu;
    allowed = sValid100c[course];
    if (acts == 0u) return 0;                    /* 100-coin with no act */
    if (acts & ~allowed) return 0;               /* a disallowed act is set */
    return 1;
}

s32 ghost_file_save(const char *path) {
    u8 *p = gGhostPlayback;
    GhostHeader *h = (GhostHeader *) p;
    /* a race-run save (sSaveIsRace) reads YOUR parallel-recorded streams
       (gGhost*2 + sRaceSnd sound count + sMyTimeFrames), not the live buffers — the
       live ones still hold the OPPONENT you raced. frameCount/evtCount are YOUR run's
       (sRecFrames/sEvtCount, repurposed during a race). Everything else (metadata) was
       set to your context at race start. Staging into gGhostPlayback clobbers the raw
       opponent .uhg, but a re-race reads the WORKING copy in gGhostXform, so that's fine. */
    GhostXform   *xfSrc = sSaveIsRace ? gGhostXform2   : gGhostXform;
    GhostInput   *inSrc = sSaveIsRace ? gGhostInput2   : gGhostInput;
    GhostAreaEvt *evSrc = sSaveIsRace ? gGhostAreaEvt2 : gGhostAreaEvt;
    GhostSndEvt  *snSrc = sSaveIsRace ? gGhostSndEvt2  : gGhostSndEvt;
    s32 sndCnt = sSaveIsRace ? sRaceSnd : sSndCount;
    u16 timeF  = sSaveIsRace ? sMyTimeFrames : sRecTimeFrames;
    u32 startLen = ghost_startstate_size();
    u32 inputLen = sRecFrames * (u32) sizeof(GhostInput);
    u32 xformLen = sRecFrames * (u32) sizeof(GhostXform);
    u32 evtLen   = (u32) sEvtCount * (u32) sizeof(GhostAreaEvt);   /* M4.0 */
    u32 sndLen   = (u32) sndCnt * (u32) sizeof(GhostSndEvt);       /* Mario SFX stream */
    u32 off = (u32) sizeof(GhostHeader);
    u32 total = off + startLen + inputLen + xformLen + evtLen + sndLen;
    s32 r;

    if (sRecFrames == 0) return -10;             /* nothing recorded */
    /* Main-stage 100-coin runs are limited to the canonical combos. */
    if (!ghost_combo_ok((s32) sRecCourse, (u32) sRecStars)) return -13;
    /* SD path needs a mount; the EMU plugin-bridge and ONLINE (USB) paths do not. */
    if (!gGhostOnline && gGhostBackend != GHOST_BACKEND_EMU && gfs_mount() != GFS_OK) return -11;
    if (total > GHOST_PLAYBACK_CAP) return -12;  /* run too long for staging */

    h->magic = GHOST_MAGIC;
    h->ver = GHOST_FMT_VER;
    h->stars = (u16) sRecStars;
    h->frameCount = sRecFrames;
    h->startLen = startLen;
    h->inputLen = inputLen;
    h->xformLen = xformLen;
    h->evtLen   = evtLen;   /* M4.0 area-change events */
    h->level = (u8) sRecLevel;
    h->area  = (u8) sRecArea;
    h->act   = (u8) sRecAct;
    h->course = (u8) sRecCourse;
    h->entryNode = sRecNode;
    h->entryArg  = sRecArg;
    h->timeFrames = timeF;
    /* Ghost V11: never store GRABX in the header — collapse it to XCAM (identical stop
       time). Defensive (sRecMethod is already mapped at record start). */
    h->method = (u8) ((sRecMethod == TIMER_DISP_GRABX) ? TIMER_DISP_XCAM : sRecMethod);
    h->region = GHOST_REGION;   /* US/JP/EU tag — load refuses a foreign region */
    h->sig = 0;
    {   /* B: world-config snapshot */
        s32 i;
        for (i = 0; i < GHOST_STAGE_N; i++) h->stage[i] = sRecStage[i];
        /* a race-run was recorded with the spawn-cutscene camera freed, so tag it
           -> its replay frees the camera too and the early C-button cam inputs register. */
        h->flags = sSaveIsRace ? GHOST_FLAG_CAMFREE : 0;
        h->starCount = sRecStarCount;
        for (i = 0; i < GHOST_SAVEFILE_MAX; i++) h->savefile[i] = sRecSaveFile[i];
    }

    gcpy(p + off, (const u8 *) ghost_startstate_ptr(), startLen); off += startLen;
    gcpy(p + off, (const u8 *) inSrc, inputLen);                 off += inputLen;
    gcpy(p + off, (const u8 *) xfSrc, xformLen);                 off += xformLen;
    gcpy(p + off, (const u8 *) evSrc, evtLen);                   off += evtLen;   /* M4.0 */
    gcpy(p + off, (const u8 *) snSrc, sndLen);                   off += sndLen;   /* SFX stream */

    /* sign the run-defining bytes (StartState + input) now that they're staged */
    h->sig = ghost_sign(p + (u32) sizeof(GhostHeader), startLen + inputLen);

    /* ONLINE (P3): stream the staged .uhg to the bridge daemon over USB instead of
       writing locally. Async — ghost_online shows UPLOADING.../UPLOADED/etc. Return
       99 so the local SAVE overlay stays quiet (the online overlay is authoritative). */
#if PRACTICE_EMU
    /* EMU anti-cheat backstop: never persist a run (online upload OR local plugin
       save) once an emulator savestate has been used, or if our plugin isn't proving
       itself alive. Recording is already blocked at the start; this also catches a
       savestate taken mid-run. */
    if (gGhostBackend == GHOST_BACKEND_EMU && !ghost_relay_ac_ok()) return -14;
#endif

    if (gGhostOnline) {
        ghost_online_upload_begin(p, total);
        return 99;
    }

    /* EMU: hand the staged .uhg to the PJ64 plugin (async); the DLL writes the
       real file. Result lands in gGhostSaveRes via ghost_mbx_tick. */
    if (gGhostBackend == GHOST_BACKEND_EMU) {
        ghost_mbx_submit(GMBX_CMD_SAVE, (u32) p & 0x1FFFFFFFu, total);
        return 0;   /* submitted */
    }

    r = gfs_write_file(path, p, total);
    return (r == GFS_OK) ? 0 : r;   /* pass the real GFS_* code (-1 ERR, -5 FULL...) */
}

/* Parse + validate a .uhg already staged in gGhostPlayback (len = its on-disk
   size). Shared by the SD read and the EMU plugin-bridge LOAD. */
s32 ghost_file_load_finish(u32 len) {
    u8 *p = gGhostPlayback;
    GhostHeader *h = (GhostHeader *) p;
    u32 off;

    if (len < (u32) sizeof(GhostHeader)) return -2;
    if (h->magic != GHOST_MAGIC || h->ver != GHOST_FMT_VER) return -3;
    if (h->startLen != ghost_startstate_size()) return -4;   /* incompatible build */
    if (h->inputLen > 0x10000u || h->xformLen > 0x60000u) return -5;
    if (h->region != GHOST_REGION) return -6;   /* wrong ROM version (US/JP/EU) */
    if (h->evtLen > (u32) (GHOST_AREAEVT_MAX * (s32) sizeof(GhostAreaEvt))) return -7; /* M4.0 */

    /* read warp context BEFORE overwriting p (header lives at p's start) */
    sLoadLevel    = (s16) h->level;
    sLoadArea     = (s16) h->area;
    sLoadAct      = (s16) h->act;
    sLoadNode     = h->entryNode;
    sLoadArg      = h->entryArg;
    sLoadedFrames = h->frameCount;
    sLoadedSig    = h->sig;     /* Bug#3: remember the opponent's signature for the StartState-reload guard */
    sLoadedStars  = h->stars;   /* drives the race puppet's end star-dance */
    sLoadedMethod = (s16) h->method;   /* race locks gTimerDisplayMode to this */
    sLoadedFlags  = h->flags;   /* GHOST_FLAG_CAMFREE -> replay frees the spawn camera */
    {   /* B: world-config to force for this ghost's replay (starCount stays in
           the header as metadata). */
        s32 i;
        for (i = 0; i < GHOST_STAGE_N; i++) sLoadStage[i] = h->stage[i];
        for (i = 0; i < GHOST_SAVEFILE_MAX; i++) sLoadSaveFile[i] = h->savefile[i];
    }

    off = (u32) sizeof(GhostHeader);
    gcpy((u8 *) ghost_startstate_ptr(), p + off, h->startLen); off += h->startLen;
    gcpy((u8 *) gGhostInput, p + off, h->inputLen);           off += h->inputLen;
    gcpy((u8 *) gGhostXform, p + off, h->xformLen);           off += h->xformLen;
    gcpy((u8 *) gGhostAreaEvt, p + off, h->evtLen);           off += h->evtLen;   /* M4.0 */
    sEvtCount      = (s32) (h->evtLen / (u32) sizeof(GhostAreaEvt));   /* M4.0 expand */
    sLoadedEvtCount = sEvtCount;   /* survive the race warp's reset */

    /* Mario SFX stream: BACKWARD-COMPATIBLE — not in the header, detected by the
       trailing file length (old ghosts have none -> sSndCount 0, still load fine). */
    sSndCount = 0;
    if (len > off) {
        u32 sndLen = len - off;
        if ((sndLen % (u32) sizeof(GhostSndEvt)) == 0
            && sndLen <= (u32) (GHOST_SNDEVT_MAX * (s32) sizeof(GhostSndEvt))) {
            gcpy((u8 *) gGhostSndEvt, p + off, sndLen);
            sSndCount = (s32) (sndLen / (u32) sizeof(GhostSndEvt));
        }
    }
    sLoadedSndCount = sSndCount;   /* survive the race warp's reset */

    sRecFrames     = h->frameCount;
    sRecTimeFrames = h->timeFrames;   /* so the REPLAY? popup shows this ghost's time */
    sRecActive   = 0;
    sGhostMode   = GHOST_IDLE;
    sDesyncFrame = -1;
    sFromFile    = 1;   /* replay must warp into the level first */
    return 0;
}

/* SD path: read the file into the staging buffer, then parse. */
s32 ghost_file_load(const char *path) {
    u32 len = 0;
    if (gfs_mount() != GFS_OK) return -11;
    if (gfs_read_file(path, gGhostPlayback, GHOST_PLAYBACK_CAP, &len) != GFS_OK) return -1;
    return ghost_file_load_finish(len);
}

/* SD: delete a ghost .uhg by leaf name (browser Z+C-Down). */
s32 ghost_file_delete(const char *name) {
    char path[40];   /* name may now be "<ABBR>/G####.UHG" (subfolder-relative) */
    const char *q; s32 k = 0;
    for (q = GHOST_DIR_ABS "/"; *q; q++) path[k++] = *q;
    for (q = name; *q && k < 38; q++) path[k++] = *q;
    path[k] = '\0';
    if (gfs_mount() != GFS_OK) return -11;
    return (gfs_delete(path) == GFS_OK) ? 0 : -1;
}

/* EMU plugin bridge: hand the DLL a filename + buffer (async LOAD). The DLL
   writes the .uhg bytes into gGhostPlayback; the browser polls + calls
   ghost_file_load_finish(gMbxLoadLen) when done. */
void ghost_mbx_load(const char *name) {
    volatile GhostMbx *m = GHOST_MBX;
    s32 i;
    for (i = 0; i < GMBX_NAME_LEN - 1 && name[i]; i++) m->name[i] = name[i];
    m->name[i] = '\0';
    ghost_mbx_submit(GMBX_CMD_LOAD, (u32) gGhostPlayback & 0x1FFFFFFFu, 0u);
}

/* EMU plugin bridge: delete a ghost .uhg by filename (async DELETE). */
void ghost_mbx_delete(const char *name) {
    volatile GhostMbx *m = GHOST_MBX;
    s32 i;
    for (i = 0; i < GMBX_NAME_LEN - 1 && name[i]; i++) m->name[i] = name[i];
    m->name[i] = '\0';
    ghost_mbx_submit(GMBX_CMD_DELETE, 0u, 0u);
}

/* expose the mailbox so the browser (practice_menu.c) can read LIST entries. */
volatile GhostMbx *ghost_mbx_ptr(void) { return GHOST_MBX; }

/* Ghost recording is only allowed in the main STAGE-SELECT stages — not the
   castle/hub levels and not the OTHER (sub-area) direct warps. gPracticeEntryOther
   is set by the menu warp actions (persists through L-reset); the castle levels are
   filtered by number. Replay/Load are unaffected — this only gates RECORD arming.
   DEFINE COIN / DEFINE RED also block recording: a run that starts with coins/red
   coins it never collected is not a legitimate ghost, so the record must not even
   arm while either is on (turn them off for normal recording). */
/* Set when a replay is ABORTED by a mid-replay settings change (menu_notify_replay_edit):
   the resulting auto L-reset try still counts as "kicked out of a replay", so recording
   must NOT arm there. The player has to do their OWN manual L-reset (or freshly warp into
   a stage) before recording can start again — those clear the block. */
static s32 sRecBlock = 0;
void ghost_record_block(void)   { sRecBlock = 1; }
void ghost_record_unblock(void) { sRecBlock = 0; }

/* The 3 cap courses each contain a cap switch (TOTWC wing, VCUTM vanish, COTMC
   metal). For a FAIR ghost the switch must start UNPRESSED so the player presses it
   in the run — i.e. STAGE > CAP SWITCH must be UNPRESS or PRAC (OFF / PRESS pre-apply
   the cap and would skip the switch). Same rule is enforced server-side on upload. */
static s32 ghost_is_cap_switch_stage(s16 level) {
    return level == LEVEL_TOTWC || level == LEVEL_VCUTM || level == LEVEL_COTMC;
}
static s32 ghost_cap_setting_blocked(void) {
    if (!ghost_is_cap_switch_stage(gCurrLevelNum)) return 0;
    return (gStageSwitch != STAGE_SWITCH_UNP && gStageSwitch != STAGE_SWITCH_PRAC);
}

static s32 ghost_record_allowed(void) {
    extern s32 gDefCoinOn;   /* savefile_edit.c: DEFINE COIN counter on/off */
    extern s32 gDefRedOn;    /* savefile_edit.c: DEFINE RED counter on/off */
    if (!gGhostRecordOn) return 0;   /* RECORD GHOST sub-toggle must be on */
    if (sRecBlock) return 0;          /* post-replay-abort: needs a manual L-reset first */
#if PRACTICE_ENABLE_TIMER
    /* A ghost is a timed run, and the SECTION timer is what keeps the stream
       continuous across sub-area transitions — so recording requires BOTH the
       main TIMER and SECTION to be ON. With either off the record never arms. */
    if (!gTimerEnabled || !gSectionTimerOn) return 0;
#endif
    if (gDefCoinOn || gDefRedOn) return 0;
    /* STAGE > TXT must be NONE: intro/entry textboxes break ghost recording (they
       freeze the stream / can't be re-simmed cleanly), so require them suppressed. */
    if (gStageTxt != STAGE_TXT_NONE) return 0;
    if (ghost_cap_setting_blocked()) return 0;   /* cap stage needs UNPRESS/PRAC */
    if (gPracticeEntryOther) return 0;
    if (gCurrLevelNum == LEVEL_CASTLE || gCurrLevelNum == LEVEL_CASTLE_GROUNDS
        || gCurrLevelNum == LEVEL_CASTLE_COURTYARD) return 0;
#if PRACTICE_EMU
    /* EMU anti-cheat: the Ghost Bridge plugin must be alive (proves OUR DLL is the
       RSP plugin) and no emulator savestate may have been used this session. */
    if (gGhostBackend == GHOST_BACKEND_EMU && !ghost_relay_ac_ok()) return 0;
#endif
    return 1;
}

/* Location blocks are silent (you simply can't record in the castle / a sub-area
   OTHER warp) — no popup for those, only for the SETTINGS blocks below. */
static s32 ghost_record_location_blocked(void) {
    if (gPracticeEntryOther) return 1;
    if (gCurrLevelNum == LEVEL_CASTLE || gCurrLevelNum == LEVEL_CASTLE_GROUNDS
        || gCurrLevelNum == LEVEL_CASTLE_COURTYARD) return 1;
    return 0;
}
/* Which record-blocking SETTINGS are on (for the CANNOT RECORD popup). */
static s32 ghost_record_settings_block(void) {
    extern s32 gDefCoinOn;
    extern s32 gDefRedOn;
    s32 why = 0;
#if PRACTICE_ENABLE_TIMER
    if (!gTimerEnabled)   why |= GBLK_TIMER;
    if (!gSectionTimerOn) why |= GBLK_SECTION;
#endif
    if (gDefCoinOn) why |= GBLK_DEFCOIN;
    if (gDefRedOn)  why |= GBLK_DEFRED;
    if (gStageTxt != STAGE_TXT_NONE) why |= GBLK_TXT;
    if (ghost_cap_setting_blocked()) why |= GBLK_CAPSET;
#if PRACTICE_EMU
    if (gGhostBackend == GHOST_BACKEND_EMU) {
        if (ghost_relay_savestate_seen()) why |= GBLK_SAVESTATE;
        else if (!ghost_relay_ac_ok())    why |= GBLK_NODLL;
    }
#endif
    return why;
}
/* cap-bonus stage gate. TOTWC needs the WING switch pressed, VCUTM the
   VANISH switch. The practice ROM clears these save-flags on entry in PRAC switch
   mode (stage_reapply), so the flag == "switch pressed THIS run". COTMC (metal)
   and every other level have NO switch gate -> always "pressed". */
static u32 ghost_cap_stage_flag(s16 level) {
    if (level == LEVEL_TOTWC) return SAVE_FLAG_HAVE_WING_CAP;
    if (level == LEVEL_VCUTM) return SAVE_FLAG_HAVE_VANISH_CAP;
    return 0;
}
static s32 ghost_cap_switch_pressed(s16 level) {
    u32 f = ghost_cap_stage_flag(level);
    if (f == 0) return 1;   /* no switch gate for this level */
    return (save_file_get_flags() & f) != 0;
}
static void ghost_offer_blocked(s32 why) {
    if (sBlockedQ || why == 0) return;   /* already up / nothing to report */
    sBlockedWhy   = why;
    sBlockedDelay = GHOST_SAVE_GRACE;    /* ~1 s after the run start, like the other popups */
    sBlockedQ     = 1;                   /* phase 1: grace countdown */
}

/* A fresh live recording just finished (buffers still intact) — arm the post-run
   save flow. A file-loaded replay re-finishing is never re-saved. */
static void ghost_offer_save(void) {
    if (sFromFile || sRecFrames == 0) return;
    /* Main-stage runs with a non-canonical 100-coin combo can't be saved/uploaded
       -> don't offer at all (server enforces the same). */
    if (!ghost_combo_ok((s32) sRecCourse, (u32) sRecStars)) return;
    /* both SC64 (SD) and EMU (plugin bridge) can save now */
    sSaveSel   = 0;                  /* default highlight = YES */
    sSaveDelay = GHOST_IS_BOWSER(sRecLevel) ? GHOST_BOWSER_GRACE : GHOST_SAVE_GRACE;
    sSaveQ     = 1;                  /* phase 1: grace countdown */
}

/* A replay just finished naturally — arm the "REPLAY?" offer: ~1 s grace (so the
   final time settles on screen), then the YES/NO prompt. Works for both an in-place
   Replay Last and a file Load Ghost (ghost_request_replay handles either). */
static void ghost_offer_replay(void) {
    sReplaySel   = 0;               /* default highlight = YES */
    sReplayDelay = GHOST_IS_BOWSER(gCurrLevelNum) ? GHOST_BOWSER_GRACE : GHOST_SAVE_GRACE;
    sReplayQ     = 1;
}

/* the ghost's target star set (header .stars, bits 0-6 = acts 1-6 + 100-coin).
   sFromFile picks the loaded ghost's mask, else the just-recorded run's. */
static u32 ghost_race_target_stars(void) {
    return (u32) ((sFromFile ? sLoadedStars : sRecStars) & 0x7Fu);
}

/* did the ghost's run END on a NO-EXIT star? Bowser red-coin stars are always
   no-exit; a 100-coin-ONLY run (bit 6 alone) is the other no-exit finish. Everything
   else ends on a normal exit star, which the timer-DONE edge owns. */
static s32 ghost_race_noexit_target(void) {
    if (GHOST_IS_BOWSER(gCurrLevelNum)) return 1;
    return ghost_race_target_stars() == (1u << 6);
}

/* M4.7 / Bug#2: did the ghost's target run END on a PIPE exit (Bowser stage, left
   without grabbing the red-coin star)? Such a run carries ONLY header bit 7 (PIPE)
   and no act/100-coin bits. For a PIPE ghost, jumping into the pipe is the CORRECT
   finish; grabbing the star is wrong. (A STAR ghost is the mirror: star = correct,
   pipe = NO STAR loss.) */
static s32 ghost_race_target_is_pipe(void) {
    u32 stars = (u32) (sFromFile ? sLoadedStars : sRecStars);
    return (stars & (1u << 7)) != 0 && (stars & 0x7Fu) == 0;
}

/* your race run just finished -> arm the WIN/TIE/LOSE result popup. kind
   0=WIN 1=TIE 2=LOSE; reason 0=on time, 1=wrong star, 2=death, 3=no star (you
   left/exited without grabbing it — pipe / pit). A finish you can SEE (time or
   star-dance: reason 0/1) waits a short grace; a DEATH or a bail (reason 2/3) has
   an imminent warp, so it pauses IMMEDIATELY — the warp can't tear the race down
   before the popup shows, and the re-race (ghost_request_race) cancels it. */
static void ghost_offer_race_result(s32 kind, u16 myTime, s32 reason) {
    /* this is the single funnel for EVERY race end (time / wrong-star / death /
       no-star bail / no-exit grab), so stop the parallel recording of YOUR run here and
       decide whether it's worth offering to save. Saveable = you grabbed a star
       (sRecStars != 0); a death or a no-star bail leaves it 0 -> no save offer. */
    if (sRaceRec) {
        sRaceRec       = 0;
        sDispFrames    = sRecFrames;
        sRaceSaveReady = (sRecFrames > 0 && sRecStars != 0
                          && ghost_cap_switch_pressed(gCurrLevelNum));   /* TOTWC/VCUTM need the switch */
    }
    sResultKind   = kind;
    sResultReason = reason;
    sMyTimeFrames = myTime;
    sResultSel    = 0;              /* default highlight = YES (race again) */
    if (reason == 2 || reason == 3) {
        sResultDelay = 0;
        sResultQ     = 2;          /* freeze NOW, before the death/exit warp fires */
    } else {
        sResultDelay = GHOST_IS_BOWSER(gCurrLevelNum) ? GHOST_BOWSER_GRACE : GHOST_SAVE_GRACE;
        sResultQ     = 1;
    }
}

/* a DEATH warp fired (level_trigger_warp WARP_OP_DEATH / a death-resolving
   warp-floor) -> during a race that's an automatic LOSE. Called from
   practice_level_trigger_warp BEFORE the warp executes; the immediate pause then
   freezes the game so the warp (and the race teardown) wait for RACE AGAIN?. */
void ghost_notify_death(void) {
    if (sGhostMode == GHOST_RACING && sResultQ == 0) {
        ghost_offer_race_result(2, 0, 2);   /* LOSE, reason = death */
    }
}

/* Replay the RACE ghost's REAL recorded SFX (footsteps, jumps, damage, grabs, …) so
   you HEAR it racing — the render-only puppet has no sim. Each ghost frame, play every
   captured sound tagged for that frame at the ghost's spatial position. sSndPlayCursor
   walks the (frame-ascending) stream. GHOST SOUND = OFF (mode 2) silences it; only
   audible when the ghost shares your level+area. (Race PITCH can't isolate the ghost
   from your own SFX on the shared channels, so the ghost's sounds play at normal pitch
   — PITCH stays a replay-only effect.) */
static void ghost_race_sound(void) {
    u32 idx;
    if (gGhostSoundPitch == 2) return;                          /* OFF: ghost silent */
    if (ghost_race_level() != gCurrLevelNum
        || ghost_race_area() != gCurrAreaIndex) return;         /* not audible (other area) */
    idx = ghost_race_idx();
    while (sSndPlayCursor < sSndCount && gGhostSndEvt[sSndPlayCursor].frame < idx) {
        sSndPlayCursor++;   /* a lag-skipped frame — drop its sounds, don't replay stale */
    }
    /* these play_sound calls re-enter ghost_notify_sound via the SFX gate. Mark
       them so a parallel race-recording does NOT capture the OPPONENT's replayed sounds
       as your own (only YOUR live Mario SFX should land in gGhostSndEvt2). */
    sRaceSndReplaying = 1;
    while (sSndPlayCursor < sSndCount && gGhostSndEvt[sSndPlayCursor].frame == idx) {
        play_sound((s32) gGhostSndEvt[sSndPlayCursor].bits, ghost_render_sound_pos());
        sSndPlayCursor++;
    }
    sRaceSndReplaying = 0;
}


/* ---------------------------------------------------------------------------
   Per-gameplay-frame tick. Runs at the end of practice_main_update, i.e. AFTER
   the controller read and BEFORE area_update_objects (Mario physics). if/else
   only — no switch (jr jump-table guard).
   --------------------------------------------------------------------------- */
void ghost_update(void) {
    u16 curBtn = (u16) gPlayer1Controller->buttonDown;   /* real input this frame */
    s32 active = 0;

    /* RACE RENDER dropped from 6 presets to 3 (CONSOLE/FULL/CONSOLE++). An EEPROM
       value saved by an older build (the TEST1-3 = 3..5 era) would index the 3-entry
       label array out of bounds in the menu — clamp any stale out-of-range value back to
       CONSOLE once. Runs after settings_load (which restored it). */
    {
        /* EXTREME-OPT: this stale-EEPROM clamp only needs to run ONCE after settings_load
           restores the value (the menu already clamps writes). One-shot it instead of a
           2-compare every frame in every play mode (incl. ghosts off). */
        static s32 sRRClampDone = 0;
        if (!sRRClampDone) {
            sRRClampDone = 1;
            if (gGhostRaceRender < 0 || gGhostRaceRender >= GHOST_RENDER_COUNT) {
                gGhostRaceRender = GHOST_RENDER_CONSOLE;
            }
        }
    }
#if PRACTICE_ENABLE_TIMER
    /* "active" = run accumulating: RUNNING / WIGGLE / XCAM_WAIT.
       STOPPED = before start / after reset; DONE = frozen at the grab. */
    active = (gTimerMode != TIMER_STOPPED && gTimerMode != TIMER_DONE);
#endif

    ghost_block_save_persist();   /* B: keep the ghost-save swap out of EEPROM */

#if PRACTICE_EMU
    /* EMU anti-cheat: a savestate taken/loaded DURING a run voids the CURRENT try on
       the spot — not just from the next try. The recording (or live race) is aborted
       immediately so it can never reach a save/upload prompt. The session stays locked
       for any further recording (ghost_relay_ac_ok), until PJ64 is restarted. */
    if (ghost_relay_savestate_seen()) {
        if (sGhostMode == GHOST_RECORDING && sRecActive) {
            ghost_abort_record();
        } else if (sGhostMode == GHOST_RACING || sGhostMode == GHOST_RACE_SETUP) {
            ghost_abort_race();
        }
    }
#endif

#if PRACTICE_ENABLE_MARIO_COLORS
    /* Keep the dark-blue ghost tint live: mario_colors_apply is idle-gated on
       gMarioColorsHot while the menu is closed, so arm it every replay frame.
       (Set BEFORE apply runs next frame; the tint branch then self-sustains.) */
    {
        extern s32 gMarioColorsHot;
        if (ghost_playback_tint_active()) gMarioColorsHot = 1;
    }
#endif
#if PRACTICE_ENABLE_CAP_EMBLEM
    /* Same for the cap-emblem/button erase: arm cap_emblem_update so it keeps
       blanking the M-logo + tinting the buttons every replay frame (it then
       self-sustains, and runs one restore pass once the tint ends). */
    {
        extern s32 gCapEmblemHot;
        if (ghost_playback_tint_active()) gCapEmblemHot = 1;
    }
#endif

    /* ---- pending file-replay: wait for the warp to reach the ghost's level,
       then re-establish the recording and hand off to REPLAY_LOAD. Survives the
       ghost_on_level_reset the warp triggered (sRecFrames was cleared there). */
    if (gGhostsEnabled && sPendingReplay) {
        if (sPendingTimer > 0) sPendingTimer--;
        if (gCurrLevelNum == sLoadLevel && gCurrAreaIndex == sLoadArea
            && gMarioState != NULL && gMarioState->action != ACT_UNINITIALIZED) {
            /* Reached the ghost's level+area. Let the freshly-loaded area finish
               spawning its objects before restoring: the engine populates some
               objects over the first frames, so restoring the instant Mario
               appears leaves most pool slots holding a different / not-yet-spawned
               object than the snapshot -> the keepGfxPtrs slot match fails and
               wrong/garbage models get drawn (and the count fluctuates frame to
               frame). A few settle frames stabilise the slot assignment. */
            if (sPendingSettle > 0) {
                sPendingSettle--;
                if (sRaceReq) {
                    /* free the CAMERA the instant the warp spawns Mario — don't wait
                       the settle frames out (those exist only for OBJECT-restore slot
                       stability, which the camera doesn't need). So C-button cam input works
                       from the first in-level frame of the re-race, ~2 frames earlier than
                       RACE_SETUP. */
                    extern void practice_race_free_camera(void);
                    practice_race_free_camera();
                    sRaceCamFree = 60;
                }
                sPrevBtn = curBtn; sPrevActive = active;
                return;
            }
            sPendingReplay = 0;
            /* Bug#3: a file/browser REPLAY (or RACE) warps in via PWARP_LEVELSEL, which
               raises gPracticeStageWarp (= "fresh recordable stage entry, arm recording
               even without a clean rising edge"). That flag is consumed ONLY in the
               record-arm gate, which a replay never reaches (the pending block returns
               early, then sGhostMode is REPLAY_LOAD/REPLAYING). So it would linger and,
               when the replay ends with the timer still active for a few tail frames,
               defeat the rising-edge guard -> a spurious empty recording arms (sFromFile=0)
               and pops a bogus "SAVE GHOST?". Drop the bypass here: a replay/race warp is
               NOT a fresh recordable run, so the post-replay arm gate must fall back to the
               genuine inactive->active edge (which the active tail can't satisfy). This
               clear runs ONLY on the sPendingReplay-arrival path, never for a real
               STAGE/STAR/LEVEL select (those keep sPendingReplay==0 and rightly retain the
               flag), so the genuine record->SAVE flow is untouched. */
            gPracticeStageWarp = 0;
            sRecFrames     = sLoadedFrames;   /* reset cleared it */
            sEvtCount      = sLoadedEvtCount; /* reset cleared it too (race area-gate) */
            sSndCount      = sLoadedSndCount; /* ...and the sound-event stream */
            sDesyncFrame   = -1;
            /* a pending RACE arrives at the same warp gate as a replay, but
               hands off to RACE_SETUP (no input injection) instead of REPLAY_LOAD. */
            sGhostMode     = sRaceReq ? GHOST_RACE_SETUP : GHOST_REPLAY_LOAD;
        } else {
            if (sPendingTimer == 0) sPendingReplay = 0;   /* warp never arrived */
            sPrevBtn = curBtn; sPrevActive = active;
            return;
        }
    }

    if (!gGhostsEnabled) {
        sGhostMode = GHOST_IDLE;
        sRecActive = 0;

    } else if (sGhostMode == GHOST_REPLAY_LOAD) {
        /* restore once, inject frame 0 (drives this frame's physics).
           sFromFile => Load Ghost warped into a FRESHLY re-loaded area, so keep
           that area's graph-node pointers (the snapshot's are stale after a
           re-load). Replay Last (in-place) keeps the snapshot's pointers. */
        /* a CAMFREE ghost (a saved race-run) carries the race's ACTUAL camera in its
           startstate (captured fresh at RACE_SETUP — incl. the freed cutscene + the internal
           yaw statics), so we RESTORE it normally (no skip-camera): that reproduces the
           recorded C-button camera rotation 1:1. (Earlier skip-camera attempts left the
           replay on a different fresh-area camera whose yaw statics differed -> the rotation
           ran at the wrong speed.) */
        if (ghost_startstate_load(sFromFile) && sRecFrames > 0) {
            /* Re-assert the recorded world-config now that we're actually IN the
               ghost's level. For a file ghost the override at request time ran in
               the WRONG level (castle/wherever), so stage_set_live couldn't force
               the live TTC clock speed (it gates on gCurrLevelNum == LEVEL_TTC).
               gTTCSpeedSetting isn't in the StartState either, so without this the
               replay keeps the loader's leftover clock speed. Re-applying here, in
               TTC, pushes gStageTtc -> gTTCSpeedSetting correctly. (WDW water is set
               by the area-load geo callback from gStageWdw, which was already set
               before the warp, so it needs no re-assert — but this is harmless.) */
            ghost_stage_set(sFromFile ? sLoadStage : sRecStage);
            sInjPrevBtn   = sRecStartPrevBtn;
            sPlayLevel    = gCurrLevelNum;        /* area-change guard baseline */
            sPlayArea     = gCurrAreaIndex;
            ghost_check_desync(0);                /* state right after restore */
            ghost_inject_input(&gGhostInput[0]);
            sPlayIdx    = 1;
            sPlayLastGt = gGlobalTimer;
            sGhostMode  = GHOST_REPLAYING;
            sc64_debug_print("[GH] replay START lvl=%d area=%d frames=%d\n",
                             gCurrLevelNum, gCurrAreaIndex, (s32) sRecFrames);
            if (sRaceFxPending) {
                /* same-try L-reset re-replay spawn FX (music restart + fade) —
                   AFTER the restore (its practice_cancel_pending_warp kills an earlier fade). */
                extern void practice_race_respawn_fx(s32 white);
                practice_race_respawn_fx(sRaceFxWhite);
            }
        } else {
            sGhostMode = GHOST_IDLE;              /* restore refused (wrong area) */
            ghost_world_unapply();               /* B: undo the world-config override */
            sc64_debug_print("[GH] replay LOAD refused\n");
        }
        sRaceFxPending = 0;   /* consumed (or dropped if the restore refused) */

    } else if (sGhostMode == GHOST_REPLAYING) {
        /* Inject one frame per logic frame. The replay drives Mario through the
           run's OWN sub-area warps (slide etc.) via the recorded inputs — so we
           do NOT stop on an area change; a same-level sub-area transition is part
           of the run. A LEVEL change ends the replay through ghost_on_level_reset.
           The watchdog is informational only (never halts). */
        u32 gt = gGlobalTimer;
        if (gt != sPlayLastGt) {
            sPlayLastGt = gt;
            if (sPlayIdx >= sRecFrames) {
                sGhostMode = GHOST_IDLE;          /* replay finished */
                ghost_world_unapply();           /* B: restore the user's STAGE settings */
                ghost_offer_replay();            /* offer REPLAY? after a ~1 s grace */
                sc64_debug_print("[GH] replay DONE idx=%d\n", (s32) sPlayIdx);
            } else {
                /* Re-anchor Mario onto the recorded path on the frame the re-sim's
                   AREA index changes (a sub-area / cross-area warp). check_instant_warp
                   adds a FIXED displacement, so the tiniest pre-warp drift lands him
                   beside the recorded spot and snowballs. Snapping pos+yaw on that ONE
                   frame fixes the landing; the re-sim is untouched everywhere else, so
                   the post-warp spawn animation plays exactly as recorded. (Only on the
                   area-change frame — snapping on every fast-move frame would fire mid
                   spawn-launch and break the animation.) */
                {
                    GhostXform *xf = &gGhostXform[sPlayIdx];
                    s32 areaChanged = (gCurrAreaIndex != sPlayArea);
                    /* Same-area fade-teleport (HW-diagnosed: PM stays 0, AR stays 1,
                       so the area-change snap above never fires — #3). The warp
                       repositions Mario but the re-sim can land far off the recorded
                       spot. ACT_TELEPORT_FADE_OUT/FADE_IN are STATIONARY, so snapping
                       to the recorded pos every fade frame is safe (no spawn-launch
                       movement to break) and tracks Mario onto the recorded source ->
                       destination through the whole teleport. Stream stays aligned
                       (PM 0 = no skipped transition frames), so xf is the right frame. */
                    /* Gate on the RECORDED action (ground truth), not the re-sim's:
                       the re-sim's warp routes wrong, so its action already diverged
                       after the warp — only the recorded stream still knows we are in
                       the teleport window. Forcing pos onto the recorded source->dest
                       through that window drags Mario onto the right path. Same area
                       (HW-confirmed AR=1) so the coords are valid (no OOB respawn). */
                    s32 fading = (xf->action == ACT_TELEPORT_FADE_OUT
                                  || xf->action == ACT_TELEPORT_FADE_IN);
                    if (areaChanged) sPlayArea = gCurrAreaIndex;
                    /* Only a FILE replay (Load Ghost) needs all this warp masking.
                       A "Replay Last" is a deterministic in-place re-sim: it
                       reproduces the warp, fade visual, SFX, transition AND the
                       movement-freeze 1:1 on its own. Re-anchoring / forcing it there
                       only makes it diverge ("Movement nullen desynct beim Warp"), so
                       leave Replay Last completely untouched -> pure 1:1 inject. */
                    if (sFromFile && (areaChanged || fading)
                        && gMarioState != NULL && gMarioState->marioObj != NULL) {
                        gMarioState->pos[0] = xf->pos[0];
                        gMarioState->pos[1] = xf->pos[1];
                        gMarioState->pos[2] = xf->pos[2];
                        gMarioState->faceAngle[1] = xf->faceYaw;
                        gMarioState->marioObj->oPosX = xf->pos[0];
                        gMarioState->marioObj->oPosY = xf->pos[1];
                        gMarioState->marioObj->oPosZ = xf->pos[2];
                        if (fading) {
                            /* Port the decomp warp 1:1. The real post-warp freeze is
                               act_teleport_fade_in (mario_actions_cutscene.c): it runs
                               EXACTLY 32 frames — stationary, ignoring movement input,
                               playing SOUND_ACTION_TELEPORT and fading Mario in — then
                               set_mario_action(ACT_IDLE). On a mis-routed Load Ghost
                               warp Mario instead respawns in a CONTROLLABLE spawn
                               action, so he skips that 32-frame freeze and unfreezes
                               ~half too early. So drive the real action ourselves: the
                               instant the recorded stream enters FADE_IN, if the re-sim
                               isn't already running it, set it — and the decomp does the
                               freeze/fade/sound/exit timing 1:1 (a correctly-routed warp
                               already runs it, so we leave that alone). FADE_OUT is left
                               to the re-sim (forcing it would re-trigger the warp at
                               actionTimer 20 = double warp). */
                            if (xf->action == ACT_TELEPORT_FADE_IN
                                && gMarioState->action != ACT_TELEPORT_FADE_IN
                                && (sPlayIdx == 0
                                    || gGhostXform[sPlayIdx - 1].action != ACT_TELEPORT_FADE_IN)) {
                                set_mario_action(gMarioState, ACT_TELEPORT_FADE_IN, 0);
                            }
                            /* gfx-pos snap so the rendered Mario tracks the recorded
                               path through the fade. */
                            gMarioState->marioObj->header.gfx.pos[0] = xf->pos[0];
                            gMarioState->marioObj->header.gfx.pos[1] = xf->pos[1];
                            gMarioState->marioObj->header.gfx.pos[2] = xf->pos[2];
                            /* FALLBACK fade visual. Once Mario is in a real fade
                               action (FADE_OUT from the re-sim, FADE_IN forced above),
                               the action sets fadeWarpOpacity and bhv_mario_update
                               applies the alpha natively, overwriting what we set here
                               — so this is normally moot. It still covers any frame
                               where the re-sim is NOT in a fade action (e.g. a stray
                               mis-route frame): set the recorded opacity + flag and
                               apply the modelState alpha directly (same as mario.c:1655)
                               so the fade never visibly drops out. */
                            gMarioState->fadeWarpOpacity = xf->fadeOpacity;
                            gMarioState->flags |= MARIO_TELEPORTING;
                            if (gMarioState->marioBodyState != NULL
                                && xf->fadeOpacity != 0xFF) {
                                gMarioState->marioBodyState->modelState &= ~0xFF;
                                gMarioState->marioBodyState->modelState |= (0x100 | (s32) xf->fadeOpacity);
                            }
                            /* Fix the SCREEN transition too. The recorded teleport
                               warp is a fullscreen WHITE color fade: WARP_OP_TELEPORT
                               plays FADE_INTO_COLOR (white) and the teleport respawn
                               plays FADE_FROM_COLOR (white). But on a file-replay the
                               warp mis-routes and respawns Mario through a level-entry
                               node, so practice_init_mario_after_warp plays THAT
                               node's spawn fade instead — a black STAR fade-in (the
                               "falsche Fadeanimation"). Force any non-color transition
                               active during the recorded fade window back to the
                               teleport's white color fade. warp_area runs just before
                               this tick (practice_play_mode_normal), so the wrong
                               transition is corrected the same frame it is set. Leave
                               .time alone: shrinking it below the current fade count
                               would make the transition never reach its end frame. */
                            if (gWarpTransition.isActive
                                && gWarpTransition.type != WARP_TRANSITION_FADE_FROM_COLOR
                                && gWarpTransition.type != WARP_TRANSITION_FADE_INTO_COLOR) {
                                gWarpTransition.type =
                                    (gWarpTransition.type & 1) ? WARP_TRANSITION_FADE_INTO_COLOR
                                                               : WARP_TRANSITION_FADE_FROM_COLOR;
                                gWarpTransition.data.red   = 0xFF;
                                gWarpTransition.data.green = 0xFF;
                                gWarpTransition.data.blue  = 0xFF;
                            }
                        }
                    }
                    /* outside the recorded fade window: drop the teleport-fade we
                       forced so Mario isn't left alpha-blended after the warp.
                       (FILE replay only — Replay Last manages the flag itself.) */
                    if (sFromFile && !fading && gMarioState != NULL) {
                        gMarioState->flags &= ~MARIO_TELEPORTING;
                    }
                    /* Keep the run's music ACROSS the warp (FILE replay only): the
                       re-sim's mis-routed warp can switch the bg music to the wrong
                       destination's track, but in the recording it played through.
                       Track the last STABLE track on every normal frame, and the
                       instant a teleport fade changes it, re-assert the run's track.
                       (Replay Last keeps the right music on its own.) */
                    if (sFromFile && !fading) {
                        u16 cur = get_current_background_music();
                        if (cur != (u16) -1) sWarpMusic = cur;
                    } else if (sFromFile && sWarpMusic != (u16) -1
                               && get_current_background_music() != sWarpMusic) {
                        play_music(SEQ_PLAYER_LEVEL, sWarpMusic, 0);
                    }
                }
                ghost_check_desync(sPlayIdx);
                /* Always inject the recorded input 1:1 — no input freezing/masking.
                   The freeze now comes from the real ACT_TELEPORT_FADE_IN action
                   (forced above for Load Ghost), which is stationary and ignores
                   movement input on its own, so the recorded stick can't walk Mario
                   early while the camera stays fully live. */
                ghost_inject_input(&gGhostInput[sPlayIdx]);
                sPlayIdx++;
                if ((sPlayIdx % 30) == 0)
                    sc64_debug_print("[GH] replay idx=%d/%d area=%d act=%d\n",
                                     (s32) sPlayIdx, (s32) sRecFrames,
                                     gCurrAreaIndex, (gMarioState ? (s32) gMarioState->action : -1));
            }
        }
        /* lag-duplicate frames (gt unchanged) hold the last injected input */

    } else if (sGhostMode == GHOST_RACE_SETUP) {
        /* identical fair-start setup to REPLAY_LOAD — the warp + world
           override already ran, now restore the recording's anchor frame onto the
           REAL Mario (bit-exact start). THE DIFFERENCE: we do NOT inject input and
           do NOT enter REPLAYING — the player drives Mario from here while the
           render-only puppet replays the recorded run alongside. */
        gSavestateSkipCamera = 1;   /* keep the player's camera (don't reset it to the
                                       ghost's) so cam control is instant — you drive the cam in
                                       a race, the ghost doesn't need it. */
        if (ghost_startstate_load(sFromFile) && sRecFrames > 0) {
            ghost_stage_set(sFromFile ? sLoadStage : sRecStage);   /* re-assert clock/water in-level */
            sPlayLevel = gCurrLevelNum;
            sPlayArea  = gCurrAreaIndex;
            {   /* star run = grabbed a real star/100-coin (bits 0-6); pipe-only
                   (bit 7) or death (0) => no end star-dance. */
                u32 stars = sFromFile ? sLoadedStars : sRecStars;
                ghost_race_start(sRecFrames, sEvtCount, (stars & 0x7Fu) != 0);   /* puppet idx = 0 */
            }
            /* lock the TIMING method to the ghost's so the time comparison is
               fair (you auto-adopt its XCAM/GRAB/GRABX). Changing it mid-race aborts. */
            sRaceMethod = sFromFile ? sLoadedMethod : sRecMethod;
            gTimerDisplayMode = sRaceMethod;
            sSndPlayCursor = 0;   /* replay the ghost's SFX stream from the start */
            sRaceMyStarBit = 0;   /* no star grabbed yet (correct-star check) */
            sRaceMyStars   = 0;   /* Bug#3: fresh grabbed-star set for this race run */
            {   /* hand the CAMERA to the player from frame 1 — cancel the intro /
                   spawn-pan camera cutscene the StartState restored (and keep it cancelled
                   for ~2 s in RACING to cover a spawn-action re-trigger), so C-button cam
                   input works through the spawn/fade. Movement stays gated by Mario's
                   restored start action; this only frees the camera. */
                extern void practice_race_free_camera(void);
                sRaceCamFree = 60;
                practice_race_free_camera();
            }
            /* ARM the parallel race-recording of YOUR live run (FILE ghosts only —
               a same-try opponent lives in the live buffers). The opponent's counts were
               already snapshotted into sPup by ghost_race_start above, so sRecFrames /
               sEvtCount are now free to count YOUR run; sounds use sRaceSnd. Your run's
               startstate = the loaded one you just spawned from (saved as-is), so no copy.
               Metadata is your current context (= the ghost's world you raced under). */
            sRaceRec       = 0;
            sRaceSaveReady = 0;
            if (sFromFile && gGhostRecordOn) {
                /* Bug#1: the parallel race-recording of YOUR run only arms when RECORD
                   GHOST is ON. Off => no capture, nothing to save after the race. */
                sRaceRec      = 1;
                sRaceSnd      = 0;
                sRecFrames    = 0;     /* now YOUR frame counter (puppet uses sPup.frameCount) */
                sEvtCount     = 0;     /* YOUR area-event counter (puppet uses sPup.evtCount) */
                sEvtLastLevel = -1;
                sEvtLastArea  = -1;
                sRecCarryMask = (u16) (sPrevBtn & ~GHOST_REC_BUFFER_BTNS);   /* filter held-over camera/chord, but BUFFER A/B/Z/R */
                sRecStartPrevBtn = sPrevBtn;
                sRecStars  = 0;
                sRecLevel  = gCurrLevelNum;
                sRecArea   = gCurrAreaIndex;
                sRecAct    = gCurrActNum;
                sRecCourse = gCurrCourseNum;
                sRecNode   = (s16) gPracticeEntryNode;
                sRecArg    = (s16) gPracticeEntryArg;
                sRecMethod = sRaceMethod;   /* you raced under the locked (ghost's) method */
                ghost_stage_capture(sRecStage);
                ghost_stage_resolve_live(sRecStage);
                ghost_savefile_get(sRecSaveFile);
                sRecStarCount = (gMarioState != NULL) ? (u16) gMarioState->numStars : 0;
                /* capture a FRESH startstate for YOUR race-run — the race drives the
                   FRESH-area camera (skip-restore above), NOT the opponent's, so the run's
                   startstate must hold the race's ACTUAL camera (incl. internal yaw statics
                   sModeOffsetYaw etc. + cutscene already freed). Replaying it restores that
                   exact camera so the recorded C-button rotation reproduces 1:1 (reusing the
                   opponent's startstate made the replay camera rotate at the wrong speed).
                   Overwrites the opponent's startstate in ghost_startstate_ptr — safe: Mario/
                   objects are identical (captured right after restoring them), and a re-race's
                   restore skips the camera anyway. */
                sStartOk = ghost_startstate_save();
                ghost_capture_frame();   /* frame 0 = the spawn pose (matches the puppet's idx 0) */
            }
            sPlayLastGt = gGlobalTimer;
            sGhostMode  = GHOST_RACING;
            sc64_debug_print("[GH] race START lvl=%d area=%d frames=%d evt=%d\n",
                             gCurrLevelNum, gCurrAreaIndex, (s32) sRecFrames, sEvtCount);
            if (sRaceFxPending) {
                /* L-reset re-race spawn FX (music restart + fade) — played HERE,
                   after the StartState restore, because the restore's
                   practice_cancel_pending_warp would have killed a fade armed earlier. */
                extern void practice_race_respawn_fx(s32 white);
                practice_race_respawn_fx(sRaceFxWhite);
            }
        } else {
            sGhostMode = GHOST_IDLE;
            ghost_world_unapply();   /* B: undo the world-config override */
            sc64_debug_print("[GH] race LOAD refused\n");
        }
        gSavestateSkipCamera = 0;   /* only the race restore skips the camera */
        sRaceFxPending = 0;   /* consumed (or dropped if the restore refused) */
        sRaceReq = 0;

    } else if (sGhostMode == GHOST_RACING
               && sRaceMethod >= 0 && gTimerDisplayMode != sRaceMethod) {
        /* you changed the TIMING method mid-race (menu) -> the time comparison
           is no longer apples-to-apples, so ABORT the race. Clear sRaceMethod FIRST so
           the teardown keeps your NEW choice instead of restoring the parked one. */
        sRaceMethod = -1;
        ghost_on_level_reset();   /* stop the puppet + restore the world (abort) */

    } else if (sGhostMode == GHOST_RACING) {
        u32 gt = gGlobalTimer;
        /* Player drives the real Mario (NO injection here). Advance the render-only
           puppet one ghost-frame per logic frame — same gGlobalTimer-delta cadence
           as record/replay, so a lag frame freezes both together (frame parity) and
           a play_mode 3/4 warp (practice_main_update doesn't run) freezes the puppet
           with you. The puppet owns NO sim state, so this can't perturb your run. */
        if (gt != sPlayLastGt) {
            sPlayLastGt = gt;
            ghost_race_advance();
            ghost_render_pose();   /* copy puppet pose + DMA its anim (update phase) */
            ghost_race_sound();    /* synth the ghost's jump/land sounds (GHOST SOUND) */
            /* capture YOUR live run in parallel (same gt-delta cadence -> frame
               parity with the puppet). ghost_capture_frame writes the gGhost*2 buffers. */
            if (sRaceRec) ghost_capture_frame();
        }
        if (sRaceCamFree > 0) {
            /* keep the camera player-controlled through the spawn/intro (runs
               before update_camera each frame, so C-button input is processed). */
            extern void practice_race_free_camera(void);
            practice_race_free_camera();
            sRaceCamFree--;
        }
        /* the frame YOUR timer goes DONE -> evaluate the race. NO STAR (the timer
           stopped but you grabbed none -> you left via a pipe / pit / exit without it)
           = LOSE, paused immediately so the exit warp can't tear the race down first.
           WRONG STAR (a different star than the ghost's) = LOSE on a grace (the star
           dance plays). Else WIN/TIE/LOSE on time. sRaceMyStarBit was set at the
           exit-star grab one frame earlier (ghost_notify_star_grab). Death is separate
           (the WARP_OP_DEATH hook -> ghost_notify_death). */
        if (!active && sPrevActive && sResultQ == 0) {
            u16 myTime = (u16) gTimerAcc;
            if (sRaceMyStarBit == 0) {
                if (ghost_race_target_is_pipe()) {
                    /* Bug#2: PIPE ghost — leaving via the pipe (no star) IS the correct
                       finish, so compare time like a normal exit instead of "NO STAR". */
                    s32 kind = (myTime < sRecTimeFrames) ? 0
                               : (myTime == sRecTimeFrames) ? 1 : 2;
                    if (sRaceRec) sRecStars |= (1u << 7);  /* tag YOUR run as a PIPE run -> saveable */
                    ghost_offer_race_result(kind, myTime, 0);
                } else {
                    ghost_offer_race_result(2, myTime, 3);        /* LOSE, bailed (no star) */
                }
            } else {
                /* Bug#3: win only if you grabbed the ghost's ENTIRE target set
                   (e.g. a 100-coin+star ghost needs BOTH, not just the exit star). */
                s32 correct = (ghost_race_target_stars() & ~sRaceMyStars) == 0;
                s32 kind, reason;
                if (!ghost_cap_switch_pressed(gCurrLevelNum)) {
                    /* TOTWC/VCUTM -> grabbing the star is not enough; the cap
                       switch must also be pressed this run, else LOSE ("NO SWITCH").
                       COTMC + other levels have no gate (ghost_cap_switch_pressed=1). */
                    kind = 2; reason = 4;
                } else if (!correct) {
                    kind = 2; reason = 1;   /* WRONG STAR */
                } else {
                    kind = (myTime < sRecTimeFrames) ? 0
                           : (myTime == sRecTimeFrames) ? 1 : 2;
                    reason = 0;
                }
                ghost_offer_race_result(kind, myTime, reason);
            }
        }
        sRaceReq = 0;

    } else {
        /* ---- RECORD (IDLE / RECORDING) ------------------------------------ */
        /* Arm on the rising edge (inactive -> active) only, so a replay that
           ends while the timer is still active can't immediately re-arm and
           overwrite the recording. EXCEPTION: a fresh STAGE / STAR / LEVEL-select entry
           (gPracticeStageWarp) re-arms even WITHOUT a clean edge. Opening the menu
           mid-run freezes sPrevActive at 1 (ghost_update doesn't tick while the menu is
           open), and a SAME-level re-select (another act via Star Select, or re-picking
           the current stage) doesn't trip savestates_update's level-change hook — so
           sPrevActive stayed stale (=1) and recording wouldn't arm until a manual
           L-reset. The flag is set ONLY by a menu warp (never a replay-end), so the
           replay re-arm guard above still holds for replays. */
        if (!sRecActive && active && (!sPrevActive || gPracticeStageWarp)
            && sGhostMode == GHOST_IDLE) {
          /* Consume the one-shot UP FRONT so a settings-/location-blocked stage entry
             can't re-run this block every frame (the edge no longer self-limits it). */
          gPracticeStageWarp = 0;
          if (gResetMode == RESET_MODE_WARP) {
            /* L-RESET mode = WARP: a warp-reset entry is NOT a clean run start, so a
               ghost can't be recorded from it. Instead of silently doing nothing,
               warn once (CANNOT RECORD GHOST popup with the WARP reason) — exactly
               like the SETTINGS blocks. This fires on BOTH paths now: an L-reset
               (gPracticeStageWarp == 0) AND a STAGE-SELECT warp-in (gPracticeStageWarp
               == 1) — in WARP mode neither is a recordable clean start, so warn the
               player the instant the run begins (Bug#1). Switching the reset mode to
               LEVEL / STAR and re-entering records normally. Only warn when RECORD
               GHOST is on and the spot isn't a silent location block (castle / sub-area
               OTHER warp). */
            if (gGhostRecordOn && !ghost_record_location_blocked()) {
                ghost_offer_blocked(ghost_record_settings_block() | GBLK_WARP);
            }
          } else if (ghost_record_allowed()) {
            sStartOk         = ghost_startstate_save();
            sRecActive       = 1;
            sRecFrames       = 0;
            sEvtCount        = 0;    /* fresh area-event list (frame 0 seeds it) */
            sSndCount        = 0;    /* fresh Mario sound-event list for this run */
            sEvtLastLevel    = -1;
            sEvtLastArea     = -1;
            sLastGt          = gGlobalTimer - 1;   /* force frame 0 capture */
            sRecStartPrevBtn = sPrevBtn;           /* button before frame 0 */
            sRecCarryMask    = (u16) (sPrevBtn & ~GHOST_REC_BUFFER_BTNS);   /* filter held-over camera/chord, but BUFFER A/B/Z/R */
            sGhostMode       = GHOST_RECORDING;
            /* context for the .uhg header / warp-on-load */
            sRecLevel  = gCurrLevelNum;
            sRecArea   = gCurrAreaIndex;
            sRecAct    = gCurrActNum;
            sRecCourse = gCurrCourseNum;
            sRecNode   = (s16) gPracticeEntryNode;
            sRecArg    = (s16) gPracticeEntryArg;
            /* Ghost V11: GRABX collapses to XCAM in the STORED method (both stop the main
               timer at the same camera-X — GRABX only added the extra live grab-line). So a
               ghost's timing tag/header is only ever GRAB or XCAM, and a same-try race of a
               GRABX run locks XCAM. The live run is still TIMED under gTimerDisplayMode. */
            sRecMethod = (gTimerDisplayMode == TIMER_DISP_GRABX)
                         ? TIMER_DISP_XCAM : (s16) gTimerDisplayMode;
            sFromFile  = 0;   /* this is a live recording, not from a file */
            sRecStars  = 0;   /* reset the grabbed-star set for this run */
            /* B: snapshot the world-config the run is being played under, so the
               replay re-creates it. star count = Mario's loaded total (= savefile). */
            ghost_stage_capture(sRecStage);
            ghost_stage_resolve_live(sRecStage); /* pin live TTC clock / WDW water when STAGE = OFF */
            ghost_savefile_get(sRecSaveFile);   /* B: the run's active save file */
            sRecStarCount = (gMarioState != NULL) ? (u16) gMarioState->numStars : 0;
          } else if (gGhostRecordOn && !ghost_record_location_blocked()) {
            /* RECORD GHOST on + recordable spot, but a record-blocking SETTING is on
               -> warn once (CANNOT RECORD GHOST popup) instead of silently not
               recording. Only when RECORD GHOST is on (otherwise the player isn't
               trying to record, so no popup — e.g. a pure replay). Location blocks
               (castle / sub-area warp) stay silent. */
            ghost_offer_blocked(ghost_record_settings_block());
          }
        }

        if (sRecActive) {
            if (!active) {
                /* timer froze at the grab -> finalize; keep counts for display */
                sRecActive  = 0;
                sGhostMode  = GHOST_IDLE;
                sDispFrames = sRecFrames;   /* true recorded length (continuous) */
                sRecTimeFrames = (u16) gTimerAcc;   /* = the displayed final time (timer is reset to 0 at run start); the old (gTimerAcc - sStartAcc) was 1 frame short because record arms one tick after the timer starts */
                /* Bowser stage ended without a star grab -> it was the pipe exit */
                if (sRecStars == 0
                    && (sRecLevel == LEVEL_BITDW || sRecLevel == LEVEL_BITFS
                        || sRecLevel == LEVEL_BITS)) {
                    sRecStars |= (1u << 7);   /* PIPE */
                }
                {   /* TOTWC/VCUTM require BOTH the cap switch pressed AND a
                       star grabbed THIS run to be recordable -> else CANNOT RECORD
                       popup instead of the save offer. COTMC + all other levels:
                       no switch gate, save as before. */
                    s32 capMiss = 0;
                    if (!ghost_cap_switch_pressed(sRecLevel)) capMiss |= GBLK_CAPSW;
                    if (ghost_cap_stage_flag(sRecLevel) != 0 && sRecStars == 0) capMiss |= GBLK_CAPSTAR;
                    if (capMiss) {
                        ghost_offer_blocked(capMiss);   /* CANNOT RECORD GHOST popup */
                    } else {
                        ghost_offer_save();   /* A: offer to persist this run */
                    }
                }
            } else {
                u32 gt = gGlobalTimer;
                if (gt != sLastGt) {   /* one capture per logic frame */
                    sLastGt = gt;
                    ghost_capture_frame();
                }
            }
        }
    }

    sPrevBtn    = curBtn;
    sPrevActive = active;
}

/* ---------------------------------------------------------------------------
   START-pause tick (pause buffering). Called from practice_global_update when
   the game is in PLAY_MODE_PAUSED — the gameplay ghost_update is NOT reached
   there, but gGlobalTimer keeps advancing and the controller is still read. We
   run on the same gGlobalTimer delta so the pause frames are part of the SAME
   stream: capturing/injecting Mario's held inputs during the pause reproduces
   pause-buffering exactly (the player still sees the pause screen). The practice
   RTA timer is frozen during a pause, so it is untouched — only the input stream
   advances. Runs before play_mode_paused reads the controller (global update is
   the level-script entry detour), so an injected input drives the pause/unpause.
   --------------------------------------------------------------------------- */
void ghost_pause_tick(void) {
    u32 gt;
    if (!gGhostsEnabled) return;
    gt = gGlobalTimer;
    if (sGhostMode == GHOST_RECORDING && sRecActive) {
        if (gt != sLastGt) { sLastGt = gt; ghost_capture_frame(); }
    } else if (sGhostMode == GHOST_REPLAYING) {
        if (gt != sPlayLastGt) {
            sPlayLastGt = gt;
            if (sPlayIdx >= sRecFrames) {
                sGhostMode = GHOST_IDLE;
                ghost_world_unapply();   /* B: restore the user's STAGE settings */
                ghost_offer_replay();    /* offer REPLAY? after a ~1 s grace */
            } else {
                ghost_inject_input(&gGhostInput[sPlayIdx]);
                sPlayIdx++;
            }
        }
    }
}

/* Star/key grab during a recording (called from the collect hook). Records which
   star the run grabbed for the .uhg header / browser classification: bit (act-1)
   for an exit star act 1-6, bit 6 for a 100-coin / no-exit star. A 100-coin run
   that then grabs a real star sets both bits (e.g. "4+7"). */
/* starIndex = the GRABBED star object's own index ((oBhvParams >> 24) & 0x1F):
   0-5 = the six acts, 6 = the 100-coin star. (NOT gCurrActNum — that's the act the
   player selected/warped to, which is forced to 1 on a menu warp.) */
void ghost_notify_star_grab(s32 starIndex, s32 noExit) {
    /* during a RACE, YOUR star grab is what finishes (or fails) the run. */
    if (sGhostMode == GHOST_RACING) {
        s32 bowser = GHOST_IS_BOWSER(gCurrLevelNum);
        u32 myBit  = bowser ? (1u << 0)
                     : (starIndex >= 0 && starIndex <= 5) ? (1u << starIndex)
                     : (1u << 6);
        /* Bug#3: accumulate EVERY star you grab this race (acts + 100-coin) so the
           win check can require the ghost's FULL set, not just one of its stars. */
        sRaceMyStars |= myBit;
        /* record THIS grab into YOUR parallel race-recording's star set (the .uhg
           header stars + the "saveable" gate), exactly like a normal recording would —
           even an intermediate 100-coin grab on the way to the exit star is kept. */
        if (sRaceRec) sRecStars |= myBit;
        if (noExit && !bowser) {
            /* No-exit grab (100-coin / secret): the timer never goes DONE, so finish
               HERE — but ONLY if the ghost's run also ended on a no-exit star. An
               intermediate 100-coin grab on the way to an exit star (the ghost did the
               exit star) is ignored so you keep racing. Wrong no-exit star = LOSE.
               (Bowser stages no longer take this path: timer_notify_grab now stops the
               timer on the stage star, so the run finishes on the timer-DONE edge with
               the correct displayed end-time — handled by the exit-star branch below.) */
            if (sResultQ == 0 && ghost_race_noexit_target()) {
                u16 myTime  = (u16) gTimerAcc;
                /* Bug#3: win only if you grabbed the ghost's ENTIRE target set. */
                s32 correct = (ghost_race_target_stars() & ~sRaceMyStars) == 0;
                s32 kind    = !correct ? 2
                              : (myTime < sRecTimeFrames) ? 0
                              : (myTime == sRecTimeFrames) ? 1 : 2;
                ghost_offer_race_result(kind, myTime, correct ? 0 : 1);
            }
        } else {
            /* Exit star: the run ends now (you leave the level). Record which star so
               the timer-DONE edge — which holds the final XCAM/GRAB time — does the
               correct-star + time compare. */
            sRaceMyStarBit = myBit;
        }
        return;
    }
    if (sGhostMode != GHOST_RECORDING) return;
    /* Bowser stages: the stage star is the run-end grab. timer_notify_grab now
       stops the timer like a real exit star, so we DON'T finalize here — just mark
       the run "STAR" (the browser shows STAR/PIPE for these levels) and let the
       timer-DONE edge in ghost_update finalize on the displayed end-time, exactly
       like every other star (GRAB/XCAM/GRABX captured correctly per mode). The
       PIPE-exit path is finalized by the same DONE edge via timer_notify_fade. */
    if (gCurrLevelNum == LEVEL_BITDW || gCurrLevelNum == LEVEL_BITFS
        || gCurrLevelNum == LEVEL_BITS) {
        sRecStars |= (1u << 0);   /* STAR (set before the DONE edge -> not tagged PIPE) */
        return;
    }
    if (starIndex >= 0 && starIndex <= 5) {
        sRecStars |= (1u << starIndex);   /* the actual grabbed act */
    } else {
        sRecStars |= (1u << 6);           /* 100-coin / 7th slot */
    }
}

/* Capture a Mario SFX during recording so the render-only race ghost can replay the
   run's REAL sounds. Called from the play_sound source gate (hook_shims.c) for every
   sound; keep only the Mario banks (ACTION/MOVING/VOICE = (bits>>28)&0xF <= 2), tagged
   with the current rec-frame. Sparse + tiny; drops further events past the cap. */
void ghost_notify_sound(s32 soundBits) {
    u32 bank;
    /* Capture either a normal recording (GHOST_RECORDING) or a parallel race-recording
       (sRaceRec, sGhostMode == GHOST_RACING). */
    if (sRaceSndReplaying) return;   /* opponent's own replayed SFX — not yours */
    if (!((sGhostMode == GHOST_RECORDING && sRecActive) || sRaceRec) || soundBits == 0) return;
    bank = ((u32) soundBits >> 28) & 0xF;
    if (bank > SOUND_BANK_VOICE) return;            /* not one of Mario's banks (0/1/2) */
    if (sRaceRec) {
        /* YOUR race-run's sounds -> gGhostSndEvt2 / sRaceSnd, leaving the opponent's
           gGhostSndEvt + the LIVE sSndCount (read by ghost_race_sound) untouched. */
        if (sRaceSnd >= GHOST_SNDEVT_MAX) return;
        gGhostSndEvt2[sRaceSnd].frame = (u32) sRecFrames;
        gGhostSndEvt2[sRaceSnd].bits  = (u32) soundBits;
        sRaceSnd++;
        return;
    }
    if (sSndCount >= GHOST_SNDEVT_MAX) return;
    gGhostSndEvt[sSndCount].frame = sRecFrames;
    gGhostSndEvt[sSndCount].bits  = (u32) soundBits;
    sSndCount++;
}

/* Cancel a live RECORDING — the practice menu opening (DPAD-down) and a savestate
   load both invalidate the in-progress run, so the recording is dropped. A REPLAY
   is deliberately left alone (it keeps playing). No-op if not recording. */
void ghost_abort_record(void) {
    if (sGhostMode == GHOST_RECORDING) {
        sRecActive = 0;
        sGhostMode = GHOST_IDLE;
    }
    /* NB: a live REPLAY is deliberately left running here (menu-open doesn't stop
       it), so the STAGE override is NOT torn down — that happens when the replay
       finishes or the level is reset (ghost_on_level_reset / the IDLE finish). */
}

/* ABORT a live RACE because something invalidated its world / comparison —
   a savestate LOAD, or a menu change to a race-relevant setting (STAGE / SaveFile /
   DEFINE COIN / DEFINE RED). Mirror of the mid-race timing-method-change abort in
   ghost_update: tear down the puppet + restore the user's STAGE settings + give the
   timing method back. No-op if not racing (Customize/Timer/Ghost settings, which
   don't reach here, never abort). */
void ghost_abort_race(void) {
    if (sGhostMode == GHOST_RACING || sGhostMode == GHOST_RACE_SETUP) {
        ghost_on_level_reset();   /* stop the puppet + restore the world (abort) */
    }
}

/* Cancel a LIVE replay because the user warped away (level/star select) while it
   was playing — without this the playback kept injecting into the freshly warped
   level. NOT for the file-replay's OWN levelsel warp: that path sets sGhostMode
   IDLE + sPendingReplay before warping, so the guard below leaves it alone.

   Do a FULL reset (same as a level reset), not just stop the playback: when the
   user re-selects the SAME level the replay was in, savestates_update does NOT
   fire its level-change hook (gCurrLevelNum is unchanged) -> ghost_on_level_reset
   never runs -> stale replay state (offer queues, sPrevActive, the loaded ghost
   buffer, the STAGE override) would block a clean record re-arm. Resetting here
   makes the same-level case identical to a different-level warp, so recording
   re-arms instantly on the fresh entry (gPracticeStageWarp was just set by the
   PWARP_LEVELSEL caller). */
void ghost_abort_replay(void) {
    if (!sPendingReplay
        && (sGhostMode == GHOST_REPLAYING || sGhostMode == GHOST_REPLAY_LOAD
            || sGhostMode == GHOST_RACING || sGhostMode == GHOST_RACE_SETUP)) {
        ghost_on_level_reset();   /* warp away during a race aborts it too */
    }
}

/* ---------------------------------------------------------------------------
   Post-run SAVE flow (A). Driven once per game-loop from practice_global_update
   (so it ticks in every play mode, including the star-grab cutscene), EXCEPT
   while the practice menu is open. Phase 1 counts down the grace; phase 2 is the
   "SAVE GHOST?" prompt, during which practice_is_paused freezes the game.
   --------------------------------------------------------------------------- */
s32 ghost_prompt_active(void) {
    return (sSaveQ == 2 || sReplayQ == 2 || sBlockedQ == 2 || sResultQ == 2 || sSdDiagQ);
}

/* GHOSTS > SD TEST action: probe the entire offline SD path and pop the diagnostic.
   sc64_sd_selftest hits the raw SD HW directly (bypasses the CONNECTION gate), so
   "SD HW OK but MOUNT FAIL" pinpoints CONNECTION=EMU; a raw-HW failure points at the
   card/reader. The popup shows after the menu closes (ghost_prompt_active freezes). */
void ghost_sd_test_run(void) {
    GfsEntry *list = (GfsEntry *) gGhostPlayback;
    s32 cap = (s32) (GHOST_PLAYBACK_CAP / sizeof(GfsEntry));
    s32 total = 0;
    if (cap > 256) cap = 256;
    {   /* raw init + a 1-sector test read of LBA 0, capturing the exact codes */
        u8 *sec = (u8 *) gGhostPlayback;   /* 512B scratch (reused as the dir list below) */
        sSdDiagInitErr = sc64_sd_init();
        sSdDiagReadErr = (sSdDiagInitErr == SC64_SD_OK) ? sc64_sd_read(0u, 1u, sec) : -999;
        sSdDiagSd = (sSdDiagInitErr != SC64_SD_OK)  ? SC64_SD_TEST_INIT_FAIL
                  : (sSdDiagReadErr != SC64_SD_OK)  ? SC64_SD_TEST_READ_FAIL
                  : ((sec[510] != 0x55 || sec[511] != 0xAA) ? SC64_SD_TEST_NO_SIG
                                                            : SC64_SD_TEST_OK);
    }
    sSdDiagUsb     = sc64_usb_present();
    sSdDiagBackend = gGhostBackend;
    sSdDiagOnline  = gGhostOnline;
    sSdDiagMount   = (gfs_mount() == GFS_OK);
    sSdDiagCount   = -1;
    if (sSdDiagMount && gfs_list_dir(GHOST_DIR_ABS, list, cap, &total) == GFS_OK) {
        sSdDiagCount = total;
    }
    sSdDiagHold = 10;   /* swallow the A that closed the menu */
    sSdDiagQ    = 1;
}

/* Instantly drop every ghost popup (RACE RESULT / SAVE GHOST? / REPLAY? / CANNOT
   RECORD) AND its grace countdown. Called the moment L-reset is pressed so a
   pending WIN/LOSE result can't linger into the next try (Bug#1). The full race
   teardown still happens in ghost_on_level_reset when the reset warp fires. */
void ghost_cancel_prompts(void) {
    sResultQ = 0; sResultDelay = 0;
    sSaveQ   = 0; sSaveDelay   = 0;
    sReplayQ = 0; sReplayDelay = 0;
    sBlockedQ = 0; sBlockedDelay = 0;
    sSdDiagQ = 0;
}

/* YES/NO popup input: DPAD-L/R OR the analog stick (edge-triggered) move the cursor
   (0 = YES/left, 1 = NO/right); A confirms, B cancels. Returns 0 = A, 1 = B, -1 = none. */
/* popup SFX (same sounds as the practice menu) */
static void ghost_popup_sfx(s32 soundBits) { play_sound(soundBits, gGlobalSoundSource); }

static s32 ghost_popup_input(s32 *sel) {
    u16 p   = (u16) gPlayer1Controller->buttonPressed;
    s16 sx  = gPlayer1Controller->stickX;
    s32 old = *sel;
    /* High threshold (48) so resting STICK DRIFT can't silently flip the cursor to
       NO — that made A save "NO" = nothing written. Only a deliberate push counts. */
    s32 dir = (sx < -48) ? -1 : (sx > 48) ? 1 : 0;
    if (p & L_JPAD) *sel = 0;
    if (p & R_JPAD) *sel = 1;
    if (dir != 0 && dir != sPopStickDir) *sel = (dir < 0) ? 0 : 1;   /* fresh stick push */
    sPopStickDir = dir;
    if (*sel != old) ghost_popup_sfx(SOUND_MENU_CHANGE_SELECT);      /* scroll sound */
    if (p & A_BUTTON) return 0;
    if (p & B_BUTTON) return 1;
    return -1;
}

/* run the RACE AGAIN choice that was deferred behind the post-race SAVE flow.
   1 = race again (warp back in), 2 = end the race (teardown). Mirrors the actions the
   result popup used to take directly, now run AFTER the save question is answered. */
static void ghost_race_post_save_exec(void) {
    s32 again = sRacePostSave;
    sRacePostSave  = 0;
    sSaveIsRace    = 0;
    sRaceSaveReady = 0;
    if (again == 1) {
        ghost_popup_sfx(SOUND_MENU_MARIO_CASTLE_WARP2);
        ghost_request_race();    /* re-race (file: warps back in; same-try: direct restore) */
    } else if (again == 2) {
        ghost_popup_sfx(SOUND_MENU_PAUSE);
        ghost_on_level_reset();  /* end the race cleanly -> normal Mario, normal L-reset */
    }
}

/* the user just answered RACE AGAIN? (raceAgain: 1 = YES, 0 = NO). If your
   parallel race-run is saveable, run the SAVE flow FIRST — autosave on ALWAYS, or a
   SAVE GHOST? prompt on MANUAL — and only THEN carry out the race-again choice. With no
   saveable run (death / no-star bail), carry out the choice immediately. */
static void ghost_race_begin_save(s32 raceAgain) {
    sRacePostSave = raceAgain ? 1 : 2;
    if (sRaceSaveReady) {
        sSaveIsRace = 1;
        if (gGhostSaveMode == GHOST_SAVE_ALWAYS) {
            gGhostSaveRes = ghost_file_save(ghost_save_path());   /* autosave the race-run */
            ghost_race_post_save_exec();
        } else {
            sSaveSel = 0;            /* default highlight = YES */
            sSaveQ   = 2;            /* MANUAL: straight to the SAVE GHOST? prompt (no grace) */
        }
    } else {
        ghost_race_post_save_exec();
    }
}

void ghost_save_flow_tick(void) {
    ghost_mbx_tick();             /* EMU plugin-bridge async request poll */
    ghost_block_save_persist();   /* B: also clear the dirty flag in pause/cutscene modes */
    if (!gGhostsEnabled) { sSaveQ = 0; sReplayQ = 0; sBlockedQ = 0; sSdDiagQ = 0; return; }

    /* SD DIAGNOSTIC popup (GHOSTS > SD TEST) — top priority; A/B dismisses after a
       short hold so the A that closed the menu doesn't instantly drop it. */
    if (sSdDiagQ) {
        u16 p;
        if (sSdDiagHold > 0) { sSdDiagHold--; return; }
        p = (u16) gPlayer1Controller->buttonPressed;
        if (p & (A_BUTTON | B_BUTTON)) { ghost_popup_sfx(SOUND_MENU_PAUSE); sSdDiagQ = 0; }
        return;
    }

    /* CANNOT RECORD GHOST — highest priority. Phase 1: ~1 s grace after the run
       start (so it doesn't slam up the instant you move); phase 2: the popup. */
    if (sBlockedQ == 1) {
        if (sBlockedDelay > 0) sBlockedDelay--;
        if (sBlockedDelay == 0) sBlockedQ = 2;
        return;
    }
    if (sBlockedQ == 2) {                     /* dismiss with A / B */
        u16 p = (u16) gPlayer1Controller->buttonPressed;
        if (p & (A_BUTTON | B_BUTTON)) { ghost_popup_sfx(SOUND_MENU_PAUSE); sBlockedQ = 0; }
        return;
    }

    /* SAVE GHOST? */
    if (sSaveQ == 1) {                       /* grace countdown */
        if (sSaveDelay > 0) sSaveDelay--;
        if (sSaveDelay > 0) return;
        if (gGhostSaveMode == GHOST_SAVE_ALWAYS) {
            gGhostSaveRes = ghost_file_save(ghost_save_path());  /* autosave */
            sSaveQ = 0;                       /* existing SAVE OK overlay reports */
        } else {
            sSaveQ = 2;                       /* MANUAL: pop the prompt */
        }
        return;
    }
    if (sSaveQ == 2) {                        /* prompt input */
        s32 act = ghost_popup_input(&sSaveSel);
        s32 done = 0;
        if (act == 0) {                       /* A = confirm selection */
            if (sSaveSel == 0) {
                gGhostSaveRes = ghost_file_save(ghost_save_path());
                ghost_popup_sfx(SOUND_MENU_MARIO_CASTLE_WARP2);   /* SM64 "save" sound */
            } else {
                ghost_popup_sfx(SOUND_MENU_PAUSE);                /* NO */
            }
            sSaveQ = 0;
            done = 1;
        } else if (act == 1) {                /* B = discard (quick NO) */
            ghost_popup_sfx(SOUND_MENU_PAUSE);
            sSaveQ = 0;
            done = 1;
        }
        /* a RACE save was answered -> now carry out the deferred RACE AGAIN choice
           (re-race or end). For a normal post-run save, sSaveIsRace is 0 -> no-op. */
        if (done && sSaveIsRace) ghost_race_post_save_exec();
        return;
    }

    /* REPLAY? (after a replay finished; only reached once the SAVE flow is idle) */
    if (sReplayQ == 1) {                      /* grace countdown (~1 s after end time) */
        if (sReplayDelay > 0) sReplayDelay--;
        if (sReplayDelay > 0) return;
        sReplayQ = 2;
        return;
    }
    if (sReplayQ == 2) {
        s32 act = ghost_popup_input(&sReplaySel);
        if (act == 0 && sReplaySel == 0) {    /* A on YES = replay again */
            sReplayQ = 0;
            ghost_popup_sfx(SOUND_MENU_MARIO_CASTLE_WARP2);
            ghost_request_replay();
        } else if (act == 0 || act == 1) {    /* A on NO, or B = ABORT the replay */
            /* Same as the race result: NO ends it cleanly (drop the tint + world
               override), so you're a normal Mario and L does a NORMAL L-reset instead
               of replaying again. */
            ghost_popup_sfx(SOUND_MENU_PAUSE);
            ghost_on_level_reset();
        }
        return;
    }

    /* RACE RESULT: WIN/TIE/LOSE + "RACE AGAIN?". YES re-runs the same race
       (ghost_request_race warps back in); NO lets the normal course-exit proceed. */
    if (sResultQ == 1) {                      /* grace countdown (~1 s after the grab) */
        if (sResultDelay > 0) sResultDelay--;
        if (sResultDelay > 0) return;
        sResultQ = 2;
        return;
    }
    if (sResultQ == 2) {
        s32 act = ghost_popup_input(&sResultSel);
        if (act == 0 && sResultSel == 0) {    /* A on YES = race again */
            /* don't re-race yet — if your run is saveable, the SAVE flow runs
               first (autosave on ALWAYS, SAVE GHOST? prompt on MANUAL), THEN the re-race.
               With nothing to save it re-races immediately (old behaviour). */
            sResultQ = 0;
            ghost_race_begin_save(1);
        } else if (act == 0 || act == 1) {    /* A on NO, or B = end the race */
            /* NO ends the race cleanly (teardown -> normal Mario, normal L-reset). Same
               two-step: a saveable run still gets the SAVE flow before the teardown. */
            sResultQ = 0;
            ghost_race_begin_save(0);
        }
        return;
    }
}

/* frames -> "M:SS.CC" / "S.CC" time string (same format as the ghost browser). */
static void ghost_fmt_time(u16 frames, char *out) {
    u32 cs  = (u32) frames * 100u / 30u;
    u32 tot = cs / 100, cc = cs % 100, mins = tot / 60, sec = tot % 60;
    s32 k = 0;
    char sepMin, sepSec;
    /* always show minutes (all fonts); MARIO 64 uses slide-timer ' " separators */
    if (gPgfxStyle == PGFX_STYLE_SM64) { sepMin = '\''; sepSec = '"'; }
    else                               { sepMin = ':';  sepSec = '.'; }
    if (mins >= 10) out[k++] = (char) ('0' + (mins / 10) % 10);
    out[k++] = (char) ('0' + mins % 10);
    out[k++] = sepMin;
    out[k++] = (char) ('0' + sec / 10);
    out[k++] = (char) ('0' + sec % 10);
    out[k++] = sepSec;
    out[k++] = (char) ('0' + cc / 10);
    out[k++] = (char) ('0' + cc % 10);
    out[k]   = '\0';
}

/* "SAVE GHOST?" popup — dimmed background + centered prompt in the user's chosen
   CUSTOMIZE font color/style (pgfx_str uses gHudColPreset/gPgfxStyle on its own;
   we deliberately do NOT force white here). Drawn from practice_main_render. */
void ghost_prompt_render(void) {
    s32 cx = PRACTICE_SCREEN_W / 2;

    /* SD DIAGNOSTIC (GHOSTS > SD TEST): full offline-SD-path readout. The key tell:
       SD HW OK + FAT MOUNT FAIL => CONNECTION is EMU (mount is backend-gated, the raw
       HW selftest is not). FILES counts ALL .uhg in the dir (not just v11). */
    if (sSdDiagQ) {
        const char *q;
        s32 xL = cx - 84;
        s32 y = 196;
        gPgfxLegacyText = 1;
        create_dl_ortho_matrix();
        shade_screen();
        pgfx_begin();
        q = "SD DIAGNOSTIC";
        pgfx_str((PRACTICE_SCREEN_W - pgfx_strw(q)) / 2, y, q); y -= 22;
        q = sSdDiagUsb ? "SC64 CART:  YES" : "SC64 CART:  NO";
        pgfx_str(xL, y, q); y -= 16;
        q = (sSdDiagBackend == GHOST_BACKEND_EMU) ? "CONNECTION: EMU" : "CONNECTION: N64";
        pgfx_str(xL, y, q); y -= 16;
        q = sSdDiagOnline ? "ONLINE:     ON" : "ONLINE:     OFF";
        pgfx_str(xL, y, q); y -= 16;
        if (sSdDiagSd == SC64_SD_TEST_OK)             q = "SD HW:      OK";
        else if (sSdDiagSd == SC64_SD_TEST_INIT_FAIL) q = "SD HW:      NOINIT";
        else if (sSdDiagSd == SC64_SD_TEST_READ_FAIL) q = "SD HW:      NOREAD";
        else if (sSdDiagSd == SC64_SD_TEST_NO_SIG)    q = "SD HW:      NOFAT";
        else                                          q = "SD HW:      ?";
        pgfx_str(xL, y, q); y -= 16;
        pgfx_str(xL, y, "INIT:");
        pgfx_int(xL + 6 * PGFX_SP, y, sSdDiagInitErr);
        pgfx_str(xL + 11 * PGFX_SP, y, "READ:");
        pgfx_int(xL + 17 * PGFX_SP, y, sSdDiagReadErr); y -= 16;
        q = sSdDiagMount ? "FAT MOUNT:  OK" : "FAT MOUNT:  FAIL";
        pgfx_str(xL, y, q); y -= 16;
        pgfx_str(xL, y, "FILES:");
        if (sSdDiagCount >= 0) pgfx_int(xL + 8 * PGFX_SP, y, sSdDiagCount);
        else                   pgfx_str(xL + 8 * PGFX_SP, y, "-");
        y -= 20;
        q = "A: OK";
        pgfx_str((PRACTICE_SCREEN_W - pgfx_strw(q)) / 2, y, q);
        pgfx_end();
        gPgfxLegacyText = 0;
        return;
    }

    /* CANNOT RECORD GHOST — "MAKE SURE THAT:" + one line per setting that is
       currently WRONG (dynamic: only the failing conditions are listed) + "A: OK". */
    if (sBlockedQ == 2) {
        const char *q;
        s32 y = 176;
        gPgfxLegacyText = 1;
        create_dl_ortho_matrix();
        shade_screen();
        pgfx_begin();
        q = "CANNOT RECORD GHOST";
        pgfx_str((PRACTICE_SCREEN_W - pgfx_strw(q)) / 2, y, q); y -= 24;
        q = "MAKE SURE THAT:";
        pgfx_str((PRACTICE_SCREEN_W - pgfx_strw(q)) / 2, y, q); y -= 22;
        if (sBlockedWhy & GBLK_SAVESTATE) { q = "RESTART EMU: SAVESTATE USED"; pgfx_str((PRACTICE_SCREEN_W - pgfx_strw(q)) / 2, y, q); y -= 16; }
        if (sBlockedWhy & GBLK_NODLL)   { q = "GHOST BRIDGE DLL REQUIRED"; pgfx_str((PRACTICE_SCREEN_W - pgfx_strw(q)) / 2, y, q); y -= 16; }
        if (sBlockedWhy & GBLK_WARP)    { q = "RESET MODE: LEVEL/STAR"; pgfx_str((PRACTICE_SCREEN_W - pgfx_strw(q)) / 2, y, q); y -= 16; }
        if (sBlockedWhy & GBLK_CAPSET)  { q = "CAP SWITCH: UNPRESS / PRAC"; pgfx_str((PRACTICE_SCREEN_W - pgfx_strw(q)) / 2, y, q); y -= 16; }
        if (sBlockedWhy & GBLK_CAPSW)   { q = "PRESS THE CAP SWITCH"; pgfx_str((PRACTICE_SCREEN_W - pgfx_strw(q)) / 2, y, q); y -= 16; }
        if (sBlockedWhy & GBLK_CAPSTAR) { q = "GRAB THE STAR";        pgfx_str((PRACTICE_SCREEN_W - pgfx_strw(q)) / 2, y, q); y -= 16; }
        if (sBlockedWhy & GBLK_TIMER)   { q = "TIMER IS: ON";       pgfx_str((PRACTICE_SCREEN_W - pgfx_strw(q)) / 2, y, q); y -= 16; }
        if (sBlockedWhy & GBLK_DEFCOIN) { q = "DEFINE COIN IS: OFF"; pgfx_str((PRACTICE_SCREEN_W - pgfx_strw(q)) / 2, y, q); y -= 16; }
        if (sBlockedWhy & GBLK_DEFRED)  { q = "DEFINE RED IS: OFF";  pgfx_str((PRACTICE_SCREEN_W - pgfx_strw(q)) / 2, y, q); y -= 16; }
        if (sBlockedWhy & GBLK_SECTION) { q = "SECTION TIMER IS: ON"; pgfx_str((PRACTICE_SCREEN_W - pgfx_strw(q)) / 2, y, q); y -= 16; }
        if (sBlockedWhy & GBLK_TXT)     { q = "TXT IS: NONE";        pgfx_str((PRACTICE_SCREEN_W - pgfx_strw(q)) / 2, y, q); y -= 16; }
        q = "A: OK";
        pgfx_str((PRACTICE_SCREEN_W - pgfx_strw(q)) / 2, y - 6, q);
        pgfx_end();
        gPgfxLegacyText = 0;
        return;
    }

    /* RACE RESULT: colored WIN/TIE/LOSE header + GHOST / YOU times + RACE
       AGAIN? YES/NO. The header forces green/white/red (restored right after); the
       rest uses the user's CUSTOMIZE color like the other popups. */
    if (sResultQ == 2) {
        const char *hdr = (sResultKind == 0) ? "WIN" : (sResultKind == 1) ? "TIE" : "LOSE";
        const char *p, *q;
        char tb[12], line[24];
        s32 sr, sg, sb, k;
        gPgfxLegacyText = 1;
        create_dl_ortho_matrix();
        shade_screen();
        pgfx_begin();
        sr = gHudColR; sg = gHudColG; sb = gHudColB;
        if (sResultKind == 0)      { gHudColR = 0x30; gHudColG = 0xFF; gHudColB = 0x30; }  /* WIN green */
        else if (sResultKind == 1) { gHudColR = 0xFF; gHudColG = 0xFF; gHudColB = 0xFF; }  /* TIE white */
        else                       { gHudColR = 0xFF; gHudColG = 0x30; gHudColB = 0x30; }  /* LOSE red */
        pgfx_str((PRACTICE_SCREEN_W - pgfx_strw(hdr)) / 2, 160, hdr);
        /* why you lost when it isn't a plain time loss. The subtitle (in the LOSE
           colour) names it; a death / bail has no finish time, so the YOU line is DNF. */
        if (sResultReason != 0) {
            q = (sResultReason == 1) ? "WRONG STAR" : (sResultReason == 2) ? "DIED"
                : (sResultReason == 4) ? "NO SWITCH" : "NO STAR";
            pgfx_str((PRACTICE_SCREEN_W - pgfx_strw(q)) / 2, 150, q);
        }
        gHudColR = sr; gHudColG = sg; gHudColB = sb;
        ghost_fmt_time(sRecTimeFrames, tb);
        k = 0; for (p = "GHOST  "; *p; p++) line[k++] = *p; for (p = tb; *p; p++) line[k++] = *p; line[k] = '\0';
        pgfx_str((PRACTICE_SCREEN_W - pgfx_strw(line)) / 2, 138, line);
        if (sResultReason == 2 || sResultReason == 3) {  /* death / bail: no finish time */
            k = 0; for (p = "YOU    DNF"; *p; p++) line[k++] = *p; line[k] = '\0';
        } else {
            ghost_fmt_time(sMyTimeFrames, tb);
            k = 0; for (p = "YOU    "; *p; p++) line[k++] = *p; for (p = tb; *p; p++) line[k++] = *p; line[k] = '\0';
        }
        pgfx_str((PRACTICE_SCREEN_W - pgfx_strw(line)) / 2, 122, line);
        q = "RACE AGAIN?";
        pgfx_str((PRACTICE_SCREEN_W - pgfx_strw(q)) / 2, 100, q);
        pgfx_str(cx - 56, 84, "YES");
        pgfx_str(cx + 28, 84, "NO");
        pgfx_str((sResultSel == 0) ? (cx - 72) : (cx + 12), 84, ">");
        pgfx_end();
        gPgfxLegacyText = 0;
        return;
    }

    /* SAVE GHOST? / REPLAY? — title, the run's TIME, then YES/NO (dpad / A·B /
       analog stick). sRecTimeFrames holds the recorded run's display time (and is
       set from the .uhg header on a Load Ghost, so a file replay shows its time). */
    {
        const char *q;
        s32 sel;
        char tbuf[12];
        if (sSaveQ == 2)        { q = gGhostOnline ? "UPLOAD GHOST?" : "SAVE GHOST?"; sel = sSaveSel; }
        else if (sReplayQ == 2) { q = "REPLAY?";     sel = sReplaySel; }
        else return;
        gPgfxLegacyText = 1;                   /* per-glyph path (game is paused) */
        create_dl_ortho_matrix();
        shade_screen();
        pgfx_begin();
        pgfx_str((PRACTICE_SCREEN_W - pgfx_strw(q)) / 2, 134, q);
        /* a race-run save shows YOUR finish time (sMyTimeFrames); sRecTimeFrames
           still holds the OPPONENT's time during a race, so don't use it here. */
        ghost_fmt_time(sSaveIsRace ? sMyTimeFrames : sRecTimeFrames, tbuf);
        pgfx_str((PRACTICE_SCREEN_W - pgfx_strw(tbuf)) / 2, 116, tbuf);
        pgfx_str(cx - 56, 100, "YES");
        pgfx_str(cx + 28, 100, "NO");
        pgfx_str((sel == 0) ? (cx - 72) : (cx + 12), 100, ">");
        pgfx_end();
        gPgfxLegacyText = 0;
    }
}

/* Buffer reset on the same sites as savestates (L-reset / level change /
   star-select / warp) — called from savestates_on_level_reset. */
void ghost_on_level_reset(void) {
    sRecActive   = 0;
    sRecFrames   = 0;
    sEvtCount    = 0;   /* drop the in-progress area-event list with the run */
    sEvtLastLevel = -1;
    sEvtLastArea  = -1;
    sSndCount    = 0;   /* ...and the Mario sound-event list */
    sLastGt      = 0;
    sStartOk     = 0;
    sDesyncFrame = -1;
    sPrevActive  = 0;
    sGhostMode   = GHOST_IDLE;
    sSaveQ       = 0;   /* a level change / L-reset drops a pending save offer */
    sReplayQ     = 0;   /* ...and a pending REPLAY? offer */
    sResultQ     = 0;   /* ...and a pending RACE result popup */
    sBlockedQ    = 0;   /* ...and a pending CANNOT RECORD popup */
    sTintHold    = 0;   /* warped out of the level -> drop the held ghost look */
    /* drop any parallel race-recording + its pending post-race save flow. (A
       re-race re-arms sRaceRec fresh in RACE_SETUP, so both runs restart together.) */
    sRaceRec       = 0;
    sRaceSaveReady = 0;
    sRacePostSave  = 0;
    sSaveIsRace    = 0;
    ghost_race_stop();  /* stop the race puppet (L-reset / level change / warp).
                           sRaceReq is left alone — it must survive the warp INTO a
                           race ghost (sPendingReplay), exactly like the replay path. */
    /* race over -> give the user's TIMING method back. The change-abort path
       sets sRaceMethod = -1 BEFORE getting here, so a deliberate mid-race change keeps
       its new value; every other end (finish / L-reset / warp out) restores yours. */
    if (sRaceMethod >= 0) { gTimerDisplayMode = sUserMethod; }
    sRaceMethod = -1;
    /* B: restore the user's STAGE settings when the ghost's world is torn down —
       but NOT during the warp INTO a file ghost (sPendingReplay), which fires this
       reset on the way in and must keep the override for the fresh level load. */
    if (!sPendingReplay) ghost_world_unapply();
}

/* ---------------------------------------------------------------------------
   Overlay (top-left; pgfx Y is 0 = bottom, so y=200 is near the top).
   RECORDING -> "G REC <timerframes>"; after a run -> "G <timerframes>";
   REPLAYING -> "G PLAY <idx>/<total>"; on desync -> "G DESYNC <frame>".
   --------------------------------------------------------------------------- */
void ghost_render(s32 *br_y) {
    (void) br_y;
    if (!gGhostsEnabled) return;
    if (!gGhostHud) return;   /* GHOST HUD off -> no G REC/G RACE/SAVE OK/LOAD OK overlay */

    if (gGhostSdStatus != 0) {
        const char *m = "SD ?";
        if (gGhostSdStatus == SC64_SD_TEST_OK)        m = "SD OK";
        else if (gGhostSdStatus == SC64_SD_TEST_INIT_FAIL) m = "SD NOINIT";
        else if (gGhostSdStatus == SC64_SD_TEST_READ_FAIL) m = "SD NOREAD";
        else if (gGhostSdStatus == SC64_SD_TEST_NO_SIG)    m = "SD NOFAT";
        pgfx_str(8, 188, m);
        if (gGhostFsCount == -1) {
            pgfx_str(8 + 10 * PGFX_SP, 188, "FS FAIL");
        } else if (gGhostFsCount >= 0) {
            pgfx_str(8 + 10 * PGFX_SP, 188, "FS");
            pgfx_int(8 + 13 * PGFX_SP, 188, gGhostFsCount);
        }
    }
    if (gGhostWrStatus != 0) {
        pgfx_str(8, 176, gGhostWrStatus == 1 ? "WRITE OK" : "WRITE FAIL");
        if (gGhostWrStatus != 1) pgfx_int(8 + 11 * PGFX_SP, 176, gGhostWrStatus);
    }
    if (gGhostSaveRes != 99) {
        pgfx_str(8, 164, gGhostSaveRes == 0 ? "SAVE OK" : "SAVE FAIL");
        if (gGhostSaveRes != 0) pgfx_int(8 + 10 * PGFX_SP, 164, gGhostSaveRes);
    }
    if (gGhostLoadRes != 99) {
        pgfx_str(8, 152, gGhostLoadRes == 0 ? "LOAD OK" : "LOAD FAIL");
        if (gGhostLoadRes != 0) pgfx_int(8 + 10 * PGFX_SP, 152, gGhostLoadRes);
    }

    if (sDesyncFrame >= 0) {
        pgfx_str(8, 200, "G DESYNC");
        pgfx_int(8 + 9 * PGFX_SP, 200, sDesyncFrame);
        return;
    }
    if (sGhostMode == GHOST_REPLAY_LOAD || sGhostMode == GHOST_REPLAYING) {
        pgfx_str(8, 200, "G PLAY");
        pgfx_int(8 +  7 * PGFX_SP, 200, (s32) sPlayIdx);
        pgfx_int(8 + 12 * PGFX_SP, 200, (s32) sRecFrames);
    } else if (sGhostMode == GHOST_RACE_SETUP || sGhostMode == GHOST_RACING) {
        /* race puppet readout. idx/frames = how far the ghost has advanced
           (clamps at the last pose when it finishes its run). */
        pgfx_str(8, 200, "G RACE");
        pgfx_int(8 +  7 * PGFX_SP, 200, (s32) ghost_race_idx());
        pgfx_int(8 + 12 * PGFX_SP, 200, (s32) ghost_race_frames());
    } else if (sGhostMode == GHOST_RECORDING) {
        /* show the continuous stream length (logic frames) — does NOT reset on a
           sub-area transition, unlike the per-section timer count. */
        pgfx_str(8, 200, sStartOk ? "G REC" : "G REC?");
        pgfx_int(8 + 7 * PGFX_SP, 200, (s32) sRecFrames);
    } else if (sRecFrames > 0) {
        pgfx_str(8, 200, "G");
        pgfx_int(8 + 2 * PGFX_SP, 200, (s32) sDispFrames);
    }
}

#endif /* PRACTICE_ENABLE_GHOSTS */
#endif /* PRACTICE_ROM (VANILLA-PURE translation-unit gate) */
