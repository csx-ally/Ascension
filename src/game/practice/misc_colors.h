#ifndef PRACTICE_MISC_COLORS_H
#define PRACTICE_MISC_COLORS_H

#include "config.h"
#include "../../../include/PR/ultratypes.h"

#if PRACTICE_ENABLE_MISC_COLORS

/* CUSTOMIZE > MISC — custom STAR and COIN colors.

   Shared preset list for the STARS page and each COIN page. NORMAL = vanilla
   (stars: yellow when uncollected / transparent blue when collected; coins:
   vanilla vertex colors). Every star preset except NORMAL forces the OPAQUE
   "uncollected" model (with eyes) for already-collected in-level stars —
   YELLOW in vanilla yellow, color presets/CUSTOM in their tint (the act
   selector keeps its vanilla collected/uncollected distinction). Picking a
   color preset copies its RGB into the R/G/B items; editing R/G/B flips the
   preset to CUSTOM. */
#define MCOL_NORMAL   0
#define MCOL_YELLOW   1
#define MCOL_PURPLE   2
#define MCOL_GREEN    3
#define MCOL_BLUE     4
#define MCOL_LBLUE    5
#define MCOL_RED      6
#define MCOL_PINK     7
#define MCOL_WHITE    8
#define MCOL_BLACK    9
#define MCOL_ORANGE  10
#define MCOL_CUSTOM  11
#define MCOL_COUNT   12

extern const u8 gMColPresetRgb[MCOL_COUNT][3];   /* */

/* Star color state (preset + live RGB shown in the menu) */
extern s32 gStarColPreset;
extern s32 gStarColR, gStarColG, gStarColB;

/* Coin color state, one set per coin type */
extern s32 gCoinYPreset, gCoinYR, gCoinYG, gCoinYB;
extern s32 gCoinBPreset, gCoinBR, gCoinBG, gCoinBB;
extern s32 gCoinRPreset, gCoinRR, gCoinRG, gCoinRB;

/* Per-frame apply (practice_main_update). Patches the common1 (segment 3)
   model data; also re-tints the star texture after a level DMA reload. */
void misc_colors_update(void);

/* TRUE while the STARS preset is YELLOW: collected in-level stars keep the
   opaque yellow model (hooked in the star spawn behaviours). */
s32 misc_colors_star_force_opaque(void);

/* Menu onChange hooks */
void misc_colors_star_preset_changed(void);
void misc_colors_star_rgb_changed(void);
void misc_colors_coin_y_preset_changed(void);
void misc_colors_coin_y_rgb_changed(void);
void misc_colors_coin_b_preset_changed(void);
void misc_colors_coin_b_rgb_changed(void);
void misc_colors_coin_r_preset_changed(void);
void misc_colors_coin_r_rgb_changed(void);

/* Z-reset hooks (per page) */
void misc_colors_reset_star(void);
void misc_colors_reset_coin_y(void);
void misc_colors_reset_coin_b(void);
void misc_colors_reset_coin_r(void);
void misc_colors_reset_coins_all(void);

#endif /* PRACTICE_ENABLE_MISC_COLORS */
#endif /* PRACTICE_MISC_COLORS_H */
