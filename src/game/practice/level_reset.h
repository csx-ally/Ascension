#ifndef PRACTICE_LEVEL_RESET_H
#define PRACTICE_LEVEL_RESET_H
#include "../../../include/types.h"

#define RESET_MODE_LEVEL 0   /* full reload, area 1, white fade (default) */
#define RESET_MODE_WARP  1   /* reload last entered area/sub-area */
#define RESET_MODE_STAR  2   /* reload area 1 with gCurrActNum=0 (star select) */
#define RESET_MODE_SLEVEL 3  /* full clean reload, previously-chosen star auto-selected */

extern s32 gResetMode;
extern s32 gLResetEnabled;   /* master L-reset enable (RESET tab) */
extern s32 gPracticeResetLivesPending;
extern s32 gPracticeBlockPiranhaMusic;

void practice_level_reset(void);       /* called by L button */
void practice_level_reset_track(void);
s32  practice_entry_cam_apply(void);    /* Hub-Reset-Kamera (1 = gesetzt) */
void practice_lakitu_release_cam(void); /* exact captured cam on textbox close */
void practice_level_reset_forget(void); /* call every frame to update warp-reset point */
void practice_note_instant_warp(void);  /* Bug#4: a same-area instant warp = the live WARP-reset target */
void practice_warp_pt_clear(void);       /* Bug#4: a genuine node warp supersedes a captured instant warp */
s32  practice_warp_pt_take_override(s16 *yaw, f32 *px, f32 *py, f32 *pz); /* Bug#4: one-shot spawn-pos override */
#endif
