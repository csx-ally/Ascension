#ifndef CAP_EMBLEM_H
#define CAP_EMBLEM_H
#include "../../../include/types.h"

/* Cap emblem letter customization.
   The "M" on Mario's cap is a 32x32 RGBA16 texture (mario_texture_m_logo, the red
   M on a transparent background; the white circle is cap geometry). This module
   bakes a chosen glyph (A-Z, 0-9) in a chosen color over that texture at runtime.

   gCapEmblemChar: 0 = OFF (keep the vanilla red M), 1..36 = glyph index + 1
   (1='A' .. 26='Z', 27='0' .. 36='9'). */
#define CAP_EMBLEM_OFF      0
#define CAP_EMBLEM_NCHARS   36          /* A-Z + 0-9 */
#define CAP_EMBLEM_NVALUES  37          /* OFF + 36 glyphs (menu cycle range) */

extern s32 gCapEmblemChar;
extern s32 gCapEmblemPreset;            /* MCOL_* letter-color preset (like coins) */
extern s32 gCapEmblemR, gCapEmblemG, gCapEmblemB;       /* letter color */
extern s32 gCapEmblemBasePreset;        /* MCOL_* background (the white disc) preset */
extern s32 gCapEmblemBaseR, gCapEmblemBaseG, gCapEmblemBaseB;  /* background color */
extern s32 gCapEmblemHot;               /* hot mirror: 1 -> update must run */
extern s32 gCapEmblemFlip;              /* 1 = rotate glyph 180 (Waluigi L) */

void cap_emblem_update(void);           /* per-frame apply (idle-clean when OFF) */
void cap_emblem_char_changed(void);     /* menu onChange: letter cycle */
void cap_emblem_preset_changed(void);   /* menu onChange: letter color-preset */
void cap_emblem_rgb_changed(void);      /* menu onChange: letter R/G/B -> CUSTOM */
void cap_emblem_base_preset_changed(void); /* menu onChange: background color-preset */
void cap_emblem_base_rgb_changed(void);    /* menu onChange: background R/G/B */
void cap_emblem_reset(void);            /* Z-hold reset to OFF + defaults */
#if PRACTICE_ENABLE_GHOSTS
void cap_emblem_apply_to_copy(u8 *copyBase, u8 *origBase); /* bake the ghost look (erased M, blue buttons, blue/red eyes) into the race puppet's group0 copy */
#endif
#endif /* CAP_EMBLEM_H */
