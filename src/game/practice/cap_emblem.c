#include "config.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM
#if PRACTICE_ENABLE_CAP_EMBLEM

#include "cap_emblem.h"
#include "cap_font.h"
#include "misc_colors.h"   /* gMColPresetRgb + MCOL_* (shared color presets) */
#include "../memory.h"     /* segmented_to_virtual */
#include "../area.h"       /* gCurrentArea — segment 4 only valid in-game */
#if PRACTICE_ENABLE_GHOSTS
#include "ghost.h"         /* ghost_playback_tint_active + GHOST_TINT_*      */
#endif

/* The cap M texture, 'static const' removed in actors/mario/model.inc.c so it
   links + is writable here (same trick as mario_colors.c's Lights1 groups).
   group0 (Mario) is loaded MIO0-compressed to segment 0x04, so the symbol is a
   SEGMENTED address (0x04xxxxxx) and must go through segmented_to_virtual
   before every access; it is re-DMA'd on every level (re)load. */
extern u8 mario_texture_m_logo[];        /* 32x32 RGBA16 (cap emblem: M + disc) */
extern u8 mario_texture_yellow_button[]; /* 32x32 RGBA16 (overall buttons) */

#define CAP_TEX_PX 1024   /* 32x32 */

/* Defaults = the vanilla emblem: red letter on a white disc. */
s32 gCapEmblemChar   = CAP_EMBLEM_OFF;
s32 gCapEmblemPreset = MCOL_RED;
s32 gCapEmblemR = 255, gCapEmblemG = 0, gCapEmblemB = 0;
s32 gCapEmblemBasePreset = MCOL_WHITE;
s32 gCapEmblemBaseR = 255, gCapEmblemBaseG = 255, gCapEmblemBaseB = 255;
s32 gCapEmblemHot = 1;   /* starts 1, self-corrects to 0 when idle */
s32 gCapEmblemFlip = 0;  /* 1 = rotate the glyph 180 (Waluigi's upside-down L) */

static u16 sCapTexCache[CAP_TEX_PX];   /* pristine vanilla M (cached once) */
static s32 sCapTexCached = 0;
static s32 sCapWasActive = 0;

#if PRACTICE_ENABLE_GHOSTS
/* Ghost-replay look: pristine button texture cache + a flag so the buttons get
   restored exactly once when the ghost tint ends (parallel to the M-logo cache). */
static u16 sBtnTexCache[CAP_TEX_PX];
static s32 sBtnTexCached = 0;
static s32 sBtnGhosted    = 0;
static s32 sGhostTexApplied = 0;   /* 1 once the ghost-look texture edits are baked (apply ONCE, not per frame) */

/* Eyes: the 8 rendered eye textures (open/half/closed/4 directions/dead), each
   32x32 RGBA16. During the ghost look we recolour them — opaque white sclera ->
   blue, the dark iris/pupil -> red — from a pristine cache (so it's idempotent). */
extern u8 mario_texture_eyes_front[];
extern u8 mario_texture_eyes_half_closed[];
extern u8 mario_texture_eyes_closed[];
extern u8 mario_texture_eyes_right[];
extern u8 mario_texture_eyes_left[];
extern u8 mario_texture_eyes_up[];
extern u8 mario_texture_eyes_down[];
extern u8 mario_texture_eyes_dead[];
#define GHOST_NEYE 8
static u16 sEyeCache[GHOST_NEYE][CAP_TEX_PX];
static s32 sEyeCached  = 0;
static s32 sEyeGhosted = 0;
#endif

static void cache_pristine(u16 *tex) {
    s32 i;
    if (!sCapTexCached) {
        for (i = 0; i < CAP_TEX_PX; i++) sCapTexCache[i] = tex[i];
        sCapTexCached = 1;
    }
}

static void restore_pristine(u16 *tex) {
    s32 i;
    if (!sCapTexCached) return;
    for (i = 0; i < CAP_TEX_PX; i++) tex[i] = sCapTexCache[i];
}

static u16 rgb_to_5551(s32 r, s32 g, s32 b) {
    s32 r5 = (r >> 3) & 0x1F;
    s32 g5 = (g >> 3) & 0x1F;
    s32 b5 = (b >> 3) & 0x1F;
    return (u16) ((r5 << 11) | (g5 << 6) | (b5 << 1) | 1);   /* alpha = 1 (opaque) */
}

/* Re-bake the emblem using the PRISTINE texture as the disc mask:
     - transparent pristine pixel (the corners) -> kept transparent (cap shows);
     - opaque pixel (the disc) -> LETTER colour where the glyph /
       the vanilla "M" is, else the BACKGROUND colour.
   This keeps the emblem exactly the vanilla disc size + shape (no oversize square),
   and the letter is clipped to the disc. OFF keeps the vanilla M shape (recoloured
   by the letter colour), so the disc background is changeable with or without a
   chosen letter. */
static void bake_glyph(u16 *tex) {
    s32 gi = gCapEmblemChar - 1;   /* >=0 = a glyph (A..Z,0..9); <0 = OFF (vanilla M) */
    const unsigned char *g = (gi >= 0 && gi < CAP_FONT_N) ? sCapFont[gi] : NULL;
    u16 ink  = rgb_to_5551(gCapEmblemR, gCapEmblemG, gCapEmblemB);
    u16 base = rgb_to_5551(gCapEmblemBaseR, gCapEmblemBaseG, gCapEmblemBaseB);
    s32 i;
    for (i = 0; i < CAP_TEX_PX; i++) {
        u16 p = sCapTexCache[i];          /* pristine emblem pixel */
        if ((p & 1) == 0) {               /* transparent corner -> leave the cap */
            tex[i] = p;
        } else if (g != NULL) {           /* a letter: glyph -> ink, rest of disc -> base */
            s32 x = i & 31, y = i >> 5;
            s32 bit;
            if (gCapEmblemFlip) { y = 31 - y; }   /* vertical mirror (Waluigi L) */
            bit = (g[y * CAP_FONT_BYTES_PER_ROW + (x >> 3)] >> (7 - (x & 7))) & 1;
            tex[i] = bit ? ink : base;
        } else {                          /* OFF: vanilla M shape (red pixels) -> ink */
            s32 r5 = (p >> 11) & 0x1F, g5 = (p >> 6) & 0x1F, b5 = (p >> 1) & 0x1F;
            tex[i] = (r5 >= 0x10 && g5 <= 0x0A && b5 <= 0x0A) ? ink : base;
        }
    }
}

#if PRACTICE_ENABLE_GHOSTS
/* Recolour (restore == 0) or restore (restore == 1) all 8 rendered eye textures
   for the ghost look. Recolour rule, from the pristine cache so it's idempotent:
   transparent -> keep; opaque bright-on-all-channels (white sclera + highlights)
   -> blue; any other opaque pixel (blue iris + black pupil) -> red. */
static void ghost_eyes_apply(s32 restore) {
    static u8 *const eye[GHOST_NEYE] = {
        mario_texture_eyes_front, mario_texture_eyes_half_closed,
        mario_texture_eyes_closed, mario_texture_eyes_right,
        mario_texture_eyes_left,  mario_texture_eyes_up,
        mario_texture_eyes_down,  mario_texture_eyes_dead,
    };
    u16 blue = rgb_to_5551(GHOST_TINT_R, GHOST_TINT_G, GHOST_TINT_B);
    u16 red  = rgb_to_5551(255, 50, 50);   /* ~80% punchy red (slight white wash) */
    s32 e, i;
    for (e = 0; e < GHOST_NEYE; e++) {
        u16 *tex = (u16 *) segmented_to_virtual(eye[e]);
        if (!sEyeCached) {
            for (i = 0; i < CAP_TEX_PX; i++) sEyeCache[e][i] = tex[i];
        }
        if (restore) {
            for (i = 0; i < CAP_TEX_PX; i++) tex[i] = sEyeCache[e][i];
        } else {
            for (i = 0; i < CAP_TEX_PX; i++) {
                u16 p = sEyeCache[e][i];
                if ((p & 1) == 0) {
                    tex[i] = p;                       /* transparent -> keep */
                } else {
                    s32 r5 = (p >> 11) & 0x1F, g5 = (p >> 6) & 0x1F, b5 = (p >> 1) & 0x1F;
                    tex[i] = (r5 >= 0x10 && g5 >= 0x10 && b5 >= 0x10) ? blue : red;
                }
            }
        }
    }
    if (!sEyeCached) sEyeCached = 1;
}

/* M4.6 (RACE puppet): bake the same ghost-model look the replay gives the live Mario
   — erased M emblem, blue overall buttons, blue-sclera/red-pupil eyes — into the
   ghost's group0 COPY (gGhostGroup0Copy), NOT the live group0. A race renders a
   SEPARATE puppet that already remaps segment 4 to this copy, so the puppet reads as a
   full blue ghost while YOUR live Mario (original group0) stays normal. One-shot,
   called from ghost_tint_ensure when the copy is built. The per-texture copy address
   is copyBase + (segmented_to_virtual(tex) - origBase), exactly like the light groups;
   the copy is still a pristine group0 snapshot here, so the eye recolour reads it raw. */
void cap_emblem_apply_to_copy(u8 *copyBase, u8 *origBase) {
    static u8 *const eye[GHOST_NEYE] = {
        mario_texture_eyes_front, mario_texture_eyes_half_closed,
        mario_texture_eyes_closed, mario_texture_eyes_right,
        mario_texture_eyes_left,  mario_texture_eyes_up,
        mario_texture_eyes_down,  mario_texture_eyes_dead,
    };
    u16 blue = rgb_to_5551(GHOST_TINT_R, GHOST_TINT_G, GHOST_TINT_B);
    u16 red  = rgb_to_5551(255, 50, 50);
    u16 *m, *btn, *tex;
    s32 e, i;
    m = (u16 *) (copyBase + ((u8 *) segmented_to_virtual(mario_texture_m_logo) - origBase));
    for (i = 0; i < CAP_TEX_PX; i++) m[i] = 0x0000;        /* erase the M emblem */
    btn = (u16 *) (copyBase + ((u8 *) segmented_to_virtual(mario_texture_yellow_button) - origBase));
    for (i = 0; i < CAP_TEX_PX; i++) btn[i] = blue;        /* overall buttons -> blue */
    for (e = 0; e < GHOST_NEYE; e++) {                     /* eyes -> blue sclera / red */
        tex = (u16 *) (copyBase + ((u8 *) segmented_to_virtual(eye[e]) - origBase));
        for (i = 0; i < CAP_TEX_PX; i++) {
            u16 p = tex[i];
            if ((p & 1) == 0) continue;                    /* transparent -> keep */
            {
                s32 r5 = (p >> 11) & 0x1F, g5 = (p >> 6) & 0x1F, b5 = (p >> 1) & 0x1F;
                tex[i] = (r5 >= 0x10 && g5 >= 0x10 && b5 >= 0x10) ? blue : red;
            }
        }
    }
}
#endif

/* Per-frame apply (called like misc_colors_update). When OFF, one restore pass
   then idle (hot mirror drops to 0 so the caller stops calling us). When a glyph
   is active we re-bake every frame — that also re-covers a fresh level DMA, and
   it is the user's opt-in customization (off the idle hot path). */
void cap_emblem_update(void) {
    u16 *tex;
    s32 active;
    if (gCurrentArea == NULL) return;   /* no level -> segment 4 unmapped */

#if PRACTICE_ENABLE_GHOSTS
    /* Ghost replay look: erase the cap emblem entirely (no red M, no white disc)
       and recolour the overall buttons to the dark-blue tint, so the replay Mario
       reads as a clean blue ghost with no Mario branding. PERF (replay-lag fix):
       these are ~20 KB of texture writes (M + buttons + 8 eyes); doing them EVERY
       frame cost ~32 lag frames on HW. Mario's actor textures are resident (not
       re-DMA'd per area within a level), so we bake them ONCE on the rising edge
       and leave them — restored by the normal path the frame the tint ends. */
    if (ghost_playback_tint_active()) {
        if (!sGhostTexApplied) {
            u16 blue = rgb_to_5551(GHOST_TINT_R, GHOST_TINT_G, GHOST_TINT_B);
            u16 *btn;
            s32 i;
            tex = (u16 *) segmented_to_virtual(mario_texture_m_logo);
            cache_pristine(tex);                                /* keep the real M */
            for (i = 0; i < CAP_TEX_PX; i++) tex[i] = 0x0000;   /* M + disc -> transparent */
            btn = (u16 *) segmented_to_virtual(mario_texture_yellow_button);
            if (!sBtnTexCached) {
                for (i = 0; i < CAP_TEX_PX; i++) sBtnTexCache[i] = btn[i];
                sBtnTexCached = 1;
            }
            for (i = 0; i < CAP_TEX_PX; i++) btn[i] = blue;     /* buttons -> blue */
            ghost_eyes_apply(0);                                /* eyes -> blue/red */
            sGhostTexApplied = 1;   /* baked — don't redo every frame */
            sCapWasActive = 1;   /* force ONE M-logo restore pass when the tint ends */
            sBtnGhosted   = 1;   /* ...and one button restore pass */
            sEyeGhosted   = 1;   /* ...and one eyes restore pass */
        }
        gCapEmblemHot = 1;   /* keep us scheduled while the tint is live */
        return;
    }
    sGhostTexApplied = 0;   /* tint ended -> next replay re-bakes once */
    /* Tint just ended: put the overall buttons + eyes back exactly once (the
       M-logo is restored by the active/inactive path below via sCapWasActive). */
    if (sBtnGhosted) {
        u16 *btn = (u16 *) segmented_to_virtual(mario_texture_yellow_button);
        s32 i;
        if (sBtnTexCached) {
            for (i = 0; i < CAP_TEX_PX; i++) btn[i] = sBtnTexCache[i];
        }
        sBtnGhosted = 0;
        gCapEmblemHot = 1;   /* make sure this restore frame is acted on */
    }
    if (sEyeGhosted) {
        ghost_eyes_apply(1);
        sEyeGhosted = 0;
        gCapEmblemHot = 1;
    }
#endif

    /* Active = anything differs from the vanilla emblem (red M on white disc) — so
       the background is customisable even with ALPHA = OFF. */
    active = (gCapEmblemChar != CAP_EMBLEM_OFF)
          || gCapEmblemR != 255 || gCapEmblemG != 0   || gCapEmblemB != 0
          || gCapEmblemBaseR != 255 || gCapEmblemBaseG != 255 || gCapEmblemBaseB != 255;
    if (!active && !sCapWasActive) { gCapEmblemHot = 0; return; }
    gCapEmblemHot = 1;

    tex = (u16 *) segmented_to_virtual(mario_texture_m_logo);
    cache_pristine(tex);   /* first ever call: source is still the pristine M */

    if (active) {
        sCapWasActive = 1;
        bake_glyph(tex);
    } else {
        restore_pristine(tex);
        sCapWasActive = 0;
        gCapEmblemHot = 0;   /* one restore pass, then stop touching it */
    }
}

/* ---------------------------------------------------------------------------
   Menu hooks (mirror misc_colors.c's preset/RGB scheme)
   --------------------------------------------------------------------------- */
void cap_emblem_char_changed(void) {
    gCapEmblemHot = 1;   /* covers OFF->restore and a new glyph alike */
    gCapEmblemFlip = 0;  /* a freshly-chosen letter is upright unless re-set */
}

void cap_emblem_preset_changed(void) {
    gCapEmblemHot = 1;
    if (gCapEmblemPreset == MCOL_NORMAL) {        /* NORMAL = the M's red */
        gCapEmblemR = 255; gCapEmblemG = 0; gCapEmblemB = 0;
    } else if (gCapEmblemPreset != MCOL_CUSTOM) { /* color preset -> table */
        gCapEmblemR = gMColPresetRgb[gCapEmblemPreset][0];
        gCapEmblemG = gMColPresetRgb[gCapEmblemPreset][1];
        gCapEmblemB = gMColPresetRgb[gCapEmblemPreset][2];
    }                                             /* CUSTOM keeps manual RGB */
}

void cap_emblem_rgb_changed(void) {
    gCapEmblemPreset = MCOL_CUSTOM;
    gCapEmblemHot = 1;
}

void cap_emblem_base_preset_changed(void) {
    gCapEmblemHot = 1;
    if (gCapEmblemBasePreset == MCOL_NORMAL) {        /* NORMAL = the white disc */
        gCapEmblemBaseR = 255; gCapEmblemBaseG = 255; gCapEmblemBaseB = 255;
    } else if (gCapEmblemBasePreset != MCOL_CUSTOM) { /* color preset -> table */
        gCapEmblemBaseR = gMColPresetRgb[gCapEmblemBasePreset][0];
        gCapEmblemBaseG = gMColPresetRgb[gCapEmblemBasePreset][1];
        gCapEmblemBaseB = gMColPresetRgb[gCapEmblemBasePreset][2];
    }                                                 /* CUSTOM keeps manual RGB */
}

void cap_emblem_base_rgb_changed(void) {
    gCapEmblemBasePreset = MCOL_CUSTOM;
    gCapEmblemHot = 1;
}

void cap_emblem_reset(void) {
    gCapEmblemChar   = CAP_EMBLEM_OFF;
    gCapEmblemFlip   = 0;
    gCapEmblemPreset = MCOL_RED;
    gCapEmblemR = 255; gCapEmblemG = 0; gCapEmblemB = 0;
    gCapEmblemBasePreset = MCOL_WHITE;
    gCapEmblemBaseR = 255; gCapEmblemBaseG = 255; gCapEmblemBaseB = 255;
    gCapEmblemHot = 1;
}

#endif /* PRACTICE_ENABLE_CAP_EMBLEM */
#endif /* PRACTICE_ROM */
