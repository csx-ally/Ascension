#ifndef PRACTICE_AREA_RESET_H
#define PRACTICE_AREA_RESET_H
#include "../../../include/types.h"

/* ---------------------------------------------------------------------------
   Fast in-level reset support.

   A WARP_TYPE_CHANGE_AREA reload re-spawns an area's objects and rebuilds its
   collision WITHOUT re-decompressing the level (no MIO0), so it is near-instant
   and never blanks the framebuffer (no black/white load screen). The catch is
   SM64's respawn-info system: when a coin is collected or an enemy is killed,
   a DONT_RESPAWN bit is written into the area's macro-object list / spawn-info
   behaviorArgs, and that data is only rebuilt from ROM on a full level reload.
   So a plain CHANGE_AREA reload leaves collected coins / dead enemies gone.

   This module snapshots that respawn data the first time each area is entered
   (clean, right after it loads) and restores it immediately before a practice
   CHANGE_AREA reload, so EVERYTHING (coins, enemies, blocks) comes back fresh
   while keeping the reload instant and black-screen-free.
   --------------------------------------------------------------------------- */

/* Call every frame while in a level: snapshots the active area on first entry
   and invalidates all snapshots on a level change. */
void area_reset_track(void);

/* Arm a respawn-data restore for the given area index. The restore then happens
   inside warp_area() right before load_area() (see area_reset_restore_if_armed).
   Also captures the live coin count to restore on reload. */
void area_reset_arm(s16 areaIndex);

/* Called from warp_area() (engine) before unload/load. No-op unless armed by a
   practice reset, so normal sub-area door/pipe warps are unaffected. */
void area_reset_restore_if_armed(void);

/* Roll back the object-respawn state of every snapshotted area EXCEPT the one
   given (objects only, no coin count). Lets a LEVEL reset un-collect a star/coin
   grabbed in a sub-area you've since left, so it respawns on re-entry. */
void area_reset_restore_all_objects(s16 exceptArea);

/* Arm a clean-water rollback for every snapshotted area EXCEPT the given one. The
   restore is applied lazily, by area_reset_track, the frame each area next becomes
   current (gEnvironmentRegions can only address the current area). Fixes the WDW town:
   a basin-side LEVEL reset would otherwise leave the town's (diamond-changed) water
   stale, swinging the water-surface camera on descent. */
void area_reset_arm_water_others(s16 exceptArea);

#endif
