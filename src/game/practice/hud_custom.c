#include "config.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM
#if PRACTICE_ENABLE_HUD_CUSTOM

#include "hud_custom.h"
#include "../level_update.h"
#include "frame_counter.h"
#if PRACTICE_ENABLE_VALUES
#include "values.h"
#endif

s32 gHudLivesMode = HUD_SLOT_NORMAL;
s32 gHudStarsMode = HUD_SLOT_NORMAL;
s32 gHudCoinsMode = HUD_SLOT_NORMAL;

s32 gHudShowLives = 1;
s32 gHudShowCoins = 1;
s32 gHudShowStars = 1;
s32 gHudShowPower = 1;

/* The VALUES tab (values.c) owns the binding: FSpeed/VSpeed/Lag can each bind to STARS
   or LIVES; values_hud_override() reports the bound value (incl. 0 / negative) and is
   applied below. Coins is NOT a bind target. */

void hud_custom_apply(void) {
#if PRACTICE_DIAG_KILL
    return;
#endif

    /*
     * update_hud_values() only manages HUD_DISPLAY_FLAG_COIN_COUNT and
     * HUD_DISPLAY_FLAG_EMPHASIZE_POWER each frame.  All other flags
     * (LIVES, STAR_COUNT, CAMERA_AND_POWER) are set once in init_level()
     * and never restored by the engine — so we must explicitly SET them
     * each frame when the user wants them shown, not just clear them.
     */
    if (gHudShowLives)
        gHudDisplay.flags |= HUD_DISPLAY_FLAG_LIVES;
    else
        gHudDisplay.flags &= ~HUD_DISPLAY_FLAG_LIVES;

    if (gHudShowStars)
        gHudDisplay.flags |= HUD_DISPLAY_FLAG_STAR_COUNT;
    else
        gHudDisplay.flags &= ~HUD_DISPLAY_FLAG_STAR_COUNT;

    if (gHudShowPower)
        gHudDisplay.flags |= HUD_DISPLAY_FLAG_CAMERA_AND_POWER;
    else
        gHudDisplay.flags &= ~HUD_DISPLAY_FLAG_CAMERA_AND_POWER;

    /* Coins: let update_hud_values handle the course-based logic; only override to hide */
    if (!gHudShowCoins)
        gHudDisplay.flags &= ~HUD_DISPLAY_FLAG_COIN_COUNT;

    /* VALUES tab: a bound FSpeed/VSpeed/Lag replaces the displayed lives/star
       NUMBER. This is applied LOCALLY at render time in practice_render_hud_mario_
       lives() / practice_render_hud_stars() (hud_glue.c) — NOT here. Writing the
       bound value into gHudDisplay.lives/stars persisted it past the HUD render
       into the next frame's object updates, and the engine reads gHudDisplay.stars
       for star-GATING (courtyard/BBH Boo, 120-star Bowser, wing cap) — so a bound
       value made a 120-star file fail those gates. Keep gHudDisplay.* authoritative. */
}

#endif

#endif /* PRACTICE_ROM (VANILLA-PURE translation-unit gate) */
