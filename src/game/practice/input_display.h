#ifndef PRACTICE_INPUT_DISPLAY_H
#define PRACTICE_INPUT_DISPLAY_H
#include "../../../include/types.h"
extern s32 gInputDisplayEnabled;
extern s32 gStickValuesOn;          /* raw stick X/Y text display (excl. with above) */
void input_excl_display(void);      /* menu onChange: mutual exclusion */
void input_excl_stick(void);
void input_display_render(void);
#endif
