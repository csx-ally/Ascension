#include "config.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM
#if PRACTICE_ENABLE_ANGLE_DISPLAY

#include "angle_display.h"
#include "practice_gfx.h"
#include "../mario.h"

s32 gAngleDisplayEnabled = 0;
s32 gAngleDisplayLoc     = 0;  /* 0=SCREEN */
s32 gCachedAngle         = 0;

extern struct MarioState *gMarioState;

void angle_display_update(void) {
    if (gMarioState) gCachedAngle = (s32)(u16)gMarioState->faceAngle[1];
}

void angle_display_render(s32 *br_y) {
    if (!gAngleDisplayEnabled) return;
    if (gAngleDisplayLoc != 0) return;  /* 0 = SCREEN/BR stack */
    pgfx_str_r(PRACTICE_SCREEN_W - 4, *br_y, "A:");
    pgfx_int_r(PRACTICE_SCREEN_W - 4, *br_y, gCachedAngle);
    *br_y += gPgfxLH;
}

#endif

#endif /* PRACTICE_ROM (VANILLA-PURE translation-unit gate) */
