#include "config.h"
/* VANILLA-PURE translation-unit gate (mirror ghost.c). */
#if PRACTICE_ROM
#if PRACTICE_ENABLE_GHOSTS

#include "ghost.h"                 /* (via types.h->ultra64.h: osWritebackDCache) */
#if PRACTICE_ENABLE_CAP_EMBLEM
#include "cap_emblem.h"           /* bake the ghost model look into the puppet copy */
#endif
#include "../memory.h"            /* DmaHandlerList, load_patchable_table, segments*/
#include "../../engine/graph_node.h"   /* geo_*, AND <PR/gbi.h>: Gfx/gSPSegment */
#include "../../../include/macros.h"   /* VIRTUAL_TO_PHYSICAL */
#include "../../../include/mario_animation_ids.h"  /* MARIO_ANIM_STAR_DANCE */

/* ---------------------------------------------------------------------------
   Race RENDER: a render-only SECOND Mario that replays the ghost's
   recorded pose/animation while you drive the real one. It is NOT an object-pool
   entry: we keep our own GraphNodeObject and our own
   animation DMA buffer, and splice the node into the scene's object list only for
   the duration of geo_process_root — so it renders under the live camera, in the
   correct area, and the object pool / Mario's sim are never touched.

   own anim buffer: set_mario_animation DMAs into the SHARED gMarioAnimsBuf;
   if the ghost used it, it would corrupt the real Mario's animation. So the ghost
   DMAs into its own gGhostAnimBuf via gGhostAnimList (reusing Mario's read-only DMA
   table — zero extra main-pool cost).

   look: reuse the real mario_geo (gMarioObject's sharedChild) MINUS its
   leading GEO_SHADOW (ghost_geo_skip_shadow -> no shadow). Position + ANIMATION are
   the ghost's (own animInfo). Drawing Mario's geo twice is sim-safe: the only
   mutation, geo_mario_hand_foot_scaler's punchState--, is guarded by
   sMarioAttackAnimCounter==gAreaUpdateCounter so it fires once per frame regardless.
   Ghost LOOK = dark-blue dither "spirit": two GEO_ASM bracket nodes around the ghost
   force gBodyStates[0].modelState to the vanish-cap dither (transparency) and remap
   segment 0x04 to a blue-tinted group0 copy (colour) for the ghost's render only —
   see sGhostFxIn/Out + ghost_tint_ensure. Both render-only; the live Mario keeps the
   player's colours/solidity. (Reduced LOD / render-mode toggle = later M4.9.)
   --------------------------------------------------------------------------- */

extern struct Object *gMarioObject;                 /* object_list_processor.c */
extern struct MarioState *gMarioState;              /* mario.c (heldObj for the held-obj skip) */
extern struct DmaHandlerList gMarioAnimsBuf;        /* game_init.c (reuse its table)*/
extern u8 gMarioAnims[];                            /* game_init.c */
extern struct GraphNode gObjParentGraphNode;        /* geo_layout.c (object list) */
extern struct MarioBodyState gBodyStates[];         /* mario_misc.c (shared body state) */
extern s16 gCurrLevelNum;
extern s16 gCurrAreaIndex;
/* The 6 shared Mario light groups (de-const'd in model.inc.c). Their ADDRESS is a
   segment-0x04 address; segmented_to_virtual resolves it to the live group0. */
extern Lights1 mario_red_lights_group, mario_blue_lights_group, mario_white_lights_group,
               mario_brown1_lights_group, mario_beige_lights_group, mario_brown2_lights_group;

#define GHOST_GROUP0_SEG 0x04

/* The ghost's render node. A FULL struct Object (zeroed BSS), NOT a bare
   GraphNodeObject: the shared mario_geo carries the held-object + Bowser-body geo
   ASM (geo_update_body_rot_from_parent) which casts gCurGraphNodeObject to
   struct Object* and reads obj->prevObj. While you HOLD Bowser, the ghost renders
   the held Bowser too, and that cast read garbage past a bare node -> NaN -> FPE
   crash (BITS tail-grab). A full zeroed Object makes prevObj (and every other
   field) read NULL/0 so those paths safely no-op. header.gfx is at offset 0, so
   (struct Object*)&sGhostGfx.node == &sGhostObj — the cast resolves correctly. */
static struct Object sGhostObj;
#define sGhostGfx (sGhostObj.header.gfx)
/* GEO_ASM bracket nodes spliced around sGhostGfx in the object list (look).
   The ghost shares mario_geo, so its look is forced for the ghost's render ONLY:
   (1) gBodyStates[0].modelState -> vanish-cap dither (the player is drawn first,
       opaque; restored right after) — that's the see-through "grissel"; and
   (2) segment 0x04 -> the dark-blue tinted group0 COPY (gsSPSegment, resolved at
       RSP-execution time) so the ghost's light groups read GHOST_TINT while the
       live Mario keeps the player's colours. Both are render-only. The ghost's geo
       is entirely LAYER_TRANSPARENT (the vanish geo), so a single in/out pair in
       that one bucket cleanly brackets the whole ghost. */
static struct GraphNodeGenerated sGhostFxIn;
static struct GraphNodeGenerated sGhostFxOut;
static s16 sSavedModelState;
static struct Object *sSavedHeldObj;   /* your held object, parked during the ghost's draw */
static u8 *sGroup0Orig = NULL;   /* live group0 base (segment 4), for the restore */
static s32 sTintReady  = 0;      /* 1 once the blue copy is built + cache-flushed */

/* Build the dark-blue group0 copy ONCE: snapshot the live segment-4 data, patch its
   6 light groups to GHOST_TINT, and write it back to RDRAM so the RSP DMAs the blue
   data. group0's non-light data is static, so one snapshot holds for the session. */
static void ghost_tint_patch(Lights1 *seg, u8 *copyBase, u8 *origBase) {
    u8 *virt = (u8 *) segmented_to_virtual(seg);
    Lights1 *lt = (Lights1 *) (copyBase + (virt - origBase));
    lt->a.l.col[0]    = GHOST_TINT_R >> 1; lt->a.l.col[1]    = GHOST_TINT_G >> 1; lt->a.l.col[2]    = GHOST_TINT_B >> 1;
    lt->a.l.colc[0]   = GHOST_TINT_R >> 1; lt->a.l.colc[1]   = GHOST_TINT_G >> 1; lt->a.l.colc[2]   = GHOST_TINT_B >> 1;
    lt->l[0].l.col[0] = GHOST_TINT_R;      lt->l[0].l.col[1] = GHOST_TINT_G;      lt->l[0].l.col[2] = GHOST_TINT_B;
    lt->l[0].l.colc[0]= GHOST_TINT_R;      lt->l[0].l.colc[1]= GHOST_TINT_G;      lt->l[0].l.colc[2]= GHOST_TINT_B;
}
static void ghost_tint_ensure(void) {
    u8 *orig, *dst;
    u32 *ds, *ss, n, i;
    if (sTintReady) return;
    orig = (u8 *) get_segment_base_addr(GHOST_GROUP0_SEG);
    if (orig == NULL) return;   /* segment 4 not mapped yet */
    sGroup0Orig = orig;
    dst = gGhostGroup0Copy;
    /* word copy (group0 + dst are 4-aligned, size 0x35378 % 4 == 0) — 4x fewer
       iterations than a byte loop so the one-time 213 KB snapshot can't stall a frame */
    ds = (u32 *) dst; ss = (u32 *) orig; n = (u32) GHOST_GROUP0_SIZE >> 2;
    for (i = 0; i < n; i++) ds[i] = ss[i];
    ghost_tint_patch(&mario_red_lights_group,    dst, orig);
    ghost_tint_patch(&mario_blue_lights_group,   dst, orig);
    ghost_tint_patch(&mario_white_lights_group,  dst, orig);
    ghost_tint_patch(&mario_brown1_lights_group, dst, orig);
    ghost_tint_patch(&mario_beige_lights_group,  dst, orig);
    ghost_tint_patch(&mario_brown2_lights_group, dst, orig);
#if PRACTICE_ENABLE_CAP_EMBLEM
    /* bake the replay's ghost-model look into the copy too — erase the M emblem,
       blue overall buttons, blue/red eyes — so the race PUPPET (which renders through
       this copy) matches the replay ghost. Live group0 (your Mario) is untouched. */
    cap_emblem_apply_to_copy(dst, orig);
#endif
    osWritebackDCache(dst, GHOST_GROUP0_SIZE);   /* flush so the RSP sees the blue copy */
    sTintReady = 1;
}

/* swap-IN (runs in the transparent bucket, right before the ghost's DLs): force the
   vanish dither (build-time, picks the geo branch) + remap segment 4 to the blue
   copy (execution-time, so the ghost's light/vtx/tex refs resolve there). */
static Gfx *ghost_fx_in(s32 callContext, struct GraphNode *node, void *ctx) {
    (void) node; (void) ctx;
    if (callContext == GEO_CONTEXT_RENDER) {
        Gfx *dl, *g;
        extern s32 gGhostRaceRender;
        sSavedModelState = gBodyStates[0].modelState;
        /* FULL = the see-through vanish-cap dither (pretty, but the transparent bucket +
           per-pixel blend is the Fillrate/PIPE hog). REDUCED = solid OPAQUE (modelState 0),
           so the puppet renders in Mario's cheap opaque layer — biggest PIP win; the blue
           still comes from the segment-4 swap below (now emitted into the opaque bucket via
           the FX node layer set in ghost_render_attach). */
        /* EXTREME-OPT: FULL renders SOLID OPAQUE (modelState 0) in Mario's cheap opaque
           layer instead of the LAYER_TRANSPARENT vanish-dither. The dither put the whole
           2nd Mario in the transparent bucket with a per-pixel alpha BLEND = the fillrate
           (PIP/RDP) hog. Opaque = no blend read, drawn in the ZB opaque pass. The blue
           still comes from the segment-4 swap, now emitted into the OPAQUE bucket (FX node
           layer = LAYER_OPAQUE in ghost_render_attach). HW-VERIFY the ghost is solid blue;
           if an alpha part (face/eyes, TEX_EDGE) shows red, add a 2nd FX bracket in
           LAYER_ALPHA (layer 4) so the swap wraps that bucket too. */
        (void) gGhostRaceRender;
        /* Bug#2: FULL race-puppet TRANSPARENCY. gGhostFullTransp 0 -> alpha 255 ->
           modelState 0 = the cheap SOLID OPAQUE path (default, no fillrate cost, the
           shipped look). A non-zero transparency selects the vanish-cap dither branch
           (0x100 | alpha) so the puppet renders see-through; ghost_render_attach moves
           the FX brackets to LAYER_TRANSPARENT to match (so the segment-4 blue swap
           still wraps the now-transparent display lists). */
        {
            extern s32 gGhostFullTransp;
            s32 a = 255 - gGhostFullTransp;
            if (a < 0)   a = 0;
            if (a > 255) a = 255;
            gBodyStates[0].modelState = (a >= 255) ? 0 : (0x100 | (a & 0xFF));
        }
        /* The ghost must NOT redraw your HELD object (e.g. Bowser): the shared geo's
           held-object node sets objNode from gMarioState->heldObj, so a 2nd Bowser
           popped in (heavy lag). Clear heldObj for the ghost's pass (you're drawn
           first, so yours already rendered); fx_out restores it. */
        sSavedHeldObj = (gMarioState != NULL) ? gMarioState->heldObj : NULL;
        if (gMarioState != NULL) gMarioState->heldObj = NULL;
        if (!sTintReady) return NULL;
        dl = alloc_display_list(2 * sizeof(Gfx));
        if (dl == NULL) return NULL;
        g = dl;
        gSPSegment(g++, GHOST_GROUP0_SEG, VIRTUAL_TO_PHYSICAL(gGhostGroup0Copy));
        gSPEndDisplayList(g);
        return dl;
    }
    return NULL;
}
/* swap-OUT (right after the ghost's DLs): restore modelState + segment 4 so the rest
   of the frame (HUD, other transparent objects in later buckets) is untouched. */
static Gfx *ghost_fx_out(s32 callContext, struct GraphNode *node, void *ctx) {
    (void) node; (void) ctx;
    if (callContext == GEO_CONTEXT_RENDER) {
        Gfx *dl, *g;
        gBodyStates[0].modelState = sSavedModelState;
        if (gMarioState != NULL) gMarioState->heldObj = sSavedHeldObj;   /* give your held obj back */
        if (!sTintReady || sGroup0Orig == NULL) return NULL;
        dl = alloc_display_list(2 * sizeof(Gfx));
        if (dl == NULL) return NULL;
        g = dl;
        gSPSegment(g++, GHOST_GROUP0_SEG, VIRTUAL_TO_PHYSICAL(sGroup0Orig));
        gSPEndDisplayList(g);
        return dl;
    }
    return NULL;
}
/* Own DMA handler list -> own buffer; shares Mario's read-only dmaTable. */
static struct DmaHandlerList sGhostAnimList;
static s32 sInited = 0;
static s32 sDanceLen = 0;   /* MARIO_ANIM_STAR_DANCE length; once the synth dance
                               frame passes it, the ghost despawns (race done). */
static s32 sConsoleAttached = 0;   /* last attach was the CONSOLE billboard (detach path) */

/* M4.9 CONSOLE render mode — a small, camera-facing BILLBOARD "2D Mario" (SM64-tree
   style) built from a handful of flat VERTEX-COLOURED quads (cap / face / shirt /
   overalls / shoes) — NO texture, NO lighting, NO animation. ~10 triangles vs the real
   Mario's hundreds = near-0 RSP + tiny PIP, the cheapest recognisable puppet on real
   hardware. Mario-sized (~150 tall from the feet); GRAPH_RENDER_BILLBOARD orients it to
   the camera. (Colours are normal Mario; flip to blue here if you want the ghost look.) */
/* Ghost-Mario billboard texture: a real frontal Mario SPRITE (RGBA16 32x48,
   ghost-blue tinted, 1-bit alpha) drawn on ONE camera-facing quad. Looks far
   nicer than the old vertex-coloured quads and is CHEAPER (2 tris vs 32). The
   texture array is a plain static include (NOT in the asset pipeline -> no
   address drift / practice_patch break). Tint is BAKED into the texture; the
   quad verts stay white so MODULATERGBA shows it 1:1 (set them to a colour to
   re-tint live without re-converting). */
#include "ghost_mario_tex.h"   /* sGhostMarioTex[GHOST_TEX_W*GHOST_TEX_H], GHOST_TEX_W/H */
/* one quad, 4 verts. Local space: x = half-width, y = height from the FEET (0)
   up to the head (~141); z = 0. UVs (s,t) in S10.5 (texel<<5); texture row 0 =
   Mario's head, so the TOP verts (high y) get t=0. Vert order: BL,BR,TR,TL. */
#define GHOST_BB_HW   47               /* half-width (94 wide) */
#define GHOST_BB_H   141               /* height (94/141 ~= 32/48 tex aspect) */
#define GHOST_BB_SMAX (GHOST_TEX_W << 5)
#define GHOST_BB_TMAX (GHOST_TEX_H << 5)
#define G_WHT 0xFF, 0xFF, 0xFF, 0xFF   /* white shade -> texture shows 1:1 */
static const Vtx sGhostBbVtx[4] = {
    /* 0 BL */ {{{-GHOST_BB_HW,        0, 0}, 0, {0,            GHOST_BB_TMAX}, {G_WHT}}},
    /* 1 BR */ {{{ GHOST_BB_HW,        0, 0}, 0, {GHOST_BB_SMAX, GHOST_BB_TMAX}, {G_WHT}}},
    /* 2 TR */ {{{ GHOST_BB_HW, GHOST_BB_H, 0}, 0, {GHOST_BB_SMAX, 0},           {G_WHT}}},
    /* 3 TL */ {{{-GHOST_BB_HW, GHOST_BB_H, 0}, 0, {0,            0},            {G_WHT}}},
};
static Gfx *ghost_bb_gen(s32 callContext, struct GraphNode *node, void *ctx) {
    (void) node; (void) ctx;
    if (callContext == GEO_CONTEXT_RENDER) {
        Gfx *dl, *g;
        /* gDPLoadTextureBlock ~7 Gfx + the one quad (gSP2Triangles = 2 Gfx in
           f3d_old) + state/sync ~ 19; alloc 32 with margin. (Too small a DL
           overflows into adjacent gfx mem = corruption.) */
        dl = alloc_display_list(32 * sizeof(Gfx));
        if (dl == NULL) return NULL;
        g = dl;
        /* Self-contained state. Render MODE / cycle type come from the node's
           LAYER (4 = LAYER_ALPHA -> G_RM_AA_ZB_TEX_EDGE = alpha cutout), so we
           must NOT set them here (setting+not-restoring leaks into the scene).
           We DO set: SHADE on (carries the white modulate colour) + LIGHTING/
           CULL/TEXGEN off, texturing ON, the modulate-RGBA combiner. */
        gDPPipeSync(g++);
        gSPClearGeometryMode(g++, G_LIGHTING | G_CULL_BACK | G_TEXTURE_GEN);
        gSPSetGeometryMode(g++, G_SHADE | G_SHADING_SMOOTH);
        gSPTexture(g++, 0xFFFF, 0xFFFF, 0, G_TX_RENDERTILE, G_ON);
        gDPSetCombineMode(g++, G_CC_MODULATERGBA, G_CC_MODULATERGBA);
        gDPLoadTextureBlock(g++, VIRTUAL_TO_PHYSICAL(sGhostMarioTex),
                            G_IM_FMT_RGBA, G_IM_SIZ_16b, GHOST_TEX_W, GHOST_TEX_H, 0,
                            G_TX_CLAMP | G_TX_NOMIRROR, G_TX_CLAMP | G_TX_NOMIRROR,
                            5, 6, G_TX_NOLOD, G_TX_NOLOD);   /* masks=log2(32)=5, maskt=6>=log2(48) */
        gSPVertex(g++, VIRTUAL_TO_PHYSICAL(&sGhostBbVtx[0]), 4, 0);
        gSP2Triangles(g++, 0, 1, 2, 0x0, 0, 2, 3, 0x0);
        gDPPipeSync(g++);
        gSPTexture(g++, 0xFFFF, 0xFFFF, 0, G_TX_RENDERTILE, G_OFF);   /* don't leak texturing on */
        gSPSetGeometryMode(g++, G_LIGHTING | G_CULL_BACK);            /* restore for later objects */
        gSPEndDisplayList(g);
        return dl;
    }
    return NULL;
}
static struct GraphNodeGenerated sGhostBillboard;

static void ghost_render_ensure_init(void) {
    if (sInited) return;
    /* GraphNodeObject like init_graph_node_object, but WITHOUT
       GRAPH_RENDER_HAS_ANIMATION: we set animFrame from the recording each update,
       so geo_set_animation_globals must NOT advance it (it would double-step). */
    sGhostGfx.node.type     = GRAPH_NODE_TYPE_OBJECT;
    sGhostGfx.node.flags    = GRAPH_RENDER_ACTIVE;
    sGhostGfx.node.prev     = &sGhostGfx.node;
    sGhostGfx.node.next     = &sGhostGfx.node;
    sGhostGfx.node.parent   = NULL;
    sGhostGfx.node.children = NULL;
    sGhostGfx.sharedChild   = NULL;
    sGhostGfx.throwMatrix   = NULL;
    sGhostGfx.scale[0] = sGhostGfx.scale[1] = sGhostGfx.scale[2] = 1.0f;
    sGhostGfx.animInfo.animID    = -1;
    sGhostGfx.animInfo.curAnim   = NULL;
    sGhostGfx.animInfo.animFrame = 0;
    sGhostGfx.animInfo.animFrameAccelAssist = 0;
    sGhostGfx.animInfo.animAccel = 0;
    sGhostGfx.animInfo.animTimer = 0;
    /* animYTrans drives the animation's vertical root translation
       (gCurrAnimTranslationMultiplier = animYTrans / anim->animYTransDivisor). The
       real Mario uses m->unkB0, which init_mario pins to 0xBD and NEVER changes, so
       mirror that constant — 0 here zeroed the vertical for any anim with a nonzero
       divisor, sinking the ghost into the floor on those frames. */
    sGhostGfx.animInfo.animYTrans = 0xBD;
    /* GEO_ASM bracket nodes (GENERATED_LIST). Their returned gsSPSegment DLs append
       to layer 5 = LAYER_TRANSPARENT (high byte of flags) — the SAME bucket the ghost's
       vanish geo uses — so in that bucket they land [swapIn, ghost, swapOut] and the
       segment-4 remap brackets exactly the ghost's DLs. */
    sGhostFxIn.fnNode.node.type     = GRAPH_NODE_TYPE_GENERATED_LIST;
    sGhostFxIn.fnNode.node.flags    = (5 << 8) | GRAPH_RENDER_ACTIVE;
    sGhostFxIn.fnNode.node.prev     = &sGhostFxIn.fnNode.node;
    sGhostFxIn.fnNode.node.next     = &sGhostFxIn.fnNode.node;
    sGhostFxIn.fnNode.node.parent   = NULL;
    sGhostFxIn.fnNode.node.children = NULL;
    sGhostFxIn.fnNode.func          = ghost_fx_in;
    sGhostFxIn.parameter            = 0;
    sGhostFxOut.fnNode.node.type     = GRAPH_NODE_TYPE_GENERATED_LIST;
    sGhostFxOut.fnNode.node.flags    = (5 << 8) | GRAPH_RENDER_ACTIVE;
    sGhostFxOut.fnNode.node.prev     = &sGhostFxOut.fnNode.node;
    sGhostFxOut.fnNode.node.next     = &sGhostFxOut.fnNode.node;
    sGhostFxOut.fnNode.node.parent   = NULL;
    sGhostFxOut.fnNode.node.children = NULL;
    sGhostFxOut.fnNode.func          = ghost_fx_out;
    sGhostFxOut.parameter            = 0;
    /* Lazy: reuse Mario's already-loaded DMA table (set up in game init), aim it
       at our private buffer. Done on first pose so Mario's anims are ready. */
    sGhostAnimList.dmaTable    = gMarioAnimsBuf.dmaTable;
    sGhostAnimList.currentAddr = NULL;
    sGhostAnimList.bufTarget   = gGhostAnimBuf;
    /* M4.9 CONSOLE: the billboard quad node — sharedChild of the puppet object in
       CONSOLE mode. LAYER 4 (LAYER_ALPHA) so the layer supplies the TEX_EDGE
       render mode = 1-bit alpha CUTOUT (transparent sprite texels discarded, z
       correct, no XLU sorting) without ghost_bb_gen having to set a render mode. */
    sGhostBillboard.fnNode.node.type     = GRAPH_NODE_TYPE_GENERATED_LIST;
    sGhostBillboard.fnNode.node.flags    = (4 << 8) | GRAPH_RENDER_ACTIVE;
    sGhostBillboard.fnNode.node.prev     = &sGhostBillboard.fnNode.node;
    sGhostBillboard.fnNode.node.next     = &sGhostBillboard.fnNode.node;
    sGhostBillboard.fnNode.node.parent   = NULL;
    sGhostBillboard.fnNode.node.children = NULL;
    sGhostBillboard.fnNode.func          = ghost_bb_gen;
    sGhostBillboard.parameter            = 0;
    sInited = 1;
}

/* Load a Mario animation into the GHOST's buffer + point the node at it. Mirrors
   set_mario_animation's patch (segmented->physical on a fresh DMA), but on our own
   list/buffer so the real Mario's animation is never disturbed. We then pin the
   EXACT recorded frame (animAccel 0, HAS_ANIMATION clear -> render won't advance). */
static void ghost_anim_load(s16 animID, s16 animFrame, s32 clampToEnd) {
    struct Animation *targetAnim = (struct Animation *) sGhostAnimList.bufTarget;
    if (sGhostAnimList.dmaTable == NULL) return;   /* Mario's table not up yet */
    if (load_patchable_table(&sGhostAnimList, animID)) {
        targetAnim->values = (void *) VIRTUAL_TO_PHYSICAL((u8 *) targetAnim + (uintptr_t) targetAnim->values);
        targetAnim->index  = (void *) VIRTUAL_TO_PHYSICAL((u8 *) targetAnim + (uintptr_t) targetAnim->index);
    }
    /* Synthesized anims (the end star-dance) feed a free-running frame counter, so
       clamp it to the anim's last frame to HOLD the final pose. Recorded run frames
       are always already in range, so they pass clampToEnd=0 (untouched). */
    if (clampToEnd && targetAnim->loopEnd > 0 && animFrame > (s16) (targetAnim->loopEnd - 1)) {
        animFrame = (s16) (targetAnim->loopEnd - 1);
    }
    sGhostGfx.animInfo.animID    = animID;
    sGhostGfx.animInfo.curAnim   = targetAnim;
    sGhostGfx.animInfo.animFrame = animFrame;
    sGhostGfx.animInfo.animFrameAccelAssist = (s32) animFrame << 16;
    sGhostGfx.animInfo.animAccel = 0;
}

/* Update phase (from GHOST_RACING, after ghost_race_advance): copy the puppet's
   pose into the node and DMA its animation. No GFX here — render just reuses it. */
void ghost_render_pose(void) {
    const GhostXform *xf;
    s32 dframe;
    {
        extern s32 gGhostRaceRender;
        if (!ghost_race_active()) return;
        ghost_render_ensure_init();
        xf = ghost_race_xform();
        sGhostGfx.pos[0]   = xf->pos[0];
        sGhostGfx.pos[1]   = xf->pos[1];
        sGhostGfx.pos[2]   = xf->pos[2];
        sGhostGfx.angle[0] = 0;
        sGhostGfx.angle[1] = xf->faceYaw;
        sGhostGfx.angle[2] = 0;
        /* M4.9 CONSOLE billboard: position only — NO blue group0 copy, NO anim DMA
           (the quad has its own colour + no skeleton). Biggest saving + frees the 16 KB
           anim DMA each frame. */
        if (GHOST_RENDER_IS_BILLBOARD(gGhostRaceRender)) return;
    }
    ghost_tint_ensure();   /* build the dark-blue group0 copy once (lazy) */
    /* Once the ghost finishes a star run, the recording has no dance frames (it
       stops at the grab), so play MARIO_ANIM_STAR_DANCE off the synth counter at
       the held grab position; otherwise replay the recorded run anim 1:1. */
    dframe = ghost_race_dance_frame();
    if (dframe >= 0) {
        ghost_anim_load(MARIO_ANIM_STAR_DANCE, (s16) dframe, 1);
        if (sGhostGfx.animInfo.curAnim != NULL) {
            sDanceLen = sGhostGfx.animInfo.curAnim->loopEnd;   /* learn the dance length */
        }
    } else {
        ghost_anim_load(xf->animID, xf->animFrame, 0);
    }
}

/* Return Mario's geo MINUS its leading GEO_SHADOW node, so the ghost casts no
   shadow: mario_geo is [SHADOW -> scale -> body], so descend to
   the SHADOW node and hand back its child subtree (scale+body). geo_process_object
   only transiently borrows this node's `parent`, and the body has no siblings, so
   re-pointing here can't disturb the real Mario's own (shadowed) render. */
static struct GraphNode *ghost_geo_skip_shadow(struct GraphNode *geo) {
    struct GraphNode *n = geo;
    s32 guard = 0;
    while (n != NULL && guard++ < 8) {
        if (n->type == GRAPH_NODE_TYPE_SHADOW) {
            return (n->children != NULL) ? n->children : geo;
        }
        n = n->children;   /* the shadow is the outermost node of mario_geo */
    }
    return geo;   /* fallback: not found -> render with the shadow */
}

/* Render phase (from practice_render_game, BEFORE geo_process_root): if the ghost
   should be visible THIS frame (race live + same level/area as you = area-gate),
   point it at Mario's geo + area and splice it into the object list. Returns 1 if
   it linked the node (caller must then call ghost_render_detach after the root). */
s32 ghost_render_attach(void) {
    if (!gGhostsEnabled || !sInited) return 0;
    /* Draw the puppet ONLY during a live race — never during a REPLAY (which tints
       the REAL Mario) or once the race is torn down. Gating on the actual state
       machine (not just sPup.active) means starting a replay after a race instantly
       stops the puppet, so the old race Mario can't linger into the replay. */
    if (ghost_get_mode() != GHOST_RACING || !ghost_race_active()) return 0;
    /* Despawn once the end star-dance has fully played out (its synth frame counter
       passed the anim's length): the ghost is done racing, so it just disappears. */
    if (ghost_race_dance_frame() >= 0 && sDanceLen > 0
        && ghost_race_dance_frame() >= sDanceLen) return 0;
    if (gMarioObject == NULL) return 0;
    /* Area-gate: only draw where the ghost actually is. The
       puppet's index keeps advancing off-area; it just isn't drawn there. */
    if (ghost_race_level() != gCurrLevelNum || ghost_race_area() != gCurrAreaIndex) return 0;
    sGhostGfx.areaIndex   = gMarioObject->header.gfx.areaIndex;     /* == root's -> renders */
    sGhostGfx.activeAreaIndex = sGhostGfx.areaIndex;

    /* M4.9 CONSOLE: a flat, camera-facing BILLBOARD quad instead of Mario's geo —
       GRAPH_RENDER_BILLBOARD orients it to the camera; no Mario geo / no anim / no FX
       brackets (cheapest puppet). Attached on its own. */
    {
        extern s32 gGhostRaceRender;
        if (GHOST_RENDER_IS_BILLBOARD(gGhostRaceRender)) {
            sGhostGfx.sharedChild = &sGhostBillboard.fnNode.node;
            sGhostGfx.node.flags  = (s16) (GRAPH_RENDER_ACTIVE | GRAPH_RENDER_BILLBOARD);
            geo_add_child(&gObjParentGraphNode, &sGhostGfx.node);
            sConsoleAttached = 1;
            return 1;
        }
    }

    /* FULL: the real Mario geo + the blue vanish-dither look. */
    if (gMarioObject->header.gfx.sharedChild == NULL) return 0;
    if (sGhostGfx.animInfo.curAnim == NULL) return 0;   /* no pose loaded yet */
    sGhostGfx.node.flags  = GRAPH_RENDER_ACTIVE;        /* clear any BILLBOARD left from CONSOLE */
    sGhostGfx.sharedChild = ghost_geo_skip_shadow(gMarioObject->header.gfx.sharedChild); /* no shadow */
    /* EXTREME-OPT: FX brackets now in layer 1 (LAYER_OPAQUE) to match the opaque ghost
       (fx_in forces modelState 0). The segment-4 blue swap wraps the ghost's OPAQUE DLs
       in the cheap ZB pass — no transparent-bucket per-pixel blend. (Was layer 5
       LAYER_TRANSPARENT for the old vanish-dither look.) */
    {
        /* Bug#2: a non-zero FULL transparency moves the FX brackets (and the segment-4
           blue swap they wrap) to LAYER_TRANSPARENT (5) so the now-dithered ghost geo is
           covered + blended; transp 0 keeps the cheap LAYER_OPAQUE (1) fast path. Must
           track gGhostFullTransp exactly like ghost_fx_in's modelState (opaque<->dither). */
        extern s32 gGhostFullTransp;
        s16 lyr = (gGhostFullTransp == 0) ? 1 : 5;
        sGhostFxIn.fnNode.node.flags  = (s16) ((lyr << 8) | GRAPH_RENDER_ACTIVE);
        sGhostFxOut.fnNode.node.flags = (s16) ((lyr << 8) | GRAPH_RENDER_ACTIVE);
    }
    /* Order matters: swap-in -> ghost -> swap-out, appended consecutively so they
       traverse in that order (nothing else is added between them this frame). */
    geo_add_child(&gObjParentGraphNode, &sGhostFxIn.fnNode.node);
    geo_add_child(&gObjParentGraphNode, &sGhostGfx.node);
    geo_add_child(&gObjParentGraphNode, &sGhostFxOut.fnNode.node);
    sConsoleAttached = 0;
    return 1;
}

/* Camera-relative position of the ghost (set by geo_process_object each render) —
   a STABLE pointer the audio engine can hold for spatial panning of the synthesized
   race ghost sounds (one frame stale is fine). */
f32 *ghost_render_sound_pos(void) {
    return sGhostGfx.cameraToObject;
}

void ghost_render_detach(void) {
    if (sConsoleAttached) {
        geo_remove_child(&sGhostGfx.node);   /* CONSOLE billboard: only the object node was added */
        return;
    }
    geo_remove_child(&sGhostFxOut.fnNode.node);
    geo_remove_child(&sGhostGfx.node);
    geo_remove_child(&sGhostFxIn.fnNode.node);
}

#endif /* PRACTICE_ENABLE_GHOSTS */
#endif /* PRACTICE_ROM */
