#include "config.h"
/* VANILLA-PURE translation-unit gate (mirror ghost.c): under PRACTICE_ROM=0 this
   whole file compiles to nothing so no practice symbol leaks into the pure base. */
#if PRACTICE_ROM
#if PRACTICE_ENABLE_GHOSTS

#include "ghost.h"

/* ---------------------------------------------------------------------------
   Race puppet. The "ghost" in a RACE is a render-only second Mario that
   replays the recorded Xform stream while YOU drive the real Mario yourself (no
   input injection — see ghost.c GHOST_RACING). This file owns the puppet's data
   ONLY: it advances one ghost-frame per logic frame and resolves the ghost's
   (level,area) at that index. It NEVER touches gMarioState / the object pool. Rendering is a separate concern (ghost_render.c).

   Frame parity: ghost.c calls ghost_race_advance once per gGlobalTimer delta —
   the exact cadence record/replay use — so a lag frame freezes the puppet with
   you, and a play_mode 3/4 warp (where practice_main_update doesn't run) freezes
   it too. The index advances ALWAYS, independent of the area; the render-time
   area-gate decides whether to draw, so a ghost that ran ahead into a
   sub-area "pops in" at its reached position when you enter that same area.
   --------------------------------------------------------------------------- */

typedef struct {
    s32 active;       /* 1 between ghost_race_start and ghost_race_stop */
    u32 idx;          /* current ghost stream index (clamped to frameCount-1) */
    u32 frameCount;   /* loaded ghost's recorded length */
    s32 evtCount;     /* number of AREACHG events (gGhostAreaEvt) for the lookup */
    GhostXform xf;    /* the puppet's current transform (copied from the stream) */
    s16 level;        /* ghost (level,area) at idx, via the AREACHG lookup */
    s16 area;
    s32 starRun;      /* 1 = the run ended on a star grab (header stars bits 0-6) */
    s32 danceFrame;   /* -1 = not finished; >=0 = frames into the synth star dance */
} GhostPuppet;

static GhostPuppet sPup;

/* O(1)-ish ghost-area lookup: find the (level,area) in effect at a
   given stream index. The AREACHG events are sparse and frame-ascending (one per
   sub-area crossing), so the area at `idx` is the LAST event whose frame <= idx.
   A run crosses only a handful of boundaries, so this short linear scan is
   cheaper than a byte-per-frame table. (-1/-1 if the ghost has no events yet.) */
static void ghost_area_at(u32 idx, s16 *level, s16 *area) {
    s16 lv = -1, ar = -1;
    s32 i;
    for (i = 0; i < sPup.evtCount; i++) {
        if (gGhostAreaEvt[i].frame <= idx) {
            lv = (s16) gGhostAreaEvt[i].level;
            ar = (s16) gGhostAreaEvt[i].area;
        } else {
            break;   /* frame-ascending -> no later event can apply */
        }
    }
    *level = lv;
    *area  = ar;
}

/* Begin a race: seed the puppet at frame 0 of the loaded ghost. frameCount =
   the .uhg's recorded length, evtCount = its expanded AREACHG event count,
   starRun = the run ended on a star grab (so the puppet star-dances at the end). */
void ghost_race_start(u32 frameCount, s32 evtCount, s32 starRun) {
    sPup.active     = 1;
    sPup.idx        = 0;
    sPup.frameCount = frameCount;
    sPup.evtCount   = evtCount;
    sPup.starRun    = starRun;
    sPup.danceFrame = -1;
    if (frameCount > 0) {
        sPup.xf = gGhostXform[0];
    }
    ghost_area_at(0, &sPup.level, &sPup.area);
}

/* Advance one ghost-frame (called once per logic frame from GHOST_RACING). The
   index clamps at the last recorded pose; once there, a STAR run drives a
   synthesized star-dance frame counter (the recording stops at the grab, so the
   dance isn't in the stream — ghost_render plays MARIO_ANIM_STAR_DANCE off this). */
void ghost_race_advance(void) {
    if (!sPup.active) return;
    if (sPup.frameCount > 0 && sPup.idx + 1 < sPup.frameCount) {
        sPup.idx++;
        sPup.xf = gGhostXform[sPup.idx];
        ghost_area_at(sPup.idx, &sPup.level, &sPup.area);
    } else if (sPup.starRun) {
        /* finished the recorded run on a star grab -> play the star dance */
        if (sPup.danceFrame < 0) sPup.danceFrame = 0;
        else                     sPup.danceFrame++;
    }
}

void ghost_race_stop(void) {
    sPup.active = 0;
}

/* --- accessors (debug HUD now; render in M4.6) ---------------------------- */
s32 ghost_race_active(void) { return sPup.active; }
u32 ghost_race_idx(void)    { return sPup.idx; }
u32 ghost_race_frames(void) { return sPup.frameCount; }
s16 ghost_race_level(void)  { return sPup.level; }
s16 ghost_race_area(void)   { return sPup.area; }
s32 ghost_race_dance_frame(void) { return sPup.danceFrame; }   /* -1 = not dancing */
const GhostXform *ghost_race_xform(void) { return &sPup.xf; }

#endif /* PRACTICE_ENABLE_GHOSTS */
#endif /* PRACTICE_ROM */
