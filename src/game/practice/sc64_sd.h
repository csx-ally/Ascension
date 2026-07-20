#ifndef PRACTICE_SC64_SD_H
#define PRACTICE_SC64_SD_H

#include "../../../include/types.h"

/* ---------------------------------------------------------------------------
   SC64 SD-card sector I/O (FatFs sits on top of this in diskio.c — M3).
   Protocol verified against the official SummerCart64 firmware. All calls run
   only at menu / run-stop points (the PI access blocks), never in gameplay.
   --------------------------------------------------------------------------- */

/* Return codes (0 = OK). Command errors come back as SC64_SD_ERR_BASE + the
   SC64 firmware error code; SC64_SD_ERR_TIMEOUT means no response (no SC64). */
#define SC64_SD_OK           0
#define SC64_SD_ERR_TIMEOUT  (-1)
#define SC64_SD_ERR_BASE     100

/* Self-test result codes (sc64_sd_selftest). 0 is reserved for "not run". */
#define SC64_SD_TEST_OK         1
#define SC64_SD_TEST_INIT_FAIL  2
#define SC64_SD_TEST_READ_FAIL  3
#define SC64_SD_TEST_NO_SIG     4

void sc64_sd_unlock(void);
void sc64_sd_lock(void);
s32  sc64_sd_init(void);
s32  sc64_sd_read(u32 lba, u32 count, void *dst);
s32  sc64_sd_write(u32 lba, u32 count, const void *src);
s32  sc64_sd_selftest(void);   /* safe, read-only: init + read LBA 0 + 0x55AA */

#endif /* PRACTICE_SC64_SD_H */
