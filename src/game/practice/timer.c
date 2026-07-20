#include "config.h"
#if PRACTICE_ROM
#if PRACTICE_ENABLE_TIMER

#include "timer.h"
#include "practice_gfx.h"
#if PRACTICE_ENABLE_HUD_REPOSITION
#include "hud_reposition.h"
#endif
#include "../../../include/sm64.h"
#include "../../../include/level_table.h"   /* LEVEL_BITDW/BITFS/BITS (ghost fade-stop) */
#include "../../../include/course_table.h"  /* COURSE_IS_MAIN_COURSE (RTA = 15 main stages only) */
#include "../level_update.h"                 /* WARP_OP_WARP_OBJECT (pipe-only run-stop) */

/*
 * ===========================================================================
 * Usamune-style 15 Hz practice timer.
 *
 * Architecture (from Usamune RE, reference/usamune/usamune_timer.c):
 *
 *   sFrameCtr -- countdown from 2 to 0; fires the 15 Hz tick at 0.
 *   sDelayCtr -- accumulation gate; set to 2 after a split event so
 *                 the display updates smoothly for 2 more frames.
 *   sAccLo -- master tick accumulator (time in 15 Hz units).
 *   sPrevFrame -- gGlobalTimer value at the previous tick, used to
 *                 compute per-tick delta (handles any lag correctly).
 *   sPosTable -- 64-slot Y-position visited table; first visit at a
 *                 slot triggers an automatic reset (mirrors Usamune).
 *   sSplitTimes-- u16[TIMER_SPLIT_COUNT] PB table, one entry per segment.
 *
 * Display conversion (confirmed from Usamune magic constants):
 *   cs_total = acc * 100 / 15
 *   minutes = cs_total / 6000
 *   seconds = (cs_total % 6000) / 100
 *   centi = cs_total % 100
 * ===========================================================================
 */

/* SM64 globals */
extern struct MarioState *gMarioState;
extern s16 get_dialog_id(void);   /* ingame_menu.c; DIALOG_NONE == -1 */
extern s8  gMenuState;            /* dialog state; 3 == MENU_STATE_DIALOG_CLOSING */
extern s32 gSavestateFreeze;      /* 1 while a load button is held (frozen) */
extern s16 gNextDialogPageStartStrIndex;  /* -1 on the last page of a box */
extern struct Controller *gPlayer3Controller; /* dialog reads this controller */
extern s16 gCurrLevelNum;
extern s16 gCurrAreaIndex;
extern s16 sCameraHUDStatus;   /* hud.c; CAM_STATUS_FIXED bit = the cutscene "X" */
#define CAM_STATUS_FIXED_BIT (1 << 2)   /* camera.h CAM_STATUS_FIXED */

extern u32 gNumVblanks;   /* main.c: real VI retraces (60 Hz NTSC / 50 Hz PAL) */
extern s16 gCurrCourseNum; /* area.c: current course (COURSE_NONE=0 in castle) */
extern s16 sCurrPlayMode;  /* level_update.c; ==2 (PLAY_MODE_PAUSED) during a START pause */
#define TIMER_PM_PAUSED 2  /* level_update.c PLAY_MODE_PAUSED */

/* Tree detection for the pole/tree split (object_helpers.c / behavior_data) */
extern s32 obj_has_behavior(struct Object *obj, const BehaviorScript *behavior);
extern const BehaviorScript bhvTree[];

/* ===========================================================================
   Public state
   =========================================================================== */

s32 gTimerMode        = TIMER_STOPPED;
u32 gTimerAcc         = 0;
u16 gTimerDisp1       = 0;   /* (minutes << 8) | seconds */
u8  gTimerDisp1Cs     = 0;
s32 gTimerEnabled     = 0;
s32 gTimerStopMode    = TIMER_STOP_GAB;
u32 gTimerGrabAcc     = 0;
u16 gTimerGrabDisp1   = 0;
u8  gTimerGrabDisp1Cs = 0;
s32 gTimerDisplayMode = TIMER_DISP_ALWAYS;
s32 gMiscAllUi        = 0;
s32 gMiscAct[MA_COUNT];
s32 gFadeTimerOn      = 0;
s32 gSectionTimerOn   = 0;   /* default OFF = reset on each new subarea */
s32 gRealtimerOn      = 0;   /* second line: pure VI wall-clock RTA */
s32 gRtaTimerOn       = 0;   /* third line: per-stage RTA from star-select */

/* ===========================================================================
   Private state
   =========================================================================== */

static u8  sFrameCtr;    /* counts down 2->1->0; fires tick at 0 */
static u8  sDelayCtr;    /* reserved for post-split smoothing */
static u8  sAnimCtr;     /* secondary display countdown */
/* sDeltaAcc/sDisp2/sDisp2Cs removed — dead write-only BSS (abandoned secondary display). */
static u8  sGrabSeen;    /* 1 after first star-dance frame detected */
static u8  sXcamSeen;    /* 1 after the frame following grab (XCAM frame) */
/* sPosTable removed — dead BSS (auto-reset-by-Y feature was never wired). */
static u16 sSplitTimes[TIMER_SPLIT_COUNT];

/* MISC timer flash: snapshot of the run time at an event, shown for a short
 * window (~0.3 s = 9 frames @30fps) over the main timer. */
#define MISC_FLASH_FRAMES 18      /* ~0.6 s @30fps */
static s32 sFlashFrames;  /* >0 while a MISC snapshot is being shown */
static u16 sFlashDisp;    /* packed (minutes<<8)|seconds snapshot */
static u8  sFlashCs;      /* centiseconds snapshot */
static u32 sPrevAction;   /* gMarioState->action last frame (edge detect) */
static s32 sPrevHurt;     /* gMarioState->hurtCounter last frame (self-hit) */
static u8  sDialogPaused; /* 1 while frozen by a dialog box (for resume lead) */
static u8  sDialogWasUp;  /* dialog box was already up last frame (freeze delay) */
static s32 sResumeHold;   /* frames to stay frozen after dismiss (negative lead) */
static u8  sMiscOff;      /* 1 after the run stops: no more MISC/fade flashes */
static u16 sXcamDisp;     /* xcam time (grab + 1 frame), for XCAM/GRABX display */
static u8  sXcamCs;
#define FLASH_1S 30   /* ~1 s @30fps: 100-coin star flash duration */

/* USAMUNE calibration: our 30 Hz IGT reads exactly one game frame faster than
 * Usamune at the star GRAB, so the GRAB time gets +1 to match. The XCAM time is
 * left UNCHANGED (xcam already matched). Applied per display mode: GRAB / ALWAYS
 * stop at the grab and read gTimerAcc (frozen display + recorded ghost time), so
 * gTimerAcc itself is bumped; XCAM / GRABX keep running to the camera-X with the
 * xcam end untouched, so only the grab capture (the line GRABX shows) is bumped. */
#define TIMER_STOP_OFFSET 1u

/* ===========================================================================
   Realtimer (second line) — a pure wall-clock RTA driven by gNumVblanks.
   Unlike the main timer it never freezes for lag, fades, area-loads or
   textboxes (gNumVblanks keeps retracing regardless), so it measures real
   elapsed time. It starts with the main timer (timer_start) and stops on the
   same event the main timer stops on, per the DISPLAY mode (GRAB / XCAM /
   GRABX), flashing for ~1 s on a 100-coin (no-exit) grab. The only pauses are
   the practice-tool ones: the menu being open and a held savestate load — the
   anchor is advanced across those so the displayed value holds still.
   Time base: VI delta -> centiseconds, FLOORED (Usamune truncates). The two
   timers use DIFFERENT NTSC rates on purpose:
     - Realtimer: 59.94 Hz (1001/600) — verified exact (e.g. 1734 VI -> 28.92).
     - RTA timer: 59.828 Hz (25000/14957), the measured rate off the info
       display — verified on two CCM points (1309 VI -> 21.87, 4110 -> 1:08.69).
   PAL/EU is exactly 50 Hz for both (vi * 2). rta_cs does its multiply in two
   steps so vi*25000 can't overflow u32 (it would past ~28 min). */
#ifdef VERSION_EU
#define RT_VI_NUM  2u
#define RT_VI_DEN  1u
#define RTA_VI_NUM 2u
#define RTA_VI_DEN 1u
#else
#define RT_VI_NUM  1001u    /* Realtimer: 59.94 Hz */
#define RT_VI_DEN  600u
#define RTA_VI_NUM 25000u   /* RTA timer: 59.828 Hz (measured) */
#define RTA_VI_DEN 14957u
#endif
#define RT_ROW_GAP    12   /* pixels below the main timer line (y grows up) */

/* Realtimer VI delta -> centiseconds (floored). vi*1001 stays within u32. */
static u32 rt_cs(u32 vi)
{
    return (vi * RT_VI_NUM) / RT_VI_DEN;
}

/* RTA-timer VI delta -> centiseconds (floored), overflow-safe two-step. */
static u32 rta_cs(u32 vi)
{
    u32 q = vi / RTA_VI_DEN;
    u32 r = vi % RTA_VI_DEN;
    return q * RTA_VI_NUM + (r * RTA_VI_NUM) / RTA_VI_DEN;
}

static u32 sRtStartVi;     /* gNumVblanks at realtimer start (the anchor) */
static u8  sRtRunning;     /* 1 = live wall clock */
static u8  sRtStopped;     /* 1 = frozen final value present */
static u32 sRtStopVi;      /* frozen final VI delta (XCAM / GRABX / ALWAYS) */
static u32 sRtGrabVi;      /* VI delta captured at the grab frame (GRAB) */
static s32 sRtFlashFrames; /* 100-coin flash countdown */
static u32 sRtFlashVi;     /* VI delta snapshot shown during the flash */

/* ---------------------------------------------------------------------------
   RTA Timer (third line) — same wall-clock formula as the Realtimer, but a
   different lifecycle. It starts on the star-select confirm (the first frame A
   is pressed in the act selector), runs forever through level exits/re-entries/
   textboxes/the castle, and is bound to the COURSE it started in. It only ever
   shows on a star grab: the value flashes for 3 s, then hides (GRAB-only, never
   a permanent line). It is killed (and not shown) when the practice menu opens,
   when a DIFFERENT course is entered, or on an L-reset. Only a star-select
   confirm restarts it (warps/L-resets never start it). Selecting another act in
   the same course keeps it running. */
#define RTA_FLASH_FRAMES ((s32)(3 * PRACTICE_FPS))   /* 3 s grab flash */
/* The act-confirm "let's-a-go" sound fires a few VIs AFTER Usamune's RTA start
 * anchor, so the timer reads low by that much. Start the anchor this many VIs
 * earlier to match. Calibrated (real 59.828 rate) on two CCM points: Pengu
 * raw 1307 VI + 2 -> 1309 -> 21.87; 2nd star raw 4108 + 2 -> 4110 -> 1:08.69.
 * (Was 4 under the wrong 59.94 rate — that overcounted; halved to 2 here.) */
#define RTA_START_BIAS_VI 2u
static u32 sRtaStartVi;     /* gNumVblanks anchor at star-select confirm */
static u8  sRtaRunning;     /* 1 = bound + counting for the current stage */
static s16 sRtaCourse;      /* the course (stage) the timer is bound to */
static s32 sRtaFlashFrames; /* 3 s grab-flash countdown */
static u32 sRtaFlashVi;     /* VI delta captured at the grab (shown in flash) */
static s32 sRtaStartFlash;  /* "START" callout countdown on a fresh start */
#define RTA_START_FLASH_FRAMES ((s32)(PRACTICE_FPS * 6 / 10))   /* ~0.6 s */
/* No-exit (100-coin) star in XCAM/GRABX: wait for the camera-X to flash the
 * xcam time (timer keeps running). Falls back to grab+1 if X never appears. */
static s16 sNoExitWait;
static u32 sNoExitGrabAcc;

/* Frames of head-start handed to the timer when a dialog box closes, so the
 * RTA reads as if it had resumed this many frames before the dismiss press.
 * Negative = resume that many frames LATER (stay frozen after the dismiss). */
#define RTA_DIALOG_LEAD (-6)

/* SECTION-on continuous timer over-counts this many frames per fade/warp;
 * subtract them at each warp so it matches real time across subareas. */
#define RTA_FADE_CORRECTION 2

/* Frames of head-start handed to the timer at run start, so the normal RTA
 * begins this many frames earlier than the raw start anchor. */
#define RTA_START_LEAD 0

/* ===========================================================================
   Internal helpers
   =========================================================================== */

/*
 * Convert a frame count (30 Hz, one tick = one game frame) to packed display
 * values. centiseconds = frames * 100 / 30. Per-frame resolution so start/stop
 * alignment is frame-accurate (a 15 Hz tick quantised everything to 2 frames).
 */
static void acc_to_display(u32 acc, u16 *out_ms, u8 *out_cs)
{
    u32 cs_total, minutes, rem, seconds, centi;
    cs_total = acc * 100u / 30u;
    minutes  = cs_total / 6000u;
    rem      = cs_total % 6000u;
    seconds  = rem / 100u;
    centi    = rem % 100u;
    if (minutes > 0xFFu) { minutes = 0xFFu; }
    *out_ms = (u16)((minutes << 8) | seconds);
    *out_cs = (u8)centi;
}

/* Fire the 15 Hz tick: add 1 tick, refresh display. */
static void do_tick(void)
{
    u32 new_acc = gTimerAcc + 1u;
    if (new_acc >= TIMER_ACC_MAX) {
        new_acc       = TIMER_ACC_MAX;
        gTimerDisp1   = (u16)((99u << 8) | 59u);
        gTimerDisp1Cs = 98u;
        gTimerAcc     = new_acc;
        return;
    }
    gTimerAcc = new_acc;
    acc_to_display(gTimerAcc, &gTimerDisp1, &gTimerDisp1Cs);
}

/* Advance the timer by one game frame (30 Hz: one tick per frame). */
static void tick_frame(void)
{
    do_tick();
    /* (sAnimCtr decrement removed — the value was never read; static kept for the
       TimerSnapshot layout.) */
}

/* ===========================================================================
   Realtimer control
   =========================================================================== */

/* Live VI delta: live wall clock while running, the frozen delta once stopped. */
static u32 rt_live_vi(void)
{
    if (sRtStopped) { return sRtStopVi; }
    if (!sRtRunning) { return 0u; }
    return gNumVblanks - sRtStartVi;
}

/* Arm the realtimer; called from timer_start so it shares the main start. */
static void realtimer_start(void)
{
    sRtStartVi     = gNumVblanks;
    sRtRunning     = 1;
    sRtStopped     = 0;
    sRtStopVi      = 0;
    sRtGrabVi      = 0;
    sRtFlashFrames = 0;
}

/* Freeze the realtimer at the current wall-clock value. */
static void rt_stop(void)
{
    if (!sRtRunning) { return; }
    sRtStopVi  = gNumVblanks - sRtStartVi;
    sRtRunning = 0;
    sRtStopped = 1;
}

/* Kill the RTA timer (menu open / stage change / L-reset): stop + hide. */
void timer_rta_kill(void)
{
    sRtaRunning     = 0;
    sRtaFlashFrames = 0;
    sRtaStartFlash  = 0;
}

/* Star-select confirm (A press in the act selector) — start the RTA timer for
 * the current course. If it is already running for this same course (a second
 * act in the same stage), keep it running rather than restarting. */
void timer_rta_notify_confirm(void)
{
    if (!gRtaTimerOn) { return; }
    /* The RTA timer is a 15-main-stage clock and ONLY the act-selector confirm
     * may (re)start it. The start used to be sniffed from the confirm SOUND, but
     * JP reuses the generic SOUND_MENU_STAR_SOUND (0x701E) everywhere else too --
     * star doors, the save menu, cutscenes -- all in the castle (course 0) or a
     * special course. Requiring a main course here rejects every one of those
     * false fires, so a run survives exit -> "no save" -> re-enter intact instead
     * of restarting (the stray "START" pop) and re-anchoring (the bad time). */
    if (!COURSE_IS_MAIN_COURSE(gCurrCourseNum)) { return; }
    if (sRtaRunning && sRtaCourse == gCurrCourseNum) { return; }
    sRtaStartVi     = gNumVblanks - RTA_START_BIAS_VI;   /* start a few VIs early */
    sRtaRunning     = 1;
    sRtaCourse      = gCurrCourseNum;
    sRtaFlashFrames = 0;
    sRtaStartFlash  = RTA_START_FLASH_FRAMES;   /* pop "START" bottom-right */
}

/* Any star collect — flash the running RTA value for 3 s (the timer itself
 * keeps running, so 30 stars in a row each flash their own grab time). */
void timer_rta_notify_grab(void)
{
    if (!gRtaTimerOn || !sRtaRunning) { return; }
    sRtaFlashVi     = gNumVblanks - sRtaStartVi;
    sRtaFlashFrames = RTA_FLASH_FRAMES;
}

/* ===========================================================================
   MISC timer (event flash)
   =========================================================================== */

/* Snapshot the run time (+ optional whole-frame offset) and flash it over the
 * main display. Gated per action toggle; the newest event overwrites any
 * in-progress flash. */
static void misc_event_at(s32 idx, s32 frameOffset)
{
    if (sMiscOff) { return; }
    if (idx < 0 || idx >= MA_COUNT) { return; }
    if (!gTimerEnabled || !gMiscAct[idx]) { return; }
    if (gTimerMode == TIMER_STOPPED) { return; }
    acc_to_display(gTimerAcc + (u32) frameOffset, &sFlashDisp, &sFlashCs);
    sFlashFrames = MISC_FLASH_FRAMES;
}

void timer_misc_event(s32 idx)
{
    misc_event_at(idx, 0);
}

void timer_misc_all(s32 on)
{
    s32 i;
    for (i = 0; i < MA_COUNT; i++) { gMiscAct[i] = on ? 1 : 0; }
}

/* Fade timer: flash the run time on the first frame of a subarea fade (called
 * from the warp hook, engine_glue.c). Same mechanism as a MISC event. */
void timer_notify_fade(s32 warpOp)
{
    u32 fadeAcc;   /* run time at the fade, captured before the Bowser block can
                    * bump gTimerAcc — used for the +1 fade-timer flash */

    if (sMiscOff) { return; }
    fadeAcc = gTimerAcc;

    /* BITDW / BITFS / BITS: stop the run on the stage-EXIT fade so a ghost recorded
     * in a Bowser platforming stage finalizes right there and can be saved. ONLY the
     * exit warp (WARP_OP_WARP_OBJECT — the end pipe in BITDW/BITS, the invisible bhvWarp
     * in BITFS, both leaving to the Bowser arena) counts. A fall-off death is a
     * WARP_OP_WARP_FLOOR death-plane (BITDW/BITS) or WARP_OP_DEATH (BITFS) — those must
     * NOT stop/finalize the run, else throwing yourself into the pit would offer a
     * saveable ghost. This runs INDEPENDENT of the gFadeTimerOn display toggle. Combined
     * with the existing star-grab XCAM stop it gives "stop on grab-XCAM OR pipe-fade,
     * whichever comes first" in exactly these three levels; the RTA everywhere else is
     * untouched. Captures the stop time into every display mode's field so the frozen
     * DONE time is correct (ALWAYS=gTimerDisp1, GRAB=grab, XCAM/GRABX=xcam). */
    if (warpOp == WARP_OP_WARP_OBJECT
        && gTimerEnabled && gTimerMode == TIMER_RUNNING
        && (gCurrLevelNum == LEVEL_BITDW || gCurrLevelNum == LEVEL_BITFS
            || gCurrLevelNum == LEVEL_BITS)) {
        sGrabSeen         = 1;
        sXcamSeen         = 1;
        /* Pipe exit = the run-end "grab": same grab-only +1 as the star path. */
        if (gTimerDisplayMode == TIMER_DISP_XCAM
            || gTimerDisplayMode == TIMER_DISP_GRABX) {
            gTimerGrabAcc     = gTimerAcc + TIMER_STOP_OFFSET;   /* GRABX grab line +1 */
            acc_to_display(gTimerGrabAcc, &gTimerGrabDisp1, &gTimerGrabDisp1Cs);
            sXcamDisp         = gTimerDisp1;   /* xcam end unchanged */
            sXcamCs           = gTimerDisp1Cs;
        } else {
            gTimerAcc        += TIMER_STOP_OFFSET;   /* GRAB / ALWAYS: +1 */
            acc_to_display(gTimerAcc, &gTimerDisp1, &gTimerDisp1Cs);
            gTimerGrabAcc     = gTimerAcc;
            gTimerGrabDisp1   = gTimerDisp1;
            gTimerGrabDisp1Cs = gTimerDisp1Cs;
            sXcamDisp         = gTimerDisp1;
            sXcamCs           = gTimerDisp1Cs;
        }
        gTimerMode        = TIMER_DONE;
        rt_stop();
    }

    if (!gTimerEnabled || !gFadeTimerOn) { return; }
    if (gTimerMode == TIMER_STOPPED) { return; }
    /* Fade timer: flash the run time exactly as captured on the first fade frame
     * (the warp-trigger frame), no offset. fadeAcc is the pre-Bowser-bump value. */
    acc_to_display(fadeAcc, &sFlashDisp, &sFlashCs);
    sFlashFrames = MISC_FLASH_FRAMES;
}

/* Star grab: called from the star-collect hook (hook_shims.c) on the exact
 * frame the star is registered (the counter goes up), for every star type.
 * Captures the grab time and stops the run; XCAM = grab + 1 frame. */
void timer_notify_grab(s32 noExit)
{
    if (!gTimerEnabled) { return; }
    if (gTimerMode != TIMER_RUNNING || sGrabSeen) { return; }

    /* BITDW/BITFS/BITS: the stage's reward star is flagged no-exit, but for the
     * practice timer it IS the run-ending grab. Treat it as a real exit star so
     * the final DISPLAYED time freezes per mode (GRAB = grab+1, XCAM/GRABX =
     * camera-X), and the ghost/race finalize on that same timer-DONE edge — i.e.
     * exactly when the chosen end-time pops on screen, not on a post-grab timer. */
    if (gCurrLevelNum == LEVEL_BITDW || gCurrLevelNum == LEVEL_BITFS
        || gCurrLevelNum == LEVEL_BITS) {
        noExit = 0;
    }

    /* Realtimer mirrors the same start/stop events. */
    if (noExit) {
        /* 100-coin / secret star: realtimer keeps running, flashes its current
         * wall-clock value for ~1 s. */
        sRtFlashVi     = gNumVblanks - sRtStartVi;
        sRtFlashFrames = FLASH_1S;
    } else {
        /* Real exit star: capture the grab-frame wall clock. GRAB / ALWAYS stop
         * here; XCAM / GRABX keep running until the camera-X (timer_update). */
        sRtGrabVi = gNumVblanks - sRtStartVi;
        if (gTimerDisplayMode != TIMER_DISP_XCAM
            && gTimerDisplayMode != TIMER_DISP_GRABX) {
            rt_stop();
        }
    }

    if (noExit) {
        /* 100-coin / secret star: the timer does NOT stop — flash the time for
         * ~1 s, then keep running until the real exit star. */
        if (gTimerDisplayMode == TIMER_DISP_XCAM
            || gTimerDisplayMode == TIMER_DISP_GRABX) {
            /* Show the XCAM time: wait for the camera-X during the dance (same
             * as a real grab), then flash it. GRABX flashes grab meanwhile. */
            sNoExitWait    = FLASH_1S * 2;   /* timeout -> grab+1 fallback */
            sNoExitGrabAcc = gTimerAcc;
            if (gTimerDisplayMode == TIMER_DISP_GRABX) {
                sFlashDisp = gTimerDisp1; sFlashCs = gTimerDisp1Cs;
                sFlashFrames = FLASH_1S;
            }
        } else {
            /* GRAB / ALWAYS: flash the grab time now. */
            sFlashDisp = gTimerDisp1; sFlashCs = gTimerDisp1Cs;
            sFlashFrames = FLASH_1S;
        }
        return;
    }

    /* Real exit star: capture the grab-frame time and stop per display mode.
     * USAMUNE +1-frame calibration applies to the GRAB time only; the XCAM time
     * stays unchanged.
     *   - GRAB / ALWAYS stop at the grab and read gTimerAcc (frozen display +
     *     ghost time), so bump gTimerAcc itself.
     *   - XCAM / GRABX keep ticking to the camera-X (xcam end untouched); only
     *     the grab line that GRABX shows gets the +1, via gTimerGrabAcc. */
    sGrabSeen         = 1;
    if (gTimerDisplayMode == TIMER_DISP_XCAM
        || gTimerDisplayMode == TIMER_DISP_GRABX) {
        gTimerGrabAcc     = gTimerAcc + TIMER_STOP_OFFSET;
        acc_to_display(gTimerGrabAcc, &gTimerGrabDisp1, &gTimerGrabDisp1Cs);
    } else {
        gTimerAcc        += TIMER_STOP_OFFSET;
        acc_to_display(gTimerAcc, &gTimerDisp1, &gTimerDisp1Cs);
        gTimerGrabAcc     = gTimerAcc;
        gTimerGrabDisp1   = gTimerDisp1;
        gTimerGrabDisp1Cs = gTimerDisp1Cs;
    }
    if (gTimerDisplayMode == TIMER_DISP_GRABX) {
        sFlashDisp = gTimerGrabDisp1; sFlashCs = gTimerGrabDisp1Cs;
        sFlashFrames = MISC_FLASH_FRAMES;
    }
    if (gTimerDisplayMode != TIMER_DISP_XCAM
        && gTimerDisplayMode != TIMER_DISP_GRABX) {
        gTimerMode = TIMER_DONE;   /* GRAB / ALWAYS stop at the grab */
    }
    /* XCAM / GRABX keep running until the camera-X (timer_update). */
}

/* Section timer: called from the warp re-entry hook (init_mario_after_warp,
 * engine_glue.c) — the frame Mario respawns into the new area after a warp's
 * fade, i.e. the same restart point L-reset uses. With SECTION off the run
 * resets here (every warp, incl. same-area invisible warp points); with SECTION
 * on it keeps running. Level entry / L-reset are also owned by timer_start in
 * the heal block, so a redundant reset here is harmless. */
void timer_notify_warp_entry(void)
{
    if (!gTimerEnabled) { return; }
    if (!gSectionTimerOn) { timer_start(); return; }
    /* SECTION on: subtract the per-fade over-count so the continuous timer
     * matches real time across subareas. */
    if (gTimerMode == TIMER_RUNNING) {
        gTimerAcc = (gTimerAcc >= (u32) RTA_FADE_CORRECTION)
                    ? (gTimerAcc - (u32) RTA_FADE_CORRECTION) : 0u;
        acc_to_display(gTimerAcc, &gTimerDisp1, &gTimerDisp1Cs);
    }
}

/* ===========================================================================
   Savestate snapshot of the full timing state
   =========================================================================== */

void timer_state_save(TimerSnapshot *d)
{
    d->mode        = gTimerMode;
    d->acc         = gTimerAcc;
    d->disp1       = gTimerDisp1;
    d->disp1cs     = gTimerDisp1Cs;
    d->grabAcc     = gTimerGrabAcc;
    d->grabDisp1   = gTimerGrabDisp1;
    d->grabDisp1cs = gTimerGrabDisp1Cs;
    d->frameCtr    = sFrameCtr;
    d->delayCtr    = sDelayCtr;
    d->animCtr     = sAnimCtr;
    d->grabSeen    = sGrabSeen;
    d->xcamSeen    = sXcamSeen;
    d->prevAction  = sPrevAction;
    d->prevHurt    = sPrevHurt;
    d->rtRunning   = sRtRunning;
    d->rtStopped   = sRtStopped;
    d->rtLiveVi    = sRtRunning ? (gNumVblanks - sRtStartVi) : 0u;
    d->rtStopVi    = sRtStopVi;
    d->rtGrabVi    = sRtGrabVi;
}

/* MISC-flash state — saved/restored per user savestate SLOT (not part of the
   FullSaveState/ghost startstate). Lets the action-time flash finish its on-screen
   duration across a savestate save+load. */
void timer_flash_save(TimerFlash *d)
{
    d->frames = sFlashFrames;
    d->disp   = sFlashDisp;
    d->cs     = sFlashCs;
    d->off    = sMiscOff;
}

void timer_flash_restore(const TimerFlash *s)
{
    sFlashFrames = s->frames;
    sFlashDisp   = s->disp;
    sFlashCs     = s->cs;
    sMiscOff     = s->off;
}

void timer_state_restore(const TimerSnapshot *s)
{
    gTimerMode        = s->mode;
    gTimerAcc         = s->acc;
    gTimerDisp1       = s->disp1;
    gTimerDisp1Cs     = s->disp1cs;
    gTimerGrabAcc     = s->grabAcc;
    gTimerGrabDisp1   = s->grabDisp1;
    gTimerGrabDisp1Cs = s->grabDisp1cs;
    sFrameCtr         = s->frameCtr;
    sDelayCtr         = s->delayCtr;
    sAnimCtr          = s->animCtr;
    sGrabSeen         = s->grabSeen;
    sXcamSeen         = s->xcamSeen;
    sPrevAction       = s->prevAction;
    sPrevHurt         = s->prevHurt;
    sFlashFrames      = 0;   /* don't carry a flash across a load */
    /* Realtimer is a free-running wall clock: a savestate load does NOT reset
     * or rebase it — it keeps counting real time straight through the load.
     * (Snapshot rt* fields are still written by timer_state_save but ignored
     * here on purpose.) */
}

/* Detect action-based MISC events on the rising edge of gMarioState->action. */
static void misc_poll_actions(void)
{
    u32 a = gMarioState->action;
    /* Self-hit: hurtCounter is SET (not incremented) when Mario takes a hit;
     * a rising edge means a fresh hit this frame. */
    if (gMarioState->hurtCounter > sPrevHurt) { timer_misc_event(MA_HIT); }
    sPrevHurt = gMarioState->hurtCounter;
    if (a != sPrevAction) {
        switch (a) {
            case ACT_DOUBLE_JUMP:        timer_misc_event(MA_DOUBLEJUMP);  break;
            case ACT_TRIPLE_JUMP:        timer_misc_event(MA_TRIPLEJUMP);  break;
            case ACT_LONG_JUMP:          timer_misc_event(MA_LONGJUMP);    break;
            case ACT_DIVE:
            case ACT_DIVE_SLIDE:         timer_misc_event(MA_DIVE);        break;
            case ACT_FORWARD_ROLLOUT:
            case ACT_BACKWARD_ROLLOUT:   timer_misc_event(MA_ROLLOUT);     break;
            case ACT_PUNCHING:
                /* Breakdance = stand still, Z (crouch), then B -> ACT_PUNCHING
                 * (the low sweep, arg 9). A normal punch comes from standing/
                 * walking, so gate on the previous action being a crouch. */
                if (sPrevAction == ACT_CROUCHING
                    || sPrevAction == ACT_START_CROUCHING
                    || sPrevAction == ACT_STOP_CROUCHING) {
                    timer_misc_event(MA_BREAKDANCE);
                }
                break;
            case ACT_WALL_KICK_AIR:      timer_misc_event(MA_WALLKICK);    break;
            case ACT_PULLING_DOOR:
            case ACT_PUSHING_DOOR:
            case ACT_ENTERING_STAR_DOOR: misc_event_at(MA_DOOR, 2);        break;
            case ACT_WATER_PLUNGE:       timer_misc_event(MA_WATER);       break;
            case ACT_PICKING_UP:         timer_misc_event(MA_GRAB);        break;
            case ACT_PICKING_UP_BOWSER:  timer_misc_event(MA_BOWSERGRAB);  break;
            case ACT_LEDGE_GRAB:         timer_misc_event(MA_LEDGEGRAB);   break;
            case ACT_FREEFALL:           timer_misc_event(MA_CLIP);        break;
            case ACT_GROUND_POUND:       timer_misc_event(MA_GROUNDPOUND); break;
            case ACT_JUMP_KICK:          timer_misc_event(MA_KICK);        break;
            case ACT_BURNING_GROUND:
            case ACT_BURNING_JUMP:
            case ACT_BURNING_FALL:
            case ACT_LAVA_BOOST:         timer_misc_event(MA_BURN);        break;
            case ACT_GRAB_POLE_SLOW:
            case ACT_GRAB_POLE_FAST:
                if (gMarioState->usedObj != NULL
                    && obj_has_behavior(gMarioState->usedObj, bhvTree)) {
                    timer_misc_event(MA_TREEGRAB);
                } else {
                    timer_misc_event(MA_POLEGRAB);
                }
                break;
        }
    }
    sPrevAction = a;
}

/* ===========================================================================
   Public control API
   =========================================================================== */

void timer_start(void)
{
    gTimerMode        = TIMER_RUNNING;
    gTimerAcc         = 0;
    gTimerDisp1       = 0;
    gTimerDisp1Cs     = 0;
    gTimerGrabAcc     = 0;
    gTimerGrabDisp1   = 0;
    gTimerGrabDisp1Cs = 0;
    sFrameCtr         = 2;
    sDelayCtr         = 0;
    sAnimCtr          = 0;
    sGrabSeen         = 0;
    sXcamSeen         = 0;
    sFlashFrames      = 0;
    sPrevAction       = 0;
    sDialogPaused     = 0;
    sDialogWasUp      = 0;
    sResumeHold       = 0;
    sNoExitWait       = 0;
    sMiscOff          = 0;
    /* Start the RTA RTA_START_LEAD frames early (phase-shifts the 15 Hz tick so
     * the timer reads one frame higher from the very start). */
    {
        s32 k = RTA_START_LEAD;
        while (k-- > 0) { tick_frame(); }
    }
    realtimer_start();
}

void timer_reset(void)
{
    gTimerMode        = TIMER_STOPPED;
    gTimerAcc         = 0;
    gTimerDisp1       = 0;
    gTimerDisp1Cs     = 0;
    gTimerGrabAcc     = 0;
    gTimerGrabDisp1   = 0;
    gTimerGrabDisp1Cs = 0;
    sFrameCtr         = 2;
    sDelayCtr         = 0;
    sAnimCtr          = 0;
    sGrabSeen         = 0;
    sXcamSeen         = 0;
    sFlashFrames      = 0;
    sPrevAction       = 0;
    sDialogPaused     = 0;
    sDialogWasUp      = 0;
    sResumeHold       = 0;
    sNoExitWait       = 0;
    sMiscOff          = 0;
    sRtRunning        = 0;
    sRtStopped        = 0;
    sRtStopVi         = 0;
    sRtGrabVi         = 0;
    sRtFlashFrames    = 0;
}

void timer_full_reset(void)
{
    s32 i;
    timer_reset();
    for (i = 0; i < TIMER_SPLIT_COUNT; i++) { sSplitTimes[i] = 0; }
}

/* ===========================================================================
   Split recording
   =========================================================================== */

/*
 * Record a split at idx and set the 2-frame display-smoothing window.
 * acc_to_display is called immediately so the display updates at event time.
 */
void timer_split(u32 igt_ticks, u16 split_idx)
{
    if (igt_ticks >= TIMER_ACC_MAX) { igt_ticks = TIMER_ACC_MAX; }
    gTimerAcc = igt_ticks;
    acc_to_display(gTimerAcc, &gTimerDisp1, &gTimerDisp1Cs);
    if (split_idx < (u16)TIMER_SPLIT_COUNT) {
        sSplitTimes[split_idx] = (u16)(igt_ticks & 0xFFFFu);
    }
    sDelayCtr = 2;
}

/* ===========================================================================
   Per-frame update
   =========================================================================== */

/* Advance the timer one frame, honouring the level-entry dialog pause + the
 * dialog-resume head-start. Used by both the gameplay update (Section OFF) and
 * the all-states update (Section ON). */
static void timer_tick_with_dialog(void)
{
    /* Level-entry textbox (WF Lakitu, Bowser/LLL/CCM/BOB intros, ...):
     *  - Freeze ONE frame LATER than the box appearing: the first frame the box
     *    is up still ticks; the freeze begins the frame after.
     *  - Resume exactly on the frame the player dismisses the last page (A/B,
     *    state still OPEN, last page) — the frame the text goes away. */
    /* Only the camera-driven LEVEL-ENTRY intro box freezes the timer. Every box
     * that Mario reads himself — signs (ACT_READING_SIGN), NPCs/Toads, the
     * automatic star-count messages (ACT_READING_AUTOMATIC_DIALOG), and the
     * star / 100-coin dance boxes — must NOT pause: the timer runs through them.
     * The entry intro shows a dialog while Mario is idle/cutscene-frozen, i.e.
     * NOT in any of these read/dance actions. */
    if (get_dialog_id() != -1
        && gMarioState != NULL
        && gMarioState->action != ACT_READING_AUTOMATIC_DIALOG
        && gMarioState->action != ACT_READING_NPC_DIALOG
        && gMarioState->action != ACT_READING_SIGN
        && gMarioState->action != ACT_WAITING_FOR_DIALOG
        && gMarioState->action != ACT_STAR_DANCE_EXIT
        && gMarioState->action != ACT_STAR_DANCE_WATER
        && gMarioState->action != ACT_STAR_DANCE_NO_EXIT
        && gMarioState->action != ACT_FALL_AFTER_STAR_GRAB) {
        s32 dismissing =
            (gMenuState == 3 /*CLOSING*/)
            || (gMenuState == 1 /*OPEN*/
                && gNextDialogPageStartStrIndex == -1
                && (gPlayer3Controller->buttonPressed & (A_BUTTON | B_BUTTON)));
        if (!dismissing && sDialogWasUp) {
            sDialogWasUp = 1;
            sDialogPaused = 1;
            return;                 /* frozen (2nd frame onward) */
        }
        sDialogWasUp = 1;           /* first box frame (or dismiss frame): tick */
    } else {
        sDialogWasUp = 0;
    }
    /* Dialog-resume offset on the first active frame after the box closed:
     * positive RTA_DIALOG_LEAD = head-start (extra ticks now), negative = hold
     * frozen that many frames before resuming. */
    if (sDialogPaused) {
        sDialogPaused = 0;
        if (RTA_DIALOG_LEAD < 0) {
            sResumeHold = -RTA_DIALOG_LEAD;
        } else {
            s32 lead = RTA_DIALOG_LEAD;
            while (lead-- > 0) { tick_frame(); }
        }
    }
    if (sResumeHold > 0) { sResumeHold--; return; }   /* still frozen */
    tick_frame();
}

void timer_update(void)
{
    if (!gTimerEnabled) { sFlashFrames = 0; return; }
    /* Held savestate load: freeze everything (timer + flash) until release. */
    if (gSavestateFreeze) { return; }
    /* MISC flash decays every frame, including after the run has stopped. */
    if (sFlashFrames > 0) { sFlashFrames--; }
    if (gTimerMode == TIMER_STOPPED || gTimerMode == TIMER_DONE) { return; }

    /* No-exit (100-coin) star, XCAM/GRABX: flash the xcam time when the camera-X
     * appears during the dance; timer keeps running. Timeout -> grab+1. */
    if (sNoExitWait > 0) {
        if (sCameraHUDStatus & CAM_STATUS_FIXED_BIT) {
            sFlashDisp = gTimerDisp1; sFlashCs = gTimerDisp1Cs;
            sFlashFrames = FLASH_1S;
            sNoExitWait = 0;
        } else if (--sNoExitWait == 0) {
            acc_to_display(sNoExitGrabAcc + 1u, &sFlashDisp, &sFlashCs);
            sFlashFrames = FLASH_1S;
        }
    }

    /* GRAB stop = timer_notify_grab (star-collect hook). XCAM / GRABX keep
     * running after the grab until the camera HUD icon switches to FIXED (the
     * "X" — camera control lost by the grab cutscene). */
    if (sGrabSeen && !sXcamSeen) {
        if (sCameraHUDStatus & CAM_STATUS_FIXED_BIT) {
            sXcamSeen = 1;
            sXcamDisp = gTimerDisp1;
            sXcamCs   = gTimerDisp1Cs;
            gTimerMode = TIMER_DONE;
            rt_stop();   /* XCAM / GRABX: realtimer stops at the camera-X too */
            return;
        }
    }

    /* --- MISC timer: detect action-based events --- */
    misc_poll_actions();

    /* The tick happens here only with SECTION off. With SECTION on the timer is
     * ticked from timer_global_update instead, so it keeps running through
     * warps / area-loads (where this gameplay hook is skipped entirely). */
    if (!gSectionTimerOn) {
        timer_tick_with_dialog();
    }
}

/* Called every frame in ALL game states (warps, area-loads, transitions). With
 * SECTION on this is where the timer ticks, so it never freezes during a warp. */
void timer_global_update(void)
{
    extern s32 practice_menu_is_open(void);

    /* Realtimer wall-clock maintenance — runs in ALL states so it keeps
     * counting through warps/area-loads/fades AND the practice menu AND held
     * savestate loads (gNumVblanks never stops). It is a true free-running
     * clock: nothing pauses it except its own stop event. Only the 100-coin
     * flash decays here. */
    if (sRtRunning && sRtFlashFrames > 0) { sRtFlashFrames--; }

    /* RTA timer maintenance (independent of the main timer's enable/section):
     * killed by the menu opening or entering a different course; otherwise the
     * 3 s grab flash decays. L-reset kills it via timer_rta_kill directly. */
    if (sRtaRunning) {
        if (practice_menu_is_open()) {
            timer_rta_kill();
        } else if (gCurrCourseNum > 0 && gCurrCourseNum != sRtaCourse) {
            timer_rta_kill();
        } else if (sRtaFlashFrames > 0) {
            sRtaFlashFrames--;
        }
    }

    if (!gTimerEnabled || !gSectionTimerOn) { return; }
    if (practice_menu_is_open()) { return; }
    if (gSavestateFreeze) { return; }
    /* Freeze on a START pause: the SECTION tick runs in ALL states, so without
       this it would count pause time. The gameplay tick (SECTION off) already
       freezes because practice_main_update isn't reached during a pause. The timer
       stops on the first paused frame and resumes the frame play returns. */
    if (sCurrPlayMode == TIMER_PM_PAUSED) { return; }
    if (gTimerMode != TIMER_RUNNING) { return; }
    timer_tick_with_dialog();
}

/* ===========================================================================
   Render
   =========================================================================== */

/*
 * Format acc to a dynamic time string (max 9 bytes incl. NUL).
 * Leading fields are suppressed until reached (speedrun-style):
 *   minutes shown only once >= 1 min -> "M:SS.CC" / "MM:SS.CC"
 *   seconds tens digit only once >= 10 -> "SS.CC", else "S.CC"
 */
static void fmt_time(char *buf, u16 ms, u8 cs)
{
    u8   minutes = (u8)(ms >> 8);
    u8   seconds = (u8)(ms & 0xFFu);
    s32  p = 0;
    char sepMin, sepSec;
    /* MARIO 64 font: slide-timer-style separators ( M'SS"CC ); every other font
       keeps the colon/dot ( M:SS.CC ). Minutes are ALWAYS shown now (all fonts):
       a leading 0 from frame one instead of appearing only past 1:00. */
    if (gPgfxStyle == PGFX_STYLE_SM64) { sepMin = '\''; sepSec = '"'; }
    else                               { sepMin = ':';  sepSec = '.'; }
    if (minutes >= 10u) { buf[p++] = (char)('0' + minutes / 10u); }
    buf[p++] = (char)('0' + minutes % 10u);
    buf[p++] = sepMin;
    buf[p++] = (char)('0' + seconds / 10u);
    buf[p++] = (char)('0' + seconds % 10u);
    buf[p++] = sepSec;
    buf[p++] = (char)('0' + cs / 10u);
    buf[p++] = (char)('0' + cs % 10u);
    buf[p]   = '\0';
}

/* Format a centisecond total via the main timer's dynamic field-suppression. */
static void cs_to_buf(char *buf, u32 cs_total)
{
    u32 minutes, rem, seconds, centi;
    if (cs_total > 599999u) { cs_total = 599999u; }   /* cap at 99:59.99 */
    minutes = cs_total / 6000u;
    rem     = cs_total % 6000u;
    seconds = rem / 100u;
    centi   = rem % 100u;
    fmt_time(buf, (u16)((minutes << 8) | seconds), (u8) centi);
}

/* Realtimer formatter (59.94 Hz). */
static void rt_fmt(char *buf, u32 vi)  { cs_to_buf(buf, rt_cs(vi)); }
/* RTA-timer formatter (59.828 Hz). */
static void rta_fmt(char *buf, u32 vi) { cs_to_buf(buf, rta_cs(vi)); }

/* Right-anchor X for the whole timer block. Base 309; HUD-reposition adds the
 * HE_TIMER X offset (set in timer_render / timer_render_menu each frame) so the
 * timer drags horizontally as well as vertically. */
static s32 sTimerTx = 309;

/* Draw the realtimer line at row ty (already offset below the main timer).
 * Visibility mirrors the main timer per DISPLAY mode: ALWAYS shows it live and
 * frozen at the stop; XCAM/GRAB/GRABX hide it during the run and reveal the
 * final time once stopped. A 100-coin flash overrides in every mode. */
static void rt_render(s32 ty)
{
    char buf[9];
    if (!gRealtimerOn) { return; }
    if (gTimerMode == TIMER_STOPPED) { return; }

    if (sRtFlashFrames > 0) {
        rt_fmt(buf, sRtFlashVi);
        pgfx_str_r_timer(sTimerTx, ty, buf);
        return;
    }
    if (gTimerDisplayMode == TIMER_DISP_ALWAYS) {
        rt_fmt(buf, rt_live_vi());
        pgfx_str_r_timer(sTimerTx, ty, buf);
        return;
    }
    if (!sRtStopped) { return; }
    rt_fmt(buf, (gTimerDisplayMode == TIMER_DISP_GRAB) ? sRtGrabVi : sRtStopVi);
    pgfx_str_r_timer(sTimerTx, ty, buf);
}

/* RTA timer line — shown only during its 3 s grab flash (GRAB-only). */
static void rta_render(s32 ty)
{
    char buf[9];
    if (!gRtaTimerOn || sRtaFlashFrames <= 0) { return; }
    rta_fmt(buf, sRtaFlashVi);
    pgfx_str_r_timer(sTimerTx, ty, buf);
}

/* IDLE: 1 if the timer will actually DRAW something this frame. Mirrors the
   gating in timer_render below. Lets practice_hud_idle keep the HUD idle
   while the timer merely COUNTS (XCAM/GRAB/GRABX hide the line until the grab) —
   the count itself runs in timer_update, independent of this. */
s32 timer_is_showing(void)
{
    if (gRtaTimerOn && sRtaStartFlash > 0) return 1;    /* RTA "START" pop */
    if (gRtaTimerOn && sRtaFlashFrames > 0) return 1;   /* RTA flash (timer-indep) */
    if (!gTimerEnabled) return 0;
    if (gRealtimerOn && gTimerMode != TIMER_STOPPED) return 1; /* realtimer line */
    if (sFlashFrames > 0) return 1;                     /* MISC/fade/grab flash */
    if (gTimerDisplayMode == TIMER_DISP_ALWAYS) return 1;
    return (gTimerMode == TIMER_DONE);                  /* XCAM/GRAB/GRABX: post-grab */
}

void timer_render(void)
{
    char buf[9];
    s32 ty;

#if PRACTICE_ENABLE_HUD_REPOSITION
    ty = 175 + gHudOffY[HE_TIMER];
    sTimerTx = 309 + gHudOffX[HE_TIMER];
    /* Reposition editor: the timer's display mode may hide its line (XCAM/GRAB
     * before a grab), so draw a sample so the user can SEE and drag the box. */
    if (gHudReposActive && gTimerEnabled) {
        fmt_time(buf, 0, 0);
        pgfx_str_r_timer(sTimerTx, ty, buf);
        return;
    }
#else
    ty = 175;
    sTimerTx = 309;
#endif

    /* RTA timer is fully INDEPENDENT of the main timer: it always flashes its
     * own grab time, regardless of whether the main timer is enabled and of its
     * DISPLAY mode (ALWAYS/XCAM/GRAB/GRABX). Render it before the main-timer
     * gate so it shows even with the main timer off. */
    rta_render(ty - RT_ROW_GAP * (gRealtimerOn ? 2 : 1));

    /* on a fresh RTA start, pop a big baby-blue "START" bottom-right for
     * ~1 s. Independent of the main timer / display mode, like rta_render. */
    if (gRtaTimerOn && sRtaStartFlash > 0) {
        sRtaStartFlash--;
        pgfx_str_big_r(sTimerTx + 3, 36, "START");
    }

    if (!gTimerEnabled) { return; }

    /* Second line (Realtimer) stacks under the main timer. */
    rt_render(ty - RT_ROW_GAP);

    /* MISC / fade / GRABX-grab flash wins for ~0.6 s, in EVERY display mode
     * (the MISC timer is always shown, independent of the display type). */
    if (sFlashFrames > 0) {
        fmt_time(buf, sFlashDisp, sFlashCs);
        pgfx_str_r_timer(sTimerTx, ty, buf);
        return;
    }

    /* ALWAYS: the live timer is shown the whole time (frozen at grab on stop). */
    if (gTimerDisplayMode == TIMER_DISP_ALWAYS) {
        fmt_time(buf, gTimerDisp1, gTimerDisp1Cs);
        pgfx_str_r_timer(sTimerTx, ty, buf);
        return;
    }

    /* XCAM / GRAB / GRABX: hidden during the run; the captured end time appears
     * once DONE. GRAB -> grab time, XCAM/GRABX -> xcam time (grab + 1 frame). */
    if (gTimerMode != TIMER_DONE) { return; }

    if (gTimerDisplayMode == TIMER_DISP_GRAB) {
        fmt_time(buf, gTimerGrabDisp1, gTimerGrabDisp1Cs);   /* grab time */
    } else {
        fmt_time(buf, sXcamDisp, sXcamCs);                   /* XCAM / GRABX end time */
    }
    pgfx_str_r_timer(sTimerTx, ty, buf);
}

void timer_render_menu(void)
{
    char buf[9];
    u16 disp;
    u8  disp_cs;
    s32 ty;
    if (!gTimerEnabled) { return; }
    /* Draw at the same spot as the in-game HUD timer (the menu hides the normal
     * HUD render, so mirror its position here instead of the old top-left one). */
#if PRACTICE_ENABLE_HUD_REPOSITION
    ty = 175 + gHudOffY[HE_TIMER];
    sTimerTx = 309 + gHudOffX[HE_TIMER];
#else
    ty = 175;
    sTimerTx = 309;
#endif
    rt_render(ty - RT_ROW_GAP);   /* second line, under the main timer */
    disp    = (gTimerMode == TIMER_XCAM_WAIT) ? gTimerGrabDisp1 : gTimerDisp1;
    disp_cs = (gTimerMode == TIMER_XCAM_WAIT) ? gTimerGrabDisp1Cs : gTimerDisp1Cs;
    fmt_time(buf, disp, disp_cs);
    pgfx_str_r_timer(sTimerTx, ty, buf);
}

/* ===========================================================================
   Read API
   =========================================================================== */

u32 timer_get_acc(void)
{
    return gTimerAcc;
}

u16 timer_get_split(u16 idx)
{
    if (idx >= (u16)TIMER_SPLIT_COUNT) { return 0; }
    return sSplitTimes[idx];
}

s32 timer_is_running(void)
{
    return (gTimerMode != TIMER_STOPPED) ? 1 : 0;
}

#endif /* PRACTICE_ENABLE_TIMER */
#endif /* PRACTICE_ROM */
