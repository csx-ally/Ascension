#include "config.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM
#if PRACTICE_ENABLE_LEVEL_RESET

#include "level_reset.h"
#include "../level_update.h"
#include "../area.h"
#include "../save_file.h"   /* SAVE_FLAG_CAP_ON_* + save_file_clear_flags (cap restore) */
#include "../../audio/external.h"   /* get_current_background_music, play_music, stop_background_music */
#include "../../../include/seq_ids.h" /* SEQ_EVENT_BOSS, SEQ_LEVEL_SLIDE */
#include "../sound_init.h"           /* stop_cap_music, stop_shell_music */
#include "../ingame_menu.h"         /* reset_dialog_render_state / get_dialog_id (entry-textbox reset) */
#include "../envfx_snow.h"          /* gEnvFxMode / gSnowParticleCount (snow-ramp reset on L-reset) */
#include "../../../include/sm64.h"
#include "../../../include/course_table.h"   /* COURSE_IS_MAIN_COURSE */
#include "../../../include/level_table.h"    /* LEVEL_THI */

#if PRACTICE_ENABLE_SAVESTATES
#include "savestates.h"
#endif
#if PRACTICE_ENABLE_GHOSTS
#include "ghost.h"   /* L during a race restarts it (ghost_race_active / ghost_request_race) */
#endif
#if PRACTICE_ENABLE_FRAME_COUNTER
#include "frame_counter.h"   /* lag reset on retry */
#endif
#if PRACTICE_ENABLE_TIMER
#include "timer.h"
#include "practice_main.h"
#endif
#include "savefile_edit.h"   /* per-run save snapshot/restore */
#include "area_reset.h"      /* instant CHANGE_AREA reset + object respawn rollback */

extern struct MarioState *gMarioState;
extern s16 gCurrLevelNum;
extern s16 gCCMEnteredSlide;   /* object_list_processor.c — CCM slide-star gate */
extern u32 gTimeStopState;     /* object_list_processor.c — door/cutscene/dialog freeze */

#include "practice_main.h"   /* practice_audio_unfade */

/* White (painting-style) fade for an area entered from outside the level?
   keyed on the tracked entry NODE, not the area — only the PAINTING
   entrance (node 0x0A) of a main course fades white in vanilla. Pipes/holes
   (THI Huge<->Tiny pipes!, SSL pyramid, SL igloo, ...) use their own nodes
   and always get the black star/circle, exactly like the vanilla game. */
static s32 reset_fade_is_white(s16 area, s16 node, s32 entryWhite) {
    if (entryWhite) return TRUE;   /* unsichtbarer Fading-Warp-Entry (BoB-Shortcuts) */
    /* TOTWC NICHT hier weiss machen — das wuerde den Usamune-Vollweiss-Fade
       (FADE_FROM_COLOR) auf den Licht-Strahl-Eingang legen. TOTWC soll den weissen
       STERN (FADE_FROM_STAR weiss, wie beim Reinladen). Das laeuft ueber den
       Else-Zweig in init_mario_after_warp, der fuer TOTWC die rgb auf weiss setzt
       und den FLYING-Spawn-Switch -> FADE_FROM_STAR nutzt. */
    if (!COURSE_IS_MAIN_COURSE(gCurrCourseNum)) return FALSE;
    if (node != WARP_NODE_0A) return FALSE;
    /* weiss NUR fuer einen GEMAELDE-Eingang = die Haupt-Area (1), plus THIs
       Tiny-Insel (area 2), die EBENFALLS ueber ein Gemaelde betreten wird
       (castle PAINTING_WARP_NODE 1B/1C/1D -> THI area 2). Alle anderen
       node-0x0A-Spawns sind Innenraeume ueber Rohr/Loch/Warp (JRB-Schiff A2,
       SL-Iglu A2, SSL-Pyramide, CCM/TTM-Slide, DDD-Sub, LLL-Vulkan) -> der
       schwarze Default-Fade, genau wie im Spiel (Area 1 = weisses Gemaelde,
       Sub-Area = schwarzes Rohr). Vorher fehlte der Area-Check (nur node==0x0A),
       daher faedeten diese Sub-Areas faelschlich WEISS. */
    return (area == 1) || (gCurrLevelNum == LEVEL_THI && area == 2);
}

/* TRUE if the CURRENT area has a warp node bound to a spawn object — the
   spot init_mario_after_warp would put Mario at. FALSE for INSTANT_WARP-only
   sub-areas (SSL Eyerok arena = area 3) that have NO spawn node at all. A
   WARP/CHANGE_AREA reset into such an area leaves spawnNode == NULL and the
   engine derefs spawnNode->object (offset 0x04) -> VA=0x4 TLB-load fault =
   hard HW crash. Mirror of the 3-step lookup in practice_init_mario_after_warp. */
static s32 area_has_spawn_node(s16 node) {
    struct ObjectWarpNode *sn;
    struct ObjectWarpNode *n;
    if (gCurrentArea == NULL) return TRUE;   /* can't tell -> don't redirect */
    sn = area_get_warp_node((u8) node);
    if (sn != NULL && sn->object != NULL) return TRUE;
    sn = area_get_warp_node(WARP_NODE_0A);
    if (sn != NULL && sn->object != NULL) return TRUE;
    for (n = gCurrentArea->warpNodes; n != NULL; n = n->next) {
        if (n->object != NULL) return TRUE;
    }
    return FALSE;
}

/* Gate for the act/star selector (lvl_set_current_level). TRUE => selector
   skipped. We set it directly so a course reset re-enters WITHOUT the selector. */
extern s8 sWarpCheckpointActive;

/* Current reset mode — cycled in the menu under RESET > MODE */
s32 gResetMode = RESET_MODE_LEVEL;
/* master enable for the L-button reset. When OFF, L does nothing and the
   MODE picker is hidden (RESET tab). Default ON; not persisted (resets each boot). */
s32 gLResetEnabled = 1;

/* Set to 1 on every L-reset; cleared in practice_main_update once
   init_mario has run and we can safely override numLives. */
s32 gPracticeResetLivesPending = 0;

/* Set to 1 on L-reset (after secondary music is stopped); cleared on full level
   change. Blocks piranha plant from restarting secondary music via
   play_secondary_music while Mario stands still in the same area. */
s32 gPracticeBlockPiranhaMusic = 0;

/* ---------------------------------------------------------------------------
   Warp-reset tracking
   Saved whenever the player enters a new level or sub-area so that
   RESET_MODE_WARP always re-enters the most recently entered location.
   --------------------------------------------------------------------------- */
s16 gResetTrkLevel = -1;   /* hot mirrors — main_update calls track */
s16 gResetTrkArea  = -1;   /*      only when one of these actually changed */
s32 gResetTrkNode  = -12345;
s32 gResetTrkArg   = -12345;
extern s32 gPracticeEntryWhite;     /* (engine_glue.c) */

/* --- Hub-Reset-Kamera ------------------------------------------------
   Deterministisch: beim L-Reset im Schloss/Hub wird die Kamera hart hinter
   Marios Spawn gesetzt (Gemaelde-/Tuer-Seite — fixt die Seiten-Hysterese der
   geschlossenen Raeume HMC/TTM/RR). Kein Snapshot: der fror die LAUF-Kamera
   des Spielers ein und war nie zuverlaessig. */
#include "../camera.h"
#include "../../engine/math_util.h"   /* sins/coss */
extern struct LakituState gLakituState;
extern Vec3f sFixedModeBasePosition;   /* camera.c, de-static */
extern s16 sYawSpeed;
extern s16 gCameraMovementFlags;
extern struct TransitionInfo sModeTransition;
extern Vec3f sOldPosition;
extern Vec3f sOldFocus;


/* 1 = angewendet (Caller laesst die Kamera dann in Ruhe).
   KEIN Snapshot mehr (der fror bei +30f die LAUF-Kamera des Spielers
   ein, sobald er nach dem Exit sofort losrannte — daher half kein State-Fix).
   Stattdessen DETERMINISTISCH: Kamera + Lakitu hart HINTER Marios Spawn
   setzen. Mario spawnt mit dem Ruecken zum Gemaelde -> "hinter Mario" ist
   genau die Tuer-/Gemaelde-Seite, die die Seiten-Hysterese der geschlossenen
   Raeume (HMC-Alkoven, TTM-/RR-Zimmer) braucht. INIT-Flag strippen, damit
   init_camera das nicht im naechsten Frame wieder wegwischt. */
s32 practice_entry_cam_apply(void) {
    struct Camera *c;
    f32 px, py, pz, cx, cy, cz;
    s16 yaw;
    if (gCurrentArea == NULL || gCurrentArea->camera == NULL || gMarioState == NULL) return 0;
    c   = gCurrentArea->camera;
    yaw = gMarioState->faceAngle[1];
    px  = gMarioState->pos[0];
    py  = gMarioState->pos[1];
    pz  = gMarioState->pos[2];
    cx  = px - sins(yaw) * 400.0f;
    cy  = py + 200.0f;
    cz  = pz - coss(yaw) * 400.0f;

    c->pos[0] = cx; c->pos[1] = cy; c->pos[2] = cz;
    c->focus[0] = px; c->focus[1] = py + 125.0f; c->focus[2] = pz;
    c->yaw = yaw + 0x8000;            /* Kamera schaut Richtung Mario */
    c->nextYaw = c->yaw;
    c->cutscene = 0;

    gLakituState.curPos[0] = cx; gLakituState.curPos[1] = cy; gLakituState.curPos[2] = cz;
    gLakituState.pos[0]    = cx; gLakituState.pos[1]    = cy; gLakituState.pos[2]    = cz;
    gLakituState.goalPos[0] = cx; gLakituState.goalPos[1] = cy; gLakituState.goalPos[2] = cz;
    gLakituState.curFocus[0] = px; gLakituState.curFocus[1] = py + 125.0f; gLakituState.curFocus[2] = pz;
    gLakituState.focus[0]    = px; gLakituState.focus[1]    = py + 125.0f; gLakituState.focus[2]    = pz;
    gLakituState.goalFocus[0] = px; gLakituState.goalFocus[1] = py + 125.0f; gLakituState.goalFocus[2] = pz;
    gLakituState.yaw = c->yaw;
    gLakituState.nextYaw = c->yaw;

    sFixedModeBasePosition[0] = cx;
    sFixedModeBasePosition[1] = cy;
    sFixedModeBasePosition[2] = cz;
    sYawSpeed = 0x400;

    /* Lerp-Baselines auf die neue Pose — sonst faehrt sie von stale heran */
    sOldPosition[0] = cx; sOldPosition[1] = cy; sOldPosition[2] = cz;
    sOldFocus[0] = px; sOldFocus[1] = py + 125.0f; sOldFocus[2] = pz;
    sModeTransition.framesLeft = 0;

    gCameraMovementFlags &= ~CAM_MOVE_INIT_CAMERA;
    return 1;
}

/* LAKITU SKIP: hand the camera off to gameplay at the EXACT pose captured in
   the savestate (CAM INFO) when the intro textbox closes — instead of letting
   update_camera snap to the default side (the 180-degree flip). Switches from the
   cutscene mode (16) to the area's default gameplay mode and seeds every lerp
   baseline so update_camera continues smoothly from the captured pose. */
void practice_lakitu_release_cam(void) {
    struct Camera *c;
    /* hand off DIRECTLY BEHIND Mario — captured depth/height (after_box.st) but
       centered on Mario's X (yaw 0), matching the (now-centered) pin in
       practice_lakitu_cam_apply. Castle Grounds FREE_ROAM snaps the cam to
       straight-behind-Mario; releasing already-centered means no swivel ("shake") and
       no jump from the held pose. Mario's facing / gameplay untouched (camera-only). */
    f32 mx;
    f32 cy = 485.00f, cz = 4930.19f;       /* gCamera pos (y,z kept; X centered on Mario) */
    f32 fy = 385.00f, fz = 4335.28f;       /* gCamera focus */
    f32 ly = 473.44f, lz = 4923.05f;       /* Lakitu cur pos */
    f32 gfy = 382.81f, gfz = 4337.50f;     /* Lakitu cur focus */
    if (gCurrentArea == NULL || gCurrentArea->camera == NULL || gMarioState == NULL) return;
    c = gCurrentArea->camera;
    mx = gMarioState->pos[0];
    c->pos[0] = mx; c->pos[1] = cy; c->pos[2] = cz;
    c->focus[0] = mx; c->focus[1] = fy; c->focus[2] = fz;
    c->yaw = 0; c->nextYaw = 0;
    c->mode = c->defMode;   /* leave the cutscene mode -> normal gameplay cam */
    c->cutscene = 0;

    gLakituState.curPos[0]  = gLakituState.pos[0]  = gLakituState.goalPos[0]  = mx;
    gLakituState.curPos[1]  = gLakituState.pos[1]  = gLakituState.goalPos[1]  = ly;
    gLakituState.curPos[2]  = gLakituState.pos[2]  = gLakituState.goalPos[2]  = lz;
    gLakituState.curFocus[0]= gLakituState.focus[0]= gLakituState.goalFocus[0]= mx;
    gLakituState.curFocus[1]= gLakituState.focus[1]= gLakituState.goalFocus[1]= gfy;
    gLakituState.curFocus[2]= gLakituState.focus[2]= gLakituState.goalFocus[2]= gfz;
    gLakituState.yaw = 0; gLakituState.nextYaw = 0;
    gLakituState.mode = c->defMode;

    sFixedModeBasePosition[0] = mx; sFixedModeBasePosition[1] = cy; sFixedModeBasePosition[2] = cz;
    sYawSpeed = 0x400;
    sOldPosition[0] = mx; sOldPosition[1] = ly; sOldPosition[2] = lz;
    sOldFocus[0] = mx; sOldFocus[1] = gfy; sOldFocus[2] = gfz;
    sModeTransition.framesLeft = 0;
    gCameraMovementFlags &= ~CAM_MOVE_INIT_CAMERA;
}

static s32 sLevelEntryWhite = 0;    /* Entry-Fade-Farbe pro Tracking-Slot */
static s32 sAreaEntryWhite  = 0;
static s16 sPrevLevel = -1;
static s16 sPrevArea  = -1;

/* Entrance values captured per entry from the engine's actual warp node/arg.
   "Level" entry = how the level was first entered (LEVEL-mode reset target).
   "Area" entry = how the current sub-area was entered (WARP-mode reset target). */
extern s32 gPracticeEntryNode;   /* set in init_mario_after_warp */
extern s32 gPracticeEntryArg;
extern s32 gPracticeEntryOther;  /* 1 = entered via an OTHER (sub-area) warp */
static s16 sLevelEntryArea = 1;
static s16 sLevelEntryNode = WARP_NODE_0A;
static s16 sLevelEntryArg  = 0;
static s16 sAreaEntryArea  = 1;
static s16 sAreaEntryNode  = WARP_NODE_0A;
static s16 sAreaEntryArg   = 0;

/* Bug#4: a SAME-AREA instant warp (check_instant_warp — a SURFACE_INSTANT_WARP seam:
   no warp node, no area-index change) repositions Mario but is INVISIBLE to the
   node-based tracker above, so a WARP-mode L-reset would drop you back at the node
   entrance instead of the spot you just warped to. Capture Mario's post-instant-warp
   position here so WARP-reset returns to it. It SUPERSEDES sAreaEntry (the most-recent
   warp wins); the next node warp / area change clears it again in track. The reset
   spawns Mario at this raw position via a one-shot override in init_mario_after_warp
   (the area still loads through sAreaEntryNode, so there is always a valid spawn node). */
static s32   sWarpPtValid    = 0;
static s16   sWarpPtArea     = 0;
static f32   sWarpPtPos[3]   = { 0.0f, 0.0f, 0.0f };
static s16   sWarpPtYaw      = 0;
static s32   sWarpPtOverride = 0;   /* one-shot: init_mario_after_warp uses the captured pos */

/* engine_glue: called the instant a SAME-AREA instant warp moves Mario. Records that
   spot as the live WARP-reset target (supersedes the node-based sAreaEntry). */
void practice_note_instant_warp(void) {
    if (gMarioState == NULL) return;
    sWarpPtValid  = 1;
    sWarpPtArea   = gCurrAreaIndex;
    sWarpPtPos[0] = gMarioState->pos[0];
    sWarpPtPos[1] = gMarioState->pos[1];
    sWarpPtPos[2] = gMarioState->pos[2];
    sWarpPtYaw    = gMarioState->faceAngle[1];
}

/* init_mario_after_warp: a GENUINE node warp (not the override re-spawn) just placed
   Mario through a real warp node — it supersedes any captured instant-warp spot, even a
   warp back to the exact same entry node (which track can't see, as nothing changed). */
void practice_warp_pt_clear(void) {
    sWarpPtValid = 0;
}

/* init_mario_after_warp: take + consume the one-shot spawn-position override armed by a
   WARP-reset to a captured instant-warp spot. Returns 1 (and fills the outs) when armed. */
s32 practice_warp_pt_take_override(s16 *yaw, f32 *px, f32 *py, f32 *pz) {
    if (!sWarpPtOverride) return 0;
    sWarpPtOverride = 0;
    *yaw = sWarpPtYaw;
    *px  = sWarpPtPos[0];
    *py  = sWarpPtPos[1];
    *pz  = sWarpPtPos[2];
    return 1;
}

/* Drop the tracked entrance — the next track re-captures level AND area
   entry from the engine's actual spawn node (used by menu warps so a reset
   returns to the chosen entrance, not a stale one). */
void practice_level_reset_forget(void) {
    sPrevLevel = -1;
    sPrevArea  = -1;
}

void practice_level_reset_track(void) {
    s16 curLevel;
    s16 curArea;
    s16 node;
    s16 arg;
    if (gCurrentArea == NULL) return;
    curLevel = gCurrLevelNum;
    curArea  = gCurrAreaIndex;
    node = (gPracticeEntryNode >= 0) ? (s16) gPracticeEntryNode : WARP_NODE_0A;
    arg  = (s16) gPracticeEntryArg;

    if (curLevel != sPrevLevel) {
        /* New level: this entrance is both the level- and area-entry. */
        sLevelEntryArea = curArea; sLevelEntryNode = node; sLevelEntryArg = arg;
        sAreaEntryArea  = curArea; sAreaEntryNode  = node; sAreaEntryArg  = arg;
        sLevelEntryWhite = gPracticeEntryWhite;
        sAreaEntryWhite  = gPracticeEntryWhite;
        sPrevLevel = curLevel;
        sPrevArea  = curArea;
        sWarpPtValid = 0;   /* Bug#4: a real node entry supersedes a captured instant warp */
    } else if (curArea != sPrevArea) {
        /* New sub-area within the same level. */
        sAreaEntryArea = curArea; sAreaEntryNode = node; sAreaEntryArg = arg;
        sAreaEntryWhite = gPracticeEntryWhite;
        sPrevArea = curArea;
        sWarpPtValid = 0;   /* Bug#4: a node area-change supersedes a captured instant warp */
    } else if (node != sAreaEntryNode || arg != sAreaEntryArg) {
        /* SAME area, but Mario arrived through a different warp node — an
           in-level teleporter / warp / door. That warp is the new WARP-reset
           entry ("L brings you back to the last entry, warps count too"). */
        sAreaEntryArea = curArea; sAreaEntryNode = node; sAreaEntryArg = arg;
        sAreaEntryWhite = gPracticeEntryWhite;
        sWarpPtValid = 0;   /* Bug#4: a node warp supersedes a captured instant warp */
    }

    /* Snapshot each area's clean object-respawn data on first entry so a fast
       reset can roll back collected coins / dead enemies (see area_reset.c). */
    area_reset_track();

    /* refresh the change-detect mirrors (raw values, same comparison
       basis as the caller's gate) */
    gResetTrkLevel = curLevel;
    gResetTrkArea  = curArea;
    gResetTrkNode  = gPracticeEntryNode;
    gResetTrkArg   = gPracticeEntryArg;
}

/* THI tiny<->huge clean-entry node. THI's two painting areas (Huge = area 1,
   Tiny = area 2) are ALWAYS entered at the painting spawn node 0x0A, but a
   tiny<->huge PIPE (WARP_NODE_32/33/34, a CHANGE_AREA sub-area warp) can leave
   the tracked entry pointing at a pipe. The clean-entry reset modes
   (LEVEL / SLEVEL / STAR) must ALWAYS respawn at that version's painting spawn,
   NEVER at a pipe — only RESET_MODE_WARP returns to the pipe. So force node 0x0A
   for THI areas 1/2; area 3 (Wiggler cave, entered via 0x0B) and every non-THI
   level keep their tracked node. *arg is zeroed when the node is forced (the
   painting spawn takes no door-side arg). No-op when the tracked node is already
   the painting spawn — pure hardening, cannot regress a clean entry. */
static s16 thi_clean_node(s16 area, s16 node, s16 *arg) {
    if (gCurrLevelNum == LEVEL_THI && (area == 1 || area == 2)) {
        *arg = 0;
        return WARP_NODE_0A;
    }
    return node;
}

/* ---------------------------------------------------------------------------
   L-button reset
   Guard: only gCurrentArea==NULL and invalid level number block us,
   plus intangible states that are NOT star-dance actions (those are the
   exact states where L is useful to the player, e.g. after collecting a star).
   --------------------------------------------------------------------------- */
extern void practice_set_pending_act(s32 actNum);   /* engine_glue.c */
extern void practice_arm_act_checkpoint(s16 level, s16 area, s16 node, s32 act);

/* INSTANT-COMPLETE reset (user-requested 2026-06-25): L-reset LEVEL + WARP reload the
   WHOLE area fresh — collision, enemies, coins, all object state back to the default
   level spawn — but WITHOUT the MIO0 decompress / black load screen. It uses the instant
   CHANGE_AREA warp (segment stays RAM-resident; unload+load in ONE frame so the
   framebuffer never blanks) and adds the full object-pool clear (practice_clear_object_pool,
   the clear_objects that a CHANGE_LEVEL runs and the old fast reset omitted — this fixes
   the BoB de-shelled koopa + JRB bhvPillarBase collision) plus re-armed area_reset (which
   restores the SEGMENT-resident macro DONT_RESPAWN coins + spawn flags + water — fixing
   CCM coins / JRB-WDW water). gCurrActNum (the current star) is kept since the level script
   is NOT re-run, so no act selector. SLEVEL + STAR deliberately stay on the slow
   CHANGE_LEVEL path (they need the script re-run / selector); THI cross-version too.
   (Ghost RACE/REPLAY restarts use the same instant warp but NOT the pool clear — gated by
   gPracticeInstantFullReset — since they do their own size-locked startstate restore.) */
extern s32 gPracticeInstantFullReset;   /* practice_main.c — gate for the pool clear */

/* The INSTANT full reset (user 2026-06-25): reload the WHOLE area fresh — collision,
   enemies, coins, ALL object state back to the default level spawn — but WITHOUT the
   MIO0 decompress / black load screen. Uses the instant CHANGE_AREA warp (the level
   segment stays RAM-resident, and the unload+load happen in ONE frame so the
   framebuffer is never blanked = no black screen), and adds the full object-pool clear
   via gPracticeInstantFullReset (consumed in practice_warp_area). area_reset restores
   the SEGMENT-resident respawn data (macro DONT_RESPAWN coins, spawn flags, water)
   right before load_area re-spawns; the pool clear nukes stale runtime objects
   (de-shelled koopa, JRB pillar collision objects). gCurrActNum (the current star) is
   kept automatically since the level script is NOT re-run, so no act selector appears.
   SLEVEL + STAR deliberately stay on the slow CHANGE_LEVEL path (they need the full
   script re-run / the act selector). */
static void reset_full_reload(s16 area, s16 node, s16 arg, s32 white) {
    area_reset_arm(area);                   /* restore THIS area's clean respawn data */
    /* The OTHER-area object rollback (un-collect stars/coins in sub-areas you've left)
       USED to run here, on the L-press frame — but that frame's area_update_objects runs
       right after and live behaviors (coin formations, freshly-killed enemies) re-stamp the
       DONT_RESPAWN bits the same frame, so a coin in the area you reset FROM didn't always
       come back. It now runs inside area_reset_restore_if_armed (warp_area, behavior-free),
       which area_reset_arm above guarantees will fire. */
    /* WDW-town camera fix: also arm a clean-water rollback for every OTHER visited area.
       restore_water_current (in the armed path) only restores the target area's water; a
       sub-area you've LEFT keeps its diamond-changed water across the no-decompress
       CHANGE_AREA reset. WDW's town (TERRAIN_WATER, no water-forcing geo) then loads with
       stale water and the water-surface camera swings on descent. This restores it lazily
       on re-entry, matching what a STAR (CHANGE_LEVEL) reset produces. */
    area_reset_arm_water_others(area);
    practice_fast_area_reset_to(area, node, arg, white);
    /* Opt THIS warp into the full object-pool clear. Set AFTER practice_fast_area_reset_to
       (which defaults the flag to 0) so a flag leaked from a cancelled prior reset can't
       persist and ghost-race warps never inherit it. Consumed in practice_warp_area. */
    gPracticeInstantFullReset = 1;
}

void practice_level_reset(void) {
    u32 act;

    if (gCurrentArea == NULL || gMarioState == NULL) return;
    if (gCurrLevelNum <= 0) return;   /* safety: no valid level loaded */

    /* Allow L in (almost) every in-level state so it can be spammed freely,
     * including right as Mario spawns in (ACT_EMERGE_FROM_PIPE,
     * ACT_WARP_DOOR_SPAWN, ACT_TELEPORT_FADE_IN, ACT_SPAWN_*), during star
     * dances, dialog, etc. Only no-Mario-yet is genuinely unsafe. */
    act = gMarioState->action;
    if (act == ACT_UNINITIALIZED) {
        return;
    }

    /* Clear any lingering TIME STOP before anything else. Talking to an NPC that
       races you (Koopa the Quick) freezes Mario + objects via
       TIME_STOP_MARIO_AND_DOORS; the race only lifts it ~50 frames AFTER it begins
       (obj_begin_race -> disable_time_stop_including_mario). If you L-reset around
       the textbox / race start, the fast CHANGE_AREA reload may not re-run
       spawn_objects_from_info (which is what normally zeroes gTimeStopState), so the
       freeze CARRIES INTO the new attempt — Mario can't move, "resets stop working",
       and a ghost can't start recording. A fresh level entry always has time-stop
       off, so force it off here (covers every reset mode; harmless when already 0).
       reset_camera in init_mario_after_warp already clears the cutscene globals. */
    gTimeStopState = 0;

#if PRACTICE_ENABLE_GHOSTS
    /* L during a RACE or REPLAY RESTARTS it (re-run the same ghost) instead of
       dropping it. ghost_request_race/replay restores the start anchor (same-try, in
       place) or re-warps (file ghost — now an INSTANT CHANGE_AREA reload that carries
       the spawn fade + music, armed by ghost_race_set_restart_fx). Done BEFORE the
       normal reset so its ghost_on_level_reset can't tear the ghost down (and clear
       sRecFrames, which the restart needs) first. */
    if (ghost_race_active() || ghost_replay_active()) {
        /* Same colour decision as a normal L-reset for this area (white = main outdoor
           area, black star = sub-areas / non-main courses). */
        s32 white = reset_fade_is_white(sAreaEntryArea, sAreaEntryNode, sAreaEntryWhite);
#if PRACTICE_ENABLE_TIMER
        /* L mid-run leaves the timer RUNNING (a popup re-race resets via DONE -> new
           run; here there's no DONE edge), so reset it like the normal L-reset does —
           the run re-locks its method on setup, re-starts when Mario respawns. */
        timer_reset();
        timer_rta_kill();
        practice_invalidate_heal_level();
#endif
#if PRACTICE_ENABLE_FRAME_COUNTER
        frame_counter_reset_lag();   /* lag frames are per-attempt */
#endif
        ghost_race_set_restart_fx(white);   /* arm music restart + spawn fade for the restart */
        if (ghost_race_active()) ghost_request_race();
        else                     ghost_request_replay();
        return;
    }
#endif

    /* Mid-fade reset: during a painting jump / pipe / death fade Mario is
       ACT_DISAPPEARED and a warp or fade is pending — abort it first (strictly
       conditional: no-op when nothing is pending), then reset as usual. The
       CHANGE_AREA reset rebuilds Mario from scratch in init_mario_after_warp,
       exactly like a savestate load mid-animation. L now works at ANY point of
       a fade-out/fade-in, matching the savestates. */
    practice_cancel_pending_warp();

    /* undo a half-done warp AUDIO fade — SFX/Mario voice channels back
       to full volume (music restarts via the level script). */
    practice_audio_unfade();

    /* Clear any level-entry textbox still on screen so it can't be carried from
       the old try into the new one. reset_dialog_render_state sets gDialogID =
       DIALOG_NONE (+ menu/response state), so the lingering box vanishes and the
       fresh spawn re-triggers its own intro textbox where it normally appears.
       Applies to every L-reset mode (LEVEL / WARP / STAR-SEL) since they all run
       through here. Done BEFORE the warp dispatch so the reset's own transition
       (level_set_transition(1)) isn't undone by the one inside this call. */
    if (get_dialog_id() >= 0) {
        reset_dialog_render_state();
    }

#if PRACTICE_ENABLE_SAVESTATES
    savestates_on_level_reset();
    gSavestateFreeze = 0;
#endif

    gPracticeResetLivesPending = 1;

    /* Lakitu Skip: an L-reset returns to the castle-grounds start — re-arm the
       one-shot so DIALOG_033 shows again once Mario has respawned (practice_main.c). */
    if (gPracticeScenario == PRACTICE_SCENARIO_LAKITU_SKIP) {
        gPracticeLakituArm = 1;
    }

#if PRACTICE_ENABLE_FRAME_COUNTER
    /* Lag frames are per-attempt — an L-reset is a retry, so clear them. */
    frame_counter_reset_lag();
#endif
#if PRACTICE_ENABLE_TIMER
    timer_reset();
    timer_rta_kill();                  /* L-reset destroys the RTA timer */
    practice_invalidate_heal_level();  /* restart timer when Mario respawns */
#endif

    /* NOTE: the save file is intentionally NOT rolled back on L-reset — stars/keys
       collected during the run stay (SAVEFILE presets are applied once and then left
       alone). Refresh the live counter explicitly: the instant LEVEL/WARP path does
       NOT re-run the level script / lvl_set_current_level (only SLEVEL/STAR do). */
    savefile_refresh_live_stars();

    /* ALWAYS give Mario his cap back on an L-reset. If Klepto (SSL) / Ukiki
       (TTM) / Mr. Blizzard (SL) had grabbed it, a SAVE_FLAG_CAP_ON_* flag is set;
       init_mario then re-spawns Mario WITHOUT the cap AND the enemy re-grabs it
       on the CHANGE_AREA reload (klepto.inc.c:86 etc.) — that combination crashed
       on hardware. Clearing the flags here (BEFORE the reload) makes init_mario
       restore NORMAL_CAP|CAP_ON_HEAD and stops the enemy from re-taking it, so the
       cap is always on after a reset and the crash is gone. Gated so it only
       touches the save (EEPROM) when the cap was actually lost. */
    if (save_file_get_flags() & (SAVE_FLAG_CAP_ON_GROUND | SAVE_FLAG_CAP_ON_KLEPTO
                                 | SAVE_FLAG_CAP_ON_UKIKI | SAVE_FLAG_CAP_ON_MR_BLIZZARD)) {
        save_file_clear_flags(SAVE_FLAG_CAP_ON_GROUND | SAVE_FLAG_CAP_ON_KLEPTO
                              | SAVE_FLAG_CAP_ON_UKIKI | SAVE_FLAG_CAP_ON_MR_BLIZZARD);
    }
    /* Fresh attempt: lets practice_define_apply zero the coin counter when
       DEFINE COIN is off (the CHANGE_AREA path skips vanilla's course-entry
       zero in lvl_set_current_level, so the old count would stick). */
    gDefineAttemptReset = 1;

    /* CCM slide-star fix. gCCMEnteredSlide is set when the slide (area 2)
       loads; the area-1 spawner (bhv_ccm_touched_star_spawn) drops the "Slip
       Slidin' Away" star whenever that flag is set on an area-1 load. An L-reset
       from inside the slide reloads area 1 with the flag still set, so the star
       wrongly appears. Clear it on every reset — the legitimate slide-exit warp
       re-sets it on its own area-2 pass, so normal play is unaffected. */
    gCCMEnteredSlide = 0;
    /* Snow ramp reset: ENVFX_SNOW_NORMAL (CCM + SL) starts at 5 flakes on entry and
       slowly ramps to the max (envfx_update_snowflake_count), so the snow gets denser
       the longer you stay. A CHANGE_AREA L-reset doesn't re-run envfx_init_snow, so
       the dense count carried over; reset it to the entry amount so every attempt
       starts with the same light snow. (CHANGE_LEVEL resets re-init snow anyway —
       harmless to also reset here.) Only the ramping NORMAL mode needs it. */
    if (gEnvFxMode == ENVFX_SNOW_NORMAL) {
        gSnowParticleCount = 5;
    }
    /* Re-force the STAGE overrides so a same-area L-reset keeps the choice (the
       area reloads right after this and reads these flags + the TTC speed global
       before the clock objects re-spawn). RAM-only. */
    /* Always reapply: CAP SWITCH (incl. OFF) enforces a fixed cap-block state every
       entry, so this must run even when every STAGE setting reads OFF. */
    stage_reapply();

    /* Restart the level/sub-area music from the top on L-reset. The instant CHANGE_AREA
       path does NOT re-set the music (no script re-run), so it would keep playing
       mid-track — replay it here. (SLEVEL/STAR re-run set_background_music themselves, so
       it's just harmless/idempotent there.)
       set_background_music de-dupes on the same seq and won't restart it, so
       replay the CURRENTLY playing track directly via play_music — which restarts
       the sequence (seq_player_play_sequence). get_current_background_music gives
       whatever is actually playing, so this also covers sub-areas (e.g. SSL
       pyramid). When music is suppressed (SFX-only/NONE) play_music no-ops, so the
       music correctly stays off. */
    if (gCurrentArea != NULL) {
        u16 cur;
        stop_cap_music();
        stop_shell_music();
        func_80321080(1);   /* stop secondary music (SEQ_PLAYER_ENV): piranha plant etc.
                               fadeTimer MUST be >=1: JP's seq_player_fade_to_zero_volume
                               lacks the `if(fadeDuration==0)++` guard (it's #ifndef VERSION_JP),
                               so 0 -> div-by-zero FPU exception -> crash on JP. 1 = ~instant. */
        gPracticeBlockPiranhaMusic = 1;
        stop_background_music(SEQUENCE_ARGS(4, SEQ_EVENT_BOSS));
        /* SEQ_LEVEL_SLIDE is an OVERLAY in most levels (slide-star music over the
           base track) but it IS the BASE music in TTC and RR. Only stop it as an
           overlay; stopping it where it's the base track removes the level music
           entirely (e.g. L-reset during the long-fall scream -> music gone). */
        if ((gCurrentArea->musicParam2 & 0xFF) != SEQ_LEVEL_SLIDE) {
            stop_background_music(SEQUENCE_ARGS(4, SEQ_LEVEL_SLIDE));
        }
        cur = get_current_background_music();
        if (cur != (u16) -1) play_music(SEQ_PLAYER_LEVEL, cur, 0);
    }

    switch (gResetMode) {

        case RESET_MODE_WARP:
            /* Instant reload of the current sub-area. White only for the main
               outdoor area (area 1) of a main course; the interior sub-areas
               (THI Wiggler cave, SSL pyramid, SL igloo, CCM slide, …) and all
               non-main courses get the black star/circle — matching the game,
               which enters area 1 via a white painting fade and sub-areas via a
               black pipe fade. */
            if (sWarpPtValid && sWarpPtArea == sAreaEntryArea
                && area_has_spawn_node(sAreaEntryNode)) {
                /* Bug#4: the most-recent warp was a SAME-AREA instant warp. Reload the
                   area through its (valid) entry node so a real spawn node always exists,
                   then override Mario's spawn POSITION to the captured instant-warp spot
                   (init_mario_after_warp consumes sWarpPtOverride, for CHANGE_LEVEL too).
                   This makes a mid-try switch to WARP land you exactly where you last
                   instant-warped. */
                sWarpPtOverride = 1;
                reset_full_reload(sAreaEntryArea, sAreaEntryNode, sAreaEntryArg,
                                  reset_fade_is_white(sAreaEntryArea, sAreaEntryNode, sAreaEntryWhite));
            } else if (area_has_spawn_node(sAreaEntryNode)) {
                reset_full_reload(sAreaEntryArea, sAreaEntryNode, sAreaEntryArg,
                                  reset_fade_is_white(sAreaEntryArea, sAreaEntryNode, sAreaEntryWhite));
            } else {
                /* current sub-area has NO spawn node (INSTANT_WARP-only,
                   e.g. SSL Eyerok arena = area 3). Fall back to the LEVEL entry,
                   which always has a valid spawn node — same target a LEVEL reset
                   uses (which the user confirmed works there). */
                reset_full_reload(sLevelEntryArea, sLevelEntryNode, sLevelEntryArg,
                                  reset_fade_is_white(sLevelEntryArea, sLevelEntryNode, sLevelEntryWhite));
            }
            break;

        case RESET_MODE_SLEVEL: {
            /* SLEVEL: full clean CHANGE_LEVEL reload (ghost-recordable, white
               fade) like STAR-SEL — but the previously chosen star is AUTO-
               selected and the act-select SCREEN is skipped entirely: a warp
               checkpoint (death-respawn style) makes lvl_set_current_level
               return 0, so you drop straight into the gameplay area, same star.
               No spawning in the star menu. */
            s32 slAct = (s32) gCurrActNum;
            s16 slArg = sLevelEntryArg;
            s16 slNode = thi_clean_node(sLevelEntryArea, sLevelEntryNode, &slArg);
            if (slAct < 1) slAct = 1;
            practice_arm_act_checkpoint(gCurrLevelNum, sLevelEntryArea,
                                        slNode, slAct);
            practice_set_pending_act(slAct);
            practice_full_level_reset_to(gCurrLevelNum, sLevelEntryArea,
                                         slNode, slArg);
            break;
        }

        case RESET_MODE_STAR: {
            /* Star select needs the act/star menu, which only appears during a
               full level-script load — keep the (white-fade) CHANGE_LEVEL path.
               No checkpoint / no preset act so the selector sets gCurrActNum.
               Spawn at the TRACKED level entry (a hardcoded 0x0A is wrong in
               e.g. the castle, where lobby 0x0A is the PSS painting warp) —
               except THI, where the tracked node is forced to the painting
               spawn so a tiny<->huge pipe never becomes the STAR respawn. */
            s16 stArg  = sLevelEntryArg;
            s16 stNode = thi_clean_node(sLevelEntryArea, sLevelEntryNode, &stArg);
            practice_full_level_reset_to(gCurrLevelNum, sLevelEntryArea,
                                         stNode, stArg);
            break;
        }

        default: /* RESET_MODE_LEVEL */
            /* OTHER (sub-area) warp entry (Stage Select -> OTHER): there is no
               meaningful "main level entrance" to fall back to — a LEVEL reset
               should re-enter at the OTHER warp spot itself (where the warp put
               you), so L brings you back out at that warp. Skips the area-1
               main-entrance force below. The injected OTHER warp node is re-bound
               by practice_init_mario_after_warp on the CHANGE_AREA reload. */
            if (gPracticeEntryOther) {
                reset_full_reload(sLevelEntryArea, sLevelEntryNode, sLevelEntryArg,
                                  reset_fade_is_white(sLevelEntryArea, sLevelEntryNode, sLevelEntryWhite));
                break;
            }
            /* Instant reload at the level entrance (CHANGE_AREA: no MIO0
               decompression => no load hitch, and the framebuffer is never
               blanked => no black screen). gCurrActNum (current star) is kept
               automatically since the level scripts are not re-run.

               White fade only for the main outdoor area (area 1) of a main
               course (the "run reset" Usamune look). Interior sub-areas and all
               secret/bonus stages + the castle use the black star/circle. */
            {
                /* LEVEL reset must always land at the level's REAL main spawn — NOT
                   wherever it happened to be first entered (a menu warp lands on a
                   warp node, and entering directly into a sub-area would track that
                   sub-area). Returning to the warp/sub-area is what WARP mode is for.
                   For the 15 main courses the real entrance is always area 1, node
                   0x0A (the painting spawn, white fade). Castle / Bowser / bonus
                   stages keep the tracked entry (0x0A is not their main spawn). */
                s16 tgtArea = sLevelEntryArea, tgtNode = sLevelEntryNode, tgtArg = sLevelEntryArg;
                /* THI is the exception: Tiny (area 2) and Huge (area 1) are separate
                   areas, and which one you entered from the star select IS the level
                   version — keep that area (don't force area 1). BUT still force its
                   painting spawn (node 0x0A): a tiny<->huge PIPE switch must NEVER
                   become the LEVEL respawn (only WARP returns to the pipe), so the
                   tracked node is normalized via thi_clean_node. All other main
                   courses force the real area-1 entrance. */
                if (COURSE_IS_MAIN_COURSE(gCurrCourseNum)) {
                    if (gCurrLevelNum == LEVEL_THI) {
                        tgtNode = thi_clean_node(tgtArea, tgtNode, &tgtArg);
                    } else {
                        tgtArea = 1; tgtNode = WARP_NODE_0A; tgtArg = 0;
                    }
                }
                /* THI cross-version exception: if you've piped to the OTHER tiny/huge
                   area, the instant CHANGE_AREA reset can't reliably switch sub-areas on
                   HW, so fall back to the slow CHANGE_LEVEL reload (act checkpoint keeps
                   the star + skips the selector) — it always switches Tiny<->Huge.
                   Same-area THI and every other main course take the instant path. */
                if (gCurrLevelNum == LEVEL_THI && (tgtArea == 1 || tgtArea == 2)
                    && tgtArea != gCurrAreaIndex) {
                    s32 lvAct = (s32) gCurrActNum;
                    if (lvAct < 1) lvAct = 1;
                    practice_arm_act_checkpoint(gCurrLevelNum, tgtArea, tgtNode, lvAct);
                    practice_set_pending_act(lvAct);
                    practice_full_level_reset_to(gCurrLevelNum, tgtArea, tgtNode, tgtArg);
                    break;
                }
                /* INSTANT full reset to the level's real main spawn, same star. */
                reset_full_reload(tgtArea, tgtNode, tgtArg,
                                  reset_fade_is_white(tgtArea, tgtNode, sLevelEntryWhite));
            }
            break;
    }
}

#endif

#endif /* PRACTICE_ROM (VANILLA-PURE translation-unit gate) */
