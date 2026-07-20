#ifndef SEGMENTS_H
#define SEGMENTS_H

#include "config.h"

/*
 * Memory addresses for segments. Ideally, this header file would not be
 * needed, and the addresses would be defined in sm64.ld and linker-inserted
 * into C code. However, there are some cases where that would not match, where
 * addresses are loaded using lui/ori rather than lui/addiu.
 * To avoid duplication, this file is included from sm64.ld. We make sure not
 * to cast the addresses to pointers in this file, since that would be invalid
 * linker script syntax.
*/

#define SEG_START         0x8005C000

#define SEG_FRAMEBUFFERS_SIZE (2 * SCREEN_WIDTH * SCREEN_HEIGHT * 3)
#define SEG_GODDARD_POOL_OFFSET 0x52000 // Offset from right side of pool
#define SEG_GODDARD       (SEG_POOL_END - SEG_GODDARD_POOL_OFFSET)

#ifndef USE_EXT_RAM /* Default: Runs out of memory quickly when importing custom assets. */

#define RDRAM_END         0x80400000

#define SEG_POOL_START    SEG_START
#define SEG_POOL_SIZE     0x165000
#define SEG_POOL_END      (SEG_POOL_START + SEG_POOL_SIZE)

#define SEG_BUFFERS       SEG_POOL_END

#ifdef VERSION_EU
#define SEG_ENGINE        0x8036FF00
#else
#define SEG_ENGINE        0x80378800
#endif

#define SEG_FRAMEBUFFERS  (RDRAM_END - SEG_FRAMEBUFFERS_SIZE)

#else /* USE_EXT_RAM — practice fork */

/*
 * The game itself keeps the RETAIL 4 MB memory map: zbuffer, pool, buffers,
 * main, engine and framebuffers all sit at their retail addresses, so the
 * RDRAM access pattern — and with it the lag-frame behavior — is identical
 * to a vanilla cart. (The old floating USE_EXT_RAM layout moved the pool and
 * framebuffers into the Expansion Pak, which made the RDP measurably FASTER
 * than vanilla = missing lag frames.)
 *
 * The Expansion Pak holds ONLY practice-private regions: the practice
 * code/data segment at its base and the savestate slots at its top. The
 * game pool never touches 0x80400000+.
 */

#define RDRAM_END         0x80400000

#define SEG_POOL_START    SEG_START
#define SEG_POOL_SIZE     0x165000
#define SEG_POOL_END      (SEG_POOL_START + SEG_POOL_SIZE)

#define SEG_BUFFERS       SEG_POOL_END

#ifdef VERSION_EU
#define SEG_ENGINE        0x8036FF00
#else
#define SEG_ENGINE        0x80378800
#endif

#define SEG_FRAMEBUFFERS  (RDRAM_END - SEG_FRAMEBUFFERS_SIZE)

/* Expansion Pak layout (0x80400000..0x80800000): practice segment at the
   bottom (loaded at boot by main_func, see src/game/main.c); savestate
   slots at the top (src/game/practice/savestates.c, SAVESTATE_EXP_BASE =
   0x80800000 - SAVESTATE_RESERVE = 0x80680000). */
#define EXPANSION_RAM_END 0x80800000
#define SAVESTATE_RESERVE 0x180000
#define SEG_PRACTICE      0x80400000
#define SEG_PRACTICE_END  (EXPANSION_RAM_END - SAVESTATE_RESERVE)

#endif

#endif // SEGMENTS_H
