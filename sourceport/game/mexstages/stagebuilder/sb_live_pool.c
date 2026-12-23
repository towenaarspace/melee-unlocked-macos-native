#include "sb_live_pool.h"
#include "gr_stagebuilder.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

/*
 * Each box slot is a unit cube that the host scales, rotates and moves, with a dynamic unit-square collision
 * group linked to it; each triangle slot is a unit right-triangle prism with no collision. Any triangle splits
 * into two right triangles at the foot of the altitude onto its longest side, and a right triangle is the unit
 * one scaled by its legs and rotated, so wedges, polygon fills and decoration boxes are drawn from triangle
 * slots. While editing, every joined player's polygon draft is drawn first (a marker per corner, a bar per
 * edge and one to the cursor) so corners stay visible.
 */

#define SB_POOL_EDGE_THICKNESS 1.5f  /* polygon draft edges */
#define SB_POOL_SOLID_EDGE     4.0f  /* collision bars of solid circles, wedges and polygons */
#define SB_POOL_DRAFT_DEPTH    12.0f
#define SB_POOL_CORNER_SIZE    4.0f
#define SB_POOL_DEG2RAD        (3.14159265f / 180.0f)

typedef struct PoolWriter {
    const SbLivePoolOps* ops;
    void* ctx;
    uint16_t box_cap, box_used;
    uint16_t tri_cap, tri_used;
    uint8_t texture; /* texture of the shape being written */
    uint16_t owner;  /* shape index of the slots being written (SB_POOL_NO_OWNER: drafts, markers) */
    float z, depth;  /* the shape's depth offset and depth (towards / away from the camera) */
    uint8_t outline_cap, outline_used, outline_verts;
    bool ledges;     /* the shape being written is solid (any type) with ledges on */
    uint8_t solidity; /* SbSolidity of the shape being written (SB_SOLID_FULL for drafts and markers) */
    uint32_t tint;    /* colour of the slots being written (0: the plain material) */
    bool far_half;   /* the triangle being written is a rectangle's second half */
    float lift;      /* the shape's place in the order, as a step towards the camera (SB_POOL_Z_STEP) */
} PoolWriter;

static void put_one_way(PoolWriter* pw, bool outline, uint16_t idx, bool coll) {
    if (pw->ops->set_one_way) pw->ops->set_one_way(pw->ctx, outline, idx, coll ? pw->solidity : (uint8_t)SB_SOLID_FULL);
}

/* The kind of a clockwise loop's edge a -> b (stagebuilder/bake.py line_kind): 1 floor, 2 ceiling, 4/8 wall. */
static uint8_t edge_kind(float ax, float ay, float bx, float by) {
    float dx = bx - ax, dy = by - ay;
    if (dx > 0.0f) return dy / dx > 1.7320508f ? 8u : dy / dx < -1.7320508f ? 4u : 1u;
    if (dx < 0.0f) return dy / dx > 0.57735030f ? 4u : dy / dx < -0.57735030f ? 8u : 2u;
    return dy > 0.0f ? 8u : 4u;
}

/* Whether a one-way shape collides on an edge of this kind (always, for Solid). */
static bool edge_collides(uint8_t solidity, uint8_t kind) {
    if (solidity == SB_SOLID_PLATFORM || solidity == SB_SOLID_ABOVE) return kind == 1u;
    if (solidity == SB_SOLID_BELOW) return kind == 2u;
    if (solidity == SB_SOLID_TOPBOTTOM) return kind == 1u || kind == 2u;
    return true;
}

static void put_depth(PoolWriter* pw, bool tri, uint16_t slot) {
    if (pw->ops->set_slot_depth) pw->ops->set_slot_depth(pw->ctx, tri, slot, pw->z, pw->depth);
    if (pw->ops->set_slot_tint) pw->ops->set_slot_tint(pw->ctx, tri, slot, pw->tint);
}

static void put_block(PoolWriter* pw, float x, float y, float w, float h, float rot_rad, bool coll) {
    if (pw->box_used >= pw->box_cap) return;
    uint16_t slot = pw->box_used++;
    if (pw->ops->set_slot_transform) pw->ops->set_slot_transform(pw->ctx, slot, x, y, w, h, rot_rad, true);
    if (pw->ops->set_slot_texture) pw->ops->set_slot_texture(pw->ctx, false, slot, pw->texture);
    if (pw->ops->set_slot_coll_enabled) pw->ops->set_slot_coll_enabled(pw->ctx, slot, coll);
    if (pw->ops->set_slot_owner) pw->ops->set_slot_owner(pw->ctx, slot, pw->owner);
    if (pw->ops->set_ledges) pw->ops->set_ledges(pw->ctx, false, slot, pw->ledges && coll);
    put_one_way(pw, false, slot, coll);
    put_depth(pw, false, slot);
}

static void put_bar(PoolWriter* pw, float ax, float ay, float bx, float by, bool coll) {
    float dx = bx - ax, dy = by - ay;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 0.01f) return;
    put_block(pw, (ax + bx) * 0.5f, (ay + by) * 0.5f, len + SB_POOL_EDGE_THICKNESS, SB_POOL_EDGE_THICKNESS,
              atan2f(dy, dx), coll);
}

/* A right triangle with its right angle at (px, py) and legs u, v (perpendicular). */
static void put_right_tri(PoolWriter* pw, float px, float py, float ux, float uy, float vx, float vy) {
    if (pw->tri_used >= pw->tri_cap || !pw->ops->set_tri_transform) return;
    if (ux * vy - uy * vx < 0.0f) { /* the unit triangle's +y leg is 90 degrees counter-clockwise of its +x leg */
        float tx = ux, ty = uy;
        ux = vx; uy = vy; vx = tx; vy = ty;
    }
    float su = sqrtf(ux * ux + uy * uy), sv = sqrtf(vx * vx + vy * vy);
    if (su < 0.01f || sv < 0.01f) return;
    uint16_t slot = pw->tri_used++;
    pw->ops->set_tri_transform(pw->ctx, slot, px, py, su, sv, atan2f(uy, ux), true);
    if (pw->ops->set_tri_far_half) pw->ops->set_tri_far_half(pw->ctx, slot, pw->far_half);
    if (pw->ops->set_slot_texture) pw->ops->set_slot_texture(pw->ctx, true, slot, pw->texture);
    put_depth(pw, true, slot);
}

static void put_triangle(PoolWriter* pw, const float a[2], const float b[2], const float c[2]) {
    const float* p[3] = { a, b, c };
    int k = 0; /* k = the vertex opposite the longest side */
    float best = -1.0f;
    for (int i = 0; i < 3; i++) {
        const float* s0 = p[(i + 1) % 3];
        const float* s1 = p[(i + 2) % 3];
        float l = (s1[0] - s0[0]) * (s1[0] - s0[0]) + (s1[1] - s0[1]) * (s1[1] - s0[1]);
        if (l > best) { best = l; k = i; }
    }
    if (best < 1e-4f) return;
    const float* top = p[k];
    const float* s0 = p[(k + 1) % 3];
    const float* s1 = p[(k + 2) % 3];
    float ex = s1[0] - s0[0], ey = s1[1] - s0[1];
    float t = ((top[0] - s0[0]) * ex + (top[1] - s0[1]) * ey) / best;
    float hx = s0[0] + t * ex, hy = s0[1] + t * ey; /* foot of the altitude, inside the longest side */
    float ax = top[0] - hx, ay = top[1] - hy;
    put_right_tri(pw, hx, hy, s0[0] - hx, s0[1] - hy, ax, ay);
    put_right_tri(pw, hx, hy, s1[0] - hx, s1[1] - hy, ax, ay);
}

/* A rectangle with corners q[0..3] in order: two right triangles, at q[0] and q[2] (half what put_fill takes). */
static void put_rect(PoolWriter* pw, const float q[4][2]) {
    put_right_tri(pw, q[0][0], q[0][1], q[1][0] - q[0][0], q[1][1] - q[0][1], q[3][0] - q[0][0], q[3][1] - q[0][1]);
    pw->far_half = true;
    put_right_tri(pw, q[2][0], q[2][1], q[1][0] - q[2][0], q[1][1] - q[2][1], q[3][0] - q[2][0], q[3][1] - q[2][1]);
    pw->far_half = false;
}

static float tri_cross(const float a[2], const float b[2], const float c[2]) {
    return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
}

/* Ear clipping of a simple polygon (either winding). */
static void put_fill(PoolWriter* pw, const float pts[][2], uint8_t n) {
    if (n < 3u || n > SB_ED_MAX_POLY_PTS) return;
    uint8_t idx[SB_ED_MAX_POLY_PTS];
    float area = 0.0f;
    for (uint8_t i = 0; i < n; i++) {
        const float* p0 = pts[i];
        const float* p1 = pts[(i + 1u) % n];
        area += p0[0] * p1[1] - p1[0] * p0[1];
    }
    for (uint8_t i = 0; i < n; i++) idx[i] = area >= 0.0f ? i : (uint8_t)(n - 1u - i); /* counter-clockwise */
    uint8_t m = n;
    uint16_t guard = 0;
    while (m > 3u && guard++ < 512u) {
        bool clipped = false;
        for (uint8_t i = 0; i < m; i++) {
            const float* a = pts[idx[(i + m - 1u) % m]];
            const float* b = pts[idx[i]];
            const float* c = pts[idx[(i + 1u) % m]];
            if (tri_cross(a, b, c) <= 1e-5f) continue; /* reflex or flat */
            bool inside = false;
            for (uint8_t j = 0; j < m && !inside; j++) {
                const float* q = pts[idx[j]];
                if (q == a || q == b || q == c) continue;
                inside = tri_cross(a, b, q) >= 0.0f && tri_cross(b, c, q) >= 0.0f && tri_cross(c, a, q) >= 0.0f;
            }
            if (inside) continue;
            put_triangle(pw, a, b, c);
            for (uint8_t j = i; j + 1u < m; j++) idx[j] = idx[j + 1u];
            m--;
            clipped = true;
            break;
        }
        if (!clipped) break; /* degenerate input: draw what is left as a fan */
    }
    for (uint8_t i = 1; i + 1u < m; i++) put_triangle(pw, pts[idx[0]], pts[idx[i]], pts[idx[i + 1u]]);
}

static void put_draft(PoolWriter* pw, const SbPlayerState* pl) {
    uint8_t n = pl->poly_draft_n;
    if (n > SB_ED_MAX_POLY_PTS) n = SB_ED_MAX_POLY_PTS;
    for (uint8_t i = 0; i < n; i++) {
        put_block(pw, pl->poly_draft[i][0], pl->poly_draft[i][1], SB_POOL_CORNER_SIZE, SB_POOL_CORNER_SIZE, 0.0f, false);
    }
    for (uint8_t i = 1; i < n; i++) {
        put_bar(pw, pl->poly_draft[i - 1][0], pl->poly_draft[i - 1][1], pl->poly_draft[i][0], pl->poly_draft[i][1], false);
    }
    if (n > 0u) {
        put_bar(pw, pl->poly_draft[n - 1][0], pl->poly_draft[n - 1][1], pl->cursor_x, pl->cursor_y, false);
    }
}

/* A solid outline's collision: one bar per edge, exactly as long as the edge and set inside the shape, so its
 * outer face lies on the edge. Neighbouring bars' outer faces then meet at the corners with no lip or overlap
 * to catch a fighter walking from one edge onto the next; where bars overlap, it is inside the shape. */
static void put_outline_bars(PoolWriter* pw, const float pts[][2], uint8_t n, bool coll) {
    float area = 0.0f;
    for (uint8_t i = 0; i < n; i++) {
        uint8_t j = (uint8_t)((i + 1u) % n);
        area += pts[i][0] * pts[j][1] - pts[j][0] * pts[i][1];
    }
    float side = area >= 0.0f ? 1.0f : -1.0f; /* inward normal: left of each edge when counter-clockwise */
    float t = SB_POOL_SOLID_EDGE;
    for (uint8_t i = 0; i < n; i++) {
        uint8_t j = (uint8_t)((i + 1u) % n);
        float dx = pts[j][0] - pts[i][0], dy = pts[j][1] - pts[i][1];
        float len = sqrtf(dx * dx + dy * dy);
        if (len < 0.01f) continue;
        /* a one-way shape: only the edges that collide (as a clockwise loop's, so reversed when counter-clockwise) */
        uint8_t kind = side > 0.0f ? edge_kind(pts[j][0], pts[j][1], pts[i][0], pts[i][1])
                                   : edge_kind(pts[i][0], pts[i][1], pts[j][0], pts[j][1]);
        if (!edge_collides(pw->solidity, kind)) continue;
        float nx = -dy / len * side, ny = dx / len * side;
        float cx = (pts[i][0] + pts[j][0]) * 0.5f + nx * t * 0.5f;
        float cy = (pts[i][1] + pts[j][1]) * 0.5f + ny * t * 0.5f;
        put_block(pw, cx, cy, len, t, atan2f(dy, dx), coll);
    }
}

/* Drops corners where the outline doubles back on itself (a zero-area spike): its two edges would leave
 * collision bars on top of each other that catch a fighter walking over the corner (stagebuilder/bake.py
 * prune_spikes does the same for baked shapes). Returns the new corner count. */
static uint8_t prune_spikes(float pts[][2], uint8_t n) {
    bool changed = true;
    while (changed && n >= 3u) {
        changed = false;
        for (uint8_t i = 0; i < n; i++) {
            const float* a = pts[(i + n - 1u) % n];
            const float* b = pts[i];
            const float* c = pts[(i + 1u) % n];
            float ux = b[0] - a[0], uy = b[1] - a[1], vx = c[0] - b[0], vy = c[1] - b[1];
            float lu = sqrtf(ux * ux + uy * uy), lv = sqrtf(vx * vx + vy * vy);
            if (lu < 1e-3f || lv < 1e-3f || (fabsf(ux * vy - uy * vx) <= 1e-3f * lu * lv && ux * vx + uy * vy < 0.0f)) {
                for (uint8_t j = i; j + 1u < n; j++) { pts[j][0] = pts[j + 1u][0]; pts[j][1] = pts[j + 1u][1]; }
                n--;
                changed = true;
                break;
            }
        }
    }
    return n;
}

/* Whether a clockwise loop's edge a -> b is a floor (stagebuilder/bake.py line_kind: running right, no steeper
 * than 60 degrees). */
static bool loop_edge_is_floor(const float a[2], const float b[2]) {
    float dx = b[0] - a[0], dy = b[1] - a[1];
    return dx > 0.0f && fabsf(dy) <= dx * 1.7320508f;
}

/* A solid outline as one linked collision loop: clockwise, resampled to the loop's corner count by splitting
 * the longest edge until it fits. Walls and ceilings are split before floors, so a floor keeps its own two
 * corners (a ledge is grabbed at the end of a floor line, and walking on it crosses no extra seams). Returns
 * false when no loop is free or the outline has too many corners. */
static bool put_outline_loop(PoolWriter* pw, const float pts[][2], uint8_t n) {
    uint8_t m = pw->outline_verts;
    if (!pw->ops->set_outline || pw->outline_used >= pw->outline_cap || n < 3u || n > m ||
        m > SB_POOL_MAX_OUTLINE_VERTS) {
        return false;
    }
    float loop[SB_POOL_MAX_OUTLINE_VERTS][2];
    float area = 0.0f;
    for (uint8_t i = 0; i < n; i++) {
        uint8_t j = (uint8_t)((i + 1u) % n);
        area += pts[i][0] * pts[j][1] - pts[j][0] * pts[i][1];
    }
    for (uint8_t i = 0; i < n; i++) { /* clockwise, as the baker's loops */
        uint8_t k = area > 0.0f ? (uint8_t)(n - 1u - i) : i;
        loop[i][0] = pts[k][0];
        loop[i][1] = pts[k][1];
    }
    uint8_t c = n;
    while (c < m) {
        uint8_t best = 0;
        float bl = -1.0f;
        bool best_floor = true;
        for (uint8_t i = 0; i < c; i++) {
            uint8_t j = (uint8_t)((i + 1u) % c);
            float dx = loop[j][0] - loop[i][0], dy = loop[j][1] - loop[i][1];
            float l = dx * dx + dy * dy;
            bool floor = loop_edge_is_floor(loop[i], loop[j]);
            if ((best_floor && !floor) || (floor == best_floor && l > bl)) { bl = l; best = i; best_floor = floor; }
        }
        uint8_t j = (uint8_t)((best + 1u) % c);
        float mx = (loop[best][0] + loop[j][0]) * 0.5f, my = (loop[best][1] + loop[j][1]) * 0.5f;
        for (uint8_t k = c; k > best + 1u; k--) { loop[k][0] = loop[k - 1u][0]; loop[k][1] = loop[k - 1u][1]; }
        loop[best + 1u][0] = mx;
        loop[best + 1u][1] = my;
        c++;
    }
    if (pw->ops->set_ledges) pw->ops->set_ledges(pw->ctx, true, pw->outline_used, pw->ledges);
    put_one_way(pw, true, pw->outline_used, true);
    pw->ops->set_outline(pw->ctx, pw->outline_used++, &loop[0][0], m, pw->owner, true);
    return true;
}

/* A "solid from below" shape has no floor, and a ledge is the end of a floor: as baked (bake.py ledge_stubs), a
 * short drop-through floor at both ends of each run of floor-facing edges carries the ledge. Each is a thin box
 * slot under the run's straight line, its top face on it, colliding as a platform with ledges. */
#define SB_POOL_LEDGE_STUB 1.0f
#define SB_POOL_LEDGE_STUB_THICK 1.0f

static void put_stub(PoolWriter* pw, float ax, float ay, float bx, float by) {
    float dx = bx - ax, dy = by - ay, len = sqrtf(dx * dx + dy * dy);
    if (len < 1e-3f) return;
    float t = SB_POOL_LEDGE_STUB_THICK, nx = -dy / len, ny = dx / len; /* up: left of a left-to-right floor */
    put_block(pw, (ax + bx) * 0.5f - nx * t * 0.5f, (ay + by) * 0.5f - ny * t * 0.5f, len, t, atan2f(dy, dx), true);
}

static void put_ledge_stubs(PoolWriter* pw, const float pts[][2], uint8_t n) {
    if (n < 3u || n > SB_ED_MAX_POLY_PTS) return;
    float area = 0.0f;
    for (uint8_t i = 0; i < n; i++) {
        uint8_t j = (uint8_t)((i + 1u) % n);
        area += pts[i][0] * pts[j][1] - pts[j][0] * pts[i][1];
    }
    float cw[SB_ED_MAX_POLY_PTS][2];
    bool top[SB_ED_MAX_POLY_PTS];
    for (uint8_t i = 0; i < n; i++) {
        uint8_t k = area > 0.0f ? (uint8_t)(n - 1u - i) : i;
        cw[i][0] = pts[k][0];
        cw[i][1] = pts[k][1];
    }
    uint8_t ntop = 0;
    for (uint8_t i = 0; i < n; i++) {
        uint8_t j = (uint8_t)((i + 1u) % n);
        float dx = cw[j][0] - cw[i][0], dy = cw[j][1] - cw[i][1];
        top[i] = dx * dx + dy * dy >= 1e-8f && edge_kind(cw[i][0], cw[i][1], cw[j][0], cw[j][1]) == 1u;
        ntop += top[i] ? 1u : 0u;
    }
    if (ntop == 0u || ntop == n) return;
    uint8_t saved_sol = pw->solidity;
    bool saved_ledges = pw->ledges;
    pw->solidity = (uint8_t)SB_SOLID_PLATFORM;
    pw->ledges = true;
    for (uint8_t i = 0; i < n; i++) {
        if (!top[i] || top[(i + n - 1u) % n]) continue; /* i starts a run */
        uint8_t e = i;
        while (top[(e + 1u) % n]) e = (uint8_t)((e + 1u) % n);
        const float* a = cw[i];
        const float* b = cw[(e + 1u) % n];
        float dx = b[0] - a[0], dy = b[1] - a[1], d = sqrtf(dx * dx + dy * dy);
        if (d < 1e-3f) continue;
        float L = d * 0.5f < SB_POOL_LEDGE_STUB ? d * 0.5f : SB_POOL_LEDGE_STUB;
        float ux = dx / d * L, uy = dy / d * L;
        put_stub(pw, a[0], a[1], a[0] + ux, a[1] + uy);
        put_stub(pw, b[0] - ux, b[1] - uy, b[0], b[1]);
    }
    pw->solidity = saved_sol;
    pw->ledges = saved_ledges;
}

/* Where a move/spin/swing shape is at this frame of playtest (bake.py / Bake.cs MoverAnim); a pendulum is turned
 * about its pivot by the angle its behaviour reached (pend_angle). */
static void animate(const SbEdShape* s, uint32_t frame, float pend_angle, float* x, float* y, float* rot) {
    if (s->behav_kind == SB_BH_SWING || s->behav_kind == SB_BH_PENDULUM) {
        float ang = s->behav_kind == SB_BH_SWING ? sb_swing_angle(s->behav_a, s->behav_period, frame) : pend_angle;
        if (!(ang == ang) || ang > 7.0f || ang < -7.0f) ang = 0.0f; /* the engine keeps it within a half turn */
        float L = sb_hang_length(s->behav_kind, s->behav_b);
        float px = *x, py = *y + L; /* the pivot, straight above the centre */
        *x = px + L * sinf(ang);
        *y = py - L * cosf(ang);
        *rot += ang;
        return;
    }
    if (s->behav_kind == SB_BH_SEESAW || s->behav_kind == SB_BH_BRIDGE || s->behav_kind == SB_BH_CRUMBLE ||
        s->behav_kind == SB_BH_SAND || s->behav_kind == SB_BH_CRATER) {
        /* tilted about its own centre by the angle its behaviour reached (a bridge plank also moves by its offset,
         * a worn crumble tumbles as it falls) */
        float ang = pend_angle;
        if (!(ang == ang) || ang > 2.0f || ang < -2.0f) ang = 0.0f; /* the engine keeps it within its stops */
        *rot += ang;
        return;
    }
    if (s->behav_kind == SB_BH_PORTAL) {
        /* a round or polygon portal turns as it swirls (even pairs one way, odd the other); its mouth stays put */
        if (s->kind == 2 || s->kind == 4) {
            int pair = (s->behav_a == s->behav_a && s->behav_a > 0.0f && s->behav_a < 100.0f) ? (int)(s->behav_a + 0.5f) : 0;
            float a = (float)(frame % 7540u) * SB_PORTAL_SPIN; /* 7540 frames: within float precision, ~60 turns */
            *rot += (pair & 1) ? -a : a;
        }
        return;
    }
    if (s->behav_kind == SB_BH_LOG) {
        /* rolled about its own centre (its bob is its offset) */
        float ang = pend_angle;
        if (!(ang == ang) || ang > 3.5f || ang < -3.5f) ang = 0.0f; /* the engine keeps it within a half turn */
        *rot += ang;
        return;
    }
    if (s->behav_kind == SB_BH_VINE) {
        /* swung about the middle of its top edge by the angle the engine reached */
        float ang = pend_angle;
        if (!(ang == ang) || ang > 3.0f || ang < -3.0f) ang = 0.0f; /* the engine keeps it within 75 degrees either way */
        float px, py;
        sb_vine_pivot(*x, *y, s->h, *rot, &px, &py);
        float c = cosf(ang), sn = sinf(ang), dx = *x - px, dy = *y - py;
        *x = px + dx * c - dy * sn;
        *y = py + dx * sn + dy * c;
        *rot += ang;
        return;
    }
    if (s->behav_kind == SB_BH_TOPPLE) {
        /* turned about the bottom corner on the side it falls to */
        float ang = pend_angle;
        if (!(ang == ang) || ang > 2.0f || ang < -2.0f) ang = 0.0f; /* the engine keeps it within a quarter turn */
        float px, py;
        sb_topple_pivot(*x, *y, s->w, s->h, *rot, (s->behav_cw & SB_TOPPLE_FLAG_RIGHT) != 0u, &px, &py);
        float c = cosf(ang), sn = sinf(ang), dx = *x - px, dy = *y - py;
        *x = px + dx * c - dy * sn;
        *y = py + dx * sn + dy * c;
        *rot += ang;
        return;
    }
    if (s->behav_kind == SB_BH_LOOP) {
        float dx, dy;
        sb_loop_offset(s->behav_a, s->behav_b, s->behav_period, frame, &dx, &dy);
        *x += dx;
        *y += dy;
        return;
    }
    if (s->behav_kind == SB_BH_MOVE) {
        uint32_t period = s->behav_period >= 2u ? s->behav_period : 240u;
        float t = (float)(frame % period) / (float)period;
        float k = 0.5f - 0.5f * cosf(t * 2.0f * 3.14159265f); /* 0 -> 1 at half period -> 0, eased */
        *x += s->behav_a * k;
        *y += s->behav_b * k;
    } else if (s->behav_kind == SB_BH_SPIN) {
        float turn = sb_spin_turn(s->behav_period, s->behav_cw, frame);
        *rot += turn;
        /* about a shared pivot (behav_a, behav_b from the centre; 0, 0 = the centre): the centre goes round it too */
        float ax = s->behav_a, ay = s->behav_b;
        if (!(ax == ax) || !(ay == ay) || ax > SB_SPIN_PIVOT_MAX || ax < -SB_SPIN_PIVOT_MAX ||
            ay > SB_SPIN_PIVOT_MAX || ay < -SB_SPIN_PIVOT_MAX) ax = ay = 0.0f;
        if (ax != 0.0f || ay != 0.0f) {
            float c = cosf(turn), sn = sinf(turn);
            float px = *x + ax, py = *y + ay;
            *x = px + (-ax) * c - (-ay) * sn;
            *y = py + (-ax) * sn + (-ay) * c;
        }
    }
}

/* A swing or pendulum's rope: a thin decoration strip from its pivot to its centre (cx, cy). */
static void put_rope(PoolWriter* pw, const SbEdShape* s, float ox, float oy, float cx, float cy) {
    if (s->behav_kind != SB_BH_SWING && s->behav_kind != SB_BH_PENDULUM) return;
    float px = s->x + ox, py = s->y + oy + sb_hang_length(s->behav_kind, s->behav_b);
    float dx = cx - px, dy = cy - py, len = sqrtf(dx * dx + dy * dy);
    if (len < 0.5f || pw->tri_cap == 0u) return;
    float nx = -dy / len * SB_POOL_ROPE_WIDTH * 0.5f, ny = dx / len * SB_POOL_ROPE_WIDTH * 0.5f;
    float q[4][2] = { { px + nx, py + ny }, { cx + nx, cy + ny }, { cx - nx, cy - ny }, { px - nx, py - ny } };
    uint8_t tex = pw->texture;
    bool ledges = pw->ledges;
    uint32_t tint = pw->tint;
    pw->texture = (uint8_t)SB_POOL_ROPE_TEXTURE;
    pw->ledges = false;
    pw->tint = 0u; /* the rope keeps its wood colour */
    put_fill(pw, q, 4);
    pw->texture = tex;
    pw->ledges = ledges;
    pw->tint = tint;
}

/* A bridge plank's rope rail: a strip SB_POOL_RAIL_HEIGHT above its top, and a post up to it at its left end, turned
 * with the plank (Rope Bridge's rails; drawn only). */
static void put_rails(PoolWriter* pw, const SbEdShape* s, float sx, float sy, float rot) {
    if (s->behav_kind != SB_BH_BRIDGE || pw->tri_cap == 0u) return;
    float hw = s->w * 0.5f, top = s->h * 0.5f, c = cosf(rot), sn = sinf(rot);
    float t = SB_POOL_RAIL_T, rh = SB_POOL_RAIL_HEIGHT;
    float quads[2][4][2] = {
        { { -hw, top + rh }, { hw, top + rh }, { hw, top + rh + t }, { -hw, top + rh + t } },
        { { -hw, top }, { -hw + t, top }, { -hw + t, top + rh }, { -hw, top + rh } },
    };
    uint8_t tex = pw->texture;
    bool ledges = pw->ledges;
    uint32_t tint = pw->tint;
    pw->texture = (uint8_t)SB_POOL_ROPE_TEXTURE;
    pw->ledges = false;
    pw->tint = 0u;
    for (int q = 0; q < 2; q++) {
        float w[4][2];
        for (int i = 0; i < 4; i++) {
            w[i][0] = sx + quads[q][i][0] * c - quads[q][i][1] * sn;
            w[i][1] = sy + quads[q][i][0] * sn + quads[q][i][1] * c;
        }
        put_rect(pw, w);
    }
    pw->texture = tex;
    pw->ledges = ledges;
    pw->tint = tint;
}

/* The seven segments of a digit (a top, b top right, c bottom right, d bottom, e bottom left, f top left, g middle). */
static const uint8_t k_seg7[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };

/* A countdown centred on (cx, cy), in front of the stage (value: SB_COUNTER_*): tenths of a second ("2.0" .. "0.1",
 * a worn crumble's) or a whole number (a topple's), one or two digits. */
static void put_counter(PoolWriter* pw, float cx, float cy, uint16_t value) {
    uint16_t v = (uint16_t)(value & SB_COUNTER_VALUE);
    bool whole = (value & SB_COUNTER_WHOLE) != 0u;
    if (v == 0u || pw->tri_cap == 0u) return;
    if (v > 99u) v = 99u;
    uint8_t digit[2] = { (uint8_t)(v / 10u), (uint8_t)(v % 10u) };
    uint8_t nd = (whole && v < 10u) ? 1u : 2u; /* a whole number drops its leading zero */
    uint32_t rects = whole ? 0u : 1u; /* the point, and every lit segment: drawn whole or not at all */
    for (uint8_t d = 2u - nd; d < 2u; d++)
        for (int k = 0; k < 7; k++) rects += (k_seg7[digit[d]] >> k) & 1u;
    if ((uint32_t)pw->tri_used + 2u * rects > pw->tri_cap) return;
    uint32_t tint = pw->tint;
    if (value & SB_COUNTER_WHITE) pw->tint = SB_POOL_COUNTER_WHITE;
    else if (value & SB_COUNTER_AMBER) pw->tint = SB_POOL_COUNTER_AMBER;
    float h = SB_POOL_COUNTER_H, w = SB_POOL_COUNTER_W, t = SB_POOL_COUNTER_T, gap = 2.0f * t;
    float x0[2] = { cx - gap * 0.5f - w, cx + gap * 0.5f };
    if (nd == 1u) x0[1] = cx - w * 0.5f;
    for (int d = 2 - (int)nd; d < 2; d++) {
        float l = x0[d], r = x0[d] + w, b = cy - h * 0.5f, m = cy, tp = cy + h * 0.5f;
        float seg[7][4] = { /* x0, y0, x1, y1 */
            { l, tp - t, r, tp }, { r - t, m, r, tp }, { r - t, b, r, m }, { l, b, r, b + t },
            { l, b, l + t, m }, { l, m, l + t, tp }, { l, m - t * 0.5f, r, m + t * 0.5f },
        };
        for (int k = 0; k < 7; k++) {
            if (!((k_seg7[digit[d]] >> k) & 1u)) continue;
            float q[4][2] = { { seg[k][0], seg[k][1] }, { seg[k][2], seg[k][1] }, { seg[k][2], seg[k][3] }, { seg[k][0], seg[k][3] } };
            put_rect(pw, q);
        }
    }
    if (!whole) {
        float dot[4][2] = { { cx - t * 0.5f, cy - h * 0.5f }, { cx + t * 0.5f, cy - h * 0.5f },
                            { cx + t * 0.5f, cy - h * 0.5f + t }, { cx - t * 0.5f, cy - h * 0.5f + t } };
        put_rect(pw, dot);
    }
    pw->tint = tint;
}

/* ghost: drawn like a decoration (filled, no collision), as a falling worn crumble. */
static void put_shape(PoolWriter* pw, const SbEdShape* s, bool live, uint32_t frame, float pend_angle, float ox,
                      float oy, bool ghost) {
    float sx = s->x + ox, sy = s->y + oy, rot = s->rot_deg * SB_POOL_DEG2RAD;
    if (live) animate(s, frame, pend_angle, &sx, &sy, &rot);
    pw->z = s->z + pw->lift;
    pw->depth = SB_POOL_ROPE_DEPTH;
    put_rope(pw, s, ox, oy, sx, sy);
    pw->depth = s->depth > 0.0f ? s->depth : SB_ED_DEFAULT_DEPTH;
    put_rails(pw, s, sx, sy, rot);
    float c = cosf(rot), sn = sinf(rot);
    bool solid = s->solidity != SB_SOLID_DECO && !ghost;
    bool coll = live && solid;
    pw->ledges = solid && (s->flags & SB_SHAPE_LEDGES) != 0u;
    pw->solidity = s->solidity < SB_SOLIDITY_COUNT ? s->solidity : (uint8_t)SB_SOLID_FULL;
    float local[SB_ED_MAX_POLY_PTS][2];
    uint8_t n = 0;
    pw->texture = (uint8_t)(s->texture % 16u);
    if (s->kind == 4u && s->poly_count >= 3u) {
        n = s->poly_count > SB_ED_MAX_POLY_PTS ? (uint8_t)SB_ED_MAX_POLY_PTS : s->poly_count;
        for (uint8_t i = 0; i < n; i++) { local[i][0] = s->poly_pts[i][0]; local[i][1] = s->poly_pts[i][1]; }
        n = prune_spikes(local, n);
        if (n < 3u) return;
    } else if (s->kind == 1u) { /* wedge rising to the right; mirror: to the left */
        float hw = s->w * 0.5f, hh = s->h * 0.5f;
        bool mirror = (s->flags & 2u) != 0u;
        local[0][0] = -hw; local[0][1] = -hh;
        local[1][0] = mirror ? -hw : hw; local[1][1] = hh;
        local[2][0] = hw; local[2][1] = -hh;
        n = 3;
    } else if (s->kind == 2u && pw->tri_cap > 0u) { /* circle: the baker's 16-gon with a flat top, clockwise */
        for (uint8_t i = 0; i < 16u; i++) {
            float a = 3.14159265f / 2.0f + 3.14159265f / 16.0f - (float)i * 3.14159265f / 8.0f;
            local[i][0] = s->w * 0.5f * cosf(a);
            local[i][1] = s->h * 0.5f * sinf(a);
        }
        n = 16;
    } else if (solid || pw->tri_cap == 0u) {
        put_block(pw, sx, sy, s->w, s->h, rot, coll);
        if (coll && pw->solidity == SB_SOLID_BELOW && pw->ledges) {
            float hw = s->w * 0.5f, hh = s->h * 0.5f;
            float box[4][2] = { { -hw, hh }, { hw, hh }, { hw, -hh }, { -hw, -hh } }; /* clockwise */
            float wb[4][2];
            for (uint8_t i = 0; i < 4u; i++) {
                wb[i][0] = sx + box[i][0] * c - box[i][1] * sn;
                wb[i][1] = sy + box[i][0] * sn + box[i][1] * c;
            }
            put_ledge_stubs(pw, wb, 4u);
        }
        return;
    } else { /* decoration box or slab: filled, no collision (a rectangle: two triangle slots) */
        float hw = s->w * 0.5f, hh = s->h * 0.5f;
        local[0][0] = -hw; local[0][1] = -hh;
        local[1][0] = -hw; local[1][1] = hh;
        local[2][0] = hw; local[2][1] = hh;
        local[3][0] = hw; local[3][1] = -hh;
        n = 4;
    }
    float world[SB_ED_MAX_POLY_PTS][2];
    for (uint8_t i = 0; i < n; i++) {
        world[i][0] = sx + local[i][0] * c - local[i][1] * sn;
        world[i][1] = sy + local[i][0] * sn + local[i][1] * c;
    }
    if (n == 4u && s->kind != 4u && s->kind != 1u && s->kind != 2u) put_rect(pw, world);
    else put_fill(pw, world, n);
    if (!(solid && pw->tri_cap > 0u && put_outline_loop(pw, world, n)) && (solid || pw->tri_cap == 0u))
        put_outline_bars(pw, world, n, coll);
    if (coll && pw->solidity == SB_SOLID_BELOW && pw->ledges) put_ledge_stubs(pw, world, n);
}

uint16_t sb_live_pool_sync2(const SbEditor* ed, uint16_t box_capacity, uint16_t tri_capacity,
                            const SbLivePoolOps* ops, void* ctx, uint16_t* tris_used) {
    return sb_live_pool_sync_live(ed, box_capacity, tri_capacity, ops, ctx, tris_used, NULL);
}

uint16_t sb_live_pool_sync_frame(const SbEditor* ed, uint16_t box_capacity, uint16_t tri_capacity,
                                 const SbLivePoolOps* ops, void* ctx, uint16_t* tris_used, uint32_t frame) {
    SbPoolLive live;
    memset(&live, 0, sizeof(live));
    live.frame = frame;
    return sb_live_pool_sync_live(ed, box_capacity, tri_capacity, ops, ctx, tris_used, &live);
}

uint16_t sb_live_pool_sync_live(const SbEditor* ed, uint16_t box_capacity, uint16_t tri_capacity,
                                const SbLivePoolOps* ops, void* ctx, uint16_t* tris_used, const SbPoolLive* live) {
    if (!ed || !ops) return 0u;
    PoolWriter pw = { ops, ctx, box_capacity, 0u, ops->set_tri_transform ? tri_capacity : 0u, 0u,
                      (uint8_t)SB_POOL_EDIT_TEXTURE, SB_POOL_NO_OWNER, 0.0f, SB_POOL_DRAFT_DEPTH,
                      live ? live->outlines : 0u, 0u, live ? live->outline_verts : 0u, false, (uint8_t)SB_SOLID_FULL, 0u, false, 0.0f };
    if (ed->active) {
        for (uint8_t p = 0; p < SB_ED_MAX_PLAYERS; p++) {
            const SbPlayerState* pl = &ed->players[p];
            pw.texture = (uint8_t)SB_POOL_EDIT_TEXTURE;
            if (pl->joined && pl->tool == SB_TOOL_POLYGON) put_draft(&pw, pl);
        }
    }
    bool playing = !ed->active;
    for (uint16_t i = 0; i < ed->doc.shape_count && i < SB_ED_MAX_SHAPES; i++) {
        /* In playtest, a crumbled or broken shape is gone (its slots stay hidden, and with them its collision)
         * and a crumbling one shakes or falls by its offset. */
        if (playing && live && (live->hidden >> i) & 1u) continue;
        /* A baked shape left as baked is drawn (and collides) as baked: the pool only draws it once changed. */
        if (sb_editor_shape_pristine(ed, i)) continue;
        float ox = (playing && live) ? live->offset[i][0] : 0.0f, oy = (playing && live) ? live->offset[i][1] : 0.0f;
        pw.owner = i;
        pw.lift = SB_POOL_Z_STEP * (float)i;
        pw.tint = (playing && live && (live->tint[i] >> 24) == 1u) ? live->tint[i] : 0u;
        const SbEdShape* sh = &ed->doc.shapes[i];
        SbEdShape scaled;
        float k = (playing && live) ? live->scale_x[i] : 0.0f;
        if (k == k && k > 0.0f && k != 1.0f) { /* narrowed or stretched about its centre */
            if (k < 0.01f) k = 0.01f;
            if (k > 4.0f) k = 4.0f;
            scaled = *sh;
            scaled.w *= k;
            for (uint8_t p = 0; p < SB_ED_MAX_POLY_PTS; p++) scaled.poly_pts[p][0] *= k;
            sh = &scaled;
        }
        put_shape(&pw, sh, playing, live ? live->frame : 0u, (playing && live) ? live->angle[i] : 0.0f,
                  ox, oy, playing && live && ((live->ghost >> i) & 1u));
    }
    if (SB_POOL_SHOW_COUNTERS && playing && live) {
        /* Worn crumbles' countdowns, under each shape where it rests, in front, after every shape. */
        pw.owner = SB_POOL_NO_OWNER;
        pw.ledges = false;
        pw.solidity = (uint8_t)SB_SOLID_DECO;
        pw.texture = (uint8_t)SB_POOL_COUNTER_TEXTURE;
        pw.tint = SB_POOL_COUNTER_TINT;
        pw.depth = 1.0f;
        for (uint16_t i = 0; i < ed->doc.shape_count && i < SB_ED_MAX_SHAPES; i++) {
            if (!live->counter[i] || ((live->hidden >> i) & 1u)) continue;
            const SbEdShape* sh = &ed->doc.shapes[i];
            pw.z = sh->z + (sh->depth > 0.0f ? sh->depth : SB_ED_DEFAULT_DEPTH) * 0.5f + 2.0f;
            put_counter(&pw, sh->x, sh->y - sh->h * 0.5f - SB_POOL_COUNTER_GAP, live->counter[i]);
        }
    }
    pw.owner = SB_POOL_NO_OWNER;
    pw.tint = 0u;
    pw.ledges = false;
    pw.solidity = (uint8_t)SB_SOLID_FULL;
    pw.z = 0.0f;
    pw.depth = SB_POOL_DRAFT_DEPTH;
    if (ed->active) {
        /* Flippers and item spawners are game objects that appear in playtest; while editing, a diamond marks
         * each one (metal for flippers, lava for item spawners) so it can be seen, grabbed and moved. */
        for (uint16_t i = 0; i < ed->doc.obj_count; i++) {
            const SbEdObject* ob = &ed->doc.objects[i];
            float r = SB_POOL_OBJECT_MARKER;
            float d[4][2] = { { ob->x, ob->y + r }, { ob->x + r, ob->y }, { ob->x, ob->y - r }, { ob->x - r, ob->y } };
            pw.texture = (uint8_t)(ob->kind == SB_OBJ_FLIPPER ? SB_POOL_FLIPPER_TEXTURE : SB_POOL_ITEM_TEXTURE);
            put_fill(&pw, d, 4);
        }
    }
    for (uint16_t i = pw.box_used; i < box_capacity; i++) {
        if (ops->set_slot_transform) ops->set_slot_transform(ctx, i, 0.0f, -9500.0f, 1.0f, 1.0f, 0.0f, false);
        if (ops->set_slot_coll_enabled) ops->set_slot_coll_enabled(ctx, i, false);
        if (ops->set_slot_owner) ops->set_slot_owner(ctx, i, SB_POOL_NO_OWNER);
        if (ops->set_ledges) ops->set_ledges(ctx, false, i, false);
        if (ops->set_one_way) ops->set_one_way(ctx, false, i, (uint8_t)SB_SOLID_FULL);
    }
    if (ops->set_tri_transform) {
        for (uint16_t i = pw.tri_used; i < pw.tri_cap; i++) {
            ops->set_tri_transform(ctx, i, 0.0f, -9500.0f, 1.0f, 1.0f, 0.0f, false);
        }
    }
    if (ops->set_outline) {
        for (uint8_t i = pw.outline_used; i < pw.outline_cap; i++) {
            if (ops->set_ledges) ops->set_ledges(ctx, true, i, false);
            if (ops->set_one_way) ops->set_one_way(ctx, true, i, (uint8_t)SB_SOLID_FULL);
            ops->set_outline(ctx, i, NULL, 0u, SB_POOL_NO_OWNER, false);
        }
    }
    if (ops->set_cursor_pos) {
        for (uint8_t p = 0; p < SB_ED_MAX_PLAYERS; p++) {
            const SbPlayerState* pl = &ed->players[p];
            ops->set_cursor_pos(ctx, p, pl->cursor_x, pl->cursor_y, ed->active && pl->joined);
        }
    }
    if (tris_used) *tris_used = pw.tri_used;
    return pw.box_used;
}

uint16_t sb_live_pool_sync(const SbEditor* ed, uint16_t pool_capacity,
                           const SbLivePoolOps* ops, void* ctx) {
    return sb_live_pool_sync2(ed, pool_capacity, 0u, ops, ctx, NULL);
}
