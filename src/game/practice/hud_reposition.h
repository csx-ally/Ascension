#ifndef PRACTICE_HUD_REPOSITION_H
#define PRACTICE_HUD_REPOSITION_H

#include "../../../include/types.h"

/* ---------------------------------------------------------------------------
   HUD reposition — every on-screen element gets a user-adjustable (dx, dy)
   offset on top of its default position. dx > 0 = right, dy > 0 = UP
   (game coords, y-up — render sites with y-down coordinates subtract dy).
   Offsets are edited with the cursor editor (HUD -> REPOSITION) and persisted
   by practice_settings.c.
   --------------------------------------------------------------------------- */

/* Element ids (settings-block format v3 — saved by index). */
#define HE_WK         0   /* wallkick popup */
#define HE_SSMSG      1   /* savestate SAVE/LOAD popup */
#define HE_INPUT      2   /* input display block */
#define HE_LIVES      3   /* vanilla lives counter */
#define HE_COINS      4   /* vanilla coin counter */
#define HE_STARS      5   /* vanilla star counter */
#define HE_POWER      6   /* vanilla power meter */
#define HE_CAMERA     7   /* vanilla camera status */
/* bottom-right value rows — each one INDIVIDUALLY movable. Contiguous ids in
   default-stack order (slot = id - HE_VROW_FIRST). */
#define HE_VAL_ANG    8
#define HE_VAL_FS     9
#define HE_VAL_VS    10
#define HE_VAL_LAG   11
#define HE_VAL_DUST  12
#define HE_FC_FRAMES 13   /* frame counter "F:" row */
#define HE_FC_LAG    14   /* lag counter "L:" row */
#define HE_VAL_S1    15   /* custom slots S1..S5 = 15..19 */
#define HE_STICKVAL  20   /* stick-values numbers (separate from INPUTS) */
#define HE_TIMER     21   /* practice timer block (main + realtimer + RTA) */
#define HE_COUNT     22

#define HE_VROW_FIRST HE_VAL_ANG
/* default position of a value row (right-aligned column, bottom-right) */
#define HE_VROW_X(e)  (316 + gHudOffX[e])
extern s32 gPgfxLH;   /* S32: scaled row step (18 or 36) */
#define HE_VROW_Y(e)  (8 + ((e) - HE_VROW_FIRST) * gPgfxLH + gHudOffY[e])

extern s16 gHudOffX[HE_COUNT];
extern s16 gHudOffY[HE_COUNT];

/* 1 while the reposition editor is open — element renderers force-show their
   element ("preview") and the vanilla HUD forces the power meter / camera. */
extern s32 gHudReposActive;

void hud_repos_open(void);
void hud_repos_close(void);
void hud_repos_update(u16 pressed);  /* call once per frame while editor open */
void hud_repos_render(void);         /* cursor + hover label + hint bar */
void hud_repos_reset_all(void);      /* all offsets back to 0 */

#endif
