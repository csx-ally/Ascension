#include "config.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM
#if PRACTICE_ENABLE_DUST_DISPLAY

#include "dust_display.h"
#include "practice_gfx.h"
#include "../mario.h"
#include "../../../include/sm64.h"

s32 gDustDisplayEnabled = 0;

static s32 sDustActive      = 0;
static s32 sDustTimer       = 0;
static s32 sDustDuringDive  = 0;
static u32 sPrevAction      = 0;
#define DUST_SHOW_FRAMES 8

extern struct MarioState *gMarioState;

void dust_display_update(void) {
    u32 action;
    if (!gDustDisplayEnabled || !gMarioState) return;

    action = gMarioState->action;

    /* Accumulate dust while in the belly slide; clear on unrelated actions. */
    if (action == ACT_DIVE_SLIDE) {
        /* Kill any leftover display from a prior rollout so DST can't bleed
           into this slide's duration. */
        sDustActive = 0;
        sDustTimer  = 0;
        if (gMarioState->particleFlags & PARTICLE_DUST) {
            sDustDuringDive = 1;
        }
    } else if (action != ACT_FORWARD_ROLLOUT && action != ACT_BACKWARD_ROLLOUT) {
        sDustDuringDive = 0;
    }

    /* Trigger on the exact transition from dive slide to either rollout. */
    if ((action == ACT_FORWARD_ROLLOUT || action == ACT_BACKWARD_ROLLOUT)
            && sPrevAction == ACT_DIVE_SLIDE) {
        if (sDustDuringDive) {
            sDustActive     = 1;
            sDustTimer      = DUST_SHOW_FRAMES;
            sDustDuringDive = 0;
        }
    } else if (sDustTimer > 0) {
        sDustTimer--;
        if (sDustTimer == 0) sDustActive = 0;
    }

    sPrevAction = action;
}

void dust_display_render(s32 *br_y) {
    if (!gDustDisplayEnabled) return;
    if (!sDustActive) return;
    pgfx_str_r(PRACTICE_SCREEN_W - 4, *br_y, "DST");
    *br_y += gPgfxLH;
}

#endif

#endif /* PRACTICE_ROM (VANILLA-PURE translation-unit gate) */
