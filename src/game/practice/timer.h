#ifndef PRACTICE_TIMER_H
#define PRACTICE_TIMER_H
#include "../../../include/types.h"

/*
 * Practice timer — 15 Hz tick accumulator, derived from Usamune v1.93u RE.
 *
 * Time unit: 15 Hz ticks (one tick = 2 game frames at 30 fps).
 * Display: centiseconds = acc * 100 / 15
 * Max time: 360000 ticks = 400 minutes (display caps at 99:59.98).
 */

/* --- Run modes ------------------------------------------------------------ */
#define TIMER_STOPPED    0   /* idle, not measuring */
#define TIMER_RUNNING    1   /* accumulating normally */
#define TIMER_WIGGLE     2   /* running + secondary wiggle display */
#define TIMER_DONE       3   /* frozen after stop (GAB/XCAM/GRABX) */
#define TIMER_XCAM_WAIT  4   /* GRABX: ticking internally, display shows grab time */

/* --- Stop modes ----------------------------------------------------------- */
#define TIMER_STOP_GAB   0   /* stop at star grab (first frame of star dance) */
#define TIMER_STOP_XCAM  1   /* stop 1 frame after grab (camera X icon frame) */
#define TIMER_STOP_GRABX 2   /* XCAM_WAIT then DONE, shows both grab + xcam times */

/* --- Display modes (when is the time shown on-screen) --------------------- */
#define TIMER_DISP_ALWAYS 0  /* running time always visible */
#define TIMER_DISP_XCAM   1  /* hidden during run, shown only at the stop event */
#define TIMER_DISP_GRAB   2  /* (same as XCAM/GRABX: only the final stop time) */
#define TIMER_DISP_GRABX  3

/* --- MISC timer action ids (index into gMiscAct[] + label table) ----------
 * When enabled, the run time at the moment the action fires is flashed over
 * the main timer for ~0.3 s. */
#define MA_POLEGRAB    0
#define MA_TREEGRAB    1
#define MA_ROLLOUT     2
#define MA_JUMP        3
#define MA_DIVE        4
#define MA_DOUBLEJUMP  5
#define MA_TRIPLEJUMP  6
#define MA_BREAKDANCE  7
#define MA_LONGJUMP    8
#define MA_BOX         9
#define MA_KILL        10
#define MA_BURN        11
#define MA_WALLKICK    12
#define MA_LEDGEGRAB   13
#define MA_CLIP        14
#define MA_WATERREG    15
#define MA_COIN        16
#define MA_REDCOIN     17
#define MA_BLUECOIN    18
#define MA_ELEVATOR    19
#define MA_GROUNDPOUND 20
#define MA_KICK        21
#define MA_HIT         22
#define MA_SECRET      23
#define MA_BCOINSW     24
#define MA_DOOR        25
#define MA_WATER       26
#define MA_GRAB        27
#define MA_BOWSERHIT   28
#define MA_BOWSERGRAB  29
#define MA_CAPSWITCH   30
#define MA_PURPLESWITCH 31   /* the purple ! switch that spawns boxes (press frame) */
#define MA_COUNT       32

/* --- Limits --------------------------------------------------------------- */
#define TIMER_ACC_MAX       360000u   /* hard cap: ~400 min */
#define TIMER_SPLIT_COUNT   999       /* PB split table entries */
#define TIMER_POS_TABLE_SZ  64        /* position-visited slots for reset detection */

/* --- Public state (read by HUD / ghost system) ---------------------------- */
extern s32 gTimerMode;         /* TIMER_STOPPED / TIMER_RUNNING / TIMER_DONE / TIMER_XCAM_WAIT */
extern u32 gTimerAcc;          /* live 15 Hz tick count */
extern u16 gTimerDisp1;        /* packed display: (minutes << 8) | seconds */
extern u8  gTimerDisp1Cs;      /* centiseconds for primary display */
extern s32 gTimerEnabled;      /* menu: 0=timer feature off, 1=on */
extern s32 gTimerStopMode;     /* TIMER_STOP_GAB / XCAM / GRABX */
extern u32 gTimerGrabAcc;      /* acc saved at grab (GRABX secondary display) */
extern u16 gTimerGrabDisp1;    /* grab packed display */
extern u8  gTimerGrabDisp1Cs;  /* grab centiseconds */
extern s32 gTimerDisplayMode;  /* TIMER_DISP_ALWAYS / XCAM / GRAB / GRABX */
extern s32 gMiscAllUi;         /* menu "ALL" convenience toggle (cosmetic) */
extern s32 gMiscAct[MA_COUNT]; /* per-action MISC timer toggles */
extern s32 gFadeTimerOn;       /* flash the time on the first subarea-fade frame */
extern s32 gSectionTimerOn;    /* 1: run through subareas; 0: reset each subarea */
extern s32 gRealtimerOn;       /* 1: show a second VI wall-clock line (Realtimer) */
extern s32 gRtaTimerOn;        /* 1: per-stage RTA line from star-select (3rd line) */

/* RTA timer hooks: confirm = act-selector A press (play_sound gate); grab = any
 * star collect (star hook); kill = L-reset / menu / stage change. */
void timer_rta_notify_confirm(void);
void timer_rta_notify_grab(void);
void timer_rta_kill(void);

/* Subarea-fade notify (engine_glue warp hook) + warp re-entry reset. warpOp = the
   WARP_OP_* that caused the fade: only WARP_OP_WARP_OBJECT (the Bowser-stage EXIT pipe)
   stops the run; a WARP_FLOOR death-plane fall must NOT (else dying = saveable ghost). */
void timer_notify_fade(s32 warpOp);
void timer_notify_warp_entry(void);  /* init_mario_after_warp: SECTION-off reset */
void timer_notify_grab(s32 noExit);  /* star-collect hook; noExit=1 = 100-coin */

/* --- MISC timer hooks (called from engine event sites) -------------------- */
void timer_misc_event(s32 idx);  /* snapshot run time + flash for ~0.3 s */
void timer_misc_all(s32 on);     /* bulk-set every action toggle */

/* --- Savestate snapshot: full timing state captured/restored with a slot --- */
typedef struct {
    s32 mode;
    u32 acc;
    u16 disp1;
    u8  disp1cs;
    u32 grabAcc;
    u16 grabDisp1;
    u8  grabDisp1cs;
    u8  frameCtr;
    u8  delayCtr;
    u8  animCtr;
    u8  grabSeen;
    u8  xcamSeen;
    u32 prevAction;
    s32 prevHurt;
    u8  rtRunning;
    u8  rtStopped;
    u32 rtLiveVi;   /* live VI delta at save time (rebased on restore) */
    u32 rtStopVi;
    u32 rtGrabVi;
} TimerSnapshot;

void timer_state_save(TimerSnapshot *dst);
void timer_state_restore(const TimerSnapshot *src);

/* MISC-flash display state, persisted ACROSS a user savestate save+load so the
   briefly-shown action time finishes its on-screen duration after a load (e.g. the
   long-jump time still shows when you savestate mid-flash and reload). Kept OUTSIDE
   FullSaveState (stored per-slot in savestates.c) so the ghost startstate size — and
   thus the live v11 ghost format — is unchanged. */
typedef struct {
    s32 frames;
    u16 disp;
    u8  cs;
    u8  off;
} TimerFlash;
void timer_flash_save(TimerFlash *dst);
void timer_flash_restore(const TimerFlash *src);

/* --- Per-frame hooks ------------------------------------------------------ */
void timer_update(void);       /* call every gameplay frame */
void timer_global_update(void);/* call every frame in ALL states (pause tick) */

/* --- Control -------------------------------------------------------------- */
void timer_start(void);    /* arm the timer (run_mode 0 -> 1) */
void timer_reset(void);    /* per-attempt reset (keeps split table) */
void timer_full_reset(void); /* wipes split table too */

/* --- Split recording ------------------------------------------------------ */
/* Record a timed split. igt_ticks = current acc value; idx = split number. */
void timer_split(u32 igt_ticks, u16 split_idx);

/* --- Render --------------------------------------------------------------- */
void timer_render(void);       /* in-game HUD overlay */
s32  timer_is_showing(void);   /* 1 if the timer draws this frame (idle gate) */
void timer_render_menu(void);  /* overlay while the practice menu is open */

/* --- Read API (for ghost / segment consumers) ----------------------------- */
u32  timer_get_acc(void);      /* live tick count */
u16  timer_get_split(u16 idx); /* stored split time for slot idx */
s32  timer_is_running(void);   /* 1 while accumulating */

#endif /* PRACTICE_TIMER_H */
