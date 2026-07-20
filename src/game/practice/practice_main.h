#ifndef PRACTICE_MAIN_H
#define PRACTICE_MAIN_H
#include "../../../include/types.h"
#include "config.h"   /* PRACTICE_ENABLE_RDP_DIAG (FCELL) */

/* Phase-0 per-feature CPU cost cells. Each FCELL brackets a feature's render with
   osGetCount; the HUD shows µs/frame per feature so you see exactly what each draw
   costs. FC_SCENE = the whole scene geo render (incl. the ghost Mario, which renders
   inside geo_process_root) — toggle the ghost to read its delta. */
enum { FC_INPUT = 0, FC_TIMER, FC_SAVES, FC_VALUES, FC_GHUD, FC_SCENE,
       FC_OBJ,    /* area_update_objects: all behaviours + Mario + collision */
       FC_COLL,   /* find_floor + find_wall + find_ceil (subset of OBJ + camera) */
       FC_N };
extern u32 gFeatTicks[FC_N];   /* accumulated this frame */
extern u32 gFeatUs[FC_N];      /* µs, frozen per frame for display */
#if PRACTICE_ENABLE_RDP_DIAG
#define FCELL(i, expr) { u32 _fc = osGetCount(); { expr; } gFeatTicks[i] += osGetCount() - _fc; }
#else
#define FCELL(i, expr) { expr; }
#endif
void practice_main_update(void);
void practice_main_render(void);
void practice_render_hud_inpass(void); /* HUD elements drawn inside the vanilla HUD pass */
void practice_global_update(void);  /* menu open/nav — runs in EVERY game state */
s32  practice_is_paused(void);
void practice_invalidate_heal_level(void); /* force timer restart on next Mario spawn */

/* Menu-triggered warps are deferred and executed from practice_main_update
   (inside play_mode_normal, AFTER warp_area) so sWarpDest is set at the correct
   point in the frame. Setting it from the global pre-update hook makes
   warp_area fire init_mario_after_warp spuriously and corrupts the warp. */
extern s32 gPracticeSkipActSel;   /* next menu warp: 1 = no star/act selector */
void practice_request_levelsel_warp(s16 level, s16 area, s16 node, s16 arg);
void practice_request_level_reset(void);

/* special practice "scenario" attached to a level-select OTHER warp.
   Persists across L-resets so the scenario re-arms on every reset; cleared when
   warping anywhere else from the menu. */
#define PRACTICE_SCENARIO_NONE        0
#define PRACTICE_SCENARIO_WDW_TOWN    1   /* spawn on the WDW town floor, water LOW */
#define PRACTICE_SCENARIO_LAKITU_SKIP 2   /* castle-grounds start, blank save + intro Lakitu */
#define PRACTICE_SCENARIO_15HMC       3   /* HMC-exit-star spawn: 15-star save + MIPS 15 (temp) */
extern s32 gPracticeScenario;
extern s32 gPracticeLakituArm;    /* one-shot: show DIALOG_033 once Mario has spawned */
extern s32 gLakituCamHold;        /* 1 = pin the cam (practice_lakitu_cam_apply) */
void practice_lakitu_cam_apply(void);   /* call AFTER update_camera (engine_glue) */
void practice_lakitu_skip_teardown(void); /* clear ALL Lakitu-skip transient state on scenario exit */

/* CUSTOM warp camera restore (gCustomCam in savestates.h). Armed after the warp
   request; applied at engine_glue's reset_camera hook on the warp-in. */
extern s32 gCustomCamPending;
extern s16 gCustomCamLevel;
extern s16 gCustomCamArea;
void practice_arm_custom_cam(s16 level, s16 area);
#endif

void practice_audio_unfade(void);
