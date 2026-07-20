#ifndef PRACTICE_ANGLE_DISPLAY_H
#define PRACTICE_ANGLE_DISPLAY_H
#include "../../../include/types.h"

/* gAngleDisplayLoc: 0=SCREEN(bottom-right), 1=LIVES, 2=STARS, 3=COINS */
extern s32 gAngleDisplayEnabled;
extern s32 gAngleDisplayLoc;
extern s32 gCachedAngle;

void angle_display_update(void);
void angle_display_render(s32 *br_y);
#endif
