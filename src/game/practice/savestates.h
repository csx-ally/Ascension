#ifndef PRACTICE_SAVESTATES_H
#define PRACTICE_SAVESTATES_H
#include "../../../include/types.h"
#include "../camera.h"

/* Standalone 1:1 camera snapshot — same field set the full savestate restores
   (savestate_apply_camera) minus the cutscene state. Used by the CUSTOM warp so the
   captured spot's camera STATE is reproduced (the cold-spawn default is wrong because
   the behind-Mario/radial camera yaw is stateful — it can only be restored, not
   recomputed). Applied at the reset_camera hook (engine_glue), i.e. BEFORE the first
   update_camera, so the stateful camera continues correctly through the spawn anim. */
typedef struct {
    struct Camera        camera;
    struct LakituState   lakituState;
    s16   camMovFlags;
    s16   sAreaYaw;
    s16   sModeOffsetYaw;
    s16   sCSideButtonYaw;
    s16   s8DirModeBaseYaw;
    s16   sSelectionFlags;
    s16   sStatusFlags;
    s16   sAreaYawChange;
    s16   sLakituDist;
    s16   sLakituPitch;
    s16   sCUpCameraPitch;
    s16   sBehindMarioSoundTimer;
    s16   sSpiralStairsYawOffset;
    s16   s8DirModeYawOffset;
    s16   sAvoidYawVel;
    s16   s2ndRotateFlags;
    s16   sCameraYawAfterDoorCutscene;
    u16   sCButtonsPressed;
    f32   sZoomAmount;
    f32   sZeroZoomDist;
    f32   sPanDistance;
    f32   sCannonYOffset;
    f32   gCameraZoomDist;
    Vec3f sCastleEntranceOffset;
    Vec3f sFixedModeBasePosition;
    s16   sYawSpeed;
    u32   sParTrackIndex;
    struct ModeTransitionInfo sModeInfo;
    struct CameraFOVStatus    sFOVState;
    struct CameraStoredInfo   sParTrackTransOff;
    struct TransitionInfo     sModeTransition;
    Vec3f sOldPosition;
    Vec3f sOldFocus;
    struct CameraStoredInfo   sCameraStoreCUp;
    s16   sCameraSoundFlags;
    u8    sFramesPaused;
} CameraSnapshot;

void cam_snapshot_save(CameraSnapshot *c);   /* copy live camera state into c */
void cam_snapshot_apply(CameraSnapshot *c);  /* restore c onto the live camera */
extern CameraSnapshot gCustomCam;            /* CUSTOM-warp snapshot (defined in practice_main.c) */

extern s32 gSavestatesEnabled;
extern s32 gSaveSlot;              /* 0-based — START writes here, DPAD-Right cycles */
extern s32 gLoadSlot;              /* 0-based — load method loads here, DPAD-Left cycles */
extern s32 gSavestateLoadMethod;   /* 0=DPAD-UP, 1=ALL-C */
extern s32 gSavestateFreeze;       /* 1 while load button held — physics paused */
extern s32 gSavestateSkipCamera;   /* 1 = a StartState restore leaves the camera alone (race: keep the player's aim) */

void savestates_update(void);
void savestates_render(s32 *br_y);
s32  savestates_hud_active(void);   /* 1 while the SAVE/LOAD flash is visible */
void savestate_write(s32 slot);
void savestate_load(s32 slot);
void savestates_on_level_reset(void);  /* clears all slots + resets slot cursors (called by level_reset.c) */
#if PRACTICE_ENABLE_GHOSTS
s32  ghost_startstate_save(void);      /* snapshot ghost StartState */
s32  ghost_startstate_load(s32 freshArea); /* restore ghost StartState. freshArea=1
                                          for warp-on-load: keep the freshly-loaded object
                                          pool, restore only Mario+camera+RNG (snapshot pool
                                          can't be slotted into a cold-warped area) */
void *ghost_startstate_ptr(void);      /* ghost StartState buffer (for .uhg serialize) */
u32  ghost_startstate_size(void);      /* sizeof(FullSaveState) */
#endif
#endif
