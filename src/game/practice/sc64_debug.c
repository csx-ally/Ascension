#include <ultra64.h>
#include <stdarg.h>
#include <string.h>
#include "lib/src/printf.h"
#include "config.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM

#if PRACTICE_ENABLE_DEBUG
/* Game state for the diagnostic snapshot. Kept inside the feature guard so a
   non-debug build never pulls these in. */
#include "../../../include/sm64.h"
#include "../area.h"
#include "../level_update.h"
#endif

/* __osGetCurrFaultedThread() just returns __osActiveQueue, but its .text is
   not placed by the US linker script, so we read the variable directly. This
   mirrors get_crashed_thread() in src/game/crash_screen.c. */
extern OSThread *__osActiveQueue;

/* Engine threads (declared in main.c) and the per-frame global timer
   (game_init.c). Used by the freeze watchdog and the full thread dump. */
extern OSThread gIdleThread;
extern OSThread gMainThread;
extern OSThread gGameLoopThread;
extern OSThread gSoundThread;
extern u32      gGlobalTimer;

#if PRACTICE_ENABLE_DEBUG

/* ===========================================================================
   SC64 IS-Viewer 64 transport

   Start the host side with:
       sc64deployer debug --isv 0x03FF0000

   That maps a writable window into cartridge ROM space at physical
   0x13FF0000 (KSEG1 uncached 0xB3FF0000) and makes the SC64 controller poll
   it. The protocol is the classic IS-Viewer 64 circular buffer, taken
   verbatim from the SC64 firmware (sw/controller/src/isv.c):

       +0x00  token         must equal 'IS64' (0x49533634) or SC64 ignores all
       +0x04  read pointer  owned by SC64; it advances this after each USB send
       +0x14  write pointer  owned by us; cumulative byte offset into the ring
       +0x20  buffer        circular text buffer, size = 64 KiB - 0x20

   On every poll SC64 sends the bytes in [read, write) over USB, then sets
   read = write. So we only have to: place text in the ring, advance our write
   pointer, and publish it at +0x14.

   Two details that previously kept this from working:
     1. The 'IS64' token MUST be present at +0x00, otherwise isv_process() in
        the firmware returns immediately and nothing is ever sent.
     2. +0x14 is a *cumulative* ring position, not a per-message length.

   All accesses are 32-bit word writes to the uncached (KSEG1) window. Byte
   writes to the PI bus are unreliable; libdragon uses word writes too.
   =========================================================================== */

#define ISV_REG(off)      (*(volatile u32 *)(0xB3FF0000UL + (u32)(off)))
#define ISV_TOKEN_REG     ISV_REG(0x00)
#define ISV_READ_REG      ISV_REG(0x04)
#define ISV_WRITE_REG     ISV_REG(0x14)
#define ISV_BUF_ADDR      0xB3FF0020UL

#define ISV_TOKEN_VAL     0x49533634UL   /* 'IS64' */
#define ISV_BUFFER_SIZE   0x0000FFE0UL   /* 64 KiB - 0x20, multiple of 4 */

#define ISV_PROBE_VAL     0x12345678UL

/* PI bus serialization. Writes to cartridge ROM space are posted, and other
   threads (audio, IO) issue PI DMAs constantly. If our store overlaps an
   in-flight DMA the data is corrupted on both sides. So, exactly like
   libdragon's io_write, we mask interrupts (prevents another thread from
   starting a DMA mid-access) and wait for the PI to go idle around every
   access. A read-back right after a write is only reliable once PI is idle. */
#define PI_STATUS_REG     (*(volatile u32 *)0xA4600010UL)
#define PI_STATUS_BUSY    0x03u   /* DMA_BUSY | IO_BUSY */

static s32 sIsvReady;     /* set once init confirms a writable ISV window */
static u32 sIsvWritePos;  /* 4-aligned byte offset; mirrors the write pointer */

static void pi_wait(void) {
    while (PI_STATUS_REG & PI_STATUS_BUSY) {
    }
}

static void isv_poke(u32 off, u32 val) {
    OSIntMask saved = osSetIntMask(OS_IM_NONE);
    pi_wait();
    *(volatile u32 *)(0xB3FF0000UL + off) = val;
    pi_wait();
    osSetIntMask(saved);
}

static u32 isv_peek(u32 off) {
    OSIntMask saved;
    u32 val;
    saved = osSetIntMask(OS_IM_NONE);
    pi_wait();
    val = *(volatile u32 *)(0xB3FF0000UL + off);
    osSetIntMask(saved);
    return val;
}

/* Append len bytes to the ring buffer and publish the new write pointer.

   len is rounded up to a multiple of 4 so every store stays word-aligned;
   the few pad bytes are spaces, which are harmless in a text log. Each call
   fully delivers its message (no carry), which matters for crash dumps.
   The whole batch runs with interrupts masked and the PI idle, so it cannot
   be interleaved with another thread's ROM DMA. */
static void isv_write(const char *data, u32 len) {
    const u8 *p = (const u8 *)data;
    OSIntMask saved;
    u32 padded;
    u32 pos;
    u32 i;

    if (!sIsvReady || len == 0) {
        return;
    }

    padded = (len + 3u) & ~3u;
    if (padded > ISV_BUFFER_SIZE) {
        padded = ISV_BUFFER_SIZE;
        len = padded;
    }

    saved = osSetIntMask(OS_IM_NONE);

    pos = sIsvWritePos;
    for (i = 0; i < padded; i += 4) {
        u8 b0 = (i + 0u < len) ? p[i + 0u] : (u8)' ';
        u8 b1 = (i + 1u < len) ? p[i + 1u] : (u8)' ';
        u8 b2 = (i + 2u < len) ? p[i + 2u] : (u8)' ';
        u8 b3 = (i + 3u < len) ? p[i + 3u] : (u8)' ';
        u32 word = ((u32)b0 << 24) | ((u32)b1 << 16) | ((u32)b2 << 8) | (u32)b3;
        pi_wait();   /* every cart write needs the PI idle first, or it is lost */
        *(volatile u32 *)(ISV_BUF_ADDR + pos) = word;
        pos += 4u;
        if (pos >= ISV_BUFFER_SIZE) {
            pos = 0u;
        }
    }

    pi_wait();
    *(volatile u32 *)(0xB3FF0000UL + 0x14u) = pos;  /* publish write pointer */
    pi_wait();

    osSetIntMask(saved);

    sIsvWritePos = pos;   /* SC64 now sends [read, pos) and catches up */
}

/* ---- formatting (libultra _Printf takes a writer callback + va_list) ---- */

static char sPrintBuf[256];

static char *sc64_prout(char *dst, const char *buf, size_t count) {
    return (char *)memcpy(dst, buf, count) + count;
}

void sc64_debug_print(const char *fmt, ...) {
    va_list args;
    s32 len;

    va_start(args, fmt);
    len = _Printf(sc64_prout, sPrintBuf, fmt, args);
    va_end(args);

    if (len > 0) {
        isv_write(sPrintBuf, (u32)len);
    }
}

/* ===========================================================================
   Crash dump — registers OS_EVENT_FAULT / OS_EVENT_CPU_BREAK and writes a
   full register dump over the same IS-Viewer transport. The thread-walk
   matches get_crashed_thread() in src/game/crash_screen.c exactly.
   =========================================================================== */

#define SC64_DEBUG_STACK_SIZE 0x800

static OSThread    sFaultThread;
static u64         sFaultStack[SC64_DEBUG_STACK_SIZE / sizeof(u64)];
static OSMesgQueue sFaultQueue;
static OSMesg      sFaultMsg;

static OSThread    sWatchThread;
static u64         sWatchStack[SC64_DEBUG_STACK_SIZE / sizeof(u64)];

static char        sDiagBuf[1024];   /* shared by every dump section */

static const char *sCauseDesc[] = {
    "Interrupt",        "TLB modification", "TLB load",      "TLB store",
    "Addr error load",  "Addr error store", "Bus error inst","Bus error data",
    "Syscall",          "Breakpoint",       "Reserved inst", "Cop unusable",
    "Overflow",         "Trap",             "VCE inst",      "FPE",
    "Watchpoint",       "VCE data"
};

static s32 sc64_format(char *buf, const char *fmt, ...) {
    va_list args;
    s32 n;
    va_start(args, fmt);
    n = _Printf(sc64_prout, buf, fmt, args);
    va_end(args);
    return n > 0 ? n : 0;
}

/* ---- diagnostic snapshot helpers -------------------------------------- */

/* RCP / interrupt status registers (KSEG1 uncached). A hung RSP or RDP is a
   very common cause of a frozen image, and these reveal it. */
#define SP_STATUS_REG    (*(volatile u32 *)0xA4040010UL)
#define DPC_STATUS_REG   (*(volatile u32 *)0xA410000CUL)
#define MI_INTR_REG      (*(volatile u32 *)0xA4300008UL)
#define VI_CURRENT_REG   (*(volatile u32 *)0xA4400010UL)

extern u32 osMemSize;   /* RAM size in bytes, set by the boot code */

#define RAM_END        (0x80000000UL + osMemSize)
#define IN_RAM(a)      (((u32)(a) >= 0x80000000UL) && ((u32)(a) < RAM_END))
#define IN_CODE(a)     (((u32)(a) >= 0x80000400UL) && ((u32)(a) < 0x80400000UL))

static void diag_thread_line(char **q, const char *name, OSThread *t) {
    __OSThreadContext *c;
    if (t == NULL) {
        return;
    }
    c = &t->context;
    *q += sc64_format(*q,
        "  %s id%d pri%d st%d fl%d PC=%08X RA=%08X SP=%08X\n",
        name, (s32)t->id, (s32)t->priority, (s32)t->state, (s32)t->flags,
        (u32)c->pc, (u32)c->ra, (u32)c->sp);
}

/* Crude but useful backtrace: print RA, then scan the stack for word-aligned
   values that point into code RAM — candidate return addresses to resolve in
   build/us/sm64.us.map. Heavily guarded so a bad SP can't fault the dumper. */
static void diag_backtrace(char **q, u32 sp, u32 ra) {
    u32 i;
    u32 n;
    if (!IN_RAM(sp)) {
        *q += sc64_format(*q, "  stack: <bad sp %08X>\n", sp);
        return;
    }
    *q += sc64_format(*q, "  stack scan: %08X", ra);
    n = 0;
    for (i = 0; i < 1024 && n < 24; i += 4) {
        u32 a = sp + i;
        u32 v;
        if (!IN_RAM(a)) {
            break;
        }
        v = *(volatile u32 *)a;
        if ((v & 3u) == 0u && IN_CODE(v)) {
            *q += sc64_format(*q, " %08X", v);
            n++;
        }
    }
    *q += sc64_format(*q, "\n");
}

/* Game-state snapshot. Every pointer is null/range checked; floats are dumped
   as raw IEEE-754 bits so a NaN/garbage value can't trap the FPU mid-dump. */
static void diag_game(char **q) {
    struct MarioState *m = gMarioState;

    *q += sc64_format(*q, "  level=%d area=%d course=%d act=%d\n",
        (s32)gCurrLevelNum, (s32)gCurrAreaIndex,
        (s32)gCurrCourseNum, (s32)gCurrActNum);

    if (m == NULL || !IN_RAM(m)) {
        *q += sc64_format(*q, "  mario=<none>\n");
        return;
    }
    *q += sc64_format(*q, "  mario act=%08X prev=%08X aSt=%d aTmr=%d\n",
        (u32)m->action, (u32)m->prevAction,
        (s32)m->actionState, (s32)m->actionTimer);
    *q += sc64_format(*q,
        "  pos=%08X,%08X,%08X fVel=%08X lives=%d hp=%04X (floats=hex bits)\n",
        *(u32 *)&m->pos[0], *(u32 *)&m->pos[1], *(u32 *)&m->pos[2],
        *(u32 *)&m->forwardVel, (s32)m->numLives, (u32)(u16)m->health);
}

static void diag_rcp(char **q) {
    *q += sc64_format(*q,
        "  RCP SP=%08X DP=%08X MI_INTR=%08X PI=%08X VI=%08X\n",
        (u32)SP_STATUS_REG, (u32)DPC_STATUS_REG, (u32)MI_INTR_REG,
        (u32)PI_STATUS_REG, (u32)VI_CURRENT_REG);
}

/* Unified dump used by BOTH the crash handler and the freeze watchdog.
   reason = "CRASH"/"FREEZE"; faulted = the faulted thread (crash) or NULL
   (freeze -> back-traces the game loop instead). Written in small sections so
   no single buffer can overflow. */
static void sc64_diag_dump(const char *reason, OSThread *faulted) {
    char *q;

    /* Section 1 — header, game context, RCP/PI status. */
    q = sDiagBuf;
    q += sc64_format(q, "\n\n===== %s  gt=%d =====\n", reason, (s32)gGlobalTimer);
    diag_game(&q);
    diag_rcp(&q);
    isv_write(sDiagBuf, (u32)(q - sDiagBuf));

    /* Section 2 — every engine thread (id/pri/state/flags/PC/RA/SP). */
    q = sDiagBuf;
    q += sc64_format(q, "threads:\n");
    diag_thread_line(&q, "idle ", &gIdleThread);
    diag_thread_line(&q, "main ", &gMainThread);
    diag_thread_line(&q, "sound", &gSoundThread);
    diag_thread_line(&q, "gloop", &gGameLoopThread);
    diag_thread_line(&q, "fault", &sFaultThread);
    diag_thread_line(&q, "watch", &sWatchThread);
    isv_write(sDiagBuf, (u32)(q - sDiagBuf));

    /* Section 3 — full registers for a crash, then a backtrace. */
    q = sDiagBuf;
    if (faulted != NULL) {
        __OSThreadContext *tc = &faulted->context;
        s32 cause = (tc->cause >> 2) & 0x1f;
        if (cause == 23) cause = 16;
        if (cause == 31) cause = 17;

        q += sc64_format(q, "FAULT thread %d cause:%s\n",
            (s32)faulted->id, (cause < 18) ? sCauseDesc[cause] : "Unknown");
        q += sc64_format(q, "  PC=%08X SR=%08X VA=%08X CAUSE=%08X\n",
            (u32)tc->pc, (u32)tc->sr, (u32)tc->badvaddr, (u32)tc->cause);
        q += sc64_format(q, "  AT=%08X V0=%08X V1=%08X\n",
            (u32)tc->at, (u32)tc->v0, (u32)tc->v1);
        q += sc64_format(q, "  A0=%08X A1=%08X A2=%08X A3=%08X\n",
            (u32)tc->a0, (u32)tc->a1, (u32)tc->a2, (u32)tc->a3);
        q += sc64_format(q, "  T0=%08X T1=%08X T2=%08X T3=%08X\n",
            (u32)tc->t0, (u32)tc->t1, (u32)tc->t2, (u32)tc->t3);
        q += sc64_format(q, "  T4=%08X T5=%08X T6=%08X T7=%08X\n",
            (u32)tc->t4, (u32)tc->t5, (u32)tc->t6, (u32)tc->t7);
        q += sc64_format(q, "  S0=%08X S1=%08X S2=%08X S3=%08X\n",
            (u32)tc->s0, (u32)tc->s1, (u32)tc->s2, (u32)tc->s3);
        q += sc64_format(q, "  S4=%08X S5=%08X S6=%08X S7=%08X\n",
            (u32)tc->s4, (u32)tc->s5, (u32)tc->s6, (u32)tc->s7);
        q += sc64_format(q, "  T8=%08X T9=%08X GP=%08X S8=%08X\n",
            (u32)tc->t8, (u32)tc->t9, (u32)tc->gp, (u32)tc->s8);
        q += sc64_format(q, "  SP=%08X RA=%08X\n", (u32)tc->sp, (u32)tc->ra);
        isv_write(sDiagBuf, (u32)(q - sDiagBuf));

        q = sDiagBuf;
        diag_backtrace(&q, (u32)tc->sp, (u32)tc->ra);
    } else {
        __OSThreadContext *gl = &gGameLoopThread.context;
        diag_backtrace(&q, (u32)gl->sp, (u32)gl->ra);
    }
    q += sc64_format(q, "===== END %s =====\n\n", reason);
    isv_write(sDiagBuf, (u32)(q - sDiagBuf));
}

/* Public manual snapshot — drop sc64_debug_snapshot("tag") into any suspicious
   code path to log the full game/thread/RCP state without a crash or freeze.
   Safe to call from any thread. */
void sc64_debug_snapshot(const char *tag) {
    sc64_diag_dump(tag != NULL ? tag : "SNAPSHOT", NULL);
}

static OSThread *sc64_get_crashed_thread(void) {
    OSThread *thread = __osActiveQueue;
    while (thread->priority != -1) {
        if (thread->priority > OS_PRIORITY_IDLE
                && thread->priority < OS_PRIORITY_APPMAX
                && (thread->flags & 3) != 0) {
            return thread;
        }
        thread = thread->tlnext;
    }
    return NULL;
}

static void sc64_fault_thread(void *arg) {
    OSMesg msg;
    OSThread *thread;
    (void)arg;

    osSetEventMesg(OS_EVENT_CPU_BREAK, &sFaultQueue, (OSMesg)1);
    osSetEventMesg(OS_EVENT_FAULT,     &sFaultQueue, (OSMesg)2);

    do {
        osRecvMesg(&sFaultQueue, &msg, OS_MESG_BLOCK);
        thread = sc64_get_crashed_thread();
    } while (thread == NULL);

    sc64_diag_dump("CRASH", thread);

    for (;;) {}
}

/* ===========================================================================
   Freeze watchdog — catches hangs that are NOT CPU exceptions (RCP/RSP hangs,
   infinite loops, deadlocks), where OS_EVENT_FAULT never fires. SM64's
   gGlobalTimer is bumped once per rendered frame in every game state; if it
   stops advancing the engine is frozen. This thread runs at a high priority
   so its timer preempts the (stuck but still-running) game loop, which makes
   the dispatcher save the game loop's context — so context.pc/ra reveal
   exactly where it is wedged. Look the PC up in build/us/sm64.us.map.
   =========================================================================== */

#define SC64_WATCH_PERIOD_US  500000   /* poll twice a second */
#define SC64_WATCH_STALLS     4        /* ~2s of no frame => frozen */

/* ultra64.h does not pull in PR/os.h, so OS_USEC_TO_CYCLES is unavailable.
   The CPU COUNT register ticks at OS_CLOCK_RATE(62.5MHz) * 3/4 = 46.875 MHz. */
#define SC64_CPU_COUNTER       46875000u
#define SC64_USEC_TO_CYCLES(n) ((u64)(n) * (SC64_CPU_COUNTER / 15625u) \
                                         / (1000000u / 15625u))

static OSMesgQueue sWatchQueue;
static OSMesg      sWatchMsgBuf;
static OSTimer     sWatchTimer;
static char        sTickBuf[192];

/* sCurrPlayMode accessor lives in level_update.c (the play mode is the single
   most telling value for a stuck level/area transition). */
extern s16 sc64_get_play_mode(void);

static void sc64_watch_thread(void *arg) {
    OSMesg m;
    u32 last;
    u32 stalls;
    u32 ticks;
    s32 dumped;
    (void)arg;

    osCreateMesgQueue(&sWatchQueue, &sWatchMsgBuf, 1);
    osSetTimer(&sWatchTimer,
        SC64_USEC_TO_CYCLES(SC64_WATCH_PERIOD_US),
        SC64_USEC_TO_CYCLES(SC64_WATCH_PERIOD_US),
        &sWatchQueue, (OSMesg)1);

    last   = gGlobalTimer;
    stalls = 0;
    ticks  = 0;
    dumped = 0;

    for (;;) {
        osRecvMesg(&sWatchQueue, &m, OS_MESG_BLOCK);

        if (gGlobalTimer == last) {
            stalls++;
        } else {
            stalls = 0;
            dumped = 0;   /* progress resumed: re-arm for the next freeze */
        }
        last = gGlobalTimer;

        /* Hard freeze: gGlobalTimer stopped (CPU loop / deadlock / int off). */
        if (stalls >= SC64_WATCH_STALLS && !dumped) {
            sc64_diag_dump("FREEZE", NULL);
            dumped = 1;
        }

        /* Periodic state tick (~2s), ALWAYS. Catches soft freezes where the
           main loop keeps running (gGlobalTimer advances) but the game is
           wedged in a transition: watch level/area/playMode/action settle into
           a stuck state, and the sampled game-loop PC cycling in one region. */
        if ((ticks++ & 3u) == 0u) {
            struct MarioState *mm = gMarioState;
            __OSThreadContext *gl = &gGameLoopThread.context;
            char *q = sTickBuf;
            q += sc64_format(q,
                "[TICK] gt=%d lvl=%d area=%d pm=%d act=%08X glPC=%08X glRA=%08X\n",
                (s32)gGlobalTimer, (s32)gCurrLevelNum, (s32)gCurrAreaIndex,
                (s32)sc64_get_play_mode(),
                (mm != NULL && IN_RAM(mm)) ? (u32)mm->action : 0xFFFFFFFFu,
                (u32)gl->pc, (u32)gl->ra);
            isv_write(sTickBuf, (u32)(q - sTickBuf));
        }
    }
}

/* ===========================================================================
   Init: probe the window for writability, arm the IS-Viewer token, then start
   the fault thread. Called from thread3_main() in src/game/main.c.
   =========================================================================== */

void sc64_debug_init(void) {
    u32 r1;
    u32 r2;

    /* Probe: write a pattern to the token register and read it back. SC64
       never writes +0x00 itself, so a clean round-trip means the --isv
       window is present and writable. The probe is informational only; we
       arm and run regardless, since writing to ROM space is harmless even
       if no SC64 is attached. */
    isv_poke(0x00, ISV_PROBE_VAL);
    r1 = isv_peek(0x00);
    isv_poke(0x00, ~ISV_PROBE_VAL);
    r2 = isv_peek(0x00);

    /* Clear the ring pointers before arming, so SC64's first poll sees an
       empty buffer (read == write == 0) instead of stale SDRAM contents. */
    isv_poke(0x14, 0);            /* write pointer */
    isv_poke(0x04, 0);            /* read pointer  */
    sIsvWritePos = 0;
    sIsvReady    = 1;

    /* Arm: from now on SC64 streams whatever we append to the ring. */
    isv_poke(0x00, ISV_TOKEN_VAL);

    osCreateMesgQueue(&sFaultQueue, &sFaultMsg, 1);
    osCreateThread(&sFaultThread, 2, sc64_fault_thread, NULL,
        (u8 *)sFaultStack + SC64_DEBUG_STACK_SIZE, OS_PRIORITY_RMON);
    osStartThread(&sFaultThread);

    /* Watchdog at priority 120: above the game loop (10) and audio (20) so its
       timer preempts a wedged thread, below the fault handler (RMON 250). */
    osCreateThread(&sWatchThread, 3, sc64_watch_thread, NULL,
        (u8 *)sWatchStack + SC64_DEBUG_STACK_SIZE, 120);
    osStartThread(&sWatchThread);

    /* Report the probe result so we can tell "transport works" from
       "window not writable" in the PC log. */
    sc64_debug_print("[SC64] debug init: probe %s/%s\n",
        (r1 == ISV_PROBE_VAL) ? "ok" : "bad",
        (r2 == (u32)~ISV_PROBE_VAL) ? "ok" : "bad");
}

#else /* PRACTICE_ENABLE_DEBUG */

/* Feature compiled out: real but empty functions (so callers link) with NO
   static buffers/stacks, so the whole module costs no main-segment BSS. */
void sc64_debug_init(void) {
}
void sc64_debug_print(const char *fmt, ...) {
    (void) fmt;
}
void sc64_debug_snapshot(const char *tag) {
    (void) tag;
}

#endif /* PRACTICE_ENABLE_DEBUG */

#endif /* PRACTICE_ROM (VANILLA-PURE translation-unit gate) */
