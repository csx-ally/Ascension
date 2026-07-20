#include "config.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM
#if PRACTICE_ENABLE_FRAME_COUNTER

#include "frame_counter.h"
#if PRACTICE_ENABLE_HUD_REPOSITION
#include "hud_reposition.h"
#define FC_X(e) HE_VROW_X(e)
#define FC_Y(e) HE_VROW_Y(e)
#define FC_PREVIEW gHudReposActive
#else
#define FC_X(e) (PRACTICE_SCREEN_W - 4)
#define FC_Y(e) 8
#define FC_PREVIEW 0
#endif
#include "practice_gfx.h"

s32 gFrameCounterEnabled = 0;
s32 gLagCounterEnabled   = 0;
u32 gPracticeFrameCount  = 0;
u32 gLagFrameCount       = 0;
u32 gDustFrameCount      = 0;

/* Lag counter — Usamune model (per the author's own description).
   The N64 outputs VI_PER_FRAME VBlanks per in-game frame (a 30 fps game on a
   60 Hz signal). Any in-game frame that consumes MORE than that dropped the
   surplus VBlanks as lag. We accumulate that surplus per frame and NEVER give
   it back: a later catch-up frame (triple-buffer flush, <2 VBlanks) contributes
   0, not a negative. That is the fix for the old "counts up then falls back to
   0" bug — the previous formula tracked the NET drift, which recovers on
   catch-up.
   Because the surplus is charged whenever game frames freeze while VBlanks keep
   ticking, this ALSO counts level-load decompression and pauses (e.g. entering
   DDD reads ~30) — exactly like Usamune, where that stall time is part of the
   wall-clock the timer is built from. */
#define VI_PER_FRAME 2

static s32 sLagNet;            /* net lag total: surplus VBlanks minus catch-ups.
                                  Signed so triple-buffer catch-up frames (step<0)
                                  cancel earlier jitter surplus instead of being
                                  clamped to 0 per step (that per-step clamp was the
                                  systematic over-count vs Usamune). Floored at the
                                  display only. */
static u32 sLastVi;            /* gNumVblanks at the last in-game-frame boundary */
static u32 sLastGt;            /* gGlobalTimer at the last in-game-frame boundary */
static u32 sBaseGt;            /* gGlobalTimer at the section baseline (F: counter) */
static s16 sLagLevel = -1;
static s16 sLagArea  = -1;
extern u32 gNumVblanks;        /* real VI retraces (60 Hz NTSC / 50 Hz PAL) */
extern u32 gGlobalTimer;       /* +1 per rendered game frame (lag-independent) */
extern s16 gCurrLevelNum;
extern s16 gCurrAreaIndex;

static void section_reset(void) {
    sLagNet = 0;
    gLagFrameCount = 0;
    gDustFrameCount = 0;        /* dust is incremented in values.c — zero it here */
    gPracticeFrameCount = 0;
    sBaseGt = gGlobalTimer;
    sLastVi = gNumVblanks;      /* rebaseline => accumulation restarts from 0 */
    sLastGt = gGlobalTimer;
}

void frame_counter_on_level_load(void) { section_reset(); }

/* Explicit reset on an L-reset / retry — lag AND dust are per-attempt. */
void frame_counter_reset_lag(void)     { section_reset(); }

/* A stall the run must NOT charge as lag (savestate save/load, the menu-close
   EEPROM write): drop the next frame's gap instead of accumulating it. NOTE:
   level-entry loads are deliberately NOT skipped any more — Usamune counts them
   (that's where the ~30 on a DDD entry comes from). */
static s32 sSkipPending = 0;
static s32 sVblStale    = 0;   /* tracking was off -> rebaseline on re-enable */
#if PRACTICE_ENABLE_VALUES
extern s32 gValLagOn;          /* values.c LAG row (either bind) */
#endif

void frame_counter_skip_gap(void) { sSkipPending = 1; }

/* Savestate: capture/restore the lag total so a state LOAD returns the counter to
   the value it had at SAVE time (save@20, play to 80, load -> 20). gNumVblanks /
   gGlobalTimer are monotonic and do NOT rewind on a load, so on restore we set the
   accumulator to the saved value and re-anchor — the count then continues from
   there. Store the signed net so the display floor isn't baked in. */
s32  frame_counter_get_lag(void) { return sLagNet; }
void frame_counter_set_lag(s32 v) {
    sLagNet = v;
    sLastVi = gNumVblanks;     /* re-anchor: next loop's delta is ~0, lag == v */
    sLastGt = gGlobalTimer;
    gLagFrameCount = (v > 0) ? (u32) v : 0;
}

/* VI interrupt handler hook — intentionally EMPTY. Usamune's design keeps the
   VI handler light (it would otherwise just increment a counter); the actual
   lag computation is done once per game loop in frame_counter_update. Doing
   the full computation here every VI added per-VI overhead that itself caused
   extra lag. gNumVblanks is already incremented by the engine, so nothing is
   needed here. */
void frame_counter_vblank(void) {
}

/* Called ONCE per game-loop iteration from practice_global_update — Usamune's
   "loop end" sample point. gNumVblanks (maintained by the engine's VI handler)
   keeps counting through loads/stalls, so the per-loop VBlank delta captures
   everything; the surplus beyond VI_PER_FRAME is committed as monotonic lag. */
void frame_counter_update(void) {
#if PRACTICE_DIAG_KILL
    return;
#endif

    /* Idle gate — no active lag consumer => skip. Re-enable rebaselines so the
       parked time never dumps into the L: counter as fake lag. */
    {
        s32 active = gFrameCounterEnabled | gLagCounterEnabled;
#if PRACTICE_ENABLE_VALUES
        active |= gValLagOn;
#endif
        if (!active) { sVblStale = 1; return; }
        if (sVblStale) { sVblStale = 0; section_reset(); return; }
    }

    /* Per-section rebaseline of the F: frame counter only. The lag accumulator
       and its anchors are deliberately NOT reset here: gCurrLevelNum flips only
       AFTER LOAD_MIO0 (decompression runs earlier in the level script), so
       resetting the anchor here would drop the first part of the load. Keeping
       the anchor commits the WHOLE load surplus on the next loop (the ~30 on a
       DDD entry). The lag total resets only on L-reset. */
    if (gCurrLevelNum != sLagLevel || gCurrAreaIndex != sLagArea) {
        sLagLevel = gCurrLevelNum;
        sLagArea  = gCurrAreaIndex;
        sBaseGt   = gGlobalTimer;
        gDustFrameCount = 0;
        gPracticeFrameCount = 0;
    }

    /* Commit this loop's VBlank delta as NET lag (Usamune model): surplus beyond
       VI_PER_FRAME is charged, a triple-buffer catch-up loop (step<0) gives it
       back. We do NOT clamp per step — the natural ±1 triple-buffer jitter must
       cancel out, otherwise the down-swings get lost and the count drifts high
       (that per-step clamp was the +32 over-count vs Usamune). The total only
       gets floored at >=0 for the display below. */
    {
        s32 viUsed = (s32)(gNumVblanks - sLastVi);
        s32 frames = (s32)(gGlobalTimer - sLastGt);
        sLastVi = gNumVblanks;
        sLastGt = gGlobalTimer;
        if (sSkipPending) {
            sSkipPending = 0;          /* excluded stall (savestate / menu write) */
        } else {
            sLagNet += viUsed - VI_PER_FRAME * frames;
        }
        gPracticeFrameCount = gGlobalTimer - sBaseGt;
        /* Floor a COPY for the display only — sLagNet itself stays signed so a
           negative running balance keeps cancelling future surplus (flooring the
           accumulator would re-introduce the per-step over-count). */
        gLagFrameCount = (sLagNet > 0) ? (u32) sLagNet : 0;
    }
}

void frame_counter_render(s32 *br_y) {
    (void) br_y;
    if (gFrameCounterEnabled) {
        pgfx_int_r(FC_X(HE_FC_FRAMES), FC_Y(HE_FC_FRAMES), (s32)gPracticeFrameCount);
        pgfx_str_r(FC_X(HE_FC_FRAMES) - 6 * gPgfxSP, FC_Y(HE_FC_FRAMES), "F:");
    }
    if (gLagCounterEnabled && (gLagFrameCount > 0 || FC_PREVIEW)) {
        pgfx_int_r(FC_X(HE_FC_LAG), FC_Y(HE_FC_LAG), (s32)gLagFrameCount);
        pgfx_str_r(FC_X(HE_FC_LAG) - 6 * gPgfxSP, FC_Y(HE_FC_LAG), "L:");
    }
}

#endif

#endif /* PRACTICE_ROM (VANILLA-PURE translation-unit gate) */
