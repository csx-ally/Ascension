#include "config.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM

/* bhv_glue.c
 *
 * Replacement copies of the object-behavior / cutscene functions that carried
 * in-source practice hooks (STAGE overrides, timer events, crash guards).
 * The vanilla originals (behavior .inc.c files, mario_misc.c,
 * mario_actions_cutscene.c) are hook-free again; the patch pipeline redirects
 * each function's entry here (tools/practice_hooks.py, kind="j").
 * Copies are vanilla-true; switches are written as if/else chains
 * (jump-table guard, ).
 */

#include <ultra64.h>
#include "../../../include/sm64.h"
#include "../../../include/object_constants.h"
#include "../../../include/object_fields.h"
#include "../../../include/model_ids.h"
#include "../../../include/behavior_data.h"
#include "../../../include/dialog_ids.h"
#include "../../../include/course_table.h"
#include "../../../include/level_table.h"
#include "../../audio/external.h"
#include "../../engine/math_util.h"
#include "../level_update.h"
#include "../game_init.h"
#include "../area.h"
#include "../camera.h"
#include "../memory.h"
#include "../mario.h"
#include "../interaction.h"
#include "../save_file.h"
#include "../object_helpers.h"
#include "../object_list_processor.h"
#include "../spawn_sound.h"
#include "../spawn_object.h"
#include "practice_main.h"
#if PRACTICE_ENABLE_TIMER
#include "timer.h"
#endif
#if PRACTICE_ENABLE_MENU
#include "savefile_edit.h"
#endif
#if PRACTICE_ENABLE_MISC_COLORS
#include "misc_colors.h"
#endif
#if PRACTICE_ENABLE_VALUES
#include "values.h"
#endif

#define o gCurrentObject

/* vanilla symbols without header prototypes (all non-static / de-static'd) */
extern void spawn_orange_number(s8 bhvParam, s16 relX, s16 relY, s16 relZ);
extern void platform_on_track_reset(void);          /* de-static'd */
extern const struct Animation *const wiggler_seg5_anims_0500C874[];
extern void stop_and_set_height_to_floor(struct MarioState *m);

/* ------------------------------------------------------------------------ */
/* behavior_actions.c TU */
/* ------------------------------------------------------------------------ */

/* bhv_purple_switch_loop replacement (TIMER_EV_SWITCH on press; the dense
   vanilla switch(oAction) is an if/else chain here). */
void practice_bhv_purple_switch_loop(void) {
    UNUSED u8 filler[4];

    if (o->oAction == PURPLE_SWITCH_ACT_IDLE) {
        cur_obj_set_model(MODEL_PURPLE_SWITCH);
        cur_obj_scale(1.5f);
        if (gMarioObject->platform == o && !(gMarioStates[0].action & MARIO_UNKNOWN_13)) {
            if (lateral_dist_between_objects(o, gMarioObject) < 127.5) {
                o->oAction = PURPLE_SWITCH_ACT_PRESSED;
#if PRACTICE_ENABLE_TIMER
                timer_misc_event(MA_PURPLESWITCH);   /* flash the run time on the press frame */
#endif
            }
        }
    } else if (o->oAction == PURPLE_SWITCH_ACT_PRESSED) {
        cur_obj_scale_over_time(2, 3, 1.5f, 0.2f);
        if (o->oTimer == 3) {
            cur_obj_play_sound_2(SOUND_GENERAL2_PURPLE_SWITCH);
            o->oAction = PURPLE_SWITCH_ACT_TICKING;
            cur_obj_shake_screen(SHAKE_POS_SMALL);
#if ENABLE_RUMBLE
            queue_rumble_data(5, 80);
#endif
        }
    } else if (o->oAction == PURPLE_SWITCH_ACT_TICKING) {
        if (o->oBhvParams2ndByte != 0) {
            if (o->oBhvParams2ndByte == 1 && gMarioObject->platform != o) {
                o->oAction++;
            } else {
                if (o->oTimer < 360) {
                    play_sound(SOUND_GENERAL2_SWITCH_TICK_FAST, gGlobalSoundSource);
                } else {
                    play_sound(SOUND_GENERAL2_SWITCH_TICK_SLOW, gGlobalSoundSource);
                }
                if (o->oTimer > 400) {
                    o->oAction = PURPLE_SWITCH_ACT_WAIT_FOR_MARIO_TO_GET_OFF;
                }
            }
        }
    } else if (o->oAction == PURPLE_SWITCH_ACT_UNPRESSED) {
        cur_obj_scale_over_time(2, 3, 0.2f, 1.5f);
        if (o->oTimer == 3) {
            o->oAction = PURPLE_SWITCH_ACT_IDLE;
        }
    } else if (o->oAction == PURPLE_SWITCH_ACT_WAIT_FOR_MARIO_TO_GET_OFF) {
        if (!cur_obj_is_mario_on_platform()) {
            o->oAction = PURPLE_SWITCH_ACT_UNPRESSED;
        }
    }
}

/* ------------------------------------------------------------------------ */
/* obj_behaviors.c TU */
/* ------------------------------------------------------------------------ */

/* bhv_hidden_star_trigger_loop replacement (TIMER_EV_SECRET on collect). */
void practice_bhv_hidden_star_trigger_loop(void) {
    if (obj_check_if_collided_with_object(o, gMarioObject) == TRUE) {
        struct Object *hiddenStar = cur_obj_nearest_object_with_behavior(bhvHiddenStar);

        if (hiddenStar != NULL) {
            hiddenStar->oHiddenStarTriggerCounter++;
#if PRACTICE_ENABLE_TIMER
            timer_misc_event(MA_SECRET);
#endif

            if (hiddenStar->oHiddenStarTriggerCounter != 5) {
                spawn_orange_number(hiddenStar->oHiddenStarTriggerCounter, 0, 0, 0);
            }

#ifdef VERSION_JP
            play_sound(SOUND_MENU_STAR_SOUND, gGlobalSoundSource);
#else
            play_sound(SOUND_MENU_COLLECT_SECRET
                       + (((u8) hiddenStar->oHiddenStarTriggerCounter - 1) << 16), gGlobalSoundSource);
#endif
        }

        o->activeFlags = ACTIVE_FLAG_DEACTIVATED;
    }
}

/* bhv_hidden_red_coin_star_init replacement (DEFINE red-coin progress). */
void practice_bhv_hidden_red_coin_star_init(void) {
    s16 count;

    if (gCurrCourseNum != COURSE_JRB) {
        spawn_object(o, MODEL_TRANSPARENT_STAR, bhvRedCoinStarMarker);
    }

    count = count_objects_with_behavior(bhvRedCoin);
    if (count == 0) {
        struct Object *star = spawn_object_abs_with_rot(o, 0, MODEL_STAR, bhvStar,
                                                        o->oPosX, o->oPosY, o->oPosZ, 0, 0, 0);
        star->oBhvParams = o->oBhvParams;
        o->activeFlags = ACTIVE_FLAG_DEACTIVATED;
    }

    o->oHiddenStarTriggerCounter = 8 - count;

    /* Practice DEFINE: pre-load the red-coin progress (SAVEFILE -> DEFINE).
       Must happen HERE — this init runs after the level-load hook and would
       otherwise overwrite the configured value. */
    {
        extern s32 gDefRedOn;
        extern s32 gDefRedCount;
        if (gDefRedOn && count > 0) {
            o->oHiddenStarTriggerCounter = gDefRedCount;
        }
    }
}

/* bhv_mips_init replacement (STAGE > MIPS variant override). */
void practice_bhv_mips_init(void) {
    /* Retrieve star flags for Castle Secret Stars on current save file. */
    u8 starFlags = save_file_get_star_flags(gCurrSaveFileNum - 1, COURSE_NUM_TO_INDEX(COURSE_NONE));

#if PRACTICE_ENABLE_MENU
    /* STAGE > MIPS: force a specific MIPS variant (or none), bypassing the
       star-count / collected-flag gate that follows. */
    if (gStageMips == STAGE_MIPS_15) {
        o->oBhvParams2ndByte = MIPS_BP_15_STARS;
#ifndef VERSION_JP
        o->oMipsForwardVelocity = 40.0f;
#endif
    } else if (gStageMips == STAGE_MIPS_50) {
        o->oBhvParams2ndByte = MIPS_BP_50_STARS;
#ifndef VERSION_JP
        o->oMipsForwardVelocity = 45.0f;
#endif
    } else if (gStageMips == STAGE_MIPS_NONE) {
        o->activeFlags = ACTIVE_FLAG_DEACTIVATED;
    } else
    {
#endif
    /* If the player has >= 15 stars and hasn't collected first MIPS star... */
    if (save_file_get_total_star_count(gCurrSaveFileNum - 1, COURSE_MIN - 1, COURSE_MAX - 1) >= 15
        && !(starFlags & SAVE_FLAG_TO_STAR_FLAG(SAVE_FLAG_COLLECTED_MIPS_STAR_1))) {
        o->oBhvParams2ndByte = MIPS_BP_15_STARS;
#ifndef VERSION_JP
        o->oMipsForwardVelocity = 40.0f;
#endif
    }
    /* If the player has >= 50 stars and hasn't collected second MIPS star... */
    else if (save_file_get_total_star_count(gCurrSaveFileNum - 1, COURSE_MIN - 1, COURSE_MAX - 1) >= 50
             && !(starFlags & SAVE_FLAG_TO_STAR_FLAG(SAVE_FLAG_COLLECTED_MIPS_STAR_2))) {
        o->oBhvParams2ndByte = MIPS_BP_50_STARS;
#ifndef VERSION_JP
        o->oMipsForwardVelocity = 45.0f;
#endif
    } else {
        /* No MIPS stars are available, hide MIPS. */
        o->activeFlags = ACTIVE_FLAG_DEACTIVATED;
    }
#if PRACTICE_ENABLE_MENU
    }
#endif

    o->oInteractionSubtype = INT_SUBTYPE_HOLDABLE_NPC;

#ifndef VERSION_JP
    o->oGravity = 15.0f;
#else
    o->oGravity = 2.5f;
#endif
    o->oFriction = 0.89f;
    o->oBuoyancy = 1.2f;

    cur_obj_init_animation(0);
}

/* ------------------------------------------------------------------------ */
/* obj_behaviors_2.c TU */
/* ------------------------------------------------------------------------ */

/* bhv_racing_penguin_init replacement (STAGE > CCM PENGU size). */
void practice_bhv_racing_penguin_init(void) {
#if PRACTICE_ENABLE_MENU
    s32 makeBig = (gMarioState->numStars == 120);
    /* STAGE > CCM PENGU: force the small (normal) or big ("fat") penguin. */
    if (gStagePengu == STAGE_PENGU_BIG) {
        makeBig = TRUE;
    } else if (gStagePengu == STAGE_PENGU_SMALL) {
        makeBig = FALSE;
    }
    if (makeBig) {
#else
    if (gMarioState->numStars == 120) {
#endif
        cur_obj_scale(8.0f);
        o->header.gfx.scale[1] = 5.0f;
        o->oBhvParams2ndByte = RACING_PENGUIN_BP_FAT;
    }
}

/* platform_on_track_act_wait_for_mario replacement (TIMER_EV_CARPET). */
void practice_platform_on_track_act_wait_for_mario(void) {
    if (gMarioObject->platform == o) {
        if (o->oTimer > 20) {
            o->oAction = PLATFORM_ON_TRACK_ACT_MOVE_ALONG_TRACK;
        }
    } else {
        if (o->activeFlags & ACTIVE_FLAG_IN_DIFFERENT_ROOM) {
            platform_on_track_reset();
        }

        o->oTimer = 0;
    }
}

/* wiggler_init_segments replacement (health init = vanilla-US UB guard). */
void practice_wiggler_init_segments(void) {
    s32 i;
    struct ChainSegment *segments = mem_pool_alloc(gObjectMemoryPool, 4 * sizeof(struct ChainSegment));

    if (segments != NULL) {
        /* Each segment represents the global position and orientation of each
           object. Segment 0 represents the wiggler's head, and segment i>0
           represents body part i. */
        o->oWigglerSegments = segments;
        for (i = 0; i <= 3; i++) {
            chain_segment_init(segments + i);

            (segments + i)->posX = o->oPosX;
            (segments + i)->posY = o->oPosY;
            (segments + i)->posZ = o->oPosZ;

            (segments + i)->pitch = o->oFaceAnglePitch;
            (segments + i)->yaw = o->oFaceAngleYaw;
        }

        o->header.gfx.animInfo.animFrame = -1;

        /* Spawn each body part */
        for (i = 1; i <= 3; i++) {
            struct Object *bodyPart =
                spawn_object_relative(i, 0, 0, 0, o, MODEL_WIGGLER_BODY, bhvWigglerBody);
            if (bodyPart != NULL) {
                obj_init_animation_with_sound(bodyPart, wiggler_seg5_anims_0500C874, 0);
                bodyPart->header.gfx.animInfo.animFrame = (23 * i) % 26 - 1;
            }
        }

        o->oAction = WIGGLER_ACT_WALK;
        cur_obj_unhide();
    }

    /* practice: ALWAYS init health here (vanilla-US UB: first walk frame reads
       sWigglerSpeeds[2047] — in THIS build that memory is a NaN -> FPU crash,
       e.g. when spawning in the red-coin cave below the wiggler). */
    o->oHealth = 4;
}

/* local copy of obj_behaviors_2.c's file-static clamp helper (1:1) */
static s32 practice_clamp_s16(s16 *value, s16 minimum, s16 maximum) {
    if (*value <= minimum) {
        *value = minimum;
    } else if (*value >= maximum) {
        *value = maximum;
    } else {
        return FALSE;
    }

    return TRUE;
}

/* wiggler_update_segments replacement (atan2s(0,0) FPU crash guards). */
void practice_wiggler_update_segments(void) {
    struct ChainSegment *prevBodyPart;
    struct ChainSegment *bodyPart;
    f32 dx;
    f32 dy;
    f32 dz;
    s16 dpitch;
    s16 dyaw;
    f32 dxz;
    s32 i;
    f32 segmentLength = 35.0f * o->header.gfx.scale[0];

    for (i = 1; i <= 3; i++) {
        prevBodyPart = &o->oWigglerSegments[i - 1];
        bodyPart = &o->oWigglerSegments[i];

        dx = bodyPart->posX - prevBodyPart->posX;
        dy = bodyPart->posY - prevBodyPart->posY;
        dz = bodyPart->posZ - prevBodyPart->posZ;

        /* As the head turns, propagate this rotation backward if the difference
           is more than 45 degrees.
           Practice: guard atan2s(0, 0) — its table lookup divides 0/0 and
           raises an FPU exception (hard crash). Coincident segments happen on
           the first frames after a fresh spawn near the wiggler (custom cave
           warp / savestates); just keep the previous angles then. */
        if (dx != 0.0f || dz != 0.0f) {
            dyaw = atan2s(-dz, -dx) - prevBodyPart->yaw;
            practice_clamp_s16(&dyaw, -0x2000, 0x2000);
            bodyPart->yaw = prevBodyPart->yaw + dyaw;
        } else {
            bodyPart->yaw = prevBodyPart->yaw;
        }

        /* As the head tilts, propagate the tilt backward */
        dxz = sqrtf(dx * dx + dz * dz);
        if (dxz != 0.0f || dy != 0.0f) {
            dpitch = atan2s(dxz, dy) - prevBodyPart->pitch;
            practice_clamp_s16(&dpitch, -0x2000, 0x2000);
            bodyPart->pitch = prevBodyPart->pitch + dpitch;
        } else {
            bodyPart->pitch = prevBodyPart->pitch;
        }

        /* Set the body part's position relative to the previous body part's
           position, using the current body part's angles. This means that the
           head can rotate up to 45 degrees without the body moving */
        bodyPart->posY = segmentLength * sins(bodyPart->pitch) + prevBodyPart->posY;
        dxz = segmentLength * coss(bodyPart->pitch);
        bodyPart->posX = prevBodyPart->posX - dxz * sins(bodyPart->yaw);
        bodyPart->posZ = prevBodyPart->posZ - dxz * coss(bodyPart->yaw);
    }
}

/* ------------------------------------------------------------------------ */
/* mario_misc.c */
/* ------------------------------------------------------------------------ */

/* mario_misc.c's file-local toad constants (values identical) */
#define TOAD_STAR_1_REQUIREMENT 12
#define TOAD_STAR_2_REQUIREMENT 25
#define TOAD_STAR_3_REQUIREMENT 35
#define TOAD_STAR_1_DIALOG DIALOG_082
#define TOAD_STAR_2_DIALOG DIALOG_076
#define TOAD_STAR_3_DIALOG DIALOG_083
#define TOAD_STAR_1_DIALOG_AFTER DIALOG_154
#define TOAD_STAR_2_DIALOG_AFTER DIALOG_155
#define TOAD_STAR_3_DIALOG_AFTER DIALOG_156
#define TOAD_MESSAGE_FADED 0

/* bhv_toad_message_init replacement (STAGE > TOAD override; the vanilla
   switch(dialogID) is an if/else chain here). */
void practice_bhv_toad_message_init(void) {
    s32 saveFlags = save_file_get_flags();
    s32 starCount = save_file_get_total_star_count(gCurrSaveFileNum - 1, COURSE_MIN - 1, COURSE_MAX - 1);
    s32 dialogID = (gCurrentObject->oBhvParams >> 24) & 0xFF;
    s32 enoughStars = TRUE;

    if (dialogID == TOAD_STAR_1_DIALOG) {
        enoughStars = (starCount >= TOAD_STAR_1_REQUIREMENT);
        if (saveFlags & SAVE_FLAG_COLLECTED_TOAD_STAR_1) {
            dialogID = TOAD_STAR_1_DIALOG_AFTER;
        }
    } else if (dialogID == TOAD_STAR_2_DIALOG) {
        enoughStars = (starCount >= TOAD_STAR_2_REQUIREMENT);
        if (saveFlags & SAVE_FLAG_COLLECTED_TOAD_STAR_2) {
            dialogID = TOAD_STAR_2_DIALOG_AFTER;
        }
    } else if (dialogID == TOAD_STAR_3_DIALOG) {
        enoughStars = (starCount >= TOAD_STAR_3_REQUIREMENT);
        if (saveFlags & SAVE_FLAG_COLLECTED_TOAD_STAR_3) {
            dialogID = TOAD_STAR_3_DIALOG_AFTER;
        }
    }

#if PRACTICE_ENABLE_MENU
    /* STAGE > TOAD override: force the basement/upstairs toads present (giving
       their star) or gone, regardless of star count / collected flags. */
    if (gStageToad == STAGE_TOAD_SPAWN) {
        enoughStars = TRUE;
        dialogID = (gCurrentObject->oBhvParams >> 24) & 0xFF;   /* base give-star dialog */
    } else if (gStageToad == STAGE_TOAD_DESPAWN) {
        enoughStars = FALSE;
    }
#endif

    if (enoughStars) {
        gCurrentObject->oToadMessageDialogID = dialogID;
        gCurrentObject->oToadMessageRecentlyTalked = FALSE;
        gCurrentObject->oToadMessageState = TOAD_MESSAGE_FADED;
        gCurrentObject->oOpacity = 81;
    } else {
        obj_mark_for_deletion(gCurrentObject);
    }
}

/* ------------------------------------------------------------------------ */
/* mario_actions_cutscene.c */
/* ------------------------------------------------------------------------ */

/* mario_actions_cutscene.c's file-static milestone table (values identical) */
static u8 sPracticeStarsNeededForDialog[] = { 1, 3, 8, 30, 50, 70 };

/* get_star_collection_dialog replacement (STAGE > STAR TXT override). */
s32 practice_get_star_collection_dialog(struct MarioState *m) {
    s32 i;
    s32 dialogID = 0;
    s32 numStarsRequired;

    for (i = 0; i < (s32) ARRAY_COUNT(sPracticeStarsNeededForDialog); i++) {
        numStarsRequired = sPracticeStarsNeededForDialog[i];
        if (m->prevNumStarsForDialog < numStarsRequired && m->numStars >= numStarsRequired) {
            dialogID = i + DIALOG_141;
            break;
        }
    }

    m->prevNumStarsForDialog = m->numStars;
#if PRACTICE_ENABLE_MENU
    /* STAGE > STAR TXT: NORMAL = vanilla milestone behaviour; OFF = suppress
       every star-milestone textbox; 1..70 = force that milestone dialog (even
       for non-milestone stars, so it also fires on in-level collection). */
    if (gStageStarTxt == STAGE_STARTXT_OFF) {
        dialogID = 0;
    } else if (gStageStarTxt != STAGE_STARTXT_NORMAL) {
        dialogID = DIALOG_141 + (gStageStarTxt - 1);
    }
#endif
    return dialogID;
}

/* ------------------------------------------------------------------------ */
/* mario_actions_airborne.c */
/* ------------------------------------------------------------------------ */

/* check_wall_kick replacement (VALUES: report the wallkick frame 1..5). */
s32 practice_check_wall_kick(struct MarioState *m) {
    if ((m->input & INPUT_A_PRESSED) && m->wallKickTimer != 0 && m->prevAction == ACT_AIR_HIT_WALL) {
#if PRACTICE_ENABLE_VALUES
        /* wallKickTimer counts the 5-frame window down (5..1) -> frame 1..5. */
        values_wk_hit(6 - (s32) m->wallKickTimer);
#endif
        m->faceAngle[1] += 0x8000;
        return set_mario_action(m, ACT_WALL_KICK_AIR, 0);
    }

    return FALSE;
}

/* act_air_hit_wall replacement (VALUES: pre-bonk wallkick = frame 1).
   The vanilla tail famously misses its return statement and falls off with
   set_mario_animation's (nonzero) result in v0 — this copy returns that
   value EXPLICITLY, which is exactly the behaviour retail exhibits. */
s32 practice_act_air_hit_wall(struct MarioState *m) {
    if (m->heldObj != NULL) {
        mario_drop_held_object(m);
    }

    if (++(m->actionTimer) <= 2) {
        if (m->input & INPUT_A_PRESSED) {
#if PRACTICE_ENABLE_VALUES
            values_wk_hit(1);   /* earliest (pre-bonk) wallkick = frame 1 */
#endif
            m->vel[1] = 52.0f;
            m->faceAngle[1] += 0x8000;
            return set_mario_action(m, ACT_WALL_KICK_AIR, 0);
        }
    } else if (m->forwardVel >= 38.0f) {
        m->wallKickTimer = 5;
        if (m->vel[1] > 0.0f) {
            m->vel[1] = 0.0f;
        }

        m->particleFlags |= PARTICLE_VERTICAL_STAR;
        return set_mario_action(m, ACT_BACKWARD_AIR_KB, 0);
    } else {
        m->wallKickTimer = 5;
        if (m->vel[1] > 0.0f) {
            m->vel[1] = 0.0f;
        }

        if (m->forwardVel > 8.0f) {
            mario_set_forward_vel(m, -8.0f);
        }
        return set_mario_action(m, ACT_SOFT_BONK, 0);
    }

    /* vanilla's missing return, made explicit (see header comment) */
    return set_mario_animation(m, MARIO_ANIM_START_WALLKICK);
}

/* ------------------------------------------------------------------------ */
/* mario_actions_cutscene.c (act_warp_door_spawn) */
/* ------------------------------------------------------------------------ */
/* exclamation_box.inc.c TU */
/* ------------------------------------------------------------------------ */

/* Local copy of the static sCapSaveFlags from behavior_actions.c. */
static const u32 sPracCapSaveFlags[] = {
    SAVE_FLAG_HAVE_WING_CAP,
    SAVE_FLAG_HAVE_METAL_CAP,
    SAVE_FLAG_HAVE_VANISH_CAP,
};

/* exclamation_box_act_0 replacement: PRAC mode forces wing(0) + vanish(2)
   cap boxes active even when the save flag is cleared (e.g. inside TOTWC/VCUTM
   where stage_reapply clears the flag so the switch shows as unpressed).
   Metal cap box (1) remains inactive as in vanilla. */
void practice_exclamation_box_act_0(void) {
    if (o->oBhvParams2ndByte <= EXCLAMATION_BOX_BP_SPECIAL_CAP_END) {
        s32 active;
        o->oAnimState = o->oBhvParams2ndByte;
        active = (save_file_get_flags() & sPracCapSaveFlags[o->oBhvParams2ndByte])
              || ((o->oBhvParams >> 24) & 0xFF);
#if PRACTICE_ENABLE_MENU
        if (!active && gStageSwitch == STAGE_SWITCH_PRAC
                && o->oBhvParams2ndByte != EXCLAMATION_BOX_BP_METAL_CAP) {
            active = 1;
        }
#endif
        o->oAction = active ? 2 : 1;
    } else {
        o->oAnimState = EXCLAMATION_BOX_ANIM_STATE_DEFAULT;
        o->oAction = 2;
    }
}

/* exclamation_box_act_1 replacement: same PRAC override for the per-frame
   re-check that vanilla uses to catch a cap flag being set mid-run. */
void practice_exclamation_box_act_1(void) {
    s32 active;
    cur_obj_become_intangible();
    if (o->oTimer == 0) {
        spawn_object(o, MODEL_EXCLAMATION_POINT, bhvRotatingExclamationMark);
        cur_obj_set_model(MODEL_EXCLAMATION_BOX_OUTLINE);
    }
    active = (save_file_get_flags() & sPracCapSaveFlags[o->oBhvParams2ndByte])
          || ((o->oBhvParams >> 24) & 0xFF);
#if PRACTICE_ENABLE_MENU
    if (!active && gStageSwitch == STAGE_SWITCH_PRAC
            && o->oBhvParams2ndByte != EXCLAMATION_BOX_BP_METAL_CAP) {
        active = 1;
    }
#endif
    if (active) {
        o->oAction = 2;
        cur_obj_set_model(MODEL_EXCLAMATION_BOX);
    }
}

/* ------------------------------------------------------------------------ */

/* act_warp_door_spawn replacement (STAGE > TXT castle intro override). */
s32 practice_act_warp_door_spawn(struct MarioState *m) {
    if (m->actionState == 0) {
        m->actionState = 1;
        if (m->actionArg & 1) {
            m->usedObj->oInteractStatus = INT_STATUS_UNK18;
        } else {
            m->usedObj->oInteractStatus = INT_STATUS_UNK19;
        }
    } else if (m->usedObj->oAction == 0) {
        s32 showCastle = (gNeverEnteredCastle == TRUE);
#if PRACTICE_ENABLE_MENU
        /* STAGE > TXT: the castle "Bowser took the stars" intro (main door). */
        if (gStageTxt == STAGE_TXT_ALWAYS) showCastle = TRUE;
        else if (gStageTxt == STAGE_TXT_NONE) showCastle = FALSE;
#endif
        if (showCastle && gCurrLevelNum == LEVEL_CASTLE) {
            set_mario_action(m, ACT_READING_AUTOMATIC_DIALOG, DIALOG_021);
        } else {
            set_mario_action(m, ACT_IDLE, 0);
        }
    }
    set_mario_animation(m, MARIO_ANIM_FIRST_PERSON);
    stop_and_set_height_to_floor(m);
    return FALSE;
}

#endif /* PRACTICE_ROM */
