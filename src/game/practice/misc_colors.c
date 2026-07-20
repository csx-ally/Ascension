#include "config.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM
#if PRACTICE_ENABLE_MISC_COLORS

#include "misc_colors.h"
#include "../memory.h"   /* segmented_to_virtual */
#include "../area.h"     /* gCurrentArea — segment table only valid in-game */
#include "../../../include/PR/gbi.h"

/* Patched common1 (segment 0x03) data — 'static const' removed in the actor
   model files so the symbols link (same trick as mario_colors.c). The symbol
   addresses are SEGMENTED (0x03xxxxxx) and must go through
   segmented_to_virtual before every access; common1 is re-DMA'd on every
   level (re)load, so patches must be re-applied (see misc_colors_update). */
extern u8      star_seg3_texture_0302A6F0[];           /* star body, 32x32 RGBA16 env-map */
extern Lights1 transparent_star_seg3_lights_0302C488;  /* collected star (vertex lit) */
extern Vtx     coin_seg3_vertex_030056C0[];            /* yellow coin quad (4 vtx) */
extern Vtx     coin_seg3_vertex_03005700[];            /* blue coin quad (4 vtx) */
extern Vtx     coin_seg3_vertex_03005740[];            /* red coin quad (4 vtx) */

/* Vanilla colors (restore values) */
#define COIN_Y_DEF_R 255
#define COIN_Y_DEF_G 255
#define COIN_Y_DEF_B 0
#define COIN_B_DEF_R 120
#define COIN_B_DEF_G 120
#define COIN_B_DEF_B 255
#define COIN_R_DEF_R 255
#define COIN_R_DEF_G 0
#define COIN_R_DEF_B 0

/* Star defaults: the CUSTOM RGB starts out as the star's yellow */
#define STAR_DEF_R 255
#define STAR_DEF_G 226
#define STAR_DEF_B 0

s32 gStarColPreset = MCOL_NORMAL;
s32 gStarColR = STAR_DEF_R; s32 gStarColG = STAR_DEF_G; s32 gStarColB = STAR_DEF_B;

s32 gCoinYPreset = MCOL_NORMAL;
s32 gCoinYR = COIN_Y_DEF_R; s32 gCoinYG = COIN_Y_DEF_G; s32 gCoinYB = COIN_Y_DEF_B;
s32 gCoinBPreset = MCOL_NORMAL;
s32 gCoinBR = COIN_B_DEF_R; s32 gCoinBG = COIN_B_DEF_G; s32 gCoinBB = COIN_B_DEF_B;
s32 gCoinRPreset = MCOL_NORMAL;
s32 gCoinRR = COIN_R_DEF_R; s32 gCoinRG = COIN_R_DEF_G; s32 gCoinRB = COIN_R_DEF_B;

/* RGB per preset (indexes MCOL_YELLOW..MCOL_ORANGE; NORMAL/CUSTOM unused) */
const u8 gMColPresetRgb[MCOL_COUNT][3] = {   /* shared with HUD color */
    {   0,   0,   0 },   /* NORMAL (unused) */
    { 255, 240,   0 },   /* YELLOW (brighter) */
    { 198,  80, 255 },   /* PURPLE (lighter) */
    {  40, 240,  60 },   /* GREEN (lighter) */
    {  30, 120, 255 },   /* BLUE (slightly lighter)*/
    { 112, 200, 255 },   /* LIGHT BLUE */
    { 255,   0,   0 },   /* RED */
    { 255,  45, 190 },   /* PINK (knalliger) */
    { 255, 255, 255 },   /* WHITE */
    {  24,  24,  24 },   /* BLACK */
    { 255, 140,   0 },   /* ORANGE (vivid) */
    {   0,   0,   0 }    /* CUSTOM (unused) */
};

/* ---------------------------------------------------------------------------
   Star body texture tint.
   The opaque star's yellow comes from a 32x32 RGBA16 env-mapped gradient
   (G_CC_DECALFADE — vertex lights play no part), so recoloring = rewriting
   the texture. The pristine texture is cached once (the ROM source never
   changes), then every tint maps the cached RED channel (= luminance of the
   yellow gradient) onto the target RGB. A cheap first-pixel check in
   misc_colors_update detects a fresh DMA (level load / death reload) and
   re-applies. The eyes are a separate texture and stay untouched.
   --------------------------------------------------------------------------- */
#define STAR_TEX_PX 1024   /* 32x32 */
static u16 sStarTexCache[STAR_TEX_PX];
static s32 sStarTexCached = 0;
static u16 sStarTintPx0   = 0;   /* expected tex[0] after the last tint */

static void star_tex_tint(s32 r, s32 g, s32 b) {
    u16 *tex = (u16 *) segmented_to_virtual(star_seg3_texture_0302A6F0);
    s32 i;
    if (!sStarTexCached) {   /* first ever tint: source is still pristine */
        for (i = 0; i < STAR_TEX_PX; i++) sStarTexCache[i] = tex[i];
        sStarTexCached = 1;
    }
    for (i = 0; i < STAR_TEX_PX; i++) {
        u16 px = sStarTexCache[i];
        s32 lum = (px >> 11) & 0x1F;   /* red channel = gradient luminance */
        s32 nr = (lum * r) / 255;
        s32 ng = (lum * g) / 255;
        s32 nb = (lum * b) / 255;
        tex[i] = (u16)((nr << 11) | (ng << 6) | (nb << 1) | (px & 1));
    }
    sStarTintPx0 = tex[0];
}

static void star_tex_restore(void) {
    u16 *tex;
    s32 i;
    if (!sStarTexCached) return;   /* never tinted -> still pristine */
    tex = (u16 *) segmented_to_virtual(star_seg3_texture_0302A6F0);
    for (i = 0; i < STAR_TEX_PX; i++) tex[i] = sStarTexCache[i];
}

/* ---------------------------------------------------------------------------
   Lights1 / Vtx patch helpers (same scheme as mario_colors.c)
   --------------------------------------------------------------------------- */
static void patch_lights1(Lights1 *seg, s32 r, s32 g, s32 b) {
    Lights1 *lt = (Lights1 *) segmented_to_virtual(seg);
    unsigned char ur = (unsigned char) r;
    unsigned char ug = (unsigned char) g;
    unsigned char ub = (unsigned char) b;
    lt->a.l.col[0]  = ur >> 1; lt->a.l.col[1]  = ug >> 1; lt->a.l.col[2]  = ub >> 1;
    lt->a.l.colc[0] = ur >> 1; lt->a.l.colc[1] = ug >> 1; lt->a.l.colc[2] = ub >> 1;
    lt->l[0].l.col[0]  = ur; lt->l[0].l.col[1]  = ug; lt->l[0].l.col[2]  = ub;
    lt->l[0].l.colc[0] = ur; lt->l[0].l.colc[1] = ug; lt->l[0].l.colc[2] = ub;
}

static void restore_lights1(Lights1 *seg, s32 ar, s32 ag, s32 ab, s32 dr, s32 dg, s32 db) {
    Lights1 *lt = (Lights1 *) segmented_to_virtual(seg);
    lt->a.l.col[0]  = (unsigned char) ar; lt->a.l.col[1]  = (unsigned char) ag; lt->a.l.col[2]  = (unsigned char) ab;
    lt->a.l.colc[0] = (unsigned char) ar; lt->a.l.colc[1] = (unsigned char) ag; lt->a.l.colc[2] = (unsigned char) ab;
    lt->l[0].l.col[0]  = (unsigned char) dr; lt->l[0].l.col[1]  = (unsigned char) dg; lt->l[0].l.col[2]  = (unsigned char) db;
    lt->l[0].l.colc[0] = (unsigned char) dr; lt->l[0].l.colc[1] = (unsigned char) dg; lt->l[0].l.colc[2] = (unsigned char) db;
}

/* Coins are IA16 textures modulated by the quad's VERTEX color (lighting off),
   so the coin color is just the cn[] bytes of its 4 vertices. */
static void patch_coin_vtx(Vtx *seg, s32 r, s32 g, s32 b) {
    Vtx *v = (Vtx *) segmented_to_virtual(seg);
    s32 i;
    for (i = 0; i < 4; i++) {
        v[i].v.cn[0] = (u8) r;
        v[i].v.cn[1] = (u8) g;
        v[i].v.cn[2] = (u8) b;
    }
}

/* ---------------------------------------------------------------------------
   Per-frame apply
   --------------------------------------------------------------------------- */
s32 misc_colors_star_force_opaque(void) {
    /* Everything except NORMAL: in-level stars always use the full opaque
       model (eyes included) — YELLOW keeps it vanilla-yellow, color presets /
       CUSTOM get the tint. Only NORMAL keeps the vanilla transparent model
       for already-collected stars. */
    return gStarColPreset != MCOL_NORMAL;
}

/* Idle fast-path bookkeeping: with every preset on NORMAL the per-frame
   coin-vertex + star-light writes are pure vanilla-data rewrites (~700 B per
   frame into RSP-read segment 3 — memory traffic vanilla does NOT have) and
   are skipped entirely; one extra pass right after switching back to NORMAL
   restores the vanilla data, then we stop. */
static s32 sMiscColorsWereActive = 0;
s32 gMiscColorsHot = 1;   /* 1 -> update must run (starts 1, self-corrects) */

void misc_colors_update(void) {
    s32 active;
    if (gCurrentArea == NULL) return;   /* no level loaded -> segment 3 unmapped */

    active = (gCoinYPreset != MCOL_NORMAL) || (gCoinBPreset != MCOL_NORMAL)
          || (gCoinRPreset != MCOL_NORMAL)
          || (gStarColPreset != MCOL_NORMAL && gStarColPreset != MCOL_YELLOW);
    if (!active && !sMiscColorsWereActive) { gMiscColorsHot = 0; return; }
    gMiscColorsHot = 1;
    sMiscColorsWereActive = active;

    /* Coins: cheap (12 vertices), patch every frame like mario_colors does.
       The RGB globals always hold the live color (preset picks copy into
       them, NORMAL holds the vanilla values), so this is one unconditional
       write per type — and a fresh DMA gets overwritten the same frame. */
    patch_coin_vtx(coin_seg3_vertex_030056C0, gCoinYR, gCoinYG, gCoinYB);
    patch_coin_vtx(coin_seg3_vertex_03005700, gCoinBR, gCoinBG, gCoinBB);
    patch_coin_vtx(coin_seg3_vertex_03005740, gCoinRR, gCoinRG, gCoinRB);

    /* Transparent (collected) star: vertex lit -> light patch every frame. */
    if (gStarColPreset == MCOL_NORMAL || gStarColPreset == MCOL_YELLOW) {
        restore_lights1(&transparent_star_seg3_lights_0302C488,
                        0x03, 0x05, 0x17, 0x1e, 0x32, 0xe6);
    } else {
        patch_lights1(&transparent_star_seg3_lights_0302C488,
                      gStarColR, gStarColG, gStarColB);
    }

    /* Opaque star texture: only re-tint when a fresh DMA wiped the tint
       (first pixel no longer matches what the last tint wrote). */
    if (gStarColPreset != MCOL_NORMAL && gStarColPreset != MCOL_YELLOW) {
        u16 *tex = (u16 *) segmented_to_virtual(star_seg3_texture_0302A6F0);
        if (tex[0] != sStarTintPx0 || !sStarTexCached) {
            star_tex_tint(gStarColR, gStarColG, gStarColB);
        }
    }
}

/* ---------------------------------------------------------------------------
   Menu hooks
   --------------------------------------------------------------------------- */
extern s32 gMiscColorsHot;   /* defined above (hot mirror) */

static void preset_to_rgb(s32 preset, s32 *r, s32 *g, s32 *b, s32 dr, s32 dg, s32 db) {
    if (preset == MCOL_NORMAL) {          /* NORMAL shows the vanilla color */
        *r = dr; *g = dg; *b = db;
    } else if (preset != MCOL_CUSTOM) {   /* color preset -> table RGB */
        *r = gMColPresetRgb[preset][0];
        *g = gMColPresetRgb[preset][1];
        *b = gMColPresetRgb[preset][2];
    }                                     /* CUSTOM keeps the manual RGB */
}

void misc_colors_star_preset_changed(void) {
    gMiscColorsHot = 1;   /* re-arm update — change can come from non-gameplay */
    preset_to_rgb(gStarColPreset, &gStarColR, &gStarColG, &gStarColB,
                  STAR_DEF_R, STAR_DEF_G, STAR_DEF_B);
    if (gCurrentArea == NULL) return;
    if (gStarColPreset == MCOL_NORMAL || gStarColPreset == MCOL_YELLOW) {
        star_tex_restore();
    } else {
        star_tex_tint(gStarColR, gStarColG, gStarColB);
    }
}

void misc_colors_star_rgb_changed(void) {
    gMiscColorsHot = 1;   /* re-arm update — change can come from non-gameplay */
    gStarColPreset = MCOL_CUSTOM;
    if (gCurrentArea != NULL) star_tex_tint(gStarColR, gStarColG, gStarColB);
}

void misc_colors_coin_y_preset_changed(void) {
    gMiscColorsHot = 1;   /* re-arm update — change can come from non-gameplay */
    preset_to_rgb(gCoinYPreset, &gCoinYR, &gCoinYG, &gCoinYB,
                  COIN_Y_DEF_R, COIN_Y_DEF_G, COIN_Y_DEF_B);
}
void misc_colors_coin_y_rgb_changed(void) { gCoinYPreset = MCOL_CUSTOM; gMiscColorsHot = 1; }

void misc_colors_coin_b_preset_changed(void) {
    gMiscColorsHot = 1;   /* re-arm update — change can come from non-gameplay */
    preset_to_rgb(gCoinBPreset, &gCoinBR, &gCoinBG, &gCoinBB,
                  COIN_B_DEF_R, COIN_B_DEF_G, COIN_B_DEF_B);
}
void misc_colors_coin_b_rgb_changed(void) { gCoinBPreset = MCOL_CUSTOM; gMiscColorsHot = 1; }

void misc_colors_coin_r_preset_changed(void) {
    gMiscColorsHot = 1;   /* re-arm update — change can come from non-gameplay */
    preset_to_rgb(gCoinRPreset, &gCoinRR, &gCoinRG, &gCoinRB,
                  COIN_R_DEF_R, COIN_R_DEF_G, COIN_R_DEF_B);
}
void misc_colors_coin_r_rgb_changed(void) { gCoinRPreset = MCOL_CUSTOM; gMiscColorsHot = 1; }

/* ---------------------------------------------------------------------------
   Z-reset (back to vanilla)
   --------------------------------------------------------------------------- */
void misc_colors_reset_star(void) {
    gMiscColorsHot = 1;   /* re-arm update — change can come from non-gameplay */
    gStarColPreset = MCOL_NORMAL;
    gStarColR = STAR_DEF_R; gStarColG = STAR_DEF_G; gStarColB = STAR_DEF_B;
    if (gCurrentArea != NULL) star_tex_restore();
}

void misc_colors_reset_coin_y(void) {
    gMiscColorsHot = 1;   /* re-arm update — change can come from non-gameplay */
    gCoinYPreset = MCOL_NORMAL;
    gCoinYR = COIN_Y_DEF_R; gCoinYG = COIN_Y_DEF_G; gCoinYB = COIN_Y_DEF_B;
}

void misc_colors_reset_coin_b(void) {
    gMiscColorsHot = 1;   /* re-arm update — change can come from non-gameplay */
    gCoinBPreset = MCOL_NORMAL;
    gCoinBR = COIN_B_DEF_R; gCoinBG = COIN_B_DEF_G; gCoinBB = COIN_B_DEF_B;
}

void misc_colors_reset_coin_r(void) {
    gMiscColorsHot = 1;   /* re-arm update — change can come from non-gameplay */
    gCoinRPreset = MCOL_NORMAL;
    gCoinRR = COIN_R_DEF_R; gCoinRG = COIN_R_DEF_G; gCoinRB = COIN_R_DEF_B;
}

void misc_colors_reset_coins_all(void) {
    misc_colors_reset_coin_y();
    misc_colors_reset_coin_b();
    misc_colors_reset_coin_r();
}

#endif /* PRACTICE_ENABLE_MISC_COLORS */

#endif /* PRACTICE_ROM (VANILLA-PURE translation-unit gate) */
