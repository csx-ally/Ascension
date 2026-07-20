/*
 * Full-state savestates for the Usamune practice ROM.
 *
 * Saves / restores the complete object pool (including GEO headers),
 * behavior list sentinels, Mario state, camera state, and all internal
 * camera yaw / selection variables — equivalent to an emulator savestate.
 *
 * Controls (savestates ON, menu closed):
 *   START write savestate to the SAVE slot
 *   DPAD-Right next SAVE slot (1..9 wrap; hold Z = backwards)
 *   DPAD-Left next LOAD slot (1..9 wrap; hold Z = backwards)
 *   load method (DPAD-UP load savestate from the LOAD slot
 *     or all 4 C-buttons)
 *
 * The SAVE slot (where START writes) and the LOAD slot (where the load
 * method reads from) are two independent cursors.
 *
 * "Everywhere" rule:
 *   Save and load are allowed in EVERY in-level state — in the air, ground
 *   pounding, opening doors, while spawning in / right after a reset, during
 *   the star-collect dance, holding objects, etc. The only states that are
 *   blocked are the ones where there is no live area to save/restore into:
 *   no area loaded, Mario uninitialized, or mid warp-out (ACT_DISAPPEARED).
 *
 * Camera:
 *   gCamera, gLakituState, the internal yaw vars AND sSelectionFlags (the
 *   Lakitu/Mario camera-angle toggle) are restored verbatim, so loading a
 *   state taken in Lakitu cam puts you back in Lakitu cam even if you had
 *   switched to Mario cam since.
 *
 * Physics freeze:
 *   While the load button is held, gSavestateFreeze = 1 so practice_is_paused
 *   returns true and Mario stays frozen at the saved frame. State is loaded
 *   ONCE on the initial press, not every frame.
 *
 * C-button cam lockout (all-C load method):
 *   When loading with all 4 C-buttons, the camera must not pick up the
 *   C-presses used to trigger the load (the classic "load with C and C-Up
 *   sneaks in" glitch). All C bits are stripped from the controller while the
 *   load is held and for ~0.2s after release.
 *
 * Slots, the SAVE/LOAD cursors and any held state are wiped on an L-button
 * level reset and on any level change — savestates only live for the current
 * attempt.
 */
#include "config.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM
#if PRACTICE_ENABLE_SAVESTATES

#include "savestates.h"
#if PRACTICE_ENABLE_HUD_REPOSITION
#include "hud_reposition.h"
#endif
#include "practice_gfx.h"
#if PRACTICE_ENABLE_FRAME_COUNTER
#include "frame_counter.h"
#endif
#include "../mario.h"
#include "../mario_misc.h"
#include "../camera.h"
#include "../game_init.h"
#include "../area.h"
#include "../object_helpers.h"            /* geo_switch_area (room visibility) */
#include "../../engine/graph_node.h"      /* GraphNodeSwitchCase walk */
#include "../object_list_processor.h"
#include "../level_update.h"
#include "../../audio/external.h"
#include "../sound_init.h"               /* enable_background_sound (star-jingle cancel) */
#include "../../../include/seq_ids.h"   /* cutscene seq ids */
#include "../../audio/internal.h"        /* struct SequencePlayer */
#include "../../audio/load.h"            /* gSequencePlayers[] */
#include "../../engine/math_util.h"
#include "../../engine/behavior_script.h"
#include "../../../include/PR/os_cont.h"
#include "../../../include/sm64.h"
#include "../../../include/object_fields.h"
#include "../../../include/object_constants.h"   /* ACTIVE_FLAG_ACTIVE */
#if PRACTICE_ENABLE_TIMER
#include "timer.h"
#endif
#if PRACTICE_ENABLE_GHOSTS
#include "ghost.h"   /* GHOST_BASE + offsets for the ghost StartState buffer */
#endif

/* Internal camera state from camera.c (non-static globals, not in camera.h) */
extern s16 sAreaYaw;
extern s16 sModeOffsetYaw;
extern s16 sCSideButtonYaw;
extern s16 s8DirModeBaseYaw;
extern s16 sSelectionFlags;            /* Lakitu/Mario cam-angle toggle (CAM_MODE_MARIO_*) */
extern s16 sStatusFlags;               /* CAM_FLAG_* — smoothing / transition flags */
extern struct TransitionInfo sModeTransition; /* .framesLeft drives mode-change lerp */
extern Vec3f sOldPosition;             /* last-frame lakitu pos (transition baseline) */
extern Vec3f sOldFocus;
extern u8  sObjectCutscene;            /* pending object-triggered cutscene id */
/* gRecentCutscene is already declared extern in camera.h */

/* Full set of camera geometry / rotation / zoom / mode state (all non-static
   globals in camera.c) needed for a 1:1 camera restore with no post-load snap.
   sCButtonsPressed is already declared extern in camera.h. */
extern s16 sAreaYawChange;             /* per-frame area-yaw change (rotation velocity) */
extern s16 sLakituDist;                /* lakitu distance behind Mario (all radial/8-dir modes) */
extern s16 sLakituPitch;               /* lakitu pitch behind Mario */
extern s16 sCUpCameraPitch;            /* C-Up first-person look pitch */
extern s16 sBehindMarioSoundTimer;     /* Mario-cam C-Up/Down pitch driver */
extern s16 sSpiralStairsYawOffset;     /* spiral-stairs cam yaw */
extern s16 s8DirModeYawOffset;         /* 8-direction cam rotation offset (C-L/R) */
extern s16 sAvoidYawVel;               /* wall-avoid yaw velocity */
extern s16 s2ndRotateFlags;            /* secondary rotation flags (radial wall avoid) */
extern s16 sCameraYawAfterDoorCutscene;
extern f32 sZoomAmount;
extern f32 sZeroZoomDist;
extern f32 sPanDistance;               /* pan-ahead distance */
extern f32 sCannonYOffset;             /* cannon cam */
extern f32 gCameraZoomDist;            /* base zoom distance */
extern Vec3f sCastleEntranceOffset;    /* fixed-cam base offset */
extern Vec3f sFixedModeBasePosition;   /* FIXED/spiral-stairs cam ANCHOR — camera-trigger zones
                                          (HMC pool/elevators, castle lobby, BBH) move it; stale
                                          value = cam stuck anchored in the other zone after load */
extern s16 sYawSpeed;                  /* yaw approach speed (some modes zero it; default 0x400) */
extern u8  sFramesSinceCutsceneEnded;  /* object-cutscene re-trigger lockout counter */
extern u8  sCutsceneDialogResponse;    /* dialog choice latched during a cutscene */
extern u32  sParTrackIndex;            /* parallel-tracking path index */
extern struct ModeTransitionInfo sModeInfo;        /* mode-change bookkeeping */
extern struct CameraFOVStatus    sFOVState;        /* field of view */
extern struct CameraStoredInfo   sParTrackTransOff;/* parallel-track transition offset */
extern struct CameraStoredInfo   sCameraStoreCUp;  /* cam to restore when leaving C-Up mode */
extern s16 sCameraSoundFlags;                      /* camera sound state (C-up/zoom sounds) */
extern u8  sFramesPaused;                          /* idle/sleeping-camera frame counter */
/* Handheld-shake state (applied in update_lakitu) — zeroed on load, not restored. */
extern s16 sHandheldShakeMag;
extern f32 sHandheldShakeTimer;
extern f32 sHandheldShakeInc;
extern s16 sHandheldShakePitch;
extern s16 sHandheldShakeYaw;
extern s16 sHandheldShakeRoll;

/* Cutscene state-machine globals. We force-terminate any running cutscene on load
   (the star dance can be interrupted mid-cutscene); these must be reset to 0 the
   way play_cutscene's clean-end does, or the NEXT cutscene starts at a stale
   sCutsceneShot and plays the wrong camera shot. gObjCutsceneDone is in camera.h. */
extern s16 gCutsceneTimer;
extern s16 sCutsceneShot;
extern u32 gCutsceneObjSpawn;
extern struct Object *gCutsceneFocus;
extern struct Object *gSecondCameraFocus;
extern void practice_mark_just_teleported(void);   /* hook_shims.c — teleporter re-warp grace */
/* Rest of the cutscene state — restored verbatim so a saved-mid-cutscene
   (door walk-through, dance, …) resumes exactly instead of being terminated.
   (gObjCutsceneDone / gRecentCutscene are declared in camera.h.) */
extern struct CutsceneVariable sCutsceneVars[10];
extern struct CameraStoredInfo sCameraStoreCutscene;
extern s16 sCutsceneDialogID;
extern s16 sCutsceneSplineSegment;
extern f32 sCutsceneSplineSegmentProgress;
extern Vec3f sPlayer2FocusOffset;

/* Dynamic water-level state (WDW/THI/HMC chest/castle moat). gEnvironmentRegions,
   gEnvironmentLevels, gTHIWaterDrained, gWDWWaterLevelChanging are in
   object_list_processor.h; gWDWWaterLevelSet is file-static in moving_texture.c. */
extern s32 gWDWWaterLevelSet;
#define ENV_REGION_SNAP 128   /* gEnvironmentRegions window: 1 + 6*boxes (boxes are few) */

#if PRACTICE_ENABLE_GHOSTS
/* memory.c — the live segment table. Captured in the ghost StartState so a ghost
   loaded into a FRESHLY re-warped area can remap its objects' segmented pointers
   (collisionData / curAnim / respawnInfo) from the capture session's segment
   bases to this session's. gLoadedGraphNodes (area.h) is captured for the model
   graph-node remap (sharedChild). */
extern uintptr_t sSegmentTable[32];
#define GHOST_GFX_TABLE_LEN 256   /* gLoadedGraphNodes size (area.c D_8033A160[0x100]) */
#endif

s32 gSavestatesEnabled    = 0;
s32 gSaveSlot             = 0;
s32 gLoadSlot             = 0;
s32 gSavestateLoadMethod  = 0;  /* 0=DPAD-UP, 1=ALL-C */
s32 gSavestateFreeze      = 0;  /* 1 while load is held — tells practice_is_paused to freeze physics */


/* ---------------------------------------------------------------------------
   Object snapshot: full struct Object (GEO header + payload).
   Every byte is saved so the behavior lists and scene graph are complete.
   --------------------------------------------------------------------------- */
typedef struct {
    struct Object obj;
} ObjSnap;

/* gObjectListArray has 16 entries (NUM_OBJ_LISTS = 13, array size = 16) */
#define OBJ_LIST_ARRAY_SIZE 16

/* Max geo_switch_area room-switch nodes snapshotted per area (HMC/BBH use 1) */
#define SAVESTATE_ROOM_SWITCH_MAX 8

/* ---------------------------------------------------------------------------
   Full save state
   --------------------------------------------------------------------------- */
typedef struct {
    s32  valid;
    s16  saveLevel;   /* gCurrLevelNum at save — load only allowed in the same level */
    s16  saveArea;    /* gCurrAreaIndex at save — and the same area (object pool is per-area) */

    ObjSnap           objSnap[OBJECT_POOL_CAPACITY];    /* full object pool */
    struct ObjectNode objListArray[OBJ_LIST_ARRAY_SIZE]; /* behavior list sentinels */
    struct ObjectNode freeListHead;                      /* gFreeObjectList sentinel (next = first free slot) */

    struct MarioState    marioState;
    struct MarioBodyState bodyState;
    struct PlayerCameraState playerCam;

    struct Camera        camera;
    struct LakituState   lakituState;
    s16                  camMovFlags;

    /* Internal camera state (causes post-load rotation / wrong cam mode if not restored) */
    s16 sAreaYawSnap;
    s16 sModeOffsetYawSnap;
    s16 sCSideButtonYawSnap;
    s16 s8DirModeBaseYawSnap;
    s16 sSelectionFlagsSnap;

    /* Full camera geometry / rotation / zoom / mode snapshot — for a 1:1 restore
       with no snap (see savestate_apply_camera) */
    s16   sStatusFlagsSnap;
    s16   sAreaYawChangeSnap;
    s16   sLakituDistSnap;
    s16   sLakituPitchSnap;
    s16   sCUpCameraPitchSnap;
    s16   sBehindMarioSoundTimerSnap;
    s16   sSpiralStairsYawOffsetSnap;
    s16   s8DirModeYawOffsetSnap;
    s16   sAvoidYawVelSnap;
    s16   s2ndRotateFlagsSnap;
    s16   sCameraYawAfterDoorCutsceneSnap;
    u16   sCButtonsPressedSnap;
    f32   sZoomAmountSnap;
    f32   sZeroZoomDistSnap;
    f32   sPanDistanceSnap;
    f32   sCannonYOffsetSnap;
    f32   gCameraZoomDistSnap;
    Vec3f sCastleEntranceOffsetSnap;
    Vec3f sFixedModeBasePositionSnap;  /* FIXED-cam anchor — see extern note (HMC zones!) */
    s16   sYawSpeedSnap;
    u32   sParTrackIndexSnap;
    struct ModeTransitionInfo sModeInfoSnap;
    struct CameraFOVStatus    sFOVStateSnap;
    struct CameraStoredInfo   sParTrackTransOffSnap;
    struct TransitionInfo     sModeTransitionSnap; /* lakitu mode-lerp state (verbatim) */
    Vec3f sOldPositionSnap;                        /* next_lakitu_state transition baseline */
    Vec3f sOldFocusSnap;
    struct CameraStoredInfo   sCameraStoreCUpSnap; /* C-Up exit restore */
    s16   sCameraSoundFlagsSnap;
    u8    sFramesPausedSnap;

    /* Full cutscene state (verbatim) — c->cutscene itself is in `camera` above. */
    u8    sObjectCutsceneSnap;
    u8    gRecentCutsceneSnap;
    s32   gObjCutsceneDoneSnap;
    u32   gCutsceneObjSpawnSnap;
    s16   gCutsceneTimerSnap;
    s16   sCutsceneShotSnap;
    s16   sCutsceneDialogIDSnap;
    u8    sFramesSinceCutsceneEndedSnap;
    u8    sCutsceneDialogResponseSnap;
    s16   sCutsceneSplineSegmentSnap;
    f32   sCutsceneSplineSegmentProgressSnap;
    struct Object *gCutsceneFocusSnap;
    struct Object *gSecondCameraFocusSnap;
    struct CameraStoredInfo sCameraStoreCutsceneSnap;
    struct CutsceneVariable sCutsceneVarsSnap[10];
    Vec3f sPlayer2FocusOffsetSnap;

    u32 timeStopState;   /* door / cutscene / dialog time-stop flags (object_list_processor) */
    s16 ccmEnteredSlide; /* CCM slide-star gate (else the area-1 spawner drops the
                            "Slip Slidin' Away" star on restore -> ghost desync) */

    /* Dynamic water-level state */
    s32 envLevels[20];           /* gEnvironmentLevels */
    s16 envRegions[ENV_REGION_SNAP]; /* gEnvironmentRegions contents (count + water boxes) */
    s16 envRegionsCount;         /* entries saved (0 = area has no water region) */
    s16 thiWaterDrained;
    s16 wdwWaterLevelChanging;
    s32 wdwWaterLevelSet;

    u16 rngSeed;
    s16 hudCoins;

    /* In-game (HUD) timer: the SM64 race timer used on slides / PSS etc. We must
       capture the count, the running flag AND whether it is shown (the
       HUD_DISPLAY_FLAG_TIMER bit) — otherwise a load before the slide leaves a
       stale 0:00 on the HUD and the slide timer can't restart cleanly. */
    /* Room-visibility state (HMC/BBH): geo_switch_area's selectedCase lives in
       the area's GRAPH NODES and is NOT recomputed while Mario stands on an
       object floor (elevator! floor->room==0 keeps the old case). Without
       restoring it, a load onto an elevator keeps RENDERING the other room
       (e.g. the Dorrie cave) and a stale gMarioCurrentRoom keeps CULLING the
       wrong room's objects. */
    s16 roomCaseSnap[SAVESTATE_ROOM_SWITCH_MAX];
    s16 roomCaseCount;
    s16 marioCurrentRoomSnap;

    u16 hudTimer;
    s8  hudTimerRunning;
    s8  hudTimerShown;
    u16 bgMusic;   /* Level-Musik-Seq am Save-Punkt (Restore nach Cutscene-Load) */

#if PRACTICE_ENABLE_GHOSTS
    /* Cross-session restore tables (ghost warp-on-load only): the model->graph-node
       table and the segment-base table AS THEY WERE at capture. After a fresh area
       re-load these addresses move, so every restored object's segmented / model
       pointers are remapped through these (see savestate_restore_ex freshArea). */
    struct GraphNode *loadedGfxSnap[GHOST_GFX_TABLE_LEN];
    uintptr_t segTableSnap[32];
#endif

#if PRACTICE_ENABLE_TIMER
    TimerSnapshot timerSnap;   /* practice RTA timer state at save point */
#endif
#if PRACTICE_ENABLE_FRAME_COUNTER
    s32 lagSnap;               /* lag-frame total at save point (restored on load) */
#endif
} FullSaveState;

/* Expansion Pak base for the savestate slots. the game keeps the retail
   4 MB map (pool never enters the expansion region); the Pak holds only the
   practice segment at 0x80400000 (sm64.ld) and these slots at the TOP of RAM
   (0x80800000 - 0x180000 = 0x80680000 = SEG_PRACTICE_END in segments.h — a
   linker ASSERT keeps the practice segment below them). */
#ifdef USE_EXT_RAM
#define SAVESTATE_EXP_BASE 0x80680000
#else
#define SAVESTATE_EXP_BASE 0x80400000
#endif
#define sSaveSlots ((FullSaveState *)(SAVESTATE_EXP_BASE))

/* Compile-time guard: all slots must fit inside the reserved expansion region
   (SAVESTATE_RESERVE in include/segments.h). Negative array size = build error. */
typedef char practice_savestate_reserve_check[
    (sizeof(FullSaveState) * PRACTICE_SAVESTATE_SLOTS <= 0x180000) ? 1 : -1];

#if PRACTICE_ENABLE_GHOSTS
/* The ghost StartState is one full savestate snapshot living in the ghost RAM
   region (not a user slot). savestates.c owns it so FullSaveState stays private. */
#define sGhostStart ((FullSaveState *)(GHOST_BASE + GHOST_OFF_STARTSTATE))
typedef char ghost_startstate_fits_check[
    (sizeof(FullSaveState) <= GHOST_STARTSTATE_SIZE) ? 1 : -1];
#endif

/* ---------------------------------------------------------------------------
   State
   --------------------------------------------------------------------------- */
static s32 sSlotTimer     = 0;
s32 gSavestatesBusy = 0;   /* PENDING TIMERS only -> update must run */
s32 gSavestatesHud  = 0;   /* sSlotTimer mirror for the render idle gate */
s16 gSSTrkLevel     = -1;  /* level mirror — caller inlines the change check
                              (valid states no longer force a per-frame call) */
static s32 sSlotAction    = 0;   /* 1=Save 2=Load (which label the flash shows) */
static s32 sSlotShown     = 0;   /* slot number shown by the flash (0-based) */
static s32 sLoadHeld      = 0;
static s32 sCamLock       = 0;   /* frames left of forced C-button lockout after a load */
static s32 sLoadCooldown  = 0;   /* min frames between successive loads (prevents RDRAM overload) */
static s32 sInitDone      = 0;
static s16 sSavedLevel    = -1;  /* detect level changes -> clear slots */
#define SLOT_SHOW_FRAMES     PRACTICE_FPS
#define LOAD_COOLDOWN_FRAMES (PRACTICE_FPS / 5)  /* ~6 frames at 30fps = ~200ms */
#define CAM_LOCK_FRAMES      (PRACTICE_FPS / 5)  /* ~0.2s of no cam input after an all-C load */

/* ---------------------------------------------------------------------------
   Init
   --------------------------------------------------------------------------- */
static void savestates_ensure_init(void) {
    s32 i;
    if (sInitDone) return;
    for (i = 0; i < PRACTICE_SAVESTATE_SLOTS; i++)
        sSaveSlots[i].valid = 0;
    sInitDone = 1;
}

/* The ONLY states a savestate cannot operate in: no area loaded, no Mario yet,
   or Mario is mid warp-out (ACT_DISAPPEARED) where the area is being torn down.
   Everything else — air, ground pound, doors, spawn-in, star dance, holding —
   is allowed, matching the L-reset rule. */
static s32 savestate_blocked(void) {
    if (gCurrentArea == NULL || gMarioState == NULL || gMarioState->marioObj == NULL)
        return 1;
    if (gMarioState->action == ACT_UNINITIALIZED || gMarioState->action == ACT_DISAPPEARED)
        return 1;
    return 0;
}

/* ---------------------------------------------------------------------------
   Apply the camera EXACTLY as it was at save time.

   gCamera + gLakituState are copied back verbatim, then the engine's smoothing,
   mode-transition and cutscene machinery is forced off so the next update_camera
   settles instantly on the saved pose with NO swivel / lerp and does NOT replay
   a star-dance / door / spawn cutscene. Called on the load itself AND every frame
   the load button is held, so the saved view is shown DURING the hold (the render
   path reads gLakituState every frame) instead of only after release.
   --------------------------------------------------------------------------- */
s32 gSavestateSkipCamera = 0;   /* a RACE restore leaves the camera ALONE (you drive
                                   it, the ghost doesn't need it) so your aim survives the
                                   re-race for instant frame-0 cam control. */
static void savestate_apply_camera(FullSaveState *s) {
    if (gSavestateSkipCamera) return;
    if (gCamera) *gCamera = s->camera;
    gLakituState         = s->lakituState;
    gCameraMovementFlags = s->camMovFlags;

    /* Do not continue a shake that was in progress at save time */
    gLakituState.shakePitchPhase = 0; gLakituState.shakePitchVel = 0; gLakituState.shakePitchDecay = 0;
    gLakituState.shakeRollPhase  = 0; gLakituState.shakeRollVel  = 0; gLakituState.shakeRollDecay  = 0;
    gLakituState.shakeYawPhase   = 0; gLakituState.shakeYawVel   = 0; gLakituState.shakeYawDecay   = 0;

    /* Internal yaw vars + the Lakitu/Mario cam-angle toggle */
    sAreaYaw         = s->sAreaYawSnap;
    sModeOffsetYaw   = s->sModeOffsetYawSnap;
    sCSideButtonYaw  = s->sCSideButtonYawSnap;
    s8DirModeBaseYaw = s->s8DirModeBaseYawSnap;
    sSelectionFlags  = s->sSelectionFlagsSnap;

    /* Full camera geometry / rotation / zoom / mode restore — every variable
       that feeds the per-mode position/yaw computation, so update_camera (on
       release) recomputes the IDENTICAL pose instead of snapping with live
       values. */
    sStatusFlags                = s->sStatusFlagsSnap;
    sAreaYawChange              = s->sAreaYawChangeSnap;
    sLakituDist                 = s->sLakituDistSnap;
    sLakituPitch                = s->sLakituPitchSnap;
    sCUpCameraPitch             = s->sCUpCameraPitchSnap;
    sBehindMarioSoundTimer      = s->sBehindMarioSoundTimerSnap;
    sSpiralStairsYawOffset      = s->sSpiralStairsYawOffsetSnap;
    s8DirModeYawOffset          = s->s8DirModeYawOffsetSnap;
    sAvoidYawVel                = s->sAvoidYawVelSnap;
    s2ndRotateFlags             = s->s2ndRotateFlagsSnap;
    sCameraYawAfterDoorCutscene = s->sCameraYawAfterDoorCutsceneSnap;
    sCButtonsPressed            = s->sCButtonsPressedSnap;
    sZoomAmount                 = s->sZoomAmountSnap;
    sZeroZoomDist               = s->sZeroZoomDistSnap;
    sPanDistance                = s->sPanDistanceSnap;
    sCannonYOffset              = s->sCannonYOffsetSnap;
    gCameraZoomDist             = s->gCameraZoomDistSnap;
    vec3f_copy(sCastleEntranceOffset, s->sCastleEntranceOffsetSnap);
    vec3f_copy(sFixedModeBasePosition, s->sFixedModeBasePositionSnap);
    sYawSpeed = s->sYawSpeedSnap;
    sParTrackIndex              = s->sParTrackIndexSnap;
    sModeInfo                   = s->sModeInfoSnap;
    sFOVState                   = s->sFOVStateSnap;
    sParTrackTransOff           = s->sParTrackTransOffSnap;

    /* Restore Lakitu's curPos-smoothing baselines VERBATIM so the camera
       continues EXACTLY as it would have without the load — do NOT force a snap.
       (Forcing CAM_FLAG_SMOOTH_MOVEMENT off and pinning curPos = goalPos made
       Lakitu jump to the goal in a single frame. During an active rotation curPos
       legitimately lags goalPos, so that jump WAS the post-load snap — and it
       scaled with how fast the camera was turning.) gLakituState (curPos/curFocus/
       goalPos/goalFocus + speeds) and sStatusFlags (the SMOOTH flag) are already
       restored above; here we restore the remaining smoothing baselines. */
    sModeTransition = s->sModeTransitionSnap;
    vec3f_copy(sOldPosition, s->sOldPositionSnap);
    vec3f_copy(sOldFocus,    s->sOldFocusSnap);
    sCameraStoreCUp   = s->sCameraStoreCUpSnap;    /* C-Up exit restores to the saved pre-C-Up cam */
    sCameraSoundFlags = s->sCameraSoundFlagsSnap;
    sFramesPaused     = s->sFramesPausedSnap;

    /* Kill any handheld camera shake (Tarzan/dance) so it does not jitter after a
       load; like the gLakituState shakes above, we do not continue it. */
    sHandheldShakeMag = 0; sHandheldShakeTimer = 0.f; sHandheldShakeInc = 0.f;
    sHandheldShakePitch = 0; sHandheldShakeYaw = 0; sHandheldShakeRoll = 0;

    /* NOTE: we deliberately do NOT "settle" in-progress camera mode transitions
       anymore. sModeTransition (set by transition_to_camera_mode, e.g. the mode
       change when walking out of a door into a room) and sModeInfo / CAM_MOVING_INTO_MODE
       are restored VERBATIM above, so a transition continues from exactly where it
       was — forcing framesLeft=0 / sModeInfo.frame=max cut the door's mode change
       short and snapped the camera. The earlier star-dance "snap" is handled by
       terminating the running cutscene below (not by killing the mode transition),
       so verbatim transitions are safe. */

    /* Restore the FULL cutscene state VERBATIM (c->cutscene itself was restored via
       *gCamera above). A save taken mid-cutscene (door walk-through, star dance, …)
       resumes it exactly; a save taken before any cutscene restores "none" so
       nothing plays. This replaces the old force-terminate: terminating left a door
       cutscene half-finished (camera stuck in front of Mario, then a hard 180°
       flip behind), and the dance's stale-shot problem is handled for free here
       because sCutsceneShot is restored to its saved (pre-grab = 0) value. */
    sObjectCutscene                = s->sObjectCutsceneSnap;
    gRecentCutscene                = s->gRecentCutsceneSnap;
    gObjCutsceneDone               = s->gObjCutsceneDoneSnap;
    gCutsceneObjSpawn              = s->gCutsceneObjSpawnSnap;
    gCutsceneTimer                 = s->gCutsceneTimerSnap;
    sCutsceneShot                  = s->sCutsceneShotSnap;
    sCutsceneDialogID              = s->sCutsceneDialogIDSnap;
    sFramesSinceCutsceneEnded      = s->sFramesSinceCutsceneEndedSnap;
    sCutsceneDialogResponse        = s->sCutsceneDialogResponseSnap;
    sCutsceneSplineSegment         = s->sCutsceneSplineSegmentSnap;
    sCutsceneSplineSegmentProgress = s->sCutsceneSplineSegmentProgressSnap;
    gCutsceneFocus                 = s->gCutsceneFocusSnap;
    gSecondCameraFocus             = s->gSecondCameraFocusSnap;
    sCameraStoreCutscene           = s->sCameraStoreCutsceneSnap;
    bcopy(s->sCutsceneVarsSnap, sCutsceneVars, sizeof(sCutsceneVars));
    vec3f_copy(sPlayer2FocusOffset, s->sPlayer2FocusOffsetSnap);
}

/* ---------------------------------------------------------------------------
   Standalone camera snapshot save/apply (CUSTOM warp). Same field set as the
   savestate camera restore above, MINUS the cutscene state. Kept separate so the
   HW-tested savestate path is untouched.
   --------------------------------------------------------------------------- */
void cam_snapshot_save(CameraSnapshot *c) {
    if (gCamera) c->camera = *gCamera;
    c->lakituState  = gLakituState;
    c->camMovFlags  = gCameraMovementFlags;
    c->sAreaYaw                    = sAreaYaw;
    c->sModeOffsetYaw              = sModeOffsetYaw;
    c->sCSideButtonYaw             = sCSideButtonYaw;
    c->s8DirModeBaseYaw            = s8DirModeBaseYaw;
    c->sSelectionFlags             = sSelectionFlags;
    c->sStatusFlags                = sStatusFlags;
    c->sAreaYawChange              = sAreaYawChange;
    c->sLakituDist                 = sLakituDist;
    c->sLakituPitch                = sLakituPitch;
    c->sCUpCameraPitch             = sCUpCameraPitch;
    c->sBehindMarioSoundTimer      = sBehindMarioSoundTimer;
    c->sSpiralStairsYawOffset      = sSpiralStairsYawOffset;
    c->s8DirModeYawOffset          = s8DirModeYawOffset;
    c->sAvoidYawVel                = sAvoidYawVel;
    c->s2ndRotateFlags             = s2ndRotateFlags;
    c->sCameraYawAfterDoorCutscene = sCameraYawAfterDoorCutscene;
    c->sCButtonsPressed            = sCButtonsPressed;
    c->sZoomAmount                 = sZoomAmount;
    c->sZeroZoomDist               = sZeroZoomDist;
    c->sPanDistance                = sPanDistance;
    c->sCannonYOffset              = sCannonYOffset;
    c->gCameraZoomDist             = gCameraZoomDist;
    vec3f_copy(c->sCastleEntranceOffset, sCastleEntranceOffset);
    vec3f_copy(c->sFixedModeBasePosition, sFixedModeBasePosition);
    c->sYawSpeed                   = sYawSpeed;
    c->sParTrackIndex              = sParTrackIndex;
    c->sModeInfo                   = sModeInfo;
    c->sFOVState                   = sFOVState;
    c->sParTrackTransOff           = sParTrackTransOff;
    c->sModeTransition             = sModeTransition;
    vec3f_copy(c->sOldPosition, sOldPosition);
    vec3f_copy(c->sOldFocus,    sOldFocus);
    c->sCameraStoreCUp             = sCameraStoreCUp;
    c->sCameraSoundFlags           = sCameraSoundFlags;
    c->sFramesPaused               = sFramesPaused;
}

void cam_snapshot_apply(CameraSnapshot *c) {
    if (gCamera) *gCamera = c->camera;
    gLakituState         = c->lakituState;
    gCameraMovementFlags = c->camMovFlags;

    gLakituState.shakePitchPhase = 0; gLakituState.shakePitchVel = 0; gLakituState.shakePitchDecay = 0;
    gLakituState.shakeRollPhase  = 0; gLakituState.shakeRollVel  = 0; gLakituState.shakeRollDecay  = 0;
    gLakituState.shakeYawPhase   = 0; gLakituState.shakeYawVel   = 0; gLakituState.shakeYawDecay   = 0;

    sAreaYaw         = c->sAreaYaw;
    sModeOffsetYaw   = c->sModeOffsetYaw;
    sCSideButtonYaw  = c->sCSideButtonYaw;
    s8DirModeBaseYaw = c->s8DirModeBaseYaw;
    sSelectionFlags  = c->sSelectionFlags;

    sStatusFlags                = c->sStatusFlags;
    sAreaYawChange              = c->sAreaYawChange;
    sLakituDist                 = c->sLakituDist;
    sLakituPitch                = c->sLakituPitch;
    sCUpCameraPitch             = c->sCUpCameraPitch;
    sBehindMarioSoundTimer      = c->sBehindMarioSoundTimer;
    sSpiralStairsYawOffset      = c->sSpiralStairsYawOffset;
    s8DirModeYawOffset          = c->s8DirModeYawOffset;
    sAvoidYawVel                = c->sAvoidYawVel;
    s2ndRotateFlags             = c->s2ndRotateFlags;
    sCameraYawAfterDoorCutscene = c->sCameraYawAfterDoorCutscene;
    sCButtonsPressed            = c->sCButtonsPressed;
    sZoomAmount                 = c->sZoomAmount;
    sZeroZoomDist               = c->sZeroZoomDist;
    sPanDistance                = c->sPanDistance;
    sCannonYOffset              = c->sCannonYOffset;
    gCameraZoomDist             = c->gCameraZoomDist;
    vec3f_copy(sCastleEntranceOffset, c->sCastleEntranceOffset);
    vec3f_copy(sFixedModeBasePosition, c->sFixedModeBasePosition);
    sYawSpeed                   = c->sYawSpeed;
    sParTrackIndex              = c->sParTrackIndex;
    sModeInfo                   = c->sModeInfo;
    sFOVState                   = c->sFOVState;
    sParTrackTransOff           = c->sParTrackTransOff;
    sModeTransition             = c->sModeTransition;
    vec3f_copy(sOldPosition, c->sOldPosition);
    vec3f_copy(sOldFocus,    c->sOldFocus);
    sCameraStoreCUp             = c->sCameraStoreCUp;
    sCameraSoundFlags           = c->sCameraSoundFlags;
    sFramesPaused               = c->sFramesPaused;

    sHandheldShakeMag = 0; sHandheldShakeTimer = 0.f; sHandheldShakeInc = 0.f;
    sHandheldShakePitch = 0; sHandheldShakeYaw = 0; sHandheldShakeRoll = 0;
}

/* ---------------------------------------------------------------------------
   Save
   --------------------------------------------------------------------------- */
/* Walk the current area's STATIC geo graph and save/restore the selectedCase
   of every geo_switch_area room-switch node (HMC/BBH room visibility — see
   the FullSaveState field note). Object subtrees (GRAPH_NODE_TYPE_OBJECT_PARENT)
   are skipped: their nodes are shared between objects and reorder with the
   object list, which would break the deterministic visit order — and room
   switches only exist in the static level geo anyway. */
static void savestate_room_cases(struct GraphNode *first, s16 *buf, s16 *idx, s16 limit, s32 doSave) {
    struct GraphNode *cur = first;
    if (first == NULL) return;
    do {
        if (cur->type == GRAPH_NODE_TYPE_SWITCH_CASE) {
            struct GraphNodeSwitchCase *sw = (struct GraphNodeSwitchCase *) cur;
            if (sw->fnNode.func == (GraphNodeFunc) geo_switch_area && *idx < limit) {
                if (doSave) {
                    buf[*idx] = sw->selectedCase;
                } else {
                    sw->selectedCase = buf[*idx];
                }
                (*idx)++;
            }
        }
        if (cur->type != GRAPH_NODE_TYPE_OBJECT_PARENT && cur->children != NULL) {
            savestate_room_cases(cur->children, buf, idx, limit, doSave);
        }
        cur = cur->next;
    } while (cur != first);
}

/* Capture the full game state into an arbitrary FullSaveState buffer. Returns 1
   on success, 0 if blocked (no live area/Mario). The slot writer and the ghost
   StartState both go through here. */
static s32 savestate_capture(FullSaveState *s) {
    s32 i;

    if (savestate_blocked()) return 0;

    savestates_ensure_init();

    /* FULL copy on BOTH sides — the active-only diet poisoned
       recycled slots with stale bodies (nondeterministic 0..8 lag at the
       same spot, "enemy/object weirdness"). The hiccup trade-off is accepted;
       the lag COUNTER stays clean via skip_gap. */
    for (i = 0; i < OBJECT_POOL_CAPACITY; i++) {
        bcopy(&gObjectPool[i], &s->objSnap[i].obj, sizeof(struct Object));
    }

    bcopy(gObjectListArray, s->objListArray, sizeof(s->objListArray));
    s->freeListHead = gFreeObjectList;
#if PRACTICE_ENABLE_FRAME_COUNTER
    frame_counter_skip_gap();   /* the save stall is not gameplay lag */
    s->lagSnap = frame_counter_get_lag();   /* capture lag total at save point */
    s->bgMusic = get_current_background_music();   /* */
#endif

#if PRACTICE_ENABLE_TIMER
    timer_state_save(&s->timerSnap);   /* capture the RTA timer at this point */
#endif

    s->marioState = *gMarioState;
    s->bodyState  = gBodyStates[0];
    s->playerCam  = gPlayerCameraState[0];

    /* Room visibility (HMC/BBH elevators — see FullSaveState field note) */
    s->roomCaseCount = 0;
    if (gCurrentArea != NULL && gCurrentArea->unk04 != NULL) {
        savestate_room_cases(((struct GraphNode *) gCurrentArea->unk04)->children,
                             s->roomCaseSnap, &s->roomCaseCount,
                             SAVESTATE_ROOM_SWITCH_MAX, TRUE);
    }
    s->marioCurrentRoomSnap = gMarioCurrentRoom;

    if (gCamera) s->camera = *gCamera;
    s->lakituState = gLakituState;
    s->camMovFlags = gCameraMovementFlags;

    s->sAreaYawSnap        = sAreaYaw;
    s->sModeOffsetYawSnap  = sModeOffsetYaw;
    s->sCSideButtonYawSnap = sCSideButtonYaw;
    s->s8DirModeBaseYawSnap= s8DirModeBaseYaw;
    s->sSelectionFlagsSnap = sSelectionFlags;

    s->sStatusFlagsSnap                = sStatusFlags;
    s->sAreaYawChangeSnap              = sAreaYawChange;
    s->sLakituDistSnap                 = sLakituDist;
    s->sLakituPitchSnap                = sLakituPitch;
    s->sCUpCameraPitchSnap             = sCUpCameraPitch;
    s->sBehindMarioSoundTimerSnap      = sBehindMarioSoundTimer;
    s->sSpiralStairsYawOffsetSnap      = sSpiralStairsYawOffset;
    s->s8DirModeYawOffsetSnap          = s8DirModeYawOffset;
    s->sAvoidYawVelSnap                = sAvoidYawVel;
    s->s2ndRotateFlagsSnap             = s2ndRotateFlags;
    s->sCameraYawAfterDoorCutsceneSnap = sCameraYawAfterDoorCutscene;
    s->sCButtonsPressedSnap            = sCButtonsPressed;
    s->sZoomAmountSnap                 = sZoomAmount;
    s->sZeroZoomDistSnap               = sZeroZoomDist;
    s->sPanDistanceSnap                = sPanDistance;
    s->sCannonYOffsetSnap              = sCannonYOffset;
    s->gCameraZoomDistSnap             = gCameraZoomDist;
    vec3f_copy(s->sCastleEntranceOffsetSnap, sCastleEntranceOffset);
    vec3f_copy(s->sFixedModeBasePositionSnap, sFixedModeBasePosition);
    s->sYawSpeedSnap = sYawSpeed;
    s->sParTrackIndexSnap              = sParTrackIndex;
    s->sModeInfoSnap                   = sModeInfo;
    s->sFOVStateSnap                   = sFOVState;
    s->sParTrackTransOffSnap           = sParTrackTransOff;
    s->sModeTransitionSnap             = sModeTransition;
    vec3f_copy(s->sOldPositionSnap, sOldPosition);
    vec3f_copy(s->sOldFocusSnap,    sOldFocus);
    s->sCameraStoreCUpSnap             = sCameraStoreCUp;
    s->sCameraSoundFlagsSnap           = sCameraSoundFlags;
    s->sFramesPausedSnap               = sFramesPaused;

    s->sObjectCutsceneSnap                = sObjectCutscene;
    s->gRecentCutsceneSnap                = gRecentCutscene;
    s->gObjCutsceneDoneSnap               = gObjCutsceneDone;
    s->gCutsceneObjSpawnSnap              = gCutsceneObjSpawn;
    s->gCutsceneTimerSnap                 = gCutsceneTimer;
    s->sCutsceneShotSnap                  = sCutsceneShot;
    s->sCutsceneDialogIDSnap              = sCutsceneDialogID;
    s->sFramesSinceCutsceneEndedSnap      = sFramesSinceCutsceneEnded;
    s->sCutsceneDialogResponseSnap        = sCutsceneDialogResponse;
    s->sCutsceneSplineSegmentSnap         = sCutsceneSplineSegment;
    s->sCutsceneSplineSegmentProgressSnap = sCutsceneSplineSegmentProgress;
    s->gCutsceneFocusSnap                 = gCutsceneFocus;
    s->gSecondCameraFocusSnap             = gSecondCameraFocus;
    s->sCameraStoreCutsceneSnap           = sCameraStoreCutscene;
    bcopy(sCutsceneVars, s->sCutsceneVarsSnap, sizeof(sCutsceneVars));
    vec3f_copy(s->sPlayer2FocusOffsetSnap, sPlayer2FocusOffset);

    s->timeStopState = gTimeStopState;
    s->ccmEnteredSlide = gCCMEnteredSlide;

    /* Dynamic water levels (WDW/THI/HMC/moat). gEnvironmentRegions holds the live
       water-box heights (modified by those behaviors); it is not in the object pool. */
    bcopy(gEnvironmentLevels, s->envLevels, sizeof(s->envLevels));
    s->thiWaterDrained       = gTHIWaterDrained;
    s->wdwWaterLevelChanging = gWDWWaterLevelChanging;
    s->wdwWaterLevelSet      = gWDWWaterLevelSet;
    s->envRegionsCount = 0;
    if (gEnvironmentRegions != NULL) {
        s32 cnt = 1 + (s32) gEnvironmentRegions[0] * 6;
        if (cnt < 1) cnt = 1;
        if (cnt > ENV_REGION_SNAP) cnt = ENV_REGION_SNAP;
        for (i = 0; i < cnt; i++) s->envRegions[i] = gEnvironmentRegions[i];
        s->envRegionsCount = (s16) cnt;
    }

    s->rngSeed  = gRandomSeed16;
    s->hudCoins = gHudDisplay.coins;

    /* In-game race timer (PSS slide, etc.): count + running flag. */
    s->hudTimer        = gHudDisplay.timer;
    s->hudTimerRunning = sTimerRunning;
    s->hudTimerShown   = (gHudDisplay.flags & HUD_DISPLAY_FLAG_TIMER) ? 1 : 0;


    /* Bind the slot to the level+area it was taken in. The object pool, collision
       and camera are all area-specific, so loading a slot in a different area than
       it was saved restores a foreign object set (every object's areaIndex then
       fails the gCurGraphNodeRoot->areaIndex render check -> everything invisible)
       and corrupts collision. Such a load is refused (see savestate_load). */
    s->saveLevel = gCurrLevelNum;
    s->saveArea  = gCurrAreaIndex;

#if PRACTICE_ENABLE_GHOSTS
    /* cross-session remap tables (used only when this state is restored as a ghost
       StartState into a freshly re-warped area) */
    bcopy(gLoadedGraphNodes, s->loadedGfxSnap, sizeof(s->loadedGfxSnap));
    bcopy(sSegmentTable, s->segTableSnap, sizeof(s->segTableSnap));
#endif

    s->valid = 1;
    return 1;
}

#if PRACTICE_ENABLE_TIMER
/* MISC-flash kept per slot, OUTSIDE FullSaveState (so the ghost startstate size /
   v11 format is unchanged) — restored on load so the action-time flash finishes its
   on-screen duration after a savestate save+load. */
static TimerFlash sSlotFlash[PRACTICE_SAVESTATE_SLOTS];
#endif

#if PRACTICE_ENABLE_FRAME_COUNTER
/* per-slot dust-frame counter. gDustFrameCount is NOT in FullSaveState (the
   v11 format / sizeof is locked — adding a field breaks all DB ghosts), so carry it
   in a side-array per slot, exactly like sSlotFlash. Restored on load so the dust
   counter reflects the saved moment instead of keeping the pre-load count. */
static u32 sSlotDust[PRACTICE_SAVESTATE_SLOTS];
#endif

void savestate_write(s32 slot) {
    savestate_capture(&sSaveSlots[slot]);
#if PRACTICE_ENABLE_TIMER
    timer_flash_save(&sSlotFlash[slot]);
#endif
#if PRACTICE_ENABLE_FRAME_COUNTER
    sSlotDust[slot] = gDustFrameCount;
#endif
}

#if PRACTICE_ENABLE_GHOSTS
/* Snapshot the ghost StartState (one full state at timer-start) into the ghost
   RAM region. Returns 1 if captured, 0 if blocked. Restore arrives in M2. */
s32 ghost_startstate_save(void) {
    return savestate_capture(sGhostStart);
}
#endif

/* ---------------------------------------------------------------------------
   Load
   --------------------------------------------------------------------------- */
#if PRACTICE_ENABLE_GHOSTS
/* Cross-session pointer remap (ghost warp-on-load). A restored object carries the
   pointers it had in the CAPTURE session; after a fresh area re-load the graph-node
   pool and the loaded segments sit at different addresses. Remap a model graph-node
   via the captured gLoadedGraphNodes table (model id is stable), and a segmented
   (segmented_to_virtual) pointer via the captured segment bases. */
static struct GraphNode *ghost_remap_gfx(struct GraphNode *old, struct GraphNode **oldTbl) {
    s32 i;
    if (old == NULL) return NULL;
    for (i = 0; i < GHOST_GFX_TABLE_LEN; i++) {
        if (oldTbl[i] == old) return gLoadedGraphNodes[i];
    }
    return old;   /* not one of the model nodes (custom/none) — leave it */
}
static void *ghost_remap_seg(void *old, uintptr_t *oldTbl) {
    uintptr_t phys, bestBase = 0;
    s32 i, best = -1;
    if (old == NULL) return NULL;
    phys = ((uintptr_t) old) & 0x1FFFFFFF;
    /* the owning segment is the one whose captured base is the largest <= phys */
    for (i = 0; i < 32; i++) {
        if (oldTbl[i] != 0 && oldTbl[i] <= phys && oldTbl[i] >= bestBase) {
            bestBase = oldTbl[i];
            best = i;
        }
    }
    if (best < 0 || sSegmentTable[best] == 0) return old;   /* not in a known segment */
    return (void *) (((phys - oldTbl[best]) + sSegmentTable[best]) | 0x80000000);
}
#endif

/* Restore the full game state from an arbitrary FullSaveState buffer. Returns 1
   on success, 0 if refused (invalid / no area / wrong level-area). The slot
   loader and the ghost StartState restore both go through here.

   freshArea: ghost warp-on-load. Identical to the in-place restore (the FULL
   snapshot pool + Mario + camera are copied back verbatim — the object pool is a
   fixed array and every Mario/camera pointer targets a fixed global or the pool,
   so they are all valid after the copy), EXCEPT each object's pointers into
   PER-AREA-LOAD memory are stale after the re-load and get REMAPPED: the model
   graph-node (sharedChild) via the captured gLoadedGraphNodes table, and the
   segmented collisionData / curAnim / respawnInfo via the captured segment bases.
   This restores the EXACT recorded world (so RNG-driven objects like the Bowser
   amps replay bit-for-bit) with valid pointers; slot order is irrelevant because
   the whole pool is replaced and pointers are fixed by model/segment, not slot. */
static s32 savestate_restore_ex(FullSaveState *s, s32 freshArea) {
    s32 i;

    savestates_ensure_init();

    /* Loading is allowed DURING fades (entering a painting/pipe, spawn fade):
       only a missing area/Mario blocks it — ACT_DISAPPEARED is fine because
       the load restores the full pre-warp state and cancels the pending warp. */
    if (!s->valid) return 0;
    if (gCurrentArea == NULL || gMarioState == NULL || gMarioState->marioObj == NULL) return 0;
    if (gMarioState->action == ACT_UNINITIALIZED) return 0;

    /* Refuse a cross-area / cross-level load: the saved object pool only makes
       sense in the area it was captured in. */
    if (s->saveLevel != gCurrLevelNum || s->saveArea != gCurrAreaIndex) return 0;

#if PRACTICE_ENABLE_TIMER
    timer_state_restore(&s->timerSnap);   /* continue the RTA from the save point */
#endif

    /* Restore full object pool (GEO header + payload).
     *
     * All 240 object slots are ALWAYS in gObjParentGraphNode's circular
     * sibling list — visibility is controlled exclusively by the
     * GRAPH_RENDER_ACTIVE bit in GraphNode.flags. We restore every byte of
     * each Object (incl. the GEO header) so GRAPH_RENDER_ACTIVE and the
     * behavior-list links (ObjectNode next/prev at 0x60/0x64) are correct.
     * We do NOT touch gObjParentGraphNode itself — its children pointer
     * continues to refer to Mario's node (always the circular-list head). */
    /* RESTORE always copies the FULL object — the header-only variant
       left STALE BODIES in inactive slots; when the engine later recycled
       such a slot the new object inherited ghost data (spawn does not clear
       all 0x570 bytes) -> nondeterministic behaviour/lag (0..8 frames at the
       same spot). The SAVE side keeps the active-only diet (writes only into
       our own buffer; restored inactive bodies then come from whatever the
       save captured — for header-only-saved entries that is the PREVIOUS
       snapshot content, which is exactly what the pool held at save time
       anyway, because the save buffer is never cleared in between). */
    /* Full object-pool restore — for BOTH in-place and ghost warp-on-load (the
       exact recorded world; behavior-list links point into the fixed object pool
       so they are valid either way). */
    for (i = 0; i < OBJECT_POOL_CAPACITY; i++) {
        bcopy(&s->objSnap[i].obj, &gObjectPool[i], sizeof(struct Object));
    }
    bcopy(s->objListArray, gObjectListArray, sizeof(s->objListArray));
    gFreeObjectList = s->freeListHead;
#if PRACTICE_ENABLE_GHOSTS
    if (freshArea) {
        /* cross-session: remap each object's per-area-load pointers from the
           capture session's addresses to this fresh load's (see function header). */
        for (i = 0; i < OBJECT_POOL_CAPACITY; i++) {
            struct Object *o = &gObjectPool[i];
            o->header.gfx.sharedChild      = ghost_remap_gfx(o->header.gfx.sharedChild, s->loadedGfxSnap);
            o->header.gfx.animInfo.curAnim = ghost_remap_seg(o->header.gfx.animInfo.curAnim, s->segTableSnap);
            o->collisionData               = ghost_remap_seg(o->collisionData, s->segTableSnap);
            o->respawnInfo                 = ghost_remap_seg(o->respawnInfo, s->segTableSnap);
        }
    }
#endif
    /* Re-bind the area's warp nodes to the RESTORED object pool. The pool was
       copied back by INDEX above, so a warp node's ->object (bound by the fresh
       load's load_obj_warp_nodes to a pool slot) can now point at a DIFFERENT
       object than the one that occupied that slot in the recorded/saved world —
       which makes a later same-area teleport spawn Mario at the wrong warp node
       (wrong room) on a ghost warp-on-load OR a cross-layout in-place load. Re-
       running the bind matches the nodes to the restored objects = the exact
       world the state was captured in, so warps resolve as recorded. */
    {
        extern void load_obj_warp_nodes(void);
        if (gCurrentArea != NULL) load_obj_warp_nodes();
    }

    /* Mario — full restore for both paths. With the pool restored above, marioObj
       points at the (restored) Mario in the fixed object pool, and every other
       MarioState pointer targets a fixed global (controller / area / spawnInfo /
       bodyState), so the verbatim copy is valid in a freshly warped area too. The
       Mario object's own model graph-node was remapped in the freshArea loop. */
    *gMarioState = s->marioState;
    /* gMarioObject is a global the load pointed at the spawned Mario; re-sync it to
       the restored Mario (no-op when the slot already matches). */
    if (gMarioState->marioObj != NULL) gMarioObject = gMarioState->marioObj;
    gMarioState->floor = NULL;
    gMarioState->wall  = NULL;
    gMarioState->ceil  = NULL;
    gMarioState->marioBodyState = &gBodyStates[0];
    gBodyStates[0] = s->bodyState;
    gPlayerCameraState[0] = s->playerCam;

    /* Room visibility (HMC/BBH elevators — see FullSaveState field note). The
       walk order is deterministic per area, so the captured cases apply to both
       the in-place and the warp-on-load restore. */
    {
        s16 idx = 0;
        if (gCurrentArea->unk04 != NULL) {
            savestate_room_cases(((struct GraphNode *) gCurrentArea->unk04)->children,
                                 s->roomCaseSnap, &idx, s->roomCaseCount, FALSE);
        }
    }
    gMarioCurrentRoom = s->marioCurrentRoomSnap;

    /* Re-sync Mario's animation DMA buffer to the restored animID.
     *
     * Mario's animation data is DMA'd into a single shared buffer
     * (gMarioAnimsBuf / animList->bufTarget); animInfo.curAnim just points at
     * that buffer and animList->currentAddr tracks which animation is in it.
     * Neither the buffer nor animList is part of the savestate, so after a
     * restore the buffer still holds whatever animation was loaded at load time
     * (e.g. the ground pound) — the wrong animation gets drawn for the restored
     * frame. set_mario_animation runs its load_patchable_table DMA + pointer
     * fixup BEFORE the `animID != target` check, so calling it with the
     * ALREADY-restored animID re-DMAs the correct animation into the buffer
     * WITHOUT touching animFrame/curAnim/accel (the check is false). */
    set_mario_animation(gMarioState, gMarioState->marioObj->header.gfx.animInfo.animID);

    /* Camera -- exact restore (see savestate_apply_camera). The cutscene object-
       focus pointers reference the (restored) fixed object pool, so they are valid
       for the warp-on-load path too — no special-casing needed. */
    savestate_apply_camera(s);

    /* Misc */
    gTimeStopState    = s->timeStopState;  /* clear leftover door/cutscene time-stop */
    gCCMEnteredSlide  = s->ccmEnteredSlide; /* restore CCM slide-star gate (no spurious spawn) */

    /* Dynamic water levels (same area guaranteed by area-scoping, so the region
       pointer/layout match the snapshot). */
    bcopy(s->envLevels, gEnvironmentLevels, sizeof(gEnvironmentLevels));
    gTHIWaterDrained       = s->thiWaterDrained;
    gWDWWaterLevelChanging = s->wdwWaterLevelChanging;
    gWDWWaterLevelSet      = s->wdwWaterLevelSet;
    if (gEnvironmentRegions != NULL && s->envRegionsCount > 0) {
        for (i = 0; i < s->envRegionsCount; i++)
            gEnvironmentRegions[i] = s->envRegions[i];
    }

    gRandomSeed16     = s->rngSeed;
    gHudDisplay.coins = s->hudCoins;

    /* Restore the in-game race timer so a load on a slide (PSS etc.) rewinds the
       timer to the saved moment instead of letting it run on. The shown-flag is
       restored too, so a load taken BEFORE the slide clears the stale 0:00 from
       the HUD and the slide timer can start fresh again. */
    gHudDisplay.timer = s->hudTimer;
    sTimerRunning     = s->hudTimerRunning;
    if (s->hudTimerShown) {
        gHudDisplay.flags |= HUD_DISPLAY_FLAG_TIMER;
    } else {
        gHudDisplay.flags &= ~HUD_DISPLAY_FLAG_TIMER;
    }

#if PRACTICE_ENABLE_FRAME_COUNTER
    frame_counter_skip_gap();   /* savestate-load stall is not gameplay lag */
    frame_counter_set_lag(s->lagSnap);   /* restore lag total to the save point */
#endif

    /* mid-fade load: kill the pending warp + transition and bring the music
       back (the warp's fadeout_music had already started ramping it down) */
    if (practice_cancel_pending_warp()) {
        u16 cur = get_current_background_music();
        if (cur != (u16) -1) play_music(SEQ_PLAYER_LEVEL, cur, 0);
    }
    /* the warp fade also pulled all SFX channels to zero — restore them
       (latch-gated no-op when nothing faded). */
    practice_audio_unfade();

    stop_background_music(SEQ_EVENT_CUTSCENE_STAR_SPAWN);
    stop_background_music(SEQ_EVENT_CUTSCENE_COLLECT_STAR);
    stop_background_music(SEQ_EVENT_CUTSCENE_COLLECT_KEY);
    drop_queued_background_music();
    seq_player_unlower_volume(SEQ_PLAYER_LEVEL, 60);
    /* the star / key COLLECT jingle (and other puzzle jingles) play on
       SEQ_PLAYER_ENV, which stop_background_music (the LEVEL queue) never touches.
       So a load taken during / right after a Star Dance left the jingle ringing on
       top of the restored state. Fade ENV out to cancel it immediately; the sound
       thread (func_80320ED8) then restores the LEVEL music volume once ENV is silent
       (play_course_clear had capped it to 0). enable_background_sound undoes a
       Star Dance's disable_background_sound so the ambient SFX banks come back. */
    seq_player_fade_out(SEQ_PLAYER_ENV, 1);
    enable_background_sound();
    if (s->bgMusic != (u16) -1) {
        u16 cur = get_current_background_music();
        s32 broken = (cur == (u16) SEQ_EVENT_CUTSCENE_STAR_SPAWN)
                  || (cur == (u16) SEQ_EVENT_CUTSCENE_COLLECT_STAR)
                  || (cur == (u16) SEQ_EVENT_CUTSCENE_COLLECT_KEY)
                  || (cur != s->bgMusic)
                  || !gSequencePlayers[SEQ_PLAYER_LEVEL].enabled
                  || gSequencePlayers[SEQ_PLAYER_LEVEL].fadeVolume == 0.0f
                  || gSequencePlayers[SEQ_PLAYER_LEVEL].volume == 0.0f;
        if (broken) {
            play_music(SEQ_PLAYER_LEVEL, s->bgMusic, 0);
        }
    }

    /* arm the teleporter re-warp grace, exactly like a WARP-reset spawn,
       so a load that lands ON/near an unseen warp (instant-active / fading)
       doesn't instantly re-warp. The grace holds sJustTeleported until Mario's
       collision registers the warp; the vanilla interaction tail then keeps it
       set while he stays on the warp (it only re-warps once he walks off and
       back on). Harmless no-op when the load isn't near any warp (grace just
       ticks down). */
    practice_mark_just_teleported();
    return 1;
}

/* In-place restore (savestate slots, same area-load session): keep the snapshot's
   graph-node pointers — they are still valid and match the snapshot's objects. */
static s32 savestate_restore(FullSaveState *s) {
    return savestate_restore_ex(s, 0);
}

void savestate_load(s32 slot) {
#if PRACTICE_ENABLE_GHOSTS
    ghost_abort_record();   /* a savestate load invalidates a live ghost recording */
    ghost_abort_race();     /* ...and aborts a live race (its world no longer matches) */
#endif
    if (savestate_restore(&sSaveSlots[slot])) {
#if PRACTICE_ENABLE_FRAME_COUNTER
        /* restore the dust-frame counter to the saved moment (side-array).
           Only on a successful load, so an empty / cross-area slot doesn't zero it. */
        gDustFrameCount = sSlotDust[slot];
#endif
    }
#if PRACTICE_ENABLE_TIMER
    /* AFTER the generic restore (which clears the flash): carry this slot's MISC
       flash so it finishes its remaining on-screen duration. */
    timer_flash_restore(&sSlotFlash[slot]);
#endif
}

#if PRACTICE_ENABLE_GHOSTS
/* Restore the ghost StartState (captured by ghost_startstate_save). Returns 1 if
   restored, 0 if refused (e.g. wrong level/area). */
s32 ghost_startstate_load(s32 freshArea) {
    return savestate_restore_ex(sGhostStart, freshArea);
}
void *ghost_startstate_ptr(void)  { return (void *) sGhostStart; }
u32   ghost_startstate_size(void) { return (u32) sizeof(FullSaveState); }
#endif

/* ---------------------------------------------------------------------------
   Level reset — savestates only live for the current attempt
   --------------------------------------------------------------------------- */
void savestates_on_level_reset(void) {
    s32 i;
    savestates_ensure_init();
    for (i = 0; i < PRACTICE_SAVESTATE_SLOTS; i++)
        sSaveSlots[i].valid = 0;
    gSaveSlot        = 0;
    gLoadSlot        = 0;
    sLoadHeld        = 0;
    sCamLock         = 0;
    sLoadCooldown    = 0;
    gSavestateFreeze = 0;
    sSlotTimer       = 0;
#if PRACTICE_ENABLE_GHOSTS
    ghost_on_level_reset();   /* clear the ghost recording buffers too */
#endif
}

/* ---------------------------------------------------------------------------
   Per-frame update
   --------------------------------------------------------------------------- */
void savestates_update(void) {
    u16 pressed, down;
    u16 allC = U_CBUTTONS | D_CBUTTONS | L_CBUTTONS | R_CBUTTONS;
    s32 loadTriggered = 0;
    s32 zHeld;

    savestates_ensure_init();

    if (sSlotTimer > 0) sSlotTimer--;
    if (sLoadCooldown > 0) sLoadCooldown--;
    if (sCamLock > 0) sCamLock--;

    /* Auto-clear everything when the level changes (level select warp, etc.) */
    if (sSavedLevel == -1) {
        sSavedLevel = gCurrLevelNum;
    } else if (sSavedLevel != gCurrLevelNum) {
        savestates_on_level_reset();
        sSavedLevel = gCurrLevelNum;
        gSSTrkLevel = sSavedLevel;   /* keep the caller's gate in sync */
        return;
    }

    if (!gSavestatesEnabled) {
        sLoadHeld = 0; sCamLock = 0; gSavestateFreeze = 0; sLoadCooldown = 0;
        return;
    }

    /* Light gate only: LOADING must work mid-warp-animation (ACT_DISAPPEARED
       after a painting jump). Writing keeps the strict savestate_blocked
       check inside savestate_write. */
    if (gCurrentArea == NULL || gMarioState == NULL || gMarioState->marioObj == NULL
        || gMarioState->action == ACT_UNINITIALIZED) {
        sLoadHeld = 0; gSavestateFreeze = 0;
        return;
    }

    pressed = gPlayer1Controller->buttonPressed;
    down    = gPlayer1Controller->buttonDown;
    zHeld   = (down & Z_TRIG) != 0;

    /* START = write to the SAVE slot. START is NOT consumed — the vanilla pause
       menu opens on the same press too (user wants both: state saved + paused). */
    if (pressed & START_BUTTON) {
        savestate_write(gSaveSlot);
        sSlotAction = 1;
        sSlotShown  = gSaveSlot;
        sSlotTimer  = SLOT_SHOW_FRAMES;
    }

    /* DPAD-Right = cycle SAVE slot (forward; hold Z = backward) */
    if (pressed & R_JPAD) {
        if (zHeld)
            gSaveSlot = (gSaveSlot + PRACTICE_SAVESTATE_SLOTS - 1) % PRACTICE_SAVESTATE_SLOTS;
        else
            gSaveSlot = (gSaveSlot + 1) % PRACTICE_SAVESTATE_SLOTS;
        sSlotAction = 1;
        sSlotShown  = gSaveSlot;
        sSlotTimer  = SLOT_SHOW_FRAMES;
    }

    /* DPAD-Left = cycle LOAD slot (forward; hold Z = backward) */
    if (pressed & L_JPAD) {
        if (zHeld)
            gLoadSlot = (gLoadSlot + PRACTICE_SAVESTATE_SLOTS - 1) % PRACTICE_SAVESTATE_SLOTS;
        else
            gLoadSlot = (gLoadSlot + 1) % PRACTICE_SAVESTATE_SLOTS;
        sSlotAction = 2;
        sSlotShown  = gLoadSlot;
        sSlotTimer  = SLOT_SHOW_FRAMES;
    }

    /* Load trigger */
    if (gSavestateLoadMethod == 0) {
        if (down & U_JPAD) loadTriggered = 1;
    } else {
        /* ALL-C method: all 4 C-buttons held simultaneously */
        if ((down & allC) == allC) loadTriggered = 1;
    }

    /* Only act on the load trigger if there is actually a savestate to load. */
    if (loadTriggered && sSaveSlots[gLoadSlot].valid) {
        /* CONTINUOUS load: re-load the whole savestate EVERY held frame. The game
           is NOT frozen — it keeps running normally, so update_camera follows the
           restored state live each frame (no camera lag / "invisible" Mario like
           the old freeze had). Mario/objects are pinned to the saved frame because
           they get reset before each update; releasing simply stops the re-load and
           play continues from the saved state. A full restore is ~0.7ms, fine per
           frame. */
        savestate_load(gLoadSlot);
        if (!sLoadHeld) {
            sSlotAction = 2;
            sSlotShown  = gLoadSlot;
            sSlotTimer  = SLOT_SHOW_FRAMES;
        }
        sLoadHeld = 1;
        /* Refresh the cam lockout every frame the all-C trigger is held so it
           always runs for ~0.2s AFTER the C-buttons are released. */
        if (gSavestateLoadMethod == 1) sCamLock = CAM_LOCK_FRAMES;
    } else {
        sLoadHeld = 0;
    }
    gSavestateFreeze = 0;  /* continuous load instead of freeze — physics never paused */

    /*
     * C-button camera lockout:
     * While sCamLock is active, strip ALL C-button bits from the controller so
     * the camera cannot rotate or enter C-Up first-person. Because the timer is
     * refreshed every frame the all-C trigger is held, this masks the trigger
     * C-presses for the whole hold plus ~0.2s after release — killing the
     * "release down to C-Up and the camera flips" glitch.
     */
    if (sCamLock > 0) {
        gPlayer1Controller->buttonDown    &= ~allC;
        gPlayer1Controller->buttonPressed &= ~allC;
    }

    /* recompute the hot mirrors (this fn only runs when they say so, or
       on a relevant button — so the values are always current when read). */
    gSavestatesBusy = sSlotTimer | sCamLock | sLoadCooldown;
    gSavestatesHud  = sSlotTimer;
    gSSTrkLevel     = sSavedLevel;
}

/* ---------------------------------------------------------------------------
   HUD render
   --------------------------------------------------------------------------- */
void savestates_render(s32 *br_y) {
    s32 px = 22;
    s32 py = 184;
    (void) br_y;
#if PRACTICE_ENABLE_HUD_REPOSITION
    px += gHudOffX[HE_SSMSG];
    py += gHudOffY[HE_SSMSG];
    if (gHudReposActive) {
        /* editor preview: sample popup, grabbable */
        if (gSavestatesEnabled) {
            pgfx_str(px, py, "SAVE");
            pgfx_int(px + gPgfxSP * 4 + 2, py, gSaveSlot + 1);
        }
        return;
    }
#endif
    if (sSlotTimer > 0) {
        pgfx_str(px, py, sSlotAction == 1 ? "SAVE" : "LOAD");
        pgfx_int(px + gPgfxSP * 4 + 2, py, sSlotShown + 1);
    }
    /* (the permanent S:/L: slot indicator was removed by request) */
}

/* 1 while the SAVE/LOAD slot flash is on screen — lets the idle fast-path in
   practice_main_render skip the whole render stack when nothing draws. */
s32 savestates_hud_active(void) {
    return sSlotTimer > 0;
}

#endif

#endif /* PRACTICE_ROM (VANILLA-PURE translation-unit gate) */
