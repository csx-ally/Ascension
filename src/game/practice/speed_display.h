#ifndef PRACTICE_SPEED_DISPLAY_H
#define PRACTICE_SPEED_DISPLAY_H
#include "../../../include/types.h"

/* gSpeedDisplayLoc: 0=SCREEN(bottom-right), 1=LIVES, 2=STARS, 3=COINS */
extern s32 gSpeedDisplayEnabled;
extern s32 gSpeedDisplayLoc;
extern s32 gCachedHSpeed;
extern s32 gCachedVSpeed;

void speed_display_update(void);
void speed_display_render(s32 *br_y);
#endif
