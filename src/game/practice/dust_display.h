#ifndef PRACTICE_DUST_DISPLAY_H
#define PRACTICE_DUST_DISPLAY_H
#include "../../../include/types.h"

extern s32 gDustDisplayEnabled;

void dust_display_update(void);
void dust_display_render(s32 *br_y);
#endif
