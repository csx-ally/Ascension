#ifndef PRACTICE_GHOST_FS_H
#define PRACTICE_GHOST_FS_H

#include "../../../include/types.h"

/* ---------------------------------------------------------------------------
   Minimal FAT32 layer on top of sc64_sd.c (ghost M3). C89, if/else only (no
   switch -> no jr jump-tables, which the practice patcher forbids). Tailored to
   the ghost feature: mount, list a directory, read a whole file, and (write
   layer, added next) create files/dirs with atomic temp+rename.

   Names are 8.3 UPPERCASE ("/GHOSTS/BOB/G0001.UHG"). LFN entries on the card
   are skipped during scans; every long-named file still has an 8.3 alias, so
   everything stays reachable. The .uhg header is the source of truth for the
   menu display, so short on-disk names are fine.

   All access runs only at menu / run-stop points (SD I/O blocks the CPU).
   --------------------------------------------------------------------------- */

#define GFS_OK         0
#define GFS_ERR        (-1)   /* generic / SD error */
#define GFS_NOMOUNT    (-2)   /* not mounted / no FAT32 volume */
#define GFS_NOTFOUND   (-3)   /* path component missing */
#define GFS_TOOBIG     (-4)   /* file larger than caller's buffer */
#define GFS_FULL       (-5)   /* no free space (write) */
#define GFS_EXISTS     (-6)   /* (reserved) */

typedef struct {
    char name[13];   /* "NAME.EXT" + NUL */
    u32  size;       /* bytes (0 for directories) */
    u32  firstClus;  /* first cluster */
    u8   isDir;
} GfsEntry;

s32 gfs_mount(void);                                              /* read MBR+BPB */
s32 gfs_list_dir(const char *path, GfsEntry *out, s32 max, s32 *count);
s32 gfs_read_file(const char *path, void *buf, u32 cap, u32 *outLen);
s32 gfs_read_head(const char *path, void *buf, u32 cap, u32 *outLen);  /* first <=cap bytes */

/* write layer (atomic temp+rename, verifies clusters before publishing) */
s32 gfs_write_file(const char *path, const void *buf, u32 len);
s32 gfs_delete(const char *path);
s32 gfs_mkdir_p(const char *path);
s32 gfs_selftest_write(void);  /* safe: writes /AGHWTEST.TXT, reads back */

#endif /* PRACTICE_GHOST_FS_H */
