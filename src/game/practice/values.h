#ifndef PRACTICE_VALUES_H
#define PRACTICE_VALUES_H
#include "../../../include/types.h"

/* Unified VALUES tab: Angle / FSpeed / VSpeed / Lag Frames / Dust + 5 Custom
   memory-read slots.
   - Angle and Dust are ON/OFF only -> always stacked bottom-right ("Screen").
   - FSpeed / VSpeed / Lag Frames are ON/OFF + a BIND: either "Screen" (bottom-
     right) or onto the HUD's Stars / Lives counter (mutual exclusion: one value
     per HUD slot). Coins is intentionally NOT a bind target. */

/* Bind targets (gVal*Bind) — only Screen / Stars / Lives. */
#define VAL_BIND_SCREEN 0
#define VAL_BIND_STARS  1
#define VAL_BIND_LIVES  2
#define VAL_BIND_COUNT  3

#define VAL_CUSTOM_SLOTS 5

/* Menu-bound globals. */
extern s32 gValAngleOn;                 /* on/off only (bottom-right) */
extern s32 gValFSpeedOn, gValFSpeedBind;
extern s32 gValVSpeedOn, gValVSpeedBind;
extern s32 gValLagOn,    gValLagBind;
extern s32 gValFSpeedSel, gValVSpeedSel, gValLagSel;  /* OFF/STARS/LIVES cycles */
extern s32 gValDustOn;                  /* dust-frame counter on/off */
extern s32 gValCustomOn;                /* master ON/OFF for the 5 custom slots */
extern s32 gValWkOn;                    /* HUD tab: wallkick-frame display */
extern s32 gValPosOn;                   /* Mario X/Y/Z readout (left) */
extern s32 gValCamOn;                   /* camera pos/focus/yaw/mode readout */

/* Per-frame value cache (called from practice_main_update during gameplay). */
void values_update(void);
s32  values_any_on(void);   /* 1 if any VALUES line is enabled (idle fast-path) */

/* Bottom-right "Screen" stack + Dust counter + Wallkick popup. br_y advances up. */
void values_render(s32 *br_y);

/* If an enabled value is bound to this HUD slot (VAL_BIND_STARS / VAL_BIND_LIVES),
   write it to *out and return 1; else return 0. Pointer form so a *negative* bound
   value (backwards FSpeed / falling VSpeed) still overrides. Used by hud_custom_apply. */
s32 values_hud_override(s32 bind, s32 *out);

/* onChange hooks for the bind cycles — enforce one-value-per-HUD-slot. */
void values_bind_fix_fspeed(void);
void values_bind_fix_vspeed(void);
void values_bind_fix_lag(void);

/* slot-selector cycle onChange (OFF/STARS/LIVES) + post-load sync. */
void values_sel_fspeed(void);
void values_sel_vspeed(void);
void values_sel_lag(void);
void values_sel_sync(void);

/* Custom byte-editor sub-page. enter picks which slot (0..4) is being edited. */
u32  values_custom_get_addr(s32 slot);            /* settings persistence */
void values_custom_set_addr(s32 slot, u32 addr);
void values_custom_enter(s32 slot);
void values_custom_input(u16 pressed, u16 down);
void values_custom_render(void);

/* Wallkick-frame hook — called from the wallkick code with the frame (1..5). */
void values_wk_hit(s32 frame);

#endif
