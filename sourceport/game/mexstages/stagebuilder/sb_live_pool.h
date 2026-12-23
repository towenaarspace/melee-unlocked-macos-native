#ifndef SB_LIVE_POOL_H
#define SB_LIVE_POOL_H

#include "sb_editor.h"

/*
 * Deterministic live geometry & collision pool synchronizer for in-match playtesting.
 *
 * Maps the editor's shapes onto pre-allocated mover/pool joints and collision groups so shapes
 * placed or moved in the in-game editor update live without restarting. A polygon takes one
 * slot per edge, and a polygon being drawn shows a marker per corner plus its edges. Returns
 * the number of slots used.
 */

typedef struct SbLivePoolOps {
    void (*set_slot_transform)(void* ctx, uint16_t slot, float x, float y, float w, float h, float rot_rad, bool visible);
    void (*set_slot_coll_enabled)(void* ctx, uint16_t slot, bool enabled);
    void (*set_cursor_pos)(void* ctx, uint8_t port, float x, float y, bool visible);
    /* Triangle slots: a unit right triangle (corner at the origin, legs along +x and +y) scaled by (sx, sy),
     * rotated by rot_rad about its corner and moved to (x, y). Drawn only, never solid. */
    void (*set_tri_transform)(void* ctx, uint16_t slot, float x, float y, float sx, float sy, float rot_rad, bool visible);
    /* The texture (0..15, stagedoc TEXTURES order) a visible slot shows; tri = false for box slots. */
    void (*set_slot_texture)(void* ctx, bool tri, uint16_t slot, uint8_t texture);
    /* Which shape (index in ed->doc.shapes) a box slot belongs to, SB_POOL_NO_OWNER for drafts, markers and
     * unused slots: the host maps a fighter's floor back to the shape for its effect (bounce, conveyor...). */
    void (*set_slot_owner)(void* ctx, uint16_t slot, uint16_t shape);
    /* A visible slot's depth offset and depth (world units towards / away from the camera; the pool's unit
     * cube and prisms are 12 deep). */
    void (*set_slot_depth)(void* ctx, bool tri, uint16_t slot, float z, float depth);
    /* Outline collision: outline idx gets m corners (xy[2 * i], xy[2 * i + 1]), clockwise, every edge longer than
     * zero, for shape `shape`; visible = false parks it (shape SB_POOL_NO_OWNER). Solid circles, wedges and
     * polygons use one while any is free, so their edges join as one linked loop; otherwise edge bars. */
    void (*set_outline)(void* ctx, uint8_t idx, const float* xy, uint8_t m, uint16_t shape, bool visible);
    /* Whether the lines of box slot idx (outline = false) or outline loop idx (outline = true) are ledges: true for
     * the slots and loop of a solid shape of any type with ledges on (SB_SHAPE_LEDGES), and the ledge stubs of a
     * "solid from below" one, false for everything else, unused
     * slots included. As baked (stagebuilder/bake.py), every line of the shape is marked; the game grabs at the
     * ends of the floors among them. */
    void (*set_ledges)(void* ctx, bool outline, uint16_t idx, bool ledges);
    /* Which of the lines of box slot idx (outline = false) or outline loop idx (outline = true) collide, as an
     * SbSolidity: SB_SOLID_FULL every line; SB_SOLID_PLATFORM the floors only, which can be dropped through;
     * SB_SOLID_ABOVE the floors only, no drop-through; SB_SOLID_BELOW the ceilings only; SB_SOLID_TOPBOTTOM floors and ceilings. Floor or ceiling is the
     * line's direction as the game sorts it (stagebuilder/bake.py line_kind), so it follows a turning slot.
     * Unused slots and loops get SB_SOLID_FULL. Set together with set_ledges. */
    void (*set_one_way)(void* ctx, bool outline, uint16_t idx, uint8_t solidity);
    /* A visible slot's colour over its texture: 0 the plain material, else 0x01RRGGBB (SbPoolLive.tint). */
    void (*set_slot_tint)(void* ctx, bool tri, uint16_t slot, uint32_t rgb);
    /* Whether a triangle slot is the second half of a rectangle: its texture is turned half way round from the far
     * corner, so it goes on from the first half's without a seam along the diagonal. */
    void (*set_tri_far_half)(void* ctx, uint16_t slot, bool far_half);
} SbLivePoolOps;

#define SB_POOL_NO_OWNER 0xFFFFu

/* Playtest state of the shapes' effects, from the host: a hidden shape (crumbled or broken) takes no slots,
 * and an offset moves a shape (a crumbling shape shakes, then falls). */
typedef struct SbPoolLive {
    uint32_t frame;                        /* playtest frame, for move and spin */
    uint64_t hidden;                       /* bit i: shape i is gone */
    float    offset[SB_ED_MAX_SHAPES][2];  /* per-shape x, y offset */
    uint8_t  outlines;                     /* outline collision loops the host has (0: edge bars only) */
    uint8_t  outline_verts;                /* corners per outline loop (at most SB_POOL_MAX_OUTLINE_VERTS) */
    float    angle[SB_ED_MAX_SHAPES];      /* pendulum shapes: radians turned about the pivot (counter-clockwise); seesaws and bridge planks: about their centre */
    uint32_t tint[SB_ED_MAX_SHAPES];       /* 0, or 0x01RRGGBB: a pendulum's owner colour on the shape (not its rope),
                                            * or a worn crumble's darkening */
    uint64_t ghost;                        /* bit i: shape i is drawn but collides with nothing (a worn crumble falling) */
    /* Appended. */
    float    scale_x[SB_ED_MAX_SHAPES];    /* 0 or 1: as drawn; else the shape's width times this about its centre (a
                                            * worn crumble unfolding, a bridge plank stretched between its nodes) */
    uint16_t counter[SB_ED_MAX_SHAPES];    /* 0, or a countdown under it (SB_COUNTER_*: a worn crumble's tenths, a topple's) */
} SbPoolLive;

#define SB_POOL_Z_STEP         0.05f       /* each shape sits this much in front of the one before it, so two at the same
                                            * depth never flicker through each other (bake.py's Z_STEP) */
/* The numbers under worn crumbles, topples and the gravity orb: off. They float loose in the stage and land behind
 * the damage display; a worn tile still darkens and the orb still takes its owner's colour. */
#ifndef SB_POOL_SHOW_COUNTERS
#define SB_POOL_SHOW_COUNTERS  0
#endif
#define SB_POOL_ROPE_DEPTH     3.0f        /* a hanging shape's rope: thin, so it ends inside the shape */
#define SB_POOL_COUNTER_GAP    7.5f        /* a countdown's middle sits this far below its shape (Crumble Tiles) */
#define SB_POOL_COUNTER_H      7.0f        /* digit height, width and stroke */
#define SB_POOL_COUNTER_W      4.0f
#define SB_POOL_COUNTER_T      1.1f
#define SB_POOL_COUNTER_TINT   0x01FFE66Eu /* yellow, on the white texture */
#define SB_POOL_COUNTER_WHITE  0x01F5F5F5u /* SB_COUNTER_WHITE (a standing topple's damage left) */
#define SB_POOL_COUNTER_AMBER  0x01FFBE3Cu /* SB_COUNTER_AMBER (a fallen topple's seconds) */
#define SB_POOL_COUNTER_TEXTURE 10u
#define SB_POOL_RAIL_HEIGHT    7.5f        /* a bridge plank's rope rail runs this far above its top, */
#define SB_POOL_RAIL_T         0.8f        /* this thick, with a post of the same width at its left end */

#define SB_POOL_MAX_OUTLINE_VERTS 32u

#define SB_POOL_EDIT_TEXTURE 9u     /* checker: polygon drafts and corner markers */
#define SB_POOL_FLIPPER_TEXTURE 5u  /* metal: flipper markers while editing */
#define SB_POOL_ITEM_TEXTURE 7u     /* lava: item spawner markers while editing */
#define SB_POOL_OBJECT_MARKER 8.0f
#define SB_POOL_ROPE_TEXTURE 4u     /* wood: the rope of a swing or pendulum, from its pivot to its centre */
#define SB_POOL_ROPE_WIDTH 1.5f  /* marker half-size, matching the editor's 10-unit grab box */

/* Box slots only (no fills): kept for hosts without triangle slots. */
SB_API uint16_t sb_live_pool_sync(const SbEditor* ed, uint16_t pool_capacity,
                                  const SbLivePoolOps* ops, void* ctx);

/* Box slots carry collision: solid and platform boxes, slabs and circles take one, and every edge of a solid
 * wedge or polygon takes one (a thin bar; a one-way shape only takes bars for the edges that collide). Triangle slots fill wedges, polygons (ear clipped) and decoration
 * boxes. Returns box slots used; *tris_used (optional) gets triangle slots used. */
SB_API uint16_t sb_live_pool_sync2(const SbEditor* ed, uint16_t box_capacity, uint16_t tri_capacity,
                                   const SbLivePoolOps* ops, void* ctx, uint16_t* tris_used);

/* Like sb_live_pool_sync2, at a match frame: in playtest, shapes with a move or spin effect are drawn (and
 * collide) where the baked joint animation would put them: move eases out to (dx, dy) and back each period,
 * spin turns once per period (default periods 240 and 360 frames, as stagebuilder/bake.py). Circles are the
 * baker's 16-gon. */
SB_API uint16_t sb_live_pool_sync_frame(const SbEditor* ed, uint16_t box_capacity, uint16_t tri_capacity,
                                        const SbLivePoolOps* ops, void* ctx, uint16_t* tris_used, uint32_t frame);

/* Like sb_live_pool_sync_frame, with the effects' playtest state (NULL: none). */
SB_API uint16_t sb_live_pool_sync_live(const SbEditor* ed, uint16_t box_capacity, uint16_t tri_capacity,
                                       const SbLivePoolOps* ops, void* ctx, uint16_t* tris_used, const SbPoolLive* live);

#endif /* SB_LIVE_POOL_H */
