#ifndef PRACTICE_HUD_CUSTOM_H
#define PRACTICE_HUD_CUSTOM_H
#include "../../../include/types.h"

/* Values for gHudLivesMode / gHudStarsMode / gHudCoinsMode */
#define HUD_SLOT_NORMAL  0  /* show normal HUD value */
#define HUD_SLOT_SPEED   1  /* show H-speed */
#define HUD_SLOT_LAG     2  /* show lag frame count */
#define HUD_SLOT_FRAMES  3  /* show frame count */
#define HUD_SLOT_COUNT   4

extern s32 gHudLivesMode;
extern s32 gHudStarsMode;
extern s32 gHudCoinsMode;

extern s32 gHudShowLives;
extern s32 gHudShowCoins;
extern s32 gHudShowStars;
extern s32 gHudShowPower;

void hud_custom_apply(void);
#endif
