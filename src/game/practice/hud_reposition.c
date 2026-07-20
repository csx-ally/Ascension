#include "config.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM
#if PRACTICE_ENABLE_HUD_REPOSITION

#include "hud_reposition.h"
#include "practice_settings.h"
#include "practice_menu.h"        /* gMenuSound (click feedback) */
#include "../../audio/external.h"
#include "../../../include/sounds.h"
#include "practice_gfx.h"
#include "../game_init.h"
#include "../../../include/PR/os_cont.h"

#if PRACTICE_ENABLE_VALUES
#include "values.h"
#endif
#if PRACTICE_ENABLE_SAVESTATES
#include "savestates.h"
#endif
#if PRACTICE_ENABLE_INPUT_DISPLAY
#include "input_display.h"
#endif
#if PRACTICE_ENABLE_FRAME_COUNTER
#include "frame_counter.h"
#endif
#if PRACTICE_ENABLE_HUD_CUSTOM
#include "hud_custom.h"
#endif
#if PRACTICE_ENABLE_TIMER
#include "timer.h"
#endif

s16 gHudOffX[HE_COUNT];
s16 gHudOffY[HE_COUNT];
s32 gHudReposActive = 0;

/* ---------------------------------------------------------------------------
   Element registry — base hit boxes in game coords (y-up, x = LEFT edge of the
   box, y = BOTTOM edge). The boxes mirror the default positions hardcoded in
   the individual render sites; offsets shift them at runtime.
   --------------------------------------------------------------------------- */
typedef struct {
    const char *name;
    s16 x, y, w, h;
} ReposElem;

static const ReposElem sElems[HE_COUNT] = {
    /* HE_WK */ { "WALLKICK",  249, 162,  30,  9 },
    /* HE_SSMSG */ { "SAVESTATE",  22, 184,  72,  9 },
    /* HE_INPUT */ { "INPUTS",      8,  18, 116, 46 },
    /* HE_LIVES */ { "LIVES",      22, 209,  64, 16 },
    /* HE_COINS */ { "COINS",     168, 209,  62, 16 },
    /* HE_STARS */ { "STARS",     242, 209,  76, 16 },
    /* HE_POWER */ { "POWER",     108, 168,  64, 64 },
    /* HE_CAMERA */ { "CAMERA",    266,  19,  32, 16 },
    /* value rows: x/y filled from the HE_VROW_* formulas (see elem_box) */
    /* HE_VAL_ANG */ { "ANGLE",     226,   8,  90,  9 },
    /* HE_VAL_FS */ { "FSPEED",    226,  26,  90,  9 },
    /* HE_VAL_VS */ { "VSPEED",    226,  44,  90,  9 },
    /* HE_VAL_LAG */ { "LAG",       226,  62,  90,  9 },
    /* HE_VAL_DUST */ { "DUST",      226,  80,  90,  9 },
    /* HE_FC_FRAMES */ { "FRAMES",    226,  98,  90,  9 },
    /* HE_FC_LAG */ { "LAGCOUNT",  226, 116,  90,  9 },
    /* HE_VAL_S1 */ { "SLOT 1",    226, 134,  90,  9 },
    /* HE_VAL_S2 */ { "SLOT 2",    226, 152,  90,  9 },
    /* HE_VAL_S3 */ { "SLOT 3",    226, 170,  90,  9 },
    /* HE_VAL_S4 */ { "SLOT 4",    226, 188,  90,  9 },
    /* HE_VAL_S5 */ { "SLOT 5",    226, 206,  90,  9 },
    /* HE_STICKVAL */ { "STICK VAL",  12,  26,  20, 24 },
    /* HE_TIMER */ { "TIMER",     232, 150,  80, 34 },
};

/* if/else statt switch: IDO-Jump-Tables im Practice-Segment trafen einen
   layoutabhängigen binutils-2.45-HI16/LO16-Reloc-Fehlgriff (lokales .rodata-
   Sektionssymbol) — der update_level-Dispatch sprang nach 0x54494D45 ("TIME")
   und killte den Boot. KEINE switch-Statements im Pak-Segment verwenden! */
static s32 elem_enabled(s32 e) {
#if PRACTICE_ENABLE_VALUES
    if (e == HE_WK)        return gValWkOn;
    if (e == HE_VAL_ANG)   return gValAngleOn;
    if (e == HE_VAL_FS)    return gValFSpeedOn && gValFSpeedBind == VAL_BIND_SCREEN;
    if (e == HE_VAL_VS)    return gValVSpeedOn && gValVSpeedBind == VAL_BIND_SCREEN;
    if (e == HE_VAL_LAG)   return gValLagOn && gValLagBind == VAL_BIND_SCREEN;
    if (e == HE_VAL_DUST)  return gValDustOn;
    if (e >= HE_VAL_S1 && e <= HE_VAL_S1 + 4) {
        return gValCustomOn && values_custom_get_addr(e - HE_VAL_S1) != 0;
    }
#endif
#if PRACTICE_ENABLE_FRAME_COUNTER
    if (e == HE_FC_FRAMES) return gFrameCounterEnabled;
    if (e == HE_FC_LAG)    return gLagCounterEnabled;
#endif
#if PRACTICE_ENABLE_SAVESTATES
    if (e == HE_SSMSG)     return gSavestatesEnabled;
#endif
#if PRACTICE_ENABLE_INPUT_DISPLAY
    if (e == HE_INPUT)     return gInputDisplayEnabled;
    if (e == HE_STICKVAL)  return gStickValuesOn;
#endif
#if PRACTICE_ENABLE_HUD_CUSTOM
    if (e == HE_LIVES)     return gHudShowLives;
    if (e == HE_COINS)     return gHudShowCoins;
    if (e == HE_STARS)     return gHudShowStars;
    if (e == HE_POWER)     return gHudShowPower;
    if (e == HE_CAMERA)    return gHudShowPower;
#endif
#if PRACTICE_ENABLE_TIMER
    if (e == HE_TIMER)     return gTimerEnabled;
#endif
    return 0;
}

/* ---------------------------------------------------------------------------
   Editor state
   --------------------------------------------------------------------------- */
static s32 sCurX = 160, sCurY = 120;   /* cursor (game coords) */
static s32 sGrab = -1;                 /* grabbed element id, -1 = none */
static s16 sGrabDX, sGrabDY;           /* offset minus cursor at grab */

void hud_repos_open(void) {
    gHudReposActive = 1;
    sGrab = -1;
    sCurX = 160;
    sCurY = 120;
}

void hud_repos_close(void) {
    gHudReposActive = 0;
    sGrab = -1;
}

void hud_repos_reset_all(void) {
    s32 e;
    for (e = 0; e < HE_COUNT; e++) {
        gHudOffX[e] = 0;
        gHudOffY[e] = 0;
    }
}

/* Base box (BEFORE the runtime offset). The value rows are right-aligned at
   x=316 and stacked by gPgfxLH, so their box must be derived from the SAME
   formula the render uses (HE_VROW_*) — the static table is only correct for
   the default 18px line height; MARIO 64 (gPgfxLH=27, 16px glyphs) needs the
   live values or the grab box drifts away from the visible text. */
static void elem_box(s32 e, s32 *bx, s32 *by, s32 *bw, s32 *bh) {
    if (e >= HE_VROW_FIRST && e <= HE_VAL_S1 + 4) {
        /* value rows follow the HUD font (not the active/menu style), so the grab
           box matches the rendered HUD even when MENU and HUD fonts differ. */
        s32 sm64 = (pgfx_hud_internal_style() == PGFX_STYLE_SM64);
        s32 lh   = sm64 ? 27 : 18;
        *bw = sm64 ? 120 : sElems[e].w;   /* wider glyphs reach further left */
        *bh = sm64 ? 16 : sElems[e].h;
        *bx = 316 - *bw;
        *by = 8 + (e - HE_VROW_FIRST) * lh;
    } else {
        *bx = sElems[e].x;
        *by = sElems[e].y;
        *bw = sElems[e].w;
        *bh = sElems[e].h;
    }
}

/* point-in-box test against the element's CURRENT (offset) box */
static s32 elem_hit(s32 e, s32 px, s32 py) {
    s32 bx, by, bw, bh;
    elem_box(e, &bx, &by, &bw, &bh);
    bx += gHudOffX[e];
    by += gHudOffY[e];
    return px >= bx && px <= bx + bw && py >= by && py <= by + bh;
}

/* smallest enabled box under the cursor (so the WK popup wins over the wider
   timer rows it overlaps), -1 if none */
static s32 elem_under_cursor(void) {
    s32 e, best = -1;
    s32 bestArea = 0x7FFFFFFF;
    for (e = 0; e < HE_COUNT; e++) {
        s32 bx, by, bw, bh, area;
        if (!elem_enabled(e)) continue;
        if (!elem_hit(e, sCurX, sCurY)) continue;
        elem_box(e, &bx, &by, &bw, &bh);
        area = bw * bh;
        if (area < bestArea) { bestArea = area; best = e; }
    }
    return best;
}

void hud_repos_update(u16 pressed) {
    s32 dx, dy;

    /* analog cursor — raw stick (the processed stick is zeroed for the game
       while the menu is open, the raw values survive) */
    dx = gPlayer1Controller->rawStickX;
    dy = gPlayer1Controller->rawStickY;
    if (dx > -10 && dx < 10) dx = 0;
    if (dy > -10 && dy < 10) dy = 0;
    sCurX += dx / 12;
    sCurY += dy / 12;
    if (sCurX < 2)   sCurX = 2;
    if (sCurX > 318) sCurX = 318;
    if (sCurY < 2)   sCurY = 2;
    if (sCurY > 234) sCurY = 234;

    /* while grabbed the element's offset follows the cursor */
    if (sGrab >= 0) {
        gHudOffX[sGrab] = (s16)(sGrabDX + sCurX);
        gHudOffY[sGrab] = (s16)(sGrabDY + sCurY);
    }

    if (pressed & A_BUTTON) {
        if (sGrab >= 0) {
            sGrab = -1;                      /* drop -> auto-persist */
#if PRACTICE_ENABLE_SETTINGS
            settings_mark_dirty();
#endif
            if (gMenuSound) play_sound(SOUND_MENU_CHANGE_SELECT, gGlobalSoundSource);
        } else {
            s32 e = elem_under_cursor();
            if (e >= 0) {                    /* pick up */
                sGrab   = e;
                sGrabDX = (s16)(gHudOffX[e] - sCurX);
                sGrabDY = (s16)(gHudOffY[e] - sCurY);
                if (gMenuSound) play_sound(SOUND_MENU_CHANGE_SELECT, gGlobalSoundSource);
            }
        }
    }

    /* Z resets the hovered (or grabbed) element to its default position */
    if (pressed & Z_TRIG) {
        s32 e = (sGrab >= 0) ? sGrab : elem_under_cursor();
        if (e >= 0) {
            gHudOffX[e] = 0;
            gHudOffY[e] = 0;
            if (sGrab >= 0) sGrab = -1;
#if PRACTICE_ENABLE_SETTINGS
            settings_mark_dirty();
#endif
            if (gMenuSound) play_sound(SOUND_MENU_PAUSE, gGlobalSoundSource);
        }
    }
}

void hud_repos_render(void) {
    s32 hover = (sGrab >= 0) ? sGrab : elem_under_cursor();

    /* hovered / grabbed element: just the name (bottom left). The white
       underline bar under the box was removed by request. */
    if (hover >= 0) {
        pgfx_str(4, 8, sElems[hover].name);
        if (sGrab >= 0) pgfx_str(124, 8, "MOVING");
    }

    /* cursor cross */
    pgfx_str(sCurX - 4, sCurY - 4, "+");
}

#endif /* PRACTICE_ENABLE_HUD_REPOSITION */

#endif /* PRACTICE_ROM (VANILLA-PURE translation-unit gate) */
