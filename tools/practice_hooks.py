# practice_hooks.py — hook table for practice_patch.py
#
# Each entry patches EXACTLY ONE WORD in the vanilla image:
# sym: map symbol the site lives in (function name)
# off: byte offset of the word inside that function
# expect: the vanilla word that MUST be there (encoding from the pure
# build's disassembly) — the tool refuses to patch on mismatch
# kind: "jal" | "j" | "word"
# target: practice-segment symbol (for jal/j)
# word: raw word (for kind=="word")
#
# ENTRY-DETOUR sites patch words 0+1 of the victim: `j tramp` + nop; the
# trampoline (asm/practice_trampolines.s) executes the displaced originals.
#
# VERSIONS (JP port): the table below is the US table. JP differences
# live in JP_OVERRIDES at the bottom, keyed by (sym, us_off) — needed where
# the vanilla word is ADDRESS-BEARING (site-jal encodings, the play_sound
# lui/addiu pair) or where a call-site offset shifted. Values derived from
# the jp_pure build's objdump (tools/derive_jp_hooks.py regenerates them).
# practice_patch.py asks for get_hooks(version); the expect check still
# hard-verifies every word against the actual ROM, so a wrong/missing
# override can never ship silently.

NOP = 0x00000000

def detour(victim, w0_expect, w1_expect):
    return [
        dict(sym=victim, off=0, expect=w0_expect,
             kind="j", target="practice_tramp_" + victim),
        dict(sym=victim, off=4, expect=w1_expect,
             kind="word", word=NOP),
    ]

# FUNCTION REPLACEMENT: the victim's words 0+1 become `j target` + nop; the
# target is a full practice-segment copy of the function (vanilla body + the
# practice logic) that returns straight to the original caller via $ra.
def replace(victim, w0, w1, target):
    return [dict(sym=victim, off=0, expect=w0, kind="j", target=target),
            dict(sym=victim, off=4, expect=w1, kind="word", word=NOP)]

# GATE DETOUR: words 0+1 become `j practice_gtramp_<victim>` + nop; the
# trampoline calls a predicate with the victim's own arguments — non-zero
# SUPPRESSES the vanilla body (returns 0/void), zero re-enters victim+8.
def gate(victim, w0_expect, w1_expect):
    return [dict(sym=victim, off=0, expect=w0_expect,
                 kind="j", target="practice_gtramp_" + victim),
            dict(sym=victim, off=4, expect=w1_expect, kind="word", word=NOP)]

# SITE-JAL WRAP: ONE existing `jal X` inside the victim becomes
# `jal practice_wrap`; the wrap (src/game/practice/hook_shims.c) has X's
# exact signature, forwards the call and adds the former in-source hook.
# ABI-safe: a call site is a full ABI boundary. `off` comes from the pure
# build's disassembly; `expect` is the original jal encoding (target-exact).
def wrap(victim, off, expect, target):
    return [dict(sym=victim, off=off, expect=expect, kind="jal", target=target)]

HOOKS = []

# --: per-frame entry hooks (hardware-validated boot) ------
HOOKS += detour("audio_game_loop_tick",    0x27BDFFE8, 0xAFBF0014)  # practice_menu_audio_enforce
HOOKS += detour("level_script_execute",    0x27BDFFE8, 0xAFBF0014)  # practice_global_update
HOOKS += detour("end_master_display_list", 0x27BDFFE0, 0xAFBF0014)  # practice_render_hook
HOOKS += gate("draw_screen_borders",       0x27BDFFE0, 0x3C0E8034)  # practice_skip_screen_borders (M4.9: skip border FILL while racing)
HOOKS += gate("spawn_particle",            0x27BDFFE0, 0xAFBF0014)  # practice_race_particles_off (M4.9: no Mario dust in CONSOLE++ race)
HOOKS += gate("create_shadow_player",      0x27BDFF68, 0xAFBF004C)  # practice_race_shadow_off (M4.9: no Mario shadow in CONSOLE++ race)
# PERF: handle_vblank detour REMOVED — frame_counter_vblank is empty (real
# lag work runs once/loop in frame_counter_update via the level_script_execute
# detour). The empty per-VI cross-TU call cost 2-4x/frame in the interrupt path.

# --: level_update/mario per-frame function replacements --------
# (copies live in src/game/practice/engine_glue.c; expect words = the pure
# build's prologue addiu/sw — none of these starts with a branch/jump)
HOOKS += replace("basic_update",     0x27BDFFE8, 0xAFBF0014, "practice_basic_update")
HOOKS += replace("play_mode_normal", 0x27BDFFD8, 0xAFBF001C, "practice_play_mode_normal")
HOOKS += replace("update_level",     0x27BDFFE0, 0xAFBF0014, "practice_update_level")
# set_mario_action REMOVED — practice_set_mario_action is a 1:1 vanilla copy
# (no practice delta; the old timer_on_action hook is long gone). The replace only
# relocated a HOT 2-10x/frame function into the far practice segment = ~12 lag
# frames of pure I-cache cost for zero behaviour. Vanilla now stays cache-local.
# HOOKS += replace("set_mario_action", 0x27BDFFD8, 0xAFBF001C, "practice_set_mario_action")

# --a: warp/boot path replacements (engine_glue.c) ---------------
HOOKS += replace("init_level",             0x27BDFFD8, 0xAFBF001C, "practice_init_level")
HOOKS += replace("init_mario_after_warp",  0x27BDFFD8, 0xAFBF001C, "practice_init_mario_after_warp")
HOOKS += replace("warp_area",              0x27BDFFE8, 0xAFBF0014, "practice_warp_area")
HOOKS += replace("warp_level",             0x27BDFFE8, 0xAFBF0014, "practice_warp_level")
HOOKS += replace("initiate_painting_warp", 0x27BDFFD8, 0xAFBF001C, "practice_initiate_painting_warp")
HOOKS += replace("level_trigger_warp",     0x27BDFFD0, 0xAFBF0024, "practice_level_trigger_warp")
HOOKS += replace("load_level_init_text",   0x27BDFFD0, 0xAFBF001C, "practice_load_level_init_text")

# --b: render path replacements (hud_glue.c / render_glue.c) -----
HOOKS += replace("render_hud",  0x27BDFFE0, 0xAFBF0014, "practice_render_hud")
HOOKS += replace("render_game", 0x27BDFFC8, 0xAFBF001C, "practice_render_game")
HOOKS += replace("set_and_reset_transition_fade_timer",
                                        0x00042600, 0x00042603, "practice_set_and_reset_transition_fade_timer")
HOOKS += replace("render_textured_transition",
                                        0x27BDFF48, 0xAFBF002C, "practice_render_textured_transition")
HOOKS += replace("geo_wdw_set_initial_water_level",
                                        0x27BDFFF0, 0xAFA50014, "practice_geo_wdw_set_initial_water_level")
HOOKS += replace("geo_movtex_draw_water_regions",
                                        0x27BDFFB8, 0xAFBF0014, "practice_geo_movtex_draw_water_regions")

# --c: behavior / cutscene replacements (bhv_glue.c) -------------
HOOKS += replace("bhv_purple_switch_loop",         0x27BDFFE0, 0xAFBF0014, "practice_bhv_purple_switch_loop")
HOOKS += replace("bhv_hidden_star_trigger_loop",   0x27BDFFE0, 0xAFBF0014, "practice_bhv_hidden_star_trigger_loop")
HOOKS += replace("bhv_hidden_red_coin_star_init",  0x27BDFFC8, 0xAFBF002C, "practice_bhv_hidden_red_coin_star_init")
HOOKS += replace("bhv_mips_init",                  0x27BDFFE0, 0xAFBF0014, "practice_bhv_mips_init")
HOOKS += replace("bhv_racing_penguin_init",        0x27BDFFE8, 0xAFBF0014, "practice_bhv_racing_penguin_init")
HOOKS += replace("platform_on_track_act_wait_for_mario",
                                                           0x27BDFFE8, 0xAFBF0014, "practice_platform_on_track_act_wait_for_mario")
HOOKS += replace("wiggler_init_segments",          0x27BDFFC8, 0xAFBF0024, "practice_wiggler_init_segments")
HOOKS += replace("wiggler_update_segments",        0x27BDFFC0, 0xAFBF0014, "practice_wiggler_update_segments")
HOOKS += replace("bhv_toad_message_init",          0x27BDFFC8, 0xAFBF001C, "practice_bhv_toad_message_init")
HOOKS += replace("get_star_collection_dialog",     0x27BDFFF0, 0xAFA00008, "practice_get_star_collection_dialog")
HOOKS += replace("act_warp_door_spawn",            0x27BDFFE8, 0xAFBF0014, "practice_act_warp_door_spawn")
HOOKS += replace("check_wall_kick",                0x27BDFFE8, 0xAFBF0014, "practice_check_wall_kick")
HOOKS += replace("act_air_hit_wall",               0x27BDFFE8, 0xAFBF0014, "practice_act_air_hit_wall")
HOOKS += replace("exclamation_box_act_0",          0x27BDFFD8, 0xAFBF001C, "practice_exclamation_box_act_0")
HOOKS += replace("exclamation_box_act_1",          0x27BDFFD8, 0xAFBF001C, "practice_exclamation_box_act_1")

# --d: entry detours (hook_shims.c pre-hooks) --------------------
HOOKS += detour("thread3_main",               0x27BDFFD8, 0xAFBF001C)  # practice_thread3_entry_hook
HOOKS += detour("mario_process_interactions", 0x27BDFFD0, 0xAFBF001C)  # practice_tele_grace_tick
HOOKS += detour("interact_coin",              0x27BDFFE8, 0xAFBF0014)  # practice_coin_event_hook
# GHOST SOUNDS: PRE-hook on synthesis_execute (audio thread) doubles Mario SFX
# pitch. Prologue identical US+JP -> no JP override.
HOOKS += detour("synthesis_execute",          0x27BDFFC0, 0xAFB5002C)  # practice_ghost_pitch_enforce

# --e: early-return gates (hook_shims.c predicates) --------------
HOOKS += gate("play_sound",               0x3C068033, 0x24C62F44)  # practice_gate_play_sound
HOOKS += gate("seq_player_play_sequence", 0x27BDFFD8, 0xAFA40028)  # practice_gate_seq_env
HOOKS += gate("play_music",               0x27BDFFD0, 0xAFA40030)  # practice_gate_play_music
HOOKS += gate("play_secondary_music",     0x27BDFFD8, 0x3C028033)  # practice_gate_piranha_music
HOOKS += gate("bhv_manta_ray_init",       0x27BDFFE0, 0xAFBF0014)  # practice_gate_manta_init

# --g: libultra osEeprom* 16k replacements (eeprom_glue.c) -------
# (settings block lives at byte 512+; NEVER revert to 4k-only — sc64_save_type)
HOOKS += replace("osEepromProbe",     0x27BDFFE0, 0xAFBF0014, "practice_osEepromProbe")
HOOKS += replace("osEepromRead",      0x27BDFFC8, 0xAFA5003C, "practice_osEepromRead")
HOOKS += replace("osEepromWrite",     0x27BDFFC8, 0xAFA5003C, "practice_osEepromWrite")
HOOKS += replace("osEepromLongRead",  0x27BDFFC0, 0xAFA50044, "practice_osEepromLongRead")
HOOKS += replace("osEepromLongWrite", 0x27BDFFC0, 0xAFA50044, "practice_osEepromLongWrite")

# --f: site-jal wraps (hook_shims.c, one word per site) ----------
# offsets/encodings from the pure build's disassembly (tool re-verifies)
HOOKS += wrap("interact_star_or_key",       0x158, 0x0C09E711, "practice_collect_star_or_key")
HOOKS += wrap("interact_bully",             0x0BC, 0x0C0935CB, "practice_bounce_back_kill")
HOOKS += wrap("interact_hit_from_below",    0x064, 0x0C0935CB, "practice_bounce_back_kill")
HOOKS += wrap("interact_bounce_top",        0x064, 0x0C0935CB, "practice_bounce_back_kill")
HOOKS += wrap("interact_breakable",         0x048, 0x0C0935CB, "practice_bounce_back_box")
HOOKS += wrap("cap_switch_act_1",           0x04C, 0x0C0B2878, "practice_capswitch_sound")
HOOKS += wrap("bhv_blue_coin_switch_loop",  0x0CC, 0x0C0B2878, "practice_bluecoin_sound")
HOOKS += wrap("bhv_water_level_diamond_loop", 0x1DC, 0x0C0B2878, "practice_waterlevel_sound")
HOOKS += wrap("bowser_act_thrown",          0x0BC, 0x0C0AD7DB, "practice_bowser_mine_check")
HOOKS += wrap("bhv_collect_star_init",      0x034, 0x0C09E872, "practice_star_flags_for_model")
HOOKS += wrap("bhv_spawned_star_init",      0x070, 0x0C09E872, "practice_star_flags_for_model")
HOOKS += wrap("bhv_ukiki_cage_star_loop",   0x068, 0x0C09E872, "practice_star_flags_for_model")
HOOKS += wrap("spawn_default_star",         0x020, 0x0C0BCAA8, "practice_spawn_star_notify")

# ---------------------------------------------------------------------------
# JP overrides — generated by tools/derive_jp_hooks.py from the pure
# builds' objdumps (us_pure 9bef1128…, jp_pure 8a20a5c8…). All wrap OFFSETS
# are identical on JP; only the jal encodings (absolute callee addresses)
# and play_sound's displaced addiu immediate differ. play_sound's trampoline
# twin lives in asm/practice_trampolines.s (#ifdef VERSION_JP).
# ---------------------------------------------------------------------------
JP_OVERRIDES = {
    ("bhv_blue_coin_switch_loop", 0x0CC): dict(off=0x0CC, expect=0x0C0B25C0),
    ("bhv_collect_star_init", 0x034): dict(off=0x034, expect=0x0C09E706),
    ("bhv_spawned_star_init", 0x070): dict(off=0x070, expect=0x0C09E706),
    ("bhv_ukiki_cage_star_loop", 0x068): dict(off=0x068, expect=0x0C09E706),
    ("bhv_water_level_diamond_loop", 0x1DC): dict(off=0x1DC, expect=0x0C0B25C0),
    ("bowser_act_thrown", 0x0BC): dict(off=0x0BC, expect=0x0C0AD562),
    ("cap_switch_act_1", 0x04C): dict(off=0x04C, expect=0x0C0B25C0),
    ("interact_bounce_top", 0x064): dict(off=0x064, expect=0x0C093563),
    ("interact_breakable", 0x048): dict(off=0x048, expect=0x0C093563),
    ("interact_bully", 0x0BC): dict(off=0x0BC, expect=0x0C093563),
    ("interact_hit_from_below", 0x064): dict(off=0x064, expect=0x0C093563),
    ("interact_star_or_key", 0x158): dict(off=0x158, expect=0x0C09E5A5),
    ("play_secondary_music", 0x000): dict(off=0x000, expect=0x27BDFFE0),
    ("play_sound", 0x004): dict(off=0x004, expect=0x24C61E34),
    ("spawn_default_star", 0x020): dict(off=0x020, expect=0x0C0BC694),
}

def get_hooks(version="us"):
    """Version-resolved hook table. Unknown versions fail loudly — port the
       overrides (derive_jp_hooks.py) before building a new region."""
    if version == "us":
        return HOOKS
    if version != "jp":
        raise SystemExit("practice_hooks: no hook table for VERSION=" + version)
    out = []
    for h in HOOKS:
        ov = JP_OVERRIDES.get((h["sym"], h["off"]))
        if ov:
            h = dict(h, off=ov["off"], expect=ov["expect"])
        out.append(h)
    return out
