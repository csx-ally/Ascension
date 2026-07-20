#include "config.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM
#if PRACTICE_ENABLE_MARIO_COLORS

#include "mario_colors.h"
#include "../memory.h"   /* segmented_to_virtual */
#include "../area.h"     /* gCurrentArea — segment table only valid in-game */
#include "../../../include/PR/gbi.h"
#if PRACTICE_ENABLE_MISC_COLORS
#include "misc_colors.h"   /* gMColPresetRgb solid-color table */
#endif
#if PRACTICE_ENABLE_CAP_EMBLEM
#include "cap_emblem.h"    /* set the cap letter for character presets */
#endif
#if PRACTICE_ENABLE_GHOSTS
#include "ghost.h"         /* ghost replay dark-blue tint (GHOST_TINT_*) */
#endif

/* Forward declarations — these globals live in actors/group0.c (via model.inc.c).
   'static const' was removed so they can be patched here at runtime.

   IMPORTANT: group0 (Mario's model) is loaded MIO0-compressed to segment 0x04,
   so &mario_*_lights_group is a *segmented* address (0x04xxxxxx), not the real
   RAM location of the decompressed data. We must run it through
   segmented_to_virtual before writing, otherwise the patch lands nowhere and
   the colors never change. */
extern Lights1 mario_red_lights_group;
extern Lights1 mario_blue_lights_group;
extern Lights1 mario_white_lights_group;
extern Lights1 mario_brown1_lights_group;
extern Lights1 mario_beige_lights_group;
extern Lights1 mario_brown2_lights_group;

/* Enable flags */
s32 gMarioCapEnabled = 0;
s32 gMarioOvlEnabled = 0;
s32 gMarioGlvEnabled = 0;
s32 gMarioBotEnabled = 0;
s32 gMarioSknEnabled = 0;
s32 gMarioHarEnabled = 0;

/* Custom colors — initialized to SM64 defaults */
s32 gMarioCapR = 255; s32 gMarioCapG =   0; s32 gMarioCapB =   0;
s32 gMarioOvlR =   0; s32 gMarioOvlG =   0; s32 gMarioOvlB = 255;
s32 gMarioGlvR = 255; s32 gMarioGlvG = 255; s32 gMarioGlvB = 255;
s32 gMarioBotR = 114; s32 gMarioBotG =  28; s32 gMarioBotB =  14;
s32 gMarioSknR = 254; s32 gMarioSknG = 193; s32 gMarioSknB = 121;
s32 gMarioHarR = 115; s32 gMarioHarG =   6; s32 gMarioHarB =   0;

/* Character preset cycle (menu). 0 = CUSTOM: whatever the manual toggles/RGB
   say. Picking a character enables all six groups and loads its palette;
   touching any toggle/RGB afterwards flips the label back to CUSTOM. */
s32 gMarioPreset = MARIO_PRESET_CUSTOM;

extern s32 gMarioColorsHot;   /* defined below (hot mirror) */

static const u8 sMarioPresetPal[][6][3] = {
    /* cap/shirt overalls gloves boots skin hair */
    { {  0,144,  0}, {  0,  0,180}, {255,255,255}, { 96, 48, 12}, {254,193,121}, { 72, 40,  8} },  /* LUIGI */
    { {255,216,  0}, {124,  0,160}, {255,255,255}, { 44,112, 44}, {254,193,121}, { 64, 32,  8} },  /* WARIO */
    { { 88,  0,152}, { 44, 24, 92}, {255,255,255}, {200, 96,  0}, {254,193,121}, { 56, 28,  8} },  /* WALUIGI */
    { { 24, 24, 24}, { 24, 24, 24}, { 24, 24, 24}, { 24, 24, 24}, { 24, 24, 24}, { 24, 24, 24} },  /* BLACK */
    { {255,255,255}, {255,255,255}, {255,255,255}, {255,255,255}, {255,255,255}, {255,255,255} }   /* WHITE */
};

/* map a solid-color Mario preset to its shared MCOL palette index
   (gMColPresetRgb). Returns -1 if the preset is not a solid color. */
static s32 mario_solid_mcol(s32 preset) {
    /* if/else (NOT switch) — a jump-table jr-dispatch in the practice segment
       trips the binutils HI16/LO16 reloc guard at link. */
    if (preset == MARIO_PRESET_YELLOW) return 1;   /* MCOL_YELLOW */
    if (preset == MARIO_PRESET_PURPLE) return 2;
    if (preset == MARIO_PRESET_GREEN)  return 3;
    if (preset == MARIO_PRESET_BLUE)   return 4;
    if (preset == MARIO_PRESET_LBLUE)  return 5;
    if (preset == MARIO_PRESET_RED)    return 6;
    if (preset == MARIO_PRESET_PINK)   return 7;
    if (preset == MARIO_PRESET_ORANGE) return 10;  /* MCOL_ORANGE */
    return -1;
}

/* set the cap-emblem letter that goes with a character preset
   (Luigi -> L, Wario/Waluigi -> W). Other presets leave the letter alone. */
static void mario_set_cap_letter(s32 preset) {
#if PRACTICE_ENABLE_CAP_EMBLEM
    s32 ch   = 0;   /* 0 = leave unchanged */
    s32 col  = 0;   /* MCOL_* letter color matching the character */
    s32 flip = 0;   /* 1 = rotate 180 (Waluigi's upside-down L) */
    if (preset == MARIO_PRESET_LUIGI)        { ch = 1 + ('L' - 'A'); col = 3; }            /* L green */
    else if (preset == MARIO_PRESET_WARIO)   { ch = 1 + ('W' - 'A'); col = 4; }            /* W blue */
    else if (preset == MARIO_PRESET_WALUIGI) { ch = 1 + ('L' - 'A'); col = 1; flip = 1; }  /* flipped L yellow */
    if (ch != 0) {
        gCapEmblemChar = ch;
        cap_emblem_char_changed();   /* resets flip to 0 */
        gCapEmblemFlip = flip;       /* ...so set it AFTER */
        gCapEmblemPreset = col;
        cap_emblem_preset_changed();
    }
#else
    (void) preset;
#endif
}

void mario_colors_set_preset(void) {
    const u8 (*pal)[3];
    s32 solid;
    gMarioColorsHot = 1;   /* re-arm apply — settings can change OUTSIDE
                              gameplay (file select/title), where the menu-open
                              apply path never runs (C=1/R=0 diagnosis). */
    if (gMarioPreset == MARIO_PRESET_CUSTOM) return;   /* keep manual state */

    /* New solid-color presets: fill all six groups from the shared MCOL
       palette so Mario becomes one flat colour. */
    solid = mario_solid_mcol(gMarioPreset);
    if (solid >= 0) {
#if PRACTICE_ENABLE_MISC_COLORS
        s32 r = gMColPresetRgb[solid][0];
        s32 g = gMColPresetRgb[solid][1];
        s32 b = gMColPresetRgb[solid][2];
        gMarioCapEnabled = 1; gMarioCapR = r; gMarioCapG = g; gMarioCapB = b;
        gMarioOvlEnabled = 1; gMarioOvlR = r; gMarioOvlG = g; gMarioOvlB = b;
        gMarioGlvEnabled = 1; gMarioGlvR = r; gMarioGlvG = g; gMarioGlvB = b;
        gMarioBotEnabled = 1; gMarioBotR = r; gMarioBotG = g; gMarioBotB = b;
        gMarioSknEnabled = 1; gMarioSknR = r; gMarioSknG = g; gMarioSknB = b;
        gMarioHarEnabled = 1; gMarioHarR = r; gMarioHarG = g; gMarioHarB = b;
#endif
        return;
    }

    /* Character / BLACK / WHITE presets: full palette from the table. */
    pal = sMarioPresetPal[gMarioPreset - 1];
    gMarioCapEnabled = 1; gMarioCapR = pal[0][0]; gMarioCapG = pal[0][1]; gMarioCapB = pal[0][2];
    gMarioOvlEnabled = 1; gMarioOvlR = pal[1][0]; gMarioOvlG = pal[1][1]; gMarioOvlB = pal[1][2];
    gMarioGlvEnabled = 1; gMarioGlvR = pal[2][0]; gMarioGlvG = pal[2][1]; gMarioGlvB = pal[2][2];
    gMarioBotEnabled = 1; gMarioBotR = pal[3][0]; gMarioBotG = pal[3][1]; gMarioBotB = pal[3][2];
    gMarioSknEnabled = 1; gMarioSknR = pal[4][0]; gMarioSknG = pal[4][1]; gMarioSknB = pal[4][2];
    gMarioHarEnabled = 1; gMarioHarR = pal[5][0]; gMarioHarG = pal[5][1]; gMarioHarB = pal[5][2];
    mario_set_cap_letter(gMarioPreset);
}

void mario_colors_touch(void) {
    gMarioPreset = MARIO_PRESET_CUSTOM;
    gMarioColorsHot = 1;   /* see mario_colors_set_preset */
}

void mario_colors_reset(void) {
    gMarioPreset = MARIO_PRESET_CUSTOM;
    gMarioColorsHot = 1;   /* one restore pass even from non-gameplay */
    gMarioCapEnabled = 0; gMarioOvlEnabled = 0; gMarioGlvEnabled = 0;
    gMarioBotEnabled = 0; gMarioSknEnabled = 0; gMarioHarEnabled = 0;
    gMarioCapR = 255; gMarioCapG =   0; gMarioCapB =   0;
    gMarioOvlR =   0; gMarioOvlG =   0; gMarioOvlB = 255;
    gMarioGlvR = 255; gMarioGlvG = 255; gMarioGlvB = 255;
    gMarioBotR = 114; gMarioBotG =  28; gMarioBotB =  14;
    gMarioSknR = 254; gMarioSknG = 193; gMarioSknB = 121;
    gMarioHarR = 115; gMarioHarG =   6; gMarioHarB =   0;
}

static void patch_lights1(Lights1 *seg, s32 r, s32 g, s32 b) {
    Lights1 *lt = (Lights1 *)segmented_to_virtual(seg);
    unsigned char ur, ug, ub;
    ur = (unsigned char)r;
    ug = (unsigned char)g;
    ub = (unsigned char)b;
    lt->a.l.col[0]  = ur >> 1; lt->a.l.col[1]  = ug >> 1; lt->a.l.col[2]  = ub >> 1;
    lt->a.l.colc[0] = ur >> 1; lt->a.l.colc[1] = ug >> 1; lt->a.l.colc[2] = ub >> 1;
    lt->l[0].l.col[0]  = ur; lt->l[0].l.col[1]  = ug; lt->l[0].l.col[2]  = ub;
    lt->l[0].l.colc[0] = ur; lt->l[0].l.colc[1] = ug; lt->l[0].l.colc[2] = ub;
}

static void restore_lights1(Lights1 *seg, s32 ar, s32 ag, s32 ab, s32 dr, s32 dg, s32 db) {
    Lights1 *lt = (Lights1 *)segmented_to_virtual(seg);
    /* restore original SM64 values (ambient = roughly half of diffuse) */
    lt->a.l.col[0]  = (unsigned char)ar; lt->a.l.col[1]  = (unsigned char)ag; lt->a.l.col[2]  = (unsigned char)ab;
    lt->a.l.colc[0] = (unsigned char)ar; lt->a.l.colc[1] = (unsigned char)ag; lt->a.l.colc[2] = (unsigned char)ab;
    lt->l[0].l.col[0]  = (unsigned char)dr; lt->l[0].l.col[1]  = (unsigned char)dg; lt->l[0].l.col[2]  = (unsigned char)db;
    lt->l[0].l.colc[0] = (unsigned char)dr; lt->l[0].l.colc[1] = (unsigned char)dg; lt->l[0].l.colc[2] = (unsigned char)db;
}

/* Idle fast-path bookkeeping: 1 while any group was patched last frame, so we
   run exactly ONE restore pass after everything is switched back to default
   and then stop touching the Lights1 data entirely. Vanilla parity: with all
   colors default the CPU writes NOTHING into RSP-read model data per frame. */
static s32 sMarioColorsWereActive = 0;
s32 gMarioColorsHot = 1;   /* 1 -> apply must run (starts 1, self-corrects) */

void mario_colors_apply(void) {
    s32 active;
    if (gCurrentArea == NULL) return;   /* no level loaded -> segment 4 unmapped */

#if PRACTICE_ENABLE_GHOSTS
    /* Ghost replay: override ALL six groups with the dark water-blue tint,
       ignoring the user's colours. Keep hot so this re-runs every frame, and
       force WereActive so the normal path below does ONE restore pass back to
       the user's colours the frame the replay ends (the transparency half is
       applied render-side in render_glue.c). */
    if (ghost_playback_tint_active()) {
        gMarioColorsHot = 1;
        sMarioColorsWereActive = 1;
        patch_lights1(&mario_red_lights_group,    GHOST_TINT_R, GHOST_TINT_G, GHOST_TINT_B);
        patch_lights1(&mario_blue_lights_group,   GHOST_TINT_R, GHOST_TINT_G, GHOST_TINT_B);
        patch_lights1(&mario_white_lights_group,  GHOST_TINT_R, GHOST_TINT_G, GHOST_TINT_B);
        patch_lights1(&mario_brown1_lights_group, GHOST_TINT_R, GHOST_TINT_G, GHOST_TINT_B);
        patch_lights1(&mario_beige_lights_group,  GHOST_TINT_R, GHOST_TINT_G, GHOST_TINT_B);
        patch_lights1(&mario_brown2_lights_group, GHOST_TINT_R, GHOST_TINT_G, GHOST_TINT_B);
        return;
    }
#endif

    active = gMarioCapEnabled || gMarioOvlEnabled || gMarioGlvEnabled
              || gMarioBotEnabled || gMarioSknEnabled || gMarioHarEnabled;
    if (!active && !sMarioColorsWereActive) { gMarioColorsHot = 0; return; }
    gMarioColorsHot = 1;
    sMarioColorsWereActive = active;

    if (gMarioCapEnabled)
        patch_lights1(&mario_red_lights_group,    gMarioCapR, gMarioCapG, gMarioCapB);
    else
        restore_lights1(&mario_red_lights_group,    0x7f,0x00,0x00, 0xff,0x00,0x00);

    if (gMarioOvlEnabled)
        patch_lights1(&mario_blue_lights_group,   gMarioOvlR, gMarioOvlG, gMarioOvlB);
    else
        restore_lights1(&mario_blue_lights_group,   0x00,0x00,0x7f, 0x00,0x00,0xff);

    if (gMarioGlvEnabled)
        patch_lights1(&mario_white_lights_group,  gMarioGlvR, gMarioGlvG, gMarioGlvB);
    else
        restore_lights1(&mario_white_lights_group,  0x7f,0x7f,0x7f, 0xff,0xff,0xff);

    if (gMarioBotEnabled)
        patch_lights1(&mario_brown1_lights_group, gMarioBotR, gMarioBotG, gMarioBotB);
    else
        restore_lights1(&mario_brown1_lights_group, 0x39,0x0e,0x07, 0x72,0x1c,0x0e);

    if (gMarioSknEnabled)
        patch_lights1(&mario_beige_lights_group,  gMarioSknR, gMarioSknG, gMarioSknB);
    else
        restore_lights1(&mario_beige_lights_group,  0x7f,0x60,0x3c, 0xfe,0xc1,0x79);

    if (gMarioHarEnabled)
        patch_lights1(&mario_brown2_lights_group, gMarioHarR, gMarioHarG, gMarioHarB);
    else
        restore_lights1(&mario_brown2_lights_group, 0x39,0x03,0x00, 0x73,0x06,0x00);
}

#endif

#endif /* PRACTICE_ROM (VANILLA-PURE translation-unit gate) */
