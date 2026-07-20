#ifndef GHOST_MBX_H
#define GHOST_MBX_H

/* ---------------------------------------------------------------------------
   Ghost Bridge mailbox protocol — SHARED between the N64 ROM (practice code)
   and the PJ64 RSP-wrapper DLL (pj64_ghost_bridge/rsp_wrapper.c).

   The ROM places a GhostMbx struct at a FIXED physical RDRAM address
   (GMBX_PHYS). The DLL polls that address every frame, executes pending
   commands (PC file I/O), and writes the result back. All multi-byte fields
   are 32-bit aligned so both sides agree regardless of RDRAM byte-swapping
   (word-aligned accesses are byte-order-stable; only byte buffers need the
   ^3 swap handling — see rsp_wrapper.c).

   Endianness note: the N64 is big-endian; these u32 fields are written/read in
   the ROM's native order. The DLL reads aligned u32s via the host (after
   accounting for MemoryBswaped) so the VALUES match.
   --------------------------------------------------------------------------- */

/* 'G''M''B''X' — present only when the mailbox is initialised by the ROM. */
#define GMBX_MAGIC      0x474D4258u

/* Physical RDRAM address of the GhostMbx control struct. MUST be a fixed,
   reserved spot in the practice ghost RAM region (set during ROM integration;
   keep in sync with sm64/src/game/practice/ghost.h). KSEG0 = GMBX_PHYS|0x80000000. */
#define GMBX_PHYS       0x00538000u   /* TODO: confirm against ghost.h layout */

/* commands: ROM -> DLL */
#define GMBX_CMD_NONE   0u
#define GMBX_CMD_SAVE   1u   /* write dataLen bytes @dataPhys to region dir as a new .uhg */
#define GMBX_CMD_LIST   2u   /* enumerate region dir -> entries[] (count set on return)    */
#define GMBX_CMD_LOAD   3u   /* read entry[index] (or name) into the buffer @dataPhys      */
#define GMBX_CMD_DELETE 4u   /* delete entry[index]                                        */
#define GMBX_CMD_SETSAVE 5u  /* write dataLen bytes @dataPhys to <region>/SETTINGS.BIN     */
#define GMBX_CMD_SETLOAD 6u  /* read <region>/SETTINGS.BIN into the buffer @dataPhys       */

/* status: handshake */
#define GMBX_ST_IDLE     0u  /* nothing to do                       */
#define GMBX_ST_PENDING  1u  /* ROM armed a request (with a new seq) */
#define GMBX_ST_DONE     2u  /* DLL finished OK                     */
#define GMBX_ST_ERR      3u  /* DLL failed (errCode set)            */

#define GMBX_NAME_LEN   16
#define GMBX_LIST_MAX   64   /* max entries returned by LIST        */

/* one directory entry returned by LIST (kept small + word-aligned) */
typedef struct {
    char     name[GMBX_NAME_LEN];   /* .uhg filename (no path)        */
    unsigned level;                 /* from .uhg header (browser)     */
    unsigned stars;                 /* from .uhg header               */
    unsigned timeFrames;            /* from .uhg header               */
    unsigned method;                /* from .uhg header               */
} GhostMbxEntry;                    /* 32 B                           */

typedef struct GhostMbx_s {
    unsigned magic;        /* GMBX_MAGIC                                       */
    unsigned seq;          /* bumped by ROM on each new request                */
    unsigned command;      /* GMBX_CMD_*                                       */
    unsigned status;       /* GMBX_ST_*                                        */
    unsigned region;       /* 'U' / 'J' / 'E'                                  */
    unsigned index;        /* LOAD/DELETE: which entry                         */
    unsigned dataPhys;     /* physical RDRAM addr of the data buffer           */
    unsigned dataLen;      /* SAVE: bytes in; LOAD: bytes out                  */
    unsigned count;        /* LIST: number of valid entries[]                  */
    unsigned errCode;      /* DLL error detail (0 = ok)                        */
    char     name[GMBX_NAME_LEN];   /* SAVE: suggested name / LOAD: out name   */
    GhostMbxEntry entries[GMBX_LIST_MAX];   /* LIST result                     */
} GhostMbx;

#endif /* GHOST_MBX_H */
