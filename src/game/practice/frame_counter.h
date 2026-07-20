#ifndef PRACTICE_FRAME_COUNTER_H
#define PRACTICE_FRAME_COUNTER_H
#include "../../../include/types.h"
extern s32 gFrameCounterEnabled;
extern s32 gLagCounterEnabled;
extern u32 gPracticeFrameCount;
extern u32 gLagFrameCount;
extern u32 gDustFrameCount;   /* per-try dust-frame counter (values.c increments) */
void frame_counter_on_level_load(void);
void frame_counter_reset_lag(void);
void frame_counter_skip_gap(void);   /* exclude a load stall from the lag counter */   /* L-reset / retry */
s32  frame_counter_get_lag(void);    /* savestate: capture lag total at save  */
void frame_counter_set_lag(s32 v);   /* savestate: restore lag total on load  */
void frame_counter_vblank(void);      /* VI-handler hook (empty — see .c) */
void frame_counter_update(void);      /* once per game loop: lag accumulation */
void frame_counter_render(s32 *br_y);
#endif
