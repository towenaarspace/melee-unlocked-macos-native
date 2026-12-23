/*
 * Melee Unlocked Source Port integration for Stage Builder stages.
 *
 * Drop this directory into:
 *   sourceport/game/mexstages/stagebuilder/
 * and register `mu_gr_stagebuilder` in Melee Unlocked's mexstages registry.
 *
 * This file delegates map gobj setup, moving/spinning animations, and background
 * cycling to Battlefield's standard callbacks, then attaches a per-frame proc that
 * drives `gr_stagebuilder.c` from the baked `sb_behaviours` (SBB2) root symbol.
 */

#ifdef MU_NATIVE

#include "../common/mu_gr_common.h"
#include "gr_stagebuilder.h"
#include "sb_editor.h"
#include "sb_live_pool.h"

#include <melee/cm/camera.h>
#include <melee/cm/types.h>
#include <melee/ft/fighter.h>
#include <melee/ft/ft_081B.h>
#include <melee/ft/ftdevice.h>
#include <melee/ft/ftlib.h>
#include <melee/ft/ftparts.h>
#include <melee/ft/kinds/ftCommon/ftCo_Bury.h>
#include <melee/ft/kinds/ftCommon/ftCo_Fall.h>
#include <melee/gr/ground.h>
#include <melee/gr/grdatfiles.h>
#include <melee/gr/grlib.h>
#include <melee/gr/inlines.h>
#include <melee/gr/types.h>
#include <melee/if/ifall.h>
#include <melee/it/inlines.h>
#include <melee/it/it_26B1.h>
#include <melee/it/itdrop.h>
#include <melee/it/item.h>
#include <melee/it/kinds/itflipper.h>
#include <melee/it/types.h>
#include <melee/lb/lb_00B0.h>
#include <melee/lb/lbaudio_ax.h>
#include <melee/lb/lbcollision.h>
#include <melee/lb/lbarchive.h>
#include <mu_disc.h>
#include <melee/lb/lbspdisplay.h>
#include <melee/gm/gm_1601.h>
#include <melee/sc/types.h>
#include <sysdolphin/baselib/aobj.h>
#include <melee/ef/efsync.h>
#include <melee/mp/mplib.h>
#include <melee/mp/types.h>
#include <sysdolphin/baselib/controller.h>
#include <sysdolphin/baselib/gobj.h>
#include <sysdolphin/baselib/gobjproc.h>
#include <sysdolphin/baselib/gobjuserdata.h>
#include <sysdolphin/baselib/jobj.h>
#include <sysdolphin/baselib/memory.h>
#include <sysdolphin/baselib/sislib.h>
#include <sysdolphin/baselib/dobj.h>
#include <sysdolphin/baselib/mobj.h>
#include <sysdolphin/baselib/tobj.h>
#include <dolphin/gx.h>
#include <stdarg.h>
#include <printf.h>

/* The decomp's MSL declares vsnprintf but no snprintf (same shim as sb_editor.c). */
static int sb_gr_snprintf(char* s, size_t n, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(s, n, fmt, ap);
    va_end(ap);
    return r;
}
#define snprintf sb_gr_snprintf

#define SB_HUD_MAX_LINES 6
#define SB_POOL_MAX_SLOTS 128 /* sanity bound for the slot counts read from the info joint */
#define SB_TEXTURES 16
#define SB_POOL_MAX_OUTLINES 16
#define SB_TEX_REPEAT 32.0f   /* world units per texture repeat, as the baker's default uvscale */

/* HUD layout in SisLib text units (scaled by font_size), with the game's own letter spacing. */
#define SB_HUD_COL_W 600.0f    /* a column: 26 characters at their widest use */
#define SB_HUD_LETTER_W 20.0f  /* an average letter, to centre one on a button or a key */
#define SB_HUD_INDENT 40.0f    /* a row without a button starts where the others' words do; a ">" goes before it */
#define SB_HUD_LINE_H 42.0f
#define SB_HUD_FONT 0.031f
#define SB_HUD_KB_TEXT0 (2 + 2 * SB_HUD_ROWS * SB_HUD_COLS + 3 * SB_HUD_ROWS * SB_HUD_COLS)
#define SB_HUD_TEXTS (SB_HUD_KB_TEXT0 + SB_KB_MAX) /* then a sub-text per keyboard key */

/* Editor camera: framing half-size around the cursor at zoom 1 (C-Stick scales it). */
#define SB_CAM_EXT_H 45.0f
#define SB_CAM_EXT_UP 30.0f
#define SB_CAM_EXT_DOWN 25.0f

/* The last hitter's stock icon on a pendulum or orb: off. The HUD's small picture is blurry this large and the shape's
 * colour already says whose it is. */
#define SB_PEND_SHOW_ICON 0
#define SB_PEND_ICONS 4           /* pendulums that show their owner's stock icon */
#define SB_PEND_ICON_SCALE 5.0f   /* HUD units to stage units (Pendulum Pit) */
#define SB_PEND_ICON_FRONT 1.5f   /* in front of the shape's face */
#define SB_PEND_NEUTRAL 235u      /* a character with no colour in the table */

typedef struct SbRuntimeCtx {
    HSD_GObj*    mover_gobj;   /* map gobj 6 (BF) / 3 (FD): movers, crumble/breakable joints, object anchors, live pool */
    uint16_t     live_pool_base;   /* first box slot joint */
    uint16_t     box_slots;
    uint16_t     tri_pool_base;    /* first triangle slot joint */
    uint16_t     tri_slots;
    uint16_t     cursor_jobj_idx;
    bool         pool_synced;
    uint32_t     play_frame;       /* playtest frames since leaving edit mode, for move/spin */
    HSD_JObj*    box_j[SB_POOL_MAX_SLOTS];
    HSD_JObj*    tri_j[SB_POOL_MAX_SLOTS];
    uint16_t     pool_group_base;  /* collision group of box slot 0 (SB_NO_INDEX: older bake, no effects) */
    uint16_t     slot_owner[SB_POOL_MAX_SLOTS]; /* shape index of each box slot (SB_POOL_NO_OWNER: none) */
    uint16_t     outline_owner[SB_POOL_MAX_OUTLINES]; /* shape index of each outline loop */
    uint8_t      slot_solidity[SB_POOL_MAX_SLOTS];       /* SbSolidity of each box slot's lines (one-way or not) */
    uint8_t      outline_solidity[SB_POOL_MAX_OUTLINES]; /* and of each outline loop's */
    SbPoolLive   live;             /* crumbled / broken shapes and crumble offsets in playtest */
    HSD_ImageDesc* palette[SB_TEXTURES]; /* the bank textures, from the palette joint (NULL: older bake) */
    CmSubject*   cam_subject;
    CmSubject*   stage_cam[SB_MAX_CAMERAS]; /* camera subjects the stage moves (a pendulum's ball), made on first use */
    bool         cam_saved;
    StageCameraInfo saved_cam;
    uint8_t      saved_subject_state[SB_MAX_FIGHTERS];
    SbHud        hud;              /* what the text box shows: the editor HUD, or the stage name alone */
    bool         hud_box;          /* draw the dark box and button shapes (editor HUD only) */
    HSD_Text*    title_text;
    int          text_canvas;
    char         last_text[640];
    bool         has_saved_pos[SB_MAX_FIGHTERS];
    Vec3         saved_pos[SB_MAX_FIGHTERS];
    SbStageState state;
    uint32_t     export_msg_age;   /* frames the export message has shown (0: none) */
    char         export_msg[48];   /* replaces the HUD title while it shows */
    char         import_paths[SB_IMPORT_MAX][96]; /* the Load stage page's files, as import_names lists them */
    uint32_t     save_tick;        /* frames since the in-game layer was last checked for changes, while editing */
    uint32_t     saved_hash;       /* sb_doc_hash of the layer as last written to SB_INGAME_STAGE */
    uint8_t      run_host;         /* the host this match runs on (SbHost) */
    uint8_t      sync_mover;       /* re-sync the mover gobj's collision links each frame (its host's code does not) */
    bool         host_note;        /* the "host changes next session" message has shown for this change */
    bool         play;             /* a custom stage picked on stage select (sb_play_begin): no editing, VS rules */
    HSD_DObj*    baked_dobj[SB_ED_MAX_SHAPES]; /* static shape k's DObj on map gobj 0's layout joint */
    uint64_t     baked_hidden;     /* bit b: baked shape b is hidden (edited or deleted in the editor) */
    /* Pendulum owners' stock icons (Pendulum Pit's physics.c): the HUD's stock icon model, made when a pendulum first
     * gets an owner, a child of the mover gobj's joint after all of its joints, so no joint index moves. */
    HSD_JObj*    icon[SB_PEND_ICONS];
    HSD_JObj*    icon_leaf[SB_PEND_ICONS];  /* its textured joint */
    DynamicModelDesc* icon_desc[SB_PEND_ICONS];
    uint16_t     icon_shape[SB_PEND_ICONS]; /* the pendulum shape it sits on (SB_POOL_NO_OWNER: free) */
    GXColor      slot_ambient, slot_diffuse; /* the pool slots' own material colours, to undo a tint */
    bool         slot_colors;
    SbEditor     editor;       /* in-game controller stage editor (L+R+D-Pad Up to toggle) */
} SbRuntimeCtx;

/* What this module does, as plain text in the game library, so a library can be told apart from one built
 * before these features (look for SB_NATIVE_FEATURES in it). */
__attribute__((used)) const char sb_native_features[] = "SB_NATIVE_FEATURES:livesave,ledges,export,oneway,editbaked,topbottom";

static int s_session; /* a Stage Builder session is on (sb_session_begin, below) */
/* A custom stage picked on stage select (the fork's Custom stage tile): the .sbstage to play, "" for none. The match
 * keeps its own VS rules; the editor stays shut and nothing is saved. */
static char s_play_path[160];

void sb_play_begin(const char* path) { snprintf(s_play_path, sizeof(s_play_path), "%s", path ? path : ""); }
void sb_play_end(void) { s_play_path[0] = '\0'; }
int sb_play_active(void) { return s_play_path[0] != '\0'; }

/* FNV-1a over the stage the in-game editor holds: the layer is written again only when this changes. */
static uint32_t sb_doc_hash(const SbEdDoc* d) {
    const uint8_t* p = (const uint8_t*)d;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < sizeof(*d); i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

#define SB_LIVE_SAVE_FRAMES 20u /* a third of a second */

/* Writes the in-game layer if it changed since it was last written. */
static void sb_save_layer(SbRuntimeCtx* rc) {
    if (rc->play) return; /* a played custom stage is not the player's own editor stage */
    uint32_t h = sb_doc_hash(&rc->editor.doc);
    if (h == rc->saved_hash) return;
    if (sb_editor_save_json(&rc->editor, SB_INGAME_STAGE) == 0) rc->saved_hash = h;
}

static HSD_JObj* sb_get_joint(HSD_GObj* gobj, uint16_t idx) {
    if (!gobj || idx == SB_NO_INDEX) return NULL;
    HSD_JObj* root = GET_JOBJ(gobj);
    if (!root) return NULL;
    /* DFS walk matching HSDRaw TreeList order (0 = root). */
    HSD_JObj* stack[128];
    int sp = 0;
    stack[sp++] = root;
    uint16_t cur_idx = 0;
    while (sp > 0) {
        HSD_JObj* j = stack[--sp];
        if (cur_idx == idx) return j;
        cur_idx++;
        if (j->next && sp < 128) stack[sp++] = j->next;
        if (j->child && sp < 128) stack[sp++] = j->child;
    }
    return NULL;
}

/* Shapes placed in the editor have no joint or collision group of their own: their behaviours carry
 * SB_ED_SHAPE_KEY(shape) instead, and hiding or moving one hides or moves the shape's pool slots. */
static void live_shape_hidden(SbRuntimeCtx* rc, uint16_t key, bool hidden) {
    uint16_t i = (uint16_t)(key & 0x7FFFu);
    if (hidden) rc->live.hidden |= (uint64_t)1u << i;
    else rc->live.hidden &= ~((uint64_t)1u << i);
}

static void host_set_group_enabled(void* ctx, uint16_t group_idx, bool enabled) {
    if (SB_ED_IS_SHAPE_KEY(group_idx)) {
        live_shape_hidden((SbRuntimeCtx*)ctx, group_idx, !enabled);
        return;
    }
    if (group_idx == SB_NO_INDEX || group_idx >= 256) return;
    CollJoint* joints = mpGetGroundCollJoint();
    if (!joints || !joints[group_idx].inner) return;
    if (enabled) mpJointUnhide(group_idx);
    else mpJointHide(group_idx);
}

static void host_set_joint_hidden(void* ctx, uint16_t jobj_idx, bool hidden) {
    SbRuntimeCtx* rc = (SbRuntimeCtx*)ctx;
    if (SB_ED_IS_SHAPE_KEY(jobj_idx)) {
        live_shape_hidden(rc, jobj_idx, hidden);
        return;
    }
    HSD_JObj* j = sb_get_joint(rc->mover_gobj, jobj_idx);
    if (!j) return;
    if (hidden) HSD_JObjSetFlagsAll(j, JOBJ_HIDDEN);
    else HSD_JObjClearFlagsAll(j, JOBJ_HIDDEN);
}

/* Sets one of a joint's SRT values only when it changes. Joints the editor places by code are written every frame;
 * marking an unmoved joint dirty makes it look animated to Melee Unlocked's sub-frame animation, which then predicts
 * it between ticks and the whole stage flickers while the camera moves (Bob's test, Sub-frame animation on). */
static void sb_jset(HSD_JObj* j, float* field, float v) {
    if (*field == v) return;
    *field = v;
    if (!(j->flags & JOBJ_MTX_INDEP_SRT)) HSD_JObjSetMtxDirty(j);
}

static void host_set_joint_offset(void* ctx, uint16_t jobj_idx, float dx, float dy) {
    SbRuntimeCtx* rc = (SbRuntimeCtx*)ctx;
    if (SB_ED_IS_SHAPE_KEY(jobj_idx)) {
        uint16_t i = (uint16_t)(jobj_idx & 0x7FFFu);
        if (i >= SB_ED_MAX_SHAPES) return;
        rc->live.offset[i][0] = dx;
        rc->live.offset[i][1] = dy;
        return;
    }
    HSD_JObj* j = sb_get_joint(rc->mover_gobj, jobj_idx);
    if (!j) return;
    /* Base pivot is stored in the corresponding behaviour entry. */
    for (uint16_t i = 0; i < rc->state.behav_count; i++) {
        if (rc->state.behaviours[i].desc.jobj_idx == jobj_idx) {
            sb_jset(j, &j->translate.x, rc->state.behaviours[i].desc.x + dx);
            sb_jset(j, &j->translate.y, rc->state.behaviours[i].desc.y + dy);
            return;
        }
    }
}

static void host_apply_bounce(void* ctx, void* fighter_gobj, float vel_y) {
    (void)ctx;
    HSD_GObj* fg = (HSD_GObj*)fighter_gobj;
    if (!fg) return;
    Fighter* fp = GET_FIGHTER(fg);
    ftCo_Fall_Enter(fg); /* Fall enter */
    fp->self_vel.y = vel_y;
}

static void host_apply_conveyor(void* ctx, void* fighter_gobj, float dx, float dy) {
    (void)ctx;
    HSD_GObj* fg = (HSD_GObj*)fighter_gobj;
    if (!fg) return;
    Fighter* fp = GET_FIGHTER(fg);
    fp->cur_pos.x += dx;
    fp->cur_pos.y += dy;
}

/* Pendulum: a shape placed in the editor turns in the live pool (SbPoolLive.angle). A baked pendulum is never
 * drawn as baked (sb_editor_shape_pristine), so only shape keys come here. */
static void host_set_joint_rotation(void* ctx, uint16_t jobj_idx, float px, float py, float theta) {
    SbRuntimeCtx* rc = (SbRuntimeCtx*)ctx;
    if (!SB_ED_IS_SHAPE_KEY(jobj_idx)) return;
    uint16_t i = (uint16_t)(jobj_idx & 0x7FFFu);
    if (i >= SB_ED_MAX_SHAPES) return;
    rc->live.angle[i] = theta;
    for (int k = 0; k < SB_PEND_ICONS; k++) {
        if (rc->icon_shape[k] != i || !rc->icon[k] || i >= rc->editor.doc.shape_count) continue;
        /* on the shape's centre, which hangs below the pivot (px, py) */
        const SbEdShape* sh = &rc->editor.doc.shapes[i];
        float L = py - sh->y, depth = sh->depth > 0.0f ? sh->depth : SB_ED_DEFAULT_DEPTH;
        HSD_JObj* j = rc->icon[k];
        j->translate.x = px + L * sinf(theta);
        j->translate.y = py - L * cosf(theta);
        j->translate.z = sh->z + depth * 0.5f + SB_PEND_ICON_FRONT;
        HSD_JObjSetMtxDirtySub(j);
    }
}

/* A fighter's hitbox hit a stage object: hitlag as for a hit on an item (the game's own end-of-frame path) and the
 * hitbox's own hit sound (Pendulum Pit's physics.c). */
static void host_attacker_hit(void* ctx, void* fighter_gobj, uint8_t hitbox, int32_t lag_damage) {
    (void)ctx;
    HSD_GObj* fg = (HSD_GObj*)fighter_gobj;
    if (!fg) return;
    Fighter* fp = GET_FIGHTER(fg);
    if (!fp) return;
    if (lag_damage > fp->dmg.x1924) {
        fp->dmg.x1924 = lag_damage;
        fp->dmg.x1928 = 0.0f;
    }
    if (hitbox < SB_MAX_HITBOXES) lbColl_80005BB0(&fp->x914[hitbox], -1);
}

/* A stage object hit a raised shield: the game's "shield hit by a non-fighter" path, as for items (ftcoll.c):
 * shield damage, shieldstun and pushback away from the object, a spark and a hit sound by strength. */
static void host_shield_hit(void* ctx, void* fighter_gobj, int32_t damage, float push_dir, float x, float y) {
    (void)ctx;
    HSD_GObj* fg = (HSD_GObj*)fighter_gobj;
    if (!fg) return;
    Fighter* fp = GET_FIGHTER(fg);
    if (!fp) return;
    fp->x19A0_shieldDamageTaken += damage;
    fp->x19BC_shieldDamageTaken3 = 6; /* not a player */
    if (damage > fp->x19A4) {
        fp->x19A4 = damage;
        fp->specialn_facing_dir = push_dir;
        fp->x19B0 = 0;
    }
    Vec3 pos = { x, y, 0.0f };
    efSync_Spawn(0x41C, NULL, &pos);
    lbAudioAx_800237A8(damage >= 16 ? 0x59 : damage >= 10 ? 0x5A : 0x5B, 127, 64);
}

static void* host_spawn_flipper(void* ctx, uint16_t jobj_idx, float x, float y) {
    SbRuntimeCtx* rc = (SbRuntimeCtx*)ctx;
    HSD_JObj* j = sb_get_joint(rc->mover_gobj, jobj_idx);
    if (j) return itFlipper_Spawn(j); /* baked flipper: follows its anchor joint */
    /* Placed in the in-game editor (no anchor joint): a stage-fixed flipper at (x, y), as itFlipper_Spawn
     * does without the anchor (the anchor is only read when it is set). */
    SpawnItem sp;
    memset(&sp, 0, sizeof(sp));
    sp.kind = It_Kind_Flipper;
    sp.pos.x = x;
    sp.pos.y = y;
    sp.prev_pos = sp.pos;
    sp.facing_dir = 1.0f;
    sp.x48_ground_or_air = GA_Air;
    HSD_GObj* g = Item_80268B18(&sp);
    if (g) {
        Item* ip = GET_ITEM(g);
        ip->xDD4_itemVar.flipper.xDE8_isStageFixed = 1;
        ip->xDD4_itemVar.flipper.xDEC_stageAnchor = NULL;
        itFlipper_Settle(g);
    }
    return g;
}

/* Removes the flippers and items the stage spawned, before the editor's rebuilt table replaces them (otherwise
 * every playtest would add another copy). Items a fighter holds are left alone. */
static void sb_remove_live_objects(SbRuntimeCtx* rc) {
    for (uint16_t j = 0; j < rc->state.obj_count; j++) {
        SbObjectState* os = &rc->state.objects[j];
        if (!os->live_gobj) continue;
        for (HSD_GObj* g = HSD_GObjPLinkHead[HSD_GOBJ_PLINK_ITEM]; g != NULL; g = g->next) {
            if (g == (HSD_GObj*)os->live_gobj) {
                if (GET_ITEM(g)->owner == NULL) Item_8026A8EC(g);
                break;
            }
        }
        os->live_gobj = NULL;
    }
}

static void* host_spawn_item(void* ctx, uint8_t item_kind, float x, float y) {
    (void)ctx;
    SpawnItem sp;
    memset(&sp, 0, sizeof(sp));
    sp.kind = (ItemKind)item_kind;
    sp.pos.x = x;
    sp.pos.y = y;
    sp.prev_pos.x = x;
    sp.prev_pos.y = y;
    sp.facing_dir = 1.0f;
    sp.x48_ground_or_air = GA_Air;
    return Item_80268B18(&sp);
}

/* Crater Field's buried items: the item-drop spawner (enemies too), popping up at vy. */
static void* host_spawn_drop(void* ctx, uint8_t item_kind, float x, float y, float vy) {
    (void)ctx;
    Vec3 pos = { x, y, 0.0f };
    Item_GObj* g = it_8026F5C8(NULL, (ItemKind)item_kind, &pos);
    if (g != NULL) {
        Item* ip = GET_ITEM((HSD_GObj*)g);
        if (ip != NULL) {
            ip->x40_vel.x = 0.0f;
            ip->x40_vel.y = vy;
        }
    }
    return g;
}

static void host_query_item(void* ctx, void* item_gobj, SbItemStatus* out) {
    (void)ctx;
    out->alive = false;
    out->held = false;
    out->x = 0.0f;
    out->y = 0.0f;
    /* Verify item_gobj is still in the item GObj list before dereferencing. */
    for (HSD_GObj* g = HSD_GObjPLinkHead[HSD_GOBJ_PLINK_ITEM]; g != NULL; g = g->next) {
        if (g == (HSD_GObj*)item_gobj) {
            Item* ip = GET_ITEM(g);
            out->alive = true;
            out->held = ip->owner != NULL;
            out->x = ip->pos.x;
            out->y = ip->pos.y;
            break;
        }
    }
}

/* ---- Text box: the stage name card, and the editor HUD with a dark box and the controller's button shapes ----
 * One SisLib text holds every line as sub-texts: [title shadow][title], then per entry [label shadow][label],
 * then three glyph letters per entry. Sub-text positions are text units from the box's corner (y down); on
 * screen a unit is SB_HUD_FONT, and the text's render callback draws the box and shapes before the glyphs. */

static SbRuntimeCtx* s_hud_rc = NULL;

typedef struct SbGlyphStyle {
    uint8_t r, g, b;        /* shape colour */
    uint8_t lr, lg, lb;     /* letter colour */
    float   w, h;           /* shape size in text units */
    uint8_t shape;          /* 0 circle/oval, 1 oval turned 45 deg, 2 D-Pad, 3 stick */
    float   tilt;           /* radians for shape 1 */
} SbGlyphStyle;

static const SbGlyphStyle k_glyph_styles[SB_GLYPH_COUNT] = {
    [SB_GLYPH_A]          = { 30, 185, 120, 255, 255, 255, 34, 34, 0, 0.0f },
    [SB_GLYPH_B]          = { 215, 45, 45, 255, 255, 255, 30, 30, 0, 0.0f },
    [SB_GLYPH_X]          = { 190, 190, 196, 30, 30, 30, 22, 38, 1, -0.785f },
    [SB_GLYPH_Y]          = { 190, 190, 196, 30, 30, 30, 22, 38, 1, 0.785f },
    [SB_GLYPH_Z]          = { 120, 70, 205, 255, 255, 255, 52, 26, 0, 0.0f },
    [SB_GLYPH_L]          = { 150, 150, 158, 255, 255, 255, 48, 26, 0, 0.0f },
    [SB_GLYPH_R]          = { 150, 150, 158, 255, 255, 255, 48, 26, 0, 0.0f },
    [SB_GLYPH_START]      = { 170, 170, 176, 30, 30, 30, 28, 24, 0, 0.0f },
    [SB_GLYPH_STICK]      = { 170, 170, 176, 0, 0, 0, 34, 34, 3, 0.0f },
    [SB_GLYPH_CSTICK]     = { 240, 200, 30, 40, 30, 0, 30, 30, 0, 0.0f },
    [SB_GLYPH_DUP]        = { 150, 150, 158, 0, 0, 0, 34, 34, 2, 0.0f },
    [SB_GLYPH_DDOWN]      = { 150, 150, 158, 0, 0, 0, 34, 34, 2, 0.0f },
    [SB_GLYPH_DLEFT]      = { 150, 150, 158, 0, 0, 0, 34, 34, 2, 0.0f },
    [SB_GLYPH_DRIGHT]     = { 150, 150, 158, 0, 0, 0, 34, 34, 2, 0.0f },
    [SB_GLYPH_DUPDOWN]    = { 150, 150, 158, 0, 0, 0, 34, 34, 2, 0.0f },
    [SB_GLYPH_DLEFTRIGHT] = { 150, 150, 158, 0, 0, 0, 34, 34, 2, 0.0f },
};

/* The name page's keyboard, under the box: SB_KB_COLS cells across, centred, letters drawn at SB_KB_SCALE. */
#define SB_KB_CELL_W 52.0f
#define SB_KB_CELL_H 46.0f
#define SB_KB_SCALE  0.8f
#define SB_KB_GAP    26.0f   /* between the box and the keyboard */

/* HUD rows in use: the box ends under the last. */
static int sb_hud_rows_used(const SbHud* h) {
    int rows = 0;
    for (int r = 0; r < SB_HUD_ROWS; r++) {
        for (int c = 0; c < SB_HUD_COLS; c++) {
            if (h->entries[r][c].label[0] || h->entries[r][c].glyphs[0]) rows = r + 1;
        }
    }
    return rows;
}

static float sb_kb_x0(void) {
    return ((float)SB_HUD_COLS * SB_HUD_COL_W - (float)SB_KB_COLS * SB_KB_CELL_W) * 0.5f;
}

static float sb_kb_y0(const SbHud* h) {
    return (float)(sb_hud_rows_used(h) + 1) * SB_HUD_LINE_H + 4.0f + SB_KB_GAP;
}

#define SB_GLYPH_GAP 8.0f    /* between a glyph and the next one */
#define SB_LABEL_GAP 10.0f   /* between the last glyph and the label */

/* Lays out an entry: glyph centres (text units) and where the label starts. Returns the glyph count. */
static int sb_hud_entry_layout(const SbHudEntry* e, float x0, float y0, float cx[3], float* label_x) {
    float x = x0;
    int n = 0;
    for (; n < 3 && e->glyphs[n] != SB_GLYPH_NONE && e->glyphs[n] < SB_GLYPH_COUNT; n++) {
        float w = k_glyph_styles[e->glyphs[n]].w;
        if (n) x += SB_GLYPH_GAP + (e->combo ? 0.0f : 10.0f); /* room for the "or" slash */
        cx[n] = x + w * 0.5f;
        x += w;
    }
    (void)y0;
    *label_x = n ? x + SB_LABEL_GAP : x0;
    return n;
}

static void gx_color(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    GXColor c = { r, g, b, a };
    GXSetTevColor(GX_TEVREG0, c);
}

static void gx_vert(const HSD_Text* t, float ux, float uy) {
    GXPosition3f32(t->pos_x + ux * t->font_size.x, -(t->pos_y + uy * t->font_size.y), t->pos_z);
    GXTexCoord2f32(0.0f, 0.0f);
}

static void gx_rect(const HSD_Text* t, float x0, float y0, float x1, float y1) {
    GXBegin(GX_QUADS, GX_VTXFMT0, 4);
    gx_vert(t, x0, y0);
    gx_vert(t, x1, y0);
    gx_vert(t, x1, y1);
    gx_vert(t, x0, y1);
    GXEnd();
}

/* An ellipse (rx, ry) turned by tilt radians, as a triangle fan. */
static void gx_oval(const HSD_Text* t, float cx, float cy, float rx, float ry, float tilt) {
    enum { SEG = 20 };
    float ct = cosf(tilt), st = sinf(tilt);
    GXBegin(GX_TRIANGLEFAN, GX_VTXFMT0, SEG + 2);
    gx_vert(t, cx, cy);
    for (int i = 0; i <= SEG; i++) {
        float a = (float)i * 6.2831853f / (float)SEG;
        float ex = rx * cosf(a), ey = ry * sinf(a);
        gx_vert(t, cx + ex * ct - ey * st, cy + ex * st + ey * ct);
    }
    GXEnd();
}

static void gx_glyph(const HSD_Text* t, uint8_t glyph, float cx, float cy) {
    const SbGlyphStyle* gs = &k_glyph_styles[glyph];
    float rx = gs->w * 0.5f, ry = gs->h * 0.5f;
    if (gs->shape == 2) { /* D-Pad: a grey cross, the pressed arm(s) white */
        float a = rx, k = rx * 0.34f;
        gx_color(40, 40, 44, 255);
        gx_rect(t, cx - a - 2, cy - k - 2, cx + a + 2, cy + k + 2);
        gx_rect(t, cx - k - 2, cy - a - 2, cx + k + 2, cy + a + 2);
        gx_color(gs->r, gs->g, gs->b, 255);
        gx_rect(t, cx - a, cy - k, cx + a, cy + k);
        gx_rect(t, cx - k, cy - a, cx + k, cy + a);
        gx_color(255, 255, 255, 255);
        bool up = glyph == SB_GLYPH_DUP || glyph == SB_GLYPH_DUPDOWN;
        bool down = glyph == SB_GLYPH_DDOWN || glyph == SB_GLYPH_DUPDOWN;
        bool left = glyph == SB_GLYPH_DLEFT || glyph == SB_GLYPH_DLEFTRIGHT;
        bool right = glyph == SB_GLYPH_DRIGHT || glyph == SB_GLYPH_DLEFTRIGHT;
        if (up) gx_rect(t, cx - k, cy - a, cx + k, cy - k);
        if (down) gx_rect(t, cx - k, cy + k, cx + k, cy + a);
        if (left) gx_rect(t, cx - a, cy - k, cx - k, cy + k);
        if (right) gx_rect(t, cx + k, cy - k, cx + a, cy + k);
        return;
    }
    float tilt = gs->shape == 1 ? gs->tilt : 0.0f;
    gx_color(20, 20, 24, 255); /* outline */
    gx_oval(t, cx, cy, rx + 2.0f, ry + 2.0f, tilt);
    gx_color(gs->r, gs->g, gs->b, 255);
    gx_oval(t, cx, cy, rx, ry, tilt);
    if (gs->shape == 3) { /* control stick: the cap inside the gate */
        gx_color(110, 110, 116, 255);
        gx_oval(t, cx, cy, rx * 0.55f, ry * 0.55f, 0.0f);
    }
}

static void sb_hud_render(void* gobj) {
    (void)gobj;
    SbRuntimeCtx* rc = s_hud_rc;
    if (!rc || !rc->title_text || !rc->hud_box || rc->title_text->hidden) return;
    const HSD_Text* t = rc->title_text;
    GXSetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_C0);
    GXSetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_A0);
    GXSetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GXSetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    int rows = sb_hud_rows_used(&rc->hud);
    float box_w = (float)SB_HUD_COLS * SB_HUD_COL_W;
    gx_color(8, 10, 18, 190);
    gx_rect(t, -14.0f, -10.0f, box_w + 14.0f, (float)(rows + 1) * SB_HUD_LINE_H + 4.0f);
    gx_color(255, 210, 60, 255); /* a thin accent line under the title */
    gx_rect(t, -14.0f, SB_HUD_LINE_H - 7.0f, box_w + 14.0f, SB_HUD_LINE_H - 5.0f);
    for (int r = 0; r < SB_HUD_ROWS; r++) {
        for (int c = 0; c < SB_HUD_COLS; c++) {
            const SbHudEntry* e = &rc->hud.entries[r][c];
            float cx[3], lx;
            float x0 = (float)c * SB_HUD_COL_W, y0 = (float)(r + 1) * SB_HUD_LINE_H;
            int n = sb_hud_entry_layout(e, x0, y0, cx, &lx);
            float cy = y0 + 16.0f;
            for (int g = 0; g < n; g++) {
                if (g) { /* between glyphs: a small plus for "hold together", a slash for "either" */
                    float mx = (cx[g - 1] + k_glyph_styles[e->glyphs[g - 1]].w * 0.5f +
                                cx[g] - k_glyph_styles[e->glyphs[g]].w * 0.5f) * 0.5f;
                    gx_color(235, 235, 235, 255);
                    if (e->combo) {
                        gx_rect(t, mx - 4.0f, cy - 1.0f, mx + 4.0f, cy + 1.0f);
                        gx_rect(t, mx - 1.0f, cy - 4.0f, mx + 1.0f, cy + 4.0f);
                    } else {
                        GXBegin(GX_QUADS, GX_VTXFMT0, 4);
                        gx_vert(t, mx + 2.0f, cy - 8.0f);
                        gx_vert(t, mx + 4.0f, cy - 8.0f);
                        gx_vert(t, mx - 2.0f, cy + 8.0f);
                        gx_vert(t, mx - 4.0f, cy + 8.0f);
                        GXEnd();
                    }
                }
                gx_glyph(t, e->glyphs[g], cx[g], cy);
            }
        }
    }
    if (rc->hud.kb_count) { /* the name page's keyboard: a panel, the keys, the picked one in gold */
        float kx = sb_kb_x0(), ky = sb_kb_y0(&rc->hud);
        gx_color(8, 10, 18, 190);
        gx_rect(t, kx - 12.0f, ky - 10.0f, kx + (float)SB_KB_COLS * SB_KB_CELL_W + 12.0f,
                ky + (float)SB_KB_ROWS * SB_KB_CELL_H + 8.0f);
        for (uint8_t i = 0; i < rc->hud.kb_count && i < SB_KB_MAX; i++) {
            const SbHudKey* k = &rc->hud.kb[i];
            float x0 = kx + (float)k->col * SB_KB_CELL_W, y0 = ky + (float)k->row * SB_KB_CELL_H;
            if (i == rc->hud.kb_sel) gx_color(255, 210, 60, 255);
            else gx_color(48, 52, 70, 255);
            gx_rect(t, x0 + 3.0f, y0 + 3.0f, x0 + (float)k->width * SB_KB_CELL_W - 3.0f, y0 + SB_KB_CELL_H - 3.0f);
        }
    }
}

/* Only what the game's text encoder reads safely (sb_sis_text: '&', '!' and '_' on the name keyboard crashed it). */
static void sb_text_clean(char* out, size_t cap, const char* in) { sb_sis_text(out, (uint32_t)cap, in); }

static bool sb_text_ensure(SbRuntimeCtx* rc) {
    if (rc->title_text) return true;
    HSD_GObj* hud_cam = ifAll_GetHUDGObj();
    if (!hud_cam) return false;
    if (rc->text_canvas < 0) rc->text_canvas = HSD_SisLib_803A611C(0, hud_cam, 14, 15, 0, 11, 0, 19);
    if (rc->text_canvas < 0) return false;
    rc->title_text = HSD_SisLib_803A6754(0, rc->text_canvas);
    if (!rc->title_text) return false;
    HSD_Text* t = rc->title_text;
    t->default_alignment = 0;
    t->default_kerning = 1;
    t->font_size.x = SB_HUD_FONT;
    t->font_size.y = SB_HUD_FONT;
    t->pos_x = -26.5f;
    t->pos_y = -21.0f;
    t->pos_z = 0.0f;
    t->bg_color.a = 0; /* the render callback draws the box, under the button shapes */
    s_hud_rc = rc;
    t->render_callback = sb_hud_render;
    for (int i = 0; i < SB_HUD_TEXTS; i++) HSD_SisLib_803A6B98(t, 0.0f, 0.0f, "%s", "");
    /* The menu's whole buffer at once (1.0.78 crash, "Memory Empty" at sislib.c:86 in sb_text_set after ~5000 frames
     * of editing in a match): each sub-text that outgrew the buffer took a new, larger block and freed the old one,
     * which this allocator never hands out again for a larger size, until the match's 18 KB text heap ran out. The
     * buffer only shrinks its contents in place, so after this it never grows. (From Melee Unlocked's copy.) */
    {
        SisBuffer* a = t->alloc_data;
        const u32 want = 0x1400;   /* every sub-text full: about 3 KB with the rewrite's own margin */
        if (a != NULL && a->data != NULL && a->size < want) {
            const u32 used = (u32)(a->end - a->data) + 1u;
            u8* nb = HSD_SisLib_Alloc((s32)want);
            memcpy(nb, a->data, used);
            HSD_SisLib_Free(a->data);
            a->end = nb + (used - 1u);
            a->data = nb;
            a->size = want;
            t->sis_buffer = nb;
        }
    }
    rc->last_text[0] = '\0';
    return true;
}

static void sb_text_set(SbRuntimeCtx* rc, int idx, float x, float y, const char* str, GXColor* col) {
    char clean[64];
    sb_text_clean(clean, sizeof(clean), str);
    HSD_SisLib_803A746C(rc->title_text, idx, x, y);
    HSD_SisLib_803A70A0(rc->title_text, idx, "%s", clean);
    HSD_SisLib_803A74F0(rc->title_text, idx, col);
}

/* Shows rc->hud. Only rewrites the sub-texts when the content changes. */
static void sb_text_show(SbRuntimeCtx* rc, uint8_t alpha) {
    if (!sb_text_ensure(rc)) return;
    char key[640];
    int kn = snprintf(key, sizeof(key), "%d|%s", rc->hud_box ? 1 : 0, rc->hud.title);
    for (int r = 0; r < SB_HUD_ROWS && kn > 0 && kn < (int)sizeof(key); r++) {
        for (int c = 0; c < SB_HUD_COLS && kn > 0 && kn < (int)sizeof(key); c++) {
            const SbHudEntry* e = &rc->hud.entries[r][c];
            kn += snprintf(key + kn, sizeof(key) - (size_t)kn, "|%u%u%u%u%s", e->glyphs[0], e->glyphs[1],
                           e->glyphs[2], e->combo, e->label);
        }
    }
    if (kn > 0 && kn < (int)sizeof(key)) /* the keyboard: which key is picked, and Caps (a letter key's case) */
        kn += snprintf(key + kn, sizeof(key) - (size_t)kn, "|k%u,%u,%s", rc->hud.kb_count, rc->hud.kb_sel,
                       rc->hud.kb_count > 11u ? rc->hud.kb[11].label : "");
    if (strcmp(rc->last_text, key) != 0) {
        GXColor shadow = { 0, 0, 0, 255 }, white = { 255, 255, 255, 255 }, gold = { 255, 220, 90, 255 };
        sb_text_set(rc, 0, 2.0f, 2.0f, rc->hud.title, &shadow);
        sb_text_set(rc, 1, 0.0f, 0.0f, rc->hud.title, rc->hud_box ? &gold : &white);
        for (int r = 0; r < SB_HUD_ROWS; r++) {
            for (int c = 0; c < SB_HUD_COLS; c++) {
                int e_i = r * SB_HUD_COLS + c;
                const SbHudEntry* e = &rc->hud.entries[r][c];
                float cx[3], lx;
                float x0 = (float)c * SB_HUD_COL_W, y0 = (float)(r + 1) * SB_HUD_LINE_H;
                int n = sb_hud_entry_layout(e, x0, y0, cx, &lx);
                const char* label = e->label;
                bool picked = n == 0 && label[0] == '>' && label[1] == ' ';
                if (picked || (n == 0 && label[0] == ' ' && label[1] == ' ')) {
                    label += 2;
                    lx += SB_HUD_INDENT;
                }
                sb_text_set(rc, 2 + 2 * e_i, lx + 2.0f, y0 + 2.0f, label, &shadow);
                sb_text_set(rc, 3 + 2 * e_i, lx, y0, label, picked ? &gold : &white);
                for (int g = 0; g < 3; g++) {
                    int idx = 2 + 2 * SB_HUD_ROWS * SB_HUD_COLS + 3 * e_i + g;
                    if (g < n) {
                        const SbGlyphStyle* gs = &k_glyph_styles[e->glyphs[g]];
                        GXColor lc = { gs->lr, gs->lg, gs->lb, 255 };
                        sb_text_set(rc, idx, cx[g] - SB_HUD_LETTER_W * 0.5f, y0, sb_glyph_letter(e->glyphs[g]), &lc);
                    } else {
                        sb_text_set(rc, idx, g == 0 && picked ? x0 : 0.0f, g == 0 && picked ? y0 : 0.0f,
                                    g == 0 && picked ? ">" : "", &gold);
                    }
                }
            }
        }
        GXColor dark = { 20, 20, 24, 255 };
        float kx = sb_kb_x0(), ky = sb_kb_y0(&rc->hud);
        for (uint8_t i = 0; i < SB_KB_MAX; i++) {
            int idx = SB_HUD_KB_TEXT0 + i;
            if (i < rc->hud.kb_count) {
                const SbHudKey* k = &rc->hud.kb[i];
                float w = (float)strlen(k->label) * SB_HUD_LETTER_W * SB_KB_SCALE;
                float x = kx + (float)k->col * SB_KB_CELL_W + ((float)k->width * SB_KB_CELL_W - w) * 0.5f;
                float y = ky + (float)k->row * SB_KB_CELL_H + SB_KB_CELL_H * 0.5f - 16.0f * SB_KB_SCALE;
                sb_text_set(rc, idx, x, y, k->label, i == rc->hud.kb_sel ? &dark : &white);
                HSD_SisLib_803A7548(rc->title_text, idx, SB_KB_SCALE, SB_KB_SCALE);
            } else {
                sb_text_set(rc, idx, 0.0f, 0.0f, "", &white);
            }
        }
        strncpy(rc->last_text, key, sizeof(rc->last_text) - 1);
        rc->last_text[sizeof(rc->last_text) - 1] = '\0';
    }
    (void)alpha; /* SisLib sub-text colours carry no alpha: the name card shows, then hides */
    rc->title_text->hidden = false;
}

static void sb_text_hide(SbRuntimeCtx* rc) {
    if (rc->title_text) rc->title_text->hidden = true;
}

static void host_update_title_card(void* ctx, const char* name, uint8_t alpha, bool visible) {
    SbRuntimeCtx* rc = (SbRuntimeCtx*)ctx;
    if (!visible) {
        sb_text_hide(rc);
        return;
    }
    memset(&rc->hud, 0, sizeof(rc->hud));
    strncpy(rc->hud.title, name, sizeof(rc->hud.title) - 1);
    rc->hud_box = false;
    sb_text_show(rc, alpha);
}

/* Costume colours by internal FighterKind, in each character's costume order (Pendulum Pit's table; Nana has
 * Popo's, so an Ice Climbers player shows one colour). 0, 0, 0: none, the neutral colour. */
static const uint8_t k_costume_rgb[27][6][3] = {
    /* 00 Mario   */ { { 225, 40, 40 }, { 240, 205, 40 }, { 55, 55, 65 }, { 55, 95, 230 }, { 60, 175, 70 }, { 0, 0, 0 } },
    /* 01 Fox     */ { { 200, 140, 70 }, { 240, 130, 40 }, { 55, 95, 230 }, { 60, 175, 70 }, { 0, 0, 0 }, { 0, 0, 0 } },
    /* 02 Falcon  */ { { 45, 75, 200 }, { 95, 95, 105 }, { 220, 45, 45 }, { 240, 240, 240 }, { 60, 175, 70 }, { 110, 175, 245 } },
    /* 03 DK      */ { { 140, 85, 45 }, { 55, 55, 65 }, { 220, 45, 45 }, { 55, 95, 230 }, { 60, 175, 70 }, { 0, 0, 0 } },
    /* 04 Kirby   */ { { 250, 150, 195 }, { 240, 205, 40 }, { 55, 95, 230 }, { 220, 45, 45 }, { 60, 175, 70 }, { 240, 240, 240 } },
    /* 05 Bowser  */ { { 70, 150, 60 }, { 220, 45, 45 }, { 55, 95, 230 }, { 55, 55, 65 }, { 0, 0, 0 }, { 0, 0, 0 } },
    /* 06 Link    */ { { 60, 165, 60 }, { 220, 45, 45 }, { 55, 95, 230 }, { 55, 55, 65 }, { 240, 240, 240 }, { 0, 0, 0 } },
    /* 07 Sheik   */ { { 60, 75, 170 }, { 220, 45, 45 }, { 110, 175, 245 }, { 60, 175, 70 }, { 240, 240, 240 }, { 0, 0, 0 } },
    /* 08 Ness    */ { { 220, 50, 50 }, { 240, 205, 40 }, { 55, 95, 230 }, { 60, 175, 70 }, { 0, 0, 0 }, { 0, 0, 0 } },
    /* 09 Peach   */ { { 245, 140, 190 }, { 240, 205, 40 }, { 240, 240, 240 }, { 55, 95, 230 }, { 60, 175, 70 }, { 0, 0, 0 } },
    /* 0A Popo    */ { { 70, 105, 235 }, { 60, 175, 70 }, { 240, 130, 40 }, { 220, 45, 45 }, { 0, 0, 0 }, { 0, 0, 0 } },
    /* 0B Nana    */ { { 70, 105, 235 }, { 60, 175, 70 }, { 240, 130, 40 }, { 220, 45, 45 }, { 0, 0, 0 }, { 0, 0, 0 } },
    /* 0C Pikachu */ { { 245, 215, 50 }, { 220, 45, 45 }, { 55, 95, 230 }, { 60, 175, 70 }, { 0, 0, 0 }, { 0, 0, 0 } },
    /* 0D Samus   */ { { 235, 125, 40 }, { 245, 135, 185 }, { 55, 55, 65 }, { 60, 175, 70 }, { 150, 105, 225 }, { 0, 0, 0 } },
    /* 0E Yoshi   */ { { 70, 190, 70 }, { 220, 45, 45 }, { 55, 95, 230 }, { 240, 205, 40 }, { 245, 135, 185 }, { 70, 200, 215 } },
    /* 0F Jiggly  */ { { 250, 175, 205 }, { 220, 45, 45 }, { 55, 95, 230 }, { 60, 175, 70 }, { 240, 205, 40 }, { 0, 0, 0 } },
    /* 10 Mewtwo  */ { { 195, 170, 225 }, { 220, 45, 45 }, { 55, 95, 230 }, { 60, 175, 70 }, { 0, 0, 0 }, { 0, 0, 0 } },
    /* 11 Luigi   */ { { 60, 170, 70 }, { 240, 240, 240 }, { 70, 200, 215 }, { 245, 135, 185 }, { 0, 0, 0 }, { 0, 0, 0 } },
    /* 12 Marth   */ { { 60, 90, 205 }, { 220, 45, 45 }, { 60, 175, 70 }, { 55, 55, 65 }, { 240, 240, 240 }, { 0, 0, 0 } },
    /* 13 Zelda   */ { { 215, 150, 205 }, { 220, 45, 45 }, { 55, 95, 230 }, { 60, 175, 70 }, { 240, 240, 240 }, { 0, 0, 0 } },
    /* 14 YLink   */ { { 60, 165, 60 }, { 220, 45, 45 }, { 55, 95, 230 }, { 240, 240, 240 }, { 55, 55, 65 }, { 0, 0, 0 } },
    /* 15 DrMario */ { { 240, 240, 240 }, { 220, 45, 45 }, { 55, 95, 230 }, { 60, 175, 70 }, { 55, 55, 65 }, { 0, 0, 0 } },
    /* 16 Falco   */ { { 65, 90, 205 }, { 220, 45, 45 }, { 110, 175, 245 }, { 60, 175, 70 }, { 0, 0, 0 }, { 0, 0, 0 } },
    /* 17 Pichu   */ { { 245, 215, 50 }, { 220, 45, 45 }, { 55, 95, 230 }, { 60, 175, 70 }, { 0, 0, 0 }, { 0, 0, 0 } },
    /* 18 G&W     */ { { 50, 50, 55 }, { 220, 45, 45 }, { 55, 95, 230 }, { 60, 175, 70 }, { 0, 0, 0 }, { 0, 0, 0 } },
    /* 19 Ganon   */ { { 120, 85, 60 }, { 220, 45, 45 }, { 55, 95, 230 }, { 60, 175, 70 }, { 150, 105, 225 }, { 0, 0, 0 } },
    /* 1A Roy     */ { { 80, 110, 200 }, { 220, 45, 45 }, { 110, 175, 245 }, { 60, 175, 70 }, { 240, 205, 40 }, { 0, 0, 0 } },
};

/* The HUD's stock icon zeroes nothing: its joints under the root keep their HUD layout offsets. Zero them so the
 * icon draws at the root (Pendulum Pit's zeroInnerOffsets). */
static void sb_icon_zero_offsets(HSD_JObj* root) {
    HSD_JObj* j = root->child;
    while (j) {
        j->translate.x = j->translate.y = j->translate.z = 0.0f;
        if (j->child) { j = j->child; continue; }
        while (j && j != root && !j->next) j = j->parent;
        if (!j || j == root) break;
        j = j->next;
    }
}

/* The stock icon model for pendulum shape i (made once, as the HUD builds one), or -1. */
static int sb_pend_icon(SbRuntimeCtx* rc, uint16_t i) {
    int free_k = -1;
    for (int k = 0; k < SB_PEND_ICONS; k++) {
        if (rc->icon[k] && rc->icon_shape[k] == i) return k;
        if (!rc->icon[k] && free_k < 0) free_k = k;
    }
    HSD_JObj* parent = rc->mover_gobj ? GET_JOBJ(rc->mover_gobj) : NULL;
    HSD_Archive** arch = ifAll_GetArchive();
    if (free_k < 0 || !parent || !arch || !*arch) return -1;
    /* archive data keeps the console's 32-bit pointer slots (mu_disc.h), as ifstock.c reads it */
    DISC_PTR(DynamicModelDesc)* models = NULL;
    lbArchive_LoadSections(*arch, (void**)&models, "Stc_scemdls", NULL);
    DynamicModelDesc* desc = models ? DP(models[0]) : NULL;
    HSD_Joint* joint = desc ? DP(desc->joint) : NULL;
    if (!joint) return -1;
    HSD_JObj* icon = HSD_JObjLoadJoint(joint);
    if (!icon) return -1;
    HSD_JObj* leaf = NULL;
    lb_80011E24(icon, &leaf, 1, -1);
    HSD_JObjSetFlagsAll(icon, JOBJ_HIDDEN);
    sb_icon_zero_offsets(icon);
    icon->scale.x = icon->scale.y = icon->scale.z = SB_PEND_ICON_SCALE;
    HSD_JObjAddChild(parent, icon);
    rc->icon[free_k] = icon;
    rc->icon_leaf[free_k] = leaf;
    rc->icon_desc[free_k] = desc;
    rc->icon_shape[free_k] = i;
    return free_k;
}

/* A pendulum's new owner: their costume colour on the shape (the pool tints its slots) and their stock icon on it,
 * set like the HUD sets one: attach the anims, jump the texture to the player's character and costume, apply
 * once, then drop the anims so nothing moves it on. */
static void host_set_owner(void* ctx, uint16_t jobj_idx, void* fighter_gobj, uint8_t port) {
    SbRuntimeCtx* rc = (SbRuntimeCtx*)ctx;
    Fighter* fp = fighter_gobj ? GET_FIGHTER((HSD_GObj*)fighter_gobj) : NULL;
    if (!SB_ED_IS_SHAPE_KEY(jobj_idx) || !fp) return;
    uint16_t i = (uint16_t)(jobj_idx & 0x7FFFu);
    if (i >= SB_ED_MAX_SHAPES) return;
    uint32_t r = SB_PEND_NEUTRAL, g = SB_PEND_NEUTRAL, b = SB_PEND_NEUTRAL;
    int kind = (int)fp->kind, costume = fp->costume_id;
    if (kind >= 0 && kind < 27 && costume < 6) {
        const uint8_t* c = k_costume_rgb[kind][costume];
        if (c[0] | c[1] | c[2]) { r = c[0]; g = c[1]; b = c[2]; }
    }
    rc->live.tint[i] = 0x01000000u | (r << 16) | (g << 8) | b;
    int k = SB_PEND_SHOW_ICON && port < 6u ? sb_pend_icon(rc, i) : -1; /* gm_80168BF8 reads the player's slot */
    if (k < 0 || !rc->icon_leaf[k] || !rc->icon_desc[k]) return;
    HSD_JObj* icon = rc->icon[k];
    HSD_JObj* leaf = rc->icon_leaf[k];
    HSD_JObjClearFlags(leaf, JOBJ_HIDDEN);
    gm_8016895C(icon, rc->icon_desc[k], 0);
    HSD_JObjReqAnimAll(icon, 0.0f);
    HSD_DObj* d = (leaf->flags & (JOBJ_PTCL | JOBJ_SPLINE)) ? NULL : leaf->u.dobj;
    HSD_TObj* t = (d && d->mobj) ? d->mobj->tobj : NULL;
    if (t) {
        HSD_TObjReqAnimAll(t, gm_80168BF8(port));
        if (t->aobj) HSD_AObjSetRate(t->aobj, 0.0f);
    }
    HSD_JObjAnimAll(icon);
    HSD_JObjRemoveAnimAll(icon);
    sb_icon_zero_offsets(icon);
    HSD_JObjSetMtxDirtySub(icon);
}

/* Back to no owners: icons hidden (the pool's tints go with SbPoolLive). */
static void sb_hide_icons(SbRuntimeCtx* rc) {
    for (int k = 0; k < SB_PEND_ICONS; k++)
        if (rc->icon[k]) HSD_JObjSetFlagsAll(rc->icon[k], JOBJ_HIDDEN);
}

/* Worn crumble: a shape placed in the editor darkens in the live pool (SbPoolLive.tint). Baked joints keep their
 * material. */
static void host_set_tint(void* ctx, uint16_t jobj_idx, uint32_t rgb) {
    SbRuntimeCtx* rc = (SbRuntimeCtx*)ctx;
    if (!SB_ED_IS_SHAPE_KEY(jobj_idx)) return;
    uint16_t i = (uint16_t)(jobj_idx & 0x7FFFu);
    if (i < SB_ED_MAX_SHAPES) rc->live.tint[i] = rgb;
}

/* Worn crumble: falling, a shape stops colliding but is still drawn: a pool shape is drawn as a ghost
 * (SbPoolLive.ghost), a baked one loses its collision group while its joint stays. */
static void host_set_solid(void* ctx, uint16_t group_idx, bool solid) {
    SbRuntimeCtx* rc = (SbRuntimeCtx*)ctx;
    if (SB_ED_IS_SHAPE_KEY(group_idx)) {
        uint16_t i = (uint16_t)(group_idx & 0x7FFFu);
        if (i >= SB_ED_MAX_SHAPES) return;
        if (solid) rc->live.ghost &= ~((uint64_t)1u << i);
        else rc->live.ghost |= (uint64_t)1u << i;
        return;
    }
    if (group_idx == SB_NO_INDEX || group_idx >= 256) return;
    CollJoint* joints = mpGetGroundCollJoint();
    if (!joints || !joints[group_idx].inner) return;
    if (solid) mpJointUnhide(group_idx);
    else mpJointHide(group_idx);
}

/* A stage sound: the game's common sound ids, full volume, centred (Crumble Tiles' crack and fall). */
static void host_play_sound(void* ctx, int32_t sfx) {
    (void)ctx;
    if (sfx < 0 || sfx > 0xFFFF) return;
    lbAudioAx_800237A8(sfx, 127, 64);
}

/* Worn crumble unfolding, bridge plank stretching: a shape placed in the editor is drawn narrower or wider
 * (SbPoolLive.scale_x). Baked shapes keep their width. */
static void host_set_joint_scale(void* ctx, uint16_t jobj_idx, float sx) {
    SbRuntimeCtx* rc = (SbRuntimeCtx*)ctx;
    if (!SB_ED_IS_SHAPE_KEY(jobj_idx)) return;
    uint16_t i = (uint16_t)(jobj_idx & 0x7FFFu);
    if (i >= SB_ED_MAX_SHAPES) return;
    rc->live.scale_x[i] = (sx == sx && sx > 0.0f && sx <= 4.0f) ? sx : 1.0f;
}

/* Worn crumble: its countdown, drawn by the pool under a shape placed in the editor (SbPoolLive.counter). */
static void host_set_counter(void* ctx, uint16_t jobj_idx, uint16_t tenths) {
    SbRuntimeCtx* rc = (SbRuntimeCtx*)ctx;
    if (!SB_ED_IS_SHAPE_KEY(jobj_idx)) return;
    uint16_t i = (uint16_t)(jobj_idx & 0x7FFFu);
    if (i < SB_ED_MAX_SHAPES) rc->live.counter[i] = tenths;
}

/* A stage camera subject (Pendulum Pit's physics.c: Camera_80029020, then its state, position and framing each
 * frame). Made on first use, in this match's camera pool; while editing the editor's own subject frames the cursor
 * alone (force_inactive). */
static void host_set_camera(void* ctx, uint8_t idx, bool active, float x, float y, float ext) {
    SbRuntimeCtx* rc = (SbRuntimeCtx*)ctx;
    if (idx >= SB_MAX_CAMERAS || rc->editor.active) return;
    if (!(x == x) || !(y == y) || !(ext == ext) || fabsf(x) > 20000.0f || fabsf(y) > 20000.0f) return;
    if (ext < 0.0f) ext = 0.0f;
    if (ext > 500.0f) ext = 500.0f;
    if (!rc->stage_cam[idx]) {
        if (!active) return;
        rc->stage_cam[idx] = Camera_80029020();
        if (!rc->stage_cam[idx]) return;
    }
    CmSubject* cs = rc->stage_cam[idx];
    cs->state = active ? CmSubjectState_Active : CmSubjectState_Inactive;
    cs->pos.x = x;
    cs->pos.y = y;
    cs->pos.z = 0.0f;
    cs->bone_pos = cs->pos;
    cs->target_ext.h.x = -ext;
    cs->target_ext.h.y = ext;
    cs->target_ext.v.x = ext;
    cs->target_ext.v.y = -ext;
    cs->target_ext.v.z = 0.0f;
}

/* What a stage does to a fighter (SbFighterCommand): Fall, a teleport (every last position moves with it, as the old
 * stages' shiftFighter), its own speed, facing, jumps given back, and quicksand's slowing. */
static void host_command_fighter(void* ctx, void* fighter_gobj, const SbFighterCommand* cmd) {
    (void)ctx;
    HSD_GObj* fg = (HSD_GObj*)fighter_gobj;
    if (!fg || !cmd) return;
    Fighter* fp = GET_FIGHTER(fg);
    if (!fp) return;
    uint32_t f = cmd->flags;
    if ((f & SB_FC_FALL) && fp->motion_id != ftCo_MS_Fall) ftCo_Fall_Enter(fg);
    if (f & SB_FC_SHIFT) {
        float dx = cmd->dx, dy = cmd->dy;
        if (dx == dx && dy == dy && fabsf(dx) <= 1000.0f && fabsf(dy) <= 1000.0f) {
            fp->cur_pos.x += dx;
            fp->cur_pos.y += dy;
            fp->prev_pos.x += dx;
            fp->prev_pos.y += dy;
            fp->coll_data.cur_pos = fp->cur_pos;
            fp->coll_data.prev_pos = fp->cur_pos;
            fp->coll_data.last_pos = fp->cur_pos;
        }
    }
    if (f & SB_FC_VEL) {
        float vx = cmd->vx == cmd->vx ? cmd->vx : 0.0f, vy = cmd->vy == cmd->vy ? cmd->vy : 0.0f;
        vx = vx < -20.0f ? -20.0f : vx > 20.0f ? 20.0f : vx;
        vy = vy < -20.0f ? -20.0f : vy > 20.0f ? 20.0f : vy;
        if (fp->ground_or_air == GA_Ground) fp->gr_vel = vx;
        fp->self_vel.x = vx;
        fp->self_vel.y = vy;
        fp->x8c_kb_vel.x = fp->x8c_kb_vel.y = 0.0f;
        fp->xF0_ground_kb_vel = 0.0f;
    }
    if (f & SB_FC_FACING) fp->facing_dir = cmd->facing < 0.0f ? -1.0f : 1.0f;
    /* the model's turn is TopN's rotation Y, facing x pi/2 (as every motion change sets it); a bury faces the camera */
    if (f & SB_FC_MODEL_FACING) ftPartSetRotY(fp, 0, fp->facing_dir * (3.14159265f / 2.0f));
    if ((f & SB_FC_JUMPS) && fp->x1968_jumpsUsed > cmd->jumps) fp->x1968_jumpsUsed = cmd->jumps;
    if (f & SB_FC_SLOW) {
        float k = cmd->scale == cmd->scale ? cmd->scale : 1.0f;
        k = k < 0.0f ? 0.0f : k > 1.0f ? 1.0f : k;
        fp->self_vel.x *= k;
        if (fp->self_vel.y > 0.0f) fp->self_vel.y *= k;
        fp->gr_vel *= k;
    }
    if (f & SB_FC_TURN) {
        float m[4];
        for (int i = 0; i < 4; i++) {
            m[i] = cmd->turn[i] == cmd->turn[i] ? cmd->turn[i] : 0.0f;
            m[i] = m[i] < -1.0f ? -1.0f : m[i] > 1.0f ? 1.0f : m[i];
        }
        float sx = fp->self_vel.x, sy = fp->self_vel.y, kx = fp->x8c_kb_vel.x, ky = fp->x8c_kb_vel.y;
        fp->self_vel.x = m[0] * sx + m[1] * sy;
        fp->self_vel.y = m[2] * sx + m[3] * sy;
        fp->x8c_kb_vel.x = m[0] * kx + m[1] * ky;
        fp->x8c_kb_vel.y = m[2] * kx + m[3] * ky;
    }
    if ((f & SB_FC_BURY) && fp->ground_or_air == GA_Ground && fp->motion_id != ftCo_MS_Bury &&
        fp->motion_id != ftCo_MS_BuryWait)
        ftCo_800C0D0C(fg); /* the pitfall entry: Bury, then BuryWait until it mashes out */
    if (f & SB_FC_ADDVEL) {
        float vx = cmd->vx == cmd->vx ? cmd->vx : 0.0f, vy = cmd->vy == cmd->vy ? cmd->vy : 0.0f;
        fp->self_vel.x += vx < -20.0f ? -20.0f : vx > 20.0f ? 20.0f : vx;
        fp->self_vel.y += vy < -20.0f ? -20.0f : vy > 20.0f ? 20.0f : vy;
    }
    if ((f & SB_FC_MIRROR) && cmd->dy == cmd->dy && fabsf(cmd->dy) <= 1000.0f) {
        /* Gravity Flip: across y = dy / 2, keeping the space its ECB covers (gravity_flip.c flipWorld) */
        float pad = cmd->vx == cmd->vx && cmd->vx >= 0.0f && cmd->vx <= 10.0f ? cmd->vx : 1.0f;
        float off = fp->coll_data.ecb.top.y + fp->coll_data.ecb.bottom.y + pad;
        if (fp->ground_or_air == GA_Ground) { /* standing: it falls, its ground speed kept as air speed */
            fp->self_vel.x = fp->gr_vel;
            fp->self_vel.y = 0.0f;
            ftCo_Fall_Enter(fg);
        }
        fp->cur_pos.y = cmd->dy - fp->cur_pos.y - off;
        fp->prev_pos.y = cmd->dy - fp->prev_pos.y - off;
        fp->coll_data.cur_pos.y = fp->coll_data.prev_pos.y = fp->coll_data.last_pos.y = fp->cur_pos.y;
        fp->self_vel.y = -fp->self_vel.y;
        fp->x8c_kb_vel.y = -fp->x8c_kb_vel.y;
    }
    if ((f & SB_FC_REFRESH) && fp->ground_or_air == GA_Air && fp->motion_id >= ftCo_MS_FallSpecial &&
        fp->motion_id <= ftCo_MS_FallSpecialB) {
        /* helpless after an up-B: Fall, so it can act again; Fall's entry clamps its drift, so its own speed and
         * knockback are put back exactly (Portal Gap's refreshUpB) */
        Vec3 sv = fp->self_vel, kv = fp->x8c_kb_vel;
        ftCo_Fall_Enter(fg);
        fp->self_vel = sv;
        fp->x8c_kb_vel = kv;
    }
}

/* Gravity Flip: the match camera drawn upside down while gravity is reversed. The view itself is the CObj flag
 * SB_COBJ_FLIP_Y on the match camera's CObj (re-set every frame; a new match's camera starts without it), which the
 * renderer reads; on a change the camera's positions are mirrored too (gravity_flip.c flipWorld). */
#define SB_COBJ_FLIP_Y 0x00100000u
extern Camera game_camera;
static bool s_view_flipped = false;

static void sb_mirror_cam(CameraTransformState* t, float axis2) {
    t->interest.y = axis2 - t->interest.y;
    t->target_interest.y = axis2 - t->target_interest.y;
    t->position.y = axis2 - t->position.y;
    t->target_position.y = axis2 - t->target_position.y;
}

static void host_set_view_flip(void* ctx, bool flipped, float axis2, uint8_t quake) {
    (void)ctx;
    if (!(axis2 == axis2) || fabsf(axis2) > 1000.0f) axis2 = 0.0f;
    if (flipped != s_view_flipped) {
        sb_mirror_cam(&game_camera.transform, axis2);
        sb_mirror_cam(&game_camera.transform_copy, axis2);
        s_view_flipped = flipped;
    }
    HSD_CObj* cobj = game_camera.gobj ? GET_COBJ(game_camera.gobj) : NULL;
    if (cobj) cobj->flags = flipped ? (cobj->flags | SB_COBJ_FLIP_Y) : (cobj->flags & ~SB_COBJ_FLIP_Y);
    if (quake) { /* Brinstar Depths' rumble */
        Vec3 pos = { 0.0f, 0.0f, 0.0f };
        Camera_RequestQuake(1, &pos);
    }
}

static const SbHostOps k_host_ops = {
    .set_group_enabled = host_set_group_enabled,
    .set_joint_hidden  = host_set_joint_hidden,
    .set_joint_offset  = host_set_joint_offset,
    .apply_bounce      = host_apply_bounce,
    .apply_conveyor    = host_apply_conveyor,
    .spawn_flipper     = host_spawn_flipper,
    .spawn_item        = host_spawn_item,
    .query_item        = host_query_item,
    .update_title_card = host_update_title_card,
    .set_joint_rotation = host_set_joint_rotation,
    .attacker_hit      = host_attacker_hit,
    .shield_hit        = host_shield_hit,
    .set_owner         = host_set_owner,
    .set_tint          = host_set_tint,
    .set_solid         = host_set_solid,
    .play_sound        = host_play_sound,
    .set_joint_scale   = host_set_joint_scale,
    .set_counter       = host_set_counter,
    .set_camera        = host_set_camera,
    .command_fighter   = host_command_fighter,
    .spawn_drop        = host_spawn_drop,
    .set_view_flip     = host_set_view_flip,
};

/* ---- Pendulum hits on fighters: the game's per-fighter stage hazard check (ftCo_800C07F8, device type 1, the
 * ordinary stage hazard Pendulum Pit used). The match this module runs in, for the callback. */
static SbRuntimeCtx* s_pend_rc = NULL;
static lbColl_80008D30_arg1 s_pend_hit[SB_PEND_SLOTS]; /* scratch per fighter slot, rewritten before each use */

static uint8_t sb_fighter_slot(const Fighter* fp) {
    uint32_t slot = (uint32_t)fp->player_idx * 2u + (fp->is_sub_fighter ? 1u : 0u);
    return slot < SB_PEND_SLOTS ? (uint8_t)slot : (uint8_t)(SB_PEND_SLOTS - 1u);
}

/* The radius of a joint's world matrix (its x axis' length): the game scales hurtboxes and the shield by it. */
static float sb_bone_scale(HSD_JObj* bone) {
    HSD_JObjSetupMatrix(bone);
    float a = bone->mtx[0][0], b = bone->mtx[1][0], c = bone->mtx[2][0];
    return sqrtf(a * a + b * b + c * c);
}

/* A pendulum touching one of the fighter's hurtboxes (sb_pendulum_contact) fills *hit. */
static bool sb_pend_hurt(SbRuntimeCtx* rc, Fighter* fp, uint8_t slot, bool any, SbStageHit* hit) {
    if (!any) return false;
    SbHurtCapsule caps[15];
    uint32_t n = 0;
    for (int i = 0; i < fp->hurt_capsules_len && i < 15; i++) {
        HurtCapsule* hc = &fp->hurt_capsules[i].capsule;
        if (hc->state != HurtCapsule_Enabled || !hc->bone) continue;
        Vec3 pa, pb;
        lb_8000B1CC(hc->bone, &hc->a_offset, &pa);
        lb_8000B1CC(hc->bone, &hc->b_offset, &pb);
        caps[n].ax = pa.x;
        caps[n].ay = pa.y;
        caps[n].bx = pb.x;
        caps[n].by = pb.y;
        caps[n].radius = hc->scale * sb_bone_scale(hc->bone);
        n++;
    }
    if (!sb_pendulum_contact(&rc->state, slot, fp->player_idx, fp->x221B_b0, fp->facing_dir, caps, n, hit)) return false;
    if (hit->sfx > 0) lbAudioAx_800237A8(hit->sfx, 127, 64); /* Pendulum Pit's home-run bat smash; bumpers: none */
    return true;
}

static bool sb_pend_device(Ground_GObj* gobj, Fighter_GObj* fobj, Vec3* arg) {
    (void)gobj;
    SbRuntimeCtx* rc = s_pend_rc;
    if (!rc || !fobj || !arg || rc->editor.active) return false;
    Fighter* fp = GET_FIGHTER(fobj);
    if (!fp) return false;
    /* The game has one stage hazard slot (ft_804D6570): pendulums, bumpers, seesaws, rope bridges and topples share it. */
    uint8_t slot = sb_fighter_slot(fp);
    SbStageHit hit;
    bool any = false, seesaw = false;
    for (uint16_t i = 0; i < rc->state.behav_count; i++) {
        uint8_t k = rc->state.behaviours[i].desc.kind;
        if (k == SB_BH_PENDULUM || k == SB_BH_BUMPER) any = true; /* both hit hurtboxes through sb_pendulum_contact */
        if (k == SB_BH_SEESAW || k == SB_BH_BRIDGE || k == SB_BH_TOPPLE) seesaw = true; /* all launch through sb_seesaw_launch */
    }
    if (!(seesaw && sb_seesaw_launch(&rc->state, slot, &hit)) && !sb_pend_hurt(rc, fp, slot, any, &hit)) return false;
    lbColl_80008D30_arg1* d = &s_pend_hit[slot];
    memset(d, 0, sizeof(*d));
    d->state = HitCapsule_Enabled;
    d->damage = (u32)hit.damage;
    d->kb_angle = hit.angle;
    d->unkC = (u32)hit.kbg;   /* knockback growth */
    d->unk10 = (u32)hit.wdsk; /* set knockback */
    d->unk14 = 0u;            /* base knockback */
    *(void**)arg = d;
    return true;
}

/* Client-local port index for rendering ONLY this player's private text menu online.
 * Defaults to port 0 locally; Melee Unlocked online hooks can override via sb_set_local_port(). */
static uint8_t s_local_port = 0u;

void sb_set_local_port(uint8_t port) {
    if (port < SB_ED_MAX_PLAYERS) s_local_port = port;
}

static uint16_t sb_count_joints(HSD_GObj* gobj) {
    if (!gobj) return 0;
    HSD_JObj* root = GET_JOBJ(gobj);
    if (!root) return 0;
    HSD_JObj* stack[128];
    int sp = 0;
    stack[sp++] = root;
    uint16_t n = 0;
    while (sp > 0) {
        HSD_JObj* j = stack[--sp];
        n++;
        if (j->next && sp < 128) stack[sp++] = j->next;
        if (j->child && sp < 128) stack[sp++] = j->child;
    }
    return n;
}

/* The slot's own TObj (the baker gives every slot one, sharing the bank images). */
static HSD_TObj* sb_slot_tobj(HSD_JObj* j) {
    if (!j || (j->flags & (JOBJ_PTCL | JOBJ_SPLINE))) return NULL;
    HSD_DObj* d = j->u.dobj;
    return (d && d->mobj) ? d->mobj->tobj : NULL;
}

/* Tiles the slot's texture once per SB_TEX_REPEAT world units, like the baked shapes (unit UVs times size). */
static void sb_slot_tile(HSD_JObj* j, float w, float h) {
    HSD_TObj* t = sb_slot_tobj(j);
    if (!t) return;
    float sx = SB_TEX_REPEAT / (w > 1.0f ? w : 1.0f), sy = SB_TEX_REPEAT / (h > 1.0f ? h : 1.0f);
    if (t->scale.x != sx || t->scale.y != sy) {
        t->scale.x = sx;
        t->scale.y = sy;
        t->flags |= TEX_MTX_DIRTY;
    }
}

/* The second half of a rectangle (put_rect): the texture turned half way round about the far corner. Its legs run back
 * from there, so this is where the first half's texture arrives. */
static void pool_set_tri_far_half(void* ctx, uint16_t slot, bool far_half) {
    SbRuntimeCtx* rc = (SbRuntimeCtx*)ctx;
    HSD_TObj* t = slot < rc->tri_slots ? sb_slot_tobj(rc->tri_j[slot]) : NULL;
    float turn = far_half ? 3.14159265f : 0.0f, at = far_half ? 1.0f : 0.0f;
    if (!t || (t->rotate.z == turn && t->translate.x == at && t->translate.y == at)) return;
    t->rotate.z = turn;
    t->translate.x = t->translate.y = at;
    t->flags |= TEX_MTX_DIRTY;
}

static void sb_place_joint(HSD_JObj* j, float x, float y, float sx, float sy, float rot_rad, bool visible) {
    sb_jset(j, &j->translate.x, x);
    sb_jset(j, &j->translate.y, y);
    sb_jset(j, &j->scale.x, sx > 0.05f ? sx : 0.05f);
    sb_jset(j, &j->scale.y, sy > 0.05f ? sy : 0.05f);
    sb_jset(j, &j->rotate.z, rot_rad);
    if (visible) HSD_JObjClearFlags(j, JOBJ_HIDDEN);
    else HSD_JObjSetFlags(j, JOBJ_HIDDEN);
}

static void pool_set_slot_transform(void* ctx, uint16_t slot, float x, float y, float w, float h, float rot_rad, bool visible) {
    SbRuntimeCtx* rc = (SbRuntimeCtx*)ctx;
    if (slot >= rc->box_slots || !rc->box_j[slot]) return;
    sb_place_joint(rc->box_j[slot], x, y, w, h, rot_rad, visible);
    if (visible) sb_slot_tile(rc->box_j[slot], w, h);
}

static void pool_set_tri_transform(void* ctx, uint16_t slot, float x, float y, float sx, float sy, float rot_rad, bool visible) {
    SbRuntimeCtx* rc = (SbRuntimeCtx*)ctx;
    if (slot >= rc->tri_slots || !rc->tri_j[slot]) return;
    sb_place_joint(rc->tri_j[slot], x, y, sx, sy, rot_rad, visible);
    if (visible) sb_slot_tile(rc->tri_j[slot], sx, sy);
}

/* A pendulum owner's colour over a slot's texture (the textures are pale, the material colour tints them), or the
 * slot's own colours back (rgb 0). Every MObj has its own copy of its material (HSD_MObjLoadDesc). */
static void pool_set_slot_tint(void* ctx, bool tri, uint16_t slot, uint32_t rgb) {
    SbRuntimeCtx* rc = (SbRuntimeCtx*)ctx;
    HSD_JObj* j = tri ? (slot < rc->tri_slots ? rc->tri_j[slot] : NULL) : (slot < rc->box_slots ? rc->box_j[slot] : NULL);
    if (!j || (j->flags & (JOBJ_PTCL | JOBJ_SPLINE))) return;
    HSD_DObj* d = j->u.dobj;
    HSD_Material* m = (d && d->mobj) ? d->mobj->mat : NULL;
    if (!m) return;
    if (!rc->slot_colors) { /* the first slot seen shows the bake's colours (all slots share them) */
        rc->slot_ambient = m->ambient;
        rc->slot_diffuse = m->diffuse;
        rc->slot_colors = true;
    }
    if (!rgb) {
        m->ambient = rc->slot_ambient;
        m->diffuse = rc->slot_diffuse;
        return;
    }
    uint8_t r = (uint8_t)(rgb >> 16), g = (uint8_t)(rgb >> 8), b = (uint8_t)rgb;
    m->ambient.r = (uint8_t)(r * 3u / 4u); m->ambient.g = (uint8_t)(g * 3u / 4u); m->ambient.b = (uint8_t)(b * 3u / 4u);
    m->diffuse.r = r; m->diffuse.g = g; m->diffuse.b = b;
}

static void pool_set_slot_texture(void* ctx, bool tri, uint16_t slot, uint8_t texture) {
    SbRuntimeCtx* rc = (SbRuntimeCtx*)ctx;
    HSD_JObj* j = tri ? (slot < rc->tri_slots ? rc->tri_j[slot] : NULL) : (slot < rc->box_slots ? rc->box_j[slot] : NULL);
    HSD_TObj* t = sb_slot_tobj(j);
    if (!t || texture >= SB_TEXTURES || !rc->palette[texture]) return;
    t->imagedesc = rc->palette[texture]; /* what texture animation does; the image is shared, nothing to free */
}

/* Outline loops share one always-visible joint, so the game never hides their lines: parking a loop moves
 * it, and fighters standing on it would ride it 9500 units down (a crumbled wedge KO'd them). Slots are
 * handed out in shape order, so when a shape goes the next one takes over its slots and would carry its
 * fighters along. Whenever a slot or loop changes owner, fighters standing on it are dropped into a fall. */
static void sb_drop_fighters_from_group(uint16_t g) {
    for (HSD_GObj* fg = HSD_GObjPLinkHead[HSD_GOBJ_PLINK_FIGHTER]; fg != NULL; fg = fg->next) {
        Fighter* fp = GET_FIGHTER(fg);
        if (!fp || fp->ground_or_air != GA_Ground || fp->coll_data.floor.index < 0) continue;
        if (mpJointFromLine(fp->coll_data.floor.index) != (int)g) continue;
        ftCo_Fall_Enter(fg);
    }
    /* Fall alone is not enough: the lines have not moved yet this frame, so the fighter would land straight
     * back on them and then ride them down. Hidden lines are skipped by the landing check; the group's next
     * mpJoint update moves them and unhides them, since its joint stays visible. */
    CollJoint* joints = mpGetGroundCollJoint();
    if (joints && joints[g].inner) mpJointHide(g);
}

static void pool_set_slot_owner(void* ctx, uint16_t slot, uint16_t shape) {
    SbRuntimeCtx* rc = (SbRuntimeCtx*)ctx;
    if (slot >= rc->box_slots) return;
    if (rc->slot_owner[slot] != SB_POOL_NO_OWNER && rc->slot_owner[slot] != shape && rc->pool_group_base != SB_NO_INDEX)
        sb_drop_fighters_from_group((uint16_t)(rc->pool_group_base + slot));
    rc->slot_owner[slot] = shape;
}

static void pool_set_slot_depth(void* ctx, bool tri, uint16_t slot, float z, float depth) {
    SbRuntimeCtx* rc = (SbRuntimeCtx*)ctx;
    HSD_JObj* j = tri ? (slot < rc->tri_slots ? rc->tri_j[slot] : NULL) : (slot < rc->box_slots ? rc->box_j[slot] : NULL);
    if (!j) return;
    sb_jset(j, &j->translate.z, z);
    sb_jset(j, &j->scale.z, depth / 12.0f); /* the baked unit cube and prisms are 12 deep */
}

/* Writes an outline loop's corners: its group is linked to a fixed joint at the origin, so the game's
 * per-frame joint update copies them to the live positions (and re-sorts floor / wall / ceiling by slope). */
static void pool_set_outline(void* ctx, uint8_t idx, const float* xy, uint8_t m, uint16_t shape, bool visible) {
    SbRuntimeCtx* rc = (SbRuntimeCtx*)ctx;
    if (idx >= rc->live.outlines || rc->pool_group_base == SB_NO_INDEX) return;
    CollJoint* joints = mpGetGroundCollJoint();
    CollVtx* verts = mpGetGroundCollVtx();
    uint16_t g = (uint16_t)(rc->pool_group_base + rc->box_slots + idx);
    if (!joints || !verts || !joints[g].inner) return;
    MapJoint* mj = joints[g].inner;
    int n = mj->vtx_count;
    if (n < 3 || n != (int)rc->live.outline_verts) return;
    uint16_t owner = visible ? shape : SB_POOL_NO_OWNER;
    if (rc->outline_owner[idx] != SB_POOL_NO_OWNER && rc->outline_owner[idx] != owner) sb_drop_fighters_from_group(g);
    rc->outline_owner[idx] = owner;
    float lo_x = 1e9f, lo_y = 1e9f, hi_x = -1e9f, hi_y = -1e9f;
    for (int i = 0; i < n; i++) {
        float x, y;
        if (visible && xy && m == n) {
            x = xy[2 * i];
            y = xy[2 * i + 1];
        } else { /* parked: the baked ring far below the blast zone */
            float a = -6.2831853f * (float)i / (float)n;
            x = cosf(a);
            y = -9500.0f + sinf(a);
        }
        verts[mj->vtx_start + i].x0 = x; /* untransformed (file) position */
        verts[mj->vtx_start + i].x4 = y;
        if (x < lo_x) lo_x = x;
        if (x > hi_x) hi_x = x;
        if (y < lo_y) lo_y = y;
        if (y > hi_y) hi_y = y;
    }
    mj->left_bound = lo_x;
    mj->right_bound = hi_x;
    mj->bottom_bound = lo_y;
    mj->top_bound = hi_y;
}

/* Marks every line of a pool slot's or outline loop's collision group as a ledge or not (MapLine lo_flags, which
 * the ledge search reads; the baked lines of a shape with ledges carry the same bit). */
static void pool_set_ledges(void* ctx, bool outline, uint16_t idx, bool ledges) {
    SbRuntimeCtx* rc = (SbRuntimeCtx*)ctx;
    if (rc->pool_group_base == SB_NO_INDEX) return;
    if (outline ? idx >= rc->live.outlines : idx >= rc->box_slots) return;
    uint16_t g = (uint16_t)(rc->pool_group_base + (outline ? rc->box_slots : 0u) + idx);
    CollJoint* joints = mpGetGroundCollJoint();
    CollLine* lines = mpGetGroundCollLine();
    if (!joints || !lines || !joints[g].inner) return;
    MapJoint* mj = joints[g].inner;
    for (int r = 0; r < MapLineGroup_Count; r++) {
        for (int k = 0; k < mj->ranges[r].count; k++) {
            MapLine* ml = lines[mj->ranges[r].start + k].x0;
            if (!ml) continue;
            u16 f = ledges ? (u16)(ml->lo_flags | LINE_FLAG_LEDGE) : (u16)(ml->lo_flags & ~LINE_FLAG_LEDGE);
            if (f != ml->lo_flags) ml->lo_flags = f;
        }
    }
}

static void pool_set_one_way(void* ctx, bool outline, uint16_t idx, uint8_t solidity) {
    SbRuntimeCtx* rc = (SbRuntimeCtx*)ctx;
    if (outline ? idx >= SB_POOL_MAX_OUTLINES : idx >= SB_POOL_MAX_SLOTS) return;
    if (outline) rc->outline_solidity[idx] = solidity;
    else rc->slot_solidity[idx] = solidity;
}

/* One-way pool lines (platform, solid from above, solid from below, solid top and bottom): every pool line is dynamic, so the game
 * sorts it into floor / wall / ceiling by its direction on each joint update (mpJointUpdateDynamics) and leaves
 * LINE_FLAG_ENABLED alone. Here, after the sync, each line is switched on or off by the kind it was given, and
 * the drop-through bit set for platforms. A line that turns from floor to wall is caught a frame later. (The
 * game's own floor-only bit, 0x400, cannot be used: it forces drop-through on.) */
static void sb_apply_one_way(SbRuntimeCtx* rc) {
    if (rc->pool_group_base == SB_NO_INDEX) return;
    CollJoint* joints = mpGetGroundCollJoint();
    CollLine* lines = mpGetGroundCollLine();
    if (!joints || !lines) return;
    uint16_t groups = (uint16_t)(rc->box_slots + rc->live.outlines);
    for (uint16_t gi = 0; gi < groups; gi++) {
        bool outline = gi >= rc->box_slots;
        uint16_t idx = outline ? (uint16_t)(gi - rc->box_slots) : gi;
        if (outline ? idx >= SB_POOL_MAX_OUTLINES : idx >= SB_POOL_MAX_SLOTS) continue;
        uint8_t mode = outline ? rc->outline_solidity[idx] : rc->slot_solidity[idx];
        uint16_t g = (uint16_t)(rc->pool_group_base + gi);
        if (!joints[g].inner) continue;
        MapJoint* mj = joints[g].inner;
        for (int r = 0; r < MapLineGroup_Count; r++) {
            for (int k = 0; k < mj->ranges[r].count; k++) {
                CollLine* cl = &lines[mj->ranges[r].start + k];
                MapLine* ml = cl->x0;
                if (!ml) continue;
                u32 kind = cl->flags & LINE_FLAG_KIND;
                bool on = true;
                if (mode == SB_SOLID_PLATFORM || mode == SB_SOLID_ABOVE) on = (kind & CollLine_Floor) != 0u;
                else if (mode == SB_SOLID_BELOW) on = (kind & CollLine_Ceiling) != 0u;
                else if (mode == SB_SOLID_TOPBOTTOM) on = (kind & (CollLine_Floor | CollLine_Ceiling)) != 0u;
                u32 f = on ? (cl->flags | LINE_FLAG_ENABLED) : (cl->flags & ~(u32)LINE_FLAG_ENABLED);
                if (f != cl->flags) cl->flags = f;
                bool drop = mode == SB_SOLID_PLATFORM;
                u16 lf = drop ? (u16)(ml->lo_flags | LINE_FLAG_PLATFORM) : (u16)(ml->lo_flags & ~LINE_FLAG_PLATFORM);
                if (lf != ml->lo_flags) ml->lo_flags = lf;
                cl->flags = drop ? (cl->flags | LINE_FLAG_PLATFORM) : (cl->flags & ~(u32)LINE_FLAG_PLATFORM);
            }
        }
    }
}

/* The shape a fighter stands on, as the key its behaviour carries, when that floor is a live pool slot. */
static int32_t sb_floor_key(const SbRuntimeCtx* rc, int32_t group) {
    if (rc->pool_group_base == SB_NO_INDEX || group < (int32_t)rc->pool_group_base) return group;
    int32_t slot = group - (int32_t)rc->pool_group_base;
    uint16_t owner = SB_POOL_NO_OWNER;
    if (slot < (int32_t)rc->box_slots) owner = rc->slot_owner[slot];
    else if (slot - (int32_t)rc->box_slots < (int32_t)rc->live.outlines) owner = rc->outline_owner[slot - rc->box_slots];
    if (owner == SB_POOL_NO_OWNER) return group;
    return (int32_t)SB_ED_SHAPE_KEY(owner);
}

static void host_update_cursor_3d(SbRuntimeCtx* rc, float cx, float cy, bool visible) {
    if (rc->cursor_jobj_idx == SB_NO_INDEX) return;
    HSD_JObj* j = sb_get_joint(rc->mover_gobj, rc->cursor_jobj_idx);
    if (!j) return;
    sb_jset(j, &j->translate.x, cx);
    sb_jset(j, &j->translate.y, cy);
    sb_jset(j, &j->translate.z, 2.0f);
    if (visible) HSD_JObjClearFlags(j, JOBJ_HIDDEN);
    else HSD_JObjSetFlags(j, JOBJ_HIDDEN);
}

/* While editing, the camera frames the cursor alone (fighters stop being camera subjects), the stage's camera
 * limits are widened to the blast zones and its zoom range opened up, and the C-Stick zoom scales the framing.
 * Everything is restored on leaving edit mode. */
static void host_update_editor_camera(SbRuntimeCtx* rc, float cx, float cy, float zoom, bool active) {
    uint32_t fi = 0;
    if (!active) {
        if (rc->cam_subject) {
            Camera_800290D4(rc->cam_subject);
            rc->cam_subject = NULL;
        }
        if (rc->cam_saved) {
            stage_info.cam_info = rc->saved_cam;
            for (HSD_GObj* fg = HSD_GObjPLinkHead[HSD_GOBJ_PLINK_FIGHTER]; fg != NULL && fi < SB_MAX_FIGHTERS; fg = fg->next, fi++) {
                Fighter* fp = GET_FIGHTER(fg);
                if (fp && fp->x890_cameraBox) fp->x890_cameraBox->state = (CmSubjectState)rc->saved_subject_state[fi];
            }
            /* Only Home-Run Contest uses force_inactive, so clearing it on every subject restores the match. */
            for (CmSubject* cs = cm_804D6468; cs != NULL; cs = cs->prev) cs->force_inactive = 0;
            rc->cam_saved = false;
        }
        return;
    }
    if (!rc->cam_saved) {
        rc->saved_cam = stage_info.cam_info;
        for (HSD_GObj* fg = HSD_GObjPLinkHead[HSD_GOBJ_PLINK_FIGHTER]; fg != NULL && fi < SB_MAX_FIGHTERS; fg = fg->next, fi++) {
            Fighter* fp = GET_FIGHTER(fg);
            rc->saved_subject_state[fi] = (fp && fp->x890_cameraBox) ? (uint8_t)fp->x890_cameraBox->state : 0u;
        }
        StageCameraInfo* ci = &stage_info.cam_info;
        float ox = ci->cam_x_offset, oy = ci->cam_y_offset;
        ci->cam_bounds.left = stage_info.blast_zone.left - ox;
        ci->cam_bounds.right = stage_info.blast_zone.right - ox;
        ci->cam_bounds.top = stage_info.blast_zone.top - oy;
        ci->cam_bounds.bottom = stage_info.blast_zone.bottom - oy;
        ci->cam_max_depth = rc->saved_cam.cam_max_depth * 8.0f;
        ci->cam_zoom_rate = rc->saved_cam.cam_zoom_rate * 0.4f;
        rc->cam_saved = true;
    }
    if (!rc->cam_subject) {
        rc->cam_subject = Camera_80029020();
    }
    if (!rc->cam_subject) return;
    /* Every other camera subject (fighters, items such as the stage's flippers) is left out of framing, so the
     * view centres on the cursor. force_inactive, not state: a fighter's camera-box update sets state back to
     * Active every frame, while force_inactive is only cleared when a subject is created (cm/camera.c). */
    for (CmSubject* cs = cm_804D6468; cs != NULL; cs = cs->prev) {
        if (cs != rc->cam_subject) cs->force_inactive = 1;
    }
    rc->cam_subject->state = CmSubjectState_Active;
    rc->cam_subject->force_inactive = 0;
    rc->cam_subject->pos.x = cx;
    rc->cam_subject->pos.y = cy;
    rc->cam_subject->pos.z = 0.0f;
    rc->cam_subject->bone_pos = rc->cam_subject->pos;
    rc->cam_subject->facing_dir = 1.0f;
    rc->cam_subject->target_ext.h.x = -SB_CAM_EXT_H * zoom;
    rc->cam_subject->target_ext.h.y = SB_CAM_EXT_H * zoom;
    rc->cam_subject->target_ext.v.x = SB_CAM_EXT_UP * zoom;
    rc->cam_subject->target_ext.v.y = -SB_CAM_EXT_DOWN * zoom;
    rc->cam_subject->target_ext.v.z = 0.0f;
    rc->cam_subject->ext = rc->cam_subject->target_ext;
}

static void pool_set_slot_coll_enabled(void* ctx, uint16_t slot, bool enabled) {
    /* Each box slot's collision square is linked to its joint, so it moves, scales and turns with the cube
     * (dynamic lines are re-sorted every frame). Unused slots sit 9500 units below the stage, decoration is
     * drawn with triangle slots, and fighters are frozen while editing: nothing needs switching off. */
    (void)ctx; (void)slot; (void)enabled;
}

static const SbLivePoolOps k_pool_ops = {
    .set_slot_transform    = pool_set_slot_transform,
    .set_slot_coll_enabled = pool_set_slot_coll_enabled,
    .set_cursor_pos        = NULL,
    .set_tri_transform     = pool_set_tri_transform,
    .set_slot_texture      = pool_set_slot_texture,
    .set_slot_owner        = pool_set_slot_owner,
    .set_slot_depth        = pool_set_slot_depth,
    .set_outline           = pool_set_outline,
    .set_ledges            = pool_set_ledges,
    .set_one_way           = pool_set_one_way,
    .set_slot_tint         = pool_set_slot_tint,
    .set_tri_far_half      = pool_set_tri_far_half,
};

/* Clears the effects' playtest state, keeping the outline capacity read from the baked file. */
static void sb_live_reset(SbRuntimeCtx* rc) {
    uint8_t n = rc->live.outlines, v = rc->live.outline_verts;
    memset(&rc->live, 0, sizeof(rc->live));
    rc->live.outlines = n;
    rc->live.outline_verts = v;
    sb_hide_icons(rc);
}

/* A baked shape the editor changed or deleted: its baked copy (mesh and collision) is hidden, and the live pool
 * draws the changed one; one left as baked, or changed back with undo, shows again. Hiding is redone every frame,
 * since an effect's reset may show a group again; showing happens once, so a pristine shape's own effects (a
 * crumbled shape stays gone) are left to them. */
static void sb_apply_baked(SbRuntimeCtx* rc) {
    const SbEditor* ed = &rc->editor;
    for (uint16_t b = 0; b < ed->baked_count && b < SB_ED_MAX_SHAPES; b++) {
        bool hide = !sb_editor_baked_shown(ed, b);
        uint64_t bit = (uint64_t)1u << b;
        if (!hide && !(rc->baked_hidden & bit)) continue;
        const int16_t* ref = ed->baked_ref[b];
        HSD_DObj* d = ref[1] >= 0 && ref[1] < (int)SB_ED_MAX_SHAPES ? rc->baked_dobj[ref[1]] : NULL;
        HSD_JObj* j = ref[2] >= 0 && rc->mover_gobj ? sb_get_joint(rc->mover_gobj, (uint16_t)(1 + 2 * ref[2])) : NULL;
        CollJoint* joints = mpGetGroundCollJoint();
        bool g = ref[0] >= 0 && joints && joints[ref[0]].inner;
        if (hide) {
            if (d) HSD_DObjSetFlags(d, DOBJ_HIDDEN);
            if (j) HSD_JObjSetFlagsAll(j, JOBJ_HIDDEN);
            if (g) {
                if (!(rc->baked_hidden & bit)) sb_drop_fighters_from_group((uint16_t)ref[0]);
                mpJointHide(ref[0]);
            }
            rc->baked_hidden |= bit;
        } else {
            if (d) HSD_DObjClearFlags(d, DOBJ_HIDDEN);
            if (j) HSD_JObjClearFlagsAll(j, JOBJ_HIDDEN);
            if (g) mpJointUnhide(ref[0]);
            rc->baked_hidden &= ~bit;
        }
    }
}

static void sb_pool_sync(SbRuntimeCtx* rc) {
    sb_apply_baked(rc);
    rc->live.frame = rc->play_frame;
    sb_live_pool_sync_live(&rc->editor, rc->box_slots, rc->tri_slots, &k_pool_ops, rc, NULL, &rc->live);
    sb_apply_one_way(rc);
    rc->pool_synced = true;
}

#define SB_EXPORT_MSG_FRAMES 360u

/* fmt takes one %s (arg), or is the whole message when arg is NULL. */
static void sb_export_message(SbRuntimeCtx* rc, const char* fmt, const char* arg) {
    if (arg) snprintf(rc->export_msg, sizeof(rc->export_msg), fmt, arg);
    else snprintf(rc->export_msg, sizeof(rc->export_msg), "%s", fmt);
    rc->export_msg_age = 1u;
}

/* Load stage page: list the shared stages players dropped into SB_IMPORT_DIR, then the game's own exports, when a
 * player opens it; load the one picked. Online, both machines step the same editor but only one has the files, so
 * the page stays empty there. */
int mu_online_active(void);           /* shim/mu_online.c */
int mu_online_pending(void);
int mu_console_rollback_active(void);

static void sb_import_step(SbRuntimeCtx* rc) {
    SbEditor* ed = &rc->editor;
    bool online = mu_online_active() || mu_online_pending() || mu_console_rollback_active();
    if (ed->import_refresh) {
        ed->import_refresh = 0;
        ed->import_count = 0;
        if (!online) {
            static const char* const dirs[3] = { SB_IMPORT_DIR, SB_EXPORT_DIR, SB_LIBRARY_DIR };
            for (unsigned d = 0; d < 3u && ed->import_count < SB_IMPORT_MAX; d++) {
                uint32_t k = sb_list_sbstage(dirs[d], &ed->import_names[ed->import_count],
                                             (uint32_t)(SB_IMPORT_MAX - ed->import_count));
                for (uint32_t i = 0; i < k; i++)
                    snprintf(rc->import_paths[ed->import_count + i], sizeof(rc->import_paths[0]), "%s/%s", dirs[d],
                             ed->import_names[ed->import_count + i]);
                ed->import_count = (uint8_t)(ed->import_count + k);
            }
        }
    }
    if (ed->import_request) {
        uint8_t i = (uint8_t)(ed->import_request - 1u);
        ed->import_request = 0;
        if (online || i >= ed->import_count) return;
        char err[48];
        if (sb_editor_import_sbstage(ed, rc->import_paths[i], err, sizeof(err)) == 0) {
            rc->editor.baked_count = 0; /* the stage in the editor is all its own now */
            rc->pool_synced = false;    /* draw it */
            sb_export_message(rc, "Loaded %s", ed->import_names[i]);
        } else {
            sb_export_message(rc, "Can't load it: %s", err);
        }
    }
}

/* Export picked in the stage menu: save the stage and write a shareable .sbstage to SB_EXPORT_DIR, all in the game
 * (no editor server, no bake). Only the machine of the player who picked it writes (online, both run the same
 * editor step). */
static void sb_export_step(SbRuntimeCtx* rc) {
    if (rc->editor.export_request) {
        uint8_t port = (uint8_t)(rc->editor.export_request - 1u);
        rc->editor.export_request = 0;
        if (port == s_local_port) {
            char shared[512];
            sb_editor_save_json(&rc->editor, SB_INGAME_STAGE);
            if (sb_editor_export_sbstage(&rc->editor, SB_EXPORT_DIR, shared, sizeof(shared)) == 0) {
                const char* file = shared;
                for (const char* c = shared; *c; c++) if (*c == '/' || *c == '\\') file = c + 1;
                sb_export_message(rc, "Exported %s", file);
            } else {
                sb_export_message(rc, "Export failed: cannot write Mods", NULL);
            }
        }
    }
    if (rc->export_msg_age && ++rc->export_msg_age > SB_EXPORT_MSG_FRAMES) rc->export_msg_age = 0u;
}

static void sb_proc(HSD_GObj* gobj) {
    SbRuntimeCtx* rc = (SbRuntimeCtx*)gobj->user_data;
    if (!rc) return;
    /* A host whose code does not re-sync the mover gobj's collision each frame: the pool's lines follow its joints
     * through this call instead, as Battlefield's gobj 6 does it (grBattle_GObj6_Callback2). */
    if (rc->sync_mover && rc->mover_gobj) Ground_UpdateMapColl((Ground_GObj*)rc->mover_gobj);
    if (!rc->pool_synced) sb_pool_sync(rc); /* shapes loaded from ingame_stage.json show from the first frame */
    if (!rc->play) {
        /* Stage testing has no use for the match clock, and it sits over the editor's menu: keep it hidden
         * (NULL-safe, and ifTime_UpdateTimers does not clear the flag again). A played custom stage keeps it. */
        extern void ifTime_HideTimers(void);
        ifTime_HideTimers();
    }

    /* Feed all 4 player controllers deterministically in port order (rollback-safe online). */
    SbEditorInput inputs[SB_ED_MAX_PLAYERS];
    for (uint32_t p = 0; p < SB_ED_MAX_PLAYERS; p++) {
        const HSD_PadStatus* pad = &HSD_PadMasterStatus[p];
        inputs[p].stick_x  = pad->nml_stickX;
        inputs[p].stick_y  = pad->nml_stickY;
        inputs[p].cstick_x = pad->nml_subStickX;
        inputs[p].cstick_y = pad->nml_subStickY;
        inputs[p].held     = pad->button;
        inputs[p].pressed  = pad->trigger;
    }
    bool was_active = rc->editor.active;
    if (rc->play) memset(inputs, 0, sizeof(inputs)); /* a played custom stage cannot be edited */
    sb_editor_step_multi(&rc->editor, inputs, SB_ED_MAX_PLAYERS);
    /* Played: it was attached in edit mode so that this first frame leaves it like a playtest does (behaviours
     * table, objects, pool), then it stays shut. */
    if (rc->play) rc->editor.active = false;
    sb_export_step(rc);
    sb_import_step(rc);
    /* The Host row (or a loaded stage) picked the other host: the stage file cannot change under a running match,
     * so the next session starts on it (sb_session_stage reads the saved stage). Say so once per change. */
    if (s_session && rc->editor.doc.host != rc->run_host) {
        if (!rc->host_note) {
            sb_save_layer(rc);
            sb_export_message(rc, "Host changes when you restart the session", NULL);
            rc->host_note = true;
        }
    } else {
        rc->host_note = false;
    }
    if (rc->editor.active) {
        /* Freeze fighters safely at their saved positions while editing so controller inputs
         * never walk them off stage or make them fall/SD during editing. */
        uint32_t fi = 0;
        for (HSD_GObj* fg = HSD_GObjPLinkHead[HSD_GOBJ_PLINK_FIGHTER]; fg != NULL && fi < SB_MAX_FIGHTERS; fg = fg->next, fi++) {
            Fighter* fp = GET_FIGHTER(fg);
            if (!fp) continue;
            if (!was_active || !rc->has_saved_pos[fi]) {
                rc->saved_pos[fi] = fp->cur_pos;
                rc->has_saved_pos[fi] = true;
            }
            fp->cur_pos = rc->saved_pos[fi];
            fp->pos_delta.x = 0.0f;
            fp->pos_delta.y = 0.0f;
            fp->self_vel.x = 0.0f;
            fp->self_vel.y = 0.0f;
        }
        /* Render ONLY this client's private text menu; the yellow 3D cursor joint marks the crosshair. */
        if (sb_editor_hud_layout(&rc->editor, s_local_port, &rc->hud)) {
            if (rc->export_msg_age) snprintf(rc->hud.title, sizeof(rc->hud.title), "P%u  %s", (unsigned)(s_local_port + 1u),
                                             rc->export_msg);
            rc->hud_box = true;
            sb_text_show(rc, 255);
        }
        const SbPlayerState* me = &rc->editor.players[s_local_port];
        float cx = me->cursor_x, cy = me->cursor_y;
        host_update_editor_camera(rc, cx, cy, me->zoom > 0.0f ? me->zoom : 1.0f, true);
        rc->play_frame = 0;
        sb_live_reset(rc); /* every shape back in place while editing */
        sb_pool_sync(rc);
        host_update_cursor_3d(rc, cx, cy, true);
        /* Keep the layer file up to date while editing, not only when edit mode closes, so a crash or a quit
         * loses at most a third of a second. */
        if (++rc->save_tick >= SB_LIVE_SAVE_FRAMES) {
            rc->save_tick = 0u;
            sb_save_layer(rc);
        }
        return;
    }
    if (was_active && !rc->editor.active) {
        /* Leaving edit mode: hide private HUD & cursor, restore camera, unfreeze fighters, and rebuild SBB2. */
        for (uint32_t fi = 0; fi < SB_MAX_FIGHTERS; fi++) rc->has_saved_pos[fi] = false;
        host_update_editor_camera(rc, 0.0f, 0.0f, 1.0f, false);
        host_update_cursor_3d(rc, 0.0f, 0.0f, false);
        host_update_title_card(rc, "", 0, false);
        sb_pool_sync(rc);
        rc->saved_hash = 0u; /* always written when edit mode closes */
        sb_save_layer(rc);
        uint8_t sbb_buf[4096];
        int n = sb_editor_build_sbb2(&rc->editor, sbb_buf, sizeof(sbb_buf));
        if (n > 0) {
            sb_remove_live_objects(rc);
            sb_load_table(&rc->state, sbb_buf, (uint32_t)n);
            sb_live_reset(rc);
            rc->state.title_age = SB_TITLE_DURATION; /* the title card plays at match start, not after each edit */
        }
    }

    /* Playtest: the pool follows move and spin, and crumbled or broken shapes, every frame. */
    rc->play_frame++;
    sb_pool_sync(rc);

    SbFighterSnapshot snaps[SB_MAX_FIGHTERS];
    memset(snaps, 0, sizeof(snaps));
    uint32_t nf = 0;
    for (HSD_GObj* fg = HSD_GObjPLinkHead[HSD_GOBJ_PLINK_FIGHTER]; fg != NULL && nf < SB_MAX_FIGHTERS; fg = fg->next) {
        Fighter* fp = GET_FIGHTER(fg);
        if (!fp) continue;
        SbFighterSnapshot* sn = &snaps[nf++];
        sn->gobj = fg;
        sn->x = fp->cur_pos.x;
        sn->y = fp->cur_pos.y;
        sn->grounded = (fp->ground_or_air == GA_Ground);
        sn->state_owns_pos = (fp->motion_id == ftCo_MS_Rebirth || fp->motion_id == ftCo_MS_RebirthWait);
        sn->floor_group = (sn->grounded && fp->coll_data.floor.index >= 0)
            ? sb_floor_key(rc, mpJointFromLine(fp->coll_data.floor.index)) : -1;
        sn->hitbox_count = 0;
        for (int h = 0; h < SB_MAX_HITBOXES; h++) {
            const HitCapsule* hc = &fp->x914[h];
            if (hc->state != HitCapsule_Disabled) {
                SbHitboxSnapshot* hb = &sn->hitboxes[sn->hitbox_count++];
                hb->x = hc->x4C.x; /* the hitbox's world position (b_offset is relative to its bone) */
                hb->y = hc->x4C.y;
                hb->prev_x = hc->x58.x; /* last frame's: the hitbox sweeps from there */
                hb->prev_y = hc->x58.y;
                /* the radius the game uses: scale times the fighter's size, unless flagged absolute */
                hb->radius = hc->x43_b1 ? hc->scale : hc->scale * fp->x34_scale.y;
                hb->damage = hc->damage;
                hb->angle = hc->kb_angle;
                hb->kbg = (int32_t)hc->x24;
                hb->bkb = (int32_t)hc->x2C;
                hb->index = (uint8_t)h;
            }
        }
        sn->slot = sb_fighter_slot(fp);
        sn->port = fp->player_idx;
        /* on a ledge: CliffCatch through CliffJumpQuick2, the twelve ledge states (Crumble Tiles' crumble_tiles.c) */
        sn->on_ledge = fp->motion_id >= ftCo_MS_CliffCatch && fp->motion_id <= ftCo_MS_CliffCatch + 11;
        sn->facing = fp->facing_dir;
        sn->weight = fp->co_attrs.weight;         /* seesaws: weight x distance tips them */
        sn->vel_y = fp->self_vel.y;               /* and the speed a fighter lands with */
        sn->idle = fp->motion_id == ftCo_MS_Wait; /* standing still slides downhill */
        sn->vel_x = sn->grounded ? fp->gr_vel : fp->self_vel.x;
        sn->mid_y = fp->cur_pos.y + fp->coll_data.ecb.top.y * 0.5f; /* the ECB's top is relative to its feet */
        sn->damaged = fp->motion_id >= ftCo_MS_DamageHi1 && fp->motion_id <= ftCo_MS_DamageFlyRoll;
        /* dead or reviving, on a ledge, grabbing or grabbed (the old stages' stateOwnsPosition) */
        sn->busy = fp->motion_id <= ftCo_MS_RebirthWait || sn->on_ledge || fp->victim_gobj || fp->x1A5C;
        sn->jumps_used = fp->x1968_jumpsUsed;
        sn->jumps_max = (uint8_t)(fp->co_attrs.max_jumps > 0 && fp->co_attrs.max_jumps < 255 ? fp->co_attrs.max_jumps : 2);
        sn->pressed = (uint32_t)fp->input.pressed_buttons;
        sn->stick_x = fp->input.lstick[0].x;
        sn->stick_y = fp->input.lstick[0].y;
        sn->percent = fp->dmg.x1830_percent;
        sn->motion = (uint16_t)(fp->motion_id >= 0 && fp->motion_id < 0xFFFF ? fp->motion_id : 0xFFFF);
        sn->kb_vel_y = fp->x8c_kb_vel.y; /* a meteor slams into Crater Field's ground */
        sn->held = (uint32_t)fp->input.held_buttons[0];
        sn->shield = fp->x221B_b0 && fp->shield_hit.bone;
        sn->shield_x = sn->shield_y = sn->shield_r = 0.0f;
        if (sn->shield) {
            HSD_JObj* sb = fp->shield_hit.bone;
            sn->shield_r = sb_bone_scale(sb); /* the bubble joint is scaled to the shield's radius */
            sn->shield_x = sb->mtx[0][3];
            sn->shield_y = sb->mtx[1][3];
        }
    }
    sb_step_frame(&rc->state, snaps, nf, &k_host_ops, rc);
}

/* ---- Stage Builder sessions ----
 * The Melee Unlocked Stage Builder fork adds a Stage Builder row to VS Mode (its mnmain.c patch): picking it starts a
 * session, the character select then goes straight to the session stage (no stage select, through
 * mu_test_vs_stage), the match is a time match with no clock, which one player can start (gm_80167BC8, mncharsel.c), and the editor opens as it starts.
 * Going back to the menus ends the session. The session stage is a stage installed in another slot when
 * SB_SESSION_STAGE names one (mu_export.py --install --slot), else the host of the stage the editor saved
 * (SB_INGAME_STAGE: its host's stage id, sb_editor_host_stage), so the Host row and a loaded stage take effect on the next
 * session; else the id in SB_SESSION_STAGE, else Battlefield. */
#define SB_SESSION_STAGE "Mods/StageBuilder/session_stage.txt"
#define SB_SESSION_DEFAULT_STAGE 31

void sb_session_begin(void) { s_session = 1; }
void sb_session_end(void) { s_session = 0; s_play_path[0] = '\0'; } /* back in the menus: no custom stage either */
int sb_session_active(void) { return s_session; }

/* The saved stage's host as an external stage id, or -1. "host" is written near the top (sb_editor_save_json). */
int sb_base_installed(int stage); /* stagebuilder_fork/sb_base.c */
static int sb_saved_stage_host(void) {
    char buf[1024];
    static const char key[] = "\"host\"";
    if (sb_read_text_file(SB_INGAME_STAGE, buf, sizeof(buf)) <= 0) return -1;
    for (const char* c = buf; *c; c++) {
        size_t k = 0;
        while (key[k] && c[k] == key[k]) k++;
        if (key[k]) continue;
        c += k;
        while (*c == ' ' || *c == ':' || *c == '\t' || *c == '\n' || *c == '\r') c++;
        if (*c != '"') return -1;
        c++;
        for (unsigned h = 0; h < SB_HOST_COUNT; h++) {
            const char* name = sb_editor_host_key(h);
            const size_t n = strlen(name);
            if (strncmp(c, name, n) == 0 && c[n] == '"') {
                /* its base stage was removed since: Battlefield */
                return sb_base_installed(sb_editor_host_stage(h)) ? sb_editor_host_stage(h) : 31;
            }
        }
        return -1;
    }
    return -1;
}

int sb_session_stage(void) {
    char buf[16];
    int n = 0, digits = 0;
    int installed = -1, saved = sb_saved_stage_host();
    if (sb_read_text_file(SB_SESSION_STAGE, buf, sizeof(buf)) > 0) {
        for (const char* c = buf; *c >= '0' && *c <= '9' && n <= 1023; c++, digits++) n = n * 10 + (*c - '0');
        if (digits && n <= 1023) installed = n;
    }
    /* A stage installed in another stage's slot (mu_export.py --install --slot) is played there; otherwise the host
     * the editor saved wins over an older 31 or 32 in the file. (Only mu_export.py writes the file, so 28, 8, 2 or 3
     * there is a stage installed in that slot, not the Dream Land, Yoshi's Story, Fountain or Stadium host.) */
    if (installed >= 0 && installed != 31 && installed != 32) return installed;
    if (saved > 0) return saved;
    return installed >= 0 ? installed : SB_SESSION_DEFAULT_STAGE;
}

/* The stage's own camera limits and blast zone (the doc's), over whatever the host's points gave: the baked base
 * stage can come up without them ("use dummy CamRange / DeadRange"), which leaves a tight camera. Runs after the
 * ground's OnInit computed them (both are kept relative to the camera offset, as ground.c stores them). A doc
 * whose ranges are not sane (camera outside the blast zone, inverted, absurd) keeps the host's. */
static void sb_apply_doc_ranges(const SbEdDoc* d) {
    const float* c = d->camera; /* left, right, top, bottom */
    const float* b = d->blast;
    for (int i = 0; i < 4; i++) {
        if (!(c[i] > -2000.0f && c[i] < 2000.0f) || !(b[i] > -2000.0f && b[i] < 2000.0f)) return;
    }
    if (!(c[0] < c[1] && c[3] < c[2] && b[0] < b[1] && b[3] < b[2])) return;
    if (c[0] < b[0] || c[1] > b[1] || c[2] > b[2] || c[3] < b[3]) return;
    StageCameraInfo* ci = &stage_info.cam_info;
    const float ox = ci->cam_x_offset, oy = ci->cam_y_offset;
    ci->cam_bounds.left = c[0] - ox;
    ci->cam_bounds.right = c[1] - ox;
    ci->cam_bounds.top = c[2] - oy;
    ci->cam_bounds.bottom = c[3] - oy;
    stage_info.blast_zone.left = b[0] - ox;
    stage_info.blast_zone.right = b[1] - ox;
    stage_info.blast_zone.top = b[2] - oy;
    stage_info.blast_zone.bottom = b[3] - oy;
    OSReport("sb_attach: camera %d..%d x %d..%d, blast %d..%d x %d..%d (the stage's)\n", (int)c[0], (int)c[1],
             (int)c[3], (int)c[2], (int)b[0], (int)b[1], (int)b[3], (int)b[2]);
}

static void sb_attach_common(int mover_map_id, int host, unsigned flags, bool always_attach) {
    s_view_flipped = false; /* a new match: its camera starts the right way up */
    HSD_Archive* archive = grDatFiles_801C6330(0)->unk0;
    const uint8_t* sbb = archive ? (const uint8_t*)HSD_ArchiveGetPublicAddress(archive, "sb_behaviours") : NULL;
    if (!always_attach && !sbb && !s_session && !s_play_path[0]) {
        int stage = -1, kind[6], cpu[6], level[6], costume[6];
        extern int mu_match_request(int* stage, int* kind, int* cpu, int* level, int* costume, int count);
        if (!mu_match_request(&stage, kind, cpu, level, costume, 6)) return;
    }

    HSD_GObj* ctrl = GObj_Create(HSD_GOBJ_CLASS_STAGE, 5, 0);
    if (!ctrl) return;
    SbRuntimeCtx* rc = (SbRuntimeCtx*)HSD_MemAlloc(sizeof(SbRuntimeCtx));
    if (!rc) return;
    memset(rc, 0, sizeof(*rc));
    rc->text_canvas = -1;
    s_hud_rc = NULL; /* the previous match's text box went with its scene */
    rc->live_pool_base = SB_NO_INDEX;
    rc->tri_pool_base = SB_NO_INDEX;
    rc->cursor_jobj_idx = SB_NO_INDEX;
    rc->pool_group_base = SB_NO_INDEX;
    for (uint16_t i = 0; i < SB_POOL_MAX_SLOTS; i++) rc->slot_owner[i] = SB_POOL_NO_OWNER;
    for (uint16_t i = 0; i < SB_POOL_MAX_OUTLINES; i++) rc->outline_owner[i] = SB_POOL_NO_OWNER;
    for (int k = 0; k < SB_PEND_ICONS; k++) rc->icon_shape[k] = SB_POOL_NO_OWNER;
    if (s_play_path[0]) {
        char err[48];
        rc->play = true;
        sb_editor_init(&rc->editor, "Custom stage");
        if (sb_editor_import_sbstage(&rc->editor, s_play_path, err, sizeof(err)) != 0) {
            OSReport("sb_attach: custom stage %s not loaded: %s\n", s_play_path, err);
            sb_editor_init(&rc->editor, "Custom stage");
            sb_editor_load_preset(&rc->editor, SB_PRESET_STARTER); /* ground to stand on */
        }
    } else if (sb_editor_load_json(&rc->editor, SB_INGAME_STAGE) < 0) {
        sb_editor_init(&rc->editor, "Stage Builder");
        /* A first session on the editor's base stage (no shapes of its own): start from the starter template so
         * there is ground under the spawn points. */
        if (s_session) sb_editor_load_preset(&rc->editor, SB_PRESET_STARTER);
    }
    bool baked_loaded = !rc->play && sb_editor_load_baked(&rc->editor, SB_BASE_STAGE) > 0;
    if (rc->play || s_session) sb_apply_doc_ranges(&rc->editor.doc);
    rc->run_host = (uint8_t)((unsigned)host % SB_HOST_COUNT);
    rc->sync_mover = (flags & SB_ATTACH_SYNC) ? 1u : 0u;

    /* Locate the mover map gobj (6 on Battlefield, 3 on Final Destination).
     * Ground_GetStageGObj creates stage GObjs on p_link 5 (NOT 3). */
    for (HSD_GObj* g = HSD_GObjPLinkHead[5]; g != NULL; g = g->next) {
        if (g == ctrl || g->classifier != HSD_GOBJ_CLASS_STAGE || g->user_data_kind != 3) continue;
        Ground* gp = GET_GROUND(g);
        if (gp && gp->map_id == mover_map_id) { rc->mover_gobj = g; break; }
    }
    if (rc->mover_gobj && (flags & SB_ATTACH_BIND)) {
        /* A host whose code never binds this gobj's collision links: bind them here (as Ground_JObjInline1). */
        Ground_InitMapColl(GET_JOBJ(rc->mover_gobj), mover_map_id);
    }
    if (rc->mover_gobj) {
        /* hsdtool ends map gobj 6/3 with [box slots][triangle slots][cursor][palette][info]; the info joint's
         * translation is (box slots, triangle slots, 2). Bakes from before the palette end with
         * [box][tri][cursor][info] and z = 1: those still work, with checker textures. */
        uint16_t nj = sb_count_joints(rc->mover_gobj);
        HSD_JObj* info = nj >= 3u ? sb_get_joint(rc->mover_gobj, (uint16_t)(nj - 1u)) : NULL;
        if (info) {
            float bx = info->translate.x, ty = info->translate.y, tz = info->translate.z;
            uint16_t nb = (uint16_t)(bx + 0.5f), nt = (uint16_t)(ty + 0.5f);
            /* joints after the cursor: z = 2, 3 the palette; z = 4 the palette and the outlines joint */
            uint16_t extra = (tz > 3.5f && tz < 4.5f) ? 2u : (tz > 1.5f && tz < 3.5f) ? 1u : 0u;
            if (tz > 2.5f && tz < 4.5f && info->scale.x >= 0.5f) {
                rc->pool_group_base = (uint16_t)(info->scale.x + 0.5f); /* scale x = box slot 0's group */
            }
            if (tz > 3.5f && tz < 4.5f) {
                uint16_t no = (uint16_t)(info->scale.y + 0.5f), nv = (uint16_t)(info->scale.z + 0.5f);
                if (no <= SB_POOL_MAX_OUTLINES && nv >= 3u && nv <= SB_POOL_MAX_OUTLINE_VERTS) {
                    rc->live.outlines = (uint8_t)no;
                    rc->live.outline_verts = (uint8_t)nv;
                }
            }
            if (tz > 0.5f && tz < 4.5f && nb <= SB_POOL_MAX_SLOTS && nt <= SB_POOL_MAX_SLOTS &&
                nj >= (uint16_t)(1u + nb + nt + 2u + extra)) {
                rc->box_slots = nb;
                rc->tri_slots = nt;
                rc->cursor_jobj_idx = (uint16_t)(nj - 2u - extra);
                rc->tri_pool_base = (uint16_t)(rc->cursor_jobj_idx - nt);
                rc->live_pool_base = (uint16_t)(rc->tri_pool_base - nb);
                for (uint16_t i = 0; i < nb; i++) rc->box_j[i] = sb_get_joint(rc->mover_gobj, (uint16_t)(rc->live_pool_base + i));
                for (uint16_t i = 0; i < nt; i++) rc->tri_j[i] = sb_get_joint(rc->mover_gobj, (uint16_t)(rc->tri_pool_base + i));
                HSD_JObj* pal = extra ? sb_get_joint(rc->mover_gobj, (uint16_t)(nj - 1u - extra)) : NULL;
                if (pal && !(pal->flags & (JOBJ_PTCL | JOBJ_SPLINE))) {
                    int t = 0;
                    for (HSD_DObj* d = pal->u.dobj; d != NULL && t < SB_TEXTURES; d = d->next, t++) {
                        rc->palette[t] = (d->mobj && d->mobj->tobj) ? d->mobj->tobj->imagedesc : NULL;
                    }
                }
            }
        }
        OSReport("sb_attach: mover_gobj=%p joints=%u boxes=%u@%u tris=%u@%u cursor=%u palette=%s\n",
                 (void*)rc->mover_gobj, (unsigned)nj, (unsigned)rc->box_slots, (unsigned)rc->live_pool_base,
                 (unsigned)rc->tri_slots, (unsigned)rc->tri_pool_base, (unsigned)rc->cursor_jobj_idx,
                 rc->palette[0] ? "yes" : "no");
        OSReport("sb_attach: pool groups from %u, outlines %u x %u\n", (unsigned)rc->pool_group_base,
                 (unsigned)rc->live.outlines, (unsigned)rc->live.outline_verts);
    } else {
        OSReport("sb_attach: mover_gobj NOT FOUND (map_id=%d)\n", mover_map_id);
    }

    /* The baked stage's shapes join the editor when base_stage.json describes the stage that was loaded: map gobj
     * 0's layout joint holds one DObj per static shape, map gobj 6 a joint pair per mover. */
    if (baked_loaded) {
        HSD_GObj* g0 = NULL;
        for (HSD_GObj* g = HSD_GObjPLinkHead[5]; g != NULL; g = g->next) {
            if (g == ctrl || g->classifier != HSD_GOBJ_CLASS_STAGE || g->user_data_kind != 3) continue;
            Ground* gp = GET_GROUND(g);
            if (gp && gp->map_id == 0) { g0 = g; break; }
        }
        /* The gobj's JObj is the ground's scale joint (gr/ground.c Ground_GetStageGObj, HSD_JObjAddNext): the file's
         * root is its child, and the layout joint the root's first child. */
        HSD_JObj* scaler = g0 ? GET_JOBJ(g0) : NULL;
        HSD_JObj* root = scaler ? scaler->child : NULL;
        HSD_JObj* layout = root ? root->child : NULL;
        uint16_t nd = 0;
        if (layout && !(layout->flags & (JOBJ_PTCL | JOBJ_SPLINE)))
            for (HSD_DObj* d = layout->u.dobj; d != NULL; d = d->next) {
                if (nd < SB_ED_MAX_SHAPES) rc->baked_dobj[nd] = d;
                nd++;
            }
        uint16_t nj = rc->mover_gobj ? sb_count_joints(rc->mover_gobj) : 0u;
        bool ok = rc->editor.baked_static == (rc->editor.baked_static ? nd : 0u) && rc->editor.baked_static <= SB_ED_MAX_SHAPES &&
                  (uint32_t)nj >= 1u + 2u * rc->editor.baked_movers;
        for (uint16_t b = 0; ok && b < rc->editor.baked_count; b++) {
            const int16_t* ref = rc->editor.baked_ref[b];
            if (ref[1] >= (int)rc->editor.baked_static || ref[2] >= (int)rc->editor.baked_movers) ok = false;
            if (rc->pool_group_base != SB_NO_INDEX && ref[0] >= (int)rc->pool_group_base) ok = false;
        }
        if (!ok) {
            OSReport("sb_attach: base_stage.json is not the loaded stage (%u DObjs, %u joints): baked shapes stay as baked\n",
                     (unsigned)nd, (unsigned)nj);
            rc->editor.baked_count = 0;
        }
        if (!sb_editor_adopt_baked(&rc->editor)) rc->editor.baked_count = 0;
        OSReport("sb_attach: %u baked shapes editable\n", (unsigned)rc->editor.baked_count);
    }
    if (!rc->editor.baked_count) {
        for (uint16_t i = 0; i < rc->editor.doc.shape_count; i++) rc->editor.doc.shapes[i].baked = 0;
    }
    rc->saved_hash = sb_doc_hash(&rc->editor.doc); /* as loaded: nothing to write until it changes */

    uint8_t sbb_buf[4096];
    int nsbb = rc->editor.baked_count ? sb_editor_build_sbb2(&rc->editor, sbb_buf, sizeof(sbb_buf)) : -1;
    if (nsbb > 0) {
        /* the editor holds the whole stage: its table has the baked effects (on their baked groups and joints
         * while unchanged), the changed ones and the objects */
        sb_load_table(&rc->state, sbb_buf, (uint32_t)nsbb);
    } else if (sbb) {
        sb_load_table(&rc->state, sbb, 0x10000u);
    }
    if (rc->play) rc->editor.active = true; /* left on the first frame (sb_proc) */
    if (s_session) {
        /* A Stage Builder session starts in the editor. With no live pool (a stage the Stage Builder did not bake)
         * shapes cannot be drawn here: say how to get one. */
        rc->editor.active = true;
        if (!rc->box_slots) sb_export_message(rc, "No editor pool: see Mods/StageBuilder/base", NULL);
    }
    GObj_InitUserData(ctrl, 0, HSD_Free, rc);
    HSD_GObj_SetupProc(ctrl, sb_proc, 4);
    /* Pendulums hit fighters through the game's stage hazard check. It has one slot, which Battlefield's and Final
     * Destination's code leave free; registered for every match, it does nothing without a pendulum. */
    s_pend_rc = rc;
    if (rc->mover_gobj && ft_804D6570 == 0) ftCo_800C07F8((Ground_GObj*)rc->mover_gobj, 1, (void*)sb_pend_device);
}

void sb_attach_runtime(int mover_map_id) {
    /* Battlefield's mover gobj is 6, Final Destination's 3; both hosts' code binds and re-syncs its collision. */
    sb_attach_common(mover_map_id, mover_map_id == 3 ? SB_HOST_FINAL_DESTINATION : SB_HOST_BATTLEFIELD, 0u, false);
}

void sb_attach_runtime_host(int mover_map_id, int host, unsigned flags) {
    sb_attach_common(mover_map_id, host, flags, false);
}

static void sb_on_init(void) {
    /* Create all map gobjs with plain collision + animation (same pattern as template106.c). */
    const int count = mu_gr_map_count();
    for (int i = 0; i < count; i++) {
        mu_gr_map_create_plain(i);
    }
    mu_gr_wind_gobj();
    Ground_801C39C0();
    Ground_801C3BB4();
    sb_attach_common(6, SB_HOST_BATTLEFIELD, 0u, true);
}

const MuGrStage mu_gr_stagebuilder = { .name = "Stage Builder", .file = "GrNBa.dat", .map_gobjs = NULL, .on_init = sb_on_init, .on_demo_init = mu_gr_demo_nop, .on_load = mu_gr_event_nop, .on_start = mu_gr_event_nop, .callback4 = mu_gr_false, .on_touch_line = mu_gr_no_touch_line, .on_check_shadow_render = mu_gr_shadow_always, .flags = MU_GR_READY };

#endif /* MU_NATIVE */
