#include "config.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM

/* hud_glue.c
 *
 * Replacement copy of the vanilla HUD renderer (src/game/hud.c render_hud and
 * the helpers that carried in-source practice changes). The vanilla file is
 * hook-free again; the patch pipeline redirects render_hud's entry here
 * (tools/practice_hooks.py, kind="j").
 *
 * Carried practice behaviour (1:1 from the former source hooks):
 *   - menu-open gate: the practice menu hides the ENTIRE vanilla HUD,
 *   - HUD>REPOSITION offsets (gHudOffX/Y) on every element + force-render
 *     while the editor is open,
 *   - negative star counter rendering for VALUES bindings ("M" minus),
 *   - hud_reset_power_meter for the practice level-(re)load path.
 *
 * Power-meter/camera STATE stays in the vanilla hud.c objects (de-static'd,
 * byte-neutral): sPowerMeterHUD, sPowerMeterStoredHealth,
 * sPowerMeterVisibleTimer, sCameraHUDStatus — so the vanilla animate/handle
 * helpers (reused below by extern call) operate on the same data.
 */

#include <PR/ultratypes.h>

#include "../../../include/sm64.h"
#include "../../../include/gfx_dimensions.h"
#include "../../../actors/common1.h"
#include "../game_init.h"
#include "../level_update.h"
#include "../camera.h"
#include "../print.h"
#include "../ingame_menu.h"
#include "../hud.h"
#include "../segment2.h"
#include "../area.h"
#include "../memory.h"

#if PRACTICE_ENABLE_VALUES
#include "values.h"   /* values_hud_override — VALUES value bound to the star/lives counter */
#endif
#if PRACTICE_HUD_INPASS
#include "practice_main.h"   /* practice_render_hud_inpass */
#endif

#if PRACTICE_ENABLE_MENU
#include "practice_menu.h"
#endif
#if PRACTICE_ENABLE_HUD_REPOSITION
#include "hud_reposition.h"
#define HUDR_X(e) gHudOffX[e]
#define HUDR_Y(e) gHudOffY[e]
#if PRACTICE_ENABLE_HUD_CUSTOM
#include "hud_custom.h"
/* editor open: force-render an element (per its SHOW toggle) even when the
   game currently hides it — e.g. the coin count outside a course */
#define HUDR_FORCE(show) (gHudReposActive && (show))
#else
#define HUDR_FORCE(show) gHudReposActive
#endif
#else
#define HUDR_X(e) 0
#define HUDR_Y(e) 0
#define HUDR_FORCE(show) 0
#endif

/* hud.c's file-local power-meter struct (layout identical to hud.c) */
struct PowerMeterHUD {
    s8 animation;
    s16 x;
    s16 y;
    f32 unused;
};

/* vanilla hud.c state + helpers (de-static'd where needed — byte-neutral) */
extern s16 sPowerMeterStoredHealth;
extern struct PowerMeterHUD sPowerMeterHUD;
extern s32 sPowerMeterVisibleTimer;
extern s16 sCameraHUDStatus;
extern void render_hud_tex_lut(s32 x, s32 y, u8 *texture);
extern void render_hud_small_tex_lut(s32 x, s32 y, u8 *texture);
extern void render_power_meter_health_segment(s16 numHealthWedges);
extern void handle_power_meter_actions(s16 numHealthWedges);
extern void animate_power_meter_emphasized(void);
extern void animate_power_meter_deemphasizing(void);
extern void animate_power_meter_hiding(void);
extern void render_hud_keys(void);
extern void render_hud_timer(void);

#ifdef VERSION_JP
#define HUD_TOP_Y 210
#define HUD_STARS_X 73
#else
#define HUD_TOP_Y 209
#define HUD_STARS_X 78
#endif

/**
 * Practice ROM: force the power meter fully hidden and treat health as full.
 * Called from the practice level-(re)load path so a damaged previous attempt
 * does not slide its power meter into the fresh attempt — together with health
 * being refilled to 0x880 this keeps the meter off-screen when Mario respawns.
 * (Moved here from hud.c — operates on the de-static'd vanilla state.)
 */
void hud_reset_power_meter(void) {
    sPowerMeterHUD.animation = POWER_METER_HIDDEN;
    sPowerMeterHUD.y = 200;
    sPowerMeterStoredHealth = 8;
    sPowerMeterVisibleTimer = 0;
}

/* render_dl_power_meter copy with the REPOSITION offset. */
static void practice_render_dl_power_meter(s16 numHealthWedges) {
    Mtx *mtx = alloc_display_list(sizeof(Mtx));

    if (mtx == NULL) {
        return;
    }

    guTranslate(mtx, (f32)(sPowerMeterHUD.x + HUDR_X(HE_POWER)),
                (f32)(sPowerMeterHUD.y + HUDR_Y(HE_POWER)), 0);

    gSPMatrix(gDisplayListHead++, VIRTUAL_TO_PHYSICAL(mtx++),
              G_MTX_MODELVIEW | G_MTX_MUL | G_MTX_PUSH);
    gSPDisplayList(gDisplayListHead++, &dl_power_meter_base);

    if (numHealthWedges != 0) {
        gSPDisplayList(gDisplayListHead++, &dl_power_meter_health_segments_begin);
        render_power_meter_health_segment(numHealthWedges);
        gSPDisplayList(gDisplayListHead++, &dl_power_meter_health_segments_end);
    }

    gSPPopMatrix(gDisplayListHead++, G_MTX_MODELVIEW);
}

/* render_hud_power_meter copy (repos force + animation dispatch as if/else). */
static void practice_render_hud_power_meter(void) {
    s16 shownHealthWedges = gHudDisplay.wedges;

#if PRACTICE_ENABLE_HUD_REPOSITION
    /* reposition editor: force the meter on screen at its (offset) rest pos */
    if (gHudReposActive) {
        s16 savedY = sPowerMeterHUD.y;
        sPowerMeterHUD.y = 200;
        practice_render_dl_power_meter(8);
        sPowerMeterHUD.y = savedY;
        return;
    }
#endif

    if (sPowerMeterHUD.animation != POWER_METER_HIDING) {
        handle_power_meter_actions(shownHealthWedges);
    }

    if (sPowerMeterHUD.animation == POWER_METER_HIDDEN) {
        return;
    }

    /* vanilla switch -> if/else (jump-table guard) */
    if (sPowerMeterHUD.animation == POWER_METER_EMPHASIZED) {
        animate_power_meter_emphasized();
    } else if (sPowerMeterHUD.animation == POWER_METER_DEEMPHASIZING) {
        animate_power_meter_deemphasizing();
    } else if (sPowerMeterHUD.animation == POWER_METER_HIDING) {
        animate_power_meter_hiding();
    }

    practice_render_dl_power_meter(shownHealthWedges);

    sPowerMeterVisibleTimer++;
}

/* hud_glyph_tinted + hud_star_color were REMOVED. They existed only to
   PRIM-tint the star glyph in the negative-VALUES branch of practice_render_hud_
   stars; that immediate 1-CYCLE texrect left RDP state that garbled the power
   meter drawn right after it (the "Regenbogen-Power-Meter beim Gegner-Treffer"
   bug, only with a speed value bound to STARS). The star now uses the normal COPY
   glyph everywhere; misc-colors already tints the star TEXTURE, so the colour is
   unaffected — only the broken PRIM-tint path is gone. */

/* render_hud_mario_lives copy with the REPOSITION offset. */
static void practice_render_hud_mario_lives(void) {
    s32 ox = HUDR_X(HE_LIVES);
    s32 oy = HUDR_Y(HE_LIVES);
    s32 lives = gHudDisplay.lives;
#if PRACTICE_ENABLE_VALUES
    /* VALUES bind replaces only the DISPLAYED number (local copy); the real
       gHudDisplay.lives is left untouched (see practice_render_hud_stars). */
    { s32 v; if (values_hud_override(VAL_BIND_LIVES, &v)) lives = v; }
#endif
    print_text(GFX_DIMENSIONS_RECT_FROM_LEFT_EDGE(22) + ox, HUD_TOP_Y + oy, ","); /* Mario head */
    print_text(GFX_DIMENSIONS_RECT_FROM_LEFT_EDGE(38) + ox, HUD_TOP_Y + oy, "*"); /* 'X' glyph */
    print_text_fmt_int(GFX_DIMENSIONS_RECT_FROM_LEFT_EDGE(54) + ox, HUD_TOP_Y + oy, "%d", lives);
}

/* render_hud_coins copy with the REPOSITION offset. */
static void practice_render_hud_coins(void) {
    s32 ox = HUDR_X(HE_COINS);
    s32 oy = HUDR_Y(HE_COINS);
    print_text(168 + ox, HUD_TOP_Y + oy, "+"); /* coin */
    print_text(184 + ox, HUD_TOP_Y + oy, "*"); /* 'X' glyph */
    print_text_fmt_int(198 + ox, HUD_TOP_Y + oy, "%d", gHudDisplay.coins);
}

/* render_hud_stars copy: REPOSITION offset + negative VALUES binding. */
static void practice_render_hud_stars(void) {
    s8 showX = 0;
    s32 ox = HUDR_X(HE_STARS);
    s32 oy = HUDR_Y(HE_STARS);
    s32 stars = gHudDisplay.stars;

#if PRACTICE_ENABLE_VALUES
    /* VALUES tab: a bound FSpeed/VSpeed/Lag replaces ONLY this displayed number
       (local copy). gHudDisplay.stars itself MUST stay the real save-file count,
       because the engine reads it for star-GATING in the castle — the courtyard/
       BBH Boo (SPAWN_CASTLE_BOO_STAR_REQUIREMENT), the 120-star Bowser door, the
       10-star wing-cap. Persisting the bound value here made those gates think a
       120-star file had only e.g. 2 stars, so the Boo/entrance never spawned. */
    { s32 v; if (values_hud_override(VAL_BIND_STARS, &v)) stars = v; }
#endif

    if (gHudFlash == 1 && gGlobalTimer & 8) {
        return;
    }

    /* practice: a VALUES-tab value bound to the star counter can be NEGATIVE (backwards
       FSpeed / falling VSpeed). In the HUD font the '-' glyph is the STAR, so a normal
       "-75" would draw a second star — instead show an 'M' (minus) where the 'x' goes and
       the unsigned magnitude. Saves the sign char, so up to 3 digits fit the tight corner. */
    if (stars < 0) {
        /* draw the star with the NORMAL COPY glyph (deferred print_text),
           NOT hud_glyph_tinted. The tinted 1-CYCLE texrect left RDP state that
           garbled the power meter drawn right after — the "Power-Meter wird beim
           Gegner-Treffer kurz zu Regenbogen-Müll" bug. It only showed when a speed
           value was bound to STARS (so the value could go negative and reach this
           branch). Same glyph as the positive case → consistent; the star keeps
           any misc-colors TEXTURE tint, it's just not PRIM-tinted (orange) here. */
        print_text(GFX_DIMENSIONS_RECT_FROM_RIGHT_EDGE(HUD_STARS_X) + ox, HUD_TOP_Y + oy, "-"); /* star */
        print_text(GFX_DIMENSIONS_RECT_FROM_RIGHT_EDGE(HUD_STARS_X) + 16 + ox, HUD_TOP_Y + oy, "M"); /* minus */
        print_text_fmt_int(14 + GFX_DIMENSIONS_RECT_FROM_RIGHT_EDGE(HUD_STARS_X - 16) + ox,
                           HUD_TOP_Y + oy, "%d", -(s32) stars);
        return;
    }

    if (stars < 100) {
        showX = 1;
    }

    print_text(GFX_DIMENSIONS_RECT_FROM_RIGHT_EDGE(HUD_STARS_X) + ox, HUD_TOP_Y + oy, "-"); /* star */
    if (showX == 1) {
        print_text(GFX_DIMENSIONS_RECT_FROM_RIGHT_EDGE(HUD_STARS_X) + 16 + ox, HUD_TOP_Y + oy, "*");
    }
    print_text_fmt_int((showX * 14) + GFX_DIMENSIONS_RECT_FROM_RIGHT_EDGE(HUD_STARS_X - 16) + ox,
                       HUD_TOP_Y + oy, "%d", stars);
}

/* render_hud_camera_status copy: REPOSITION offset + editor placeholder.
   Dispatches as if/else (jump-table guard); reads the vanilla sCameraHUDStatus
   that camera.c keeps writing through set_hud_camera_status. */
static void practice_render_hud_camera_status(void) {
    u8 *(*cameraLUT)[6];
    s32 x;
    s32 y;
    s16 camStatus = sCameraHUDStatus;
    s16 modeGroup;
    s16 cModeGroup;

#if PRACTICE_ENABLE_HUD_REPOSITION
    /* reposition editor: always show an icon so it can be grabbed */
    if (gHudReposActive && camStatus == CAM_STATUS_NONE) {
        camStatus = CAM_STATUS_LAKITU;
    }
#endif

    /* EXTREME-OPT: bail on the common hidden-camera path BEFORE the segmented_to_virtual
       LUT resolve + coord math (all unused on the NONE path). */
    if (camStatus == CAM_STATUS_NONE) {
        return;
    }

    cameraLUT = segmented_to_virtual(&main_hud_camera_lut);
    x = GFX_DIMENSIONS_RECT_FROM_RIGHT_EDGE(54) + HUDR_X(HE_CAMERA);
    y = 205 - HUDR_Y(HE_CAMERA);

    gSPDisplayList(gDisplayListHead++, dl_hud_img_begin);
    render_hud_tex_lut(x, y, (*cameraLUT)[GLYPH_CAM_CAMERA]);

    modeGroup = camStatus & CAM_STATUS_MODE_GROUP;
    if (modeGroup == CAM_STATUS_MARIO) {
        render_hud_tex_lut(x + 16, y, (*cameraLUT)[GLYPH_CAM_MARIO_HEAD]);
    } else if (modeGroup == CAM_STATUS_LAKITU) {
        render_hud_tex_lut(x + 16, y, (*cameraLUT)[GLYPH_CAM_LAKITU_HEAD]);
    } else if (modeGroup == CAM_STATUS_FIXED) {
        render_hud_tex_lut(x + 16, y, (*cameraLUT)[GLYPH_CAM_FIXED]);
    }

    cModeGroup = camStatus & CAM_STATUS_C_MODE_GROUP;
    if (cModeGroup == CAM_STATUS_C_DOWN) {
        render_hud_small_tex_lut(x + 4, y + 16, (*cameraLUT)[GLYPH_CAM_ARROW_DOWN]);
    } else if (cModeGroup == CAM_STATUS_C_UP) {
        render_hud_small_tex_lut(x + 4, y - 8, (*cameraLUT)[GLYPH_CAM_ARROW_UP]);
    }

    gSPDisplayList(gDisplayListHead++, dl_hud_img_end);
}

/**
 * render_hud REPLACEMENT (patched over the vanilla entry).
 * Vanilla flow 1:1 + the practice menu gate and the repos/values helpers.
 */
void practice_render_hud(void) {
    s16 hudDisplayFlags = gHudDisplay.flags;

    /* MARIO 64 colour preset: recolour the shared HUD glyph textures BEFORE the
       vanilla lives/coin/star counters draw, so they pick up the colour too. */
    pgfx_hud_recolor_tick();

#if PRACTICE_ENABLE_MENU
    /* Practice menu open: hide the ENTIRE vanilla HUD (lives, coins, stars,
       power meter, camera, vanilla timer) — only the menu and its own timer
       overlay render. Pure render gate, no state is touched, so closing the
       menu brings the full HUD back on the very next frame. The REPOSITION
       editor is exempt (it needs everything visible to drag). */
    if (practice_menu_is_open()
#if PRACTICE_ENABLE_HUD_REPOSITION
        && !practice_menu_repos_active()
#endif
    ) {
        return;
    }
#endif

    if (hudDisplayFlags == HUD_DISPLAY_NONE) {
        sPowerMeterHUD.animation = POWER_METER_HIDDEN;
        sPowerMeterStoredHealth = 8;
        sPowerMeterVisibleTimer = 0;
    } else {
        create_dl_ortho_matrix();

        if (gCurrentArea != NULL && gCurrentArea->camera->mode == CAMERA_MODE_INSIDE_CANNON) {
            render_hud_cannon_reticle();
        }

        if ((hudDisplayFlags & HUD_DISPLAY_FLAG_LIVES) || HUDR_FORCE(gHudShowLives)) {
            practice_render_hud_mario_lives();
        }

        if ((hudDisplayFlags & HUD_DISPLAY_FLAG_COIN_COUNT) || HUDR_FORCE(gHudShowCoins)) {
            practice_render_hud_coins();
        }

        if ((hudDisplayFlags & HUD_DISPLAY_FLAG_STAR_COUNT) || HUDR_FORCE(gHudShowStars)) {
            practice_render_hud_stars();
        }

        if (hudDisplayFlags & HUD_DISPLAY_FLAG_KEYS) {
            render_hud_keys();
        }

        if ((hudDisplayFlags & HUD_DISPLAY_FLAG_CAMERA_AND_POWER) || HUDR_FORCE(gHudShowPower)) {
            practice_render_hud_power_meter();
            practice_render_hud_camera_status();
        }

        if (hudDisplayFlags & HUD_DISPLAY_FLAG_TIMER) {
            render_hud_timer();
        }

#if PRACTICE_HUD_INPASS
        /* draw the practice HUD elements HERE, riding the vanilla HUD
           pass's valid scissor/ortho — no separate overlay frame (pgfx skips
           its frame setup). Inside the flags!=NONE branch so the scissor is
           known-good (avoids the stale-scissor COPY-texrect RDP wedge). */
        practice_render_hud_inpass();
#endif
    }
}

#endif /* PRACTICE_ROM */
