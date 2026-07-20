#ifndef PRACTICE_SAVEFILE_EDIT_H
#define PRACTICE_SAVEFILE_EDIT_H
#include "../../../include/types.h"

/* SAVEFILE menu: manipulate save data for practice routes.
   All "apply" functions act on the CURRENT save file (gCurrSaveFileNum) and
   persist immediately to EEPROM. */

/* SAVEFILE preset selectors. Each is a menu CYCLE; value 0 = OFF (does nothing).
   Scroll with C-Left/C-Right to pick a state, then press A on the item to APPLY
   it ONCE to the current file. Nothing re-applies afterwards (an L-reset leaves
   the save alone), so stars collected after applying persist.
   To add a state: add its label in practice_menu.c, bump that item's cycleMax,
   and add the case in the matching sf_apply_* fn in savefile_edit.c. */
/* DEFINE: forced starting counters, applied on every level/area (re)entry */
extern s32 gDefCoinOn;     /* define coin counter on/off */
extern s32 gDefCoinCount;  /* 0..255 coins at attempt start */
extern s32 gDefRedOn;      /* define red-coin progress on/off */
extern s32 gDefRedCount;   /* 1..7 red coins already collected */
extern s32 gDefineAttemptReset; /* L-reset pending: DEFINE off -> coins to 0 */
void practice_define_apply(void);

extern s32 gSfSel0;    /* OFF / DW OUT / FS OUT */
extern s32 gSfSel1;    /* OFF / DW OUT / DDD OUT / FS OUT */
extern s32 gSfSel16;   /* OFF / 4 / 7 / 11 / 15 star */
extern s32 gSfSel70;   /* OFF / 19 / 20 / 34 / 38 / 39 / 58 star */
extern s32 gSfSel120;  /* OFF / 26 / 52 / 74 / 103 star */
extern s32 gSfFileSel; /* 120 STAR FILE toggle (ON = apply full file) */

/* Set to 1 when an apply actually wrote the file; menu reads & clears it to give
   feedback (sound + "APPLIED!" text). */
extern s32 gSfApplied;

/* Mutual exclusion: keep only one preset selector non-OFF at a time. onChange
   hook for each FOR-n menu item (zeroes the others when this one != OFF). */
void sf_select_excl0(void);
void sf_select_excl1(void);
void sf_select_excl16(void);
void sf_select_excl70(void);
void sf_select_excl120(void);

/* Apply hooks — wired to the A button of each FOR-n menu item. sf_apply_file
   is the 120 STAR FILE plain ACTION item (hover + A, no selector state). */
void sf_apply_for0(void);
void sf_apply_for1(void);
void sf_apply_for16(void);
void sf_apply_for70(void);
void sf_apply_for120(void);
void sf_apply_file(void);

/* Direct-apply onChange hooks (exclusion + immediate save write). */
void sf_change_for0(void);
void sf_change_for1(void);
void sf_change_for16(void);
void sf_change_for70(void);
void sf_change_for120(void);
void sf_change_file(void);

/* deferred save — menu edits mark pending; flush writes EEPROM on close. */
void savefile_mark_pending(void);
void savefile_flush_pending(void);

/* Boot hook: ensure default files exist (slot D = 120-star, slot A = 0-star).
   Only creates a file if that slot is currently empty (non-destructive). */
void savefile_init_defaults(void);

/* Recompute gMarioState->numStars from the (current) save file. Needed after an
   apply or L-reset when no full level load runs to refresh it. */
void savefile_refresh_live_stars(void);

/* ---------------------------------------------------------------------------
   STAGE manipulators (Phase A — save-flag based). Each is a CYCLE whose first
   value (0) is OFF (the option does nothing / the save's natural state). When a
   non-OFF value is set the corresponding save flags are forced and persisted;
   stage_apply re-applies them on every level (re)load so the choice sticks
   even after leaving and re-entering. OFF leaves the flags as-is.
   --------------------------------------------------------------------------- */
#define STAGE_SWITCH_OFF  0
#define STAGE_SWITCH_UNP  1   /* switch palaces NOT pressed (caps unavailable) */
#define STAGE_SWITCH_PRS  2   /* switch palaces pressed (wing/metal/vanish caps) */
#define STAGE_SWITCH_PRAC 3   /* PRAC: wing+vanish caps ON, metal cap OFF */
extern s32 gStageSwitch;

#define STAGE_MOAT_OFF   0
#define STAGE_MOAT_FILL  1   /* moat full of water */
#define STAGE_MOAT_DRAIN 2   /* moat drained */
extern s32 gStageMoat;

#define STAGE_TOAD_OFF     0
#define STAGE_TOAD_DESPAWN 1  /* all 3 toad stars collected (toads gone) */
#define STAGE_TOAD_SPAWN   2  /* toad stars un-collected (toads give stars) */
extern s32 gStageToad;

/* DDD submarine — save flag SAVE_FLAG_DDD_MOVED_BACK. */
#define STAGE_DDDSUB_OFF     0
#define STAGE_DDDSUB_SPAWN   1  /* sub present (in the way) — flag clear */
#define STAGE_DDDSUB_DESPAWN 2  /* sub moved back / gone — flag set */
extern s32 gStageDddSub;

/* TTC clock speed — LIVE engine global gTTCSpeedSetting, forced before the TTC
   objects (re)spawn (on level load / L-reset). */
#define STAGE_TTC_OFF    0
#define STAGE_TTC_FAST   1
#define STAGE_TTC_RANDOM 2
#define STAGE_TTC_SLOW   3
#define STAGE_TTC_STOP   4
extern s32 gStageTtc;

/* WDW water level — forced in geo_wdw_set_initial_water_level (the engine fn that
   normally derives it from the jump-in height). Heights: Low=31, Mid=1024, High=2816. */
#define STAGE_WDW_OFF  0
#define STAGE_WDW_LOW  1
#define STAGE_WDW_MID  2
#define STAGE_WDW_HIGH 3
extern s32 gStageWdw;

/* MIPS — forced in bhv_mips_init (normally gated on star count + collected flags). */
#define STAGE_MIPS_OFF  0
#define STAGE_MIPS_15   1   /* first MIPS present (15-star variant) */
#define STAGE_MIPS_50   2   /* second MIPS present (50-star variant) */
#define STAGE_MIPS_NONE 3   /* no MIPS (hidden) */
extern s32 gStageMips;

/* CCM racing penguin size — forced in bhv_racing_penguin_init (normally big only at
   120 stars). Big = the "fat" variant that blocks the slide shortcut. */
#define STAGE_PENGU_OFF   0
#define STAGE_PENGU_SMALL 1
#define STAGE_PENGU_BIG   2
extern s32 gStagePengu;

/* DDD Manta Ray — behaviour hook in bhv_manta_ray_init. The DDD script spawns the
   manta on ALL acts now; the hook decides whether to keep it. Read-at-spawn (no
   save flag), applied on the next area load / L-reset. */
#define STAGE_DDDMANTA_OFF     0  /* natural: present acts 2-6, absent on act 1 */
#define STAGE_DDDMANTA_SPAWN   1  /* present incl. act 1 */
#define STAGE_DDDMANTA_DESPAWN 2  /* gone on every act */
extern s32 gStageDddManta;

/* JRB initial mist — hooked in get_quad_collection_from_id (moving_texture.c). */
#define STAGE_JRBMIST_OFF     0   /* natural (mist present) */
#define STAGE_JRBMIST_SPAWN   1   /* force mist present */
#define STAGE_JRBMIST_DESPAWN 2   /* no mist */
extern s32 gStageJrbMist;

/* Star-collection milestone dialog NUMBER override — forces which "you have X
   stars" dialog shows (the values match sStarsNeededForDialog). Hooked in
   get_star_collection_dialog (mario_actions_cutscene.c). */
#define STAGE_STARTXT_NORMAL 0   /* vanilla milestone */
#define STAGE_STARTXT_1      1
#define STAGE_STARTXT_3      2
#define STAGE_STARTXT_8      3
#define STAGE_STARTXT_30     4
#define STAGE_STARTXT_50     5
#define STAGE_STARTXT_70     6
#define STAGE_STARTXT_OFF    7   /* suppress ALL star-milestone textboxes */
extern s32 gStageStarTxt;

/* Star-collection dialog FREQUENCY — OFF = vanilla, ALWAYS = every star, ONCE =
   vanilla (each milestone once), NONE = never (also hides the 120-file textboxes). */
#define STAGE_TXT_OFF    0
#define STAGE_TXT_ALWAYS 1
#define STAGE_TXT_ONCE   2
#define STAGE_TXT_NONE   3
extern s32 gStageTxt;

/* CANNON: all course cannons forced open / closed (live save-flag override) */
#define STAGE_CANNON_OFF    0
#define STAGE_CANNON_OPEN   1
#define STAGE_CANNON_CLOSED 2
extern s32 gStageCannon;
void stage_level_spawn_apply(void);   /* runtime spawns (Pengu in every act) */

/* Force the enabled stage options onto the current save file (+ persist EEPROM). */
void stage_apply(void);
/* Re-force them in RAM only (no EEPROM write) — for every load and after the
   L-reset save rollback, so a same-area L-reset keeps the stage choice. */
void stage_reapply(void);
/* Menu onChange hook for any stage option. */
void stage_on_change(void);

/* Per-frame: mirror the LIVE engine state INTO the Stage-tab globals so the menu
   always shows the actual current TTC clock speed / WDW water level, however it
   was set (painting entry, diamond switch, in-level L+C chord, or the menu). */
void stage_mirror_live(void);

/* Ghost world-config: snapshot / restore the STAGE settings (GHOST_STAGE_N bytes,
   fixed order) so a recorded ghost replays in the world it was made in. _set
   applies in RAM only (no EEPROM write). See savefile_edit.c + ghost.h. */
void ghost_stage_capture(u8 *out);
void ghost_stage_set(const u8 *in);
/* Record-time fixup: pin the live-resolved TTC clock speed / WDW entry water level
   into a captured stage snapshot when the matching STAGE row was OFF, so the replay
   reproduces it exactly. */
void ghost_stage_resolve_live(u8 *stage);

/* Ghost active-SaveFile snapshot/swap (B). _get = primary copy -> .uhg; _apply =
   write ghost's file to both RAM copies (replay); _park/_unpark = save/restore the
   user's BOTH copies (out buffer needs 2*sizeof(struct SaveFile)). Persistence is
   the caller's responsibility (block gSaveFileModified while swapped). */
void ghost_savefile_get(u8 *out);
void ghost_savefile_apply(const u8 *in);
void ghost_savefile_park(u8 *out);
void ghost_savefile_unpark(const u8 *in);

/* Lakitu Skip: temporarily blank the active save to 0 stars (RAM only) /
   restore the real save. */
void savefile_lakitu_apply(void);
void savefile_lakitu_restore(void);
void savefile_15hmc_apply(void);    /* 15 HMC OUT: temp 15-star save + MIPS 15 */
void savefile_15hmc_restore(void);

#endif
