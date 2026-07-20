#include "config.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM

#include "savefile_edit.h"
#include "../save_file.h"
#include "../area.h"                       /* gCurrSaveFileNum, gCurrLevelNum */
#include "../object_list_processor.h"      /* gTTCSpeedSetting */
#include "../../../include/course_table.h"
#include "../../../include/level_table.h"  /* LEVEL_TTC */
#include "../../../include/object_constants.h" /* TTC_SPEED_* */
#include "../../../include/PR/os_libc.h"   /* bzero */

/* gSaveBuffer lives in buffers.c; gSaveFileModified in save_file.c. */
extern struct SaveBuffer gSaveBuffer;
extern s8 gSaveFileModified;
extern struct MarioState *gMarioState;

/* SAVEFILE presets. Each menu item is a CYCLE whose value 0 = OFF (does nothing).
   The user scrolls to a state with C-Left/C-Right, then presses A to APPLY it
   ONCE to the current file (build + EEPROM write). Nothing re-applies afterwards
   — the save is then left completely alone (an L-reset does NOT roll it back), so
   stars collected during the run stay. To add/extend states: add a label in
   practice_menu.c, bump the cycleMax, and add the case in the matching apply fn. */
s32 gSfSel0   = 0;   /* OFF / DW OUT / FS OUT */
s32 gSfSel1   = 0;   /* OFF / DW OUT / DDD OUT / FS OUT */
s32 gSfSel16  = 0;   /* OFF / 4 / 7 / 11 / 15 star (16-star route) */
s32 gSfSel70  = 0;   /* OFF / 19 / 20 / 34 / 38 / 39 / 58 star (70-star route) */
s32 gSfSel120 = 0;   /* OFF / 26 / 52 / 74 / 103 star (120-star route)*/
s32 gSfFileSel = 0;  /* 120 STAR FILE toggle: ON applies the full 120-star file */

/* STAGE manipulators. 0 = OFF for each. */
s32 gStageSwitch = STAGE_SWITCH_OFF;
s32 gStageMoat   = STAGE_MOAT_OFF;
s32 gStageToad   = STAGE_TOAD_OFF;
s32 gStageDddSub = STAGE_DDDSUB_OFF;
s32 gStageTtc    = STAGE_TTC_OFF;
s32 gStageWdw    = STAGE_WDW_OFF;   /* behaviour/geo hook (no save flag) */
s32 gStageMips   = STAGE_MIPS_OFF;  /* behaviour hook (no save flag) */
s32 gStagePengu  = STAGE_PENGU_OFF; /* behaviour hook (no save flag) */
s32 gStageCannon = STAGE_CANNON_OFF; /* all cannons open/closed */
s32 gStageDddManta = STAGE_DDDMANTA_OFF; /* behaviour hook (no save flag) */
s32 gStageJrbMist  = STAGE_JRBMIST_OFF;  /* movtex hook (no save flag) */
s32 gStageStarTxt  = STAGE_STARTXT_NORMAL; /* dialog hook (no save flag) */
s32 gStageTxt      = STAGE_TXT_OFF;        /* dialog hook (no save flag) */

/* Common "complete game" progress flags (everything except cap-on-X positions). */
#define FLAGS_120 ( SAVE_FLAG_FILE_EXISTS                                          \
    | SAVE_FLAG_HAVE_WING_CAP | SAVE_FLAG_HAVE_METAL_CAP | SAVE_FLAG_HAVE_VANISH_CAP\
    | SAVE_FLAG_HAVE_KEY_1 | SAVE_FLAG_HAVE_KEY_2                                   \
    | SAVE_FLAG_UNLOCKED_BASEMENT_DOOR | SAVE_FLAG_UNLOCKED_UPSTAIRS_DOOR           \
    | SAVE_FLAG_DDD_MOVED_BACK | SAVE_FLAG_MOAT_DRAINED                             \
    | SAVE_FLAG_UNLOCKED_PSS_DOOR | SAVE_FLAG_UNLOCKED_WF_DOOR                      \
    | SAVE_FLAG_UNLOCKED_CCM_DOOR | SAVE_FLAG_UNLOCKED_JRB_DOOR                     \
    | SAVE_FLAG_UNLOCKED_BITDW_DOOR | SAVE_FLAG_UNLOCKED_BITFS_DOOR                 \
    | SAVE_FLAG_UNLOCKED_50_STAR_DOOR                                              \
    | SAVE_FLAG_COLLECTED_TOAD_STAR_1 | SAVE_FLAG_COLLECTED_TOAD_STAR_2            \
    | SAVE_FLAG_COLLECTED_TOAD_STAR_3                                              \
    | SAVE_FLAG_COLLECTED_MIPS_STAR_1 | SAVE_FLAG_COLLECTED_MIPS_STAR_2 )

static struct SaveFile *file_at(s32 fileIndex) {
    if (fileIndex < 0 || fileIndex >= NUM_SAVE_FILES) return NULL;
    return &gSaveBuffer.files[fileIndex][0];
}

/* Write the just-modified file[fileIndex][0] to EEPROM (signs + backups it). */
static void persist(s32 fileIndex) {
    gSaveFileModified = TRUE;
    save_file_do_save(fileIndex);
}

static void build_0star(struct SaveFile *sf, s32 fsOut) {
    bzero(sf, sizeof(*sf));
    if (fsOut) {
        /* FS OUT: Bowser-1 cleared and key 1 already USED (basement door open),
           plus key 2 in hand from beating Bowser 2. 0 stars. */
        sf->flags = SAVE_FLAG_FILE_EXISTS | SAVE_FLAG_UNLOCKED_BASEMENT_DOOR
                  | SAVE_FLAG_HAVE_KEY_2;
    } else {
        /* DW OUT: Bowser-1 cleared, key 1 in hand (basement not yet opened). */
        sf->flags = SAVE_FLAG_FILE_EXISTS | SAVE_FLAG_HAVE_KEY_1;
    }
}


static void build_120star(struct SaveFile *sf) {
    s32 i;
    bzero(sf, sizeof(*sf));
    sf->flags = FLAGS_120;

    /* Main courses (index 0..14): 7 stars (0x7F) + cannon-open bit (0x80). */
    for (i = COURSE_NUM_TO_INDEX(COURSE_MIN); i <= COURSE_NUM_TO_INDEX(COURSE_RR); i++) {
        sf->courseStars[i] = 0xFF;
    }
    /* Secret/bowser courses: exact star counts so the total reads 120. */
    sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_BITDW)] = 0x01;
    sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_BITFS)] = 0x01;
    sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_BITS)]  = 0x01;
    sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_PSS)]   = 0x03;  /* 2 stars */
    sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_COTMC)] = 0x01;
    sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_TOTWC)] = 0x01;
    sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_VCUTM)] = 0x01;
    sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_WMOTR)] = 0x01;
    sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_SA)]    = 0x01;

    /* Coin high scores for the 15 main stages. */
    for (i = 0; i < COURSE_STAGES_COUNT; i++) {
        sf->courseCoinScores[i] = 255;
    }
}

/* ---------------------------------------------------------------------------
   Route presets — exact contents per. Each state is
   CUMULATIVE: state n = everything from state n-1 plus its own additions.
   Star bits are act flags (bit 0 = act 1, bit 6 = 100 coins, bit 7 = cannon).
   --------------------------------------------------------------------------- */

/* FOR 1 STAR: 1 = DW OUT, 2 = DDD OUT, 3 = FS OUT */
static void build_1star(struct SaveFile *sf, s32 state) {
    bzero(sf, sizeof(*sf));
    /* DW OUT: Bowser-1 cleared, key 1 in hand. 0 stars. */
    sf->flags = SAVE_FLAG_FILE_EXISTS | SAVE_FLAG_HAVE_KEY_1;
    if (state >= 2) {
        /* DDD OUT: basement opened, "Board Bowser's Sub" star, sub gone. */
        sf->flags |= SAVE_FLAG_UNLOCKED_BASEMENT_DOOR | SAVE_FLAG_DDD_MOVED_BACK;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_DDD)] = 0x01;
    }
    if (state >= 3) {
        /* FS OUT: Bowser-2 cleared, key 2 in hand. */
        sf->flags |= SAVE_FLAG_HAVE_KEY_2;
    }
}

/* FOR 16 STAR: 1 = 4, 2 = 7, 3 = 11, 4 = 15 star checkpoints */
static void build_16star(struct SaveFile *sf, s32 state) {
    bzero(sf, sizeof(*sf));
    /* 4 STAR: key 1 in hand (basement NOT opened), BitDW red coins, WF door
       open + Wild Blue / Caged Island / Blast Away the Wall. */
    sf->flags = SAVE_FLAG_FILE_EXISTS | SAVE_FLAG_HAVE_KEY_1
              | SAVE_FLAG_UNLOCKED_WF_DOOR;
    sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_BITDW)] = 0x01;
    sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_WF)]    = 0x34;
    if (state >= 2) {
        /* 7 STAR: basement opened, SSL Talons / Shining Atop / Inside Pyramid. */
        sf->flags |= SAVE_FLAG_UNLOCKED_BASEMENT_DOOR;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_SSL)] = 0x07;
    }
    if (state >= 3) {
        /* 11 STAR: LLL Big Bully / 8-Coin Puzzle / Log Rolling / Hot-Foot-It. */
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_LLL)] = 0x1D;
    }
    if (state >= 4) {
        /* 15 STAR: HMC Swimming Beast / Emergency Exit / Rolling Rocks
           + basement toad star. */
        sf->flags |= SAVE_FLAG_COLLECTED_TOAD_STAR_1;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_HMC)] = 0x31;
    }
}

/* FOR 70 STAR (Spec:): kumulative Checkpoints
   1=19, 2=20, 3=34, 4=38, 5=39, 6=58 Sterne. Stern N = Bit N-1, 100c = 0x40.
   Sub bleibt trotz FS-Key DA (DDD Stern 6 ungesammelt — Board-the-Sub-Practice),
   deshalb bewusst KEIN SAVE_FLAG_DDD_MOVED_BACK. */
static void build_70route(struct SaveFile *sf, s32 state) {
    bzero(sf, sizeof(*sf));
    /* 19 STAR: DW-Key, WF/PSS/CCM/BITDW-Tueren, WF komplett (7), DW-Reds,
       beide PSS, BOB 3+6, CCM 1,2,6+100c, BBH 3+5, Wing-Cap + TOTWC. */
    sf->flags = SAVE_FLAG_FILE_EXISTS | SAVE_FLAG_HAVE_KEY_1
              | SAVE_FLAG_UNLOCKED_WF_DOOR | SAVE_FLAG_UNLOCKED_PSS_DOOR
              | SAVE_FLAG_UNLOCKED_CCM_DOOR | SAVE_FLAG_UNLOCKED_BITDW_DOOR
              | SAVE_FLAG_HAVE_WING_CAP;
    sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_WF)]    = 0x7F;
    sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_BITDW)] = 0x01;
    sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_PSS)]   = 0x03;
    sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_BOB)]   = 0x24;   /* 3 + 6 */
    sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_CCM)]   = 0x63;
    sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_BBH)]   = 0x14;
    sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_TOTWC)] = 0x01;
    if (state == 2) {
        /* 20 STAR: zusaetzlich CCM Stern 3 */
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_CCM)] = 0x67;
    }
    if (state >= 3) {
        /* 34 STAR: LLL 6 (ohne 100c), SSL 1,2,3,6, MIPS-15, DDD 1,2,5,
           FS-Reds, Basement-/FS-Tuer offen, FS-Key. */
        sf->flags |= SAVE_FLAG_UNLOCKED_BASEMENT_DOOR | SAVE_FLAG_UNLOCKED_BITFS_DOOR
                  |  SAVE_FLAG_HAVE_KEY_2 | SAVE_FLAG_COLLECTED_MIPS_STAR_1;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_LLL)]   = 0x3F;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_SSL)]   = 0x27;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_DDD)]   = 0x13;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_BITFS)] = 0x01;
    }
    if (state == 4 || state == 5) {
        /* 38 STAR: HMC 1,3,5,6 + HMC-Toad; SSL 6 wieder raus. */
        sf->flags |= SAVE_FLAG_COLLECTED_TOAD_STAR_1;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_HMC)] = 0x35;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_SSL)] = 0x07;
    }
    if (state == 5) {
        /* 39 STAR: zusaetzlich CCM Stern 3 */
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_CCM)] = 0x67;
    }
    if (state >= 6) {
        /* 58 STAR (auf Basis 34): HMC 1,3,5,6 + HMC-Toad, SL 1-4,
           WDW 1-4+100c, TTM 1,3,4,5,6, THI 1-3, Upstairs-Toad + -Tuer,
           MIPS-50. (SSL behaelt Stern 6 aus dem 34er-Stand.) */
        sf->flags |= SAVE_FLAG_COLLECTED_TOAD_STAR_1 | SAVE_FLAG_COLLECTED_TOAD_STAR_2
                  |  SAVE_FLAG_UNLOCKED_UPSTAIRS_DOOR | SAVE_FLAG_COLLECTED_MIPS_STAR_2;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_HMC)] = 0x35;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_SL)]  = 0x0F;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_WDW)] = 0x4F;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_TTM)] = 0x3D;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_THI)] = 0x07;
    }
}

/* FOR 120 STAR: 1 = 26, 2 = 52, 3 = 74, 4 = 103 star checkpoints.
   Completed courses get 0xFF (all 7 stars + cannon open), like build_120star. */
static void build_120route(struct SaveFile *sf, s32 state) {
    bzero(sf, sizeof(*sf));
    /* 26 STAR: key 1, WF/JRB/PSS doors open, BitDW red coins, BOB/WF/JRB
       complete, Secret Aquarium, both PSS stars, wing cap switch + star. */
    sf->flags = SAVE_FLAG_FILE_EXISTS | SAVE_FLAG_HAVE_KEY_1
              | SAVE_FLAG_UNLOCKED_WF_DOOR | SAVE_FLAG_UNLOCKED_JRB_DOOR
              | SAVE_FLAG_UNLOCKED_PSS_DOOR | SAVE_FLAG_HAVE_WING_CAP;
    sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_BITDW)] = 0x01;
    sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_BOB)]   = 0xFF;
    sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_WF)]    = 0xFF;
    sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_JRB)]   = 0xFF;
    sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_SA)]    = 0x01;
    sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_PSS)]   = 0x03;
    sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_TOTWC)] = 0x01;
    if (state >= 2) {
        /* 52 STAR: basement opened, moat drained, both MIPS stars, basement
           toad star, SSL/LLL/HMC complete, vanish + metal cap switches + stars. */
        sf->flags |= SAVE_FLAG_UNLOCKED_BASEMENT_DOOR | SAVE_FLAG_MOAT_DRAINED
                  |  SAVE_FLAG_COLLECTED_MIPS_STAR_1
                  |  SAVE_FLAG_COLLECTED_MIPS_STAR_2
                  |  SAVE_FLAG_COLLECTED_TOAD_STAR_1
                  |  SAVE_FLAG_HAVE_VANISH_CAP | SAVE_FLAG_HAVE_METAL_CAP;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_SSL)]   = 0xFF;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_LLL)]   = 0xFF;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_HMC)]   = 0xFF;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_VCUTM)] = 0x01;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_COTMC)] = 0x01;
    }
    if (state >= 3) {
        /* 74 STAR: CCM/BBH/DDD complete, 30-star door open, Bowser-2 cleared
           (key 2, sub gone), BitFS red coins. */
        sf->flags |= SAVE_FLAG_UNLOCKED_BITFS_DOOR | SAVE_FLAG_HAVE_KEY_2
                  |  SAVE_FLAG_DDD_MOVED_BACK;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_CCM)]   = 0xFF;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_BBH)]   = 0xFF;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_DDD)]   = 0xFF;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_BITFS)] = 0x01;
    }
    if (state >= 4) {
        /* 103 STAR: upstairs opened, TTM/WDW/THI/SL complete, upstairs toad. */
        sf->flags |= SAVE_FLAG_UNLOCKED_UPSTAIRS_DOOR
                  |  SAVE_FLAG_COLLECTED_TOAD_STAR_2;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_TTM)] = 0xFF;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_WDW)] = 0xFF;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_THI)] = 0xFF;
        sf->courseStars[COURSE_NUM_TO_INDEX(COURSE_SL)]  = 0xFF;
    }
}

/* Refresh the live in-game star counter from the (just-modified) save file so
   the change is visible immediately without a level reload. */
void savefile_refresh_live_stars(void) {
    if (gMarioState != NULL) {
        gMarioState->numStars =
            save_file_get_total_star_count(gCurrSaveFileNum - 1, COURSE_MIN - 1, COURSE_MAX - 1);
    }
}

/* Re-base the star-milestone textbox baseline, same as init_mario_from_save_file
   does on game start. MUST be called after any menu edit that changes the star
   count behind the engine's back: prevNumStarsForDialog otherwise keeps the old
   count, so e.g. after applying a 0-star preset the "1 star" milestone check
   (prev < 1 && numStars >= 1, get_star_collection_dialog) never passes and the
   STAR TXT box silently never shows even on NORMAL. Deliberately NOT part of
   savefile_refresh_live_stars: stage_reapply/L-reset call that on every level
   load — including the castle load right after a star exit, i.e. BETWEEN the
   star grab and its dialog check — and re-basing there would eat legit boxes. */
static void sf_rebase_star_dialog(void) {
    if (gMarioState != NULL) {
        gMarioState->prevNumStarsForDialog = gMarioState->numStars;
    }
}

/* --------------------------------------------------------------------------- Lakitu Skip: temporarily blank the ACTIVE save file to 0 stars / no keys
   / no unlocks while the scenario runs (so the moat is filled and the intro
   Lakitu spawns on the bridge), then put the player's real file back when they
   leave it. RAM-ONLY — never persisted to EEPROM, and the scenario is a short
   castle-grounds run with no save triggers, so the real progress is never at
   risk; a reboot just reloads the untouched EEPROM. Idempotent both ways.
   --------------------------------------------------------------------------- */
static struct SaveFile sLakituBackup;
static s32 sLakituFile    = -1;
static s32 sLakituApplied = 0;

void savefile_lakitu_apply(void) {
    struct SaveFile *sf;
    if (sLakituApplied) return;
    sLakituFile = gCurrSaveFileNum - 1;
    sf = file_at(sLakituFile);
    if (sf == NULL) { sLakituFile = -1; return; }
    sLakituBackup = *sf;        /* stash the real progress (RAM) */
    /* Fully BLANK the file — no SAVE_FLAG_FILE_EXISTS. This makes save_file_exists
       FALSE, so init_level sets gNeverEnteredCastle = TRUE (level_update.c) and the
       intro Lakitu spawns + waits on the bridge; the empty flags also keep the moat
       filled. (build_fresh_0star would set FILE_EXISTS -> gNeverEnteredCastle FALSE
       -> Lakitu despawns, which was the "no textbox" bug.) */
    bzero(sf, sizeof(*sf));
    sLakituApplied = 1;
    savefile_refresh_live_stars();
    sf_rebase_star_dialog();
}

void savefile_lakitu_restore(void) {
    struct SaveFile *sf;
    if (!sLakituApplied) return;
    sf = file_at(sLakituFile);
    if (sf != NULL) *sf = sLakituBackup;
    sLakituApplied = 0;
    sLakituFile    = -1;
    savefile_refresh_live_stars();
    sf_rebase_star_dialog();
}

/* 15 HMC OUT custom load: TEMPORARILY (like Lakitu skip) set the current file to
   the 16-star route at the 15-star checkpoint and force MIPS 15, so the HMC exit
   star spawns. The real save + the prior MIPS setting are stashed and put back by
   savefile_15hmc_restore when the player warps away. */
static struct SaveFile s15hmcBackup;
static s32 s15hmcFile     = -1;
static s32 s15hmcApplied  = 0;
static s32 s15hmcMipsBack = STAGE_MIPS_OFF;

void savefile_15hmc_apply(void) {
    struct SaveFile *sf;
    if (s15hmcApplied) return;
    s15hmcFile = gCurrSaveFileNum - 1;
    sf = file_at(s15hmcFile);
    if (sf == NULL) { s15hmcFile = -1; return; }
    s15hmcBackup   = *sf;
    s15hmcMipsBack = gStageMips;
    build_16star(sf, 4);          /* state 4 = 15-star checkpoint */
    gStageMips = STAGE_MIPS_15;
    s15hmcApplied = 1;
    savefile_refresh_live_stars();
    sf_rebase_star_dialog();
}

void savefile_15hmc_restore(void) {
    struct SaveFile *sf;
    if (!s15hmcApplied) return;
    sf = file_at(s15hmcFile);
    if (sf != NULL) *sf = s15hmcBackup;
    gStageMips    = s15hmcMipsBack;
    s15hmcApplied = 0;
    s15hmcFile    = -1;
    savefile_refresh_live_stars();
    sf_rebase_star_dialog();
}

/* Set to 1 by sf_commit when a preset was actually written; the menu reads &
   clears it to play the apply sound + show the "APPLIED!" message. */
s32 gSfApplied = 0;

/* defer the actual EEPROM write to menu-close. Menu edits (savefile preset
   applies, STAGE flag changes) modify the RAM save buffer immediately for the
   live effect, but only mark a pending write — practice_menu_close then does
   ONE EEPROM save_file_do_save for the current file. */
static s32 sSavePending = 0;
void savefile_mark_pending(void) { sSavePending = 1; }
void savefile_flush_pending(void) {
    if (!sSavePending) return;
    sSavePending = 0;
    persist(gCurrSaveFileNum - 1);
}

/* Persist the just-built file (DEFERRED to menu close) and refresh the live
   counter. Called by each apply fn AFTER it has built the file. */
static void sf_commit(void) {
    savefile_mark_pending();
    savefile_refresh_live_stars();
    sf_rebase_star_dialog();
    gSfApplied = 1;
}

/* --- Mutual exclusion (onChange on C-Left/C-Right). Only one selector may be
   non-OFF at a time: when `keep` is non-OFF, force every other selector to OFF. --- */
static void sf_keep_only(const s32 *keep) {
    if (keep != &gSfSel0)    gSfSel0 = 0;
    if (keep != &gSfSel1)    gSfSel1 = 0;
    if (keep != &gSfSel16)   gSfSel16 = 0;
    if (keep != &gSfSel70)   gSfSel70  = 0;
    if (keep != &gSfSel120)  gSfSel120 = 0;
    if (keep != &gSfFileSel) gSfFileSel = 0;
}
void sf_select_excl0(void)    { if (gSfSel0)    sf_keep_only(&gSfSel0); }
void sf_select_excl70(void)   { if (gSfSel70)   sf_keep_only(&gSfSel70); }
void sf_select_excl1(void)    { if (gSfSel1)    sf_keep_only(&gSfSel1); }
void sf_select_excl16(void)   { if (gSfSel16)   sf_keep_only(&gSfSel16); }
void sf_select_excl120(void)  { if (gSfSel120)  sf_keep_only(&gSfSel120); }

/* --- Apply hooks (A button on the matching menu item). value 0 = OFF = NOP. --- */
void sf_apply_for0(void) {
    struct SaveFile *sf = file_at(gCurrSaveFileNum - 1);
    if (sf == NULL || gSfSel0 == 0) return;
    build_0star(sf, (gSfSel0 == 2));   /* 1 = DW OUT, 2 = FS OUT */
    sf_commit();
}

void sf_apply_for1(void) {
    struct SaveFile *sf = file_at(gCurrSaveFileNum - 1);
    if (sf == NULL || gSfSel1 == 0) return;
    build_1star(sf, gSfSel1);
    sf_commit();
}

void sf_apply_for16(void) {
    struct SaveFile *sf = file_at(gCurrSaveFileNum - 1);
    if (sf == NULL || gSfSel16 == 0) return;
    build_16star(sf, gSfSel16);
    sf_commit();
}

void sf_apply_for70(void) {
    struct SaveFile *sf = file_at(gCurrSaveFileNum - 1);
    if (sf == NULL || gSfSel70 == 0) return;
    build_70route(sf, gSfSel70);
    sf_commit();
}

void sf_apply_for120(void) {
    struct SaveFile *sf = file_at(gCurrSaveFileNum - 1);
    if (sf == NULL || gSfSel120 == 0) return;
    build_120route(sf, gSfSel120);
    sf_commit();
}

void sf_apply_file(void) {
    struct SaveFile *sf = file_at(gCurrSaveFileNum - 1);
    if (sf == NULL) return;
    build_120star(sf);                 /* everything unlocked */
    sf_commit();
}

/* --- Direct-apply onChange hooks: selecting a state with C-Left/C-Right
   applies it IMMEDIATELY (no separate A press). Each enforces mutual exclusion
   first (the chosen selector wins, all others snap to OFF), then writes the save
   for the newly-selected state. Scrolling to OFF leaves the file alone. --- */
void sf_change_for0(void)   { sf_select_excl0();   sf_apply_for0();   }
void sf_change_for1(void)   { sf_select_excl1();   sf_apply_for1();   }
void sf_change_for16(void)  { sf_select_excl16();  sf_apply_for16();  }
void sf_change_for70(void)  { sf_select_excl70();  sf_apply_for70();  }
void sf_change_for120(void) { sf_select_excl120(); sf_apply_for120(); }

/* 120 STAR FILE toggle: ON applies the full file (and snaps the FOR-n
   selectors OFF); OFF is a no-op. */
void sf_change_file(void) {
    if (gSfFileSel) {
        sf_keep_only(&gSfFileSel);
        sf_apply_file();
    }
}

/* Set the enabled STAGE options' flags onto the current save file's RAM copy.
   Each OFF option is left untouched (the save's natural state). No EEPROM write. */
static void stage_set_flags(void) {
    struct SaveFile *sf = file_at(gCurrSaveFileNum - 1);
    if (sf == NULL) return;

    {
        /* CAP SWITCH determines the cap-block state, enforced EVERY entry (so it no
           longer depends on the save file). OFF = practice default: WING + VANISH
           blocks ON, METAL OFF. UNPRESS = all OFF. PRESS = all ON. */
        u32 caps = SAVE_FLAG_HAVE_WING_CAP | SAVE_FLAG_HAVE_METAL_CAP
                 | SAVE_FLAG_HAVE_VANISH_CAP;
        if (gStageSwitch == STAGE_SWITCH_PRS) {
            sf->flags |= caps;
        } else if (gStageSwitch == STAGE_SWITCH_UNP) {
            sf->flags &= ~caps;
        } else if (gStageSwitch == STAGE_SWITCH_PRAC) {
            /* PRAC: wing+vanish ON, metal OFF. Written to EEPROM unconditionally
               so cap boxes spawn correctly on the next level entry (objects read
               the save flag at spawn time, before stage_reapply fires).
               Palace-switch suppression is handled in stage_reapply separately
               (RAM only, per-frame check by the switch object). */
            sf->flags = (sf->flags & ~caps)
                      | SAVE_FLAG_HAVE_WING_CAP | SAVE_FLAG_HAVE_VANISH_CAP;
        }
    }
    if (gStageMoat != STAGE_MOAT_OFF) {
        if (gStageMoat == STAGE_MOAT_DRAIN) {
            sf->flags |= SAVE_FLAG_MOAT_DRAINED;
        } else {
            sf->flags &= ~SAVE_FLAG_MOAT_DRAINED;
        }
    }
    /* (Toad is handled by a behaviour hook in mario_misc.c, not a save flag —
       the toad deletes itself when star count < requirement, so a flag alone
       can't force it.) */
    if (gStageCannon != STAGE_CANNON_OFF) {
        s32 c;
        for (c = 0; c < COURSE_STAGES_COUNT; c++) {
            if (gStageCannon == STAGE_CANNON_OPEN) {
                sf->courseStars[c] |= (1 << 7);
            } else {
                sf->courseStars[c] &= ~(1 << 7);
            }
        }
    }
    if (gStageDddSub != STAGE_DDDSUB_OFF) {
        /* The DDD sub (bhv_bowsers_sub_loop) deletes itself when KEY_2 OR
           UNLOCKED_UPSTAIRS_DOOR is set — so toggle BOTH (works on any file). */
        u32 subGone = SAVE_FLAG_HAVE_KEY_2 | SAVE_FLAG_UNLOCKED_UPSTAIRS_DOOR;
        if (gStageDddSub == STAGE_DDDSUB_DESPAWN) {
            sf->flags |= subGone;    /* sub gone */
        } else {
            sf->flags &= ~subGone;   /* sub present */
        }
    }
}

/* LIVE engine globals (not save flags). Forced right before the affected level's
   objects (re)spawn (called from stage_apply/reapply, which run on a menu change,
   every level load, and the L-reset before the area re-spawns). */
static void stage_set_live(void) {
    if (gStageTtc != STAGE_TTC_OFF && gCurrLevelNum == LEVEL_TTC) {
        switch (gStageTtc) {
            case STAGE_TTC_FAST:   gTTCSpeedSetting = TTC_SPEED_FAST;    break;
            case STAGE_TTC_RANDOM: gTTCSpeedSetting = TTC_SPEED_RANDOM;  break;
            case STAGE_TTC_SLOW:   gTTCSpeedSetting = TTC_SPEED_SLOW;    break;
            case STAGE_TTC_STOP:   gTTCSpeedSetting = TTC_SPEED_STOPPED; break;
        }
    }
}

/* Menu change: set the flags, write EEPROM (so it survives a power-off), refresh
   the live star count. */
void stage_apply(void) {
    stage_set_flags();
    savefile_mark_pending();   /* EEPROM write deferred to menu close */
    savefile_refresh_live_stars();
    sf_rebase_star_dialog();   /* TOAD stars etc. change the count → re-base */
    stage_set_live();
}

/* Re-force the flags in RAM only (NO EEPROM write) — for every level (re)load and
   AFTER the L-reset save rollback, so the choice survives a same-area L-reset
   without hammering the EEPROM (L is spammed). The EEPROM already holds the
   toggle's value, and the rollback only touches RAM. */
void stage_reapply(void) {
    stage_set_flags();
    /* PRAC: flags are set globally above (so EEPROM + cap boxes are correct).
       Suppress the flag in RAM only when inside the palace stage so the
       per-frame switch visual sees it as unpressed. */
    if (gStageSwitch == STAGE_SWITCH_PRAC) {
        struct SaveFile *sf2 = file_at(gCurrSaveFileNum - 1);
        if (sf2 != NULL) {
            if (gCurrLevelNum == LEVEL_TOTWC)
                sf2->flags &= ~SAVE_FLAG_HAVE_WING_CAP;
            if (gCurrLevelNum == LEVEL_VCUTM)
                sf2->flags &= ~SAVE_FLAG_HAVE_VANISH_CAP;
        }
    }
    savefile_refresh_live_stars();
    stage_set_live();
}

void stage_on_change(void) {
    stage_apply();
}

/* Mirror the LIVE engine state INTO the Stage-tab globals so the "TTC CLOCK" /
   "WDW WATER" rows always reflect the actual current value, however it was set
   (painting entry, WDW diamond switch, the in-level L+C chord, or the menu). The
   menu path sets the stage global AND the live engine value together, so writing
   the global from the live value here never fights a deliberate menu selection.
   Called every frame from practice_main_update while a level is loaded. */
void stage_mirror_live(void) {
    if (gCurrLevelNum == LEVEL_TTC) {
        switch (gTTCSpeedSetting) {
            case TTC_SPEED_FAST:    gStageTtc = STAGE_TTC_FAST;   break;
            case TTC_SPEED_RANDOM:  gStageTtc = STAGE_TTC_RANDOM; break;
            case TTC_SPEED_SLOW:    gStageTtc = STAGE_TTC_SLOW;   break;
            case TTC_SPEED_STOPPED: gStageTtc = STAGE_TTC_STOP;   break;
        }
    } else if (gCurrLevelNum == LEVEL_WDW
               && gCurrentArea != NULL && gCurrentArea->index == 1) {
        /* Skip while the water is interpolating (diamond switch) so the row
           settles on the final target instead of flickering through MID. The
           live height lives in region 0 (gEnvironmentRegions[6]). Heights:
           Low=31, Mid=1024, High=2816 — split on the midpoints (528 / 1920).
           Also wait for gWDWWaterLevelSet: the entry water is forced from gStageWdw
           by the geo hook (render_glue) in the RENDER pass, AFTER this update-time
           mirror. Right after an L+C reset reload, gEnvironmentRegions[6] still
           holds the AREA DEFAULT, so mirroring here would clobber the chord's
           gStageWdw back to the default before the hook applies it (= the C-button
           water set "not working"). Gate on the hook having run this load. */
        extern s8 gWDWWaterLevelSet;   /* render_glue: set once the geo hook applies */
        if (gEnvironmentRegions != NULL && *gEnvironmentRegions > 0
            && !gWDWWaterLevelChanging && gWDWWaterLevelSet) {
            TerrainData y = gEnvironmentRegions[6];
            if (y < 528)        gStageWdw = STAGE_WDW_LOW;
            else if (y < 1920)  gStageWdw = STAGE_WDW_MID;
            else                gStageWdw = STAGE_WDW_HIGH;
        }
    }
}

/* ---------------------------------------------------------------------------
   Ghost world-config: snapshot / restore the STAGE settings so a recorded ghost
   re-simulates in the exact world it was made in. The ORDER here is FIXED — it is
   serialized into the .uhg, so only ever APPEND (and bump GHOST_FMT_VER). The
   length MUST equal GHOST_STAGE_N (ghost.h); the compile-check below enforces it.
   ghost_stage_set applies in RAM only (stage_reapply, no EEPROM write), so a
   replay never persists the ghost's settings over the user's saved choices.
   --------------------------------------------------------------------------- */
static s32 *const sStagePtrs[] = {
    &gStageSwitch, &gStageMoat, &gStageToad, &gStageDddSub, &gStageTtc,
    &gStageWdw, &gStageMips, &gStagePengu, &gStageDddManta, &gStageJrbMist,
    &gStageStarTxt, &gStageTxt, &gStageCannon
};
#define STAGE_PTR_N ((s32)(sizeof(sStagePtrs) / sizeof(sStagePtrs[0])))
typedef char ghost_stage_count_check[(STAGE_PTR_N == 13) ? 1 : -1];

void ghost_stage_capture(u8 *out) {
    s32 i;
    for (i = 0; i < STAGE_PTR_N; i++) out[i] = (u8) *sStagePtrs[i];
}

void ghost_stage_set(const u8 *in) {
    s32 i;
    for (i = 0; i < STAGE_PTR_N; i++) *sStagePtrs[i] = (s32) in[i];
    stage_reapply();
}

/* sStagePtrs[] slot for a given global, resolved by pointer match so it stays
   correct if the (fixed, append-only) table order ever changes. -1 if absent. */
static s32 stage_slot_of(const s32 *g) {
    s32 i;
    for (i = 0; i < STAGE_PTR_N; i++) {
        if (sStagePtrs[i] == g) return i;
    }
    return -1;
}

/* Record-time fixup: when a ghost is captured in TTC / WDW with the matching STAGE
   row = OFF (the normal case — the clock speed / water level came from the painting
   entry, not the menu), the captured stage[] byte would be OFF, which on replay
   forces NOTHING and leaves the live engine at whatever the loader's session had
   (e.g. a leftover SLOW clock or a leftover LOW water level). So pin the
   actually-resolved live state into the snapshot:
     - TTC: map gTTCSpeedSetting -> STAGE_TTC_*
     - WDW: map gEnvironmentRegions[6] (entry water height) -> STAGE_WDW_*
   so the existing replay override re-creates the exact world the run was recorded
   in. Only touches the relevant slot, only in that level, only when it was OFF —
   explicit STAGE choices pass through untouched. (For WDW this pins the ENTRY
   water level; later in-run changes from the diamond switch / pillars re-simulate
   deterministically from the recorded inputs.) */
void ghost_stage_resolve_live(u8 *stage) {
    s32 slot;
    if (gCurrLevelNum == LEVEL_TTC) {
        slot = stage_slot_of(&gStageTtc);
        if (slot >= 0 && stage[slot] == STAGE_TTC_OFF) {
            switch (gTTCSpeedSetting) {
                case TTC_SPEED_FAST:    stage[slot] = STAGE_TTC_FAST;   break;
                case TTC_SPEED_RANDOM:  stage[slot] = STAGE_TTC_RANDOM; break;
                case TTC_SPEED_SLOW:    stage[slot] = STAGE_TTC_SLOW;   break;
                case TTC_SPEED_STOPPED: stage[slot] = STAGE_TTC_STOP;   break;
            }
        }
    } else if (gCurrLevelNum == LEVEL_WDW
               && gCurrentArea != NULL && gCurrentArea->index == 1) {
        slot = stage_slot_of(&gStageWdw);
        /* same thresholds as stage_mirror_live: Low<528<Mid<1920<High. Skip while
           the water is interpolating so we pin the settled height, not a mid value. */
        if (slot >= 0 && stage[slot] == STAGE_WDW_OFF
            && gEnvironmentRegions != NULL && *gEnvironmentRegions > 0
            && !gWDWWaterLevelChanging) {
            TerrainData y = gEnvironmentRegions[6];
            if (y < 528)        stage[slot] = STAGE_WDW_LOW;
            else if (y < 1920)  stage[slot] = STAGE_WDW_MID;
            else                stage[slot] = STAGE_WDW_HIGH;
        }
    }
}

/* ---------------------------------------------------------------------------
   Ghost active-SaveFile snapshot/swap (B): the star-grab path (vanilla
   interaction.c) re-reads the star count straight from the save file, so a
   ghost replayed on a DIFFERENT save would show the wrong star-milestone textbox
   and wrong re-grab behaviour. We snapshot the recording's active SaveFile into
   the .uhg and swap it into RAM for the replay, then restore the user's. EEPROM
   persistence is blocked by the caller (forces gSaveFileModified=0), so swapping
   in RAM can never corrupt the user's saved file. */
#include "ghost.h"   /* GHOST_SAVEFILE_MAX */
typedef char ghost_savefile_fits_check[(sizeof(struct SaveFile) <= GHOST_SAVEFILE_MAX) ? 1 : -1];

void ghost_savefile_get(u8 *out) {   /* active primary copy -> out (for the .uhg) */
    bcopy(&gSaveBuffer.files[gCurrSaveFileNum - 1][0], out, sizeof(struct SaveFile));
}
void ghost_savefile_apply(const u8 *in) {   /* in -> active BOTH copies (replay) */
    s32 f = gCurrSaveFileNum - 1;
    bcopy(in, &gSaveBuffer.files[f][0], sizeof(struct SaveFile));
    bcopy(in, &gSaveBuffer.files[f][1], sizeof(struct SaveFile));
}
void ghost_savefile_park(u8 *out) {   /* both copies -> out (needs 2*sizeof) */
    s32 f = gCurrSaveFileNum - 1;
    bcopy(&gSaveBuffer.files[f][0], out,                          sizeof(struct SaveFile));
    bcopy(&gSaveBuffer.files[f][1], out + sizeof(struct SaveFile), sizeof(struct SaveFile));
}
void ghost_savefile_unpark(const u8 *in) {   /* restore both copies from a park */
    s32 f = gCurrSaveFileNum - 1;
    bcopy(in,                          &gSaveBuffer.files[f][0], sizeof(struct SaveFile));
    bcopy(in + sizeof(struct SaveFile), &gSaveBuffer.files[f][1], sizeof(struct SaveFile));
}

void savefile_init_defaults(void) {
    /* Slot 4 / D (index 3): the only default file = a full 120-star file.
       All other slots are left EMPTY (no save), per request. */
    if (!save_file_exists(SAVE_FILE_D)) {
        build_120star(file_at(SAVE_FILE_D));
        persist(SAVE_FILE_D);
    }
}


/* ---------------------------------------------------------------------------
   DEFINE — forced starting counters (SAVEFILE -> DEFINE).
   Applied at the end of init_mario_after_warp, i.e. on every level load,
   L-reset and sub-area entry: the attempt starts with the configured coin
   count / red-coin progress.
   --------------------------------------------------------------------------- */
#include "../object_list_processor.h"
#include "../../engine/behavior_script.h"
#include "../memory.h"
#include "../level_update.h"   /* gHudDisplay */
#include "../mario.h"          /* gMarioState */
#include "../../../include/behavior_data.h"
#include "../../../include/model_ids.h"
#include "../object_helpers.h"
#include "../../../include/object_fields.h"

s32 gDefCoinOn    = 0;
s32 gDefCoinCount = 50;
s32 gDefRedOn     = 0;
s32 gDefRedCount  = 1;

/* Set by the instant L-reset (level_reset.c) right before the CHANGE_AREA
   warp. That fast path skips lvl_set_current_level — vanilla's course-entry
   coin zero — so with DEFINE COIN *off* the previous count would survive
   every reset (the "stuck 99 coins" bug). Consumed in practice_define_apply. */
s32 gDefineAttemptReset = 0;

/* Runtime object spawns per level entry (called next to practice_define_apply
   at the end of init_mario_after_warp). CCM PENGU on SMALL/BIG only changes the
   racing penguin's STATE — it must NOT change WHEN it spawns. The penguin spawns
   on the slide (area 2) only in its vanilla acts 2-6 (ccm/script.c: ACT_2..ACT_6,
   NOT act 1 "Slip Slidin' Away"); in those acts the level already spawns it, so
   practice_bhv_racing_penguin_init applies the SMALL/BIG override and this
   force-spawn is a no-op safety net. The act gate stops it appearing in act 1. */
void stage_level_spawn_apply(void) {
    if (gStagePengu != STAGE_PENGU_OFF
        && gCurrLevelNum == LEVEL_CCM && gCurrAreaIndex == 2
        && gCurrActNum >= 2 && gCurrActNum <= 6   /* vanilla racing-penguin acts only */
        && gMarioState != NULL && gMarioState->marioObj != NULL) {
        s32 i;
        s32 found = 0;
        void *beh = segmented_to_virtual(bhvRacingPenguin);
        for (i = 0; i < OBJECT_POOL_CAPACITY; i++) {
            struct Object *obj = &gObjectPool[i];
            if (obj->activeFlags != ACTIVE_FLAG_DEACTIVATED && obj->behavior == beh) {
                found = 1;
                break;
            }
        }
        if (!found) {
            struct Object *pengu = spawn_object(gMarioState->marioObj,
                                                MODEL_PENGUIN, bhvRacingPenguin);
            if (pengu != NULL) {
                pengu->oPosX = pengu->oHomeX = -4952.0f;
                pengu->oPosY = pengu->oHomeY =  6656.0f;
                pengu->oPosZ = pengu->oHomeZ = -6075.0f;
                pengu->oFaceAngleYaw = pengu->oMoveAngleYaw = 0xC000;  /* 270 deg */
                pengu->oBhvParams        = RACING_PENGUIN_BP_THIN << 16;
                pengu->oBhvParams2ndByte = RACING_PENGUIN_BP_THIN;
            }
        }
    }
}

void practice_define_apply(void) {
    if (gMarioState != NULL) {
        if (gDefCoinOn) {
            s16 c = (s16) gDefCoinCount;
            gMarioState->numCoins = c;
            gHudDisplay.coins     = c;
        } else if (gDefineAttemptReset) {
            /* Fresh attempt with DEFINE off: zero the counter ourselves (the
               CHANGE_AREA reload never runs the vanilla course-entry zero).
               Plain sub-area warps don't set the flag, so mid-run area
               changes keep their coins exactly like vanilla. */
            gMarioState->numCoins = 0;
            gHudDisplay.coins     = 0;
        }
    }
    gDefineAttemptReset = 0;

    /* (red-coin progress is applied inside bhv_hidden_red_coin_star_init —
       the behavior init runs after this hook and owns the counter; with
       DEFINE RED off the re-init recounts vanilla-style on its own) */
}

#endif /* PRACTICE_ROM (VANILLA-PURE translation-unit gate) */
