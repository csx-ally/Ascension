#include "config.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM

#include "area_reset.h"
#include "../area.h"          /* gAreaData, gCurrAreaIndex, gCurrLevelNum, gCurrentArea, struct Area */
#include "../level_update.h"  /* gHudDisplay */
#include "practice_main.h"    /* gPracticeScenario / PRACTICE_SCENARIO_* (WDW town) */
#include "../../../include/level_table.h"  /* LEVEL_WDW */
#include "../../../include/types.h"

extern struct MarioState *gMarioState;
extern s16 *gEnvironmentRegions;   /* live water-box heights (object_list_processor.c) */

/* Per-area snapshot of the respawn-relevant object data, captured clean on the
   first frame each area becomes active and restored before a practice reload. */
#define AR_MAX_AREAS 8
#define AR_MAX_MACRO 192   /* macro-object records per area (TTC area 1 ~110) */
#define AR_MAX_SPAWN 128   /* level-script spawn objects per area */

/* Each macro record is 5 s16; the 5th (index 4) holds the behavior params, the
   high byte of which is where the DONT_RESPAWN bits are OR'd in. We snapshot
   that whole s16 (the high byte may also encode a real param that the respawn
   OR would clobber, so masking is not enough — we restore the original value). */
static s16 sMacroParams[AR_MAX_AREAS][AR_MAX_MACRO];
static s16 sMacroCount[AR_MAX_AREAS];

/* Spawn-info objects record death/collection in spawnInfo->behaviorArg. */
static u32 sSpawnArgs[AR_MAX_AREAS][AR_MAX_SPAWN];
static s16 sSpawnCount[AR_MAX_AREAS];

static s16 sEntryCoins[AR_MAX_AREAS];
static u8  sSnapTaken[AR_MAX_AREAS];

/* clean water-box heights per area. Behaviors like the JRB ship chests
   (treasure_chest.inc.c: gEnvironmentRegions[6]=-335) drain/raise the water by
   writing the LIVE gEnvironmentRegions array, which lives in the level segment.
   CHANGE_AREA doesn't re-decompress that segment, so the drained height persists
   across an L-reset (savestates already snapshot it, hence those reset fine).
   Snapshot the clean array on first entry; restore it on the armed reset. */
#define AR_ENV_SNAP 128            /* 1 + 6*boxes; boxes are few (matches savestate) */
static s16 sEnvRegions[AR_MAX_AREAS][AR_ENV_SNAP];
static s16 sEnvCount[AR_MAX_AREAS];

/* WDW-town camera fix (2026-06-26): per-area "restore this area's clean water the
   next time it becomes current" flag. restore_water_current can only ever write the
   CURRENT area's boxes (gEnvironmentRegions only points at gCurrAreaIndex — a hard rule,
   writing a foreign slot corrupts memory). So a LEVEL reset, which resets INTO area 1,
   cannot roll back the water of a sub-area you've LEFT. WDW's town (area 2) is a
   TERRAIN_WATER area with its own water diamonds but — unlike the basin — NO
   geo_wdw_set_initial_water_level node, so once a diamond changes its water nothing
   re-forces it; CHANGE_AREA never re-decompresses the segment, so the town water stays
   stale and the water-surface camera swings on the next descent (a full CHANGE_LEVEL /
   STAR reset re-decompresses, hence "works via Star select"). We arm the OTHER visited
   areas here and lazily restore each one's clean first-entry water the frame it next
   becomes active — honoring the gEnvironmentRegions-is-current-only rule. */
static u8  sWaterRestoreArmed[AR_MAX_AREAS];

static s16 sTrkLevel = -1;
static s16 sTrkAct   = -1;
static s16 sRestoreArmed = 0;
static s16 sRestoreArea  = 0;

static void restore_water_current(void);   /* fwd: used by area_reset_track (lazy restore) */

/* Walk a macro-object list exactly like spawn_macro_objects: records of 5
   s16, ending at -1 or a preset id below the valid range. */
static void snapshot_area(s16 idx) {
    struct Area *a;
    s16 *p;
    struct SpawnInfo *si;
    s16 n;

    if (idx < 0 || idx >= AR_MAX_AREAS) return;
    a = &gAreaData[idx];

    n = 0;
    p = a->macroObjects;
    if (p != NULL) {
        while (n < AR_MAX_MACRO) {
            if (*p == -1) break;
            if (((*p & 0x1FF) - 31) < 0) break;
            sMacroParams[idx][n] = p[4];
            p += 5;
            n++;
        }
    }
    sMacroCount[idx] = n;

    n = 0;
    si = a->objectSpawnInfos;
    while (si != NULL && n < AR_MAX_SPAWN) {
        sSpawnArgs[idx][n] = si->behaviorArg;
        si = si->next;
        n++;
    }
    sSpawnCount[idx] = n;

    sEntryCoins[idx] = (gMarioState != NULL) ? gMarioState->numCoins : 0;

    /* WDW TOWN: do NOT force a water level any more. The natural water that
       the level decompresses to (what a CHANGE_LEVEL / STAR-select reset produces)
       is the one the user wants — so just snapshot it untouched, and the WARP/LEVEL
       (CHANGE_AREA) restore below reproduces the SAME water as a STAR-select reset. */

    /* Snapshot the clean water-box heights (this runs for gCurrAreaIndex, so
       gEnvironmentRegions points at THIS area's boxes). */
    sEnvCount[idx] = 0;
    if (gEnvironmentRegions != NULL) {
        s32 i;
        s32 c = 1 + (s32) gEnvironmentRegions[0] * 6;
        if (c > AR_ENV_SNAP) c = AR_ENV_SNAP;
        for (i = 0; i < c; i++) sEnvRegions[idx][i] = gEnvironmentRegions[i];
        sEnvCount[idx] = (s16) c;
    }

    sSnapTaken[idx] = 1;
}

static void restore_area(s16 idx, s32 restoreCoins) {
    struct Area *a;
    s16 *p;
    struct SpawnInfo *si;
    s16 n;

    if (idx < 0 || idx >= AR_MAX_AREAS || !sSnapTaken[idx]) return;
    a = &gAreaData[idx];

    n = 0;
    p = a->macroObjects;
    if (p != NULL) {
        while (n < sMacroCount[idx]) {
            p[4] = sMacroParams[idx][n];
            p += 5;
            n++;
        }
    }

    /* Spawn-info objects: clear the DONT_RESPAWN bit (0xFF << 8 = bits 8-15) IN PLACE so
       collected ones respawn — do NOT restore the whole behaviorArg from the by-index
       snapshot. objectSpawnInfos is a LINKED LIST that the level script REBUILDS on every
       CHANGE_LEVEL under the then-current gCurrActNum (act-gated membership). If the list
       was rebuilt with a different act/order after the snapshot was taken, the by-index
       restore (sSpawnArgs[idx][n] -> n-th node) writes the WRONG object's behaviorArg onto
       each node, clobbering the VARIANT byte oBhvParams2ndByte (bits 16-23) — that made the
       BoB Koopa the Quick respawn as the small NORMAL koopa, and crashed the SSL Tox-Box on a
       garbage sToxBoxActionTables index. Clearing the bit in
       place is index-free and never touches the variant byte. (Macro objects above keep the
       snapshot restore: their array is fixed/segment-resident and the variant SHARES the
       DONT_RESPAWN byte, so masking there is not enough.) */
    si = a->objectSpawnInfos;
    while (si != NULL) {
        si->behaviorArg &= ~0x0000FF00u;   /* RESPAWN_INFO_DONT_RESPAWN (0xFF) << 8 */
        si = si->next;
    }

    /* Only the area we are resetting INTO should pull its coin count back; the
       other areas are rolled back for their objects only (their coin snapshot
       isn't the count we're returning to). */
    if (restoreCoins && gMarioState != NULL) {
        gMarioState->numCoins = sEntryCoins[idx];
        gHudDisplay.coins = sEntryCoins[idx];
    }
}

void area_reset_track(void) {
    if (gCurrentArea == NULL) return;

    /* New level visit: the level was decompressed fresh from ROM, so every
       area's respawn data is clean again — invalidate all snapshots. */
    if (gCurrLevelNum != sTrkLevel || gCurrActNum != sTrkAct) {
        s16 i;
        for (i = 0; i < AR_MAX_AREAS; i++) {
            sSnapTaken[i] = 0;
            sWaterRestoreArmed[i] = 0;   /* a CHANGE_LEVEL re-decompresses = water already fresh */
        }
        sTrkLevel = gCurrLevelNum;
        sTrkAct   = gCurrActNum;
    }

    /* WDW-town fix: if this area's water was armed for rollback by a LEVEL reset
       (taken while standing elsewhere), restore its clean first-entry water NOW —
       this is the first frame it is the current area, so gEnvironmentRegions points
       at its boxes, and we run before area_update_objects, i.e. before the water
       diamonds / changing-water behavior re-read the level. */
    if (gCurrAreaIndex >= 0 && gCurrAreaIndex < AR_MAX_AREAS
        && sWaterRestoreArmed[gCurrAreaIndex]) {
        sWaterRestoreArmed[gCurrAreaIndex] = 0;
        restore_water_current();
    }

    /* Snapshot each area the first time it becomes active (runs in
       practice_main_update, before area_update_objects, so the data is still
       clean — nothing collected yet this frame). */
    if (gCurrAreaIndex >= 0 && gCurrAreaIndex < AR_MAX_AREAS && !sSnapTaken[gCurrAreaIndex]) {
        snapshot_area(gCurrAreaIndex);
    }
}

void area_reset_arm(s16 areaIndex) {
    sRestoreArmed = 1;
    sRestoreArea  = areaIndex;
}

/* restore the live water-box heights for the CURRENT area. Called from
   warp_area before unload/load, where gEnvironmentRegions still points at the
   current area's boxes (= the WARP-reset target). Re-pointing in load_area keeps
   the same (now-restored) segment data, so the water is back at its clean level
   (fixes JRB ship chests staying drained after a WARP/L-reset). */
static void restore_water_current(void) {
    s16 idx = gCurrAreaIndex;
    s32 i;
    s32 cnt;
    s32 live;
    if (idx < 0 || idx >= AR_MAX_AREAS || !sSnapTaken[idx]) return;
    if (gEnvironmentRegions == NULL || sEnvCount[idx] <= 0) return;
    cnt  = sEnvCount[idx];
    live = 1 + (s32) gEnvironmentRegions[0] * 6;   /* never write past the live array */
    if (cnt > live) cnt = live;
    for (i = 0; i < cnt; i++) gEnvironmentRegions[i] = sEnvRegions[idx][i];
}

void area_reset_restore_if_armed(void) {
    if (!sRestoreArmed) return;
    sRestoreArmed = 0;
    restore_area(sRestoreArea, 1);
    /* Coin-respawn fix (2026-06-26): roll back the OTHER visited areas HERE, inside
       warp_area's behavior-free CHANGE_AREA window, NOT on the L-press frame. On the
       L-press frame the reset runs before that frame's area_update_objects, so any live
       behavior in the area you're standing in re-dirties the just-cleaned segment the same
       frame — bhv_coin_formation_loop re-stamps oCoinCollectedFlags into the macro
       DONT_RESPAWN byte EVERY frame, and a coin grabbed on the reset frame gets its bit set
       after the clean. If that area is a SUB-area (LEVEL reset forces the target to area 1,
       so target != current), the armed restore above only fixes the TARGET, leaving the
       re-dirtied sub-area dirty -> its coin rings/lines don't respawn on revisit ("coins
       SOMETIMES don't come back"). Running it here, after behaviors have stopped for the
       warp, makes every area's clean respawn data stick. exceptArea = the target (already
       restored with its coin count just above). */
    area_reset_restore_all_objects(sRestoreArea);
    restore_water_current();
}

/* Roll back the object-respawn state of every OTHER snapshotted area (objects
   only, no coin count). Used by the LEVEL reset so a star/coin collected in a
   sub-area you've since left (e.g. the SSL pyramid) respawns when you walk back
   in — otherwise only the area being reset into got rolled back, and the other
   area kept its "collected" spawn info so the star never came back. */
void area_reset_restore_all_objects(s16 exceptArea) {
    s16 i;
    for (i = 0; i < AR_MAX_AREAS; i++) {
        if (i != exceptArea && sSnapTaken[i]) {
            restore_area(i, 0);
        }
    }
}

/* WDW-town camera fix: arm a clean-water rollback for every snapshotted area EXCEPT the
   reset target. We can't restore a non-current area's water here (gEnvironmentRegions only
   addresses the current area), so we defer it: area_reset_track applies the restore the
   frame each armed area next becomes current. Do NOT arm the target (it's restored by
   restore_water_current in the armed path, and the WDW basin re-forces its own water via
   geo_wdw_set_initial_water_level anyway). Only LEVEL resets call this (WARP stays in the
   current sub-area, whose water restore_water_current already handles). */
void area_reset_arm_water_others(s16 exceptArea) {
    s16 i;
    for (i = 0; i < AR_MAX_AREAS; i++) {
        if (i != exceptArea && sSnapTaken[i]) {
            sWaterRestoreArmed[i] = 1;
        }
    }
}

#endif /* PRACTICE_ROM (VANILLA-PURE translation-unit gate) */
