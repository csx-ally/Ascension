#include "config.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM
#include "practice_gfx.h"
#include "../game_init.h"
#include "../memory.h"
#include "../segment2.h"
#include "../../../include/PR/gbi.h"


// ---------------------------------------------------------------------------
// 8x8 bitmap font (ASCII 32=space through 90=Z, stored as sFontBmp[c-32])
// Each entry: 8 bytes = 8 rows of 8 bits each (bit7 = leftmost pixel)
// ---------------------------------------------------------------------------
static const u8 sFontBmp[62][8] = {
 /* 32 space */{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},
 /* 33 ! */{0x18,0x18,0x18,0x18,0x18,0x00,0x18,0x00},
 /* 34 " */{0x66,0x66,0x00,0x00,0x00,0x00,0x00,0x00},
 /* 35 # */{0x36,0x36,0x7F,0x36,0x7F,0x36,0x36,0x00},
 /* 36 $ */{0x0C,0x3E,0x60,0x3C,0x06,0x7C,0x18,0x00},
 /* 37 % */{0x62,0x66,0x0C,0x18,0x30,0x66,0x46,0x00},
 /* 38 & */{0x38,0x6C,0x38,0x70,0x6F,0x66,0x3B,0x00},
 /* 39 ' */{0x18,0x18,0x30,0x00,0x00,0x00,0x00,0x00},
 /* 40 ( */{0x06,0x0C,0x18,0x18,0x18,0x0C,0x06,0x00},
 /* 41 ) */{0x60,0x30,0x18,0x18,0x18,0x30,0x60,0x00},
 /* 42 *     */{0x00,0x36,0x1C,0x7F,0x1C,0x36,0x00,0x00},
 /* 43 + */{0x00,0x18,0x18,0x7E,0x18,0x18,0x00,0x00},
 /* 44, */{0x00,0x00,0x00,0x00,0x00,0x1C,0x18,0x30},
 /* 45 - */{0x00,0x00,0x00,0x7E,0x00,0x00,0x00,0x00},
 /* 46. */{0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00},
 /* 47 / */{0x06,0x06,0x0C,0x18,0x30,0x60,0x60,0x00},
 /* 48 0 */{0x3C,0x66,0x6E,0x76,0x66,0x66,0x3C,0x00},
 /* 49 1 */{0x18,0x38,0x18,0x18,0x18,0x18,0x7E,0x00},
 /* 50 2 */{0x3C,0x66,0x06,0x0C,0x18,0x30,0x7E,0x00},
 /* 51 3 */{0x7E,0x0C,0x18,0x0E,0x06,0x66,0x3C,0x00},
 /* 52 4 */{0x0C,0x1C,0x3C,0x6C,0x7E,0x0C,0x0C,0x00},
 /* 53 5 */{0x7E,0x60,0x7C,0x06,0x06,0x66,0x3C,0x00},
 /* 54 6 */{0x1C,0x30,0x60,0x7C,0x66,0x66,0x3C,0x00},
 /* 55 7 */{0x7E,0x66,0x0C,0x18,0x18,0x18,0x18,0x00},
 /* 56 8 */{0x3C,0x66,0x66,0x3C,0x66,0x66,0x3C,0x00},
 /* 57 9 */{0x3C,0x66,0x66,0x3E,0x06,0x0C,0x38,0x00},
 /* 58: */{0x00,0x18,0x18,0x00,0x18,0x18,0x00,0x00},
 /* 59; */{0x00,0x18,0x18,0x00,0x18,0x18,0x30,0x00},
 /* 60 < */{0x04,0x08,0x10,0x20,0x10,0x08,0x04,0x00},
 /* 61 = */{0x00,0x00,0x7E,0x00,0x7E,0x00,0x00,0x00},
 /* 62 > */{0x20,0x10,0x08,0x04,0x08,0x10,0x20,0x00},
 /* 63 ? */{0x3C,0x66,0x06,0x1C,0x18,0x00,0x18,0x00},
 /* 64 @ */{0x3C,0x66,0x6E,0x6A,0x6E,0x60,0x3C,0x00},
 /* 65 A */{0x18,0x3C,0x66,0x7E,0x66,0x66,0x66,0x00},
 /* 66 B */{0x7C,0x66,0x66,0x7C,0x66,0x66,0x7C,0x00},
 /* 67 C */{0x3C,0x66,0x60,0x60,0x60,0x66,0x3C,0x00},
 /* 68 D */{0x78,0x6C,0x66,0x66,0x66,0x6C,0x78,0x00},
 /* 69 E */{0x7E,0x60,0x60,0x7C,0x60,0x60,0x7E,0x00},
 /* 70 F */{0x7E,0x60,0x60,0x7C,0x60,0x60,0x60,0x00},
 /* 71 G */{0x3C,0x66,0x60,0x6E,0x66,0x66,0x3C,0x00},
 /* 72 H */{0x66,0x66,0x66,0x7E,0x66,0x66,0x66,0x00},
 /* 73 I */{0x3C,0x18,0x18,0x18,0x18,0x18,0x3C,0x00},
 /* 74 J */{0x1E,0x06,0x06,0x06,0x06,0x66,0x3C,0x00},
 /* 75 K */{0x66,0x6C,0x78,0x70,0x78,0x6C,0x66,0x00},
 /* 76 L */{0x60,0x60,0x60,0x60,0x60,0x60,0x7E,0x00},
 /* 77 M */{0x63,0x77,0x7F,0x6B,0x63,0x63,0x63,0x00},
 /* 78 N */{0x66,0x76,0x7E,0x6E,0x66,0x66,0x66,0x00},
 /* 79 O */{0x3C,0x66,0x66,0x66,0x66,0x66,0x3C,0x00},
 /* 80 P */{0x7C,0x66,0x66,0x7C,0x60,0x60,0x60,0x00},
 /* 81 Q */{0x3C,0x66,0x66,0x66,0x6A,0x66,0x3B,0x00},
 /* 82 R */{0x7C,0x66,0x66,0x7C,0x6C,0x66,0x63,0x00},
 /* 83 S */{0x3E,0x60,0x60,0x3C,0x06,0x06,0x7C,0x00},
 /* 84 T */{0x7E,0x18,0x18,0x18,0x18,0x18,0x18,0x00},
 /* 85 U */{0x66,0x66,0x66,0x66,0x66,0x66,0x3C,0x00},
 /* 86 V */{0x66,0x66,0x66,0x66,0x66,0x3C,0x18,0x00},
 /* 87 W */{0x63,0x63,0x63,0x6B,0x7F,0x77,0x63,0x00},
 /* 88 X */{0x66,0x66,0x3C,0x18,0x3C,0x66,0x66,0x00},
 /* 89 Y */{0x66,0x66,0x66,0x3C,0x18,0x18,0x18,0x00},
 /* 90 Z */{0x7E,0x06,0x0C,0x18,0x30,0x60,0x7E,0x00},
 /* 91 [ -> thin up-arrow (scroll/editor cursor) */ {0x10,0x28,0x44,0x82,0x00,0x00,0x00,0x00},
 /* 92 \ -> thin down-arrow (scroll indicator) */ {0x00,0x00,0x00,0x00,0x82,0x44,0x28,0x10},
 /* 93 ] -> menu child link corner */ {0x30,0x30,0x30,0x3E,0x00,0x00,0x00,0x00},
};

// RGBA5551: R=31 G=28 B=0 A=1 → yellow pixel
// (31<<11)|(28<<6)|(0<<1)|1 = 0xF800|0x0700|0|1 = 0xFF01
#define YELLOW_PX ((u16)0xFF01u)
#define WHITE_PX  ((u16)0xFFFFu)
#define TRANS_PX  ((u16)0x0000u)

ALIGNED8 static u16 sFontRGBA16[62][64];
static u8 sInit = 0;

// TUXIE custom font: 55 hand-made 16x16 RGBA16 glyphs (100% own artwork,
// generated via convert.py from custom_glyphs/*.png) — fully Nintendo-free.
#include "tuxie_font.h"
static s8 sTuxieMap[96]; /* ascii-32 → sTuxieTex index, -1 = missing */

// Bitmap fonts for the selectable styles (8x8 1-bit, same format as sFontBmp)
#include "orbitron_font.h"    /* MODERN */

// Active visual style. TUXIE/CLEAN (default) uses our own font; other styles
// use 8x8 bitmaps rendered via the COPY path like CLASSIC.
u8 gPgfxStyle = PGFX_STYLE_TUXIE;
s32 gPgfxFontStyle = 0;   /* user: 0=Clean 1=Modern 2=Mario64 — the whole MENU */
s32 gPgfxHudStyle  = 0;   /* user: same scale — the in-game HUD ONLY (timer etc) */

// '0'-'9' → 0..9, 'A'-'Z' → 10..35 (same mapping as print.c char_to_glyph_index)
static s32 hud_glyph_index(u8 c) {
    if (c >= '0' && c <= '9') return (s32)c - '0';
    if (c >= 'A' && c <= 'Z') return (s32)c - 55;
    return -1;
}

/* ---------------------------------------------------------------------------
   J Q V X Z are missing from the US HUD font (NULL in main_hud_lut). To keep
   the BPS patch free of Nintendo texture data, they are synthesized AT RUNTIME:
   our own letter-shape masks below get colorized row-by-row by sampling a donor
   letter's texels from the user's own ROM (segment 2). Only the masks (our own
   pixel art) ship in the patch.
   --------------------------------------------------------------------------- */
#define N_MISS 5
static const u8 sMissIdx[N_MISS]   = { 19, 26, 31, 33, 35 };   /* J Q V X Z */
static const u8 sMissDonor[N_MISS] = { 30, 24, 34, 10, 22 };   /* U O Y A M */
static const u16 sMissMask[N_MISS][16] = {
    /* J */ { 0x0FF8,0x0FF8,0x0FF8,0x0078,0x0078,0x0078,0x0078,0x0078,
              0x0078,0x00F8,0xF8F8,0xF8F0,0xF9F0,0xFFF0,0x7FE0,0x3FC0 },
    /* Q */ { 0x0FC0,0x3FF0,0x7878,0xF878,0xF03C,0xF03C,0xF03C,0xF03C,
              0xF03C,0xF87C,0x78F8,0x7FF8,0x3E78,0x0C3C,0x001C,0x000C },
    /* V */ { 0xF8F8,0xF8F8,0xF8F8,0x78F0,0x78F0,0x7DF0,0x7FF0,0x3FE0,
              0x3FE0,0x1FC0,0x1FC0,0x0F80,0x0F80,0x0F00,0x0700,0x0600 },
    /* X */ { 0xF878,0xF878,0x7878,0x78F0,0x3CF0,0x3FF0,0x1FE0,0x0FC0,
              0x0FC0,0x1FE0,0x3FF0,0x3CF0,0x7878,0x7878,0xF87C,0xF03C },
    /* Z */ { 0xFFF8,0xFFF8,0xFFF8,0x00F8,0x01F0,0x03E0,0x07C0,0x0F80,
              0x1F00,0x3E00,0x7C00,0x7800,0xFFF8,0xFFF8,0xFFF8,0xFFF8 },
};
ALIGNED8 static u16 sMissTex[N_MISS][256];
static u8 sMissBuilt = 0;

static void build_missing_glyphs(u8 **lut) {
    s32 g, y, x;
    sMissBuilt = 1;
    for (g = 0; g < N_MISS; g++) {
        const u16 *donor = (const u16 *) segmented_to_virtual(lut[sMissDonor[g]]);
        for (y = 0; y < 16; y++) {
            u16 dnpix[16];
            s32 dn, x0, x1, sy, off;
            u16 mask = sMissMask[g][y];

            /* collect the donor's opaque texels on this row; if the donor row
               is empty, walk to the nearest non-empty row */
            dn = 0;
            for (off = 0; off < 16 && dn == 0; off++) {
                s32 cand[2];
                s32 k;
                cand[0] = y - off; cand[1] = y + off;
                for (k = 0; k < 2 && dn == 0; k++) {
                    sy = cand[k];
                    if (sy < 0 || sy > 15) continue;
                    for (x = 0; x < 16; x++) {
                        u16 p = donor[sy * 16 + x];
                        if (p & 1) dnpix[dn++] = p;
                    }
                }
            }
            if (dn == 0) { dnpix[0] = WHITE_PX; dn = 1; }

            /* mask row bounds (bit15 = leftmost pixel) */
            x0 = -1; x1 = -1;
            for (x = 0; x < 16; x++) {
                if (mask & (1 << (15 - x))) { if (x0 < 0) x0 = x; x1 = x; }
            }
            for (x = 0; x < 16; x++) {
                u16 px = TRANS_PX;
                if (mask & (1 << (15 - x))) {
                    s32 span = (x1 > x0) ? (x1 - x0) : 1;
                    px = dnpix[((x - x0) * (dn - 1)) / span];
                }
                sMissTex[g][y * 16 + x] = px;
            }
        }
    }
}

/* ---------------------------------------------------------------------------
   MARIO 64 style: punctuation the HUD font has no glyph for (':' '-' '.') is
   synthesized at runtime exactly like the missing letters above — our own
   pixel mask colorized by donor-sampling the '0' digit's texels, so the marks
   carry the same colorful HUD-font shading. ('.' exists natively in the JP
   font; the draw path prefers the native glyph there and only uses this for
   regions whose LUT slot is NULL, e.g. US.)
   --------------------------------------------------------------------------- */
#define N_PUNCT 3
static const u8  sPunctChar[N_PUNCT] = { ':', '-', '.' };
#define PUNCT_DONOR 0   /* '0' digit (always present in every region's LUT) */
static const u16 sPunctMask[N_PUNCT][16] = {
    /*: */ { 0x0000,0x0000,0x0000,0x03C0,0x03C0,0x03C0,0x03C0,0x0000,
              0x0000,0x03C0,0x03C0,0x03C0,0x03C0,0x0000,0x0000,0x0000 },
    /* - */ { 0x0000,0x0000,0x0000,0x0000,0x0000,0x0000,0x0000,0x1FF8,
              0x1FF8,0x1FF8,0x0000,0x0000,0x0000,0x0000,0x0000,0x0000 },
    /*. */ { 0x0000,0x0000,0x0000,0x0000,0x0000,0x0000,0x0000,0x0000,
              0x0000,0x0000,0x03C0,0x03C0,0x03C0,0x03C0,0x0000,0x0000 },
};
ALIGNED8 static u16 sPunctTex[N_PUNCT][256];

static void build_punct_glyphs(u8 **lut) {
    const u16 *donor = (const u16 *) segmented_to_virtual(lut[PUNCT_DONOR]);
    s32 g, y, x;
    for (g = 0; g < N_PUNCT; g++) {
        for (y = 0; y < 16; y++) {
            u16 dnpix[16];
            s32 dn, x0, x1, sy, off, k;
            u16 mask = sPunctMask[g][y];
            /* collect the donor's opaque texels on this row (walk to the
               nearest non-empty row if this one is blank) */
            dn = 0;
            for (off = 0; off < 16 && dn == 0; off++) {
                s32 cand[2];
                cand[0] = y - off; cand[1] = y + off;
                for (k = 0; k < 2 && dn == 0; k++) {
                    sy = cand[k];
                    if (sy < 0 || sy > 15) continue;
                    for (x = 0; x < 16; x++) {
                        u16 p = donor[sy * 16 + x];
                        if (p & 1) dnpix[dn++] = p;
                    }
                }
            }
            if (dn == 0) { dnpix[0] = WHITE_PX; dn = 1; }
            x0 = -1; x1 = -1;
            for (x = 0; x < 16; x++) {
                if (mask & (1 << (15 - x))) { if (x0 < 0) x0 = x; x1 = x; }
            }
            for (x = 0; x < 16; x++) {
                u16 px = TRANS_PX;
                if (mask & (1 << (15 - x))) {
                    s32 span = (x1 > x0) ? (x1 - x0) : 1;
                    px = dnpix[((x - x0) * (dn - 1)) / span];
                }
                sPunctTex[g][y * 16 + x] = px;
            }
        }
    }
}

/* per-glyph INK bounds (x-offset/width/top/height inside the 8x8 cell)
   so the text pads hug every character pixel-exactly ('.'/':' get tiny pads,
   digits their true width — like the round pads hug the buttons). */
static u8 sInkX[62], sInkW[62], sInkY[62], sInkH[62];

static void build_glyphs(void) {
    s32 c, row, col;
    const u8 (*src)[8];
    u16 on;
    if (gPgfxStyle == PGFX_STYLE_MODERN) src = sFontOrbitron;
    else                                 src = sFontBmp;
    on = (gPgfxStyle == PGFX_STYLE_CLASSIC) ? YELLOW_PX : WHITE_PX;
    for (c = 0; c < 62; c++) {
        s32 x0 = 8, x1 = -1, y0 = 8, y1 = -1;
        for (row = 0; row < 8; row++) {
            u8 bits = src[c][row];
            for (col = 0; col < 8; col++) {
                s32 inked = (bits >> (7 - col)) & 1;
                sFontRGBA16[c][row * 8 + col] = inked ? on : TRANS_PX;
                if (inked) {
                    if (col < x0) x0 = col;
                    if (col > x1) x1 = col;
                    if (row < y0) y0 = row;
                    if (row > y1) y1 = row;
                }
            }
        }
        if (x1 < 0) {                 /* empty glyph (space) */
            sInkX[c] = 0; sInkW[c] = 0; sInkY[c] = 0; sInkH[c] = 0;
        } else {
            sInkX[c] = (u8) x0; sInkW[c] = (u8) (x1 - x0 + 1);
            sInkY[c] = (u8) y0; sInkH[c] = (u8) (y1 - y0 + 1);
        }
    }
}

/* HUD-COLOR menu handlers — preset shares the stars/coins palette */
#if PRACTICE_ENABLE_MISC_COLORS
#include "misc_colors.h"
static void hudcol_apply(s32 preset, s32 *r, s32 *g, s32 *b,
                         s32 dr, s32 dg, s32 db) {
    if (preset == 0 /* NORMAL */) {
        *r = dr; *g = dg; *b = db;
    } else if (preset == MCOL_BLACK) {
        *r = 0; *g = 0; *b = 0;          /* echtes Schwarz */
    } else if (preset != MCOL_CUSTOM) {
        *r = gMColPresetRgb[preset][0];
        *g = gMColPresetRgb[preset][1];
        *b = gMColPresetRgb[preset][2];
    }
}
void pgfx_hudcol_preset_changed(void) {
    hudcol_apply(gHudColPreset, &gHudColR, &gHudColG, &gHudColB, 255, 255, 255);
}
void pgfx_hudcol_rgb_changed(void) { gHudColPreset = MCOL_CUSTOM; }

void pgfx_idring_preset_changed(void) {
    /* Ring = der WEISSE Anteil der Base-PNG (ENV-Ende) -> Default weiss */
    hudcol_apply(gIdRingPreset, &gIdRingR, &gIdRingG, &gIdRingB, 255, 255, 255);
}
void pgfx_idring_rgb_changed(void)  { gIdRingPreset = MCOL_CUSTOM; }
void pgfx_idcap_preset_changed(void) {
    hudcol_apply(gIdCapPreset, &gIdCapR, &gIdCapG, &gIdCapB, 95, 185, 255);
}
void pgfx_idcap_rgb_changed(void)   { gIdCapPreset = MCOL_CUSTOM; }
void pgfx_idbtn_preset_changed(void) {
    hudcol_apply(gIdBtnPreset, &gIdBtnR, &gIdBtnG, &gIdBtnB, 255, 255, 255);
}
void pgfx_idbtn_rgb_changed(void)   { gIdBtnPreset = MCOL_CUSTOM; }
void pgfx_idbfnt_preset_changed(void) {
    hudcol_apply(gIdBFntPreset, &gIdBFntR, &gIdBFntG, &gIdBFntB, 95, 185, 255);
}
void pgfx_idbfnt_rgb_changed(void)  { gIdBFntPreset = MCOL_CUSTOM; }
#else
void pgfx_hudcol_preset_changed(void) { }
void pgfx_hudcol_rgb_changed(void) { }
void pgfx_idring_preset_changed(void) { }
void pgfx_idring_rgb_changed(void) { }
void pgfx_idcap_preset_changed(void) { }
void pgfx_idcap_rgb_changed(void) { }
void pgfx_idbtn_preset_changed(void) { }
void pgfx_idbtn_rgb_changed(void) { }
void pgfx_idbfnt_preset_changed(void) { }
void pgfx_idbfnt_rgb_changed(void) { }
#endif

/* user cycle value (0=CLEAN/TUXIE 1=MODERN 2=MARIO 64/SM64) -> internal style */
static u8 pgfx_style_from_user(s32 v) {
    static const u8 sStyleMap[3] = { PGFX_STYLE_TUXIE, PGFX_STYLE_MODERN, PGFX_STYLE_SM64 };
    if (v < 0 || v > 2) v = 0;
    return sStyleMap[v];
}

static u8 sBuiltStyle = 0xFF;   /* style whose 8x8 glyph bitmaps are currently baked */

void pgfx_set_style(u8 style) {
    if (style > PGFX_STYLE_MAX) style = PGFX_STYLE_TUXIE;
    gPgfxStyle = style;
    /* MARIO 64 draws the real HUD glyphs at their native 16px size, so the
       char advance + line height grow to match (no overlap). Other styles
       keep the compact 8px-cell layout. */
    if (style == PGFX_STYLE_SM64) {
        gPgfxSP = (PGFX_SP * 12) / 10;  /* letters 1.2x further apart (10 -> 12) */
        gPgfxLH = (PGFX_LH * 3) / 2;  /* lines 1.5x further apart (18 -> 27) */
    } else {
        gPgfxSP = PGFX_SP;
        gPgfxLH = PGFX_LH;
    }
    /* only rebuild the bitmap atlas when the style actually changed (this is
       now called every frame to switch MENU<->HUD font contexts). */
    if (sInit && sBuiltStyle != style) {
        build_glyphs();
        sBuiltStyle = style;
    }
}

/* MENU font (the whole practice menu) vs HUD font (in-game overlay only) — the
   active style is selected per render context: the menu render applies the menu
   style, the HUD render applies the HUD style. */
void pgfx_apply_menu_style(void) { pgfx_set_style(pgfx_style_from_user(gPgfxFontStyle)); }
void pgfx_apply_hud_style(void)  { pgfx_set_style(pgfx_style_from_user(gPgfxHudStyle)); }

void pgfx_font_style_changed(void) { pgfx_apply_menu_style(); }
void pgfx_hud_style_changed(void)  { /* applied each frame by the HUD render */ }

u8 pgfx_hud_internal_style(void) { return pgfx_style_from_user(gPgfxHudStyle); }

/* per-PIXEL gray halo behind the font — a dilated (3x3) copy of every
   TUXIE glyph, drawn as ONE translucent texrect under the white glyph: the
   backdrop follows the exact pixels of each character ("die 1 hat 20 Pixel,
   dann werden genau die gerendert"), at texrect cost instead of fillrects. */
/* ONE IA8 texture per glyph = white opaque core + thin (4-neighbour)
   gray TRANSLUCENT ring — padded text is a single texrect per char again
   (half the texture bytes of 16b, no second pass: the lag fix). Canvas is
   +1-shifted so the ring survives the cell edge; drawn 10x10 at x-1/y-1. */
/* IA4 (two px/byte) — halves the per-char TMEM traffic again. Nibble
   = I3A1: core 0xF (white opaque), ring 0x3 (I=1 dark gray, opaque). */
ALIGNED8 static u8 sTuxieCombo[TUXIE_N_GLYPHS][128];
#define COMBO_CORE 0xF
#define COMBO_RING 0x0   /* Schatten KOMPLETT aus — reine weiße Schrift */

static void build_halo(void) {
    s32 g, yy, xx, k;
    static u8 coreM[256], ringM[256];
    /* shadow-style ring (right/down/diag) = 1px thinner look */
    static const s8 nb[2][2] = { {0,0}, {-1,-1} };   /* reiner Drop-Shadow +1/+1, KEINE Outline */
    for (g = 0; g < TUXIE_N_GLYPHS; g++) {
        const u16 *src = sTuxieTex[g];
        u8 *dst = sTuxieCombo[g];
        for (yy = 0; yy < 16; yy++) {
            for (xx = 0; xx < 16; xx++) {
                s32 core = 0, ring = 0;
                s32 sy0 = yy - 1, sx0 = xx - 1;   /* +1 canvas shift */
                if (sy0 >= 0 && sy0 < 16 && sx0 >= 0 && sx0 < 16
                    && (src[sy0 * 16 + sx0] & 1)) core = 1;
                for (k = 1; k < 2 && !ring; k++) {
                    s32 sy2 = sy0 + nb[k][1], sx2 = sx0 + nb[k][0];
                    if (sy2 >= 0 && sy2 < 16 && sx2 >= 0 && sx2 < 16
                        && (src[sy2 * 16 + sx2] & 1)) ring = 1;
                }
                /* a shadow pixel may touch NO core pixel on any of its
                   4 neighbours — kills every outline-ish wedge (steps, holes,
                   concave corners); only free bottom-right shadow remains. */
                if (ring) {
                    s32 ny, nx2;
                    /* auch die beiden "falschen" Diagonalen sperren —
                       nur der eigene Caster (oben-links) darf angrenzen */
                    static const s8 n4[6][2] = { {0,-1}, {0,1}, {-1,0}, {1,0},
                                                 {1,-1}, {-1,1} };
                    for (k = 0; k < 6 && ring; k++) {
                        ny  = (yy - 1) + n4[k][1];
                        nx2 = (xx - 1) + n4[k][0];
                        if (ny >= 0 && ny < 16 && nx2 >= 0 && nx2 < 16
                            && (src[ny * 16 + nx2] & 1)) ring = 0;
                    }
                }
                coreM[yy * 16 + xx] = (u8) core;
                ringM[yy * 16 + xx] = (u8) ring;
            }
        }
        /* drop ISOLATED shadow speckles (lone corner pixels) — a shadow
           pixel survives only with at least one shadow neighbour (8-way). */
        for (yy = 0; yy < 16; yy++) {
            for (xx = 0; xx < 16; xx++) {
                u8 nib = 0x0;
                if (coreM[yy * 16 + xx]) {
                    nib = COMBO_CORE;
                } else if (ringM[yy * 16 + xx]) {
                    s32 dy2, dx2, keep = 0;
                    for (dy2 = -1; dy2 <= 1 && !keep; dy2++) {
                        for (dx2 = -1; dx2 <= 1; dx2++) {
                            s32 ny2 = yy + dy2, nx3 = xx + dx2;
                            if ((dy2 || dx2) && ny2 >= 0 && ny2 < 16
                                && nx3 >= 0 && nx3 < 16
                                && ringM[ny2 * 16 + nx3]) { keep = 1; break; }
                        }
                    }
                    if (keep) nib = COMBO_RING;
                }
                {
                    s32 bi = (yy * 16 + xx) >> 1;
                    if (xx & 1) dst[bi] = (u8) ((dst[bi] & 0xF0) | nib);
                    else        dst[bi] = (u8) ((dst[bi] & 0x0F) | (nib << 4));
                }
            }
        }
    }
}

/* icon sheet (input-display art; rows 48+ — s. input_display.c) */
ALIGNED8 static u8 sIconSheet[32 * 200 / 2];   /* 32 wide x <=200 rows IA4 */

/* fb-overlay queue (hoisted — used by pgfx_icon_sheet_rect above its
   main implementation block further below) */
u8 gPgfxFbMode = 0;
#define FBQ_MAX   48
#define FBQ_CHARS 256
#define FBK_STR  0
#define FBK_ICON 1
typedef struct { u8 kind; u8 a, b, c; s16 x, y; } FbEnt;
static FbEnt sFbQ[FBQ_MAX];
static u8    sFbQN;
static char  sFbChars[FBQ_CHARS];
static u16   sFbCharN;

void pgfx_init(void) {
    s32 i;
    if (sInit) return;
    sInit = 1;
    for (i = 0; i < 96; i++) sTuxieMap[i] = -1;
    for (i = 0; i < TUXIE_N_GLYPHS; i++) {
        s32 c = (s32) sTuxieChars[i];
        if (c >= 32 && c < 128) sTuxieMap[c - 32] = (s8) i;
    }
    build_glyphs();
    build_halo();
    /* (disc textures + sheet-disc blits removed — pgfx_disc/_tex had no
       callers left; the input display draws its pads from its own sheet art) */
}

/* ---- render-mode tracking: HUD glyphs draw in COPY mode (exactly like the
   game's HUD — never scale these, !), fallback bitmap glyphs
   draw as 1CYCLE texrects so they can be upscaled to 16x16 ---- */
#define CYC_COPY 0
#define CYC_1CYC 1
#define CYC_PAD  2   /* gray halo texrects (modulate x prim, AC off) */
#define CYC_DISC 3   /* gray fillrects (prim combiner, AC off) */
#define CYC_ICON 4   /* IA8 icons, two-colour lerp */
#define CYC_DTEX 5   /* disc texrects — colour=PRIM, alpha=TEX*PRIM */
static u8 sCycMode;
static u8 **sHudLut;

/* Lazy-open plumbing, declared EARLY because the mode setters must open the
   frame FIRST. ⚠️ RDP-FREEZE ROOT CAUSE: pgfx_draw_icon12/load_tex16
   called set_mode_1cyc BEFORE the first PGFX_ENSURE_OPEN of the frame —
   the mode block landed pre-open, then pgfx_open_frame forced COPY back on
   top, and the first icon texrect ran in COPY mode with 1-cycle dsdx =
   malformed command = REAL-RDP lockup (DP stuck PIPE_BUSY|CMD_BUSY; mupen &
   ares survive it). Trigger condition: input display as the FIRST drawing
   element of a frame (e.g. fresh spawn, timer not yet drawing). */
static s32 sFrameOpen;
static void pgfx_open_frame(void);
static void sheet_bake(void);            /* color rebake from begin */
static u8 sSheetInit;                    /* defined with the sheet below */
static u16 sSheetBakedPx = 0xFFFF;       /* color currently baked in */
#define PGFX_ENSURE_OPEN() do { if (!sFrameOpen) pgfx_open_frame(); } while (0)

/* leaving PAD/DISC: restore the glyph alpha-compare + prim white */
static void leave_gray(void) {
    gDPSetAlphaCompare(gDisplayListHead++, G_AC_THRESHOLD);
    gDPSetRenderMode(gDisplayListHead++, G_RM_AA_XLU_SURF, G_RM_AA_XLU_SURF2);
    gDPSetPrimColor(gDisplayListHead++, 0, 0, 255, 255, 255, 255);
}

static void set_mode_copy(void) {
    u8 was;
    PGFX_ENSURE_OPEN();
    if (sCycMode == CYC_COPY) return;
    was = sCycMode;
    sCycMode = CYC_COPY;
    gDPPipeSync(gDisplayListHead++);
    if (was >= CYC_PAD) leave_gray();
    gDPSetCycleType(gDisplayListHead++, G_CYC_COPY);
}

static void set_mode_1cyc(void) {
    u8 was;
    PGFX_ENSURE_OPEN();
    if (sCycMode == CYC_1CYC) return;
    was = sCycMode;
    sCycMode = CYC_1CYC;
    gDPPipeSync(gDisplayListHead++);
    if (was >= CYC_PAD) leave_gray();
    gDPSetCycleType(gDisplayListHead++, G_CYC_1CYCLE);
    /* MODULATE: the glyph texture is TINTED by the chosen HUD colour (PRIM) — the
       texture detail/shading is preserved and recoloured (NORMAL = white = the
       original colours). A flat fill was tried and rejected ("texture should be
       coloured, not overlaid"). */
    gDPSetCombineMode(gDisplayListHead++, G_CC_MODULATERGBA_PRIM, G_CC_MODULATERGBA_PRIM);
    gDPSetTextureFilter(gDisplayListHead++, G_TF_POINT);
}

/* gray halo texrects: modulate the (white) halo texture with the gray prim */
static void set_mode_pad(void) {
    PGFX_ENSURE_OPEN();
    if (sCycMode == CYC_PAD) return;
    sCycMode = CYC_PAD;
    gDPPipeSync(gDisplayListHead++);
    gDPSetCycleType(gDisplayListHead++, G_CYC_1CYCLE);
    gDPSetCombineMode(gDisplayListHead++, G_CC_MODULATERGBA_PRIM, G_CC_MODULATERGBA_PRIM);
    gDPSetTextureFilter(gDisplayListHead++, G_TF_POINT);
    /* text is fully opaque now -> OPA rendermode (no framebuffer
       read-back per pixel = half the RDP/RDRAM cost of XLU) */
    gDPSetRenderMode(gDisplayListHead++, G_RM_OPA_SURF, G_RM_OPA_SURF2);
    gDPSetAlphaCompare(gDisplayListHead++, G_AC_THRESHOLD);
    gDPSetPrimColor(gDisplayListHead++, 0, 0, 255, 255, 255, 255);
}

/* icons as IA8 — intensity lerps PRIM(babyblue)->ENV(white), alpha
   masks. Halves the icon texture bytes (the last HUD lag). */
/* icon-lerp endpoints — PRIM = stroke/dark end, ENV = bright end.
   Defaults = the classic baby-blue/white look; input_display retints per
   element group when a HUD color preset is active. */
static u8 sIconPr = 95, sIconPg = 185, sIconPb = 255;
static u8 sIconEr = 255, sIconEg = 255, sIconEb = 255;

static void set_mode_icon(void) {
    PGFX_ENSURE_OPEN();
    if (sCycMode == CYC_ICON) return;
    sCycMode = CYC_ICON;
    gDPPipeSync(gDisplayListHead++);
    gDPSetCycleType(gDisplayListHead++, G_CYC_1CYCLE);
    gDPSetCombineLERP(gDisplayListHead++, ENVIRONMENT, PRIMITIVE, TEXEL0, PRIMITIVE,
                      0, 0, 0, TEXEL0,
                      ENVIRONMENT, PRIMITIVE, TEXEL0, PRIMITIVE,
                      0, 0, 0, TEXEL0);
    gDPSetTextureFilter(gDisplayListHead++, G_TF_POINT);
    gDPSetRenderMode(gDisplayListHead++, G_RM_OPA_SURF, G_RM_OPA_SURF2);   /* */
    gDPSetEnvColor(gDisplayListHead++, sIconEr, sIconEg, sIconEb, 255);
    gDPSetPrimColor(gDisplayListHead++, 0, 0, sIconPr, sIconPg, sIconPb, 255);
    gDPSetAlphaCompare(gDisplayListHead++, G_AC_THRESHOLD);
}

void pgfx_icon_tint(u8 pr, u8 pg, u8 pb, u8 er, u8 eg, u8 eb) {
    sIconPr = pr; sIconPg = pg; sIconPb = pb;
    sIconEr = er; sIconEg = eg; sIconEb = eb;
    if (sFrameOpen && sCycMode == CYC_ICON) {
        gDPSetEnvColor(gDisplayListHead++, er, eg, eb, 255);
        gDPSetPrimColor(gDisplayListHead++, 0, 0, pr, pg, pb, 255);
    }
}

/* (set_mode_dtex/set_mode_disc removed with the dead disc draw paths) */

/* SM64 HUD glyph (16x16 source) drawn at PGFX_CW x PGFX_CH via our OWN
   1CYCLE tile load — NOT the game's COPY-mode dl_rgba16 pipeline, whose
   dsdx must never be scaled. Returns 0 if the glyph is
   missing from this version's LUT (caller falls back to the bitmap font). */
/* draw a 16x16 RGBA16 texture at the PGFX cell size (1CYCLE, point-sampled).
   dxt = 10.5-fixed s/t step: 1024 = 1:1 (TUXIE: glyph is already cell-sized
   inside the 16x16 canvas), (1024*16)/PGFX_CW = fit the full 16px (SM64 HUD) */
static const void *sLastTex;   /* TMEM cache — skip duplicate loads */

static void pgfx_load_tex16_raw(const void *tex) {
    if (tex == sLastTex) return;
    sLastTex = tex;
#if !PRACTICE_DIAG_NO_SYNC   /* synctest: drop per-glyph PipeSync (Mupen-only!) */
    gDPPipeSync(gDisplayListHead++);
#endif
    gDPSetTextureImage(gDisplayListHead++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, tex);
    /* WRAP, not CLAMP — byte-identical to the vanilla HUD glyph tile
       (dl_hud_img_load_tex_block); with mask 4 and <=16px rects the wrap
       never triggers, so the 1-cycle users render the same as before. */
    gDPSetTile(gDisplayListHead++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 0, 0, G_TX_LOADTILE, 0,
               G_TX_NOMIRROR | G_TX_WRAP, 4, G_TX_NOLOD,
               G_TX_NOMIRROR | G_TX_WRAP, 4, G_TX_NOLOD);
    gDPLoadSync(gDisplayListHead++);
    gDPLoadBlock(gDisplayListHead++, G_TX_LOADTILE, 0, 0, 16 * 16 - 1,
                 CALC_DXT(16, G_IM_SIZ_16b_BYTES));
    gDPSetTile(gDisplayListHead++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 4, 0, G_TX_RENDERTILE, 0,
               G_TX_NOMIRROR | G_TX_WRAP, 4, G_TX_NOLOD,
               G_TX_NOMIRROR | G_TX_WRAP, 4, G_TX_NOLOD);
    gDPSetTileSize(gDisplayListHead++, G_TX_RENDERTILE, 0, 0,
                   (16 - 1) << G_TEXTURE_IMAGE_FRAC,
                   (16 - 1) << G_TEXTURE_IMAGE_FRAC);
}

static void pgfx_load_tex16(const void *tex) {
    set_mode_1cyc();
    pgfx_load_tex16_raw(tex);
}

/* (pgfx_load_combo_raw removed with the overflow fallback) */

static void pgfx_rect16(s32 x, s32 sy, s32 dxt) {
    gSPTextureRectangle(gDisplayListHead++,
        x << 2, sy << 2, (x + PGFX_CW) << 2, (sy + PGFX_CH) << 2,
        G_TX_RENDERTILE, 0, 0, dxt, dxt);
}

/* lazy-open state — defined above pgfx_open_frame, used by every emitter */
static s32 sFrameOpen = 0;
static void pgfx_open_frame(void);
#define PGFX_ENSURE_OPEN() do { if (!sFrameOpen) pgfx_open_frame(); } while (0)

/* plain crisp glyph — the 1px drop shadow was removed by request (it read
   as a dirty gray fringe on the small 8px font). Re-add the black prim pass
   here if shadowed text is ever wanted again. */
static void pgfx_draw_tex16_shadowed(s32 x, s32 sy, const void *tex, s32 dxt) {
    PGFX_ENSURE_OPEN();
    pgfx_load_tex16(tex);
    /* ALLE Texte (auch Menü) tinten via PRIM — NORMAL-Preset ist
       255/255/255 = exakt der bisherige weiße Look. Brand-Ausnahme. */
    if (gPgfxForceWhite) {
        gDPSetPrimColor(gDisplayListHead++, 0, 0, 255, 255, 255, 255);
    } else {
        gDPSetPrimColor(gDisplayListHead++, 0, 0,
                        (u8) gHudColR, (u8) gHudColG, (u8) gHudColB, 255);
    }
    pgfx_rect16(x, sy, dxt);
}

/* MARIO 64 style: draw a 16x16 HUD-font glyph at its NATIVE 16px size (dxt
   1024 = 1:1, no downscale), bottom-anchored at game-y like the 8px cell. */
/* native 1:1 16px HUD glyph (dxt = 1024*16/16 = 1024 -> exact original size). */
#define SM64_PX  16
#define SM64_DXT ((1024 * 16) / SM64_PX)
static void pgfx_draw_hud_tex(s32 x, s32 y, const void *tex) {
    s32 sy = 240 - SM64_PX - y;
    PGFX_ENSURE_OPEN();
    pgfx_load_tex16(tex);
    /* WHITE prim: the SM64 glyph colour lives in the texture itself (original
       multicolour, or the luminance-recoloured preset colour) — modulating by
       white shows it exactly, no veil. */
    gDPSetPrimColor(gDisplayListHead++, 0, 0, 255, 255, 255, 255);
    gSPTextureRectangle(gDisplayListHead++,
        x << 2, sy << 2, (x + SM64_PX) << 2, (sy + SM64_PX) << 2,
        G_TX_RENDERTILE, 0, 0, SM64_DXT, SM64_DXT);
}

static s32 pgfx_draw_hud_glyph(s32 x, s32 y, s32 gidx) {
    const void *tex = sHudLut[gidx];
    if (tex == NULL) {
        /* letter missing from the US LUT → use the runtime-built glyph */
        s32 g;
        for (g = 0; g < N_MISS; g++) {
            if (sMissIdx[g] == gidx) { tex = sMissTex[g]; break; }
        }
        if (tex == NULL) return 0;
    }
    pgfx_draw_hud_tex(x, y, tex);
    return 1;
}

/* MARIO 64 style punctuation: prefer the native HUD glyph (JP has period,
   apostrophe, quote, ! ? & %), else fall back to the runtime-synthesized
   colorful mark. Returns 0 if nothing could be drawn (caller uses bitmap). */
static s32 pgfx_draw_hud_punct(s32 x, s32 y, u8 c) {
    const void *tex = NULL;
    s32 lut = -1;
    s32 i;
    /* if/else, NOT switch: a jump-table dispatch trips the practice-segment
       reloc guard */
    if      (c == '\'') lut = 56;   /* GLYPH_APOSTROPHE */
    else if (c == '"')  lut = 57;   /* GLYPH_DOUBLE_QUOTE */
    else if (c == '.')  lut = 54;   /* GLYPH_PERIOD (JP) */
    else if (c == '!')  lut = 36;   /* GLYPH_EXCLAMATION */
    else if (c == '?')  lut = 38;   /* GLYPH_QUESTION_MARK */
    else if (c == '&')  lut = 39;   /* GLYPH_AMPERSAND */
    else if (c == '%')  lut = 40;   /* GLYPH_PERCENT */
    if (lut >= 0 && sHudLut[lut] != NULL) {
        tex = sHudLut[lut];
    } else {
        for (i = 0; i < N_PUNCT; i++) {
            if (sPunctChar[i] == c) { tex = sPunctTex[i]; break; }
        }
    }
    if (tex == NULL) return 0;
    /* apostrophe / double-quote hang HIGH (slide-timer look): lift them up so
       they sit at the top of the line instead of on the digit baseline. */
    if (c == '\'' || c == '"') y += 8;
    pgfx_draw_hud_tex(x, y, tex);
    return 1;
}

static void pgfx_draw_char(s32 x, s32 y, u8 c) {
    s32 idx, sy;
    u16 *tex;
    if (c >= 'a' && c <= 'z') c -= 32;
    if (c < 32 || c > 93) c = 32;

    /* MARIO 64: hide the colon (kept as a blank slot) so the value displays read
       "ANG 90" / "S1 value" instead of "ANG:90". Advance stays (caller-driven). */
    if (gPgfxStyle == PGFX_STYLE_SM64 && c == ':') return;

    /* TUXIE style (default): our own custom font */
    if (gPgfxStyle == PGFX_STYLE_TUXIE && c >= 32 && c < 128) {
        s32 ti = sTuxieMap[c - 32];
        if (ti >= 0) {
            pgfx_draw_tex16_shadowed(x, PGFX_SY(y), sTuxieTex[ti], 1024);
            return;
        }
    }

    /* SM64 style: letters/digits come straight from the game's HUD font */
    if (gPgfxStyle == PGFX_STYLE_SM64 && sHudLut != NULL) {
        s32 hg = hud_glyph_index(c);
        if (hg >= 0 && pgfx_draw_hud_glyph(x, y, hg)) return;
        if (pgfx_draw_hud_punct(x, y, c)) return;
    }

    idx = (s32)c - 32;
    tex = sFontRGBA16[idx];
    sy  = PGFX_SY(y);

    /* bitmap styles (MODERN/SMOOTH/CRACKED): 1CYCLE + PRIM tint so the
       chosen FONT color applies (COPY mode ignored prim, so MODERN was stuck
       white). The white bitmap glyph is modulated by gHudColR/G/B. */
    if (gPgfxStyle >= PGFX_STYLE_MODERN) {
        sy += PGFX_CH - 8;
        set_mode_1cyc();
        if (gPgfxForceWhite) {
            gDPSetPrimColor(gDisplayListHead++, 0, 0, 255, 255, 255, 255);
        } else {
            gDPSetPrimColor(gDisplayListHead++, 0, 0,
                            (u8) gHudColR, (u8) gHudColG, (u8) gHudColB, 255);
        }
        sLastTex = (const void *) 0;
        gDPPipeSync(gDisplayListHead++);
        gDPSetTextureImage(gDisplayListHead++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, tex);
        gDPSetTile(gDisplayListHead++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 0, 0, G_TX_LOADTILE, 0,
                   G_TX_NOMIRROR | G_TX_CLAMP, 3, G_TX_NOLOD,
                   G_TX_NOMIRROR | G_TX_CLAMP, 3, G_TX_NOLOD);
        gDPLoadSync(gDisplayListHead++);
        gDPLoadBlock(gDisplayListHead++, G_TX_LOADTILE, 0, 0, 8 * 8 - 1,
                     CALC_DXT(8, G_IM_SIZ_16b_BYTES));
        gDPSetTile(gDisplayListHead++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 2, 0, G_TX_RENDERTILE, 0,
                   G_TX_NOMIRROR | G_TX_CLAMP, 3, G_TX_NOLOD,
                   G_TX_NOMIRROR | G_TX_CLAMP, 3, G_TX_NOLOD);
        gDPSetTileSize(gDisplayListHead++, G_TX_RENDERTILE, 0, 0,
                       (8 - 1) << G_TEXTURE_IMAGE_FRAC,
                       (8 - 1) << G_TEXTURE_IMAGE_FRAC);
        gSPTextureRectangle(gDisplayListHead++,
            x << 2, sy << 2, (x + PGFX_CW) << 2, (sy + PGFX_CH) << 2,
            G_TX_RENDERTILE, 0, 0,
            (1024 * 8) / PGFX_CW, (1024 * 8) / PGFX_CH);
        return;
    }

    if (gPgfxStyle != PGFX_STYLE_CLASSIC) {
        /* fallback punctuation: 8x8 bitmap upscaled to 16x16 (1CYCLE) */
        set_mode_1cyc();
        /* FIX: this raw load bypasses the sLastTex cache — invalidate it
           or the next sheet/glyph draw renders from the clobbered TMEM */
        sLastTex = (const void *) 0;
        gDPPipeSync(gDisplayListHead++);
        gDPSetTextureImage(gDisplayListHead++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, tex);
        gDPSetTile(gDisplayListHead++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 0, 0, G_TX_LOADTILE, 0,
                   G_TX_NOMIRROR | G_TX_CLAMP, 3, G_TX_NOLOD,
                   G_TX_NOMIRROR | G_TX_CLAMP, 3, G_TX_NOLOD);
        gDPLoadSync(gDisplayListHead++);
        gDPLoadBlock(gDisplayListHead++, G_TX_LOADTILE, 0, 0, 8 * 8 - 1,
                     CALC_DXT(8, G_IM_SIZ_16b_BYTES));
        gDPSetTile(gDisplayListHead++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 2, 0, G_TX_RENDERTILE, 0,
                   G_TX_NOMIRROR | G_TX_CLAMP, 3, G_TX_NOLOD,
                   G_TX_NOMIRROR | G_TX_CLAMP, 3, G_TX_NOLOD);
        gDPSetTileSize(gDisplayListHead++, G_TX_RENDERTILE, 0, 0,
                       (8 - 1) << G_TEXTURE_IMAGE_FRAC,
                       (8 - 1) << G_TEXTURE_IMAGE_FRAC);
        gSPTextureRectangle(gDisplayListHead++,
            x << 2, sy << 2, (x + PGFX_CW) << 2, (sy + PGFX_CH) << 2,
            G_TX_RENDERTILE, 0, 0,
            (1024 * 8) / PGFX_CW, (1024 * 8) / PGFX_CH);   /* 8px → cell upscale */
        return;
    }

    /* CLASSIC style: original 8x8 COPY path (bottom-aligned in the cell) */
    sy += PGFX_CH - 8;
    set_mode_copy();
    sLastTex = (const void *) 0;   /* FIX: raw load bypasses the cache */
    gDPPipeSync(gDisplayListHead++);
    gDPSetTextureImage(gDisplayListHead++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, tex);
    gDPSetTile(gDisplayListHead++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 0, 0, G_TX_LOADTILE, 0,
               G_TX_NOMIRROR | G_TX_WRAP, 3, G_TX_NOLOD,
               G_TX_NOMIRROR | G_TX_WRAP, 3, G_TX_NOLOD);
    gDPLoadSync(gDisplayListHead++);
    gDPLoadBlock(gDisplayListHead++, G_TX_LOADTILE, 0, 0, 8 * 8 - 1,
                 CALC_DXT(8, G_IM_SIZ_16b_BYTES));
    gDPSetTile(gDisplayListHead++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 2, 0, G_TX_RENDERTILE, 0,
               G_TX_NOMIRROR | G_TX_WRAP, 3, G_TX_NOLOD,
               G_TX_NOMIRROR | G_TX_WRAP, 3, G_TX_NOLOD);
    gDPSetTileSize(gDisplayListHead++, G_TX_RENDERTILE, 0, 0,
                   (8 - 1) << G_TEXTURE_IMAGE_FRAC,
                   (8 - 1) << G_TEXTURE_IMAGE_FRAC);
    gSPTextureRectangle(gDisplayListHead++,
        x << 2, sy << 2, (x + 7) << 2, (sy + 7) << 2,
        G_TX_RENDERTILE, 0, 0, 4 << 10, 1 << 10);
}

/* LAZY frame open: pgfx_begin no longer emits any RDP state — the FIRST
   actual draw call does, via PGFX_ENSURE_OPEN. With nothing visible a frame
   costs ZERO display-list bytes / RDP state churn (vanilla parity for the idle
   HUD path); pgfx_end closes only if something was drawn. */
static void pgfx_open_frame(void) {
    sFrameOpen = 1;
    sLastTex = (const void *) 0;
    sCycMode = CYC_1CYC;  /* force the first set_mode_copy to emit */
#if PRACTICE_HUD_INPASS
    /* IN-PASS: we run at the END of the vanilla HUD pass (practice_render_
       hud), which has ALREADY set a valid full-screen scissor + ortho. So we
       skip our own scissor freeze-guard and the persp/render-mode defaults —
       COPY-mode glyphs only need the alpha threshold + the COPY cycle. This is
       the bulk of the Usamune-style "no separate overlay frame" win. */
    gDPSetAlphaCompare(gDisplayListHead++, G_AC_THRESHOLD);
    gDPSetBlendColor(gDisplayListHead++, 255, 255, 255, 128);
    set_mode_copy();
#else
    gDPPipeSync(gDisplayListHead++);
    /* own full-screen scissor — at the end_master_display_list detour
       position we inherit whatever the frame left behind (boot/intro frames!).
       A copy-mode texrect CLIPPED by a stale scissor is a documented real-RDP
       lockup erratum (DP freezes PIPE_BUSY|CMD_BUSY) — emulators don't care. */
    gDPSetScissor(gDisplayListHead++, G_SC_NON_INTERLACE, 0, 0,
                  SCREEN_WIDTH, SCREEN_HEIGHT);
    gDPSetTexturePersp(gDisplayListHead++, G_TP_NONE);
    gDPSetAlphaCompare(gDisplayListHead++, G_AC_THRESHOLD);
    /* threshold 128, NOT 255: the modulate combiner rounds 255*255 down to 254,
       a 255-threshold would discard every glyph pixel (invisible text!) */
    gDPSetBlendColor(gDisplayListHead++, 255, 255, 255, 128);
    gDPSetRenderMode(gDisplayListHead++, G_RM_AA_XLU_SURF, G_RM_AA_XLU_SURF2);
    set_mode_copy();
#endif
}

/* ---------------------------------------------------------------------------
   MARIO 64 full-colour PRESET — luminance recolour of the HUD glyph textures.
   Modulate only TINTS the multicolour glyphs (a veil); a true recolour rewrites
   every texel as (luminance * preset colour) so the letters become FULLY the
   chosen colour while keeping their 3D shading. Because these are the shared
   main_hud_lut textures, the vanilla lives/coin/star counters get coloured too.
   The pristine textures are cached once so NORMAL restores the originals. */
#define HUD_LUT_N     58
#define HUD_GLYPH_PX  256   /* 16x16 RGBA16 */
ALIGNED8 static u16 sHudGlyphCache[HUD_LUT_N][HUD_GLYPH_PX];
static u8  sHudGlyphCached = 0;
static s32 sHudRecolorApplied = -2;   /* packed RGB, -1 = restored, -2 = never */

#define HUD_MODE_RESTORE  0   /* original textures, no outline */
#define HUD_MODE_OUTLINE  1   /* original FILL + black outline */
#define HUD_MODE_RECOLOR  2   /* preset-colour fill + black outline */
#define HUD_OUTLINE_THRESH 13 /* max-channel below this = outline pixel -> black */

/* camera HUD glyphs (camera / mario head / LAKITU / fixed) are 16x16 too — the
   lakitu symbol should follow the preset colour. (The two arrow glyphs are 8x8,
   so they are left out of the recolour.) */
#define HUD_CAM_N 4   /* main_hud_camera_lut declared in segment2.h */
ALIGNED8 static u16 sHudCamCache[HUD_CAM_N][HUD_GLYPH_PX];

static void hud_tex_recolor(u16 *t, const u16 *cache, s32 r, s32 g, s32 b, s32 mode) {
    s32 j;
    for (j = 0; j < HUD_GLYPH_PX; j++) {
        u16 px = cache[j];
        if (mode == HUD_MODE_RESTORE || (px & 1) == 0) {
            t[j] = px;
        } else {
            /* punchy MAX-channel recolour with a mild "black contrast" curve */
            s32 cr = (px >> 11) & 0x1F, cg = (px >> 6) & 0x1F, cb = (px >> 1) & 0x1F;
            s32 lum = cr, nl, nr, ng, nb;
            if (cg > lum) lum = cg;
            if (cb > lum) lum = cb;
            nl = (lum * (lum + 31)) / 62;
            nr = (nl * r) / 255; ng = (nl * g) / 255; nb = (nl * b) / 255;
            t[j] = (u16)((nr << 11) | (ng << 6) | (nb << 1) | 1);
        }
    }
    osWritebackDCache(t, HUD_GLYPH_PX * 2);
}

static void hud_glyphs_set(s32 r, s32 g, s32 b, s32 mode) {
    u8 **lut = (u8 **) segmented_to_virtual(&main_hud_lut);
    u8 **cam = (u8 **) segmented_to_virtual(&main_hud_camera_lut);
    s32 i, j;
    if (!sHudGlyphCached) {
        for (i = 0; i < HUD_LUT_N; i++) {
            if (lut[i] != NULL) {
                u16 *s = (u16 *) segmented_to_virtual(lut[i]);
                for (j = 0; j < HUD_GLYPH_PX; j++) sHudGlyphCache[i][j] = s[j];
            }
        }
        for (i = 0; i < HUD_CAM_N; i++) {
            if (cam[i] != NULL) {
                u16 *s = (u16 *) segmented_to_virtual(cam[i]);
                for (j = 0; j < HUD_GLYPH_PX; j++) sHudCamCache[i][j] = s[j];
            }
        }
        sHudGlyphCached = 1;
    }
    for (i = 0; i < HUD_LUT_N; i++)
        if (lut[i] != NULL) hud_tex_recolor((u16 *) segmented_to_virtual(lut[i]), sHudGlyphCache[i], r, g, b, mode);
    for (i = 0; i < HUD_CAM_N; i++)
        if (cam[i] != NULL) hud_tex_recolor((u16 *) segmented_to_virtual(cam[i]), sHudCamCache[i], r, g, b, mode);
}

/* idempotent per-frame check — only touches RDRAM when the target changes.
   MARIO 64 HUD always gets a black outline; a colour preset also recolours. */
void pgfx_hud_recolor_tick(void) {
    s32 want = (gPgfxHudStyle == 2 && gHudColPreset != 0)
             ? (((gHudColR & 0xFF) << 16) | ((gHudColG & 0xFF) << 8) | (gHudColB & 0xFF))
             : -1;
    if (want == sHudRecolorApplied) return;
    sHudRecolorApplied = want;
    if (want == -1) hud_glyphs_set(0, 0, 0, HUD_MODE_RESTORE);
    else            hud_glyphs_set(gHudColR, gHudColG, gHudColB, HUD_MODE_RECOLOR);
}

void pgfx_begin(void) {
    pgfx_init();
    pgfx_hud_recolor_tick();
    /* re-bake the font sheet when the HUD color changed (boot settings
       restore included — this sees the loaded values on the first frame) */
    {
        u16 want = (u16)((((u32)gHudColR >> 3) << 11) | (((u32)gHudColG >> 3) << 6)
                       | (((u32)gHudColB >> 3) << 1) | 1u);
        if (sInit && want != sSheetBakedPx) {
            sSheetBakedPx = want;
            if (sSheetInit) sheet_bake();   /* re-tint all 32 slots */
        }
    }
    sHudLut  = (u8 **) segmented_to_virtual(&main_hud_lut);
    if (!sMissBuilt) {
        build_missing_glyphs(sHudLut);   /* sets sMissBuilt = 1 */
        build_punct_glyphs(sHudLut);
    }
    sFrameOpen = 0;   /* RDP state is emitted lazily on the first draw */
}

void pgfx_end(void) {
    if (!sFrameOpen) return;   /* nothing drawn -> zero DL bytes this frame */
    sFrameOpen = 0;
#if PRACTICE_HUD_INPASS
    /* IN-PASS: minimal restore — only the cycle type + alpha compare, so
       anything rendered AFTER the HUD pass (dialogs) is not left in COPY mode.
       The rest of the vanilla RDP state is re-established by the next render. */
    gDPPipeSync(gDisplayListHead++);
    gDPSetCycleType(gDisplayListHead++, G_CYC_1CYCLE);
    gDPSetAlphaCompare(gDisplayListHead++, G_AC_NONE);
#else
    gDPPipeSync(gDisplayListHead++);
    gDPSetCycleType(gDisplayListHead++, G_CYC_1CYCLE);
    gDPSetTexturePersp(gDisplayListHead++, G_TP_PERSP);
    gDPSetAlphaCompare(gDisplayListHead++, G_AC_NONE);
    gDPSetTextureFilter(gDisplayListHead++, G_TF_BILERP);
    gDPSetCombineMode(gDisplayListHead++, G_CC_SHADE, G_CC_SHADE);
    gDPSetRenderMode(gDisplayListHead++, G_RM_AA_ZB_OPA_SURF, G_RM_AA_ZB_OPA_SURF2);
#endif
}

/* (pgfx_draw_icon16, pgfx_dim_rect, pgfx_text_pad removed — no callers;
   text pads are the per-glyph combo textures, icons come from the sheet) */

/* (build_disc_tex, pgfx_load_ia8_raw, pgfx_icon_to_ia, pgfx_draw_icon_ia
   removed — every icon path now goes through the IA4 icon sheet) */

/* ICON SHEET — 256x16 IA4 strip (2 KB). All input-display art lives
   here; ONE load per frame, every icon is a pure texrect with an s-offset.
   Blue<->white ramp survives via the ICON lerp mode (I3 = 8 levels). */
static u8 sIconRowsLoaded;

void pgfx_icon_sheet_blit(s32 slotRow, s32 w, s32 h, const u16 *rgba) {
    s32 yy, xx;
    for (yy = 0; yy < h; yy++) {
        for (xx = 0; xx < w; xx++) {
            u16 p = rgba[yy * w + xx];
            u8 nib = 0;
            if (p & 1) {
                s32 r5 = (p >> 11) & 31;
                s32 t = ((r5 - 11) * 7) / 20;
                if (t < 0) t = 0;
                if (t > 7) t = 7;
                nib = (u8) ((t << 1) | 1);
            }
            {
                s32 bi = (slotRow + yy) * 16 + (xx >> 1);
                if (xx & 1) sIconSheet[bi] = (u8) ((sIconSheet[bi] & 0xF0) | nib);
                else        sIconSheet[bi] = (u8) ((sIconSheet[bi] & 0x0F) | (nib << 4));
            }
        }
    }
    /* FIX: flush to RDRAM for the RDP LoadBlock (s. sheet_blit) */
    osWritebackDCache(&sIconSheet[slotRow * 16], h * 16);
}

static void icon_sheet_ensure(s32 rows) {
    /* ALWAYS load the full sheet (stick+cap+all 9 button slots, rows
       48..196 = 3136 B). One flat load per TMEM acquisition beats the old
       grow-reload chain (88->100->...->196 = up to 4 partial reloads per
       frame as soon as buttons are held). */
    if (rows < 196) rows = 196;
    if (sLastTex == sIconSheet && sIconRowsLoaded >= rows) return;
    sLastTex = sIconSheet;
    sIconRowsLoaded = (u8) rows;
    gDPPipeSync(gDisplayListHead++);
    gDPLoadTextureBlock_4b(gDisplayListHead++, sIconSheet, G_IM_FMT_IA,
                           32, rows, 0,
                           G_TX_NOMIRROR | G_TX_CLAMP, G_TX_NOMIRROR | G_TX_CLAMP,
                           5, 8, G_TX_NOLOD, G_TX_NOLOD);
}

/* COPY-mode icon — pre-tinted RGBA16, stride MUST be a power-of-two
   width (32/16) so the LoadBlock dxt is exact (28/12-wide rows = 7/3 qwords
   = fractional dxt = the classic mid-texture line-drift corruption). Same
   vanilla-HUD pipeline as the font: 4 px/clk, no combiner, no blender. */
/* (Cleanup: pgfx_copy_icon16/Experiment entfernt — Usamune
   rendert Icons selbst in 1-CYCLE, COPY-Icons sind unnoetig) */


void pgfx_icon_sheet_rect(s32 x, s32 y, s32 slotRow, s32 w, s32 h) {
    s32 sy = 240 - y - h;
    if (gPgfxFbMode) {
        if (sFbQN < FBQ_MAX) {
            FbEnt *e = &sFbQ[sFbQN++];
            e->kind = FBK_ICON;
            e->x = (s16) x; e->y = (s16) y;
            e->a = (u8) slotRow; e->b = (u8) w; e->c = (u8) h;
        }
        return;
    }
    set_mode_icon();
    icon_sheet_ensure(slotRow + h);
    gSPTextureRectangle(gDisplayListHead++,
        x << 2, sy << 2, (x + w) << 2, (sy + h) << 2,
        G_TX_RENDERTILE, 0, slotRow << 5, 1024, 1024);
}

/* translucent gray backdrop disc (input-display stick base) — XLU
   fillrect scanlines, integer circle; ONE state block per call. Re-added on
   request (had removed it); ~800 px XLU = ~0.04%% of the frame. */
#define DISC_BAND 3   /* scanline-band height for the stick backdrop disc */
void pgfx_back_disc(s32 cx, s32 cy, s32 r) {
    s32 dy;
    PGFX_ENSURE_OPEN();
    gDPPipeSync(gDisplayListHead++);
    gDPSetCycleType(gDisplayListHead++, G_CYC_1CYCLE);
    gDPSetCombineMode(gDisplayListHead++, G_CC_PRIMITIVE, G_CC_PRIMITIVE);
    gDPSetRenderMode(gDisplayListHead++, G_RM_XLU_SURF, G_RM_XLU_SURF2);
    gDPSetAlphaCompare(gDisplayListHead++, G_AC_NONE);
    gDPSetPrimColor(gDisplayListHead++, 0, 0, 45, 45, 45, 110);
    /* BANDS instead of one fillrect per scanline — 27 rects -> ~9. The
       half-width is taken at each band's row nearest the centre (widest), so the
       band never undersizes the circle. ~Same look at 26px, far fewer draws. */
    for (dy = -r; dy <= r; dy += DISC_BAND) {
        s32 h   = (dy + DISC_BAND > r + 1) ? (r + 1 - dy) : DISC_BAND;
        s32 dyc = (dy < 0 && dy + h > 0) ? 0           /* band straddles centre */
                : (dy >= 0 ? dy : (dy + h - 1));        /* endpoint nearest 0 */
        s32 hw  = 0;
        while ((hw + 1) * (hw + 1) + dyc * dyc <= r * r) hw++;
        {
            s32 sy = 240 - (cy + dy) - h;
            if (sy >= 0 && sy + h <= 239) {
                gDPFillRectangle(gDisplayListHead++, cx - hw, sy, cx + hw + 1, sy + h);
            }
        }
    }
    gDPPipeSync(gDisplayListHead++);
    gDPSetAlphaCompare(gDisplayListHead++, G_AC_THRESHOLD);
    gDPSetPrimColor(gDisplayListHead++, 0, 0, 255, 255, 255, 255);
    sCycMode = 0xFF;   /* force the next set_mode_* to re-emit */
}

// thin solid underline, w pixels wide, sitting just below a text row at y
void pgfx_underline(s32 x, s32 y, s32 w) {
    s32 sy = PGFX_SY(y) + PGFX_CH + 2;
    if (gPgfxStyle == PGFX_STYLE_SM64) return;   /* no header underline for MARIO 64 */
    PGFX_ENSURE_OPEN();
    gDPPipeSync(gDisplayListHead++);
    /* FILL cycle + AA blender = RDP hang — switch to plain OPA first! */
    gDPSetRenderMode(gDisplayListHead++, G_RM_OPA_SURF, G_RM_OPA_SURF2);
    gDPSetCycleType(gDisplayListHead++, G_CYC_FILL);
    /* Menü-Bar folgt der FONT-Farbe (NORMAL = weiss wie immer) */
    gDPSetFillColor(gDisplayListHead++,
        (GPACK_RGBA5551(gHudColR, gHudColG, gHudColB, 1) << 16)
        | GPACK_RGBA5551(gHudColR, gHudColG, gHudColB, 1));
    gDPFillRectangle(gDisplayListHead++, x, sy, x + w - 1, sy + 1);
    gDPPipeSync(gDisplayListHead++);
    gDPSetRenderMode(gDisplayListHead++, G_RM_AA_XLU_SURF, G_RM_AA_XLU_SURF2);
    sCycMode = 0xFF;  /* force the next set_mode_* to re-emit the cycle type */
}

// HUD-font string at native size — pgfx_str already renders this way in the
// SM64 style; kept as an alias for explicit "always HUD font" call sites.
void pgfx_hud_str(s32 x, s32 y, const char *s) {
    pgfx_str(x, y, s);
}

s32 pgfx_hud_strw(const char *s) {
    return pgfx_strw(s);
}

s32 pgfx_strw(const char *s) {
    s32 n = 0;
    while (*s++) n++;
    return n * gPgfxSP;
}

/* ONE combo-char emitter for both the padded and the plain string path
   (defined with the font sheet below). Returns 0 if the char has no TUXIE
   glyph (caller falls back to pgfx_draw_char). */
static s32 pgfx_char_combo(s32 cx, s32 y, u8 c);

/* 1 = bypass the font sheet (menu/editor: the game is paused there, so
   lag is irrelevant — and the >32-distinct-chars menu pages exposed sheet
   glyph corruption on real HW). Gameplay HUD text stays on the sheet. */
u8 gPgfxLegacyText = 0;

/* HUD COLOR — tints OUR text (sheet glyphs are re-BAKED in the chosen
   color: COPY has no combiner, but a one-shot rebake costs zero per frame;
   legacy/fallback glyphs tint via PRIM). Menu text stays white (legacy path).
   Presets share the stars/coins palette (gMColPresetRgb). */
s32 gHudColPreset = 0;          /* MCOL_NORMAL = white */
s32 gHudColR = 255, gHudColG = 255, gHudColB = 255;
s32 gPgfxForceWhite = 0;        /* EVOLUTION-Brand bleibt immer weiss */

/* INPUT-DISPLAY Farbgruppen (CUSTOMIZE > HUD > INPUT DISPLAY) —
   Defaults = der klassische Babyblau/Weiss-Look. PRIM-Ende = Strich/Ring/
   Schrift, ENV-Ende = helle Flaechen (Disc). */
s32 gIdRingPreset = 0, gIdRingR = 255, gIdRingG = 255, gIdRingB = 255;
s32 gIdCapPreset  = 0, gIdCapR  = 95,  gIdCapG  = 185, gIdCapB  = 255;
s32 gIdBtnPreset  = 0, gIdBtnR  = 255, gIdBtnG  = 255, gIdBtnB  = 255;
s32 gIdBFntPreset = 0, gIdBFntR = 95,  gIdBFntG = 185, gIdBFntB = 255;
s32 gPgfxLH = PGFX_LH;          /* (S32 SIZE feature removed — fixed again) */
s32 gPgfxSP = PGFX_SP;

void pgfx_str(s32 x, s32 y, const char *s) {
    s32 cx = x;
    while (*s) {
        u8 c = (u8)*s++;
        if (c != ' ') {
            /* TUXIE chars render from the TMEM-resident font sheet (one
               texrect, zero per-glyph loads — same path as the padded text;
               the combo texture IS the plain glyph since the shadow
               removal). Non-TUXIE chars (menu arrows etc.) keep the old
               per-glyph fallback. */
            if (gPgfxLegacyText || gPgfxStyle != PGFX_STYLE_TUXIE
                || !pgfx_char_combo(cx, y, c)) {
                pgfx_draw_char(cx, y, c);
            }
        }
        cx += gPgfxSP;
    }
}

void pgfx_str_r(s32 rx, s32 y, const char *s) {
    pgfx_str(rx - pgfx_strw(s), y, s);
}

/* TIMER string with tight per-char kerning (MARIO 64 only): the digits sit
   closer than the menu advance, and the separators ( ' ". : ) get a small
   advance so they tuck right up against the adjacent number (slide-timer look).
   Other fonts fall through to the plain pgfx_str / pgfx_str_r path. */
#define TIMER_DIG 13   /* digit advance (~1.3x the base 10) */
#define TIMER_SEP 6    /* separator advance — marks hug the next digit */

static s32 timer_is_sep(u8 c) {
    return (c == '\'' || c == '"' || c == '.' || c == ':');
}

s32 pgfx_strw_timer(const char *s) {
    const char *p;
    s32 w;
    if (gPgfxStyle != PGFX_STYLE_SM64) return pgfx_strw(s);
    w = 0;
    for (p = s; *p; p++) w += timer_is_sep((u8) *p) ? TIMER_SEP : TIMER_DIG;
    return w;
}

/* shared left-to-right emitter (cx = left edge of the first glyph) */
static void pgfx_timer_emit(s32 cx, s32 y, const char *s) {
    const char *p;
    s32 beforeSep = 1;   /* still on the minute digit(s), before the first sep */
    for (p = s; *p; p++) {
        u8 c = (u8) *p;
        s32 issep = timer_is_sep(c);
        if (c != ' ') {
            /* ' tucks -2, the green dash ( " ) and. : tuck -3; minute digits
               before the first separator nudge +1 right. */
            s32 dx;
            if (issep)          dx = (c == '\'') ? -2 : -3;
            else if (beforeSep) dx = 1;
            else                dx = 0;
            pgfx_draw_char(cx + dx, y, c);
        }
        cx += issep ? TIMER_SEP : TIMER_DIG;
        if (issep) beforeSep = 0;
    }
}

void pgfx_str_r_timer(s32 rx, s32 y, const char *s) {
    if (gPgfxStyle != PGFX_STYLE_SM64) { pgfx_str_r(rx, y, s); return; }
    pgfx_timer_emit(rx - pgfx_strw_timer(s), y, s);
}

void pgfx_str_timer(s32 x, s32 y, const char *s) {
    if (gPgfxStyle != PGFX_STYLE_SM64) { pgfx_str(x, y, s); return; }
    pgfx_timer_emit(x, y, s);
}

/* slightly enlarged (12px) string for one-shot HUD callouts (e.g. the RTA
   "START" pop). Point-samples the TUXIE glyph atlas (8px glyph in a 16x16 cell)
   into 12x12 rects. Tinted with the chosen HUD font color (gHudColR/G/B), so it
   follows the FONT color setting. rx = right edge; the string is right-aligned. */
#define PGFX_BIG_PX  12
#define PGFX_BIG_SP  13
#define PGFX_BIG_DXT ((1024 * 8) / PGFX_BIG_PX)   /* 8 texels sampled across 12px */
void pgfx_str_big_r(s32 rx, s32 y, const char *s) {
    s32 n = 0;
    const char *q = s;
    s32 cx, sy, r, g, b;
    while (*q++) n++;
    cx = rx - n * PGFX_BIG_SP;
    sy = 240 - PGFX_BIG_PX - y;
    if (gPgfxForceWhite) { r = g = b = 255; }
    else { r = gHudColR; g = gHudColG; b = gHudColB; }
    PGFX_ENSURE_OPEN();
    while (*s) {
        u8 c = (u8) *s++;
        if (c != ' ') {
            s32 ti;
            if (c >= 'a' && c <= 'z') c -= 32;
            if (c >= 32 && c < 128 && (ti = sTuxieMap[c - 32]) >= 0) {
                set_mode_1cyc();
                pgfx_load_tex16_raw(sTuxieTex[ti]);
                gDPSetPrimColor(gDisplayListHead++, 0, 0, (u8) r, (u8) g, (u8) b, 255);
                gSPTextureRectangle(gDisplayListHead++,
                    cx << 2, sy << 2, (cx + PGFX_BIG_PX) << 2, (sy + PGFX_BIG_PX) << 2,
                    G_TX_RENDERTILE, 0, 0, PGFX_BIG_DXT, PGFX_BIG_DXT);
            }
        }
        cx += PGFX_BIG_SP;
    }
}


/* one dilated-halo texrect per character — the gray follows the exact
   glyph pixels. Pass 1 = all halos (ONE gray state), pass 2 = the white text
   (one copy/1cyc state): two mode transitions per row, no fillrect spam. */
static s32 sheet_slot_for(u8 c);          /* defined below (font sheet) */
static void sheet_ensure_loaded(void);

/* shared single-char combo emitter (sheet texrect, or per-glyph combo
   load as overflow fallback). Returns 1 if drawn, 0 = no TUXIE glyph. */
static s32 pgfx_char_combo(s32 cx, s32 y, u8 c) {
    s32 slot, hx, hy;
    if (c >= 'a' && c <= 'z') c -= 32;
    if (c < 32 || c >= 128) return 0;
    if (sTuxieMap[c - 32] < 0) return 0;
    slot = sheet_slot_for(c);
    /* FIX: slot overflow (33rd+ distinct char, only the menu gets there)
       -> 0 = caller uses the proven per-glyph legacy path. The old single-
       combo fallback load alternated TMEM with the sheet and garbled the
       glyphs on real HW (never exercised before the timer alone never
       overflowed). */
    if (slot < 0) return 0;
    hx = cx;
    hy = PGFX_SY(y);
    /* clipped COPY-mode rect = real-RDP lockup (s. pgfx_copy_icon). A glyph
       whose box touches an edge must NOT be drawn via the COPY sheet path — but
       instead of DROPPING it (which hid e.g. a repositioned DUST counter near the
       bottom edge in CLEAN/TUXIE while MARIO 64 still showed it), return 0 so the
       caller falls back to the clip-safe 1CYCLE per-glyph path. */
    if (hx < 0 || hy < 0 || hx + 8 > SCREEN_WIDTH || hy + 8 > SCREEN_HEIGHT) {
        return 0;
    }
    /* COPY mode, 1:1, 8x8 — vanilla-HUD pipeline cost (4 px/clk, no
       blender). dsdx MUST be 4<<10 in copy mode. */
    set_mode_copy();
    sheet_ensure_loaded();
    gSPTextureRectangle(gDisplayListHead++,
        hx << 2, hy << 2, (hx + 7) << 2, (hy + 7) << 2,
        G_TX_RENDERTILE,
        0, (slot * 8) << 5, 4 << 10, 1 << 10);
    return 1;
}

static void pgfx_str_combo(s32 x, s32 y, const char *str) {
    s32 cx = x;
    const char *p = str;
    while (*p) {
        u8 c = (u8) *p;
        if (c != ' ' && !pgfx_char_combo(cx, y, c)) {
            pgfx_draw_char(cx, y, c);   /* overflow/non-TUXIE fallback */
        }
        cx += gPgfxSP;
        p++;
    }
}

/* TMEM-resident font sheet — 32 glyphs x (16x16 IA4) side by side =
   512x16 strip = exactly 4 KB = the whole TMEM. Loaded ONCE (stays resident
   until an icon/disc load evicts it); every padded char is then a single
   texrect with an s-offset: ZERO per-char loads. Slots are assigned on first
   use; chars beyond 32 fall back to the per-glyph path. */
ALIGNED8 static u8 sSheet[4096];
static s8  sSheetSlot[96];      /* ascii-32 -> slot, -1 = none */
static u8  sSheetUsed;

/* COPY-MODE font sheet — RGBA16 8x8 glyphs, 32 slots x 128 B = 4 KB =
   TMEM, as an 8px-wide x 256-row strip (masks=3, maskt=8; t <= 255, s. the maskt-9 erratum). COPY mode = 4 px/clk and NO blender read-back: a
   glyph costs exactly what a vanilla-HUD glyph costs (~9x cheaper than the
   old 12x12 1-cycle texrect) — measured RDP-bound dust-lag (P:109/T:9)
   demanded pipe cycles, not TMEM. Source texels: the TUXIE canvas' top-left
   8x8 (the ink box the old path sampled at 1:1). */
static void sheet_blit(s32 slot, const u16 *canvas /* 16x16 RGBA16 */) {
    s32 row, x;
    u16 *dst16 = (u16 *) &sSheet[slot * 8 * 16];   /* 8 rows x 16 B */
    for (row = 0; row < 8; row++) {
        for (x = 0; x < 8; x++) {
            u16 px = canvas[row * 16 + x];
            /* bake the HUD color into every opaque texel (art is pure
               white, so a flat recolor is exact) */
            if (px & 1) px = sSheetBakedPx;
            dst16[row * 8 + x] = px;
        }
    }
    /* FIX: the RDP LoadBlock DMAs straight from RDRAM — flush the CPU
       cache lines NOW or the load reads stale memory (wrong glyphs on real
       HW; emulators don't model the cache). 8 rows x 16 B = 128 B. */
    osWritebackDCache(&sSheet[slot * 8 * 16], 8 * 16);
}

/* STATIC slot set — all 32 slots are pre-baked ONCE at init from a
   fixed gameplay charset (timer/values/savestates/popups). The sheet is
   immutable afterwards: no mid-frame blits, no cache flush timing, no grow
   reloads, no partial-height loads — every HW edge case of the dynamic
   assignment is gone. Chars outside the set fall back to the proven
   per-glyph path (rare flash words: XCAM/COIN/CLIP/...). */
static const u8 sSheetCharset[33] = "0123456789ADEFHILNORSTUVWGK:.'\"-";

static void sheet_bake(void) {
    s32 i;
    sSheetInit = 1;
    for (i = 0; i < 96; i++) sSheetSlot[i] = -1;
    sSheetUsed = 0;
    for (i = 0; i < 32; i++) {
        s32 idx = (s32) sSheetCharset[i] - 32;
        s32 ti = sTuxieMap[idx];
        if (ti < 0) continue;
        sSheetSlot[idx] = (s8) sSheetUsed;
        sheet_blit(sSheetUsed, sTuxieTex[ti]);   /* RGBA16 source */
        sSheetUsed++;
    }
}

static s32 sheet_slot_for(u8 c) {
    s32 idx = c - 32;
    if (idx < 0 || idx >= 96) return -1;
    if (!sSheetInit) sheet_bake();
    return sSheetSlot[idx];
}

static void sheet_ensure_loaded(void) {
    if (sLastTex == sSheet) return;
    sLastTex = sSheet;
    /* fixed FULL 4 KB load — RGBA16 8x256 strip (masks=3, maskt=8) */
    gDPPipeSync(gDisplayListHead++);
    gDPLoadTextureBlock(gDisplayListHead++, sSheet, G_IM_FMT_RGBA, G_IM_SIZ_16b,
                        8, 32 * 8, 0,
                        G_TX_NOMIRROR | G_TX_CLAMP, G_TX_NOMIRROR | G_TX_CLAMP,
                        3, 8, G_TX_NOLOD, G_TX_NOLOD);
}

/* =============================================================================
   CPU framebuffer overlay. During the gameplay overlay pass the draw
   calls below only QUEUE; practice_fb_flush (display_and_vsync replacement)
   blits the queue straight into the finished framebuffer while the CPU would
   otherwise idle-wait. The whole HUD then costs the RDP NOTHING.
   ============================================================================= */
void pgfx_fb_reset(void) { sFbQN = 0; sFbCharN = 0; }

static void fbq_str(s32 x, s32 y, const char *str) {
    s32 len = 0;
    const char *p = str;
    while (p[len]) len++;
    if (sFbQN >= FBQ_MAX || sFbCharN + len + 1 > FBQ_CHARS) return;
    {
        FbEnt *e = &sFbQ[sFbQN++];
        s32 i;
        e->kind = FBK_STR;
        e->x = (s16) x; e->y = (s16) y;
        e->a = (u8) sFbCharN; e->b = (u8) len; e->c = 0;
        for (i = 0; i <= len; i++) sFbChars[sFbCharN + i] = str[i];
        sFbCharN = (u16) (sFbCharN + len + 1);
    }
}

/* blue<->white ramp for icon blitting (I3 -> RGBA5551) */
static const u16 sIaRamp[8] = {
    0x5DFF, 0x6E3F, 0x7E7F, 0x8EBF, 0x9EFF, 0xBF7F, 0xDFBF, 0xFFFF
};

static s32 sFbMinY, sFbMaxY;   /* touched row span (targeted writeback) */

static void fb_px(u16 *fb, s32 x, s32 y, u16 c) {
    if (x >= 0 && x < 320 && y >= 0 && y < 240) {
        fb[y * 320 + x] = c;
        if (y < sFbMinY) sFbMinY = y;
        if (y > sFbMaxY) sFbMaxY = y;
    }
}

static void fb_blit_glyph(u16 *fb, s32 x, s32 topY, s32 ti) {
    const u8 *g = sTuxieCombo[ti];
    s32 yy, xx;
    for (yy = 0; yy < 16; yy++) {
        for (xx = 0; xx < 16; xx++) {
            u8 b = g[yy * 8 + (xx >> 1)];
            u8 nib = (xx & 1) ? (b & 0xF) : (b >> 4);
            if (nib == 0xF) fb_px(fb, x + xx - 1, topY + yy - 1, 0xFFFF);
        }
    }
}

static void fb_blit_sheet(u16 *fb, s32 x, s32 topY, s32 row, s32 w, s32 h) {
    s32 yy, xx;
    for (yy = 0; yy < h; yy++) {
        const u8 *src = &sIconSheet[(row + yy) * 16];
        for (xx = 0; xx < w; xx++) {
            u8 b = src[xx >> 1];
            u8 nib = (xx & 1) ? (b & 0xF) : (b >> 4);
            if (nib & 1) fb_px(fb, x + xx, topY + yy, sIaRamp[nib >> 1]);
        }
    }
}

void practice_fb_flush(u16 *fb) {
    s32 i;
    /* CACHED writes (stores coalesce into cache lines = far fewer RDRAM
       transactions than uncached singles), then ONE targeted writeback of the
       touched rows so the VI sees them. */
    sFbMinY = 240; sFbMaxY = -1;
    for (i = 0; i < sFbQN; i++) {
        FbEnt *e = &sFbQ[i];
        if (e->kind == FBK_STR) {
            const char *p = &sFbChars[e->a];
            s32 cx = e->x;
            s32 top = 240 - PGFX_CH - e->y;
            while (*p) {
                u8 c = (u8) *p;
                if (c >= 'a' && c <= 'z') c -= 32;
                if (c >= 32 && c < 128) {
                    s32 ti = sTuxieMap[c - 32];
                    if (ti >= 0) fb_blit_glyph(fb, cx, top, ti);
                }
                cx += gPgfxSP;
                p++;
            }
        } else {
            fb_blit_sheet(fb, e->x, 240 - e->c - e->y, e->a, e->b, e->c);
        }
    }
    sFbQN = 0; sFbCharN = 0;
    if (sFbMaxY >= sFbMinY) {
        osWritebackDCache(&fb[sFbMinY * 320], (sFbMaxY - sFbMinY + 1) * 320 * 2);
    }
}

void pgfx_str_pad(s32 x, s32 y, const char *s) {
    if (gPgfxFbMode) { fbq_str(x, y, s); return; }
    if (gPgfxStyle != PGFX_STYLE_TUXIE) { pgfx_str(x, y, s); return; }
    pgfx_str_combo(x, y, s);   /* single pass: core + ring in one texture */
}
void pgfx_str_r_pad(s32 rx, s32 y, const char *s) {
    if (gPgfxFbMode) { fbq_str(rx - pgfx_strw(s), y, s); return; }
    if (gPgfxStyle != PGFX_STYLE_TUXIE) { pgfx_str_r(rx, y, s); return; }
    pgfx_str_combo(rx - pgfx_strw(s), y, s);
}

static void int_to_str(s32 n, char *buf) {
    char tmp[12];
    s32 neg, i, j;
    neg = (n < 0);
    if (neg) n = -n;
    i = 0;
    if (n == 0) { tmp[i++] = '0'; }
    while (n > 0) { tmp[i++] = (char)('0' + n % 10); n /= 10; }
    if (neg) tmp[i++] = '-';
    for (j = 0; j < i; j++) buf[j] = tmp[i - 1 - j];
    buf[i] = '\0';
}

void pgfx_int(s32 x, s32 y, s32 n) {
    char buf[12];
    int_to_str(n, buf);
    pgfx_str(x, y, buf);
}

void pgfx_int_r(s32 rx, s32 y, s32 n) {
    char buf[12];
    int_to_str(n, buf);
    pgfx_str_r(rx, y, buf);
}

/* horizontally centered integer (cx = center x). */
void pgfx_int_c(s32 cx, s32 y, s32 n) {
    char buf[12];
    int_to_str(n, buf);
    pgfx_str(cx - pgfx_strw(buf) / 2, y, buf);
}

#endif /* PRACTICE_ROM (VANILLA-PURE translation-unit gate) */
