#include <ultra64.h>
#include "config.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM
#if PRACTICE_ENABLE_SETTINGS

#include "practice_settings.h"
#include "practice_gfx.h"
#include "../game_init.h"
#include "../main.h"

#if PRACTICE_ENABLE_GHOSTS
#include "ghost.h"        /* gGhostBackend, ghost_mbx_submit, gMbx* (EMU settings) */
#include "ghost_mbx.h"    /* GMBX_CMD_SETSAVE / SETLOAD */
#endif

#if PRACTICE_ENABLE_HUD_REPOSITION
#include "hud_reposition.h"
#endif
#if PRACTICE_ENABLE_VALUES
#include "values.h"
#endif
#if PRACTICE_ENABLE_SAVESTATES
#include "savestates.h"
#endif
#if PRACTICE_ENABLE_INPUT_DISPLAY
#include "input_display.h"
#endif
#if PRACTICE_ENABLE_HUD_CUSTOM
#include "hud_custom.h"
#endif
#if PRACTICE_ENABLE_SPEED_DISPLAY
#include "speed_display.h"
#endif
#if PRACTICE_ENABLE_ANGLE_DISPLAY
#include "angle_display.h"
#endif
#if PRACTICE_ENABLE_FRAME_COUNTER
#include "frame_counter.h"
#endif
#if PRACTICE_ENABLE_DUST_DISPLAY
#include "dust_display.h"
#endif
#if PRACTICE_ENABLE_LEVEL_RESET
#include "level_reset.h"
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
#if PRACTICE_ENABLE_MENU
#include "practice_menu.h"
#endif
#if PRACTICE_ENABLE_TIMER
#include "timer.h"
#endif
#include "savefile_edit.h"
#if PRACTICE_ENABLE_SOUND_MUTE
#include "sound_mute.h"
#endif
#if PRACTICE_ENABLE_GHOSTS
#include "ghost.h"
#endif

extern s8 gEepromProbe;
#if PRACTICE_ENABLE_MARIO_COLORS
extern s32 gMarioColorsHot;   /* mario_colors.c (hot mirror) */
#endif
#if PRACTICE_ENABLE_MISC_COLORS
extern s32 gMiscColorsHot;    /* misc_colors.c (hot mirror) */
#endif

/* byte 512 = 8-byte block 64: first block past the vanilla save data */
#define PSET_EEP_BLOCK  64
#define PSET_MAGIC      0x45564F4Cu   /* 'EVOL' */
#define PSET_VERSION    26            /* v26: + MA_PURPLESWITCH (v25: MA_CAPSWITCH + stage settings) */
#define PSET_BUF_SIZE   384           /* multiple of 8; 304 belegt + Reserve.
                                         main @512 + presets @832/1152/1472 */
#define PSET_HUD_SLOTS  32            /* reserved HUD-offset slots */

/* ---------------------------------------------------------------------------
   Serialized fields — ORDER IS THE FILE FORMAT. Append only; on layout
   changes bump PSET_VERSION (older blocks are then ignored -> defaults).
   Each entry is an s32 global stored as ONE byte (all values fit 0..255).
   --------------------------------------------------------------------------- */
static s32 *const sByteFields[] = {
#if PRACTICE_ENABLE_HUD_CUSTOM
    &gHudShowLives, &gHudShowCoins, &gHudShowStars, &gHudShowPower,
#endif
#if PRACTICE_ENABLE_INPUT_DISPLAY
    &gInputDisplayEnabled, &gStickValuesOn,
#endif
#if PRACTICE_ENABLE_SPEED_DISPLAY
    &gSpeedDisplayEnabled, &gSpeedDisplayLoc,
#endif
#if PRACTICE_ENABLE_ANGLE_DISPLAY
    &gAngleDisplayEnabled, &gAngleDisplayLoc,
#endif
#if PRACTICE_ENABLE_FRAME_COUNTER
    &gFrameCounterEnabled, &gLagCounterEnabled,
#endif
#if PRACTICE_ENABLE_DUST_DISPLAY
    &gDustDisplayEnabled,
#endif
#if PRACTICE_ENABLE_VALUES
    &gValAngleOn, &gValFSpeedOn, &gValFSpeedBind, &gValVSpeedOn, &gValVSpeedBind,
    &gValLagOn, &gValLagBind, &gValDustOn, &gValCustomOn, &gValWkOn,
    /* slot selectors (append-only; old saves default to 0 = OFF) */
    &gValFSpeedSel, &gValVSpeedSel, &gValLagSel,
#endif
#if PRACTICE_ENABLE_SAVESTATES
    &gSavestatesEnabled, &gSavestateLoadMethod, &gSaveSlot, &gLoadSlot,
#endif
#if PRACTICE_ENABLE_LEVEL_RESET
    &gResetMode,
#endif
#if PRACTICE_ENABLE_MENU
    &gAudioMode, &gMenuSound, &gMenuPlayback,
#endif
#if PRACTICE_ENABLE_SOUND_MUTE
    &gMuteEnabled, &gMuteSleep,
#endif
    &gDefCoinOn, &gDefCoinCount, &gDefRedOn, &gDefRedCount,
#if PRACTICE_ENABLE_MARIO_COLORS
    &gMarioCapEnabled, &gMarioCapR, &gMarioCapG, &gMarioCapB,
    &gMarioOvlEnabled, &gMarioOvlR, &gMarioOvlG, &gMarioOvlB,
    &gMarioGlvEnabled, &gMarioGlvR, &gMarioGlvG, &gMarioGlvB,
    &gMarioBotEnabled, &gMarioBotR, &gMarioBotG, &gMarioBotB,
    &gMarioSknEnabled, &gMarioSknR, &gMarioSknG, &gMarioSknB,
    &gMarioHarEnabled, &gMarioHarR, &gMarioHarG, &gMarioHarB,
    &gMarioPreset,
#endif
#if PRACTICE_ENABLE_MISC_COLORS
    &gStarColPreset, &gStarColR, &gStarColG, &gStarColB,
    &gCoinYPreset, &gCoinYR, &gCoinYG, &gCoinYB,
    &gCoinBPreset, &gCoinBR, &gCoinBG, &gCoinBB,
    &gCoinRPreset, &gCoinRR, &gCoinRG, &gCoinRB,
#endif
    &gHudColPreset,                 /* (war S32 gPgfxBig — Slot recycelt) */
    &gHudColR, &gHudColG, &gHudColB,   /* HUD COLOR (append-only list!) */
    /* INPUT-DISPLAY Farbgruppen (append-only!) */
    &gIdRingPreset, &gIdRingR, &gIdRingG, &gIdRingB,
    &gIdCapPreset,  &gIdCapR,  &gIdCapG,  &gIdCapB,
    &gIdBtnPreset,  &gIdBtnR,  &gIdBtnG,  &gIdBtnB,
    &gIdBFntPreset, &gIdBFntR, &gIdBFntG, &gIdBFntB,
    /* font style selector (append-only; old saves default to 0 = Clean) */
    &gPgfxFontStyle,
#if PRACTICE_ENABLE_TIMER
    &gTimerEnabled, &gTimerStopMode,
    /* Timer DISPLAY-Mode + MISC-Timer Per-Action-Toggles (append-only) */
    &gTimerDisplayMode,
    &gMiscAct[0],  &gMiscAct[1],  &gMiscAct[2],  &gMiscAct[3],
    &gMiscAct[4],  &gMiscAct[5],  &gMiscAct[6],  &gMiscAct[7],
    &gMiscAct[8],  &gMiscAct[9],  &gMiscAct[10], &gMiscAct[11],
    &gMiscAct[12], &gMiscAct[13], &gMiscAct[14], &gMiscAct[15],
    &gMiscAct[16], &gMiscAct[17], &gMiscAct[18], &gMiscAct[19],
    &gMiscAct[20], &gMiscAct[21], &gMiscAct[22], &gMiscAct[23],
    &gMiscAct[24], &gMiscAct[25], &gMiscAct[26], &gMiscAct[27],
    &gMiscAct[28], &gMiscAct[29],
    /* v25: MA_CAPSWITCH (append-only; old saves default to 0 = OFF) */
    &gMiscAct[30],
    /* v26: MA_PURPLESWITCH (append-only; old saves default to 0 = OFF) */
    &gMiscAct[31],
    &gFadeTimerOn, &gSectionTimerOn,
    /* REALTIMER toggle (append-only) */
    &gRealtimerOn,
    /* RTA TIMER toggle (append-only) */
    &gRtaTimerOn,
#endif
#if PRACTICE_ENABLE_CAP_EMBLEM
    /* cap emblem (letter + colors + flip) — append-only so it survives a
       reboot (the Mario presets set the cap letter, which must persist). */
    &gCapEmblemChar, &gCapEmblemPreset, &gCapEmblemR, &gCapEmblemG, &gCapEmblemB,
    &gCapEmblemBasePreset, &gCapEmblemBaseR, &gCapEmblemBaseG, &gCapEmblemBaseB,
    &gCapEmblemFlip,
#endif
#if PRACTICE_ENABLE_GHOSTS
    /* v18: ghost system (append-only). gGhostsEnabled defaults OFF.
       GMISCT = ghost misc-timer per-action display list (ALL + MA_COUNT acts). */
    &gGhostsEnabled, &gGhostSaveMode, &gGhostRaceRender, &gGhostBackend,
    &gGTimer, &gGLag, &gGSpeed, &gGWKFrames,
    &gGhostMiscAll,
    &gGhostMiscAct[0],  &gGhostMiscAct[1],  &gGhostMiscAct[2],  &gGhostMiscAct[3],
    &gGhostMiscAct[4],  &gGhostMiscAct[5],  &gGhostMiscAct[6],  &gGhostMiscAct[7],
    &gGhostMiscAct[8],  &gGhostMiscAct[9],  &gGhostMiscAct[10], &gGhostMiscAct[11],
    &gGhostMiscAct[12], &gGhostMiscAct[13], &gGhostMiscAct[14], &gGhostMiscAct[15],
    &gGhostMiscAct[16], &gGhostMiscAct[17], &gGhostMiscAct[18], &gGhostMiscAct[19],
    &gGhostMiscAct[20], &gGhostMiscAct[21], &gGhostMiscAct[22], &gGhostMiscAct[23],
    &gGhostMiscAct[24], &gGhostMiscAct[25], &gGhostMiscAct[26], &gGhostMiscAct[27],
    &gGhostMiscAct[28], &gGhostMiscAct[29],
    /* v25: gGhostMiscAct[30] for MA_CAPSWITCH */
    &gGhostMiscAct[30],
    &gGhostHud,   /* v20: GHOST HUD master toggle */
    &gGhostRecordOn, /* v21: RECORD GHOST sub-toggle */
    &gGhostSoundPitch, /* v22: GHOST SOUNDS (NORMAL/PITCH) */
    &gGhostReplayRender, /* v23: REPLAY RENDER (FULL/CONSOLE) */
#endif
    /* v25: STAGE settings — persist across ROM reset (append-only).
       Order matches sStagePtrs[] in savefile_edit.c. */
    &gStageSwitch, &gStageMoat, &gStageToad, &gStageDddSub, &gStageTtc,
    &gStageWdw, &gStageMips, &gStagePengu, &gStageDddManta, &gStageJrbMist,
    &gStageStarTxt, &gStageTxt, &gStageCannon,
};
#define N_BYTE_FIELDS (s32)(sizeof(sByteFields) / sizeof(sByteFields[0]))

static u16 pset_checksum(const u8 *p, s32 n) {
    u16 sum = 0;
    s32 i;
    for (i = 0; i < n; i++) sum += p[i];
    return sum;
}

/* pack the live settings into buf (PSET_BUF_SIZE bytes) */
static void pset_pack(u8 *buf) {
    s32 i, n = 0;

    for (i = 0; i < PSET_BUF_SIZE; i++) buf[i] = 0;

    buf[n++] = (u8)(PSET_MAGIC >> 24);
    buf[n++] = (u8)(PSET_MAGIC >> 16);
    buf[n++] = (u8)(PSET_MAGIC >> 8);
    buf[n++] = (u8) PSET_MAGIC;
    buf[n++] = PSET_VERSION;
    buf[n++] = 0;
    n += 2;   /* checksum slot, filled last */

    buf[n++] = gPgfxStyle;

    for (i = 0; i < N_BYTE_FIELDS; i++) {
        buf[n++] = (u8) *sByteFields[i];
    }

#if PRACTICE_ENABLE_VALUES
    for (i = 0; i < VAL_CUSTOM_SLOTS; i++) {
        u32 a = values_custom_get_addr(i);
        buf[n++] = (u8)(a >> 24);
        buf[n++] = (u8)(a >> 16);
        buf[n++] = (u8)(a >> 8);
        buf[n++] = (u8) a;
    }
#endif

#if PRACTICE_ENABLE_HUD_REPOSITION
    for (i = 0; i < PSET_HUD_SLOTS; i++) {
        s16 x = (i < HE_COUNT) ? gHudOffX[i] : 0;
        s16 y = (i < HE_COUNT) ? gHudOffY[i] : 0;
        buf[n++] = (u8)((u16) x >> 8);
        buf[n++] = (u8) x;
        buf[n++] = (u8)((u16) y >> 8);
        buf[n++] = (u8) y;
    }
#endif

    /* HUD-only font style — packed in the RESERVE tail (not in sByteFields) so it
       does not shift the custom/HUD-slot offsets; old saves have 0 here = Clean,
       so no version bump and existing settings survive. */
    buf[n++] = (u8) gPgfxHudStyle;

#if PRACTICE_ENABLE_GHOSTS
    /* Bug#2: FULL race-puppet transparency (reserve tail; default 0 = solid, so old
       saves read 0 here = the shipped look — no PSET_VERSION bump needed). */
    buf[n++] = (u8) gGhostFullTransp;
#endif

    /* checksum over everything after the header (byte 8 onward) */
    {
        u16 ck = pset_checksum(buf + 8, PSET_BUF_SIZE - 8);
        buf[6] = (u8)(ck >> 8);
        buf[7] = (u8) ck;
    }
    (void) n;
}

/* apply a valid settings block to the live globals */
static void pset_unpack(const u8 *buf) {
    s32 i, n = 8;

    gPgfxStyle = buf[n++];
    pgfx_set_style(gPgfxStyle);   /* clamps + rebuilds the glyph cache if needed */

    for (i = 0; i < N_BYTE_FIELDS; i++) {
        *sByteFields[i] = (s32) buf[n++];
    }
    pgfx_font_style_changed();   /* sync gPgfxStyle from loaded gPgfxFontStyle */

#if PRACTICE_ENABLE_VALUES
    for (i = 0; i < VAL_CUSTOM_SLOTS; i++) {
        u32 a = ((u32) buf[n] << 24) | ((u32) buf[n + 1] << 16)
              | ((u32) buf[n + 2] << 8) | (u32) buf[n + 3];
        n += 4;
        values_custom_set_addr(i, a);
    }
    /* re-derive on/bind from the loaded slot selectors (source of truth) */
    values_sel_sync();
#endif

#if PRACTICE_ENABLE_HUD_REPOSITION
    for (i = 0; i < PSET_HUD_SLOTS; i++) {
        s16 x = (s16)(((u16) buf[n] << 8) | buf[n + 1]);
        s16 y = (s16)(((u16) buf[n + 2] << 8) | buf[n + 3]);
        n += 4;
        if (i < HE_COUNT) {
            gHudOffX[i] = x;
            gHudOffY[i] = y;
        }
    }
#endif

    /* HUD-only font style from the reserve tail (matches pset_pack). Old saves
       have 0 here = Clean. */
    gPgfxHudStyle = (s32) buf[n++];

#if PRACTICE_ENABLE_GHOSTS
    /* Bug#2: FULL race-puppet transparency from the reserve tail (matches pset_pack).
       Old saves have 0 here = solid, the shipped default. Clamp to the menu range. */
    gGhostFullTransp = (s32) buf[n++];
    if (gGhostFullTransp < 0)   gGhostFullTransp = 0;
    if (gGhostFullTransp > 224) gGhostFullTransp = 224;
#endif

    /* re-arm the color hot mirrors — this unpack may have changed color
       globals from a non-gameplay state (file select / preset load), where the
       menu-open apply path never runs. Both flags self-correct back to 0 on
       the next apply/update if everything is inactive. */
#if PRACTICE_ENABLE_MARIO_COLORS
    gMarioColorsHot = 1;
#endif
#if PRACTICE_ENABLE_MISC_COLORS
    gMiscColorsHot = 1;
#endif
#if PRACTICE_ENABLE_CAP_EMBLEM
    gCapEmblemHot = 1;   /* re-apply the restored cap letter/colors/flip */
#endif
}

/* ---------------------------------------------------------------------------
   EEPROM I/O (block 64+, only on a 16K part)
   --------------------------------------------------------------------------- */
ALIGNED8 static u8 sPsetBuf[PSET_BUF_SIZE];

s32 settings_save(void) {
    s32 status, tries;
    if (gEepromProbe != EEPROM_TYPE_16K) return 1;

    pset_pack(sPsetBuf);
    tries = 4;
    do {
        status = osEepromLongWrite(&gSIEventMesgQueue, PSET_EEP_BLOCK,
                                   sPsetBuf, PSET_BUF_SIZE);
    } while (--tries > 0 && status != 0);
    return (status == 0) ? 0 : 2;
}

s32 settings_load(void) {
    s32 status, tries;
    u32 magic;
    u16 ck;
    if (gEepromProbe != EEPROM_TYPE_16K) return 1;

    tries = 4;
    do {
        status = osEepromLongRead(&gSIEventMesgQueue, PSET_EEP_BLOCK,
                                  sPsetBuf, PSET_BUF_SIZE);
    } while (--tries > 0 && status != 0);
    if (status != 0) return 2;

    magic = ((u32) sPsetBuf[0] << 24) | ((u32) sPsetBuf[1] << 16)
          | ((u32) sPsetBuf[2] << 8) | (u32) sPsetBuf[3];
    if (magic != PSET_MAGIC) return 3;
    if (sPsetBuf[4] != PSET_VERSION) return 3;
    ck = (u16)(((u16) sPsetBuf[6] << 8) | sPsetBuf[7]);
    if (ck != pset_checksum(sPsetBuf + 8, PSET_BUF_SIZE - 8)) return 3;

    pset_unpack(sPsetBuf);
    return 0;
}

/* ---------------------------------------------------------------------------
   Save policy: changes only mark the block dirty; the ONE write happens when
   the menu CLOSES — and only if the packed image actually differs from what
   is already stored (toggling something back and forth = no write).
   --------------------------------------------------------------------------- */
static s32 sDirty = 0;
ALIGNED8 static u8 sLastImage[PSET_BUF_SIZE];   /* last stored/loaded block */
ALIGNED8 static u8 sDefaults[PSET_BUF_SIZE];    /* boot defaults (pre-load) */
static u8 sPresetUsed[3];                       /* slot has a valid block */

void settings_mark_dirty(void) {
    sDirty = 1;
}

static s32 pset_valid(const u8 *buf) {
    u32 magic = ((u32) buf[0] << 24) | ((u32) buf[1] << 16)
              | ((u32) buf[2] << 8) | (u32) buf[3];
    u16 ck = (u16)(((u16) buf[6] << 8) | buf[7]);
    return magic == PSET_MAGIC && buf[4] == PSET_VERSION
        && ck == pset_checksum(buf + 8, PSET_BUF_SIZE - 8);
}

static s32 img_equal(const u8 *a, const u8 *b) {
    s32 i;
    for (i = 0; i < PSET_BUF_SIZE; i++) {
        if (a[i] != b[i]) return 0;
    }
    return 1;
}

/* write the current settings to the main block IF dirty AND actually changed */
void settings_flush(void) {
    s32 i;
    if (!sDirty) return;
    sDirty = 0;

#if PRACTICE_EMU && PRACTICE_ENABLE_GHOSTS
    /* EMU build: persist via the PJ64 plugin bridge (<region>\SETTINGS.BIN). */
    pset_pack(sPsetBuf);
    if (img_equal(sPsetBuf, sLastImage)) return;
    for (i = 0; i < PSET_BUF_SIZE; i++) sLastImage[i] = sPsetBuf[i];
    ghost_mbx_submit(GMBX_CMD_SETSAVE, (u32) sPsetBuf & 0x1FFFFFFFu, PSET_BUF_SIZE);
    return;
#else
    /* N64/console build: settings in EEPROM 16k. */
    if (gEepromProbe != EEPROM_TYPE_16K) return;

    pset_pack(sPsetBuf);
    if (img_equal(sPsetBuf, sLastImage)) return;   /* nothing really changed */

    {
        s32 status, tries = 4;
        do {
            status = osEepromLongWrite(&gSIEventMesgQueue, PSET_EEP_BLOCK,
                                       sPsetBuf, PSET_BUF_SIZE);
        } while (--tries > 0 && status != 0);
        if (status == 0) {
            for (i = 0; i < PSET_BUF_SIZE; i++) sLastImage[i] = sPsetBuf[i];
        }
    }
#endif
}

/* ---------------------------------------------------------------------------
   Presets — 3 slots holding full settings images.
     A = store the current settings into the slot
     C-Up = load the slot (an EMPTY slot loads the boot defaults)
     Z 0.5s = clear the slot
   --------------------------------------------------------------------------- */
/* Main block: bytes 512..799 (36 blocks). Slots spaced a full PSET_BUF_SIZE
   apart — the old layout (96 + i*30) overlapped the main block's tail AND
   each other by 16/32 bytes, so saving preset slot 0/1 corrupted them. */
#define PSET_PRESET_BLOCK(i) (104 + (i) * 40)   /* bytes 832/1152/1472 (v7) */

s32 settings_preset_used(s32 slot) {
    if (slot < 0 || slot > 2) return 0;
    return sPresetUsed[slot];
}

/* the menu's virtual RESET preset — back to the boot defaults (vanilla),
   exactly the image an empty preset slot would load. */
void settings_apply_defaults(void) {
    pset_unpack(sDefaults);
#if PRACTICE_ENABLE_CAP_EMBLEM
    /* the cap emblem (CUSTOMIZE > MARIO > ALPHA) is not part of the persisted
       settings block, so reset it back to the vanilla M here too — the PRESETS-tab
       "VANILLA" load (C-Up) should restore the cap letter/colours as well. */
    cap_emblem_reset();
#endif
}

s32 settings_preset_save(s32 slot) {
    s32 status, tries = 4;
    if (slot < 0 || slot > 2) return 1;
    if (gEepromProbe != EEPROM_TYPE_16K) return 1;
    pset_pack(sPsetBuf);
    do {
        status = osEepromLongWrite(&gSIEventMesgQueue, PSET_PRESET_BLOCK(slot),
                                   sPsetBuf, PSET_BUF_SIZE);
    } while (--tries > 0 && status != 0);
    if (status == 0) sPresetUsed[slot] = 1;
    return (status == 0) ? 0 : 2;
}

s32 settings_preset_load(s32 slot) {
    if (slot < 0 || slot > 2) return 1;
    if (sPresetUsed[slot] && gEepromProbe == EEPROM_TYPE_16K) {
        s32 status, tries = 4;
        do {
            status = osEepromLongRead(&gSIEventMesgQueue, PSET_PRESET_BLOCK(slot),
                                      sPsetBuf, PSET_BUF_SIZE);
        } while (--tries > 0 && status != 0);
        if (status == 0 && pset_valid(sPsetBuf)) {
            pset_unpack(sPsetBuf);
            return 0;
        }
    }
    /* empty (or unreadable) slot -> back to the boot defaults */
    pset_unpack(sDefaults);
    return 0;
}

s32 settings_preset_clear(s32 slot) {
    s32 status, tries = 4;
    ALIGNED8 static u8 zero[8];
    s32 i;
    if (slot < 0 || slot > 2) return 1;
    if (gEepromProbe != EEPROM_TYPE_16K) return 1;
    for (i = 0; i < 8; i++) zero[i] = 0;
    do {  /* killing the magic in the first 8 bytes is enough */
        status = osEepromLongWrite(&gSIEventMesgQueue, PSET_PRESET_BLOCK(slot), zero, 8);
    } while (--tries > 0 && status != 0);
    if (status == 0) sPresetUsed[slot] = 0;
    return (status == 0) ? 0 : 2;
}

#if PRACTICE_EMU && PRACTICE_ENABLE_GHOSTS
static s32 sEmuLoadPending = 0;   /* EMU: SETLOAD armed at boot, applied in _emu_tick */

/* EMU: apply the settings block once the plugin's SETLOAD has filled sPsetBuf.
   Called per frame from practice_main_update. */
void settings_emu_tick(void) {
    s32 i;
    if (!sEmuLoadPending) return;               /* only armed in the no-EEPROM path */
    if (gMbxState != 0) return;                 /* still loading */
    if (gMbxCmd == (s32) GMBX_CMD_SETLOAD && gMbxResult == 0 && pset_valid(sPsetBuf)) {
        pset_unpack(sPsetBuf);
        for (i = 0; i < PSET_BUF_SIZE; i++) sLastImage[i] = sPsetBuf[i];
    }
    sEmuLoadPending = 0;   /* no file / invalid -> keep boot defaults */
}
#endif

void settings_boot_tick(void) {
    static s32 sDone = 0;
    s32 i;
#if PRACTICE_DIAG_KILL
    (void) i; return;
#endif
    if (sDone) return;
    sDone = 1;

    /* snapshot the boot defaults BEFORE the stored settings overwrite them —
       loading an empty preset restores exactly this image */
    pset_pack(sDefaults);
    for (i = 0; i < PSET_BUF_SIZE; i++) sLastImage[i] = sDefaults[i];

#if PRACTICE_EMU && PRACTICE_ENABLE_GHOSTS
    /* EMU build: load the settings block from <region>\SETTINGS.BIN via the plugin
       (async, applied in settings_emu_tick). */
    ghost_mbx_submit(GMBX_CMD_SETLOAD, (u32) sPsetBuf & 0x1FFFFFFFu, PSET_BUF_SIZE);
    sEmuLoadPending = 1;
    return;
#endif

    if (settings_load() == 0) {
        for (i = 0; i < PSET_BUF_SIZE; i++) sLastImage[i] = sPsetBuf[i];
    }

    /* probe the preset slots once */
    for (i = 0; i < 3; i++) {
        sPresetUsed[i] = 0;
        if (gEepromProbe == EEPROM_TYPE_16K) {
            s32 status, tries = 2;
            do {
                status = osEepromLongRead(&gSIEventMesgQueue, PSET_PRESET_BLOCK(i),
                                          sPsetBuf, PSET_BUF_SIZE);
            } while (--tries > 0 && status != 0);
            if (status == 0 && pset_valid(sPsetBuf)) sPresetUsed[i] = 1;
        }
    }
}

#endif /* PRACTICE_ENABLE_SETTINGS */

#endif /* PRACTICE_ROM (VANILLA-PURE translation-unit gate) */
