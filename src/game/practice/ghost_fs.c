#include <ultra64.h>
#include "config.h"
/* VANILLA-PURE translation-unit gate. */
#if PRACTICE_ROM
#if PRACTICE_ENABLE_GHOSTS

#include "ghost_fs.h"
#include "sc64_sd.h"
#include "ghost.h"                     /* gGhostBackend / GHOST_BACKEND_* */
#include "../../../include/macros.h"   /* ALIGNED8 */

/* ---------------------------------------------------------------------------
   Volume layout (filled by gfs_mount)
   --------------------------------------------------------------------------- */
static s32 sMounted    = 0;
static u32 sFatLba     = 0;   /* first FAT sector (absolute LBA) */
static u32 sDataLba    = 0;   /* first data sector (cluster 2) */
static u32 sRootClus   = 2;   /* root directory first cluster */
static u32 sSecPerClus = 1;
static u32 sNumFats    = 2;
static u32 sFatSizeSec = 0;

/* one cached FAT sector + one scratch sector */
ALIGNED8 static u8 sFatBuf[512];
static u32 sFatBufLba = 0xFFFFFFFFu;
ALIGNED8 static u8 sSec[512];

/* little-endian field readers / writers */
static u32 le16(const u8 *p) { return (u32) p[0] | ((u32) p[1] << 8); }
static u32 le32(const u8 *p) {
    return (u32) p[0] | ((u32) p[1] << 8) | ((u32) p[2] << 16) | ((u32) p[3] << 24);
}
static void put16(u8 *p, u32 v) { p[0] = (u8) v; p[1] = (u8) (v >> 8); }
static void put32(u8 *p, u32 v) {
    p[0] = (u8) v; p[1] = (u8) (v >> 8); p[2] = (u8) (v >> 16); p[3] = (u8) (v >> 24);
}

static s32 rd1(u32 lba, u8 *buf) {
    return (sc64_sd_read(lba, 1u, buf) == SC64_SD_OK) ? GFS_OK : GFS_ERR;
}
static s32 wr1(u32 lba, const u8 *buf) {
    return (sc64_sd_write(lba, 1u, buf) == SC64_SD_OK) ? GFS_OK : GFS_ERR;
}

/* write-layer scratch + allocator state */
ALIGNED8 static u8 sFatWr[512];          /* FAT read-modify-write (separate) */
ALIGNED8 static u8 sZero[512];           /* a zeroed sector */
static u32 sNextFree = 2;                /* allocator scan hint */
static u32 sMaxClus  = 0;                /* highest valid cluster number */

/* ---------------------------------------------------------------------------
   Mount: parse the MBR partition table (or a superfloppy BPB) and the FAT32 BPB.
   --------------------------------------------------------------------------- */
s32 gfs_mount(void) {
    u32 partLba = 0;
    u32 reserved, bytesPerSec;

    /* CONNECTION gate (GHOSTS > CONNECTION): the SD/FAT32 path only exists on real
       N64 hardware via the SC64 flashcart. With CONNECTION = EMU there is no SC64,
       so refuse to mount — this disables folder creation, ghost saving AND SD
       loading, and (importantly) prevents poking SC64 PI registers under an
       emulator. EMU ghosts come from the embedded ROM pack instead. */
    if (gGhostBackend != GHOST_BACKEND_SC64) return GFS_NOMOUNT;

    sMounted   = 0;
    sFatBufLba = 0xFFFFFFFFu;

    /* Make the layer self-sufficient: ensure the card is unlocked + initialized
       (SD init is idempotent). Otherwise a mount before any SD TEST fails. */
    if (sc64_sd_init() != SC64_SD_OK) return GFS_NOMOUNT;

    if (rd1(0u, sSec) != GFS_OK) return GFS_ERR;
    if (sSec[510] != 0x55 || sSec[511] != 0xAA) return GFS_NOMOUNT;

    /* MBR partition 0 (offset 0x1BE): type 0x0B/0x0C = FAT32(/LBA). If present,
       the BPB is at its start LBA; otherwise treat LBA 0 as the BPB. */
    {
        u8 type = sSec[0x1BE + 4];
        if (type == 0x0B || type == 0x0C) {
            partLba = le32(&sSec[0x1BE + 8]);
            if (rd1(partLba, sSec) != GFS_OK) return GFS_ERR;
            if (sSec[510] != 0x55 || sSec[511] != 0xAA) return GFS_NOMOUNT;
        }
    }

    bytesPerSec = le16(&sSec[0x0B]);
    if (bytesPerSec != 512) return GFS_NOMOUNT;     /* only 512 B sectors */
    sSecPerClus = sSec[0x0D];
    reserved    = le16(&sSec[0x0E]);
    sNumFats    = sSec[0x10];
    sFatSizeSec = le32(&sSec[0x24]);                /* sectors per FAT (FAT32) */
    sRootClus   = le32(&sSec[0x2C]);
    if (sSecPerClus == 0 || sFatSizeSec == 0 || sRootClus < 2) return GFS_NOMOUNT;

    sFatLba  = partLba + reserved;
    sDataLba = sFatLba + sNumFats * sFatSizeSec;

    /* highest valid cluster number = countOfClusters + 1 (clusters start at 2) */
    {
        u32 totSec = le32(&sSec[0x20]);
        u32 dataSec;
        if (totSec == 0) totSec = le16(&sSec[0x13]);
        dataSec  = totSec - reserved - sNumFats * sFatSizeSec;
        sMaxClus = dataSec / sSecPerClus + 1u;
    }
    sNextFree = 2;

    {   /* keep a zeroed sector handy for clearing new clusters */
        s32 i;
        for (i = 0; i < 512; i++) sZero[i] = 0;
    }

    sMounted = 1;
    return GFS_OK;
}

static u32 clus_lba(u32 clus) {
    return sDataLba + (clus - 2u) * sSecPerClus;
}

/* Next cluster in the chain, or >=0x0FFFFFF8 for end-of-chain. */
static u32 fat_next(u32 clus) {
    u32 off = clus * 4u;
    u32 lba = sFatLba + off / 512u;
    u32 idx = off % 512u;
    if (lba != sFatBufLba) {
        if (rd1(lba, sFatBuf) != GFS_OK) return 0x0FFFFFFFu;
        sFatBufLba = lba;
    }
    return le32(&sFatBuf[idx]) & 0x0FFFFFFFu;
}

static s32 clus_eoc(u32 clus) {
    return (clus < 2u || clus >= 0x0FFFFFF8u);
}

/* Convert "G0001.UHG" to the raw 11-byte 8.3 form (space padded, uppercase). */
static void name_to_83(const char *name, char out[11]) {
    s32 i = 0, o = 0;
    for (i = 0; i < 11; i++) out[i] = ' ';
    o = 0;
    while (*name && *name != '.' && o < 8) {
        char c = *name++;
        if (c >= 'a' && c <= 'z') c = (char) (c - 32);
        out[o++] = c;
    }
    while (*name && *name != '.') name++;
    if (*name == '.') {
        name++;
        o = 8;
        while (*name && o < 11) {
            char c = *name++;
            if (c >= 'a' && c <= 'z') c = (char) (c - 32);
            out[o++] = c;
        }
    }
}

/* Render a raw 11-byte 8.3 entry name into "NAME.EXT" (NUL-terminated). */
static void name_from_83(const u8 *raw, char *out) {
    s32 i, o = 0;
    for (i = 0; i < 8; i++) {
        if (raw[i] == ' ') break;
        out[o++] = (char) raw[i];
    }
    if (raw[8] != ' ') {
        out[o++] = '.';
        for (i = 8; i < 11; i++) {
            if (raw[i] == ' ') break;
            out[o++] = (char) raw[i];
        }
    }
    out[o] = '\0';
}

/* Find an 8.3 entry by raw name in directory dirClus. Returns GFS_OK and
   fills the clus/size/attr outputs, or GFS_NOTFOUND. */
static s32 dir_find(u32 dirClus, const char name11[11],
                    u32 *clus, u32 *size, u8 *attr) {
    u32 cur = dirClus;
    while (!clus_eoc(cur)) {
        u32 s;
        for (s = 0; s < sSecPerClus; s++) {
            s32 e;
            if (rd1(clus_lba(cur) + s, sSec) != GFS_OK) return GFS_ERR;
            for (e = 0; e < 512; e += 32) {
                u8 *d = &sSec[e];
                u8 a;
                if (d[0] == 0x00) return GFS_NOTFOUND;   /* end of directory */
                if (d[0] == 0xE5) continue;              /* deleted */
                a = d[11];
                if ((a & 0x0F) == 0x0F) continue;        /* LFN part */
                if (a & 0x08) continue;                  /* volume label */
                {
                    s32 i, match = 1;
                    for (i = 0; i < 11; i++) {
                        if ((char) d[i] != name11[i]) { match = 0; break; }
                    }
                    if (match) {
                        if (clus) *clus = (le16(&d[20]) << 16) | le16(&d[26]);
                        if (size) *size = le32(&d[28]);
                        if (attr) *attr = a;
                        return GFS_OK;
                    }
                }
            }
        }
        cur = fat_next(cur);
    }
    return GFS_NOTFOUND;
}

/* Resolve an absolute "/A/B/C" path to its cluster/size/attr. */
static s32 resolve(const char *path, u32 *outClus, u32 *outSize, u8 *outAttr) {
    u32 cur = sRootClus;
    u32 clus = sRootClus, size = 0;
    u8  attr = 0x10;
    const char *p = path;

    if (*p == '/') p++;
    if (*p == '\0') {                  /* root directory itself */
        if (outClus) *outClus = sRootClus;
        if (outSize) *outSize = 0;
        if (outAttr) *outAttr = 0x10;
        return GFS_OK;
    }
    while (*p) {
        char comp[16];
        char n11[11];
        s32 ci = 0;
        s32 r;
        while (*p && *p != '/' && ci < 15) comp[ci++] = *p++;
        comp[ci] = '\0';
        while (*p == '/') p++;
        name_to_83(comp, n11);
        r = dir_find(cur, n11, &clus, &size, &attr);
        if (r != GFS_OK) return r;
        if (*p) {                      /* more components -> must be a dir */
            if (!(attr & 0x10)) return GFS_NOTFOUND;
            cur = clus;
        }
    }
    if (outClus) *outClus = clus;
    if (outSize) *outSize = size;
    if (outAttr) *outAttr = attr;
    return GFS_OK;
}

s32 gfs_list_dir(const char *path, GfsEntry *out, s32 max, s32 *count) {
    u32 dirClus;
    u8  attr;
    u32 cur;
    s32 n = 0;

    if (count) *count = 0;
    if (!sMounted) return GFS_NOMOUNT;
    if (resolve(path, &dirClus, NULL, &attr) != GFS_OK) return GFS_NOTFOUND;
    if (!(attr & 0x10)) return GFS_NOTFOUND;   /* not a directory */

    cur = dirClus;
    while (!clus_eoc(cur) && n < max) {
        u32 s;
        for (s = 0; s < sSecPerClus && n < max; s++) {
            s32 e;
            if (rd1(clus_lba(cur) + s, sSec) != GFS_OK) return GFS_ERR;
            for (e = 0; e < 512 && n < max; e += 32) {
                u8 *d = &sSec[e];
                u8 a;
                if (d[0] == 0x00) { if (count) *count = n; return GFS_OK; }
                if (d[0] == 0xE5) continue;
                a = d[11];
                if ((a & 0x0F) == 0x0F) continue;
                if (a & 0x08) continue;
                if (d[0] == '.') continue;     /* "." / ".." */
                name_from_83(d, out[n].name);
                out[n].size      = le32(&d[28]);
                out[n].firstClus = (le16(&d[20]) << 16) | le16(&d[26]);
                out[n].isDir     = (a & 0x10) ? 1 : 0;
                n++;
            }
        }
        cur = fat_next(cur);
    }
    if (count) *count = n;
    return GFS_OK;
}

s32 gfs_read_file(const char *path, void *buf, u32 cap, u32 *outLen) {
    u32 clus, size;
    u8  attr;
    u8 *dst = (u8 *) buf;
    u32 remain;
    u32 cur;

    if (outLen) *outLen = 0;
    if (!sMounted) return GFS_NOMOUNT;
    if (resolve(path, &clus, &size, &attr) != GFS_OK) return GFS_NOTFOUND;
    if (attr & 0x10) return GFS_NOTFOUND;     /* it's a directory */
    if (size > cap) return GFS_TOOBIG;

    remain = size;
    cur = clus;
    while (remain > 0 && !clus_eoc(cur)) {
        u32 s;
        for (s = 0; s < sSecPerClus && remain > 0; s++) {
            u32 n;
            if (rd1(clus_lba(cur) + s, sSec) != GFS_OK) return GFS_ERR;
            n = (remain > 512u) ? 512u : remain;
            {
                u32 i;
                for (i = 0; i < n; i++) dst[i] = sSec[i];
            }
            dst    += n;
            remain -= n;
        }
        cur = fat_next(cur);
    }
    if (outLen) *outLen = size - remain;
    return (remain == 0) ? GFS_OK : GFS_ERR;
}

/* Read only the FIRST up-to-`cap` bytes of a file (the .uhg header) without
   requiring the whole file to fit in the buffer — the ghost browser peeks every
   file's header this way (one cluster read each) instead of loading whole ghosts. */
s32 gfs_read_head(const char *path, void *buf, u32 cap, u32 *outLen) {
    u32 clus, size, want;
    u8  attr;
    u8 *dst = (u8 *) buf;
    u32 remain, cur;

    if (outLen) *outLen = 0;
    if (!sMounted) return GFS_NOMOUNT;
    if (resolve(path, &clus, &size, &attr) != GFS_OK) return GFS_NOTFOUND;
    if (attr & 0x10) return GFS_NOTFOUND;
    want = (size < cap) ? size : cap;
    remain = want;
    cur = clus;
    while (remain > 0 && !clus_eoc(cur)) {
        u32 s;
        for (s = 0; s < sSecPerClus && remain > 0; s++) {
            u32 n, i;
            if (rd1(clus_lba(cur) + s, sSec) != GFS_OK) return GFS_ERR;
            n = (remain > 512u) ? 512u : remain;
            for (i = 0; i < n; i++) dst[i] = sSec[i];
            dst    += n;
            remain -= n;
        }
        cur = fat_next(cur);
    }
    if (outLen) *outLen = want - remain;
    return GFS_OK;
}

/* ---------------------------------------------------------------------------
   Write layer. Safety: only ever touches clusters the FAT marks FREE; updates
   every FAT copy; writes data then re-reads + compares the clusters before
   publishing; uses temp-name + rename so a crash never replaces a good file
   with a partial one. A bug here can only leak free space (chkdsk reclaims),
   not damage existing files.
   --------------------------------------------------------------------------- */

/* Set FAT entry `clus` = `val` in every FAT copy (preserves the top nibble). */
static s32 fat_set(u32 clus, u32 val) {
    u32 off    = clus * 4u;
    u32 within = off % 512u;
    u32 base   = off / 512u;
    u32 f;
    for (f = 0; f < sNumFats; f++) {
        u32 lba = sFatLba + f * sFatSizeSec + base;
        u32 cur;
        if (rd1(lba, sFatWr) != GFS_OK) return GFS_ERR;
        cur = le32(&sFatWr[within]);
        put32(&sFatWr[within], (cur & 0xF0000000u) | (val & 0x0FFFFFFFu));
        if (wr1(lba, sFatWr) != GFS_OK) return GFS_ERR;
    }
    sFatBufLba = 0xFFFFFFFFu;   /* invalidate fat_next's read cache */
    return GFS_OK;
}

/* Find a free cluster, reserve it as EOC, return its number (0 = disk full). */
static u32 fat_alloc(void) {
    u32 c;
    for (c = sNextFree; c <= sMaxClus; c++) {
        if (fat_next(c) == 0u) {
            if (fat_set(c, 0x0FFFFFFFu) != GFS_OK) return 0;
            sNextFree = c + 1u;
            return c;
        }
    }
    for (c = 2u; c < sNextFree && c <= sMaxClus; c++) {
        if (fat_next(c) == 0u) {
            if (fat_set(c, 0x0FFFFFFFu) != GFS_OK) return 0;
            sNextFree = c + 1u;
            return c;
        }
    }
    return 0;
}

static s32 fat_free_chain(u32 first) {
    u32 c = first;
    while (!clus_eoc(c)) {
        u32 nxt = fat_next(c);
        if (fat_set(c, 0u) != GFS_OK) return GFS_ERR;
        c = nxt;
    }
    return GFS_OK;
}

static s32 clus_zero(u32 clus) {
    u32 s;
    for (s = 0; s < sSecPerClus; s++) {
        if (wr1(clus_lba(clus) + s, sZero) != GFS_OK) return GFS_ERR;
    }
    return GFS_OK;
}

static void write_entry(u8 *d, const char name11[11], u8 attr, u32 firstClus, u32 size) {
    s32 i;
    for (i = 0; i < 11; i++) d[i] = (u8) name11[i];
    d[11] = attr;
    for (i = 12; i < 32; i++) d[i] = 0;
    put16(&d[20], firstClus >> 16);
    put16(&d[26], firstClus & 0xFFFFu);
    put32(&d[28], size);
}

/* Locate an existing entry's sector LBA + byte offset (for delete / rename). */
static s32 dir_find_slot(u32 dirClus, const char name11[11], u32 *outLba, s32 *outOff) {
    u32 cur = dirClus;
    while (!clus_eoc(cur)) {
        u32 s;
        for (s = 0; s < sSecPerClus; s++) {
            u32 lba = clus_lba(cur) + s;
            s32 e;
            if (rd1(lba, sSec) != GFS_OK) return GFS_ERR;
            for (e = 0; e < 512; e += 32) {
                u8 *d = &sSec[e];
                u8 a;
                if (d[0] == 0x00) return GFS_NOTFOUND;
                if (d[0] == 0xE5) continue;
                a = d[11];
                if ((a & 0x0F) == 0x0F) continue;
                if (a & 0x08) continue;
                {
                    s32 i, match = 1;
                    for (i = 0; i < 11; i++) if ((char) d[i] != name11[i]) { match = 0; break; }
                    if (match) { if (outLba) *outLba = lba; if (outOff) *outOff = e; return GFS_OK; }
                }
            }
        }
        cur = fat_next(cur);
    }
    return GFS_NOTFOUND;
}

/* Mark an entry deleted (0xE5). Caller frees its cluster chain separately. */
static s32 dir_del(u32 dirClus, const char name11[11]) {
    u32 lba; s32 off;
    if (dir_find_slot(dirClus, name11, &lba, &off) != GFS_OK) return GFS_NOTFOUND;
    if (rd1(lba, sSec) != GFS_OK) return GFS_ERR;
    sSec[off] = 0xE5;
    return wr1(lba, sSec);
}

/* Add a new 8.3 entry. Reuses a deleted/empty slot, extends the dir if full. */
static s32 dir_add_entry(u32 dirClus, const char name11[11], u8 attr,
                         u32 firstClus, u32 size) {
    u32 cur = dirClus, prev = 0;
    while (!clus_eoc(cur)) {
        u32 s;
        for (s = 0; s < sSecPerClus; s++) {
            u32 lba = clus_lba(cur) + s;
            s32 e;
            if (rd1(lba, sSec) != GFS_OK) return GFS_ERR;
            for (e = 0; e < 512; e += 32) {
                if (sSec[e] == 0x00 || sSec[e] == 0xE5) {
                    write_entry(&sSec[e], name11, attr, firstClus, size);
                    return wr1(lba, sSec);
                }
            }
        }
        prev = cur;
        cur = fat_next(cur);
    }
    /* directory full -> extend by one zeroed cluster */
    {
        u32 nc = fat_alloc();
        if (nc == 0) return GFS_FULL;
        if (fat_set(prev, nc) != GFS_OK) return GFS_ERR;
        if (clus_zero(nc) != GFS_OK) return GFS_ERR;
        if (rd1(clus_lba(nc), sSec) != GFS_OK) return GFS_ERR;
        write_entry(&sSec[0], name11, attr, firstClus, size);
        return wr1(clus_lba(nc), sSec);
    }
}

/* Re-read the data clusters and confirm they hold exactly `src`/`len`. */
static s32 verify_chain(u32 first, const u8 *src, u32 len) {
    u32 cur = first, off = 0;
    while (off < len && !clus_eoc(cur)) {
        u32 s;
        for (s = 0; s < sSecPerClus && off < len; s++) {
            u32 n = (len - off > 512u) ? 512u : (len - off);
            u32 j;
            if (rd1(clus_lba(cur) + s, sSec) != GFS_OK) return 0;
            for (j = 0; j < n; j++) if (sSec[j] != src[off + j]) return 0;
            off += n;
        }
        cur = fat_next(cur);
    }
    return (off == len) ? 1 : 0;
}

/* Split "/A/B/leaf" into parent path ("/A/B" or "/") and leaf ("leaf"). */
static void path_split(const char *path, char *pbuf, char *lbuf) {
    s32 last = -1, i, o;
    for (i = 0; path[i]; i++) if (path[i] == '/') last = i;
    if (last <= 0) { pbuf[0] = '/'; pbuf[1] = '\0'; }
    else { for (i = 0; i < last; i++) pbuf[i] = path[i]; pbuf[i] = '\0'; }
    o = 0;
    for (i = last + 1; path[i]; i++) lbuf[o++] = path[i];
    lbuf[o] = '\0';
}

s32 gfs_mkdir_p(const char *path) {
    u32 cur = sRootClus;
    const char *p = path;
    if (!sMounted) return GFS_NOMOUNT;
    if (*p == '/') p++;
    while (*p) {
        char comp[16];
        char n11[11];
        s32 ci = 0;
        u32 clus;
        u8  attr;
        while (*p && *p != '/' && ci < 15) comp[ci++] = *p++;
        comp[ci] = '\0';
        while (*p == '/') p++;
        name_to_83(comp, n11);
        if (dir_find(cur, n11, &clus, NULL, &attr) == GFS_OK) {
            if (!(attr & 0x10)) return GFS_ERR;   /* exists as a file */
            cur = clus;
        } else {
            u32 nc = fat_alloc();
            if (nc == 0) return GFS_FULL;
            if (clus_zero(nc) != GFS_OK) return GFS_ERR;
            {
                char dot[11], dd[11];
                s32 i;
                for (i = 0; i < 11; i++) { dot[i] = ' '; dd[i] = ' '; }
                dot[0] = '.';  dd[0] = '.'; dd[1] = '.';
                if (rd1(clus_lba(nc), sSec) != GFS_OK) return GFS_ERR;
                write_entry(&sSec[0],  dot, 0x10, nc, 0);
                write_entry(&sSec[32], dd,  0x10, (cur == sRootClus) ? 0u : cur, 0);
                if (wr1(clus_lba(nc), sSec) != GFS_OK) return GFS_ERR;
            }
            if (dir_add_entry(cur, n11, 0x10, nc, 0) != GFS_OK) return GFS_ERR;
            cur = nc;
        }
    }
    return GFS_OK;
}

/* Delete a file: free its cluster chain + mark the dir entry deleted (0xE5). */
s32 gfs_delete(const char *path) {
    char pbuf[80], lbuf[16];
    char leaf11[11];
    u32 dirClus, oc = 0;
    u8  dattr;
    if (!sMounted) return GFS_NOMOUNT;
    path_split(path, pbuf, lbuf);
    if (resolve(pbuf, &dirClus, NULL, &dattr) != GFS_OK || !(dattr & 0x10)) return GFS_ERR;
    name_to_83(lbuf, leaf11);
    if (dir_find(dirClus, leaf11, &oc, NULL, NULL) != GFS_OK) return GFS_NOTFOUND;
    if (oc) fat_free_chain(oc);
    return dir_del(dirClus, leaf11);
}

s32 gfs_write_file(const char *path, const void *buf, u32 len) {
    char pbuf[80], lbuf[16];
    char leaf11[11], tmp11[11];
    u32 dirClus;
    u8  dattr;
    u32 clusBytes = sSecPerClus * 512u;
    u32 need, first = 0, prev = 0, k;
    const u8 *src = (const u8 *) buf;
    s32 i;

    if (!sMounted) return GFS_NOMOUNT;
    if (len == 0) return GFS_ERR;

    path_split(path, pbuf, lbuf);
    if (gfs_mkdir_p(pbuf) != GFS_OK) return GFS_ERR;
    if (resolve(pbuf, &dirClus, NULL, &dattr) != GFS_OK || !(dattr & 0x10)) return GFS_ERR;

    name_to_83(lbuf, leaf11);
    for (i = 0; i < 8; i++) tmp11[i] = leaf11[i];
    tmp11[8] = 'T'; tmp11[9] = 'M'; tmp11[10] = 'P';

    /* clear a stale temp left by a previous interrupted write */
    {
        u32 oc;
        if (dir_find(dirClus, tmp11, &oc, NULL, NULL) == GFS_OK) {
            fat_free_chain(oc);
            dir_del(dirClus, tmp11);
        }
    }

    /* allocate + link the data cluster chain */
    need = (len + clusBytes - 1u) / clusBytes;
    for (k = 0; k < need; k++) {
        u32 c = fat_alloc();
        if (c == 0) { if (first) fat_free_chain(first); return GFS_FULL; }
        if (prev) { if (fat_set(prev, c) != GFS_OK) { fat_free_chain(first); return GFS_ERR; } }
        else first = c;
        prev = c;
    }

    /* write the data (last sector zero-padded) */
    {
        u32 cur = first, off = 0;
        while (off < len && !clus_eoc(cur)) {
            u32 s;
            for (s = 0; s < sSecPerClus && off < len; s++) {
                u32 n = (len - off > 512u) ? 512u : (len - off);
                u32 j;
                for (j = 0; j < n; j++) sSec[j] = src[off + j];
                for (j = n; j < 512u; j++) sSec[j] = 0;
                if (wr1(clus_lba(cur) + s, sSec) != GFS_OK) { fat_free_chain(first); return GFS_ERR; }
                off += n;
            }
            cur = fat_next(cur);
        }
    }

    /* re-read the clusters and confirm before publishing */
    if (!verify_chain(first, src, len)) { fat_free_chain(first); return GFS_ERR; }

    /* publish under a temp name, then atomically rename over the target */
    if (dir_add_entry(dirClus, tmp11, 0x20, first, len) != GFS_OK) {
        fat_free_chain(first);
        return GFS_ERR;
    }
    {
        u32 oc;
        if (dir_find(dirClus, leaf11, &oc, NULL, NULL) == GFS_OK) {
            fat_free_chain(oc);
            dir_del(dirClus, leaf11);
        }
    }
    {
        u32 lba; s32 off;
        if (dir_find_slot(dirClus, tmp11, &lba, &off) != GFS_OK) return GFS_ERR;
        if (rd1(lba, sSec) != GFS_OK) return GFS_ERR;
        for (i = 0; i < 11; i++) sSec[off + i] = (u8) leaf11[i];
        if (wr1(lba, sSec) != GFS_OK) return GFS_ERR;
    }
    return GFS_OK;
}

/* Safe write self-test: write a 1000-byte pattern to /GHOSTS/WRTEST.TXT, then
   independently read it back through the path and compare. Only ever allocates
   new clusters. Returns 1 OK, 2 mount, 3 write, 4 readback, 5 mismatch. */
s32 gfs_selftest_write(void) {
    static u8 pat[1000];
    static u8 rb[1000];
    s32 i;
    u32 rl = 0;
    if (gfs_mount() != GFS_OK) return 2;
    for (i = 0; i < 1000; i++) pat[i] = (u8) (i * 7 + 3);
    if (gfs_write_file("/AGHWTEST.TXT", pat, 1000u) != GFS_OK) return 3;
    if (gfs_read_file("/AGHWTEST.TXT", rb, 1000u, &rl) != GFS_OK || rl != 1000u) return 4;
    for (i = 0; i < 1000; i++) if (rb[i] != pat[i]) return 5;
    return 1;
}

#endif /* PRACTICE_ENABLE_GHOSTS */
#endif /* PRACTICE_ROM */
