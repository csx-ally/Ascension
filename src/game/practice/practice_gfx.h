#ifndef PRACTICE_GFX_H
#define PRACTICE_GFX_H

#include "../../../include/types.h"

// SM64-HUD font renderer (native 16x16 glyphs, 12px advance like the game's
// HUD) — call pgfx_begin/end around all text
#define PGFX_CW 8    // cell width (PS2P native 8px, 1:1 pixelperfekt)
#define PGFX_CH 8    // cell height
#define PGFX_SP 10   // horizontal char spacing
#define PGFX_LH 18   // line height

// Screen Y conversion (0=bottom, 240=top game coords -> GBI screen coords)
#define PGFX_SY(y) (240 - PGFX_CH - (y))

// Visual styles (Customization tab switches these via pgfx_set_style)
#define PGFX_STYLE_SM64    0   // SM64 HUD font (timer / "PRESS START")
#define PGFX_STYLE_CLASSIC 1   // original 8x8 bitmap font (yellow)
#define PGFX_STYLE_TUXIE   2   // custom TUXIE font (own artwork) — "CLEAN"
#define PGFX_STYLE_MODERN  3   // Orbitron geometric font — "MODERN"
#define PGFX_STYLE_MAX     3
extern u8 gPgfxStyle;
extern s32 gPgfxFontStyle;     /* user-facing 0=Clean 1=Modern 2=Mario64 (MENU) */
extern s32 gPgfxHudStyle;      /* user-facing same scale (in-game HUD only) */
void pgfx_set_style(u8 style);
void pgfx_font_style_changed(void);
void pgfx_hud_style_changed(void);
void pgfx_apply_menu_style(void);   /* call at the start of menu rendering */
void pgfx_apply_hud_style(void);    /* call at the start of HUD rendering */
u8   pgfx_hud_internal_style(void); /* resolved HUD style (for layout sizing) */

// Native 16x16 SM64 HUD glyphs (0-9 A-Z only), 12px advance — for titles/timers
#define PGFX_HUD_SP 12
void pgfx_hud_str(s32 x, s32 y, const char *s);
s32  pgfx_hud_strw(const char *s);

void pgfx_init(void);
void pgfx_hud_recolor_tick(void);   /* MARIO 64 preset: luminance-recolour HUD glyphs */
void pgfx_begin(void);
void pgfx_end(void);
void pgfx_str(s32 x, s32 y, const char *s);
void pgfx_underline(s32 x, s32 y, s32 w);   // solid line just below text row y
extern u8 gPgfxLegacyText;         /* 1 = per-glyph text (menu) */
extern s32 gHudColPreset;          /* HUD text color (MCOL_* preset) */
extern s32 gHudColR, gHudColG, gHudColB;
void pgfx_hudcol_preset_changed(void);
void pgfx_hudcol_rgb_changed(void);
void pgfx_icon_tint(u8 pr, u8 pg, u8 pb, u8 er, u8 eg, u8 eb); /* */
extern s32 gPgfxForceWhite;        /* Brand-Weiss-Override */
extern s32 gIdRingPreset, gIdRingR, gIdRingG, gIdRingB;   /* ID colors */
extern s32 gIdCapPreset,  gIdCapR,  gIdCapG,  gIdCapB;
extern s32 gIdBtnPreset,  gIdBtnR,  gIdBtnG,  gIdBtnB;
extern s32 gIdBFntPreset, gIdBFntR, gIdBFntG, gIdBFntB;
void pgfx_idring_preset_changed(void); void pgfx_idring_rgb_changed(void);
void pgfx_idcap_preset_changed(void);  void pgfx_idcap_rgb_changed(void);
void pgfx_idbtn_preset_changed(void);  void pgfx_idbtn_rgb_changed(void);
void pgfx_idbfnt_preset_changed(void); void pgfx_idbfnt_rgb_changed(void);
extern s32 gPgfxLH;                /* line height (modules) */
extern s32 gPgfxSP;                /* char advance (modules) */
extern u8 gPgfxFbMode;             /* queue overlay for the CPU fb blit */
void pgfx_fb_reset(void);
void practice_fb_flush(u16 *fb);
void pgfx_icon_sheet_blit(s32 slotX, s32 w, s32 h, const u16 *rgba);
void pgfx_icon_sheet_rect(s32 x, s32 y, s32 slotX, s32 w, s32 h);
void pgfx_back_disc(s32 cx, s32 cy, s32 r); /* gray stick backdrop */
/* (per-texture icon/disc/pad draw calls removed — sheet-only paths) */
void pgfx_str_pad(s32 x, s32 y, const char *s);    // pad + text (left)
void pgfx_str_r_pad(s32 rx, s32 y, const char *s); // pad + text (right-aligned)
void pgfx_str_r(s32 right_x, s32 y, const char *s);   // right-aligned
void pgfx_str_r_timer(s32 right_x, s32 y, const char *s); // right-aligned, tight timer kerning
void pgfx_str_timer(s32 x, s32 y, const char *s);         // left-aligned, tight timer kerning
s32  pgfx_strw_timer(const char *s);                      // pixel width with timer kerning
void pgfx_str_big_r(s32 rx, s32 y, const char *s); // enlarged HUD-color callout, right-aligned
void pgfx_int(s32 x, s32 y, s32 n);
void pgfx_int_r(s32 right_x, s32 y, s32 n);
void pgfx_int_c(s32 center_x, s32 y, s32 n);  // horizontally centered
s32  pgfx_strw(const char *s);  // pixel width of string

#endif
