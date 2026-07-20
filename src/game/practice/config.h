#ifndef PRACTICE_CONFIG_H
#define PRACTICE_CONFIG_H

/* PRACTICE_ROM comes from the Makefile (PRACTICE_ROM=0|1, default 1).
   =0 builds the byte-identical VANILLA base image (sha1 == baserom) that the
   practice features get patched onto. EVERY feature flag
   is forced off so no practice byte can leak into the base. */
#ifndef PRACTICE_ROM
#define PRACTICE_ROM 1   /* safety net for tools that compile without -D */
#endif

#if PRACTICE_ROM

// Master feature enable flags — set to 0 to compile out a module entirely
// DEBUG OFF: no USB traces in release builds (PI-bus lag when on).
#define PRACTICE_ENABLE_DEBUG         0
#define PRACTICE_ENABLE_TIMER         1
#define PRACTICE_ENABLE_MENU          1
#define PRACTICE_ENABLE_LEVEL_RESET   1
#define PRACTICE_ENABLE_STAR_WARP     1
#define PRACTICE_ENABLE_INPUT_DISPLAY 1
#define PRACTICE_ENABLE_FRAME_COUNTER 1
#define PRACTICE_ENABLE_SPEED_DISPLAY 0  /* superseded by VALUES */
#define PRACTICE_ENABLE_ANGLE_DISPLAY 0  /* superseded by VALUES */
#define PRACTICE_ENABLE_SAVESTATES    1
#define PRACTICE_ENABLE_HUD_CUSTOM    1
#define PRACTICE_ENABLE_MARIO_COLORS  1
#define PRACTICE_ENABLE_MISC_COLORS   1  /* CUSTOMIZE>MISC: star + coin colors */
#define PRACTICE_ENABLE_CAP_EMBLEM    1  /* CUSTOMIZE>MARIO>ALPHA: cap letter */
#define PRACTICE_ENABLE_DUST_DISPLAY  0  /* superseded by VALUES (values.c) */
#define PRACTICE_ENABLE_VALUES        1  /* unified VALUES tab */
#define PRACTICE_ENABLE_HUD_REPOSITION 1 /* drag&drop HUD layout editor (HUD tab) */
#define PRACTICE_ENABLE_SETTINGS      1  /* persistent settings in EEPROM-16K block 64+ */
#define PRACTICE_ENABLE_SOUND_MUTE    1  /* MUTE tab: selectively silence game sounds */
#define PRACTICE_ENABLE_GHOSTS        1  /* Phase 2: record/replay/race ghost system */

/* Ghost I/O backend default: 0 = SC64 (FatFs/SD), 1 = EMU. Runtime-overridable
   via the GHOSTS tab (gGhostBackend); this is only the boot default. */
#define GHOST_IO_BACKEND_DEFAULT      0

/* diagnosis kill-switch (normally 0): 1 = every per-frame practice entry
   returns immediately (layout identical, execution dead). Diagnosis only. */
#define PRACTICE_DIAG_KILL            0

/* Lag-bisect (normally 0): 1 = all per-frame UPDATES run normally, but the
   practice HUD draws NOTHING (no pgfx draw-calls into the display list). Isolates
   render-path cost vs CPU/hook cost. Measure lag externally (lag_probe.lua). */
#define PRACTICE_DIAG_NO_HUD          0

/* synctest (normally 0): drop the per-glyph gDPPipeSync to test whether Mupen's
   lag scales with PipeSync/command count. MUPEN-ONLY — PipeSync removal can
   freeze the real RDP. Measurement build only. */
#define PRACTICE_DIAG_NO_SYNC         0

/* HUD-INPASS: render the practice HUD elements INSIDE the vanilla HUD pass
   (end of practice_render_hud) instead of as a separate overlay frame at the
   end_master_display_list detour. The HUD pass already set a valid scissor, so
   pgfx_open_frame can skip its freeze-guard scissor — Usamune-style integrated
   HUD. A/B vs the separate-overlay path.
   dead end (only -2; RDP cost is primitive count, not frame setup) — off. */
#define PRACTICE_HUD_INPASS           0

/* RDP/CPU lag diagnosis (normally 0): per-frame deltas of the RDP HW
   performance counters (PIPE/BUF/TMEM busy @ 0xA410xxxx) + CPU COUNT + VI
   count as an on-screen overlay; a lag frame (>2 VIs) freezes its numbers.
   Measurement builds only -- the overlay itself costs a few texrects. */
#define PRACTICE_ENABLE_RDP_DIAG      0   /* RELEASE: 0. (=1 only for throwaway measurement builds — it adds 3 uncached MMIO reads + osGetCount brackets on the OBJ/SCENE critical path + a 9-chip perf-HUD every frame + forces the HUD render path to never idle.) */

#else /* PRACTICE_ROM == 0 — vanilla-pure base build */

#define PRACTICE_ENABLE_DEBUG         0
#define PRACTICE_ENABLE_TIMER         0
#define PRACTICE_ENABLE_MENU          0
#define PRACTICE_ENABLE_LEVEL_RESET   0
#define PRACTICE_ENABLE_STAR_WARP     0
#define PRACTICE_ENABLE_INPUT_DISPLAY 0
#define PRACTICE_ENABLE_FRAME_COUNTER 0
#define PRACTICE_ENABLE_SPEED_DISPLAY 0
#define PRACTICE_ENABLE_ANGLE_DISPLAY 0
#define PRACTICE_ENABLE_SAVESTATES    0
#define PRACTICE_ENABLE_HUD_CUSTOM    0
#define PRACTICE_ENABLE_MARIO_COLORS  0
#define PRACTICE_ENABLE_MISC_COLORS   0
#define PRACTICE_ENABLE_CAP_EMBLEM    0
#define PRACTICE_ENABLE_DUST_DISPLAY  0
#define PRACTICE_ENABLE_VALUES        0
#define PRACTICE_ENABLE_HUD_REPOSITION 0
#define PRACTICE_ENABLE_SETTINGS      0
#define PRACTICE_ENABLE_SOUND_MUTE    0
#define PRACTICE_ENABLE_GHOSTS        0
#define PRACTICE_DIAG_KILL            0
#define PRACTICE_DIAG_NO_HUD          0
#define PRACTICE_DIAG_NO_SYNC         0
#define PRACTICE_HUD_INPASS           0

#endif /* PRACTICE_ROM */

// Savestate slots available
#define PRACTICE_SAVESTATE_SLOTS 9

// Screen dimensions (N64: 320x240)
#define PRACTICE_SCREEN_W 320
#define PRACTICE_SCREEN_H 240

// Font glyph size in pixels (SM64 built-in font)
#define PRACTICE_GLYPH_W 16
#define PRACTICE_GLYPH_H 16

// Region-aware frame rate
#ifdef VERSION_EU
#define PRACTICE_FPS 25
#else
#define PRACTICE_FPS 30
#endif

#endif // PRACTICE_CONFIG_H
