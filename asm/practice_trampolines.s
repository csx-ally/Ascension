// practice_trampolines — in-place hook glue.
//
// Each vanilla hook site is ONE patched word (a jal/j into one of these
// stubs, applied by tools/practice_patch.py per tools/practice_hooks.py).
// A PRE-hook trampoline must:
// 1. preserve the function-entry ABI state (a0-a3 + ra),
// 2. call the practice function,
// 3. execute the DISPLACED original word(s),
// 4. jump back behind the patch site.
//
// The displaced words and return targets are per-site constants — each
// trampoline is written explicitly in M4 (no generic macro can know them).
// Layout note: keep this object FIRST in the practice segment text together
// with practice_entry so the per-frame-hot stubs share few I-cache lines.
//
// Under PRACTICE_ROM=0 this object is unreferenced and discarded.

.set noat
.set noreorder

#include "macros.inc"

.section .text, "ax"

// ENTRY-DETOUR pattern: the tool patches the victim's words 0+1 to
// `j practice_tramp_<victim>` + nop. The trampoline preserves the entry ABI
// state (a0-a3 + ra), calls the practice function, then executes the two
// DISPLACED original prologue words (verified against the pure build by the
// tool) and continues at victim+8.

.macro PRACTICE_PRE_DETOUR victim, practice_fn, w0, w1
glabel practice_tramp_\victim
    addiu $sp, $sp, -0x28
    sw    $ra, 0x24($sp)
    sw    $a0, 0x10($sp)
    sw    $a1, 0x14($sp)
    sw    $a2, 0x18($sp)
    sw    $a3, 0x1C($sp)
    jal   \practice_fn
     nop
    lw    $a0, 0x10($sp)
    lw    $a1, 0x14($sp)
    lw    $a2, 0x18($sp)
    lw    $a3, 0x1C($sp)
    lw    $ra, 0x24($sp)
    addiu $sp, $sp, 0x28
    .word \w0                  /* displaced original word 0 */
    .word \w1                  /* displaced original word 1 */
    j     \victim + 8
     nop
.endm

// GATE-DETOUR pattern: like the PRE detour, but the practice function is a
// PREDICATE — a non-zero return SUPPRESSES the vanilla body completely (the
// trampoline returns 0/void straight to the caller); zero falls through into
// the displaced prologue + victim+8. Predicates receive the victim's a0-a3
// and may carry side effects (e.g. the manta despawn). Used for the former
// early-return source gates (play_sound mute, music suppress, STAGE manta).

.macro PRACTICE_GATE_DETOUR victim, pred_fn, w0, w1
glabel practice_gtramp_\victim
    addiu $sp, $sp, -0x28
    sw    $ra, 0x24($sp)
    sw    $a0, 0x10($sp)
    sw    $a1, 0x14($sp)
    sw    $a2, 0x18($sp)
    sw    $a3, 0x1C($sp)
    jal   \pred_fn
     nop
    lw    $a0, 0x10($sp)
    lw    $a1, 0x14($sp)
    lw    $a2, 0x18($sp)
    lw    $a3, 0x1C($sp)
    lw    $ra, 0x24($sp)
    bnez  $v0, 1f
     addiu $sp, $sp, 0x28      /* delay slot: frame released on BOTH paths */
    .word \w0                  /* displaced original word 0 */
    .word \w1                  /* displaced original word 1 */
    j     \victim + 8
     nop
1:
    jr    $ra                  /* suppressed: return to the original caller */
     li   $v0, 0               /* (0/FALSE for s32 victims, dead for voids) */
.endm

/* --: the per-frame entry hooks --------------------------------
   audio_enforce BEFORE audio_game_loop_tick (game_init loop order kept)
   global_update BEFORE level_script_execute (runs after controller read)
   render hook BEFORE end_master_display_list (between game + master end)
   vblank counter BEFORE handle_vblank (per-VI lag tracking) */

PRACTICE_PRE_DETOUR audio_game_loop_tick,    practice_menu_audio_enforce, 0x27BDFFE8, 0xAFBF0014
PRACTICE_PRE_DETOUR level_script_execute,    practice_global_update,      0x27BDFFE8, 0xAFBF0014
PRACTICE_PRE_DETOUR end_master_display_list, practice_render_hook,        0x27BDFFE0, 0xAFBF0014
/* M4.9 (Kaze byte-comp): suppress the black-border FILL while RACING (~10 KB/frame back).
   Predicate reads gGhostMode only -> boot-safe (border draws normally until a race). */
PRACTICE_GATE_DETOUR draw_screen_borders,    practice_skip_screen_borders, 0x27BDFFE0, 0x3C0E8034
/* kill the player Mario's DUST particles + ground SHADOW during a CONSOLE++ race
   (CONSOLE + FULL keep both; only CONSOLE++ trades them for frames). Both Mario-only. */
PRACTICE_GATE_DETOUR spawn_particle,         practice_race_particles_off, 0x27BDFFE0, 0xAFBF0014
PRACTICE_GATE_DETOUR create_shadow_player,   practice_race_shadow_off,     0x27BDFF68, 0xAFBF004C
/* PERF: handle_vblank detour removed — frame_counter_vblank was empty and
   fired every VI (2-4x/frame) in the interrupt path. See practice_hooks.py. */

/* --: boot/event entry hooks ------------------------------------
   thread3 init sc64_debug_init at thread3_main entry (former source call)
   tele grace BEFORE mario_process_interactions (teleporter re-warp guard)
   coin event BEFORE interact_coin (timer coin split, args = m/type/obj) */

PRACTICE_PRE_DETOUR thread3_main,             practice_thread3_entry_hook, 0x27BDFFD8, 0xAFBF001C
PRACTICE_PRE_DETOUR mario_process_interactions, practice_tele_grace_tick,  0x27BDFFD0, 0xAFBF001C
PRACTICE_PRE_DETOUR interact_coin,            practice_coin_event_hook,    0x27BDFFE8, 0xAFBF0014

/* ---- GHOST SOUNDS: double Mario's SFX pitch ------------------------------
   synthesis_execute (audio thread) runs right after update_game_sound and, in
   its body, calls process_sequences which reads each SFX channel's freqScale
   into the notes. The PRE hook forces Mario's banks to freqScale 2.0 first.
   US+JP prologue identical (no JP override needed). */
PRACTICE_PRE_DETOUR synthesis_execute,        practice_ghost_pitch_enforce, 0x27BDFFC0, 0xAFB5002C

/* --: early-return gates (former in-source `if (...) return`) --
   play_sound MUTE tab (suppress selected sounds at the source)
   seq ENV music-off mode suppresses ENV jingles
   play_music music-off mode suppresses background music starts
   manta init STAGE > DDD MANTA (despawn side effect in the predicate) */

/* play_sound's displaced words are ADDRESS-BEARING (lui/addiu of the static
   sound-request array) — the addiu immediate differs per version (JP
   port; values from the pure builds, re-derivable via derive_jp_hooks.py). */
#ifdef VERSION_JP
PRACTICE_GATE_DETOUR play_sound,               practice_gate_play_sound, 0x3C068033, 0x24C61E34
#else
PRACTICE_GATE_DETOUR play_sound,               practice_gate_play_sound, 0x3C068033, 0x24C62F44
#endif
PRACTICE_GATE_DETOUR seq_player_play_sequence, practice_gate_seq_env,      0x27BDFFD8, 0xAFA40028
PRACTICE_GATE_DETOUR play_music,               practice_gate_play_music,   0x27BDFFD0, 0xAFA40030
/* play_secondary_music: JP has a smaller stack frame prologue (-0x20) than US
   (-0x28); word1 (lui v0,0x8033) is identical. (JP port.) */
#ifdef VERSION_JP
PRACTICE_GATE_DETOUR play_secondary_music,     practice_gate_piranha_music, 0x27BDFFE0, 0x3C028033
#else
PRACTICE_GATE_DETOUR play_secondary_music,     practice_gate_piranha_music, 0x27BDFFD8, 0x3C028033
#endif
PRACTICE_GATE_DETOUR bhv_manta_ray_init,       practice_gate_manta_init,   0x27BDFFE0, 0xAFBF0014
