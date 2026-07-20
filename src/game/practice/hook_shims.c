#include "config.h"
#include "../../../include/seq_ids.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM

/* hook_shims.c
 *
 * Small practice-segment glue for the three light-weight hook classes:
 *
 *   1. SITE-JAL WRAPS — the patch tool swaps ONE existing `jal X` inside a
 *      vanilla function for `jal practice_*` (tools/practice_hooks.py,
 *      kind="jal" at sym+off). The wrap has X's exact signature, forwards the
 *      call and adds the former in-source hook. ABI-safe by construction: a
 *      call site is a full ABI boundary (only s-regs/sp live across it, $ra
 *      is clobbered by the original jal anyway, v0/v1 are forwarded).
 *
 *   2. ENTRY-DETOUR PRE-HOOKS — practice_tramp_* (asm/practice_trampolines.s)
 *      preserves a0-a3/$ra, calls these with the victim's own arguments,
 *      then re-executes the displaced prologue words.
 *
 *   3. GATE-DETOUR PREDICATES — practice_gtramp_* (same file) calls these
 *      with the victim's arguments; a non-zero return SUPPRESSES the vanilla
 *      function entirely (the trampoline returns 0/void straight to the
 *      caller), zero falls through into the unchanged vanilla body.
 */

#include <ultra64.h>
#include "../../../include/sm64.h"
#include "../../../include/object_fields.h"
#include "../../../include/object_constants.h"
#include "../../audio/external.h"
#include "../level_update.h"
#include "../area.h"
#include "../game_init.h"
#include "../save_file.h"
#include "../mario.h"
#include "../interaction.h"
#include "../spawn_sound.h"
#include "../object_list_processor.h"
#include "practice_main.h"
#include "sc64_debug.h"
#if PRACTICE_ENABLE_GHOSTS
#include "ghost.h"
#endif
#if PRACTICE_ENABLE_TIMER
#include "timer.h"
#endif
#if PRACTICE_ENABLE_MENU
#include "savefile_edit.h"
#endif
#if PRACTICE_ENABLE_MISC_COLORS
#include "misc_colors.h"
#endif
#if PRACTICE_ENABLE_SOUND_MUTE
#include "sound_mute.h"
#endif

/* vanilla symbols without header prototypes (all non-static) */
extern u8 sJustTeleported;                       /* interaction.c, de-static'd */
extern void bounce_back_from_attack(struct MarioState *m, u32 interaction);
extern s32 bowser_check_hit_mine(void);          /* behavior_actions.c (bowser.inc.c) */
extern struct Object *spawn_star(struct Object *star, f32 homeX, f32 homeY, f32 homeZ);

/* practice globals */
extern u8 gPracticeTeleGrace;                    /* practice_main.c */
extern s32 gPracticeSuppressLevelMusic;          /* practice_menu.c */
extern s32 gPracticeBlockPiranhaMusic;           /* level_reset.c */

/* ------------------------------------------------------------------------ */
/* 1. Entry-detour pre-hooks */
/* ------------------------------------------------------------------------ */

/* thread3_main entry: the former in-source sc64_debug_init call (an empty
   stub when PRACTICE_ENABLE_DEBUG=0, the IS-Viewer init when =1). */
void practice_thread3_entry_hook(void) {
    sc64_debug_init();
}

/* Practice: a reset/menu warp spawned Mario (possibly ON a teleporter) — arm
   the "just arrived" suppression the real teleport uses, so he doesn't warp
   straight back. The grace counter keeps it armed across the first frames
   where Mario's collision hasn't registered the warp object yet (otherwise
   the per-frame clear in mario_process_interactions' tail wipes the flag
   before it ever protects). (Moved 1:1 out of interaction.c.) */
void practice_mark_just_teleported(void) {
    sJustTeleported = TRUE;
    gPracticeTeleGrace = 10;
}

/* mario_process_interactions entry (pre-hook): re-arm sJustTeleported while
   the grace window is open. The vanilla tail clears the flag at the END of a
   frame when Mario is not touching a warp; this pre-hook re-arms it BEFORE
   the next frame's handlers read it, so the observable behaviour equals the
   old in-tail hook (the warp suppression holds through the spawn frames).
   m->marioObj->collidedObjInteractTypes is already valid at function entry
   (collision ran earlier in the frame) and is not modified by the handler
   loop (that loop consumes m->collidedObjInteractTypes, the MarioState copy). */
void practice_tele_grace_tick(struct MarioState *m) {
    if (gPracticeTeleGrace > 0) {
        /* hold the re-warp suppression across the WHOLE grace window —
           crucially incl. the hand-off frame where Mario's collision registers
           the warp for the FIRST time. The old code set sJustTeleported only in
           the not-touching branch; on that first-touch frame it fell into the
           else (grace=0, flag NOT set) while the previous frame's interaction
           tail had already cleared the flag -> the warp fired = the "instant
           re-warp" after a WARP-reset / savestate onto an unseen teleporter.
           Set the flag FIRST (every grace frame), THEN advance: on touch, hand
           off to the vanilla tail, which keeps the flag set while Mario stays on
           the warp, so it only re-warps once he walks off and back on. */
        sJustTeleported = TRUE;
        if (m->marioObj->collidedObjInteractTypes & INTERACT_WARP) {
            gPracticeTeleGrace = 0;        /* touched: hand off to the tail */
        } else {
            gPracticeTeleGrace--;          /* still spawning, not registered yet */
        }
    }
}

void practice_coin_event_hook(UNUSED struct MarioState *m, UNUSED u32 interactType,
                              UNUSED struct Object *obj) {
#if PRACTICE_ENABLE_TIMER
    /* coin colour by value: blue = 5, red = 2, yellow = 1 */
    if (obj->oDamageOrCoinValue >= 5) {
        timer_misc_event(MA_BLUECOIN);
    } else if (obj->oDamageOrCoinValue == 2) {
        timer_misc_event(MA_REDCOIN);
    } else {
        timer_misc_event(MA_COIN);
    }
#endif
}

/* ------------------------------------------------------------------------ */
/* 2. Site-jal wraps */
/* ------------------------------------------------------------------------ */

void practice_collect_star_or_key(s16 coinScore, s16 starIndex) {
#if PRACTICE_ENABLE_TIMER || PRACTICE_ENABLE_GHOSTS
    /* exact star-counter-increment frame = GRAB. usedObj is the star here
     * (interact_star_or_key sets it before this call); its NO_EXIT subtype tells
     * us a 100-coin / secret star, which must NOT stop the timer. */
    s32 noExit = 0;
    if (gMarioState != NULL && gMarioState->usedObj != NULL) {
        noExit = (gMarioState->usedObj->oInteractionSubtype & INT_SUBTYPE_NO_EXIT) != 0;
    }
#endif
#if PRACTICE_ENABLE_TIMER
    timer_notify_grab(noExit);
    timer_rta_notify_grab();   /* RTA timer: flash the grab time for 3 s */
#endif
#if PRACTICE_ENABLE_GHOSTS
    ghost_notify_star_grab(starIndex, noExit);   /* which star; noExit routes the race finish */
#endif
    save_file_collect_star_or_key(coinScore, starIndex);
}

/* interact_bully / interact_hit_from_below / interact_bounce_top:
   wraps `jal bounce_back_from_attack` — the attack at this site is a kill. */
void practice_bounce_back_kill(struct MarioState *m, u32 interaction) {
#if PRACTICE_ENABLE_TIMER
    timer_misc_event(MA_KILL);
#endif
    bounce_back_from_attack(m, interaction);
}

/* interact_breakable: wraps `jal bounce_back_from_attack` — box broken. */
void practice_bounce_back_box(struct MarioState *m, u32 interaction) {
#if PRACTICE_ENABLE_TIMER
    timer_misc_event(MA_BOX);
#endif
    bounce_back_from_attack(m, interaction);
}

/* cap_switch_act_1: wraps `jal cur_obj_play_sound_2` (activation sound). */
void practice_capswitch_sound(s32 soundMagic) {
#if PRACTICE_ENABLE_TIMER
    timer_misc_event(MA_CAPSWITCH);
#endif
    cur_obj_play_sound_2(soundMagic);
}

/* bhv_blue_coin_switch_loop: wraps `jal cur_obj_play_sound_2` (press sound). */
void practice_bluecoin_sound(s32 soundMagic) {
#if PRACTICE_ENABLE_TIMER
    timer_misc_event(MA_BCOINSW);
#endif
    cur_obj_play_sound_2(soundMagic);
}

/* bhv_water_level_diamond_loop: wraps `jal cur_obj_play_sound_2` (trigger). */
void practice_waterlevel_sound(s32 soundMagic) {
#if PRACTICE_ENABLE_TIMER
    timer_misc_event(MA_WATERREG);
#endif
    cur_obj_play_sound_2(soundMagic);
}

/* bowser_act_thrown: wraps `jal bowser_check_hit_mine` — a TRUE return at
   this site IS the "Bowser hit a mine" event (vanilla decrements health in
   the same branch). */
s32 practice_bowser_mine_check(void) {
    s32 hit = bowser_check_hit_mine();
#if PRACTICE_ENABLE_TIMER
    if (hit) { timer_misc_event(MA_BOWSERHIT); }
#endif
    return hit;
}

/* bhv_collect_star_init / bhv_spawned_star_init / bhv_ukiki_cage_star_loop:
   wraps `jal save_file_get_star_flags` at the MODEL-PICK sites only. The
   return value is exclusively &-tested against the star's bit to choose the
   transparent model — returning 0 while STARS=YELLOW forces the opaque
   (yellow) model, exactly like the former `&& !misc_colors_star_force_opaque`. */
u32 practice_star_flags_for_model(s32 fileIndex, s32 courseIndex) {
#if PRACTICE_ENABLE_MISC_COLORS
    if (misc_colors_star_force_opaque()) {
        return 0;
    }
#endif
    return save_file_get_star_flags(fileIndex, courseIndex);
}

/* spawn_default_star: wraps `jal spawn_star` — a default star spawn is the
   timer's STARSPAWN event (the red-coin/no-exit spawn helpers keep calling
   the unwrapped spawn_star). */
struct Object *practice_spawn_star_notify(struct Object *star, f32 homeX, f32 homeY, f32 homeZ) {
    return spawn_star(star, homeX, homeY, homeZ);
}

/* ------------------------------------------------------------------------ */
/* 3. Gate-detour predicates (non-zero return = suppress the vanilla body) */
/* ------------------------------------------------------------------------ */

/* play_sound gate: MUTE tab silences selected sounds at the source.
   (When SOUND_MUTE is compiled out the predicate just never suppresses.) */
s32 practice_gate_play_sound(s32 soundBits) {
#if PRACTICE_ENABLE_GHOSTS
    ghost_notify_sound(soundBits);   /* capture Mario's SFX while recording (race-ghost audio) */
#endif
#if PRACTICE_ENABLE_TIMER
    /* Act-selector confirm = the "let's-a-go" star sound (US/EU 0x7024..). JP has
     * no dedicated confirm sound and reuses the generic SOUND_MENU_STAR_SOUND
     * (0x701E), which also plays in star doors / the save menu / cutscenes -- so
     * this can false-fire on JP. timer_rta_notify_confirm defends against that
     * by only (re)starting on the 15 main courses (it's a no-op everywhere the
     * stray JP plays happen: castle / special courses). Match the upper 16 bits
     * only -- the runtime low bits (priority/flags) differ from the #define. */
#ifdef VERSION_JP
    if (((u32) soundBits & 0xFFFF0000u) == 0x701E0000u) { timer_rta_notify_confirm(); }
#else
    if (((u32) soundBits & 0xFFFF0000u) == 0x70240000u) { timer_rta_notify_confirm(); }
#endif
#endif
#if PRACTICE_ENABLE_SOUND_MUTE
    return practice_sound_muted((u32) soundBits);
#else
    return 0;
#endif
}

/* seq_player_play_sequence gate: in a music-off mode (SFX-only / NONE) block
   ENV jingles (star-collect, solve-puzzle, ...) at the source. */
s32 practice_gate_seq_env(u8 player) {
    return (player == SEQ_PLAYER_ENV && gPracticeSuppressLevelMusic);
}

/* play_secondary_music gate: block piranha plant from restarting the sleep
   lullaby after an L-reset. Gated here (not at seq_player_play_sequence) so
   begin_background_music_fade never runs and the level music volume is
   unaffected. Flag is set on L-reset, cleared on full level change. */
s32 practice_gate_piranha_music(u8 seqId) {
    return (seqId == SEQ_EVENT_PIRANHA_PLANT && gPracticeBlockPiranhaMusic);
}

/* play_music gate: when CUSTOMIZE > MUSIC silences music, block background
   music from ever starting (kills the level-load music at the source — no
   1-frame blip, no audio-thread race). */
s32 practice_gate_play_music(u8 player) {
    return (player == SEQ_PLAYER_LEVEL && gPracticeSuppressLevelMusic);
}

/* bhv_manta_ray_init gate (with the former hook's side effect):
   STAGE > DDD MANTA — the DDD script now spawns the manta on ALL acts; decide
   here whether to keep it. OFF = natural (present acts 2-6, gone on act 1).
   DESPAWN = gone everywhere. SPAWN = present including act 1. */
s32 practice_gate_manta_init(void) {
#if PRACTICE_ENABLE_MENU
    if (gStageDddManta == STAGE_DDDMANTA_DESPAWN
        || (gCurrActNum == 1 && gStageDddManta != STAGE_DDDMANTA_SPAWN)) {
        gCurrentObject->activeFlags = ACTIVE_FLAG_DEACTIVATED;
        return 1;
    }
#endif
    return 0;
}

#endif /* PRACTICE_ROM */
