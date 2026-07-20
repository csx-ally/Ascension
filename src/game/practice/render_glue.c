#include "config.h"
/* VANILLA-PURE translation-unit gate: under PRACTICE_ROM=0 this whole file
   compiles to nothing so no practice symbol can leak into the pure base. */
#if PRACTICE_ROM

/* render_glue.c
 *
 * Replacement copies of the render-path functions that carried in-source
 * practice hooks, plus the practice-only fade-counter reset helper:
 *
 *   screen_transition.c: reset_transition_fade_timers (practice-only, moved),
 *                         set_and_reset_transition_fade_timer (menu freeze),
 *                         render_textured_transition (menu freezes tex anim)
 *   area.c: render_game (menu freezes gWarpTransDelay)
 *   moving_texture.c: geo_wdw_set_initial_water_level (STAGE > WDW),
 *                         geo_movtex_draw_water_regions (STAGE > JRB MIST)
 *
 * Vanilla originals are hook-free again; the patch pipeline redirects their
 * entries here (tools/practice_hooks.py, kind="j"). Copies are vanilla-true;
 * switches are written as if/else chains (jump-table guard).
 */

#include <PR/ultratypes.h>
#include <PR/gbi.h>

#include "../../../include/sm64.h"
#include "../../../include/gfx_dimensions.h"
#include "../../../include/course_table.h"
#include "../area.h"
#include "../camera.h"
#include "../game_init.h"
#include "../memory.h"
#include "../print.h"
#include "../ingame_menu.h"
#include "../hud.h"
#include "../profiler.h"   /* BEFORE_DISPLAY_LISTS etc. */
#include "../save_file.h"
#include "../screen_transition.h"
#include "../moving_texture.h"
#include "../mario_actions_cutscene.h"
#include "../rendering_graph_node.h"
#include "../object_list_processor.h"
#include "../segment2.h"
#include "../../engine/math_util.h"
#include "../../engine/graph_node.h"
#include "practice_main.h"
#if PRACTICE_ENABLE_MENU
#include "savefile_edit.h"
#endif
#if PRACTICE_ENABLE_GHOSTS
#include "ghost.h"         /* ghost replay dithered-transparency tint */
extern struct MarioState *gMarioState;   /* level_update.c (modelState tint) */
#endif

/* vanilla globals/functions without header prototypes (all non-static) */
extern u8 sTransitionColorFadeCount[4];
extern u16 sTransitionTextureFadeCount[2];
extern void *sTextureTransitionID[];
extern f32 calc_tex_transition_time(s8 fadeTimer, s8 transTime, struct WarpTransitionData *transData);
extern u16 convert_tex_transition_angle_to_pos(struct WarpTransitionData *transData);
extern s16 center_tex_transition_x(struct WarpTransitionData *transData, f32 texTransTime, u16 texTransPos);
extern s16 center_tex_transition_y(struct WarpTransitionData *transData, f32 texTransTime, u16 texTransPos);
extern s16 calc_tex_transition_radius(s8 fadeTimer, s8 transTime, struct WarpTransitionData *transData);
extern void load_tex_transition_vertex(Vtx *verts, s8 fadeTimer, struct WarpTransitionData *transData,
                                       s16 centerTransX, s16 centerTransY, s16 texTransRadius, s8 transTexType);
extern Vp D_8032CF00;
extern Vp *D_8032CE74;
extern Vp *D_8032CE78;
extern s16 gWarpTransDelay;
extern u32 gFBSetColor;
extern u32 gWarpTransFBSetColor;
extern s8 gMovtexVtxColor;
extern s16 gMovetexLastTextureId;
extern s8 gWDWWaterLevelSet;
extern Gfx *movtex_gen_quads_id(s16 id, s16 y, void *movetexQuadsSegmented);
extern void *get_quad_collection_from_id(u32 id);
extern void movtex_change_texture_format(u32 quadCollectionId, Gfx **gfx);

/* moving_texture.c's file-local tint ids (values identical) */
#define MOVTEX_VTX_COLOR_DEFAULT 0
#define MOVTEX_VTX_COLOR_YELLOW 1
#define MOVTEX_VTX_COLOR_RED 2

/* Practice: the fade counters are free-running — they advance every frame
   a transition renders and only auto-reset to 0 when a fade reaches transTime.
   play_transition does NOT reset them, which is fine in vanilla (warps are
   always spaced past a fade's end) but breaks rapid practice resets: a white
   fade re-triggered mid-cycle continues from the leftover count, so when the
   count is near the end the fade is invisible (instant respawn, no fade-in).
   Call this right before starting a practice transition so it always plays from
   the start. fadeTimer 0 is the one render_game/warp transitions use.
   (Moved here 1:1 from screen_transition.c — practice-only helper.) */
void reset_transition_fade_timers(void) {
    sTransitionColorFadeCount[0] = 0;
    sTransitionTextureFadeCount[0] = 0;
    /* also drop any pending pre-transition DELAY. A painting jump arms its
       fade via play_transition_after_delay (gWarpTransDelay > 0). If the player
       L-resets DURING that delay window, the reset aborts the warp but
       play_transition never clears gWarpTransDelay, so render_game keeps
       counting it down before drawing the reset's fade — the reset fade-in came
       in late ("Fade-in verschoben/verspätet"). Every practice fade must start
       immediately, so clear the leftover delay here too. */
    gWarpTransDelay = 0;
}

/* set_and_reset_transition_fade_timer replacement (menu freezes fades). */
s32 practice_set_and_reset_transition_fade_timer(s8 fadeTimer, u8 transTime) {
    s32 reset = FALSE;

    /* Practice: the menu freezes fades — don't advance the counters, never
       report "done"; the transition keeps drawing its current frame and
       resumes exactly there when the menu closes. */
    if (practice_is_paused()) {
        return FALSE;
    }

    sTransitionColorFadeCount[fadeTimer]++;

    if (sTransitionColorFadeCount[fadeTimer] == transTime) {
        sTransitionColorFadeCount[fadeTimer] = 0;
        sTransitionTextureFadeCount[fadeTimer] = 0;
        reset = TRUE;
    }
    return reset;
}

/* render_textured_transition replacement (menu freezes the texture spin).
   The two vanilla switch(transTexType) dispatches are if/else here. */
s32 practice_render_textured_transition(s8 fadeTimer, s8 transTime, struct WarpTransitionData *transData,
                                        s8 texID, s8 transTexType) {
    f32 texTransTime = calc_tex_transition_time(fadeTimer, transTime, transData);
    u16 texTransPos = convert_tex_transition_angle_to_pos(transData);
    s16 centerTransX = center_tex_transition_x(transData, texTransTime, texTransPos);
    s16 centerTransY = center_tex_transition_y(transData, texTransTime, texTransPos);
    s16 texTransRadius = calc_tex_transition_radius(fadeTimer, transTime, transData);
    Vtx *verts = alloc_display_list(8 * sizeof(*verts));

    if (verts != NULL) {
        load_tex_transition_vertex(verts, fadeTimer, transData, centerTransX, centerTransY, texTransRadius, transTexType);
        gSPDisplayList(gDisplayListHead++, dl_proj_mtx_fullscreen)
        gDPSetCombineMode(gDisplayListHead++, G_CC_SHADE, G_CC_SHADE);
        gDPSetRenderMode(gDisplayListHead++, G_RM_AA_OPA_SURF, G_RM_AA_OPA_SURF2);
        gSPVertex(gDisplayListHead++, VIRTUAL_TO_PHYSICAL(verts), 8, 0);
        gSPDisplayList(gDisplayListHead++, dl_transition_draw_filled_region);
        gDPPipeSync(gDisplayListHead++);
        gDPSetCombineMode(gDisplayListHead++, G_CC_MODULATEIDECALA, G_CC_MODULATEIDECALA);
        gDPSetRenderMode(gDisplayListHead++, G_RM_AA_XLU_SURF, G_RM_AA_XLU_SURF2);
        gDPSetTextureFilter(gDisplayListHead++, G_TF_BILERP);
        if (transTexType == TRANS_TYPE_MIRROR) {
            gDPLoadTextureBlock(gDisplayListHead++, sTextureTransitionID[texID], G_IM_FMT_IA, G_IM_SIZ_8b, 32, 64, 0,
                G_TX_WRAP | G_TX_MIRROR, G_TX_WRAP | G_TX_MIRROR, 5, 6, G_TX_NOLOD, G_TX_NOLOD);
        } else {
            gDPLoadTextureBlock(gDisplayListHead++, sTextureTransitionID[texID], G_IM_FMT_IA, G_IM_SIZ_8b, 64, 64, 0,
                G_TX_CLAMP, G_TX_CLAMP, 6, 6, G_TX_NOLOD, G_TX_NOLOD);
        }
        gSPTexture(gDisplayListHead++, 0xFFFF, 0xFFFF, 0, G_TX_RENDERTILE, G_ON);
        gSPVertex(gDisplayListHead++, VIRTUAL_TO_PHYSICAL(verts), 4, 0);
        gSPDisplayList(gDisplayListHead++, dl_draw_quad_verts_0123);
        gSPTexture(gDisplayListHead++, 0xFFFF, 0xFFFF, 0, G_TX_RENDERTILE, G_OFF);
        gSPDisplayList(gDisplayListHead++, dl_screen_transition_end);
        /* Practice: freeze the texture spin/march while the menu is open. */
        if (!practice_is_paused()) {
            sTransitionTextureFadeCount[fadeTimer] += transData->texTimer;
        }
    } else {
    }
    return set_and_reset_transition_fade_timer(fadeTimer, transTime);
}

/* render_game replacement (menu freezes the delayed-transition countdown). */
void practice_render_game(void) {
    if (gCurrentArea != NULL && !gWarpTransition.pauseRendering) {
#if PRACTICE_ENABLE_GHOSTS
        /* Ghost replay: render the re-sim Mario dithered semi-transparent (the
           "grissel" vanish-cap branch) on top of his dark-blue tint. modelState
           is read in GEO_CONTEXT_RENDER only (mario_misc.c geo_switch_mario_cap_effect
           / geo_mario_set_alpha), so forcing it here just before geo_process_root
           is render-only: 0 gameplay/desync cost, and mario_reset_bodystate wipes
           it next update. >>8 == 1 selects the vanish/alpha case; low byte = alpha. */
        if (ghost_playback_tint_active()
            && gMarioState != NULL
            && gMarioState->marioBodyState != NULL) {
            /* Respect the warp fade: mario_update already wrote the teleport
               fade alpha into modelState (0x100 | fadeWarpOpacity). Take the
               LOWER of that and the ghost tint, so Mario keeps fading out/in
               through a warp instead of snapping to the constant tint alpha. */
            s16 ms = gMarioState->marioBodyState->modelState;
            s32 curA = (ms & 0x100) ? (ms & 0xFF) : 255;
            s32 a = (curA < GHOST_TINT_ALPHA) ? curA : GHOST_TINT_ALPHA;
            gMarioState->marioBodyState->modelState = 0x100 | a;
        }
#endif
#if PRACTICE_ENABLE_GHOSTS
        /* splice the render-only ghost Mario into the object list just for
           this geo_process_root pass, so it renders under the LIVE camera in the
           right area; unlink right after (object pool stays untouched). */
        {
            s32 ghostLinked = ghost_render_attach();
            FCELL(FC_SCENE, geo_process_root(gCurrentArea->unk04, D_8032CE74, D_8032CE78, gFBSetColor));
            if (ghostLinked) ghost_render_detach();
        }
#else
        geo_process_root(gCurrentArea->unk04, D_8032CE74, D_8032CE78, gFBSetColor);
#endif

        gSPViewport(gDisplayListHead++, VIRTUAL_TO_PHYSICAL(&D_8032CF00));

        gDPSetScissor(gDisplayListHead++, G_SC_NON_INTERLACE, 0, BORDER_HEIGHT, SCREEN_WIDTH,
                      SCREEN_HEIGHT - BORDER_HEIGHT);
        render_hud();

        gDPSetScissor(gDisplayListHead++, G_SC_NON_INTERLACE, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
        render_text_labels();
        do_cutscene_handler();
        print_displaying_credits_entry();

        gDPSetScissor(gDisplayListHead++, G_SC_NON_INTERLACE, 0, BORDER_HEIGHT, SCREEN_WIDTH,
                      SCREEN_HEIGHT - BORDER_HEIGHT);
        gMenuOptSelectIndex = render_menus_and_dialogs();
        if (gMenuOptSelectIndex != MENU_OPT_NONE) {
            gSaveOptSelectIndex = gMenuOptSelectIndex;
        }

        if (D_8032CE78 != NULL) {
            make_viewport_clip_rect(D_8032CE78);
        } else {
            gDPSetScissor(gDisplayListHead++, G_SC_NON_INTERLACE, 0, BORDER_HEIGHT, SCREEN_WIDTH,
                          SCREEN_HEIGHT - BORDER_HEIGHT);
        }

        if (gWarpTransition.isActive) {
            if (gWarpTransDelay == 0) {
                gWarpTransition.isActive = !render_screen_transition(0, gWarpTransition.type, gWarpTransition.time,
                                                                     &gWarpTransition.data);
                if (!gWarpTransition.isActive) {
                    if (gWarpTransition.type & 1) {
                        gWarpTransition.pauseRendering = TRUE;
                    } else {
                        set_warp_transition_rgb(0, 0, 0);
                    }
                }
            } else if (!practice_is_paused()) {
                /* Practice: the menu freezes the pre-transition delay too. */
                gWarpTransDelay--;
            }
        }
    } else {
        render_text_labels();
        if (D_8032CE78 != NULL) {
            clear_viewport(D_8032CE78, gWarpTransFBSetColor);
        } else {
            clear_framebuffer(gWarpTransFBSetColor);
        }
    }

    D_8032CE74 = NULL;
    D_8032CE78 = NULL;
}

/* display_and_vsync replacement — vanilla-true, plus ONE insertion:
   the practice overlay is CPU-blitted straight into the COMPLETED framebuffer
   right before it is handed to the VI. Zero RDP/TMEM/blender cost for the
   whole HUD — the blit runs in time the CPU would idle-wait anyway. */
extern OSMesgQueue gGfxVblankQueue;
extern OSMesgQueue gGameVblankQueue;
extern OSMesg gMainReceivedMesg;
extern void (*gGoddardVblankCallback)(void);
extern struct SPTask *gGfxSPTask;
extern uintptr_t gPhysicalFramebuffers[3];
extern u32 gGlobalTimer;
extern u16 sRenderedFramebuffer;   /* de-static (game_init.c) */
void practice_fb_flush(u16 *fb);   /* practice_gfx.c */
extern u8 gPgfxFbMode;             /* practice_gfx.c (queue arm flag) */

#if PRACTICE_ENABLE_RDP_DIAG
/* ---- RDP HW performance counters + CPU/VI, per rendered frame ----
   The DPC counters are 24-bit free-running busy counters on the RCP clock
   (62.5 MHz). Read at the gfx-task-done point each frame; wrap-safe deltas.
   A normal 30fps frame is 2 VIs; >2 = lag frame -> freeze that frame's
   numbers for the overlay. NO USB prints here (PI traffic = own lag!).
   FIX: called from practice_global_update -- practice_display_and_
   vsync below is an UNHOOKED leftover (not in the patch table) and
   never runs; the counters are free-running, so any stable once-per-frame
   read point yields correct per-frame deltas. */
#define DPC_REG(off) (*(volatile u32 *)(0xA4100000u + (u32)(off)))
extern u32 gNumVblanks;                      /* main.h (VI interrupts) */
u32 gDiagVi,    gDiagPipe,    gDiagBuf,    gDiagTmem,    gDiagCpu;
u32 gDiagLagVi, gDiagLagPipe, gDiagLagBuf, gDiagLagTmem, gDiagLagCpu;
u32 gDiagLagFlash;                           /* frames left to show frozen */
/* Perf-HUD: full per-CHIP utilisation as % of one 2-VI (30 fps) frame budget,
   from the vanilla profiler timestamps. CPU = game logic (thread 5), RSP = gfx
   microcode, RDP = the RDP tail after the RSP (TASKS_QUEUED..RSP..RDP_COMPLETE).
   *Lag* copies = frozen at the last real lag frame so you see who was maxed. */
u32 gDiagCpuP,    gDiagRspP,    gDiagRdpP;
u32 gDiagLagCpuP, gDiagLagRspP, gDiagLagRdpP;
static u32 sDgPipe, sDgBuf, sDgTmem, sDgVbl;

void practice_rdp_diag_tick(void) {
    u32 pipe = DPC_REG(0x18);                /* DPC_PIPEBUSY */
    u32 buf  = DPC_REG(0x14);                /* DPC_BUFBUSY */
    u32 tmem = DPC_REG(0x1C);                /* DPC_TMEM */
    u32 vbl  = gNumVblanks;
    extern u32 gPracticeProfUsShown;         /* practice_main.c (PROF) */
    extern struct ProfilerFrameData gProfilerFrameData[2];   /* profiler.h */
    extern s16 gCurrentFrameIndex1;
    /* last completed frame (^1 = the one not being written right now) */
    struct ProfilerFrameData *pf = &gProfilerFrameData[gCurrentFrameIndex1 ^ 1];
    gDiagPipe = (pipe - sDgPipe) & 0x00FFFFFFu;
    gDiagBuf  = (buf  - sDgBuf ) & 0x00FFFFFFu;
    gDiagTmem = (tmem - sDgTmem) & 0x00FFFFFFu;
    gDiagCpu  = gPracticeProfUsShown;        /* practice-only CPU us/frame */
    gDiagVi   = vbl - sDgVbl;
    /* CPU/RSP/RDP -> % of budget. OSTime runs at the 46.875 MHz COUNT clock, so a
       full 2-VI (33.3 ms) frame = 1,562,500 counts; /15625 = percent. */
    gDiagCpuP = (u32) ((pf->gameTimes[3] - pf->gameTimes[0]) / 15625u);
    gDiagRspP = (u32) ((pf->gfxTimes[1]  - pf->gfxTimes[0])  / 15625u);
    gDiagRdpP = (u32) ((pf->gfxTimes[2]  - pf->gfxTimes[1])  / 15625u);
    sDgPipe = pipe; sDgBuf = buf; sDgTmem = tmem; sDgVbl = vbl;
    /* ONLY true gameplay lag frames (3-6 VIs). Level loads are 10-59
       VIs; arming the overlay from those made the L-line render into the
       first post-load frames = the intro-frame RDP-wedge class (all
       three DP=0x160 freezes sat exactly on a level entry). */
    if (gDiagVi > 2 && gDiagVi <= 6) {
        gDiagLagVi   = gDiagVi;
        gDiagLagPipe = gDiagPipe;
        gDiagLagBuf  = gDiagBuf;
        gDiagLagTmem = gDiagTmem;
        gDiagLagCpu  = gDiagCpu;
        gDiagLagCpuP = gDiagCpuP;
        gDiagLagRspP = gDiagRspP;
        gDiagLagRdpP = gDiagRdpP;
        gDiagLagFlash = 150;                 /* ~5 s frozen on screen */
    } else if (gDiagLagFlash != 0) {
        gDiagLagFlash--;
    }
}
#endif

/* practice_display_and_vsync removed — dead code: an UNHOOKED leftover (not in
   tools/practice_hooks.py, never called). The live display path is vanilla
   display_and_vsync in game_init.c. Reclaims its ROM bytes. */

/* geo_wdw_set_initial_water_level replacement (STAGE > WDW override). */
Gfx *practice_geo_wdw_set_initial_water_level(s32 callContext, UNUSED struct GraphNode *node,
                                              UNUSED Mat4 mtx) {
    s32 i;
    UNUSED u8 unused[] = { 1, 0, 4, 0, 7, 0, 10, 0 };
    s16 wdwWaterHeight;

    /* Why was this global variable needed when they could just check for GEO_CONTEXT_AREA_LOAD? */
    if (callContext != GEO_CONTEXT_RENDER) {
        gWDWWaterLevelSet = FALSE;
    } else if (callContext == GEO_CONTEXT_RENDER && gEnvironmentRegions != NULL
               && !gWDWWaterLevelSet) {
        if (gPaintingMarioYEntry <= 1382.4) {
            wdwWaterHeight = 31;
        } else if (gPaintingMarioYEntry >= 1600.0) {
            wdwWaterHeight = 2816;
        } else {
            wdwWaterHeight = 1024;
        }
#if PRACTICE_ENABLE_MENU
        /* STAGE > WDW: force the entry water level regardless of jump-in height. */
        if (gStageWdw == STAGE_WDW_LOW) {
            wdwWaterHeight = 31;
        } else if (gStageWdw == STAGE_WDW_MID) {
            wdwWaterHeight = 1024;
        } else if (gStageWdw == STAGE_WDW_HIGH) {
            wdwWaterHeight = 2816;
        }
#endif
        for (i = 0; i < *gEnvironmentRegions; i++) {
            gEnvironmentRegions[i * 6 + 6] = wdwWaterHeight;
        }
        gWDWWaterLevelSet = TRUE;
    }
    return NULL;
}

/* geo_movtex_draw_water_regions replacement (STAGE > JRB MIST override). */
Gfx *practice_geo_movtex_draw_water_regions(s32 callContext, struct GraphNode *node, UNUSED Mat4 mtx) {
    Gfx *gfxHead = NULL;
    Gfx *gfx = NULL;
    Gfx *subList;
    void *quadCollection;
    struct GraphNodeGenerated *asGenerated;
    s16 numWaterBoxes;
    s16 waterId;
    s16 waterY;
    s32 i;

    if (callContext == GEO_CONTEXT_RENDER) {
        gMovtexVtxColor = MOVTEX_VTX_COLOR_DEFAULT;
        if (gEnvironmentRegions == NULL) {
            return NULL;
        }
        numWaterBoxes = gEnvironmentRegions[0];
        gfxHead = alloc_display_list((numWaterBoxes + 3) * sizeof(*gfxHead));
        if (gfxHead == NULL) {
            return NULL;
        } else {
            gfx = gfxHead;
        }
        asGenerated = (struct GraphNodeGenerated *) node;
        if (asGenerated->parameter == JRB_MOVTEX_INITIAL_MIST) {
#if PRACTICE_ENABLE_MENU
            /* STAGE > JRB MIST: DESPAWN = no mist; SPAWN = force it (skip the
               under-water / Plunder-star gate that normally hides it). */
            if (gStageJrbMist == STAGE_JRBMIST_DESPAWN) {
                return NULL;
            }
            if (gStageJrbMist != STAGE_JRBMIST_SPAWN)
#endif
            {
                if (gLakituState.goalPos[1] < 1024.0) { /* if camera under water */
                    return NULL;
                }
                if (save_file_get_star_flags(gCurrSaveFileNum - 1, COURSE_NUM_TO_INDEX(COURSE_JRB))
                    & (1 << 0)) { /* the "Plunder in the Sunken Ship" star in JRB is collected */
                    return NULL;
                }
            }
        } else if (asGenerated->parameter == HMC_MOVTEX_TOXIC_MAZE_MIST) {
            gMovtexVtxColor = MOVTEX_VTX_COLOR_YELLOW;
        } else if (asGenerated->parameter == SSL_MOVTEX_TOXBOX_QUICKSAND_MIST) {
            gMovtexVtxColor = MOVTEX_VTX_COLOR_RED;
        }
        quadCollection = get_quad_collection_from_id(asGenerated->parameter);
        if (quadCollection == NULL) {
            return NULL;
        }

        asGenerated->fnNode.node.flags =
            (asGenerated->fnNode.node.flags & 0xFF) | (LAYER_TRANSPARENT_INTER << 8);

        movtex_change_texture_format(asGenerated->parameter, &gfx);
        gMovetexLastTextureId = -1;
        for (i = 0; i < numWaterBoxes; i++) {
            waterId = gEnvironmentRegions[i * 6 + 1];
            waterY = gEnvironmentRegions[i * 6 + 6];
            subList = movtex_gen_quads_id(waterId, waterY, quadCollection);
            if (subList != NULL) {
                gSPDisplayList(gfx++, VIRTUAL_TO_PHYSICAL(subList));
            }
        }
        gSPDisplayList(gfx++, dl_waterbox_end);
        gSPEndDisplayList(gfx);
    }
    return gfxHead;
}

#endif /* PRACTICE_ROM */
