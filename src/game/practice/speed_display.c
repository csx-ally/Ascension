#include "config.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM
#if PRACTICE_ENABLE_SPEED_DISPLAY

#include "speed_display.h"
#include "practice_gfx.h"
#include "../mario.h"

s32 gSpeedDisplayEnabled = 0;
s32 gSpeedDisplayLoc     = 0;  /* 0=SCREEN */
s32 gCachedHSpeed        = 0;
s32 gCachedVSpeed        = 0;

extern struct MarioState *gMarioState;

static s32 isqrt(s32 n) {
    s32 x, y;
    if (n <= 0) return 0;
    x = n; y = 1;
    while (x > y) { x = (x + y) / 2; y = n / x; }
    return x;
}

void speed_display_update(void) {
    /* idle fast-path -- no isqrt/FPU work while the display is off */
    if (!gSpeedDisplayEnabled) return;
    if (gMarioState == NULL) return;
    gCachedHSpeed = isqrt((s32)(gMarioState->vel[0] * gMarioState->vel[0]
                              + gMarioState->vel[2] * gMarioState->vel[2]));
    gCachedVSpeed = (s32)gMarioState->vel[1];
}

void speed_display_render(s32 *br_y) {
    if (!gSpeedDisplayEnabled) return;
    if (gSpeedDisplayLoc != 0) return;  /* 0 = SCREEN/BR stack */
    pgfx_str_r(PRACTICE_SCREEN_W - 4, *br_y, "H:");
    pgfx_int_r(PRACTICE_SCREEN_W - 4, *br_y, gCachedHSpeed);
    *br_y += gPgfxLH;
    pgfx_str_r(PRACTICE_SCREEN_W - 4, *br_y, "V:");
    pgfx_int_r(PRACTICE_SCREEN_W - 4, *br_y, gCachedVSpeed);
    *br_y += gPgfxLH;
}

#endif

#endif /* PRACTICE_ROM (VANILLA-PURE translation-unit gate) */
