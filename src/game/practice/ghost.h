#ifndef PRACTICE_GHOST_H
#define PRACTICE_GHOST_H

#include "../../../include/types.h"

/* ---------------------------------------------------------------------------
   Ghost System (Phase 2) — record your own runs, then REPLAY (1:1 re-sim) or
   RACE (render-only overlay). Full design in the sm64/ghost docs.

   M0 = scaffolding only: build flag, settings, GHOSTS menu tab, RAM-region
   map, and the state-machine skeleton. No capture/replay/render yet (M1+).

   IRON RULES:
     - No vanilla-engine edits — trampoline/shim/polling only.
     - Timer code is READ-ONLY.
     - Ghost code/BSS lives in the Practice/Expansion segment (never bump
       SEG_ENGINE). Big buffers sit on a fixed base in the free Expansion-RAM
       region below SAVESTATE_EXP_BASE.
     - Everything lag-optimised: 0 render cost while recording; minimal
       per-frame work; SD I/O only at menu/stop points (M3+).
   --------------------------------------------------------------------------- */

/* --- Master state machine (ghost.c) --------------------------------------- */
#define GHOST_IDLE        0   /* nothing running */
#define GHOST_RECORDING   1   /* capturing the live run */
#define GHOST_REPLAY_LOAD 2   /* warp + restore StartState */
#define GHOST_REPLAYING   3   /* input-injection re-sim */
#define GHOST_RACE_SETUP  4   /* warp + load Xform stream */
#define GHOST_RACING      5   /* render-only ghost overlay */

/* --- Settings enums (persisted, append-only — see practice_settings.c) ----- */
#define GHOST_SAVE_MANUAL  0  /* A/B popup after a run */
#define GHOST_SAVE_ALWAYS  1  /* autosave .uhg on every stop */

/* RACE RENDER presets (player = the live Mario; "particles" = his dust/dirt/etc.,
   "shadow" = his ground shadow — both gated at the source, see engine_glue.c). */
#define GHOST_RENDER_CONSOLE   0  /* 2D billboard | player shadow ON | particles ON (default) */
#define GHOST_RENDER_FULL      1  /* full 3D Mario geo + blue vanish-dither look */
#define GHOST_RENDER_CONSOLEPP 2  /* 2D billboard | player shadow OFF | particles OFF (cheapest) */
#define GHOST_RENDER_COUNT     3

/* Which presets render the cheap 2D billboard vs the full 3D Mario geo. */
#define GHOST_RENDER_IS_BILLBOARD(m) ((m) == GHOST_RENDER_CONSOLE || (m) == GHOST_RENDER_CONSOLEPP)
#define GHOST_RENDER_IS_FULLGEO(m)   ((m) == GHOST_RENDER_FULL)

/* REPLAY RENDER (a replay re-sims YOUR run on the live blue Mario; there's no
   2nd puppet, so this just toggles the player's shadow + particles). FULL = the
   normal look; CONSOLE = same Mario model but NO ground shadow and NO particles
   (dust/dirt/etc.) — gated at the source in engine_glue.c. */
#define GHOST_REPLAY_RENDER_FULL    0  /* normal: shadow ON, particles ON (default) */
#define GHOST_REPLAY_RENDER_CONSOLE 1  /* same model, shadow OFF, particles OFF */
#define GHOST_REPLAY_RENDER_COUNT   2

#define GHOST_BACKEND_SC64 0
#define GHOST_BACKEND_EMU  1

/* --- Persisted settings globals (defined in ghost.c) ---------------------- */
extern s32 gGhostsEnabled;    /* master on/off */
extern s32 gGhostRecordOn;    /* RECORD GHOST sub-toggle (gates recording) */
extern s32 gGhostSaveMode;    /* GHOST_SAVE_*                                 */
extern s32 gGhostRaceRender;  /* GHOST_RENDER_*                              */
extern s32 gGhostFullTransp;  /* Bug#2: FULL race-puppet transparency 0..224 */
extern s32 gGhostReplayRender;/* GHOST_REPLAY_RENDER_*                       */
extern s32 gGhostBackend;     /* GHOST_BACKEND_*                            */
extern s32 gGhostSoundPitch;  /* GHOST SOUNDS mode: 0 NORMAL, 1 PITCH (2x), 2 OFF (mute);
                                 applies to the replay re-sim AND the synthesized race ghost sounds */
/* Audio-thread hook (PRE-detour on synthesis_execute, runs right after
   update_game_sound + before process_sequences reads channel freqScale):
   double Mario's SFX pitch (banks ACTION/MOVING/VOICE) when GHOST SOUNDS=PITCH. */
void practice_ghost_pitch_enforce(void);
extern s32 gGhostHud;         /* G-HUD master on/off (gates the rows below) */
extern s32 gGTimer;           /* G-HUD: ghost time */
extern s32 gGLag;             /* G-HUD: ghost lag frames */
extern s32 gGSpeed;           /* G-HUD: ghost speed */
extern s32 gGWKFrames;        /* G-HUD: ghost wallkick frame */
/* GMISCT (ghost misc-timer events): a per-action display list mirroring the
   TIMER > MISC TIMER page. gGhostMiscAll = ALL convenience toggle; the
   per-action array is indexed by the MA_* ids from timer.h (size MA_COUNT). */
extern s32 gGhostMiscAll;
extern s32 gGhostMiscAct[];

/* M3 SD self-test result for the overlay (0 = not run; SC64_SD_TEST_* codes). */
extern s32 gGhostSdStatus;
/* M3 FAT32 mount/list test: -2 not run, -1 mount/list fail, >=0 root entry count */
extern s32 gGhostFsCount;
/* M3 FAT32 write self-test: 0 not run, 1 OK, 2-5 fail codes (gfs_selftest_write) */
extern s32 gGhostWrStatus;
/* M3 .uhg save/load results: 99 not run, 0 OK, <0 fail */
extern s32 gGhostSaveRes;
extern s32 gGhostLoadRes;
/* EMU PJ64 plugin-bridge mailbox state (async ghost + settings I/O) */
extern s32 gMbxState;         /* 0 idle, 1 waiting for the DLL */
extern s32 gMbxResult;        /* 99 none, 0 DONE, -1 ERR, -2 timeout */
extern s32 gMbxCmd;           /* last submitted GMBX_CMD_*                    */
extern u32 gMbxLoadLen;       /* LOAD: bytes read back */
void ghost_mbx_submit(u32 cmd, u32 dataPhys, u32 dataLen);
void ghost_mbx_tick(void);
void ghost_mbx_load(const char *name);   /* EMU async LOAD by filename */
s32  ghost_file_delete(const char *name);/* SD: delete a ghost .uhg by leaf name */
void ghost_mbx_delete(const char *name); /* EMU async DELETE by filename */
s32  ghost_file_load_finish(u32 len);    /* parse a .uhg already in the buffer */
volatile struct GhostMbx_s *ghost_mbx_ptr(void);   /* mailbox for browser LIST */

/* ---------------------------------------------------------------------------
   Ghost RAM region — fixed base inside the free Expansion-RAM block
   (0x80436910 .. 0x80680000, ~2.29 MB; map in). Big
   buffers live here so their addresses are stable and independent of BSS
   growth, and never collide with the savestate slots at SAVESTATE_EXP_BASE
   (0x80680000). The buffers are wired up in M1; the map is reserved now.
   --------------------------------------------------------------------------- */
#define GHOST_BASE            0x80540000
#define GHOST_OFF_REC_INPUT   0x000000   /*  64 KB live input stream (16384*4) */
#define GHOST_OFF_REC_XFORM   0x010000   /* 384 KB live xform stream (16384*24)*/
#define GHOST_OFF_STARTSTATE  0x070000   /* 176 KB FullSaveState @rec start */
#define GHOST_OFF_PLAYBACK    0x09B000   /* 512 KB loaded .uhg (replay/race) */
#define GHOST_OFF_ANIMBUF     0x11B000   /*  16 KB 2nd Mario anim buffer (race) — sized
                                            to match the engine's main_pool_alloc(0x4000)
                                            for gMarioAnimsMemAlloc = the max single Mario
                                            animation. 4 KB would overflow on big anims. */
#define GHOST_OFF_SCRATCH     0x11F000   /*  24 KB FatFs workarea */
#define GHOST_OFF_CRC         0x125000   /*  64 KB per-frame desync hash (16384*4)*/
#define GHOST_OFF_AREAEVT     0x135000   /*   8 KB area-change events (1024*8, M4.0)*/
#define GHOST_OFF_SNDEVT      0x137000   /*  16 KB Mario sound events (2048*8) — replay
                                            the run's real SFX on the race ghost */
#define GHOST_END             (GHOST_BASE + 0x13B000)  /* 0x8067B000 < 0x80680000 */
#define GHOST_STARTSTATE_SIZE 0x02B000   /* room for one full FullSaveState */

/* Max frames a single recording holds (16384 ≈ 9.1 min @30fps). The input and
   transform stream buffers are sized exactly for this. */
#define GHOST_REC_MAX_FRAMES  16384

/* --- Per-frame record structs (kept byte-tight; sizes are load-bearing for the
   fixed buffer sizing above — see the compile-time guards in ghost.c) -------- */
typedef struct {
    s8  rawStickX;   /* gPlayer1Controller->rawStickX (fits s8: -80..80) */
    s8  rawStickY;
    u16 buttonDown;  /* full button mask */
} GhostInput;        /* 4 B */

typedef struct {
    f32 pos[3];      /* gMarioState->pos */
    s16 faceYaw;     /* marioObj->header.gfx.angle[1] */
    s16 animID;      /* marioObj->header.gfx.animInfo.animID */
    s16 animFrame;   /* marioObj->header.gfx.animInfo.animFrame */
    u8  flags;       /* bit0 cutscene/textbox … (filled in M4 render) */
    u8  fadeOpacity; /* m->fadeWarpOpacity — replays the teleport/warp fade visual */
    u32 action;      /* gMarioState->action */
} GhostXform;        /* 24 B */

/* Per-recording AREA-change events: one entry each time the ghost's
   (level, area) changes during the run, tagged with the rec-frame index at which
   the new area first holds. Tiny + sparse — a run crosses only a handful of
   sub-area boundaries — so the race render/area-gate + puppet advance look the
   ghost's area up by a short linear scan instead of paying a byte per frame. */
typedef struct {
    u32 frame;       /* rec-frame index where (level,area) below first hold */
    u16 level;       /* gCurrLevelNum at that frame */
    u16 area;        /* gCurrAreaIndex at that frame */
} GhostAreaEvt;      /* 8 B */
#define GHOST_AREAEVT_MAX 1024   /* >> any real run's sub-area-crossing count */

/* Per-recording Mario SOUND events: one entry each time the run played a Mario-bank
   SFX (ACTION/MOVING/VOICE, captured at the play_sound source), tagged with the
   rec-frame. Lets the RENDER-ONLY race ghost replay the run's REAL sounds (footsteps,
   jumps, damage, grabs, …) at its position — the puppet has no sim to make them. */
typedef struct {
    u32 frame;       /* rec-frame index the SFX played on */
    u32 bits;        /* the play_sound soundBits */
} GhostSndEvt;       /* 8 B */
#define GHOST_SNDEVT_MAX 2048    /* run drops further SFX past this (graceful) */

/* Live recording buffers (fixed addresses, zero BSS cost). */
#define gGhostInput  ((GhostInput *)(GHOST_BASE + GHOST_OFF_REC_INPUT))
#define gGhostXform  ((GhostXform *)(GHOST_BASE + GHOST_OFF_REC_XFORM))
#define gGhostCrc    ((u32 *)(GHOST_BASE + GHOST_OFF_CRC))   /* per-frame state hash */
#define gGhostAreaEvt ((GhostAreaEvt *)(GHOST_BASE + GHOST_OFF_AREAEVT)) /* M4.0 area events */
#define gGhostSndEvt  ((GhostSndEvt *)(GHOST_BASE + GHOST_OFF_SNDEVT))   /* Mario sound events */

/* PARALLEL race-record buffers — YOUR live run captured WHILE you race a
   FILE ghost, so it can be saved as a new .uhg afterwards. They mirror the four live
   streams but live in the clear Expansion-RAM gap BELOW GHOST_BASE (the practice
   segment ends ~0x8044a530; GHOST_GROUP0_COPY sits at 0x80500000), so the OPPONENT's
   working copy in gGhostXform/gGhostAreaEvt/gGhostSndEvt — which the race puppet reads
   from each frame — stays completely untouched (the HW-verified race read path is
   unchanged). Layout (base 0x80450000): xform 384K, input 64K, area 8K, snd 16K =
   472 KB, ending 0x804D6000 < GHOST_GROUP0_COPY 0x80500000. Your run's startstate is
   the loaded one you spawned from (ghost_startstate_ptr), so no 2nd startstate copy.
   Base 0x80460000 sits clear above the practice .noload end (~0x8044c3d0 — verify in
   sm64.us.map; ~78 KB margin) and below GHOST_GROUP0_COPY. */
#define GHOST_RACEREC_BASE  0x80460000
#define gGhostXform2   ((GhostXform *)  (GHOST_RACEREC_BASE + 0x000000)) /* 384K 16384*24 */
#define gGhostInput2   ((GhostInput *)  (GHOST_RACEREC_BASE + 0x060000)) /*  64K 16384*4 */
#define gGhostAreaEvt2 ((GhostAreaEvt *)(GHOST_RACEREC_BASE + 0x070000)) /*   8K */
#define gGhostSndEvt2  ((GhostSndEvt *) (GHOST_RACEREC_BASE + 0x072000)) /*  16K -> 0x76000 */

/* Online ghost-BROWSER arrays (sGB[]/sGBview[] in practice_menu.c). The race-record
   buffers above end at 0x804D6000; GHOST_GROUP0_COPY begins at 0x80500000. That 168 KB
   gap is free whenever the menu browser is open (no race running), so the parsed browse
   list lives here instead of the practice .noload BSS — which keeps that segment from
   growing up into the fixed race buffers at 0x80460000, and lets the online list hold
   far more than the old 64. Usage: 512*sizeof(GBrowse) (~20K) + 512*4 (~2K). */
#define GHOST_BROWSE_BASE   0x804D6000

/* 2nd-Mario animation DMA target: the race puppet's own anim buffer, so
   set_mario_animation's shared gMarioAnimsBuf is never clobbered by the ghost. */
#define gGhostAnimBuf ((void *)(GHOST_BASE + GHOST_OFF_ANIMBUF))

/* Race ghost COLOUR: a tinted COPY of group0 (segment 0x04 — the shared
   Mario model data) with the 6 light groups patched to GHOST_TINT dark-blue. The
   ghost's render is segment-remapped (gsSPSegment, RSP-execution-time) to this copy
   ONLY within its transparent bucket, so the ghost draws dark-blue while the live
   Mario keeps the player's colours (impossible via the shared lights alone — the
   model DLs reference them at execution time). SIZE = group0's DECOMPRESSED size
   (MIO0 header: 0x35378 ≈ 213 KB — NOT the 0x13260 compressed size; copying only
   the compressed size left the ghost reading garbage past the copy -> RDP hang).
   Lives in free Expansion RAM below GHOST_BASE: 0x80500000+0x35378=0x80535378 <
   GHOST_BASE 0x80540000, and the practice segment ends ~0x8044a530 (verified). */
#define GHOST_GROUP0_COPY  0x80500000
#define GHOST_GROUP0_SIZE  0x35378
#define gGhostGroup0Copy   ((u8 *)GHOST_GROUP0_COPY)

/* Playback / file-staging buffer (also used to load a .uhg from SD). */
#define gGhostPlayback     ((u8 *)(GHOST_BASE + GHOST_OFF_PLAYBACK))
#define GHOST_PLAYBACK_CAP 0x80000   /* 512 KB */

/* SD layout: ghosts live in a PER-REGION dir so US/JP libraries never mix on the
   card (8.3 names, FAT32). US -> /AGHOSTU/, JP -> /AGHOSTJ/, EU -> /AGHOSTE/.
   The folder is created on demand by the first save (gfs_write_file -> gfs_mkdir_p
   on the parent path), so a blank card just grows the right one for the ROM you
   booted. The browser only ever lists GHOST_DIR_ABS for the running region, AND
   re-checks each .uhg's header region (a foreign ghost dropped into the wrong
   folder by hand is still skipped — see ghost_browse_open). */

/* ROM-region tag — stored in the .uhg header so a wrong-version ghost is REFUSED
   on load (the recorded object pool holds per-ROM behavior pointers that would
   crash on a different version). GHOST_DIR_ABS is the absolute per-region ghost
   directory (no trailing slash); GHOST_DIR is the bare 8.3 name. */
#if defined(VERSION_JP)
#define GHOST_REGION     1
#define GHOST_REGION_STR "JP"
#define GHOST_DIR        "AGHOSTJ"
#define GHOST_DIR_ABS    "/AGHOSTJ"
#define GHOST_LAST_PATH  "/AGHOSTJ/JP_LAST.UHG"
#elif defined(VERSION_EU)
#define GHOST_REGION     2
#define GHOST_REGION_STR "EU"
#define GHOST_DIR        "AGHOSTE"
#define GHOST_DIR_ABS    "/AGHOSTE"
#define GHOST_LAST_PATH  "/AGHOSTE/EU_LAST.UHG"
#else   /* US (default; SH/CN fall here too) */
#define GHOST_REGION     0
#define GHOST_REGION_STR "US"
#define GHOST_DIR        "AGHOSTU"
#define GHOST_DIR_ABS    "/AGHOSTU"
#define GHOST_LAST_PATH  "/AGHOSTU/US_LAST.UHG"
#endif

/* Number of STAGE settings snapshotted into a ghost so it re-simulates in the
   exact world it was recorded in (Pengu/Mips/Ttc/Wdw/Cannon/Switch/Moat/Toad/
   DddSub/DddManta/JrbMist/StarTxt/Txt). Order is fixed by sStagePtrs[] in
   savefile_edit.c — append only. */
#define GHOST_STAGE_N 13

/* Bytes reserved for the active SaveFile snapshot in the .uhg (sizeof(struct
   SaveFile) ≈ 56; the compile-check in savefile_edit.c enforces the fit). The
   ghost's savefile (star flags etc.) is swapped in for the replay so a star grab
   re-reads the ghost's star count, not the loader's — keeps the star-milestone
   textbox + re-grab behaviour identical to the recording. */
#define GHOST_SAVEFILE_MAX 64

/* .uhg header flags (GhostHeader.flags, was pad0; old ghosts = 0). */
#define GHOST_FLAG_CAMFREE 0x01   /* recorded with the spawn-cutscene camera FREED at frame 0
                                     (a race recording) -> the replay must free it too, else the
                                     run's early C-button camera inputs get swallowed by the cutscene */

/* .uhg file header. Streams follow contiguously: StartState, Input, Xform. */
#define GHOST_MAGIC 0x55484731u   /* 'UHG1' */
#define GHOST_FMT_VER 11          /* v11: GRABX timing collapsed to XCAM in the header (ghosts carry only GRAB/XCAM). Invalidates all older ghosts -> must be re-recorded. */
typedef struct {
    u32 magic;       /* 0 'UHG1' */
    u16 ver;         /* 4 */
    u16 stars;       /* 6 grabbed-star bitmask: bit0-5=acts1-6, bit6=100coin, bit7=pipe */
    u32 frameCount;  /* 8 */
    u32 startLen;    /* 12 sizeof(FullSaveState) — build-compat check */
    u32 inputLen;    /* 16 */
    u32 xformLen;    /* 20 */
    u8  level;       /* 24 gCurrLevelNum (warp target) */
    u8  area;        /* 25 gCurrAreaIndex */
    u8  act;         /* 26 gCurrActNum */
    u8  course;      /* 27 gCurrCourseNum */
    s16 entryNode;   /* 28 gPracticeEntryNode */
    s16 entryArg;    /* 30 gPracticeEntryArg */
    u16 timeFrames;  /* 32 end time (display) */
    u8  method;      /* 34 gTimerStopMode */
    u8  region;      /* 35 GHOST_REGION (US/JP/EU) — refused if != this ROM */
    u32 sig;         /* 36 keyed legit signature (HMAC-ish, StartState+input) */
    u8  stage[GHOST_STAGE_N]; /* 40 STAGE settings at record time (applied on replay) */
    u8  flags;       /* 53 GHOST_FLAG_* (was pad0; 0 in old ghosts -> no flags) */
    u16 starCount;   /* 54 savefile total star count at record time (metadata) */
    u8  savefile[GHOST_SAVEFILE_MAX]; /* 56 active SaveFile @record (swapped in on replay) */
    u32 evtLen;      /* 56+MAX area-change event stream length in bytes (v9) */
} GhostHeader;   /* 60 + GHOST_SAVEFILE_MAX B */

/* --- Public API ----------------------------------------------------------- */
void ghost_update(void);         /* per gameplay frame (practice_main_update) */
void ghost_render(s32 *br_y);    /* record/replay overlay (render hook) */
void ghost_on_level_reset(void); /* buffer reset on L-reset/warp/star-sel */
void ghost_cancel_prompts(void); /* L-reset: instantly drop any ghost popup */
void ghost_request_replay(void); /* replay the in-RAM recording (menu) */
void ghost_request_race(void);   /* race the loaded ghost (player drives) */
/* Race puppet (ghost_race.c) — render-only 2nd Mario; advances 1 ghost-
   frame per logic frame, owns NO sim state (never gMarioState / object pool). */
void ghost_race_start(u32 frameCount, s32 evtCount, s32 starRun); /* seed puppet */
void ghost_race_advance(void);   /* +1 ghost-frame (clamped at last pose) */
void ghost_race_stop(void);      /* end the race (level reset / abort) */
s32  ghost_race_active(void);    /* 1 while a race puppet is live */
s32  ghost_replay_active(void);  /* 1 while a replay (re-sim) is live */
void ghost_race_set_restart_fx(s32 white); /* arm L-reset re-race/replay music restart + spawn fade */
u32  ghost_race_idx(void);       /* puppet's current stream index */
u32  ghost_race_frames(void);    /* loaded ghost's recorded length */
s16  ghost_race_level(void);     /* ghost level at the puppet's index */
s16  ghost_race_area(void);      /* ghost area at the puppet's index */
s32  ghost_race_dance_frame(void); /* -1 = running; >=0 = synth star-dance frame */
const GhostXform *ghost_race_xform(void); /* puppet's current transform */
/* Race render (M4.5/M4.6, ghost_render.c) — render-only 2nd Mario geo. */
void ghost_render_pose(void);    /* update phase: load puppet anim + set pose */
s32  ghost_render_attach(void);  /* render phase: link the ghost geo node (1=did) */
void ghost_render_detach(void);  /* render phase: unlink it again */
f32 *ghost_render_sound_pos(void); /* ghost's camera-rel pos (spatial race sounds) */
void ghost_notify_star_grab(s32 starIndex, s32 noExit); /* record grabbed star (obj index); noExit routes the race finish */
void ghost_notify_death(void);  /* a DEATH warp fired -> race = LOSE (from practice_level_trigger_warp) */
void ghost_notify_sound(s32 soundBits);  /* capture a Mario SFX while recording (race-ghost audio) */
void ghost_pause_tick(void);     /* capture/replay during a START pause (buffering) */
void ghost_abort_record(void);   /* cancel a live recording (menu open / savestate load) */
void ghost_abort_replay(void);   /* cancel a live replay on a user level/star-select warp */
void ghost_record_block(void);   /* block RECORD arming after a replay-abort (settings change) */
void ghost_record_unblock(void); /* manual L-reset / fresh stage warp re-enables recording */
void ghost_abort_race(void);     /* abort a race (savestate load / STAGE-SaveFile-DEFCOIN-DEFRED menu change) */
void ghost_save_flow_tick(void); /* A: post-run grace + autosave / SAVE GHOST? prompt input */
s32  ghost_prompt_active(void);  /* A: 1 while the SAVE GHOST? popup is up (pauses game) */
void ghost_prompt_render(void);  /* A: draw the SAVE GHOST? popup (render hook) */
void ghost_sd_test_run(void);    /* GHOSTS > SD TEST: probe the offline SD path + popup */
s32  ghost_file_save(const char *path);  /* serialize current recording -> .uhg */
s32  ghost_file_load(const char *path);  /* load .uhg into the RAM buffers */
const char *ghost_level_abbr(s16 lvl);   /* level -> filename/browser abbrev */
const char *ghost_save_path(void);       /* per-level .uhg path for the recording */
s32  ghost_get_mode(void);       /* current GHOST_* state */
u32  ghost_rec_frames(void);     /* frames captured in the current/last run */
s32  ghost_hud_active(void);     /* 1 = ghost overlay wants to draw (idle gate) */

/* ---------------------------------------------------------------------------
   Ghost-Mario LOOK (replay re-sim + race overlay): a dark "water-blue" jelly,
   dithered (grissel) semi-transparent — the Mario-Morgana / vanish-cap render
   path. Distinguishes the ghost/re-sim from a live run AND is cheaper than
   re-tinting the full author colours.
     - Colour: drive the 6 Lights1 groups to GHOST_TINT_* (mario_colors.c).
     - Transparency: force the bodyState modelState to the vanish-cap dither
       branch at GHOST_TINT_ALPHA (render_glue.c, render-only -> 0 desync).
   The replay re-sim shares these so a future RACE overlay uses the exact
   same look on its separate ghost object. ghost_playback_tint_active is the
   single gate: 1 only while REPLAY is rendering the REAL Mario (NOT race —
   there the live Mario is the player; the race ghost object is tinted itself). */
#define GHOST_TINT_R     0x16   /*  22 — dark water blue (deep navy/teal) */
#define GHOST_TINT_G     0x3C   /*  60 */
#define GHOST_TINT_B     0x78   /* 120 */
#define GHOST_TINT_ALPHA 0xD8   /* 216 — a touch denser still (less transparent) */
s32  ghost_playback_tint_active(void); /* 1 = tint the re-sim Mario this frame */

#endif /* PRACTICE_GHOST_H */
