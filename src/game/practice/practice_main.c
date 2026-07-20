#include "config.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM
#include "sc64_debug.h"
#include "practice_main.h"
#include "practice_gfx.h"
#include "savefile_edit.h"   /* stage_apply + gStage* (live save-flag overrides) */
#include "../game_init.h"
#include "../level_update.h"   /* practice_full_level_reset_to, practice_set_pending_act */
#include "../ingame_menu.h"    /* reset_dialog_render_state */
#include "../hud.h"            /* hud_reset_power_meter */
#include "../../../include/PR/os_cont.h"

#if PRACTICE_ENABLE_MENU
#include "practice_menu.h"
#endif
/* unguarded: needed in EVERY config (diag overlay + core hooks) */
#include "../area.h"
#include "../object_list_processor.h"   /* gNumCalls (collision call counts) */
#include "../../../include/course_table.h"   /* COURSE_NONE (act-select HUD gate) */
#include "../memory.h"
#include "../../audio/external.h"          /* SEQ_PLAYER_SFX (audio unfade) */
#include "../../../include/sounds.h"       /* SOUND_BANK_* (audio unfade) */
extern u8 sHasStartedFadeOut;                              /* audio/external.c */
extern void fade_channel_volume_scale(u8 player, u8 channelIndex, u8 targetScale, u16 fadeDuration);                 /* get_segment_base_addr (render-hook guard) */
#include "../camera.h"                 /* gLakituState (diag lag overlay) */
#include "../../engine/math_util.h"    /* vec3f_* + sins/coss (projection) */
#include "../../../include/sm64.h"
#include "../../../include/dialog_ids.h"     /* DIALOG_033 (Lakitu-skip intro box) */
#if PRACTICE_ENABLE_LEVEL_RESET
#include "level_reset.h"
#include "../../../include/level_table.h"   /* LEVEL_TTC (stage C-hold chord) */
extern struct MarioState *gMarioState;
#endif
#if PRACTICE_ENABLE_INPUT_DISPLAY
#include "input_display.h"
#endif
#if PRACTICE_ENABLE_FRAME_COUNTER
#include "frame_counter.h"
#endif
#if PRACTICE_ENABLE_SPEED_DISPLAY
#include "speed_display.h"
#endif
#if PRACTICE_ENABLE_ANGLE_DISPLAY
#include "angle_display.h"
#endif
#if PRACTICE_ENABLE_SAVESTATES
#include "savestates.h"
#endif
#if PRACTICE_ENABLE_MARIO_COLORS
#include "mario_colors.h"
#endif
#if PRACTICE_ENABLE_MISC_COLORS
#include "misc_colors.h"
#endif
#if PRACTICE_ENABLE_CAP_EMBLEM
#include "cap_emblem.h"
#endif
#if PRACTICE_ENABLE_DUST_DISPLAY
#include "dust_display.h"
#endif
#if PRACTICE_ENABLE_VALUES
#include "values.h"
#endif
#if PRACTICE_ENABLE_HUD_REPOSITION
#include "hud_reposition.h"
#endif
#if PRACTICE_ENABLE_TIMER
#include "timer.h"
#endif
#if PRACTICE_ENABLE_SETTINGS
#include "practice_settings.h"
#endif
#if PRACTICE_ENABLE_GHOSTS
#include "ghost.h"
#include "ghost_online.h"
#if PRACTICE_EMU
#include "ghost_relay.h"
#endif
#endif

/* ---------------------------------------------------------------------------
   Practice globals that vanilla files USE but must not DEFINE: defining
   them in level_update.c / interaction.c shifted the whole retail .data/.bss
   layout (different D-cache + RDRAM-row mapping = lag drift vs vanilla).
   They live here in the practice segment instead; the vanilla files declare
   them extern. Unguarded on purpose — they exist in every build config.
   --------------------------------------------------------------------------- */
s32 gPracticeFastWarp      = 0;   /* init_level: suppress level fade-in */
s32 gPracticeFastAreaWarp  = 0;   /* init_mario_after_warp: instant CHANGE_AREA */
s32 gPracticeFastWarpWhite = 0;   /* 1 = white fade-in (LEVEL reset look) */
s32 gPracticeInstantFullReset = 0; /* 1 = next CHANGE_AREA warp ALSO clears the whole
                                      object pool (instant full L-reset); NOT ghost race */
s32 gPracticeEntryNode     = -1;  /* captured entrance warp node (-1 = none) */
s32 gPracticeEntryArg      = 0;   /* door-warp side arg for that entrance */
s32 gPracticeEntryOther    = 0;   /* 1 = entered via an OTHER (sub-area) warp ->
                                     ghost recording is blocked there (only the
                                     main STAGE-SELECT warps record). Set by the
                                     menu warp actions; persists through L-reset. */
s32 gPracticeStageWarp     = 0;   /* 1 = just entered via a STAGE-SELECT warp ->
                                     ghost record arms even if the L-reset mode is
                                     WARP (a fresh stage entry is a clean run start).
                                     One-shot: cleared once the recording arms. */
s32 gPracticeActPending    = 0;   /* warp_level: apply act after load_area */
s32 gPracticeActNum        = 1;
u8  gPracticeTeleGrace     = 0;   /* interaction.c teleporter re-warp guard */
s32 gPracticeRenderArmed   = 0;   /* game-loop arms the render detour */

/* hot mirrors — variables instead of cross-TU calls: the idle frame must
   not TOUCH the big feature translation units at all (each cold call burned
   ~17-20us in pure I-cache line fills; measured via the M-cell profile). */
extern s32 gPracticeMenuOpenHot;            /* practice_menu.c */
extern s16 sCurrPlayMode;                   /* level_update.c (de-static,) */
extern s32 gSavestatesBusy, gSavestatesHud; /* savestates.c */
extern s16 gSSTrkLevel;                     /* savestates.c */
extern s16 gResetTrkLevel, gResetTrkArea;   /* level_reset.c */
extern s32 gResetTrkNode,  gResetTrkArg;
extern s32 gMarioColorsHot;                 /* mario_colors.c */
extern s32 gMiscColorsHot;                  /* misc_colors.c */
/* relevant savestate buttons (s. savestates_update): START/L/R-dpad pressed,
   U-dpad or all-C held (load trigger superset of both methods) */
#define SS_HOT_PRESSED (START_BUTTON | L_JPAD | R_JPAD)
#define SS_HOT_DOWN    (U_JPAD | U_CBUTTONS | D_CBUTTONS | L_CBUTTONS | R_CBUTTONS)

/* COUNT-register µs profiler — accumulates the practice CPU time per
   frame (global_update + main_update + render); read by the RDP-diag
   overlay. compiled OUT in release (no osGetCount pairs per frame). */
#if PRACTICE_ENABLE_RDP_DIAG
/* EXTREME-OPT: profiler/feature-cell BSS exists only in measurement builds — every
   reader (FCELL/MCELL/PROF_*, perf_chip, the fold loops, render_glue diag) is
   RDP_DIAG-guarded, so in release this reclaims ~128 B of the tight main segment. */
u32 gPracticeProfTicks;
u32 gPracticeProfUsShown;
u32 gPracticeProfTicksG, gPracticeProfTicksM;   /* split G/M scopes */
u32 gPracticeProfUsG,    gPracticeProfUsM;
u32 gFeatTicks[FC_N];   /* Phase-0 per-feature CPU cells (accumulated this frame) */
u32 gFeatUs[FC_N];      /* µs, frozen once per frame for the HUD */
/* M sub-cells — 1=warp+track+heal 2=colors 3=savestates 4=timer 5=values */
u32 gProfM[5], gProfMUs[5];
#endif
#if PRACTICE_ENABLE_RDP_DIAG
#define MCELL(i, expr) { u32 _mc = osGetCount(); { expr; } gProfM[i] += osGetCount() - _mc; }
#else
#define MCELL(i, expr) { expr; }
#endif
#if PRACTICE_ENABLE_RDP_DIAG
#define PROF_BEGIN() u32 _pt0 = osGetCount()
#define PROF_END()   (gPracticeProfTicks += osGetCount() - _pt0)
#define PROF_END_G() (gPracticeProfTicksG += osGetCount() - _pt0, \
                      gPracticeProfTicks  += osGetCount() - _pt0)
#define PROF_END_M() (gPracticeProfTicksM += osGetCount() - _pt0, \
                      gPracticeProfTicks  += osGetCount() - _pt0)
#else
#define PROF_BEGIN() u32 _pt0 = 0   /* stays a DECLARATION (IDO C89!) */
#define PROF_END()   ((void) _pt0)
#define PROF_END_G() ((void) _pt0)
#define PROF_END_M() ((void) _pt0)
#endif



/* ---------------------------------------------------------------------------
   Deferred menu-triggered warps (see practice_main.h for why)
   --------------------------------------------------------------------------- */
#define PWARP_NONE     0
#define PWARP_LEVELSEL 1
#define PWARP_RESET    2

/* 1 = the next menu warp suppresses the star/act selector (OTHER sub-area
   warps); applied via the engine's warp-checkpoint path and auto-cleared. */
s32 gPracticeSkipActSel = 0;
extern s8 sWarpCheckpointActive;   /* level_update.c */

/* practice scenario state (WDW town / Lakitu skip — see practice_main.h) */
s32 gPracticeScenario = PRACTICE_SCENARIO_NONE;
s32 gPracticeLakituArm = 0;
/* CUSTOM warp camera: a 1:1 snapshot captured at Z-time, applied at the reset_camera
   hook (engine_glue, BEFORE the first update_camera) when the warp lands, so the
   captured spot's stateful behind-Mario/radial camera is reproduced exactly — the
   cold-spawn default is wrong and cannot be recomputed, only restored. */
CameraSnapshot gCustomCam;
s32 gCustomCamPending = 0;
s16 gCustomCamLevel = 0;
s16 gCustomCamArea  = 0;
s32 gLakituCamHold = 0;            /* hold the cam at the user's exact values while the box is up */
static s32 sLakituDlgPhase = 0;   /* 0 none, 1 box created, 2 box visible (waiting for skip) */
extern u32 gTimeStopState;        /* object_list_processor.c — freeze Mario INPUT-PROOF */
extern void set_background_music(u16, u16, s16);   /* sound_init.c (castle-music fix) */
/* TIME_STOP_ENABLED (1<<1) | TIME_STOP_MARIO_AND_DOORS (1<<3): skips Mario's update */
#define PRAC_TIME_STOP_MARIO (((u32) 1 << 1) | ((u32) 1 << 3))

static s32 sPendingWarp = PWARP_NONE;
static s16 sHealLevel   = -1;   /* hoisted from main_update (hot gate) */
static s16 sPendingLevel = 0;
static s16 sPendingArea  = 0;
static s16 sPendingNode  = 0;
static s16 sPendingArg   = 0;

/* while the Lakitu-skip textbox is up, PIN the rendered camera to the exact
   values the user captured (CAM INFO). Called from practice_play_mode_normal AFTER
   update_camera, so it overrides the cam every frame (update_camera / FREE_ROAM would
   otherwise drift it around Mario). Released the same frame the box is skipped. */
void practice_lakitu_cam_apply(void) {
    f32 mx;
    if (!gLakituCamHold) return;
    if (gMarioState == NULL) return;
    /* pin the camera DIRECTLY BEHIND Mario — same captured depth/height
       (after_box.st), but centered on Mario's X (yaw 0) instead of the old ~3.24deg
       off-axis pose. Castle Grounds is FREE_ROAM, which every frame snaps the gameplay
       cam to straight-behind-Mario (yawGoal = faceAngle + 180deg). The old pin sat
       3.24deg to the side, so on textbox-close update_default_camera swivelled the cam
       right (the "shake"). Centering the pin means the cam is ALREADY where FREE_ROAM
       wants it -> zero swivel on release ("cam gerade aus"). Mario is frozen here so mx
       is constant every frame. Camera-only fix: Mario's facing / gameplay are untouched. */
    mx = gMarioState->pos[0];
    gLakituState.curPos[0]   = mx; gLakituState.curPos[1]   = 473.44f; gLakituState.curPos[2]   = 4923.05f;
    gLakituState.pos[0]      = mx; gLakituState.pos[1]      = 473.44f; gLakituState.pos[2]      = 4923.05f;
    gLakituState.curFocus[0] = mx; gLakituState.curFocus[1] = 382.81f; gLakituState.curFocus[2] = 4337.50f;
    gLakituState.focus[0]    = mx; gLakituState.focus[1]    = 382.81f; gLakituState.focus[2]    = 4337.50f;
    gLakituState.yaw = 0; gLakituState.nextYaw = 0;
    gLakituState.mode = 16;
}

/* BUG2: fully tear down ALL Lakitu-skip transient state. Safe + idempotent;
   call from any scenario-exit path (the three menu warps). Clears the camera pin
   so practice_lakitu_cam_apply stops force-writing the captured pose at every
   other level (the "cam bugged at every level until ROM reset" glitch), releases
   the held Mario freeze, resets the dialog phase (file-static here, so
   practice_menu.c cannot reach it) and disarms the one-shot textbox. Must run
   while gPracticeScenario is still LAKITU_SKIP, BEFORE the menu clears it — the
   load-time teardown (main_update) is gated on the scenario and would otherwise
   never fire once the menu set it to NONE. */
void practice_lakitu_skip_teardown(void) {
    gLakituCamHold     = 0;
    sLakituDlgPhase    = 0;
    gPracticeLakituArm = 0;
    gTimeStopState    &= ~PRAC_TIME_STOP_MARIO;
}

/* Arm the CUSTOM-warp camera restore: engine_glue's practice_init_mario_after_warp
   applies gCustomCam at the reset_camera hook once the warp lands in this level+area. */
void practice_arm_custom_cam(s16 level, s16 area) {
    gCustomCamPending = 1;
    gCustomCamLevel   = level;
    gCustomCamArea    = area;
}

void practice_request_levelsel_warp(s16 level, s16 area, s16 node, s16 arg) {
#if PRACTICE_ENABLE_GHOSTS
    ghost_record_unblock();   /* a fresh stage warp is a deliberate new start -> recording allowed again */
#endif
    sPendingWarp  = PWARP_LEVELSEL;
    sPendingLevel = level;
    sPendingArea  = area;
    sPendingNode  = node;
    sPendingArg   = arg;
}

void practice_request_level_reset(void) {
    sPendingWarp = PWARP_RESET;
}

void practice_invalidate_heal_level(void) {
    sHealLevel = -1;
}

static void practice_clear_pending_warp(void) {
    sPendingWarp = PWARP_NONE;
}

/* Execute any pending menu warp. Called from practice_main_update, which runs
   inside play_mode_normal AFTER warp_area — the correct point to set sWarpDest. */
static s32 process_pending_warp(void) {
    s32 kind = sPendingWarp;
    if (kind == PWARP_NONE) return 0;
    sPendingWarp = PWARP_NONE;

    if (kind == PWARP_LEVELSEL) {
        gPracticeStageWarp = 1;   /* fresh stage entry -> ghost record may arm (any reset mode) */
        ghost_abort_replay();     /* a level/star-select warp DURING a replay cancels it */
        reset_dialog_render_state();
        /* If we're warping out of the ending / credits sequence, clear the
           credits state. Otherwise gCurrCreditsEntry stays non-NULL and the
           level re-inits with the credits HUD (HUD_DISPLAY_NONE) — coins/stars
           gone, coins don't count, star select missing (level_update.c). */
        gCurrCreditsEntry = NULL;
#if PRACTICE_ENABLE_LEVEL_RESET
        /* Star / level select is a fresh attempt too: refill lives + power and
           hide the meter on the warp-in, exactly like an L-reset. */
        gPracticeResetLivesPending = 1;
#endif
        /* Do NOT preset the act here. The act/star selector menu runs before the
           course loads and sets gCurrActNum to the chosen star; presetting it
           would make warp_level overwrite that choice. With no preset, the
           selector appears for courses and works; non-course levels just enter. */
        practice_full_level_reset_to(sPendingLevel, sPendingArea, sPendingNode, sPendingArg);
        if (gPracticeSkipActSel) {
            /* lvl_set_current_level: an active warp checkpoint returns 0 ->
               the star/act selector is skipped for this load (one-shot). */
            sWarpCheckpointActive = TRUE;
            gPracticeSkipActSel = 0;
            /* with the selector skipped nobody sets the act — act 0
               fails EVERY object act-mask, so stars/objects in the OTHER
               sub-areas (igloo, pyramid, volcano, ...) never spawned. */
            if (gCurrActNum < 1 || gCurrActNum > 6) gCurrActNum = 1;
        }
#if PRACTICE_ENABLE_LEVEL_RESET
        /* Forget the tracked entrance so the tracker re-captures THIS warp's
           node — fixes L-reset spawning at the OLD entrance when warping into
           the same level+area via a different node (e.g. pyramid top/bottom). */
        practice_level_reset_forget();
#endif
    }
#if PRACTICE_ENABLE_LEVEL_RESET
    else if (kind == PWARP_RESET) {
        practice_level_reset();
    }
#endif
    return 1;
}

/* ---------------------------------------------------------------------------
   Update — called every frame from level_update.c
   --------------------------------------------------------------------------- */
void practice_main_update(void) {
    u16 pressed = gPlayer1Controller->buttonPressed;
    PROF_BEGIN();
#if PRACTICE_ENABLE_RDP_DIAG
    /* Phase-0: once per frame, freeze the previous frame's per-feature ticks into µs
       (this update runs before this frame's scene/HUD render, so all cells are complete)
       and reset for the new frame. µs = ticks * 64 / 3000 (COUNT @ 46.875 MHz). */
    {
        s32 _i;
        for (_i = 0; _i < FC_N; _i++) {
            gFeatUs[_i]    = (gFeatTicks[_i] * 64u) / 3000u;
            gFeatTicks[_i] = 0;
        }
    }
#endif
#if PRACTICE_DIAG_KILL
    (void) pressed; { PROF_END_M(); return; }
#endif
#if PRACTICE_ENABLE_DEBUG
    {
        /* Heartbeat: one line per second from the game-loop thread. If these
           stop in the PC log, the game loop hung and the last frame number
           pins down roughly when ("Bild friert ein" diagnosis). */
        static s32 sHbFrame = 0;
        if ((sHbFrame % 30) == 0) {
            sc64_debug_print("[HB] frame=%d\n", sHbFrame);
        }
        sHbFrame++;
    }
#endif

    /* Execute any warp the menu requested last frame, now that warp_area has
       already run this frame. Returning keeps the rest of the update from
       running against a half-torn-down state. */
    if (sPendingWarp != PWARP_NONE) {
        s32 pw;
        MCELL(0, pw = process_pending_warp());
        if (pw) { PROF_END_M(); return; }
    }

#if PRACTICE_ENABLE_MENU
    /* Keep the STAGE tab's "TTC CLOCK" / "WDW WATER" rows in sync with the actual
       live clock speed / water level — however it was changed (painting entry, WDW
       diamond switch, the in-level L+C chord, or the menu). Runs before the menu's
       open-guard return below, so it also updates live while the menu is open. */
    MCELL(0, stage_mirror_live());
#endif

#if PRACTICE_ENABLE_LEVEL_RESET
    /* Track level/area transitions for RESET_MODE_WARP — call only on a
       real change (mirrors updated inside track) */
    if (gCurrLevelNum != gResetTrkLevel || gCurrAreaIndex != gResetTrkArea
        || gPracticeEntryNode != gResetTrkNode || gPracticeEntryArg != gResetTrkArg) {
        MCELL(0, practice_level_reset_track());
    }


    /* Per-(re)load Mario refresh, applied once init_mario has run (action has
       left ACT_UNINITIALIZED) so the values stick:
         - on a reset (L / star-select / level-select) restore the 1-up lives;
         - on ANY new-level load fill power to full so the previous attempt's
           damaged power meter never carries into the new attempt.
       Act number is handled inside warp_level in level_update.c, which patches
       gCurrActNum between load_area and init_mario_after_warp. */
    if ((gPracticeResetLivesPending || gCurrLevelNum != sHealLevel)
        && gMarioState && gMarioState->action != ACT_UNINITIALIZED) {
        s32 fillPower = 0;

        if (gPracticeResetLivesPending) {
            gMarioState->numLives = 4;
            gPracticeResetLivesPending = 0;
            fillPower = 1;
        }
        if (gCurrLevelNum != sHealLevel) {
            sHealLevel = gCurrLevelNum;
            gPracticeBlockPiranhaMusic = 0;
            fillPower = 1;
            /* Practice ROM warps directly into a level (menu warp / savefile
               preset) without ever entering the castle, so gNeverEnteredCastle
               stays TRUE (it's only cleared at game-start when the save file
               exists, level_update.c). That makes the vanilla "first star ever"
               branch in act_reading_automatic_dialog fire CASTLE music after an
               in-level star textbox (mario_actions_cutscene.c ~L486). Clear it
               on every level load so star-milestone dialogs keep the level music. */
#if PRACTICE_ENABLE_MENU
            /* Lakitu Skip: keep gNeverEnteredCastle TRUE while the scenario
               runs in Castle Grounds, so the intro Lakitu re-spawns on every load
               (incl. L-reset) and waits on the bridge. Leaving the grounds (into
               the castle, or a menu warp elsewhere that cleared the scenario) ends
               it: put the player's real save file back and clear the flag. */
            if (gPracticeScenario == PRACTICE_SCENARIO_LAKITU_SKIP
                && gCurrLevelNum == LEVEL_CASTLE_GROUNDS) {
                gNeverEnteredCastle = TRUE;
            } else {
                if (gPracticeScenario == PRACTICE_SCENARIO_LAKITU_SKIP) {
                    savefile_lakitu_restore();
                    gTimeStopState &= ~PRAC_TIME_STOP_MARIO;   /* clear any held freeze */
                    gLakituCamHold    = 0;
                    sLakituDlgPhase   = 0;
                    gPracticeScenario = PRACTICE_SCENARIO_NONE;
                    /* The blank save kept gNeverEnteredCastle TRUE, which suppresses the
                       castle's music on first entry — so when we walk through the door
                       INTO the castle, start it ourselves (vanilla plays it on the
                       intro-dialog end, which we skipped). */
                    if (gCurrLevelNum == LEVEL_CASTLE && gCurrentArea != NULL) {
                        set_background_music(gCurrentArea->musicParam, gCurrentArea->musicParam2, 0);
                    }
                }
                gNeverEnteredCastle = FALSE;
            }
#else
            gNeverEnteredCastle = FALSE;
#endif
#if PRACTICE_ENABLE_MENU
            /* 15 HMC OUT: the temporary 15-star save + MIPS 15 persist while the
               scenario is armed (incl. L-reset back to the HMC door, and walking
               through the door INTO HMC). Selecting any other menu warp clears the
               scenario -> restore the real save + MIPS on the next load. (Restore
               is idempotent.) */
            if (gPracticeScenario != PRACTICE_SCENARIO_15HMC) {
                savefile_15hmc_restore();
            }
#endif
            /* Re-force the STAGE save-flag overrides for the freshly loaded level
               so they persist across leaving / re-entering and survive the game
               re-setting a flag (e.g. pressing a switch palace in-game). RAM-only
               (no EEPROM write) — the menu toggle already persisted. Always run:
               CAP SWITCH (incl. OFF) enforces a fixed cap-block state every entry. */
            stage_reapply();
        }
        if (fillPower) {
            gMarioState->health = 0x880;   /* 8 wedges = full health */
            gHudDisplay.wedges  = 8;        /* same frame: no stale damaged meter */
            hud_reset_power_meter();        /* keep the power meter off-screen */
        }
#if PRACTICE_ENABLE_TIMER
        timer_start();
#endif
    }

#if PRACTICE_ENABLE_MENU
    /* Lakitu Skip: once Mario has finished (re)spawning into Castle Grounds
       (i.e. landed after the pipe-emerge), show the standard intro textbox
       DIALOG_033 ("Ciao! You've reached Princess Toadstool's castle via a warp
       pipe...") so the start can be practiced. One-shot via gPracticeLakituArm
       (armed by the OTHER warp + every L-reset), so it re-shows on reset but does
       not loop. The blank save keeps the intro Lakitu on the bridge + moat filled. */
    /* LAKITU SKIP — spawn STANDING at the captured post-cutscene spot, show
       the intro textbox (DIALOG_033) and PIN the camera to the exact captured
       values (practice_lakitu_cam_apply) while it's up. The engine's own intro
       cutscene can't be triggered through a practice warp, so this faithfully
       reproduces the "Mario standing with the textbox" frame the user captured.
       One-shot via gPracticeLakituArm (armed by the OTHER warp + every L-reset). */
    if (gPracticeScenario == PRACTICE_SCENARIO_LAKITU_SKIP
        && gCurrentArea != NULL && gCurrLevelNum == LEVEL_CASTLE_GROUNDS
        && gMarioState != NULL) {
        if (gPracticeLakituArm && gMarioState->action == ACT_IDLE) {
            create_dialog_box(DIALOG_033);
            gTimeStopState |= PRAC_TIME_STOP_MARIO;   /* freeze Mario, box-proof */
            gLakituCamHold  = 1;                       /* pin the captured camera */
            gPracticeLakituArm = 0;
            sLakituDlgPhase    = 1;
        } else if (sLakituDlgPhase == 1) {
            if (get_dialog_id() >= 0) sLakituDlgPhase = 2;   /* box is up */
        } else if (sLakituDlgPhase == 2 && get_dialog_id() < 0) {
            gTimeStopState &= ~PRAC_TIME_STOP_MARIO;   /* skipped -> release */
            gLakituCamHold  = 0;
            sLakituDlgPhase = 0;
            practice_lakitu_release_cam();
        }
    }
#endif

    /* L button: always works regardless of Mario's action or transition state.
       Guard is only gCurrentArea == NULL (no area loaded at all). */
    if ((pressed & L_TRIG) && !gPracticeMenuOpenHot && gLResetEnabled) {
        /* TTC clock C-hold chord: hold a C button while pressing L to set + apply
           the TTC Clock stage option, then reset so the clock re-spawns with it.
           C-Up=Stop, C-Right=Slow, C-Down=Random, C-Left=Fast. */
        u16 cd = gPlayer1Controller->buttonDown;
        if (gCurrLevelNum == LEVEL_TTC
            && (cd & (U_CBUTTONS | R_CBUTTONS | D_CBUTTONS | L_CBUTTONS))) {
            if      (cd & U_CBUTTONS) gStageTtc = STAGE_TTC_STOP;
            else if (cd & R_CBUTTONS) gStageTtc = STAGE_TTC_SLOW;
            else if (cd & D_CBUTTONS) gStageTtc = STAGE_TTC_RANDOM;
            else if (cd & L_CBUTTONS) gStageTtc = STAGE_TTC_FAST;
            stage_apply();
        }
        /* WDW water C-hold chord: C-Up=High, C-Down=Low, C-Left/Right=Mid. The
           water level is a geo hook read on area load, so just set the global —
           the reset reload below applies it (no save flag / persist needed). */
        if (gCurrLevelNum == LEVEL_WDW
            && (cd & (U_CBUTTONS | R_CBUTTONS | D_CBUTTONS | L_CBUTTONS))) {
            if      (cd & U_CBUTTONS) gStageWdw = STAGE_WDW_HIGH;
            else if (cd & D_CBUTTONS) gStageWdw = STAGE_WDW_LOW;
            else                      gStageWdw = STAGE_WDW_MID;
        }
#if PRACTICE_ENABLE_GHOSTS
        ghost_record_unblock();   /* a MANUAL L-reset clears the post-replay-abort record block */
        {
            /* Bug#3: if a ghost popup (RACE RESULT / SAVE GHOST? / REPLAY? / CANNOT
               RECORD) is up when L is pressed, the player is dismissing it to LEAVE —
               not to re-race. The race puppet stays attached (sPup.active stays 1 through
               the whole result/save/dance window), so without this the L-reset would hit
               the restart-in-place path in practice_level_reset and re-arm a race on
               leaked save-flow state (sSaveIsRace / sRacePostSave / sRaceSaveReady),
               desyncing the next race + any replay started after it. Tear the race down
               cleanly FIRST (clears all those flags) so the reset below takes the normal
               path instead of restarting the race. */
            s32 promptWasUp = ghost_prompt_active();
            ghost_cancel_prompts();   /* Bug#1: instantly drop a pending WIN/LOSE result popup */
            if (promptWasUp) ghost_on_level_reset();
        }
#endif
        practice_level_reset();
        { PROF_END_M(); return; }
    }
#endif

    /* Mario colors apply every frame so live preview works in menu */
#if PRACTICE_ENABLE_MARIO_COLORS
    /* live preview needs every-frame only while the menu is open */
    if (gPracticeMenuOpenHot || gMarioColorsHot) MCELL(1, mario_colors_apply());
#endif
    /* Star/coin colors: cheap per-frame patches + star-texture re-tint after
       a level DMA reload (detected inside; no-op when everything is NORMAL) */
#if PRACTICE_ENABLE_MISC_COLORS
    if (gPracticeMenuOpenHot || gMiscColorsHot) MCELL(1, misc_colors_update());
#endif
#if PRACTICE_ENABLE_CAP_EMBLEM
    /* Cap emblem letter: idle-clean via the hot mirror (OFF -> one restore, then 0) */
    if (gPracticeMenuOpenHot || gCapEmblemHot) MCELL(1, cap_emblem_update());
#endif

    /* Menu open + navigation is handled by practice_global_update, which runs
       in EVERY game state (title, file select, cutscenes, transitions), not just
       play_mode_normal. Here we only freeze the in-game feature updates while it
       is open. */
#if PRACTICE_ENABLE_MENU
    if (gPracticeMenuOpenHot) {
        { PROF_END_M(); return; }
    }
#endif

#if PRACTICE_ENABLE_SAVESTATES
    /* only with pending timers/valid states or a relevant button */
    if (gSavestatesBusy
        || gCurrLevelNum != gSSTrkLevel      /* inline auto-clear check */
        || (pressed & SS_HOT_PRESSED)
        || (gPlayer1Controller->buttonDown & SS_HOT_DOWN)) {
        MCELL(2, savestates_update());
    }
#endif
    /* Lag tracking moved to frame_counter_vblank (called every VI from handle_vblank)
       so brief lag spikes between frames aren't missed. */
#if PRACTICE_ENABLE_SPEED_DISPLAY
    speed_display_update();
#endif
#if PRACTICE_ENABLE_ANGLE_DISPLAY
    angle_display_update();
#endif
#if PRACTICE_ENABLE_DUST_DISPLAY
    dust_display_update();
#endif
#if PRACTICE_ENABLE_TIMER
    MCELL(3, timer_update());
#endif
#if PRACTICE_ENABLE_VALUES
    /* LAG (vblank-counted) and CUSTOM (read at render) need no update */
    if (gValAngleOn | gValFSpeedOn | gValVSpeedOn | gValDustOn) {   /* EXTREME-OPT: gValWkOn dropped — values_update touches nothing the WK popup uses (it is set by values_wk_hit, drawn+decremented in values_render) */
        MCELL(4, values_update());
    }
#endif
#if PRACTICE_ENABLE_GHOSTS
    /* Ghost record/replay/race tick. Single load + early return while off/idle
       (state machine skeleton in M0; capture wired in M1). */
    ghost_update();
#endif
    PROF_END_M();
}

/* ---------------------------------------------------------------------------
   Global update — called every frame from level_script_execute, in EVERY
   game state (title screen, file select, cutscenes, level transitions, normal
   gameplay). This is what lets the practice menu open and be navigated from
   anywhere, not just play_mode_normal.
   --------------------------------------------------------------------------- */
/* (ISV-breadcrumb diagnosis REMOVED — raw PI writes into the SC64 ISV
   window from the boot path are the prime suspect for the real-hardware-only
   hang; emulators silently swallow cart-domain writes. Never put PI traffic
   into the boot/frame path without an active debug session.) */

#if PRACTICE_ENABLE_RDP_DIAG
extern void practice_rdp_diag_tick(void);   /* render_glue.c */
#endif

/* The ROM menu (DPAD-Down) opens INSTANTLY from the first frame the level is
   actually loaded (gCurrentArea valid) — anywhere in the level, including the
   entry fade, spawn cutscene and star-grab. The only blocks are the states that
   aren't a loaded level: the mid-warp load gap (no area) and the star-select
   screen. */
static s32 practice_can_open_menu(void) {
    extern const BehaviorScript bhvActSelector[];
    extern s32 count_objects_with_behavior(const BehaviorScript *behavior);
    if (gCurrentArea == NULL) return 0;            /* mid-load (no area yet) */
    if (count_objects_with_behavior(bhvActSelector) > 0) return 0;  /* star select */
    return 1;
}

void practice_global_update(void) {
    PROF_BEGIN();
#if PRACTICE_ENABLE_MENU
    u16 pressed;
    s32 wasOpen;
#endif
#if PRACTICE_ENABLE_RDP_DIAG
    practice_rdp_diag_tick();   /* once per game-loop iteration */
#endif
    /* arm the render hook for THIS game-loop iteration (see practice_render_hook) */
    gPracticeRenderArmed = 1;
    /* profile note: early returns above skip PROF_END — acceptable for a
       temporary diagnostic (idle frames are the interesting ones anyway). */
#if PRACTICE_DIAG_KILL
    { PROF_END_G(); return; }
#endif

    /* M4 one-shot (was a game_init.c source hook): apply the practice save
       defaults right after the first global tick — save_file_load_all has
       run by then (thread5 init precedes the first frame), and nothing reads
       the save before the file select. (BISECT-B over: the boot killers were
       the linker jump tables + detour generality — re-enabled in batch 3.) */
    {
        static s32 sSaveDefaultsDone = 0;
        if (!sSaveDefaultsDone) {
            sSaveDefaultsDone = 1;
            savefile_init_defaults();
        }
    }

#if PRACTICE_ENABLE_SETTINGS
    /* one-shot: restore the persisted settings once the SI queue is alive */
    settings_boot_tick();
#endif

#if PRACTICE_EMU && PRACTICE_ENABLE_GHOSTS
    /* EMU build: progress any async mailbox request every frame (the DLL services
       it between frames), and apply settings once the boot SETLOAD lands. */
    ghost_mbx_tick();
    /* Online relay + anti-cheat liveness: track the DLL's nonce (savestate lock)
       and keep the online-relay rings alive. Self-inits the GhostRelay struct. */
    ghost_relay_tick();
#if PRACTICE_ENABLE_SETTINGS
    settings_emu_tick();
#endif
#endif

#if PRACTICE_ENABLE_GHOSTS
    /* Online-mode heartbeat: PING/PONG to the bridge daemon over SC64 USB so the
       menu can show link state. Runs every frame (even with the menu open); a
       no-op unless ONLINE is toggled on. */
    ghost_online_tick();
#endif

#if PRACTICE_ENABLE_TIMER
    /* SECTION timer ticks here (all states) so it runs through warps/area-loads
       where the gameplay update is skipped. No-op unless SECTION is on. */
    timer_global_update();
#endif
#if PRACTICE_ENABLE_FRAME_COUNTER
    /* Lag accumulation, once per game loop (Usamune's "loop end" sample). The VI
       handler stays empty so it adds no per-VI overhead (which itself lagged). */
    frame_counter_update();
#endif


#if PRACTICE_ENABLE_MENU
    /* Drop a warp request that wasn't consumed by practice_main_update last
       frame (i.e. it was requested from a non-gameplay state like the file
       select, where play_mode_normal never ran). Otherwise it would fire
       belatedly once real gameplay starts. In gameplay the request is set and
       consumed within the same frame, so this is a no-op there. */
    sPendingWarp = PWARP_NONE;   /* inlined (same-file static) */

    pressed = gPlayer1Controller->buttonPressed;
    wasOpen = gPracticeMenuOpenHot;

    /* DPAD-Down opens the menu from any state (but not while the SAVE GHOST?
       popup owns the input — it handles its own A/B/left-right). */
    if ((pressed & D_JPAD) && !wasOpen
        && practice_can_open_menu()   /* gameplay only: no star-select/warp/cutscene */
#if PRACTICE_ENABLE_GHOSTS
        && !ghost_prompt_active()
#endif
        ) {
        practice_menu_open();
        wasOpen = 1;
#if PRACTICE_ENABLE_GHOSTS
        ghost_abort_record();   /* opening the menu mid-record cancels the recording */
#endif
    }

    if (gPracticeMenuOpenHot) {
        practice_menu_update();
    }
#if PRACTICE_ENABLE_GHOSTS
    /* Post-run save flow (grace countdown + autosave / SAVE GHOST? prompt). Not
       while the menu is open — it would tick under the menu. */
    if (!gPracticeMenuOpenHot) ghost_save_flow_tick();
#endif

#if PRACTICE_ENABLE_MARIO_COLORS || PRACTICE_ENABLE_MISC_COLORS || PRACTICE_ENABLE_CAP_EMBLEM
    /* live color preview. While the menu is open in a level, re-apply the
       Mario + coin/star colors and cap emblem every frame so a customization
       change shows up immediately. play_mode_normal already drives these during
       gameplay, but not in every menu-open state (cutscene / transition /
       vanilla-pause), and this runs in the SAME frame as the menu edit above — so
       the preview never lags. Guarded on gCurrentArea so the segment patches only
       run in a level. */
    if (gPracticeMenuOpenHot && gCurrentArea != NULL) {
#if PRACTICE_ENABLE_MARIO_COLORS
        mario_colors_apply();
#endif
#if PRACTICE_ENABLE_MISC_COLORS
        misc_colors_update();
#endif
#if PRACTICE_ENABLE_CAP_EMBLEM
        cap_emblem_update();
#endif
    }
#endif

#if PRACTICE_ENABLE_GHOSTS
    /* START-pause (PLAY_MODE_PAUSED == 2): the gameplay update is skipped, so drive
       the ghost from here to record/replay pause-buffering inputs. Runs before
       play_mode_paused reads the controller (global update = level-script entry
       detour), so an injected pause input takes effect. Not while the practice
       menu is up (that path is frozen / a replay there was already aborted).
       NB: NOT modes 3/4 (CHANGE_AREA/CHANGE_LEVEL) in general — Mario is NOT updated
       during a warp/fade transition (play_mode_change_* skip area_update_objects), so
       driving the ghost there only adds stream frames of variable length (level-load
       timing) that desync the spawn animation right after the warp. */
    if (sCurrPlayMode == 2 && !gPracticeMenuOpenHot) {
        ghost_pause_tick();
    }
    /* NB: no ghost tick in modes 3/4 (warp/area transitions). Recording now requires
       STAGE TXT = NONE, so no entry/intro textbox spawns during a ghost run -> the
       transition-frame handling that this needed is unnecessary, and we avoid the
       mode-3/4 inject that desynced the instant warp. */
#endif

#if PRACTICE_ENABLE_SAVESTATES
    /* While a warp/fade transition runs (painting jump, pipe, ...), play mode
       is CHANGE_LEVEL/AREA and practice_main_update is never reached — drive
       the savestate input from here so a state can be loaded MID-ANIMATION
       (the load cancels the pending warp). Guarded so it never double-runs. */
    /* ONLY the warp-transition modes (3 = CHANGE_AREA, 4 = CHANGE_LEVEL).
       NOT vanilla-pause / frame-advance — START there must not write a
       savestate, and normal play is already driven by practice_main_update.
       play mode read as a VARIABLE (de-static'd level_update global). */
    {
        s32 pm = sCurrPlayMode;
        if (!gPracticeMenuOpenHot && (pm == 3 || pm == 4)) {
            if (gSavestatesBusy
                || (gPlayer1Controller->buttonPressed & SS_HOT_PRESSED)
                || (gPlayer1Controller->buttonDown & SS_HOT_DOWN)) {
                savestates_update();
            }
#if PRACTICE_ENABLE_LEVEL_RESET
            /* L-reset works mid-transition too (CHANGE_LEVEL/AREA fade —
               painting load, pipe, sub-area switch): practice_level_reset
               aborts the in-flight warp itself (practice_cancel_pending_warp)
               and its guards no-op in the truly unsafe teardown windows. Same
               trick as the savestate mid-animation load above. */
            if ((gPlayer1Controller->buttonPressed & L_TRIG) && gLResetEnabled) {
                practice_level_reset();
            }
#endif
        }
    }
#endif

    /* While the menu is up, swallow this frame's input so the underlying game
       (file select cursor, gameplay, cutscene) does not also react to the same
       button presses we just used for menu navigation. Menu input was already
       read above; gameplay is additionally frozen via practice_is_paused.

       IMPORTANT: do NOT clear buttonDown. read_controller_inputs derives
       buttonPressed as (button & (button ^ buttonDown)) using the *previous*
       frame's buttonDown; zeroing it makes every held button register as a
       fresh press next frame -> runaway menu scrolling. Clearing buttonPressed
       and the stick is enough to neutralize the underlying menus. */
    if (wasOpen) {
        gPlayer1Controller->buttonPressed = 0;
        gPlayer1Controller->stickX        = 0;
        gPlayer1Controller->stickY        = 0;
        gPlayer1Controller->stickMag      = 0.0f;
    }
#endif
    PROF_END_G();
}

#if PRACTICE_ENABLE_RDP_DIAG
/* PERF-HUD: draw "LBL nn" at (x,y); white normally, RED when `over` (chip near the
   frame budget). Restores the user's HUD colour after. */
static void perf_chip(s32 x, s32 y, const char *lbl, u32 pct, s32 over) {
    s32 r = gHudColR, g = gHudColG, b = gHudColB;
    if (over) { gHudColR = 0xFF; gHudColG = 0x30; gHudColB = 0x30; }
    else      { gHudColR = 0xFF; gHudColG = 0xFF; gHudColB = 0xFF; }
    pgfx_str(x, y, lbl);
    pgfx_int(x + pgfx_strw(lbl) + 6, y, (s32) pct);  /* number right after the label (any font width) */
    gHudColR = r; gHudColG = g; gHudColB = b;
}
#endif

/* ---------------------------------------------------------------------------
   Render — called every frame from level_script.c
   --------------------------------------------------------------------------- */
/* TRUE while the practice HUD must stay hidden:
   - the act/star-select screen is up — detected by the live bhvActSelector
     object (gCurrActNum is unreliable there; the picked act lives in a static
     inside star_select.c), AND
   - any warp/entry FADE (gWarpTransition.isActive) — so the HUD does not pop up
     during the load fade. It only appears once the fade is fully done, i.e. the
     first gameplay frame with the level music playing (also for SLEVEL). */
extern const BehaviorScript bhvActSelector[];
extern s32 count_objects_with_behavior(const BehaviorScript *behavior);
extern u32 gGlobalTimer;
static s32 practice_hud_hidden(void) {
    static s32 sFadeElapsed   = 0;   /* frames the current entry fade has run */
    static u32 sFadePrevTimer = 0;
    /* EXTREME-OPT: memoize the act-selector object-list walk per global tick (render can
       run twice a tick; the object set is invariant within a tick -> byte-identical). */
    static u32 sActSelTimer   = 0xFFFFFFFFu;
    static s32 sActSelCount    = 0;
    if (gGlobalTimer != sActSelTimer) {
        sActSelTimer = gGlobalTimer;
        sActSelCount = count_objects_with_behavior(bhvActSelector);
    }
    if (sActSelCount > 0) {   /* star-select screen */
        sFadeElapsed = 0;
        return 1;
    }
    if (gWarpTransition.isActive) {
        /* count one frame per global tick (render may run twice a frame) */
        if (gGlobalTimer != sFadePrevTimer) {
            sFadePrevTimer = gGlobalTimer;
            sFadeElapsed++;
        }
        /* reveal the HUD ~10 frames before the fade fully ends (early start) */
        return ((s32) gWarpTransition.time - sFadeElapsed) > 10;
    }
    sFadeElapsed = 0;
    return 0;
}

static void practice_render_elements(void) {
    s32 br_y;

    if (practice_hud_hidden()) return;   /* no HUD in star select / during fades */

    br_y = 8;

    pgfx_apply_hud_style();   /* in-game HUD uses the HUD-only font */
    pgfx_begin();

    /* ICON-SHEET ELEMENT FIRST — the input display is the only icon-
       sheet user; everything after it is font-sheet text. Icons-then-text =
       exactly ONE icon-sheet load + ONE font-sheet load per frame. The old
       text→icons order reloaded the font sheet for late text rows (TMEM
       ping-pong, 5-6 reloads/frame worst case). */
#if PRACTICE_ENABLE_INPUT_DISPLAY
    FCELL(FC_INPUT, input_display_render());
#endif

#if PRACTICE_ENABLE_TIMER
    FCELL(FC_TIMER, timer_render());
#endif

#if PRACTICE_ENABLE_SAVESTATES
    FCELL(FC_SAVES, savestates_render(&br_y));
#endif
#if PRACTICE_ENABLE_VALUES
    FCELL(FC_VALUES, values_render(&br_y));   /* angle/fspeed/vspeed/lag/dust/custom stack + WK popup */
#endif
#if PRACTICE_ENABLE_SPEED_DISPLAY
    speed_display_render(&br_y);
#endif
#if PRACTICE_ENABLE_ANGLE_DISPLAY
    angle_display_render(&br_y);
#endif
#if PRACTICE_ENABLE_DUST_DISPLAY
    dust_display_render(&br_y);
#endif
#if PRACTICE_ENABLE_GHOSTS
    FCELL(FC_GHUD, ghost_render(&br_y));   /* ghost HUD readout (NOT the ghost Mario model) */
    /* ONLINE status line is drawn ONLY with the menu open (see practice_main_render's
       menu branch) — not during gameplay. */
#endif

#if PRACTICE_ENABLE_RDP_DIAG
    /* PERF-HUD — per-CHIP utilisation as % of one 2-VI (30 fps) frame budget.
       CPU/RSP/RDP from the vanilla profiler (/15625, COUNT 46.875 MHz); PIPE/TMEM
       from the RDP DPC busy counters (/20833, RCP 62.5 MHz). A chip turns RED when
       it nears the budget. Lag math: the CPU and the graphics pipe run in PARALLEL,
       so a lag frame comes when CPU alone OR (RSP+RDP) crosses ~100%. The bottom
       LAG line is FROZEN at the last real lag frame (VI > 2) -> shows exactly which
       chip was maxed when it actually dropped a frame. */
    {
        extern u32 gDiagVi, gDiagCpu;
        /* Per-feature CPU µs/frame. VI = lag (2=30fps). PRAC = total practice CPU
           (read with all HUD off = the baseline logic cost). The others = each draw's
           own render cost (toggle one off and watch its line drop). SCENE = the whole
           scene geo render INCL. the ghost Mario — toggle the ghost to read its delta. */
        /* collision CALL count this frame (gNumCalls accumulates -> per-frame delta).
           A load proxy: tells whether OBJ's cost is collision-driven vs behaviours.
           (True collision µs would need a detour hook — can't edit vanilla code, it
           shifts the ROM layout / breaks the BPS patch.) */
        static u32 sPrevColl = 0;
        u32 collNow   = (u32)(gNumCalls.floor + gNumCalls.ceil + gNumCalls.wall);
        u32 collCalls = collNow - sPrevColl;
        sPrevColl = collNow;
        perf_chip(8, 230, "VI",    gDiagVi,           gDiagVi > 2);
        /* engine breakdown (the optimisation targets) */
        perf_chip(8, 220, "OBJ",   gFeatUs[FC_OBJ],   0);   /* behaviours+Mario+collision µs */
        perf_chip(8, 212, "COLLN", collCalls,         0);   /* collision CALLS/frame (proxy) */
        perf_chip(8, 204, "SCENE", gFeatUs[FC_SCENE], 0);   /* geo render (+ghost Mario) µs */
        /* practice overlay */
        perf_chip(8, 194, "PRAC",  gDiagCpu,          0);
        perf_chip(8, 186, "INPUT", gFeatUs[FC_INPUT], 0);
        perf_chip(8, 178, "TIMER", gFeatUs[FC_TIMER], 0);
        perf_chip(8, 170, "VALUE", gFeatUs[FC_VALUES],0);
        perf_chip(8, 162, "GHUD",  gFeatUs[FC_GHUD],  0);
    }
#endif

    pgfx_end();
}

#if PRACTICE_HUD_INPASS
static s32 practice_hud_idle(void);   /* defined below */
/* called from the END of the vanilla HUD pass (practice_render_hud) — runs
   while the HUD's ortho + scissor are still set up, so pgfx skips its own frame
   setup (see pgfx_open_frame INPASS branch). render_hud only draws with a live
   HUD (flags != NONE), so the boot/intro-frame RDP-wedge class can't occur here;
   the menu keeps rendering on the overlay hook. */
void practice_render_hud_inpass(void) {
    if (practice_hud_idle()) return;
    practice_render_elements();
}
#endif

#if PRACTICE_DIAG_KILL
/* --------------------------------------------------------------------------- DIAGNOSIS OVERLAY — the only living practice code in a KILL build:
   a lag-frame counter (VI fields beyond 2 per rendered frame, shown in full
   FRAMES) drawn right above Mario's head via a CPU-side world->screen
   projection, so lag can be judged while watching Mario. Resets on every
   level/area entry; stalls >6 frames (loads) only rebaseline, don't count.
   --------------------------------------------------------------------------- */
extern u32 gNumVblanks;
extern struct CameraFOVStatus sFOVState;   /* live FOV (zoom changes it) */
/* explicit externs: in the all-off reference config the transitive headers
   that normally declare these are compiled out */
extern s16 gCurrLevelNum;
extern s16 gCurrAreaIndex;
extern struct Area *gCurrentArea;
extern struct LakituState gLakituState;
extern struct WarpTransition gWarpTransition;

static u32 sDiagPrevVbl;
static u32 sDiagLagVbl;
static s32 sDiagFlash;
static s16 sDiagLevel = -1;
static s16 sDiagArea  = -1;

#define V3DOT(a, b) ((a)[0]*(b)[0] + (a)[1]*(b)[1] + (a)[2]*(b)[2])

static void practice_diag_lag_render(void) {
    u32 vbl, dv;
    Vec3f d, fwd, rightv, upv;
    f32 zf, cot;
    s16 halfA;
    s32 px, py;

    /* --- lag accounting (per rendered frame) --- */
    if (gCurrLevelNum != sDiagLevel || gCurrAreaIndex != sDiagArea) {
        sDiagLevel   = gCurrLevelNum;
        sDiagArea    = gCurrAreaIndex;
        sDiagLagVbl  = 0;
        sDiagPrevVbl = gNumVblanks;
        return;
    }
    vbl = gNumVblanks;
    dv  = vbl - sDiagPrevVbl;
    sDiagPrevVbl = vbl;

    /* ONLY pure gameplay counts: doors/warps/star-transitions briefly pause
       rendering, which looks like lag to a naive VI counter (false +1s!).
       Vanilla comparisons are only valid in play mode NORMAL with no warp
       transition running. */
    if (practice_get_play_mode() != 0 || gWarpTransition.isActive) {
        return;                                /* rebaselined above, no count */
    }

    if (dv > 2 && dv <= 12) {
        sDiagLagVbl += dv - 2;                 /* gameplay lag fields */
        sDiagFlash = 60;                       /* show the moment it ticks up */
    }
    /* dv > 12 = load/transition stall -> rebaseline only */

    if (gMarioState == NULL || gCurrentArea == NULL || gMarioState->marioObj == NULL) return;

    /* BLINK MODE: the counter COUNTS every frame but DRAWS only ~1/4 of the
       time (plus a 2 s hold whenever it just increased). The drawing itself
       costs RDP/CPU time each frame — by blinking, the instrument's own cost
       can no longer tip borderline frames during the silent windows. If the
       sporadic +1s vanish in blink mode, the remaining lag delta WAS the
       drawing cost itself (-> invest in the cheap render pipeline). */
    if (sDiagFlash > 0) {
        sDiagFlash--;
    } else if (((vbl >> 4) & 3) != 0) {
        return;                                /* silent window: draw nothing */
    }

    /* --- project a point ~210 units above Mario's head to the screen --- */
    d[0] = gMarioState->pos[0] - gLakituState.pos[0];
    d[1] = gMarioState->pos[1] + 210.f - gLakituState.pos[1];
    d[2] = gMarioState->pos[2] - gLakituState.pos[2];

    fwd[0] = gLakituState.focus[0] - gLakituState.pos[0];
    fwd[1] = gLakituState.focus[1] - gLakituState.pos[1];
    fwd[2] = gLakituState.focus[2] - gLakituState.pos[2];
    vec3f_normalize(fwd);
    upv[0] = 0.f; upv[1] = 1.f; upv[2] = 0.f;
    vec3f_cross(rightv, fwd, upv);
    vec3f_normalize(rightv);
    vec3f_cross(upv, rightv, fwd);

    zf = V3DOT(d, fwd);
    if (zf < 50.f) return;   /* behind or on top of the camera */

    halfA = (s16)(sFOVState.fov * 0.5f * 182.044f);
    cot   = coss(halfA) / sins(halfA);

    px = 160 + (s32)(120.f * cot * V3DOT(d, rightv) / zf);
    py = 120 - (s32)(120.f * cot * V3DOT(d, upv)    / zf);   /* top-down px */
    if (px < 16)  px = 16;
    if (px > 290) px = 290;
    if (py < 8)   py = 8;
    if (py > 220) py = 220;

    pgfx_begin();
    pgfx_str(px - 16, 232 - py, "L:");
    pgfx_int(px,      232 - py, (s32)(sDiagLagVbl / 2));   /* full lag frames */
    pgfx_end();
}
#endif

/* 1 = nothing practice-side will draw this frame. Skips the whole render
   stack (pgfx_begin/end + every per-element early-out ≈ several KB of code) —
   the disabled-everything frame then touches almost no practice I-cache. */
static s32 practice_hud_idle(void) {
#if PRACTICE_ENABLE_RDP_DIAG
    return 0;   /* Perf-HUD measurement build: never idle, so the overlay always draws */
#endif
#if PRACTICE_ENABLE_HUD_REPOSITION
    if (gHudReposActive) return 0;   /* editor open: keep the render path live so every element previews */
#endif
#if PRACTICE_ENABLE_TIMER
    /* IDLE: only wake the render path when the timer actually DRAWS this
       frame. XCAM/GRAB/GRABX hide the line until the grab, so the timer counts
       (timer_update) without keeping the HUD un-idle every frame. */
    if (timer_is_showing()) return 0;
#endif
#if PRACTICE_ENABLE_INPUT_DISPLAY
    if (gInputDisplayEnabled || gStickValuesOn) return 0;
#endif
#if PRACTICE_ENABLE_FRAME_COUNTER
    if (gFrameCounterEnabled) return 0;
#endif
#if PRACTICE_ENABLE_VALUES
    /* inline ORs — values_any_on was a cold cross-TU call. IDLE FIX: the three BINDABLE values (FSpeed/VSpeed/Lag) only draw via
       pgfx when bound to SCREEN. When bound to LIVES/STARS they render through
       the vanilla HUD pass (values_hud_override) and draw NOTHING via pgfx — so
       they must NOT wake the pgfx render path (that was a full per-frame render-
       stack activation for nothing, e.g. the lag→lives counter's hidden cost). */
    if (gValAngleOn | gValDustOn | gValCustomOn | gValWkOn | gValPosOn) return 0;
    if (gValFSpeedOn && gValFSpeedBind == VAL_BIND_SCREEN) return 0;
    if (gValVSpeedOn && gValVSpeedBind == VAL_BIND_SCREEN) return 0;
    if (gValLagOn    && gValLagBind    == VAL_BIND_SCREEN) return 0;
#endif
#if PRACTICE_ENABLE_SAVESTATES
    if (gSavestatesHud > 0) return 0;
#endif
#if PRACTICE_ENABLE_GHOSTS
    if (ghost_hud_active()) return 0;   /* M1 record-stats overlay */
    /* A ghost prompt (CANNOT RECORD / SAVE? / REPLAY?) freezes the game and MUST
       render its text. Without this the overlay hook took the idle fast-exit when
       the timer is hidden (XCAM/GRAB during a run = exactly the record case) and
       no record stats were up, so the CANNOT RECORD popup froze the game with no
       text on screen. (SAVE?/REPLAY? happened to work because the run-end timer
       was showing, keeping the HUD un-idle.) */
    if (ghost_prompt_active()) return 0;
#endif
#if PRACTICE_ENABLE_SPEED_DISPLAY
    return 0;   /* has no cheap aggregate flag — render when compiled in */
#endif
#if PRACTICE_ENABLE_ANGLE_DISPLAY
    return 0;
#endif
#if PRACTICE_ENABLE_DUST_DISPLAY
    return 0;
#endif
    return 1;
}

/* M4 detour target (end_master_display_list entry): replaces the old
   level_script.c source hook — sets up our ortho matrix, then renders.

   ⚠️ DETOUR-GENERALITY GUARD (hardware-only boot-killer!): unlike the old
   source hook, an entry detour fires for EVERY caller of the victim — incl.
   BOOT-time paths (render_init etc.) that run before segment 0x02 is mapped.
   pgfx_begin's segmented_to_virtual(main_hud_lut) then reads 0x82xxxxxx =
   NON-EXISTENT RDRAM, which hangs REAL hardware on the open bus (emulators
   return garbage and survive — mupen AND ares boot it). Only render once the
   level pipeline has segment 2 loaded. */
/* Armed by practice_global_update (= once per GAME-LOOP iteration, a context
   that is hardware-proven bootable) and consumed here. Boot-time callers of
   end_master_display_list (render_init & friends) can therefore NEVER reach
   the render path — regardless of which early-context detail hangs there.
   (gPracticeRenderArmed is defined in the globals block at the top.) */
/* undo func_803210D4's SFX fade (warp fadeout): every SFX channel back
   to full + clear the one-shot latch. Latch-gated -> free when nothing faded.
   Mario voice/SFX live in these banks; music is restarted by the level. */
void practice_audio_unfade(void) {
    s32 i;
    if (!sHasStartedFadeOut) return;
    for (i = 0; i < SOUND_BANK_COUNT; i++) {
        if (i != SOUND_BANK_MENU) {
            fade_channel_volume_scale(SEQ_PLAYER_SFX, i, 127, 1);
        }
    }
    sHasStartedFadeOut = FALSE;
}

void practice_render_hook(void) {
    /* EXP2: armed-guard + segment-2 guard + FULL render body.
       EXP0/EXP1 proved mechanism + ortho clean; the killer is inside
       practice_main_render's first armed frame. If the seg2 guard fixes it,
       it was pgfx's segmented_to_virtual(main_hud_lut) on a not-yet-mapped
       segment table — reading 0x82xxxxxx open-bus hangs REAL hardware only. */
    if (!gPracticeRenderArmed) {
        return;
    }
    gPracticeRenderArmed = 0;
#if PRACTICE_ENABLE_RDP_DIAG
    /* fold BEFORE the idle exit (else idle frames never clear/update
       the shown values) — split G/M to localize the idle CPU constant. */
    gPracticeProfUsShown = (gPracticeProfTicks  * 64u) / 3000u;
    gPracticeProfUsG     = (gPracticeProfTicksG * 64u) / 3000u;
    gPracticeProfUsM     = (gPracticeProfTicksM * 64u) / 3000u;
    gPracticeProfTicks = 0; gPracticeProfTicksG = 0; gPracticeProfTicksM = 0;
    {
        s32 _i;
        for (_i = 0; _i < 5; _i++) {
            gProfMUs[_i] = (gProfM[_i] * 64u) / 3000u;
            gProfM[_i] = 0;
        }
    }
#endif
    /* HOISTED idle fast-exit — with nothing visible and the menu closed
       the hook ends HERE, before the seg2 lookup / area / action gates and
       the whole render stack: the all-off frame touches a handful of
       practice I-cache lines instead of several KB (vanilla-cache-footprint
       parity, same idea as the update-side gates). */
#if PRACTICE_ENABLE_MENU
    if (!gPracticeMenuOpenHot && practice_hud_idle()) {
        return;
    }
#else
    if (practice_hud_idle()) {
        return;
    }
#endif
    if (get_segment_base_addr(2) == NULL) {
        return;
    }
    /* No scene at all -> nothing to overlay. */
    if (gCurrentArea == NULL) {
        return;
    }
    /* NO overlay during the boot intro/logo frames. Even with the pgfx
       lazy-open fix, drawing into the intro frames wedges the RCP on real
       hardware (freeze dumps: first RDP DP=0xE0, later RSP SP=0x44 DMA-stuck —
       emulators survive both). Usamune draws nothing before gameplay either:
       render only once Mario exists (action != 0) or the menu is open. */
    if ((gMarioState == NULL || gMarioState->action == 0)
#if PRACTICE_ENABLE_MENU
        && !gPracticeMenuOpenHot
#endif
#if PRACTICE_ENABLE_GHOSTS
        /* A ghost prompt (CANNOT RECORD / SAVE? / REPLAY?) freezes the game and
           must always draw its text — even on a warp-in / spawn frame where Mario's
           action is briefly 0, which otherwise skipped the whole overlay so the
           popup froze the game with NO text on screen ("Schrift fehlt"). The popup
           only ever appears in-level (never during the boot intro), so this is safe
           w.r.t. the boot-frame RCP wedge the early-return guards against. */
        && !ghost_prompt_active()
#endif
    ) {
        return;
    }
    /* CPU-fb-blit REVERTED — on real HW the cached store-misses (line
       fills!) + evictions cost ~5x more than the RDP path. The queue/blit
       machinery stays dormant (gPgfxFbMode never set). */
    /* NO create_dl_ortho_matrix here — the gameplay overlay is pure
       texrects/fillrects (no RSP vertex transform), so the per-frame FPU
       ortho + DL alloc + RSP matrix load were dead weight on EVERY frame.
       The menu builds its own matrix (shade_screen draws triangles). */
    practice_main_render();
    /* (TEMP P/O diag display REMOVED for the final build — it cost a
       sheet load + ~12 texrects every frame, i.e. exactly the kind of own
       constant that tips vanilla-edge frames during dust bursts. The profiler
       counters stay dormant for future hunts.) */
}

void practice_main_render(void) {
#if PRACTICE_DIAG_KILL
    practice_diag_lag_render();   /* the measuring instrument itself */
    return;
#endif
#if PRACTICE_DIAG_NO_HUD
    return;                       /* lag-bisect: updates run, HUD draws nothing */
#endif
#if PRACTICE_ENABLE_MENU
    if (gPracticeMenuOpenHot) {
#if PRACTICE_ENABLE_HUD_REPOSITION
        if (practice_menu_repos_active()) {
            /* reposition editor: game + HUD stay visible, all practice
               elements force-render (preview), cursor UI on top */
            practice_render_elements();
            practice_menu_render();
            return;
        }
#endif
        practice_menu_render();
#if PRACTICE_ENABLE_GHOSTS
        ghost_online_render();   /* keep the ONLINE link status readable in the menu too */
#endif
        return;
    }
#endif
#if PRACTICE_ENABLE_GHOSTS
    if (ghost_prompt_active()) { ghost_prompt_render(); return; }   /* SAVE GHOST? popup */
#endif
#if PRACTICE_HUD_INPASS
    /* HUD elements render in-pass (practice_render_hud_inpass) — the
       overlay hook only carries the menu (handled above). Nothing more here. */
    return;
#else
    if (practice_hud_idle()) return;   /* idle fast-path: zero render work */
    practice_render_elements();
#endif
}

s32 practice_is_paused(void) {
#if PRACTICE_DIAG_KILL
    return 0;
#endif
#if PRACTICE_ENABLE_MENU
    if (gPracticeMenuOpenHot) return 1;   /* no second pak call */
#endif
#if PRACTICE_ENABLE_SAVESTATES
    if (gSavestateFreeze) return 1;
#endif
#if PRACTICE_ENABLE_GHOSTS
    if (ghost_prompt_active()) return 1;   /* SAVE GHOST? popup freezes the game */
#endif
    return 0;
}

#endif /* PRACTICE_ROM (VANILLA-PURE translation-unit gate) */
