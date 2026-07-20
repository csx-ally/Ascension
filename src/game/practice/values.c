#include "config.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM
#if PRACTICE_ENABLE_VALUES

#include "values.h"
#if PRACTICE_ENABLE_HUD_REPOSITION
#include "hud_reposition.h"
#endif
#include "practice_gfx.h"
#include "frame_counter.h"            /* gLagFrameCount, gDustFrameCount */
#include "../mario.h"
#include "../camera.h"                /* gLakituState (CAM INFO display) */
#include "../../../include/sm64.h"    /* PARTICLE_DUST */
#include "../../../include/PR/os_cont.h"

extern struct MarioState *gMarioState;

/* ---- menu-bound globals (defaults = off / screen) ---- */
s32 gValAngleOn  = 0;
s32 gValFSpeedOn = 0, gValFSpeedBind = VAL_BIND_SCREEN;
s32 gValVSpeedOn = 0, gValVSpeedBind = VAL_BIND_SCREEN;
s32 gValLagOn    = 0, gValLagBind    = VAL_BIND_SCREEN;
/* single-cycle slot selectors for the menu (0 = OFF, 1 = STARS, 2 = LIVES).
   The old SCREEN bind + separate on/off toggle are gone — these drive the
   gVal*On / gVal*Bind engine state. */
s32 gValFSpeedSel = 0;
s32 gValVSpeedSel = 0;
s32 gValLagSel    = 0;
s32 gValDustOn   = 0;
s32 gValCustomOn = 0;
s32 gValWkOn     = 0;
s32 gValPosOn    = 0;   /* Mario X/Y/Z readout (left side) — capture spawn coords */
s32 gValCamOn    = 0;   /* camera pos/focus/yaw/mode readout (capture cam setup) */

/* ---- cached values (refreshed each gameplay frame) ---- */
static s32 sAngle, sFSpeed, sVSpeed;
static u32 sPrevDustAct = 0;   /* last relevant dust action */
static s32 sPrevDust;          /* rising-edge tracking for the dust counter */
static s32 sDiveSlideHadDust;  /* deferred: set during ACT_DIVE_SLIDE, counted on rollout */
static f32 sPrevPosY;                       /* previous Mario Y — VSpeed = real movement */

/* Clamp a displayed value so the right-aligned text can't grow off the left edge and
   overlap (pgfx_str_r places it at rx - width). HUD lives/stars are s16. */
#define DISP_SCREEN_LIM 99999
#define DISP_HUD_LIM    32760
static s32 clamp_disp(s32 v, s32 lim) {
    if (v >  lim) return  lim;
    if (v < -lim) return -lim;
    return v;
}

/* ---- custom memory-read slots ---- */
static u32 sCustAddr[VAL_CUSTOM_SLOTS];   /* 0 = empty / cleared */
static s32 sCustByte;                     /* editor cursor: 0=MSB .. 3=LSB */
static s32 sEditSlot;                      /* which slot (0..4) the editor edits */

/* ---- wallkick-frame popup ---- */
static s32 sWkFrame, sWkTimer;
static const char *const sWkNames[6] = { "?", "1ST", "2ND", "3RD", "4TH", "5TH" };
#define WK_SHOW_FRAMES   18   /* ~0.6 s @30fps */
#if PRACTICE_ENABLE_HUD_REPOSITION
#define WK_Y   (175 - PGFX_CH - 5 + gHudOffY[HE_WK])   /* 5px under the timer row */
#define WK_RX  (PRACTICE_SCREEN_W - 11 - 3 * gPgfxSP + gHudOffX[HE_WK])  /* right edge of the seconds */
#else
#define WK_Y   (175 - PGFX_CH - 5)
#define WK_RX  (PRACTICE_SCREEN_W - 11 - 3 * gPgfxSP)
#endif


/* The 3 bindable numeric values (order = index used by the bind helpers). Angle is
   intentionally NOT here — it is screen-only. */
static s32 *const sBindOn[3]   = { &gValFSpeedOn,  &gValVSpeedOn,  &gValLagOn   };
static s32 *const sBindBind[3] = { &gValFSpeedBind,&gValVSpeedBind,&gValLagBind };

/* ---------------------------------------------------------------------------
   small string + memory helpers
   --------------------------------------------------------------------------- */
static const char sHex[] = "0123456789ABCDEF";

static void app_str(char *b, s32 *i, const char *s) {
    while (*s) b[(*i)++] = *s++;
}
static void app_int(char *b, s32 *i, s32 v) {
    char t[12];
    s32 n = 0;
    s32 neg = (v < 0);
    if (neg) v = -v;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 11) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    if (neg) b[(*i)++] = '-';                 /* signed: FSpeed/VSpeed show '-' */
    while (n > 0) b[(*i)++] = t[--n];
}

/* Bulletproof float->int: FP exceptions are enabled (FPCSR_EV) and the R4300 FPU
   ALSO traps (unmaskable) on DENORMAL operands, so a `(s32)` cast of a NaN/Inf,
   denormal, or out-of-s32-range float crashes. Only cast a NORMAL float whose
   magnitude is < 2^31 — checks are on the BITS, no FP op. Sign is preserved, so
   negative speeds (backwards / falling) read correctly. */
static s32 safe_ftoi(f32 f) {
    union { f32 f; u32 u; } v;
    u32 exp;
    v.f = f;
    exp = (v.u >> 23) & 0xFFu;
    if (exp == 0x00u) return 0;     /* zero or denormal */
    if (exp >= 0x9Eu) return 0;     /* |f| >= 2^31, Inf, or NaN */
    return (s32) f;                 /* normal & in range -> safe cvt.w.s */
}

static s32 mem_valid(u32 a) { return (a >= 0x80000000u && a < 0x80800000u); }
static s32 mem_read(u32 a) {
    if (!mem_valid(a)) return 0;
    a &= ~3u;                                   /* word-align for a safe read */
    return *(volatile s32 *) (uintptr_t) a;
}

/* ---------------------------------------------------------------------------
   bind mutual-exclusion (one of FSpeed/VSpeed/Lag per HUD slot; Screen unlimited)
   --------------------------------------------------------------------------- */
static s32 bind_taken(s32 bind, s32 exceptIdx) {
    s32 i;
    if (bind == VAL_BIND_SCREEN) return 0;
    for (i = 0; i < 3; i++) {
        if (i == exceptIdx) continue;
        if (*sBindOn[i] && *sBindBind[i] == bind) return 1;
    }
    return 0;
}
static void fix_bind(s32 idx) {
    s32 b = *sBindBind[idx];
    s32 guard = 0;
    while (bind_taken(b, idx) && guard < VAL_BIND_COUNT) {
        b = (b + 1) % VAL_BIND_COUNT;            /* advance; SCREEN(0) is always free */
        guard++;
    }
    *sBindBind[idx] = b;
}
void values_bind_fix_fspeed(void) { fix_bind(0); }
void values_bind_fix_vspeed(void) { fix_bind(1); }
void values_bind_fix_lag(void)    { fix_bind(2); }

/* slot-selector cycle (OFF / STARS / LIVES) — one cycle replaces the old
   on/off toggle + SCREEN bind child. Applying a slot that is already taken by
   another value snaps this one back to OFF (the user must free it first). */
static s32 *const sBindSel[3] = { &gValFSpeedSel, &gValVSpeedSel, &gValLagSel };

static void apply_sel(s32 idx) {
    s32 *sel = sBindSel[idx];
    if (*sel <= 0) { *sel = 0; *sBindOn[idx] = 0; return; }
    {
        s32 bind = (*sel == 1) ? VAL_BIND_STARS : VAL_BIND_LIVES;
        s32 i;
        /* if another value already owns this slot, KICK it off (set it
           back to OFF) and take the slot — the newest selection wins. */
        for (i = 0; i < 3; i++) {
            if (i != idx && *sBindOn[i] && *sBindBind[i] == bind) {
                *sBindOn[i]  = 0;
                *sBindSel[i] = 0;
            }
        }
        *sBindOn[idx]   = 1;
        *sBindBind[idx] = bind;
    }
}

void values_sel_fspeed(void) { apply_sel(0); }
void values_sel_vspeed(void) { apply_sel(1); }
void values_sel_lag(void)    { apply_sel(2); }

/* Re-derive on/bind from the three selectors after a settings load. */
void values_sel_sync(void) {
    apply_sel(0);
    apply_sel(1);
    apply_sel(2);
}

static s32 bind_value(s32 idx) {
    switch (idx) {
        case 0:  return sFSpeed;
        case 1:  return sVSpeed;
        default: return (s32) gLagFrameCount;
    }
}

s32 values_hud_override(s32 bind, s32 *out) {
    s32 i;
    for (i = 0; i < 3; i++) {
        if (*sBindOn[i] && *sBindBind[i] == bind) {
            s32 v = bind_value(i);
            if (bind == VAL_BIND_STARS) {
                /* The star counter is tight in the corner but fits 3 digits each way: the
                   render uses an 'M' for negatives (no sign char). Clamp to +-999 (use
                   SCREEN or LIVES for larger values). */
                if (v >  999) v =  999;
                if (v < -999) v = -999;
            } else {
                v = clamp_disp(v, DISP_HUD_LIM);   /* lives count is s16 */
            }
            *out = v;
            return 1;
        }
    }
    return 0;
}

/* 1 if any VALUES line is enabled — lets the idle fast-path skip update+render
   (no per-frame float math / I-cache traffic when the whole tab is off). */
s32 values_any_on(void) {
    return gValAngleOn || gValFSpeedOn || gValVSpeedOn || gValLagOn
        || gValDustOn  || gValCustomOn || gValWkOn || gValPosOn;
}

/* ---------------------------------------------------------------------------
   per-frame update
   --------------------------------------------------------------------------- */
void values_update(void) {
    /* gMarioState is ALWAYS non-NULL (= &gMarioStates[0]); guard on the action so we
       never read an uninitialised forwardVel/vel (NaN/garbage on title/file select). */
    if (gMarioState == NULL || gMarioState->action == ACT_UNINITIALIZED) return;
    sAngle  = (s32) (u16) gMarioState->faceAngle[1];   /* integer field, always safe */
    sFSpeed = safe_ftoi(gMarioState->forwardVel);

    /* VSpeed = real vertical movement this frame (pos[1] delta), NOT vel[1]. vel[1]
       keeps non-physical residuals (groundpound wind-up = 50, sleeping = -74) that look
       wrong; the displacement is 0 while suspended/sleeping and equals the fall speed
       only while actually falling. Big jumps = a warp/teleport/spawn -> ignore. */
    {
        f32 dy = gMarioState->pos[1] - sPrevPosY;
        sPrevPosY = gMarioState->pos[1];
        if (dy > 2000.0f || dy < -2000.0f) dy = 0.0f;
        sVSpeed = safe_ftoi(dy);
    }

    /* Dust counter: +1 per dust event. Dive-slide is deferred — only counts
       when the slide ends in a rollout (no rollout = no count). All other
       actions count on the rising dust edge. */
    {
        s32 dust = (gMarioState->particleFlags & PARTICLE_DUST) ? 1 : 0;
        u32 a    = gMarioState->action;
        s32 relevant;

        /* Dive-slide deferred path: accumulate during slide, fire on rollout. */
        if (a == ACT_DIVE_SLIDE) {
            if (dust) sDiveSlideHadDust = 1;
        } else if (a != ACT_FORWARD_ROLLOUT && a != ACT_BACKWARD_ROLLOUT) {
            sDiveSlideHadDust = 0;
        }
        if ((a == ACT_FORWARD_ROLLOUT || a == ACT_BACKWARD_ROLLOUT) && sDiveSlideHadDust) {
            gDustFrameCount++;
            sDiveSlideHadDust = 0;
        }

        /* All other relevant actions: count on the rising edge only. */
        relevant = (a == ACT_TRIPLE_JUMP    || a == ACT_TRIPLE_JUMP_LAND
                 || a == ACT_DOUBLE_JUMP    || a == ACT_DOUBLE_JUMP_LAND
                 || a == ACT_LONG_JUMP      || a == ACT_LONG_JUMP_LAND
                 || a == ACT_JUMP_LAND      || a == ACT_FREEFALL_LAND);
        if (dust && relevant && (!sPrevDust || a != sPrevDustAct)) {
            gDustFrameCount++;
        }
        sPrevDustAct = relevant ? a : 0;
        sPrevDust    = dust;
    }
}

/* ---------------------------------------------------------------------------
   bottom-right "Screen" stack + dust counter + wallkick popup
   --------------------------------------------------------------------------- */
/* keep a value row on-screen: the per-style line height (SM64=27 vs others=18)
   shifts a repositioned row by up to ~36px between styles, which could push it
   off the edge in the shorter-pitch styles (a DUST counter dragged to the bottom
   in MARIO 64 vanished in CLEAN/MODERN). Clamp the row's game-y to the visible
   band so it stays on-screen in every font style. */
static s32 vrow_y(s32 elem) {
    s32 y = HE_VROW_Y(elem);
    if (y < 6)   y = 6;
    if (y > 214) y = 214;
    return y;
}

/* one value row at its OWN reposition slot (each row individually movable) */
static void scr_line(const char *label, s32 v, s32 elem) {
    char buf[20];
    s32 n = 0;
    app_str(buf, &n, label);
    app_int(buf, &n, clamp_disp(v, DISP_SCREEN_LIM));
    buf[n] = 0;
    pgfx_str_r_pad(HE_VROW_X(elem), vrow_y(elem), buf);
}

void values_render(s32 *br_y) {
    s32 s;
    (void) br_y;

    /* Mario X/Y/Z on the left side — fixed position, for reading off a spawn
       coordinate (e.g. the WDW town warp). Integers (safe_ftoi). */
    if (gValPosOn && gMarioState != NULL) {
        char pbuf[24];
        s32 pn;
        pn = 0; app_str(pbuf, &pn, "X:"); app_int(pbuf, &pn, safe_ftoi(gMarioState->pos[0])); pbuf[pn] = 0;
        pgfx_str(8, 162, pbuf);
        pn = 0; app_str(pbuf, &pn, "Y:"); app_int(pbuf, &pn, safe_ftoi(gMarioState->pos[1])); pbuf[pn] = 0;
        pgfx_str(8, 150, pbuf);
        pn = 0; app_str(pbuf, &pn, "Z:"); app_int(pbuf, &pn, safe_ftoi(gMarioState->pos[2])); pbuf[pn] = 0;
        pgfx_str(8, 138, pbuf);
    }

    if (gValAngleOn)                                       scr_line("ANG:",  sAngle,  HE_VAL_ANG);
    if (gValFSpeedOn && gValFSpeedBind == VAL_BIND_SCREEN) scr_line("FS:",   sFSpeed, HE_VAL_FS);
    if (gValVSpeedOn && gValVSpeedBind == VAL_BIND_SCREEN) scr_line("VS:",   sVSpeed, HE_VAL_VS);
    if (gValLagOn    && gValLagBind    == VAL_BIND_SCREEN) scr_line("LAG:",  (s32) gLagFrameCount,  HE_VAL_LAG);
    if (gValDustOn)                                        scr_line("",      (s32) gDustFrameCount, HE_VAL_DUST);

    /* Custom: when ON, every slot that has an address set is shown ("S1:value"). */
    if (gValCustomOn) {
        for (s = 0; s < VAL_CUSTOM_SLOTS; s++) {
            char buf[20];
            s32 n = 0;
            if (sCustAddr[s] == 0) continue;
            buf[n++] = 'S';
            app_int(buf, &n, s + 1);
            buf[n++] = ':';
            app_int(buf, &n, clamp_disp(mem_read(sCustAddr[s]), DISP_SCREEN_LIM));
            buf[n] = 0;
            pgfx_str_r_pad(HE_VROW_X(HE_VAL_S1 + s), vrow_y(HE_VAL_S1 + s), buf);
        }
    }

#if PRACTICE_ENABLE_HUD_REPOSITION
    if (gHudReposActive) {
        if (gValWkOn) pgfx_str_r_pad(WK_RX, WK_Y, sWkNames[3]);   /* sample: "3RD" */
        return;
    }
#endif
    if (gValWkOn && sWkTimer > 0) {
        sWkTimer--;
        pgfx_str_r_pad(WK_RX, WK_Y, sWkNames[sWkFrame]);
    }
}

void values_wk_hit(s32 frame) {
    if (frame < 1) frame = 1;
    if (frame > 5) frame = 5;
    sWkFrame = frame;
    sWkTimer = WK_SHOW_FRAMES;
}

/* ---------------------------------------------------------------------------
   Custom byte editor (sub-page) — edits sCustAddr[sEditSlot]
   --------------------------------------------------------------------------- */
u32 values_custom_get_addr(s32 slot) {
    if (slot < 0 || slot >= VAL_CUSTOM_SLOTS) return 0;
    return sCustAddr[slot];
}

void values_custom_set_addr(s32 slot, u32 addr) {
    if (slot < 0 || slot >= VAL_CUSTOM_SLOTS) return;
    sCustAddr[slot] = addr;
}

void values_custom_enter(s32 slot) {
    if (slot < 0 || slot >= VAL_CUSTOM_SLOTS) return;
    sEditSlot = slot;
    if (sCustAddr[slot] == 0) sCustAddr[slot] = 0x80000000u;   /* valid base */
    sCustByte = 3;                                             /* cursor at LSB */
}

void values_custom_input(u16 pressed, u16 down) {
    s32 s = sEditSlot;
    s32 shift;
    u32 byte;
    (void) down;
    if (s < 0 || s >= VAL_CUSTOM_SLOTS) return;
    shift = (3 - sCustByte) * 8;

    if (pressed & U_CBUTTONS) {
        byte = ((sCustAddr[s] >> shift) + 1) & 0xFFu;
        sCustAddr[s] = (sCustAddr[s] & ~(0xFFu << shift)) | (byte << shift);
    }
    if (pressed & D_CBUTTONS) {
        byte = ((sCustAddr[s] >> shift) - 1) & 0xFFu;
        sCustAddr[s] = (sCustAddr[s] & ~(0xFFu << shift)) | (byte << shift);
    }
    if ((pressed & L_CBUTTONS) && sCustByte > 0) sCustByte--;
    if ((pressed & R_CBUTTONS) && sCustByte < 3) sCustByte++;
    if (pressed & Z_TRIG) sCustAddr[s] = 0;              /* clear slot */
}

void values_custom_render(void) {
    s32 s = sEditSlot;
    u32 addr;
    char buf[24];
    s32 n, by;

    if (s < 0 || s >= VAL_CUSTOM_SLOTS) return;
    addr = sCustAddr[s];

    /* which slot is being edited */
    n = 0; app_str(buf, &n, "SLOT "); app_int(buf, &n, s + 1); buf[n] = 0;
    pgfx_str(20, 170, buf);

    /* Address row: "ADDR 80 00 00 00" with an up-arrow under the current byte. */
    pgfx_str(20, 148, "ADDR");
    for (by = 0; by < 4; by++) {
        u8 v = (u8) (addr >> ((3 - by) * 8));
        s32 x = 88 + by * 38;
        buf[0] = sHex[(v >> 4) & 0xF];
        buf[1] = sHex[v & 0xF];
        buf[2] = 0;
        pgfx_str(x, 148, buf);
        if (by == sCustByte) pgfx_str(x + 6, 134, "[");   /* '[' = up-arrow glyph */
    }

    /* Value row + hints. */
    n = 0;
    app_str(buf, &n, "VAL ");
    if (mem_valid(addr)) app_int(buf, &n, mem_read(addr));
    else                 app_str(buf, &n, "--");
    buf[n] = 0;
    pgfx_str(20, 114, buf);

    pgfx_str(20, 88, "C UD BYTE  C LR MOVE");
    pgfx_str(20, 68, "Z CLEAR  B BACK");
}

#endif

#endif /* PRACTICE_ROM (VANILLA-PURE translation-unit gate) */
