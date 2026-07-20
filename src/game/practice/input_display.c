#include "config.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM
#if PRACTICE_ENABLE_INPUT_DISPLAY

#include "input_display.h"
#if PRACTICE_ENABLE_HUD_REPOSITION
#include "hud_reposition.h"
#endif
#include "practice_gfx.h"
#include "../game_init.h"
#include "../../../include/PR/os_cont.h"

s32 gInputDisplayEnabled = 0;
s32 gStickValuesOn       = 0;

/* icon textures (input_icons/convert.py — drop in new PNGs + rerun to swap) */
#include "input_icons.h"

static const u16 *const sBtnTexs[9] = { sIcon_a, sIcon_b, sIcon_z, sIcon_r,
    sIcon_start, sIcon_c_up, sIcon_c_down, sIcon_c_left, sIcon_c_right };

/* COPY icons REVERTED to the weeks-proven 1-cycle ICON-sheet path.
   The 16x16-COPY tiles froze the RDP probabilistically DURING gameplay
   (3rd DP=0x160 dump while simply moving; idle survived minutes) — root
   cause still unknown, parked until a forensic session. Icon cost in 1-cycle
   is ~0.1%% of the frame budget; the big win (COPY text) stays. */
#define SHEET_BASE_TOP 48
#define SHEET_BASE_BOT 62
#define SHEET_CAP      76
#define SHEET_BTN(i)   (88 + (i) * 12)

/* Mutual exclusion (menu onChange): only ONE of the two displays is active. */
void input_excl_display(void) {
    if (gInputDisplayEnabled) gStickValuesOn = 0;
}
void input_excl_stick(void) {
    if (gStickValuesOn) gInputDisplayEnabled = 0;
}

void input_display_render(void) {
    s32 x = 8, y = 24;
    u16 btn;
    s32 sx, sy;

#if PRACTICE_ENABLE_HUD_REPOSITION
    x += gHudOffX[HE_INPUT];
    y += gHudOffY[HE_INPUT];
#endif

    /* ---- STICK VALUES: raw X/Y as plain numbers, no sign (magnitude only),
       horizontally CENTERED on the stick disc by default. Its own
       repositionable HUD element (HE_STICKVAL), independent of INPUTS. ---- */
    if (gStickValuesOn) {
        s32 cx = 24;        /* stick-disc center x (base 8 + 14, +2 right) */
        s32 cyX = 28, cyY = 40;   /* 2px lower than centered */
        s32 vx = gPlayer1Controller->rawStickX;
        s32 vy = gPlayer1Controller->rawStickY;
        if (vx < 0) vx = -vx;
        if (vy < 0) vy = -vy;
#if PRACTICE_ENABLE_HUD_REPOSITION
        cx  += gHudOffX[HE_STICKVAL];
        cyX += gHudOffY[HE_STICKVAL];
        cyY += gHudOffY[HE_STICKVAL];
#endif
        pgfx_int_c(cx, cyX, vx);
        pgfx_int_c(cx, cyY, vy);
    }

    if (!gInputDisplayEnabled) return;

    /* one-time blit of all icons onto the pgfx icon sheet (revert) */
    {
        static s32 sSheetBuilt = 0;
        if (!sSheetBuilt) {
            s32 k;
            sSheetBuilt = 1;
            pgfx_icon_sheet_blit(SHEET_BASE_TOP, 28, 14, sIcon_stick_base);
            pgfx_icon_sheet_blit(SHEET_BASE_BOT, 28, 14, &sIcon_stick_base[28 * 14]);
            pgfx_icon_sheet_blit(SHEET_CAP, 12, 12, sIcon_stick_cap);
            for (k = 0; k < 9; k++) pgfx_icon_sheet_blit(SHEET_BTN(k), 12, 12, sBtnTexs[k]);
        }
    }

    btn = gPlayer1Controller->buttonDown;

    /* ---- stick: base 28px, cap 12px. Mapping nach ECHTER Stick-Range:
       Kardinal max ~75 -> volle 12px (in die Notch), Diagonale max ~60/60 ->
       Oktagon-Klemme (|dx|+|dy| <= 17) -> 8.5/8.5 = exakt die Schraeg-Notch. ---- */
    {
        s32 rawX = gPlayer1Controller->rawStickX;
        s32 rawY = gPlayer1Controller->rawStickY;
        /* centered stick = no divisions (the common idle case) */
        s32 dx = (rawX == 0) ? 0 : rawX * 12 / 75;
        s32 dy = (rawY == 0) ? 0 : rawY * 12 / 75;
        s32 ax, ay, sum;
        if (dx > 12) dx = 12;
        if (dx < -12) dx = -12;
        if (dy > 12) dy = 12;
        if (dy < -12) dy = -12;
        ax = dx < 0 ? -dx : dx;
        ay = dy < 0 ? -dy : dy;
        sum = ax + ay;
        if (sum > 19) {            /* Oktagon-Kante (Diagonal-Notch) */
            dx = dx * 19 / sum;
            dy = dy * 19 / sum;
        }
        sx = x + 8 + dx;
        sy = y + 8 + dy;
    }
    /* stick disc REMOVED — the stick_base art carries its own
       backdrop; this kills the largest XLU area of the overlay (32x32 px of
       blender read-modify-write every frame = the edge-frame tipper). */

    /* ---- buttons: held ones in PRESS ORDER, packed left -> right next to
       the stick. First pressed = first in the row; releasing removes it and
       the row compacts. ---- */
    {
        static const u16 sBtnBits[9] = { A_BUTTON, B_BUTTON, Z_TRIG, R_TRIG,
                                         START_BUTTON,
                                         U_CBUTTONS, D_CBUTTONS, L_CBUTTONS, R_CBUTTONS };
        static u16 sHeld[9];      /* button bits currently held, in press order */
        static s32 sHeldCount = 0;
        s32 bx = x + 36;
        s32 by = y + 8;
        s32 i, j;
        s32 tinted;                      /* (C89: decls vor Statements) */
        u8 cr, cg, cb;

        /* drop released buttons (compact the row) */
        for (i = 0; i < sHeldCount; ) {
            if (!(btn & sHeld[i])) {
                for (j = i; j < sHeldCount - 1; j++) sHeld[j] = sHeld[j + 1];
                sHeldCount--;
            } else {
                i++;
            }
        }
        /* append newly pressed buttons at the end (press order) */
        for (i = 0; i < 9; i++) {
            if (btn & sBtnBits[i]) {
                s32 known = 0;
                for (j = 0; j < sHeldCount; j++) {
                    if (sHeld[j] == sBtnBits[i]) { known = 1; break; }
                }
                if (!known && sHeldCount < 9) sHeld[sHeldCount++] = sBtnBits[i];
            }
        }

        /* ALL gray discs first (stick pad above + one per held button)
           in a single DISC-state run, THEN all icons in one 1CYC run — two
           mode transitions per frame instead of two per element (lag!). */
        /* button pads removed too — the button art has its own white
           disc; with this the whole input display is blender-free (OPA only). */
        /* 1-cycle icon-sheet draws (weeks-proven on HW) */
        /* gray overdraw backdrop behind the whole stick base */
        /* Farbschema aus HUD COLOR — NORMAL = klassisch babyblau/weiß;
           sonst: Ring dunkel, Cap in Farbe, Buttons dunkel mit Farb-Schrift */
        /* Ring = WEISSE PNG-Anteile = ENV-Ende der Base (PRIM bleibt
           Art-Babyblau); Cap/Btn-Schrift = PRIM, Btn-Disc = ENV */
        (void) tinted; (void) cr; (void) cg; (void) cb;
        /* TEST: disc OFF — measures how much the translucent XLU disc (its
           own 1CYCLE mode + ~9 state cmds + bands) costs vs the OPA icon pass. */
        /* pgfx_back_disc(x + 13, y + 13, 13); */
        pgfx_icon_tint(95, 185, 255, (u8) gIdRingR, (u8) gIdRingG, (u8) gIdRingB);
        /* stick base as ONE 28x28 texrect (rows 48..75 are contiguous, same
           screen span as the old top+bottom 14-row halves). -1 draw. */
        pgfx_icon_sheet_rect(x, y, SHEET_BASE_TOP, 28, 28);
        pgfx_icon_tint((u8) gIdCapR, (u8) gIdCapG, (u8) gIdCapB, 255, 255, 255);
        pgfx_icon_sheet_rect(sx, sy, SHEET_CAP, 12, 12);
        pgfx_icon_tint((u8) gIdBFntR, (u8) gIdBFntG, (u8) gIdBFntB,
                       (u8) gIdBtnR, (u8) gIdBtnG, (u8) gIdBtnB);
        for (i = 0; i < sHeldCount; i++) {
            /* if/else, not switch — rule: no jump tables in the pak */
            u16 hb = sHeld[i];
            s32 bslot;
            if      (hb == A_BUTTON)     bslot = 0;
            else if (hb == B_BUTTON)     bslot = 1;
            else if (hb == Z_TRIG)       bslot = 2;
            else if (hb == R_TRIG)       bslot = 3;
            else if (hb == START_BUTTON) bslot = 4;
            else if (hb == U_CBUTTONS)   bslot = 5;
            else if (hb == D_CBUTTONS)   bslot = 6;
            else if (hb == L_CBUTTONS)   bslot = 7;
            else                         bslot = 8;
            pgfx_icon_sheet_rect(bx, by, SHEET_BTN(bslot), 12, 12);
            bx += 14;
        }
    }
}

#endif

#endif /* PRACTICE_ROM (VANILLA-PURE translation-unit gate) */
