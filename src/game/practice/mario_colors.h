#ifndef PRACTICE_MARIO_COLORS_H
#define PRACTICE_MARIO_COLORS_H
#include "../../../include/types.h"

/*
 * Runtime Mario color customizer.
 * Patches the Lights1 structs in actors/mario/model.inc.c directly in RDRAM.
 * Default colors are the SM64 originals; enabling a group overrides that group.
 */

extern s32 gMarioCapEnabled;    /* CAP + SHIRT + ARMS (red group) */
extern s32 gMarioCapR, gMarioCapG, gMarioCapB;

extern s32 gMarioOvlEnabled;    /* OVERALLS + THIGHS (blue group) */
extern s32 gMarioOvlR, gMarioOvlG, gMarioOvlB;

extern s32 gMarioGlvEnabled;    /* GLOVES + HANDS + WINGS (white group) */
extern s32 gMarioGlvR, gMarioGlvG, gMarioGlvB;

extern s32 gMarioBotEnabled;    /* BOOTS / FEET (brown1 group) */
extern s32 gMarioBotR, gMarioBotG, gMarioBotB;

extern s32 gMarioSknEnabled;    /* SKIN / FACE (beige group) */
extern s32 gMarioSknR, gMarioSknG, gMarioSknB;

extern s32 gMarioHarEnabled;    /* HAIR + MUSTACHE (brown2 group) */
extern s32 gMarioHarR, gMarioHarG, gMarioHarB;

/* Character preset cycle (CUSTOM = manual toggles/RGB; the rest load a full
   palette into all six groups). Order = menu cycle order. */
#define MARIO_PRESET_CUSTOM  0
#define MARIO_PRESET_LUIGI   1
#define MARIO_PRESET_WARIO   2
#define MARIO_PRESET_WALUIGI 3
#define MARIO_PRESET_BLACK   4
#define MARIO_PRESET_WHITE   5
#define MARIO_PRESET_YELLOW  6
#define MARIO_PRESET_PURPLE  7
#define MARIO_PRESET_GREEN   8
#define MARIO_PRESET_BLUE    9
#define MARIO_PRESET_LBLUE   10
#define MARIO_PRESET_RED     11
#define MARIO_PRESET_PINK    12
#define MARIO_PRESET_ORANGE  13
#define MARIO_PRESET_COUNT   14
extern s32 gMarioPreset;

void mario_colors_apply(void);      /* call each frame; no-op if nothing enabled */
void mario_colors_set_preset(void); /* onChange of the PRESET cycle item */
void mario_colors_touch(void);      /* onChange of manual edits -> CUSTOM label */
void mario_colors_reset(void);      /* Z on the MARIO COLORS page -> vanilla */

#endif
