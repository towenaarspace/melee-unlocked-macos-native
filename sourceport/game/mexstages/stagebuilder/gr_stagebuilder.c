#include "gr_stagebuilder.h"

#include <math.h>
#include <string.h>

static uint16_t read_be16(const uint8_t* p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint32_t read_be32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static float read_bef32(const uint8_t* p) {
    uint32_t bits = read_be32(p);
    float f = 0.0f;
    memcpy(&f, &bits, sizeof(f));
    return f;
}

#define SB_PI 3.14159265f
#define SB_PEND_NO_OWNER 0xFFu

static float clampf_nan(float v, float lo, float hi) {
    if (!(v == v)) return 0.0f;
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void sanitize_title(char dst[24], const uint8_t* src) {
    int n = 0;
    for (int i = 0; i < 23 && src[i]; i++) {
        char ch = (char)src[i];
        if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
            (ch >= '0' && ch <= '9') || ch == ' ' || ch == ':' || ch == '-' || ch == '\'') {
            dst[n++] = ch;
        }
    }
    while (n > 0 && dst[n - 1] == ' ') n--;
    dst[n] = '\0';
}

uint8_t sb_title_alpha(uint32_t age) {
    if (age >= SB_TITLE_DURATION) return 0u;
    if (age < 15u) return (uint8_t)(age * 17u);
    if (age > 150u) return (uint8_t)((SB_TITLE_DURATION - age) * 8u);
    return 255u;
}

/* ---- Rope bridge (melee-physics-stages tools/physics_stages/rope_bridge.c) ---- */

/* The planks of each chain (param_a 0 or 1), left to right, and the nodes between them at rest: a node joins the
 * right end of one plank to the left end of the next (their midpoint); the outer two are pinned. */
static void build_bridges(SbStageState* st) {
    for (uint32_t c = 0; c < SB_MAX_BRIDGES; c++) {
        SbBridgeState* b = &st->bridges[c];
        memset(b, 0, sizeof(*b));
        b->brk = -1;
        uint16_t n = st->behav_count > SB_MAX_BEHAVIOURS ? (uint16_t)SB_MAX_BEHAVIOURS : st->behav_count;
        for (uint16_t i = 0; i < n && b->n < SB_BRIDGE_MAX_PLANKS; i++) {
            const SbBehaviourDesc* d = &st->behaviours[i].desc;
            if (d->kind != SB_BH_BRIDGE) continue;
            float ch = clampf_nan(d->param_a, 0.0f, (float)(SB_MAX_BRIDGES - 1u));
            if ((uint32_t)(ch + 0.5f) != c) continue;
            /* insertion by x */
            float x = clampf_nan(d->x, -20000.0f, 20000.0f);
            uint8_t k = b->n;
            while (k > 0 && clampf_nan(st->behaviours[b->member[k - 1]].desc.x, -20000.0f, 20000.0f) > x) {
                b->member[k] = b->member[k - 1];
                k--;
            }
            b->member[k] = (uint8_t)i;
            b->n++;
        }
        if (b->n == 0) continue;
        float lx[SB_BRIDGE_MAX_PLANKS], ly[SB_BRIDGE_MAX_PLANKS], rxx[SB_BRIDGE_MAX_PLANKS], ryy[SB_BRIDGE_MAX_PLANKS];
        for (uint8_t k = 0; k < b->n; k++) {
            const SbBehaviourDesc* d = &st->behaviours[b->member[k]].desc;
            float x = clampf_nan(d->x, -20000.0f, 20000.0f), y = clampf_nan(d->y, -20000.0f, 20000.0f);
            float hw = clampf_nan(d->w, 1.0f, 4000.0f) * 0.5f, r = clampf_nan(d->rot, -2.0f * SB_PI, 2.0f * SB_PI);
            float co = cosf(r), si = sinf(r);
            if (co < 0.0f) { co = -co; si = -si; } /* its left end first */
            lx[k] = x - hw * co; ly[k] = y - hw * si;
            rxx[k] = x + hw * co; ryy[k] = y + hw * si;
        }
        b->rx[0] = lx[0]; b->ry[0] = ly[0];
        for (uint8_t k = 1; k < b->n; k++) {
            b->rx[k] = (rxx[k - 1] + lx[k]) * 0.5f;
            b->ry[k] = (ryy[k - 1] + ly[k]) * 0.5f;
        }
        b->rx[b->n] = rxx[b->n - 1]; b->ry[b->n] = ryy[b->n - 1];
        for (uint8_t i = 0; i <= b->n; i++) { b->x[i] = b->rx[i]; b->y[i] = b->ry[i]; }
        for (uint8_t k = 0; k < b->n; k++) {
            float dx = b->rx[k + 1] - b->rx[k], dy = b->ry[k + 1] - b->ry[k];
            float L = sqrtf(dx * dx + dy * dy);
            b->len[k] = L > 1.0f ? L : 1.0f;
        }
        b->coll_on = (uint16_t)((1u << b->n) - 1u);
    }
}

static void build_sands(SbStageState* st) {
    uint16_t n = st->behav_count > SB_MAX_BEHAVIOURS ? (uint16_t)SB_MAX_BEHAVIOURS : st->behav_count;
    for (uint32_t c = 0; c < SB_MAX_SANDS; c++) {
        SbSandState* q = &st->sands[c];
        memset(q, 0, sizeof(*q));
        for (uint16_t i = 0; i < n && q->n < SB_SAND_MAX_SEGS; i++) {
            const SbBehaviourDesc* d = &st->behaviours[i].desc;
            if (d->kind != SB_BH_SAND) continue;
            if ((uint32_t)(clampf_nan(d->param_a, 0.0f, (float)(SB_MAX_SANDS - 1u)) + 0.5f) != c) continue;
            float x = clampf_nan(d->x, -20000.0f, 20000.0f);
            uint8_t k = q->n;
            while (k > 0 && clampf_nan(st->behaviours[q->member[k - 1]].desc.x, -20000.0f, 20000.0f) > x) {
                q->member[k] = q->member[k - 1];
                k--;
            }
            q->member[k] = (uint8_t)i;
            q->n++;
        }
        if (q->n == 0) continue;
        for (uint8_t k = 0; k < q->n; k++) { /* drawn level: its ends at its centre's height */
            const SbBehaviourDesc* d = &st->behaviours[q->member[k]].desc;
            float x = clampf_nan(d->x, -20000.0f, 20000.0f), y = clampf_nan(d->y, -20000.0f, 20000.0f);
            float hw = clampf_nan(d->w, 1.0f, 4000.0f) * 0.5f;
            if (k == 0) { q->rx[0] = x - hw; q->ry[0] = y; }
            else { q->rx[k] = (q->rx[k] + x - hw) * 0.5f; q->ry[k] = (q->ry[k] + y) * 0.5f; }
            q->rx[k + 1] = x + hw;
            q->ry[k + 1] = y;
        }
        for (uint8_t k = 0; k < q->n; k++) if (q->rx[k + 1] < q->rx[k] + 0.5f) q->rx[k + 1] = q->rx[k] + 0.5f;
        for (uint32_t s = 0; s < SB_PEND_SLOTS; s++) q->face[s] = 1;
    }
}

static uint32_t sb_iabs(int v) { return (uint32_t)(v < 0 ? -v : v); }

static uint32_t crater_rand(SbCraterState* c, uint32_t n) { /* xorshift32: the field's own, saved with the state */
    uint32_t x = c->rng ? c->rng : 0x9E3779B9u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    c->rng = x;
    return n ? (x >> 8) % n : 0u;
}

/* A new set of buried items, every spot at least SB_CRATER_BUR_SEP from the others and from the last set's. */
static void crater_new_pattern(SbCraterState* c) {
    static const uint8_t kinds[8] = { 0x07, 0x07, 0x01, 0x02, 0x00, 0x2B, 0x2C, 0x2D }; /* Mr. Saturn x2, crate,
                                                         barrel, capsule, Goomba, ReDead, Octorok (CraterField.cs) */
    uint8_t old[SB_CRATER_BURIED];
    memcpy(old, c->bur_xb, sizeof(old));
    for (uint32_t i = 0; i < SB_CRATER_BURIED; i++) {
        uint32_t xb = 0;
        for (uint32_t tries = 0; tries < 32u; tries++) {
            xb = 8u + crater_rand(c, 240u);
            bool ok = true;
            for (uint32_t j = 0; j < SB_CRATER_BURIED; j++) if (sb_iabs((int)xb - (int)old[j]) < SB_CRATER_BUR_SEP) ok = false;
            for (uint32_t j = 0; j < i; j++) if (sb_iabs((int)xb - (int)c->bur_xb[j]) < SB_CRATER_BUR_SEP) ok = false;
            if (ok) break;
        }
        c->bur_xb[i] = (uint8_t)xb;
        c->bur_depth[i] = (uint8_t)(SB_CRATER_BUR_DMIN + crater_rand(c, SB_CRATER_BUR_DRANGE));
        c->bur_kind[i] = (uint8_t)(kinds[crater_rand(c, 8u)] | 0x80u);
    }
}

static void build_crater(SbStageState* st) {
    SbCraterState* c = &st->crater;
    memset(c, 0, sizeof(*c));
    uint16_t n = st->behav_count > SB_MAX_BEHAVIOURS ? (uint16_t)SB_MAX_BEHAVIOURS : st->behav_count;
    uint32_t seed = 0x2545F491u;
    for (uint16_t i = 0; i < n; i++) {
        const SbBehaviourDesc* d = &st->behaviours[i].desc;
        if (d->kind != SB_BH_CRATER) continue;
        if (d->flags & SB_CRATER_FLAG_SWITCH) {
            if (!c->sw) c->sw = (uint8_t)(i + 1u);
            continue;
        }
        if (c->n >= SB_CRATER_MAX_SEGS) continue;
        float x = clampf_nan(d->x, -20000.0f, 20000.0f);
        uint8_t k = c->n;
        while (k > 0 && clampf_nan(st->behaviours[c->member[k - 1]].desc.x, -20000.0f, 20000.0f) > x) {
            c->member[k] = c->member[k - 1];
            k--;
        }
        c->member[k] = (uint8_t)i;
        c->n++;
        seed = seed * 31u + (uint32_t)(int32_t)x; /* the same field, the same first pattern */
    }
    if (c->n == 0) return;
    for (uint8_t k = 0; k < c->n; k++) { /* drawn level: its ends at its top */
        const SbBehaviourDesc* d = &st->behaviours[c->member[k]].desc;
        float x = clampf_nan(d->x, -20000.0f, 20000.0f), h = clampf_nan(d->h, 1.0f, 4000.0f);
        float top = clampf_nan(d->y, -20000.0f, 20000.0f) + h * 0.5f;
        float hw = clampf_nan(d->w, 1.0f, 4000.0f) * 0.5f;
        if (k == 0) { c->rx[0] = x - hw; c->ry[0] = top; c->dmax[0] = h; }
        else {
            c->rx[k] = (c->rx[k] + x - hw) * 0.5f;
            c->ry[k] = (c->ry[k] + top) * 0.5f;
            if (h < c->dmax[k]) c->dmax[k] = h;
        }
        c->rx[k + 1] = x + hw;
        c->ry[k + 1] = top;
        c->dmax[k + 1] = h;
    }
    for (uint8_t k = 0; k < c->n; k++) if (c->rx[k + 1] < c->rx[k] + 0.5f) c->rx[k + 1] = c->rx[k] + 0.5f;
    c->rng = seed ? seed : 1u;
    crater_new_pattern(c);
}

int sb_load_table(SbStageState* st, const uint8_t* data, uint32_t len) {
    memset(st, 0, sizeof(*st));
    if (!data || len < SB_BEHAV_HEADER_SIZE) {
        return -1;
    }
    uint32_t magic = read_be32(data + 0);
    uint16_t version = read_be16(data + 4);
    uint16_t nbh = read_be16(data + 6);
    uint16_t nob = read_be16(data + 8);
    uint16_t flags = read_be16(data + 10);
    if (magic != SB_BEHAV_MAGIC || version != SB_BEHAV_VERSION) {
        return -1;
    }
    uint32_t need = SB_BEHAV_HEADER_SIZE + (uint32_t)nbh * SB_BEHAV_ENTRY_SIZE + (uint32_t)nob * SB_OBJ_ENTRY_SIZE;
    if (len < need) {
        return -1;
    }
    sanitize_title(st->name, data + 12);
    st->flags = flags;
    st->title_age = 0;

    uint16_t keep_bh = nbh > SB_MAX_BEHAVIOURS ? SB_MAX_BEHAVIOURS : nbh;
    st->behav_count = keep_bh;
    for (uint16_t i = 0; i < keep_bh; i++) {
        const uint8_t* e = data + SB_BEHAV_HEADER_SIZE + (uint32_t)i * SB_BEHAV_ENTRY_SIZE;
        SbBehaviourState* bs = &st->behaviours[i];
        /* A reload (leaving edit mode) starts every effect afresh: nothing from the last playtest carries over. */
        memset(bs, 0, sizeof(*bs));
        bs->desc.kind      = e[0];
        bs->desc.flags     = e[1];
        bs->desc.group_idx = read_be16(e + 2);
        bs->desc.jobj_idx  = read_be16(e + 4);
        bs->desc.period    = read_be16(e + 6);
        bs->desc.x         = read_bef32(e + 8);
        bs->desc.y         = read_bef32(e + 12);
        bs->desc.w         = read_bef32(e + 16);
        bs->desc.h         = read_bef32(e + 20);
        bs->desc.rot       = read_bef32(e + 24);
        bs->desc.param_a   = read_bef32(e + 28);
        bs->desc.param_b   = read_bef32(e + 32);
        bs->phase = SB_PHASE_IDLE;
        bs->timer = 0;
        bs->cooldown = 0;
        bs->fall_y = 0.0f;
        if (bs->desc.kind == SB_BH_PENDULUM) {
            /* starting angle, degrees: anything outside one turn (or not a number) starts it hanging */
            float a0 = clampf_nan(bs->desc.param_a, -180.0f, 180.0f);
            bs->theta = a0 * (SB_PI / 180.0f);
        }
        if (bs->desc.kind == SB_BH_VINE) bs->theta = clampf_nan(bs->desc.rot, -SB_VINE_MAX_ANGLE, SB_VINE_MAX_ANGLE);
        bs->owner = SB_PEND_NO_OWNER;
    }
    memset(st->vine_of, SB_VINE_NONE, sizeof(st->vine_of));

    uint32_t obj_base = SB_BEHAV_HEADER_SIZE + (uint32_t)nbh * SB_BEHAV_ENTRY_SIZE;
    uint16_t keep_ob = nob > SB_MAX_OBJECTS ? SB_MAX_OBJECTS : nob;
    st->obj_count = keep_ob;
    for (uint16_t j = 0; j < keep_ob; j++) {
        const uint8_t* o = data + obj_base + (uint32_t)j * SB_OBJ_ENTRY_SIZE;
        SbObjectState* os = &st->objects[j];
        os->desc.kind      = o[0];
        os->desc.item_kind = o[1];
        os->desc.jobj_idx  = read_be16(o + 2);
        os->desc.period    = read_be16(o + 4);
        os->desc.reserved  = read_be16(o + 6);
        os->desc.x         = read_bef32(o + 8);
        os->desc.y         = read_bef32(o + 12);
        os->live_gobj      = NULL;
        os->timer          = 0;
    }
    build_bridges(st);
    build_sands(st);
    build_crater(st);
    st->orb_owner = SB_PEND_NO_OWNER;
    return (int)(keep_bh + keep_ob);
}

/* Oriented bounding box hit check against active fighter hitboxes (matches canvas_core.h struck()). */
/* A barrel cannon's ride timing: hold and flight frames (period: hold | flight << 8; 0: the defaults). */
static void cannon_frames(const SbBehaviourDesc* d, uint32_t* hold, uint32_t* flight) {
    uint32_t h = d->period & 0xFFu, f = (uint32_t)d->period >> 8;
    *hold = h ? (h > SB_CANNON_MAX_FRAMES ? SB_CANNON_MAX_FRAMES : h) : SB_CANNON_DEFAULT_HOLD;
    *flight = f ? (f > SB_CANNON_MAX_FRAMES ? SB_CANNON_MAX_FRAMES : f) : SB_CANNON_DEFAULT_FLIGHT;
}

static bool cannon_riding_other(const SbStageState* st, uint16_t self, uint8_t slot) {
    for (uint16_t i = 0; i < st->behav_count; i++)
        if (i != self && st->behaviours[i].desc.kind == SB_BH_CANNON && ((st->behaviours[i].air_mask >> slot) & 1u))
            return true;
    return false;
}

/* One barrel cannon's frame (Seesaw's barrels). Per fighter slot: air_mask riding, hurt_cd frames into the ride,
 * launch_cd frames until it can be caught again. */
static void step_cannon(SbStageState* st, uint16_t index, const SbFighterSnapshot* fighters, uint32_t fighter_count,
                        const SbHostOps* ops, void* ctx) {
    SbBehaviourState* bs = &st->behaviours[index];
    const SbBehaviourDesc* d = &bs->desc;
    float cx = clampf_nan(d->x, -20000.0f, 20000.0f), cy = clampf_nan(d->y, -20000.0f, 20000.0f);
    float w = clampf_nan(d->w, 0.0f, 400.0f), h = clampf_nan(d->h, 0.0f, 400.0f);
    float r = (w > h ? w : h) * 0.5f + SB_CANNON_CATCH;
    uint32_t hold, flight;
    cannon_frames(d, &hold, &flight);
    float sx = cx, sy = cy - SB_CANNON_PIN;
    float tx = cx + clampf_nan(d->param_a, -2000.0f, 2000.0f), ty = cy + clampf_nan(d->param_b, -2000.0f, 2000.0f);
    if (ty < sy + 1.0f) ty = sy + 1.0f; /* the apex is above where it is held */
    float F = (float)flight;
    float vx0 = (tx - sx) / F, g = 2.0f * (ty - sy) / (F * F), vy0 = g * F;
    float dir = vx0 < 0.0f ? -1.0f : 1.0f;
    for (uint32_t k = 0; k < SB_PEND_SLOTS; k++) if (bs->launch_cd[k]) bs->launch_cd[k]--;
    for (uint32_t f = 0; f < fighter_count; f++) {
        const SbFighterSnapshot* ft = &fighters[f];
        uint8_t slot = ft->slot < SB_PEND_SLOTS ? ft->slot : (uint8_t)(SB_PEND_SLOTS - 1u);
        bool riding = (bs->air_mask >> slot) & 1u;
        SbFighterCommand cmd;
        memset(&cmd, 0, sizeof(cmd));
        if (!riding) {
            if (bs->launch_cd[slot] || ft->grounded || ft->busy || ft->state_owns_pos || !ft->gobj ||
                cannon_riding_other(st, index, slot)) continue;
            float dx = clampf_nan(ft->x, -20000.0f, 20000.0f) - cx, dy = clampf_nan(ft->mid_y, -20000.0f, 20000.0f) - cy;
            if (dx * dx + dy * dy >= r * r) continue;
            bs->air_mask |= (uint16_t)(1u << slot); /* caught */
            bs->hurt_cd[slot] = 0;
        } else if (ft->busy || ft->damaged || ft->state_owns_pos || !ft->gobj) {
            bs->air_mask &= (uint16_t)~(1u << slot); /* hit, grabbed or on a ledge: the ride ends here */
            bs->launch_cd[slot] = SB_CANNON_RECATCH;
            continue;
        }
        uint32_t n = (uint32_t)bs->hurt_cd[slot] + 1u;
        bs->hurt_cd[slot] = (uint8_t)(n > 255u ? 255u : n);
        float k = n > hold ? (float)(n - hold) : 0.0f;
        float px = sx + vx0 * k, py = sy + vy0 * k - 0.5f * g * k * k;
        float vx = n > hold ? vx0 : 0.0f, vy = n > hold ? vy0 - g * k : 0.0f;
        if (n == hold + 1u && ops && ops->play_sound) ops->play_sound(ctx, SB_CANNON_SHOT_SFX);
        cmd.flags = SB_FC_FALL | SB_FC_SHIFT | SB_FC_VEL | SB_FC_FACING; /* no acting inside the barrel */
        cmd.dx = clampf_nan(px - clampf_nan(ft->x, -20000.0f, 20000.0f), -1000.0f, 1000.0f);
        cmd.dy = clampf_nan(py - clampf_nan(ft->y, -20000.0f, 20000.0f), -1000.0f, 1000.0f);
        cmd.facing = dir;
        if (n >= hold + flight) { /* the top of the arc: let go, drifting on, double jump back */
            vx = dir * SB_CANNON_RELEASE_VX;
            vy = 0.0f;
            cmd.flags |= SB_FC_JUMPS;
            cmd.jumps = 1u;
            bs->air_mask &= (uint16_t)~(1u << slot);
            bs->launch_cd[slot] = SB_CANNON_RECATCH;
        }
        cmd.vx = clampf_nan(vx, -20.0f, 20.0f);
        cmd.vy = clampf_nan(vy, -20.0f, 20.0f);
        cmd.scale = 1.0f;
        if (ops && ops->command_fighter) ops->command_fighter(ctx, ft->gobj, &cmd);
    }
}

/* Pendulum Pit's camera: while the ball swings above its pivot less a quarter of its length, the match camera also
 * frames a point halfway from where it rests to the ball, with its radius + 10 around it (physics.c camHighY,
 * camBlend, camExt), so loops nudge the camera instead of leaving the screen. */
static void pend_ball(const SbBehaviourState* bs, float* bx, float* by);
static float pend_length(const SbBehaviourDesc* d);
static float pend_radius(const SbBehaviourDesc* d);
static void pend_camera(const SbBehaviourState* bs, uint32_t idx, const SbHostOps* ops, void* ctx) {
    if (idx >= SB_MAX_CAMERAS || !ops || !ops->set_camera) return;
    float px, py, bx, by;
    sb_pendulum_pivot(&bs->desc, &px, &py);
    pend_ball(bs, &bx, &by);
    float L = pend_length(&bs->desc);
    bool active = by > py - SB_PEND_CAM_HIGH * L;
    float rx = px, ry = py - L; /* where it rests */
    ops->set_camera(ctx, (uint8_t)idx, active, rx + (bx - rx) * SB_PEND_CAM_BLEND, ry + (by - ry) * SB_PEND_CAM_BLEND,
                    pend_radius(&bs->desc) + SB_PEND_CAM_EXT);
}

static bool shape_struck(const SbBehaviourDesc* d, const SbFighterSnapshot* fighters, uint32_t fighter_count) {
    float c = cosf(d->rot), s = sinf(d->rot);
    float hw = d->w * 0.5f, hh = d->h * 0.5f;
    for (uint32_t f = 0; f < fighter_count; f++) {
        uint8_t nh = fighters[f].hitbox_count;
        if (nh > SB_MAX_HITBOXES) nh = SB_MAX_HITBOXES;
        for (uint8_t h = 0; h < nh; h++) {
            const SbHitboxSnapshot* hb = &fighters[f].hitboxes[h];
            float dx = hb->x - d->x, dy = hb->y - d->y;
            float lx = c * dx + s * dy;
            float ly = -s * dx + c * dy;
            if (fabsf(lx) <= hw + hb->radius && fabsf(ly) <= hh + hb->radius) {
                return true;
            }
        }
    }
    return false;
}

/* Check that no fighter overlaps the shape's regrow clearance radius (matches canvas_core.h behavStep()). */
static bool shape_clear_of_fighters(const SbBehaviourDesc* d, const SbFighterSnapshot* fighters, uint32_t fighter_count) {
    float rx = d->w * 0.5f + SB_CRUMBLE_CLEAR_MARGIN;
    float ry = d->h * 0.5f + SB_CRUMBLE_CLEAR_MARGIN;
    float r = rx > ry ? rx : ry;
    for (uint32_t f = 0; f < fighter_count; f++) {
        if (fabsf(fighters[f].x - d->x) < r && fabsf(fighters[f].y - d->y) < r) {
            return false;
        }
    }
    return true;
}


/* ---- Pendulum (Pendulum Pit's physics) ---- */

static float pend_length(const SbBehaviourDesc* d) {
    return sb_hang_length(SB_BH_PENDULUM, d->param_b);
}

/* Ball radius: half the shape's larger side, within reason. */
static float pend_radius(const SbBehaviourDesc* d) {
    float w = clampf_nan(d->w, 0.0f, 400.0f), h = clampf_nan(d->h, 0.0f, 400.0f);
    float r = (w > h ? w : h) * 0.5f;
    return r < 1.0f ? 1.0f : r;
}

void sb_pendulum_pivot(const SbBehaviourDesc* d, float* px, float* py) {
    *px = clampf_nan(d->x, -20000.0f, 20000.0f);
    *py = clampf_nan(d->y, -20000.0f, 20000.0f) + pend_length(d);
}

static void pend_ball(const SbBehaviourState* bs, float* bx, float* by) {
    float px, py, L = pend_length(&bs->desc);
    sb_pendulum_pivot(&bs->desc, &px, &py);
    *bx = px + L * sinf(bs->theta);
    *by = py - L * cosf(bs->theta);
}

static float pend_speed(const SbBehaviourState* bs) {
    return fabsf(bs->omega * pend_length(&bs->desc));
}

static bool pend_dangerous(const SbBehaviourState* bs) {
    return bs->hitstop == 0u && pend_speed(bs) >= SB_PEND_MIN_SPEED;
}

static float pend_contact_damage(const SbBehaviourState* bs) {
    return SB_PEND_DMG_BASE + (pend_speed(bs) - SB_PEND_MIN_SPEED) * SB_PEND_DMG_PER_SPEED;
}

/* Squared distance from (px, py) to the segment a-b; the closest point in *cx, *cy. */
static float seg_dist2(float px, float py, float ax, float ay, float bx, float by, float* cx, float* cy) {
    float ux = bx - ax, uy = by - ay, uu = ux * ux + uy * uy, k = 0.0f;
    if (uu > 0.0f) {
        k = ((px - ax) * ux + (py - ay) * uy) / uu;
        if (k < 0.0f) k = 0.0f;
        if (k > 1.0f) k = 1.0f;
    }
    *cx = ax + ux * k;
    *cy = ay + uy * k;
    float dx = px - *cx, dy = py - *cy;
    return dx * dx + dy * dy;
}

static int32_t lag_frames(float lag_damage) {
    return (int32_t)(lag_damage * SB_PEND_LAG_MUL + SB_PEND_LAG_ADD);
}

static void step_pendulum(SbBehaviourState* bs, const SbFighterSnapshot* fighters, uint32_t fighter_count,
                          const SbHostOps* ops, void* ctx) {
    float L = pend_length(&bs->desc), r = pend_radius(&bs->desc);
    float bx, by;
    pend_ball(bs, &bx, &by);
    float s = sinf(bs->theta), c = cosf(bs->theta);
    for (uint32_t i = 0; i < SB_PEND_SLOTS; i++) if (bs->hurt_cd[i]) bs->hurt_cd[i]--;

    for (uint32_t f = 0; f < fighter_count; f++) {
        const SbFighterSnapshot* ft = &fighters[f];
        uint8_t slot = ft->slot < SB_PEND_SLOTS ? ft->slot : (uint8_t)(SB_PEND_SLOTS - 1u);
        if (bs->hit_cd[slot]) { bs->hit_cd[slot]--; continue; }

        /* A fast ball reaching a raised shield bounces off it (checked a frame of travel early, so the block lands
         * before the ball can touch the body inside the bubble). */
        if (pend_dangerous(bs) && ft->port != bs->owner && ft->shield) {
            float sx = ft->shield_x - bx, sy = ft->shield_y - by;
            float reach = clampf_nan(ft->shield_r, 0.0f, 100.0f) + r + pend_speed(bs);
            if (sx * sx + sy * sy <= reach * reach) {
                float dmg = pend_contact_damage(bs);
                int32_t idmg = (int32_t)dmg;
                if (idmg < 1) idmg = 1;
                bs->omega = -bs->omega * SB_PEND_SHIELD_REST;
                bs->pending_w = 0.0f;
                int32_t lag = lag_frames(dmg);
                if (lag > 255) lag = 255;
                if (lag > (int32_t)bs->hitstop) bs->hitstop = (uint8_t)lag;
                bs->hit_cd[slot] = SB_PEND_COOLDOWN;
                float d = sqrtf(sx * sx + sy * sy), ex = bx, ey = by;
                if (d > 0.0f) { ex = bx + sx * r / d; ey = by + sy * r / d; }
                if (ops && ops->shield_hit) ops->shield_hit(ctx, ft->gobj, idmg, ft->x > bx ? -1.0f : 1.0f, ex, ey);
                continue;
            }
        }

        uint8_t nh = ft->hitbox_count > SB_MAX_HITBOXES ? (uint8_t)SB_MAX_HITBOXES : ft->hitbox_count;
        for (uint8_t h = 0; h < nh; h++) {
            const SbHitboxSnapshot* hb = &ft->hitboxes[h];
            float rr = clampf_nan(hb->radius, 0.0f, 200.0f) + r;
            float qx, qy;
            if (seg_dist2(bx, by, hb->prev_x, hb->prev_y, hb->x, hb->y, &qx, &qy) > rr * rr) continue;
            /* Pushed away from the attacker along the hit's angle (from the left it goes right). */
            float away = bx >= ft->x ? 1.0f : -1.0f;
            float a = (hb->angle == 361 ? SB_PEND_ANGLE_361 : clampf_nan((float)hb->angle, -360.0f, 360.0f))
                      * (SB_PI / 180.0f);
            float vx = cosf(a) * away, vy = sinf(a);
            float dmg = clampf_nan(hb->damage, 0.0f, 999.0f);
            float strength = dmg + clampf_nan((float)hb->bkb, 0.0f, 999.0f) * SB_PEND_BKB_SCALE
                                 + clampf_nan((float)hb->kbg, 0.0f, 999.0f) * SB_PEND_KBG_SCALE;
            bs->pending_w += (vx * c + vy * s) * strength * SB_PEND_IMPULSE / L; /* tangent of rising theta */
            float ldmg = dmg * SB_PEND_LAG_DMG_MUL;
            int32_t idmg = (int32_t)ldmg;
            if (idmg < 1) idmg = 1;
            int32_t lag = lag_frames(ldmg);
            if (lag > 255) lag = 255;
            if (lag > (int32_t)bs->hitstop) bs->hitstop = (uint8_t)lag;
            bs->hit_cd[slot] = SB_PEND_COOLDOWN;
            if (ft->port != bs->owner) {
                bs->owner = ft->port;
                /* new owner: the host shows their colour and stock icon on the shape */
                if (ops && ops->set_owner && bs->desc.jobj_idx != SB_NO_INDEX) ops->set_owner(ctx, bs->desc.jobj_idx, ft->gobj, ft->port);
            }
            if (ops && ops->attacker_hit) ops->attacker_hit(ctx, ft->gobj, hb->index, idmg);
            break;
        }
    }

    /* Rigid pendulum (full loops allowed), frozen during hitstop. A hit against the swing reverses it at full
     * strength instead of only cancelling it; one with the swing adds to it. */
    float max_w = SB_PEND_MAX_SPEED / L;
    if (bs->hitstop) {
        bs->hitstop--;
        if (bs->hitstop == 0u && bs->pending_w != 0.0f) {
            if ((bs->pending_w > 0.0f) != (bs->omega > 0.0f)) bs->omega = bs->pending_w;
            else bs->omega += bs->pending_w;
            bs->pending_w = 0.0f;
        }
        bs->pending_w = clampf_nan(bs->pending_w, -4.0f * max_w, 4.0f * max_w);
    } else {
        bs->omega += bs->pending_w;
        bs->pending_w = 0.0f;
        bs->omega -= SB_PEND_GRAVITY / L * s;
        bs->omega *= SB_PEND_DAMP;
        bs->omega = clampf_nan(bs->omega, -max_w, max_w);
        bs->theta += bs->omega;
        if (bs->theta > SB_PI) bs->theta -= 2.0f * SB_PI;
        if (bs->theta < -SB_PI) bs->theta += 2.0f * SB_PI;
    }
    bs->theta = clampf_nan(bs->theta, -SB_PI, SB_PI);
    if (ops && ops->set_joint_rotation && bs->desc.jobj_idx != SB_NO_INDEX) {
        float px, py;
        sb_pendulum_pivot(&bs->desc, &px, &py);
        ops->set_joint_rotation(ctx, bs->desc.jobj_idx, px, py, bs->theta);
    }
}

/* A bumper's core segment and radius: the capsule inscribed in its (turned) shape. */
static void bumper_core(const SbBehaviourDesc* d, float* ax, float* ay, float* bx, float* by, float* r) {
    float x = clampf_nan(d->x, -20000.0f, 20000.0f), y = clampf_nan(d->y, -20000.0f, 20000.0f);
    float w = clampf_nan(d->w, 0.5f, 4000.0f), h = clampf_nan(d->h, 0.5f, 4000.0f);
    float rot = clampf_nan(d->rot, -2.0f * SB_PI, 2.0f * SB_PI), c = cosf(rot), s = sinf(rot);
    float half = (w > h ? w - h : h - w) * 0.5f, ux = w >= h ? c : -s, uy = w >= h ? s : c;
    *r = (w < h ? w : h) * 0.5f;
    *ax = x - ux * half; *ay = y - uy * half;
    *bx = x + ux * half; *by = y + uy * half;
}

/* The closest points (p on a-b, q on c-d) of two segments and their squared distance. */
static float seg_seg_dist2(float ax, float ay, float bx, float by, float cx, float cy, float dx, float dy,
                           float* px, float* py, float* qx, float* qy) {
    float best, tx, ty, d2;
    /* crossing: distance 0 at the crossing point */
    float rx = bx - ax, ry = by - ay, sx = dx - cx, sy = dy - cy, den = rx * sy - ry * sx;
    if (den != 0.0f) {
        float t = ((cx - ax) * sy - (cy - ay) * sx) / den, u = ((cx - ax) * ry - (cy - ay) * rx) / den;
        if (t >= 0.0f && t <= 1.0f && u >= 0.0f && u <= 1.0f) {
            *px = *qx = ax + rx * t;
            *py = *qy = ay + ry * t;
            return 0.0f;
        }
    }
    best = seg_dist2(cx, cy, ax, ay, bx, by, px, py); *qx = cx; *qy = cy;
    d2 = seg_dist2(dx, dy, ax, ay, bx, by, &tx, &ty);
    if (d2 < best) { best = d2; *px = tx; *py = ty; *qx = dx; *qy = dy; }
    d2 = seg_dist2(ax, ay, cx, cy, dx, dy, &tx, &ty);
    if (d2 < best) { best = d2; *px = ax; *py = ay; *qx = tx; *qy = ty; }
    d2 = seg_dist2(bx, by, cx, cy, dx, dy, &tx, &ty);
    if (d2 < best) { best = d2; *px = bx; *py = by; *qx = tx; *qy = ty; }
    return best;
}

/* A bumper's frame: its cooldowns run down and it flashes after a hit. */
static void step_bumper(SbBehaviourState* bs, const SbHostOps* ops, void* ctx) {
    for (uint32_t i = 0; i < SB_PEND_SLOTS; i++) if (bs->hurt_cd[i]) bs->hurt_cd[i]--;
    if (bs->age > SB_BUMPER_FLASH) bs->age = SB_BUMPER_FLASH;
    if (!bs->age) return;
    bs->age--;
    if (bs->desc.jobj_idx != SB_NO_INDEX && ops && ops->set_tint)
        ops->set_tint(ctx, bs->desc.jobj_idx, bs->age ? SB_BUMPER_FLASH_TINT : 0u);
}

bool sb_pendulum_contact(SbStageState* st, uint8_t slot, uint8_t port, bool shield, float facing,
                         const SbHurtCapsule* caps, uint32_t cap_count, SbStageHit* out) {
    if (!st || !out || !caps) return false;
    memset(out, 0, sizeof(*out));
    if (slot >= SB_PEND_SLOTS) slot = (uint8_t)(SB_PEND_SLOTS - 1u);
    if (cap_count > 32u) cap_count = 32u;
    uint16_t n = st->behav_count > SB_MAX_BEHAVIOURS ? (uint16_t)SB_MAX_BEHAVIOURS : st->behav_count;
    for (uint16_t i = 0; i < n; i++) {
        SbBehaviourState* bs = &st->behaviours[i];
        if (bs->desc.kind != SB_BH_PENDULUM || !pend_dangerous(bs)) continue;
        if (port == bs->owner || bs->hurt_cd[slot] || shield) continue; /* the owner (and their Nana) is immune */
        float bx, by, r = pend_radius(&bs->desc);
        pend_ball(bs, &bx, &by);
        for (uint32_t k = 0; k < cap_count; k++) {
            const SbHurtCapsule* hc = &caps[k];
            float cx, cy, rr = r + clampf_nan(hc->radius, 0.0f, 100.0f);
            if (seg_dist2(bx, by, hc->ax, hc->ay, hc->bx, hc->by, &cx, &cy) > rr * rr) continue;
            /* Launched from the ball's centre through the contact point. A stage hit takes its horizontal
             * direction from the victim's facing (launched backwards), so mirror it for right-facing victims. */
            float deg = atan2f(cy - by, cx - bx) * (180.0f / SB_PI);
            if (!(deg == deg)) deg = 90.0f;
            if (facing > 0.0f) deg = 180.0f - deg;
            if (deg < 0.0f) deg += 360.0f;
            if (deg >= 360.0f) deg -= 360.0f;
            float extra = pend_speed(bs) - SB_PEND_MIN_SPEED;
            out->angle = (int32_t)(deg + 0.5f);
            out->damage = (int32_t)pend_contact_damage(bs);
            out->kbg = (int32_t)(SB_PEND_KBG_BASE + extra * SB_PEND_KBG_PER_SPEED);
            out->wdsk = (int32_t)(SB_PEND_WDSK_BASE + extra * SB_PEND_WDSK_PER_SPEED);
            out->sfx = SB_PEND_HIT_SFX;
            bs->hurt_cd[slot] = SB_PEND_COOLDOWN;
            return true;
        }
    }
    /* Bumpers: the capsule inscribed in the shape, hitting whoever touches it away from it (or straight up). */
    for (uint16_t i = 0; i < n; i++) {
        SbBehaviourState* bs = &st->behaviours[i];
        if (bs->desc.kind != SB_BH_BUMPER || bs->hurt_cd[slot] || shield) continue;
        float ax, ay, bx, by, r;
        bumper_core(&bs->desc, &ax, &ay, &bx, &by, &r);
        for (uint32_t k = 0; k < cap_count; k++) {
            const SbHurtCapsule* hc = &caps[k];
            float hax = clampf_nan(hc->ax, -20000.0f, 20000.0f), hay = clampf_nan(hc->ay, -20000.0f, 20000.0f);
            float hbx = clampf_nan(hc->bx, -20000.0f, 20000.0f), hby = clampf_nan(hc->by, -20000.0f, 20000.0f);
            float px, py, qx, qy, rr = r + clampf_nan(hc->radius, 0.0f, 100.0f);
            if (seg_seg_dist2(ax, ay, bx, by, hax, hay, hbx, hby, &px, &py, &qx, &qy) > rr * rr) continue;
            bool up = (bs->desc.flags & SB_BUMPER_FLAG_UP) != 0;
            float deg = 90.0f; /* straight up, whichever way the fighter faces */
            if (!up) {
                /* from the bumper's core through the hurtbox, mirrored for right-facing victims as the pendulum */
                deg = atan2f(qy - py, qx - px) * (180.0f / SB_PI);
                if (!(deg == deg) || (qx == px && qy == py)) deg = 90.0f;
                if (facing > 0.0f) deg = 180.0f - deg;
                if (deg < 0.0f) deg += 360.0f;
                if (deg >= 360.0f) deg -= 360.0f;
            }
            out->angle = (int32_t)(deg + 0.5f) % 360;
            out->damage = up ? SB_BUMPER_UP_DAMAGE : SB_BUMPER_DAMAGE;
            out->kbg = up ? SB_BUMPER_UP_KBG : SB_BUMPER_KBG;
            out->wdsk = up ? SB_BUMPER_UP_WDSK : SB_BUMPER_WDSK;
            bs->hurt_cd[slot] = SB_BUMPER_COOLDOWN;
            bs->age = SB_BUMPER_FLASH;
            return true;
        }
    }
    return false;
}

/* ---- Seesaw (melee-physics-stages tools/physics_stages/seesaw.c) ---- */

static float seesaw_max_tilt(const SbBehaviourDesc* d) {
    float a = clampf_nan(d->param_a, 0.0f, SB_SEESAW_MAX_TILT);
    if (a == 0.0f) a = SB_SEESAW_DEFAULT_TILT;
    if (a < SB_SEESAW_MIN_TILT) a = SB_SEESAW_MIN_TILT;
    return a * (SB_PI / 180.0f);
}

/* One frame of the plank: fighters standing on it (weight x distance, landings), attacks touching it, a slide for
 * still fighters, a launch for one on an end rising fast; then the spring, damping, speed limit and the stops. */
static void step_seesaw(SbBehaviourState* bs, const SbFighterSnapshot* fighters, uint32_t fighter_count,
                        const SbHostOps* ops, void* ctx) {
    float cx = clampf_nan(bs->desc.x, -20000.0f, 20000.0f), cy = clampf_nan(bs->desc.y, -20000.0f, 20000.0f);
    float half_len = clampf_nan(bs->desc.w, 1.0f, 4000.0f) * 0.5f;
    float half_th = clampf_nan(bs->desc.h, 0.5f, 4000.0f) * 0.5f;
    float max_tilt = seesaw_max_tilt(&bs->desc);
    bs->theta = clampf_nan(bs->theta, -max_tilt, max_tilt);
    bs->omega = clampf_nan(bs->omega, -SB_SEESAW_MAX_OMEGA, SB_SEESAW_MAX_OMEGA);
    float base = clampf_nan(bs->desc.rot, -2.0f * SB_PI, 2.0f * SB_PI);
    float ang = base + bs->theta, c = cosf(ang), s = sinf(ang);
    float alpha = -SB_SEESAW_SPRING * bs->theta;
    for (uint32_t i = 0; i < SB_PEND_SLOTS; i++) {
        if (bs->hit_cd[i]) bs->hit_cd[i]--;
        if (bs->launch_cd[i]) bs->launch_cd[i]--;
    }

    for (uint32_t f = 0; f < fighter_count; f++) {
        const SbFighterSnapshot* ft = &fighters[f];
        uint8_t slot = ft->slot < SB_PEND_SLOTS ? ft->slot : (uint8_t)(SB_PEND_SLOTS - 1u);
        uint16_t bit = (uint16_t)(1u << slot);
        float dx = clampf_nan(ft->x, -20000.0f, 20000.0f) - cx, dy = clampf_nan(ft->y, -20000.0f, 20000.0f) - cy;
        float xl = dx * c + dy * s; /* along the plank from its pivot */
        float w = clampf_nan(ft->weight, 0.0f, 1000.0f);
        bool on = ft->grounded && ft->floor_group >= 0 && (int32_t)bs->desc.group_idx == ft->floor_group;
        if (on) {
            if (xl > half_len) xl = half_len;
            if (xl < -half_len) xl = -half_len;
            alpha -= w * xl * SB_SEESAW_WEIGHT_K;
            if (bs->air_mask & bit)
                bs->omega -= SB_SEESAW_LAND_K * w * fabsf(clampf_nan(bs->last_vy[slot], -50.0f, 50.0f)) * xl;
            if (ft->idle && !ft->state_owns_pos && fabsf(bs->theta) > SB_SEESAW_SLIDE_MIN && ops && ops->apply_conveyor) {
                /* downhill, along the plank: when it tips clockwise (theta < 0) the right end is low */
                float v = -sinf(bs->theta) * SB_SEESAW_SLIDE;
                ops->apply_conveyor(ctx, ft->gobj, v * c, v * s);
            }
            float up = bs->omega * xl; /* how fast the end under the fighter rises */
            if (up > SB_SEESAW_LAUNCH_V && !bs->launch_cd[slot] && !ft->state_owns_pos) {
                float kb = SB_SEESAW_LAUNCH_BASE + (up - SB_SEESAW_LAUNCH_V) * SB_SEESAW_LAUNCH_PER;
                if (kb > SB_SEESAW_LAUNCH_MAX) kb = SB_SEESAW_LAUNCH_MAX;
                bs->launch_kb[slot] = (uint8_t)kb;
                bs->launch_cd[slot] = SB_SEESAW_LAUNCH_CD;
            }
        }
        if (ft->grounded) {
            bs->air_mask &= (uint16_t)~bit;
            bs->last_vy[slot] = 0.0f;
        } else {
            bs->air_mask |= bit;
            bs->last_vy[slot] = clampf_nan(ft->vel_y, -50.0f, 50.0f);
        }

        /* Attacks touching the plank push it along the vertical part of their launch angle. */
        if (bs->hit_cd[slot]) continue;
        uint8_t nh = ft->hitbox_count > SB_MAX_HITBOXES ? (uint8_t)SB_MAX_HITBOXES : ft->hitbox_count;
        for (uint8_t h = 0; h < nh; h++) {
            const SbHitboxSnapshot* hb = &ft->hitboxes[h];
            float hx = clampf_nan(hb->x, -20000.0f, 20000.0f) - cx, hy = clampf_nan(hb->y, -20000.0f, 20000.0f) - cy;
            float hxl = hx * c + hy * s, hyl = -hx * s + hy * c;
            float r = clampf_nan(hb->radius, 0.0f, 200.0f) + SB_SEESAW_REACH;
            if (fabsf(hxl) > half_len + r || fabsf(hyl) > half_th + r) continue;
            float a = (hb->angle == 361 ? SB_PEND_ANGLE_361 : clampf_nan((float)hb->angle, -360.0f, 360.0f))
                      * (SB_PI / 180.0f);
            float strength = clampf_nan(hb->damage, 0.0f, 999.0f)
                             + clampf_nan((float)hb->bkb, 0.0f, 999.0f) * SB_PEND_BKB_SCALE
                             + clampf_nan((float)hb->kbg, 0.0f, 999.0f) * SB_PEND_KBG_SCALE;
            if (hxl > half_len) hxl = half_len;
            if (hxl < -half_len) hxl = -half_len;
            bs->omega += sinf(a) * SB_SEESAW_ATK_K * strength * hxl;
            bs->hit_cd[slot] = SB_SEESAW_ATK_CD;
            break;
        }
    }

    bs->omega = (bs->omega + alpha) * SB_SEESAW_DAMP;
    bs->omega = clampf_nan(bs->omega, -SB_SEESAW_MAX_OMEGA, SB_SEESAW_MAX_OMEGA);
    bs->theta += bs->omega;
    if (bs->theta > max_tilt) { bs->theta = max_tilt; if (bs->omega > 0.0f) bs->omega = -bs->omega * SB_SEESAW_BOUNCE; }
    if (bs->theta < -max_tilt) { bs->theta = -max_tilt; if (bs->omega < 0.0f) bs->omega = -bs->omega * SB_SEESAW_BOUNCE; }
    bs->theta = clampf_nan(bs->theta, -max_tilt, max_tilt);
    if (ops && ops->set_joint_rotation && bs->desc.jobj_idx != SB_NO_INDEX)
        ops->set_joint_rotation(ctx, bs->desc.jobj_idx, cx, cy, bs->theta);
}


static void wear_set_solid(SbBehaviourState* bs, bool solid, const SbHostOps* ops, void* ctx);

/* Which plank of the bridge a floor group is, or -1. */
static int bridge_plank_of(const SbStageState* st, const SbBridgeState* b, int32_t group) {
    if (group < 0) return -1;
    for (uint8_t k = 0; k < b->n; k++)
        if ((int32_t)st->behaviours[b->member[k]].desc.group_idx == group) return k;
    return -1;
}

/* Where (px, py) falls along plank k (0 its left node, 1 its right), from the nodes. */
static float bridge_u(const SbBridgeState* b, int k, float px, float py) {
    float ax = b->x[k], ay = b->y[k], ux = b->x[k + 1] - ax, uy = b->y[k + 1] - ay, uu = ux * ux + uy * uy;
    float u = uu > 0.0f ? ((px - ax) * ux + (py - ay) * uy) / uu : 0.5f;
    if (!(u == u)) u = 0.5f;
    return u < 0.0f ? 0.0f : u > 1.0f ? 1.0f : u;
}

static void bridge_set_coll(SbStageState* st, SbBridgeState* b, int k, bool on, const SbHostOps* ops, void* ctx) {
    uint16_t bit = (uint16_t)(1u << k);
    if (((b->coll_on & bit) != 0) == on) return;
    b->coll_on ^= bit;
    wear_set_solid(&st->behaviours[b->member[k]], on, ops, ctx);
}

static void step_bridge(SbStageState* st, SbBridgeState* b, const SbFighterSnapshot* fighters, uint32_t fighter_count,
                        const SbHostOps* ops, void* ctx) {
    uint8_t n = b->n > SB_BRIDGE_MAX_PLANKS ? (uint8_t)SB_BRIDGE_MAX_PLANKS : b->n;
    if (n == 0) return;
    float acc[SB_BRIDGE_MAX_PLANKS + 1];
    memset(acc, 0, sizeof(acc));
    for (uint32_t i = 0; i < SB_PEND_SLOTS; i++) {
        if (b->atk_cd[i]) b->atk_cd[i]--;
        if (b->launch_cd[i]) b->launch_cd[i]--;
    }

    /* Fighters: weight, landings, attacks on planks, launches. */
    for (uint32_t f = 0; f < fighter_count; f++) {
        const SbFighterSnapshot* ft = &fighters[f];
        uint8_t slot = ft->slot < SB_PEND_SLOTS ? ft->slot : (uint8_t)(SB_PEND_SLOTS - 1u);
        uint16_t bit = (uint16_t)(1u << slot);
        float fx = clampf_nan(ft->x, -20000.0f, 20000.0f), fy = clampf_nan(ft->y, -20000.0f, 20000.0f);
        float w = clampf_nan(ft->weight, 0.0f, 1000.0f);
        int k = ft->grounded ? bridge_plank_of(st, b, ft->floor_group) : -1;
        if (k >= 0 && k != b->brk) {
            float u = bridge_u(b, k, fx, fy);
            if (b->mode == 0) {
                acc[k] -= w * SB_BRIDGE_WEIGHT_K * (1.0f - u);
                acc[k + 1] -= w * SB_BRIDGE_WEIGHT_K * u;
                if (b->air_mask & bit) {
                    float imp = SB_BRIDGE_LAND_K * w * fabsf(clampf_nan(b->last_vy[slot], -50.0f, 50.0f));
                    b->vy[k] -= imp * (1.0f - u);
                    b->vy[k + 1] -= imp * u;
                }
                float nv = b->vy[k] + (b->vy[k + 1] - b->vy[k]) * u;
                if (nv > SB_BRIDGE_LAUNCH_V && !b->launch_cd[slot] && !ft->state_owns_pos) {
                    float kb = SB_BRIDGE_LAUNCH_BASE + (nv - SB_BRIDGE_LAUNCH_V) * SB_BRIDGE_LAUNCH_PER;
                    if (kb > SB_BRIDGE_LAUNCH_MAX) kb = SB_BRIDGE_LAUNCH_MAX;
                    b->launch_kb[slot] = (uint8_t)kb;
                    b->launch_cd[slot] = 60u;
                }
            } else if (b->mode == 1) {
                b->vy[k] -= w * SB_BRIDGE_WEIGHT2_K * (1.0f - u);
                b->vy[k + 1] -= w * SB_BRIDGE_WEIGHT2_K * u;
            }
        }
        if (ft->grounded) { b->air_mask &= (uint16_t)~bit; b->last_vy[slot] = 0.0f; }
        else { b->air_mask |= bit; b->last_vy[slot] = clampf_nan(ft->vel_y, -50.0f, 50.0f); }

        if (b->atk_cd[slot] || b->mode == 2) continue;
        uint8_t nh = ft->hitbox_count > SB_MAX_HITBOXES ? (uint8_t)SB_MAX_HITBOXES : ft->hitbox_count;
        for (uint8_t h = 0; h < nh; h++) {
            const SbHitboxSnapshot* hb = &ft->hitboxes[h];
            float hx = clampf_nan(hb->x, -20000.0f, 20000.0f), hy = clampf_nan(hb->y, -20000.0f, 20000.0f);
            float r = clampf_nan(hb->radius, 0.0f, 200.0f) + SB_BRIDGE_REACH;
            int best = -1;
            float bu = 0.0f, bd = r * r;
            for (uint8_t j = 0; j < n; j++) {
                if ((int)j == b->brk) continue;
                float u = bridge_u(b, j, hx, hy);
                float cx = b->x[j] + (b->x[j + 1] - b->x[j]) * u, cy = b->y[j] + (b->y[j + 1] - b->y[j]) * u;
                float d = (hx - cx) * (hx - cx) + (hy - cy) * (hy - cy);
                if (d <= bd) { bd = d; best = j; bu = u; }
            }
            if (best < 0) continue;
            float a = (hb->angle == 361 ? SB_PEND_ANGLE_361 : clampf_nan((float)hb->angle, -360.0f, 360.0f))
                      * (SB_PI / 180.0f);
            float str = clampf_nan(hb->damage, 0.0f, 999.0f)
                        + clampf_nan((float)hb->bkb, 0.0f, 999.0f) * SB_PEND_BKB_SCALE
                        + clampf_nan((float)hb->kbg, 0.0f, 999.0f) * SB_PEND_KBG_SCALE;
            if (b->mode == 0) {
                float push = sinf(a) * SB_BRIDGE_ATK_K * str;
                b->vy[best] += push * (1.0f - bu);
                b->vy[best + 1] += push * bu;
            } else {
                float face = ft->facing < 0.0f ? -1.0f : 1.0f;
                float px = cosf(a) * face * SB_BRIDGE_ATK2_K * str, py = sinf(a) * SB_BRIDGE_ATK2_K * str;
                b->vx[best] += px * (1.0f - bu); b->vy[best] += py * (1.0f - bu);
                b->vx[best + 1] += px * bu;      b->vy[best + 1] += py * bu;
            }
            b->atk_cd[slot] = SB_BRIDGE_ATK_CD;
            break;
        }
    }

    if (b->mode == 0) {
        /* Intact: a damped string pulled toward its drawn shape (ends pinned). */
        for (uint8_t i = 1; i < n; i++) {
            float lap = b->y[i - 1] - 2.0f * b->y[i] + b->y[i + 1];
            float lap0 = b->ry[i - 1] - 2.0f * b->ry[i] + b->ry[i + 1];
            float a = SB_BRIDGE_TENSION * (lap - lap0) + acc[i];
            b->vy[i] = clampf_nan((b->vy[i] + a) * SB_BRIDGE_DAMP, -SB_BRIDGE_MAX_VY, SB_BRIDGE_MAX_VY);
        }
        for (uint8_t i = 1; i < n; i++) {
            b->y[i] = clampf_nan(b->y[i] + b->vy[i], b->ry[i] + SB_BRIDGE_MIN_DY, b->ry[i] + SB_BRIDGE_MAX_DY);
            b->x[i] = b->rx[i];
            b->vx[i] = 0.0f;
        }
        /* A plank held too far below its rest, or yanked hard, snaps the bridge. */
        for (uint8_t k = 0; k < n; k++) {
            float dip = (b->ry[k] + b->ry[k + 1] - b->y[k] - b->y[k + 1]) * 0.5f;
            if (dip > SB_BRIDGE_HARD_DIP || (dip > SB_BRIDGE_BREAK_DIP && ++b->over[k] > SB_BRIDGE_BREAK_FRAMES)) {
                memset(b->over, 0, sizeof(b->over));
                for (uint8_t i = 0; i <= n; i++) b->vx[i] = 0.0f;
                b->mode = 1;
                b->brk = (int8_t)k;
                b->timer = SB_BRIDGE_HANG_FRAMES;
                const SbBehaviourState* ps = &st->behaviours[b->member[k]];
                if (ps->desc.jobj_idx != SB_NO_INDEX && ops && ops->set_joint_hidden) ops->set_joint_hidden(ctx, ps->desc.jobj_idx, true);
                bridge_set_coll(st, b, k, false, ops, ctx);
                if (ops && ops->play_sound) ops->play_sound(ctx, SB_BRIDGE_SNAP_SFX);
                break;
            } else if (dip <= SB_BRIDGE_BREAK_DIP) {
                b->over[k] = 0;
            }
        }
    } else if (b->mode == 1) {
        /* Snapped: both halves hang from their ends as a rope (Verlet, rigid planks, the snapped link left out). */
        float ox[SB_BRIDGE_MAX_PLANKS + 1], oy[SB_BRIDGE_MAX_PLANKS + 1];
        for (uint8_t i = 1; i < n; i++) {
            ox[i] = b->x[i]; oy[i] = b->y[i];
            b->vx[i] = clampf_nan(b->vx[i] * SB_BRIDGE_DAMP2, -20.0f, 20.0f);
            b->vy[i] = clampf_nan((b->vy[i] - SB_BRIDGE_G2) * SB_BRIDGE_DAMP2, -20.0f, 20.0f);
            b->x[i] += b->vx[i];
            b->y[i] += b->vy[i];
        }
        for (uint32_t it = 0; it < SB_BRIDGE_ITER; it++) {
            for (uint8_t k = 0; k < n; k++) {
                if ((int)k == b->brk) continue;
                float ddx = b->x[k + 1] - b->x[k], ddy = b->y[k + 1] - b->y[k];
                float d = sqrtf(ddx * ddx + ddy * ddy);
                if (!(d > 0.0f)) continue;
                float diff = (d - b->len[k]) / d;
                bool fa = k > 0, fb = k + 1 < n; /* the outer nodes are pinned */
                if (fa && fb) {
                    b->x[k] += ddx * diff * 0.5f;     b->y[k] += ddy * diff * 0.5f;
                    b->x[k + 1] -= ddx * diff * 0.5f; b->y[k + 1] -= ddy * diff * 0.5f;
                } else if (fa) {
                    b->x[k] += ddx * diff;            b->y[k] += ddy * diff;
                } else if (fb) {
                    b->x[k + 1] -= ddx * diff;        b->y[k + 1] -= ddy * diff;
                }
            }
        }
        for (uint8_t i = 1; i < n; i++) {
            b->x[i] = clampf_nan(b->x[i], b->rx[i] - 4000.0f, b->rx[i] + 4000.0f);
            b->y[i] = clampf_nan(b->y[i], b->ry[i] - 4000.0f, b->ry[i] + 4000.0f);
            b->vx[i] = b->x[i] - ox[i];
            b->vy[i] = b->y[i] - oy[i];
        }
        if (b->timer) b->timer--;
        if (b->timer == 0) {
            for (uint8_t i = 0; i <= n; i++) { b->sx[i] = b->x[i]; b->sy[i] = b->y[i]; }
            b->mode = 2;
            b->timer = SB_BRIDGE_REEL_FRAMES;
        }
    } else {
        /* Reeling: both halves eased back into the drawn shape; the snapped plank returns two fifths of the way in. */
        if (b->timer) b->timer--;
        float k = 1.0f - (float)b->timer / (float)SB_BRIDGE_REEL_FRAMES;
        float e = k * k * (3.0f - 2.0f * k);
        for (uint8_t i = 0; i <= n; i++) {
            b->x[i] = b->sx[i] + (b->rx[i] - b->sx[i]) * e;
            b->y[i] = b->sy[i] + (b->ry[i] - b->sy[i]) * e;
            b->vx[i] = b->vy[i] = 0.0f;
        }
        if (b->brk >= 0 && (uint32_t)b->timer * 5u <= SB_BRIDGE_REEL_FRAMES * 2u) {
            const SbBehaviourState* ps = &st->behaviours[b->member[b->brk]];
            if (ps->desc.jobj_idx != SB_NO_INDEX && ops && ops->set_joint_hidden) ops->set_joint_hidden(ctx, ps->desc.jobj_idx, false);
            bridge_set_coll(st, b, b->brk, true, ops, ctx);
            b->brk = -1;
        }
        if (b->timer == 0) {
            b->mode = 0;
            for (uint8_t j = 0; j < n; j++) bridge_set_coll(st, b, j, true, ops, ctx);
        }
    }

    /* Planks: where each one is (offset of its middle and turn from the drawn shape), and, hanging, whether it still
     * collides. */
    for (uint8_t k = 0; k < n; k++) {
        const SbBehaviourState* ps = &st->behaviours[b->member[k]];
        float ddx = b->x[k + 1] - b->x[k], ddy = b->y[k + 1] - b->y[k];
        float rdx = b->rx[k + 1] - b->rx[k], rdy = b->ry[k + 1] - b->ry[k];
        float ang = atan2f(ddy, ddx) - atan2f(rdy, rdx);
        if (!(ang == ang)) ang = 0.0f;
        while (ang > SB_PI) ang -= 2.0f * SB_PI;
        while (ang < -SB_PI) ang += 2.0f * SB_PI;
        float ox = (b->x[k] + b->x[k + 1] - b->rx[k] - b->rx[k + 1]) * 0.5f;
        float oy = (b->y[k] + b->y[k + 1] - b->ry[k] - b->ry[k + 1]) * 0.5f;
        if (b->mode == 1 && (int)k != b->brk) {
            float len = sqrtf(ddx * ddx + ddy * ddy);
            float as = len > 0.0f ? fabsf(ddy) / len : 0.0f;
            bool on = (b->coll_on >> k) & 1u;
            bool want = on ? as < SB_BRIDGE_COLL_OFF_SIN : as < SB_BRIDGE_COLL_ON_SIN;
            if (ddx < 0.0f) want = false; /* hanging past vertical */
            bridge_set_coll(st, b, k, want, ops, ctx);
        }
        if (ps->desc.jobj_idx == SB_NO_INDEX || !ops) continue;
        if (ops->set_joint_offset) ops->set_joint_offset(ctx, ps->desc.jobj_idx, ox, oy);
        if (ops->set_joint_rotation)
            ops->set_joint_rotation(ctx, ps->desc.jobj_idx, (b->x[k] + b->x[k + 1]) * 0.5f, (b->y[k] + b->y[k + 1]) * 0.5f, ang);
        if (ops->set_joint_scale) { /* stretched between its nodes, as the old planks' joint scale */
            float len = sqrtf(ddx * ddx + ddy * ddy), rlen = sqrtf(rdx * rdx + rdy * rdy);
            float sc = rlen > 0.01f ? len / rlen : 1.0f;
            ops->set_joint_scale(ctx, ps->desc.jobj_idx, clampf_nan(sc, 0.25f, 4.0f));
        }
    }
}

bool sb_seesaw_launch(SbStageState* st, uint8_t slot, SbStageHit* out) {
    if (!st || !out) return false;
    memset(out, 0, sizeof(*out));
    if (slot >= SB_PEND_SLOTS) slot = (uint8_t)(SB_PEND_SLOTS - 1u);
    for (uint32_t c = 0; c < SB_MAX_BRIDGES; c++) {
        SbBridgeState* b = &st->bridges[c];
        if (!b->n || !b->launch_kb[slot]) continue;
        out->damage = 1;
        out->angle = 90;
        out->kbg = 100;
        out->wdsk = b->launch_kb[slot];
        b->launch_kb[slot] = 0;
        return true;
    }
    uint16_t n = st->behav_count > SB_MAX_BEHAVIOURS ? (uint16_t)SB_MAX_BEHAVIOURS : st->behav_count;
    for (uint16_t i = 0; i < n; i++) {
        SbBehaviourState* bs = &st->behaviours[i];
        if ((bs->desc.kind != SB_BH_SEESAW && bs->desc.kind != SB_BH_TOPPLE) || !bs->launch_kb[slot]) continue;
        out->damage = 1;
        out->angle = 90; /* straight up, whichever way the fighter faces */
        out->kbg = 100;
        out->wdsk = bs->launch_kb[slot];
        bs->launch_kb[slot] = 0;
        return true;
    }
    return false;
}

/* ---- Worn crumble (Crumble Tiles' tiles: tools/physics_stages/crumble_tiles.c in melee-physics-stages) ---- */

static bool crumble_worn(const SbBehaviourDesc* d) {
    return d->param_a == d->param_a && d->param_a >= 1.0f;
}

static uint16_t wear_max(const SbBehaviourDesc* d) {
    return (uint16_t)clampf_nan(d->param_a, 1.0f, SB_WEAR_MAX_FRAMES);
}

static void wear_add(SbBehaviourState* bs, uint32_t n) {
    uint32_t w = (uint32_t)bs->timer + n;
    bs->timer = (uint16_t)(w > 0xFFFFu ? 0xFFFFu : w);
}

/* The shape's top, unrotated: its centre x, its half width and the y of its top. */
static void wear_top(const SbBehaviourDesc* d, float* cx, float* hw, float* top) {
    *cx = clampf_nan(d->x, -20000.0f, 20000.0f);
    *hw = clampf_nan(d->w, 0.0f, 2000.0f) * 0.5f;
    *top = clampf_nan(d->y, -20000.0f, 20000.0f) + clampf_nan(d->h, 0.0f, 2000.0f) * 0.5f;
}

/* Fighters hanging on its ledge wear it a point a frame, and downward hits on its top by their strength. A fighter
 * on a ledge wears only the nearest worn crumble whose near top corner is just ahead of it, as the old stage did. */
static void wear_from_fighters(SbStageState* st, const SbFighterSnapshot* fighters, uint32_t fighter_count) {
    for (uint32_t f = 0; f < fighter_count; f++) {
        const SbFighterSnapshot* ft = &fighters[f];
        if (!ft->on_ledge) continue;
        float fx = clampf_nan(ft->x, -20000.0f, 20000.0f), fy = clampf_nan(ft->y, -20000.0f, 20000.0f);
        float dir = ft->facing < 0.0f ? -1.0f : 1.0f;
        int best = -1;
        float best_d = SB_WEAR_HANG_REACH;
        for (uint16_t i = 0; i < st->behav_count; i++) {
            SbBehaviourState* bs = &st->behaviours[i];
            if (bs->desc.kind != SB_BH_CRUMBLE || !crumble_worn(&bs->desc) || bs->phase == SB_PHASE_FALLING ||
                bs->phase == SB_PHASE_GONE || bs->phase == SB_PHASE_GROWING) continue;
            float cx, hw, top;
            wear_top(&bs->desc, &cx, &hw, &top);
            if (!(fy < top + SB_WEAR_STAND_TOL && fy > top - SB_WEAR_HANG_DEPTH)) continue;
            float d = (cx - dir * hw - fx) * dir;
            if (d > -SB_WEAR_HANG_BACK && d < best_d) { best_d = d; best = (int)i; }
        }
        if (best >= 0) wear_add(&st->behaviours[best], 1u);
    }
    for (uint16_t i = 0; i < st->behav_count; i++) {
        SbBehaviourState* bs = &st->behaviours[i];
        if (bs->desc.kind != SB_BH_CRUMBLE || !crumble_worn(&bs->desc)) continue;
        for (uint32_t k = 0; k < SB_PEND_SLOTS; k++) if (bs->hit_cd[k]) bs->hit_cd[k]--;
        float per = clampf_nan(bs->desc.param_b, 0.0f, SB_WEAR_METEOR_MAX);
        if (per <= 0.0f || bs->phase == SB_PHASE_FALLING || bs->phase == SB_PHASE_GONE || bs->phase == SB_PHASE_GROWING)
            continue;
        float cx, hw, top;
        wear_top(&bs->desc, &cx, &hw, &top);
        for (uint32_t f = 0; f < fighter_count; f++) {
            const SbFighterSnapshot* ft = &fighters[f];
            uint8_t slot = ft->slot < SB_PEND_SLOTS ? ft->slot : (uint8_t)(SB_PEND_SLOTS - 1u);
            if (bs->hit_cd[slot]) continue;
            uint8_t nh = ft->hitbox_count > SB_MAX_HITBOXES ? (uint8_t)SB_MAX_HITBOXES : ft->hitbox_count;
            for (uint8_t h = 0; h < nh; h++) {
                const SbHitboxSnapshot* hb = &ft->hitboxes[h];
                if (hb->angle == 361) continue;
                float hx = clampf_nan(hb->x, -20000.0f, 20000.0f), hy = clampf_nan(hb->y, -20000.0f, 20000.0f);
                if (fabsf(hx - cx) > hw) continue;
                if (fabsf(hy - top) > clampf_nan(hb->radius, 0.0f, 200.0f) + SB_WEAR_HIT_REACH) continue;
                float a = clampf_nan((float)hb->angle, -360.0f, 360.0f) * (SB_PI / 180.0f);
                if (sinf(a) > SB_WEAR_DOWN_SIN) continue;
                float strength = clampf_nan(hb->damage, 0.0f, 999.0f)
                                 + clampf_nan((float)hb->bkb, 0.0f, 999.0f) * SB_PEND_BKB_SCALE
                                 + clampf_nan((float)hb->kbg, 0.0f, 999.0f) * SB_PEND_KBG_SCALE;
                if (strength < SB_WEAR_HIT_MIN_STR) continue;
                wear_add(bs, (uint32_t)(strength * per));
                bs->hit_cd[slot] = SB_WEAR_HIT_COOLDOWN;
                break;
            }
        }
    }
}

static void wear_set_tint(SbBehaviourState* bs, uint32_t rgb, const SbHostOps* ops, void* ctx) {
    if (bs->tint == rgb) return;
    bs->tint = rgb;
    if (ops && ops->set_tint && bs->desc.jobj_idx != SB_NO_INDEX) ops->set_tint(ctx, bs->desc.jobj_idx, rgb);
}

static void wear_set_solid(SbBehaviourState* bs, bool solid, const SbHostOps* ops, void* ctx) {
    if (bs->desc.group_idx == SB_NO_INDEX || !ops) return;
    if (ops->set_solid) ops->set_solid(ctx, bs->desc.group_idx, solid);
    else if (ops->set_group_enabled) ops->set_group_enabled(ctx, bs->desc.group_idx, solid);
}

static void wear_offset(SbBehaviourState* bs, float dx, float dy, const SbHostOps* ops, void* ctx) {
    if (bs->desc.jobj_idx != SB_NO_INDEX && ops && ops->set_joint_offset) ops->set_joint_offset(ctx, bs->desc.jobj_idx, dx, dy);
}

static void wear_set_counter(SbBehaviourState* bs, uint16_t tenths, const SbHostOps* ops, void* ctx) {
    if (bs->counter == tenths) return;
    bs->counter = tenths;
    if (ops && ops->set_counter && bs->desc.jobj_idx != SB_NO_INDEX) ops->set_counter(ctx, bs->desc.jobj_idx, tenths);
}

static void wear_turn(SbBehaviourState* bs, float theta, const SbHostOps* ops, void* ctx) {
    if (bs->desc.jobj_idx == SB_NO_INDEX || !ops || !ops->set_joint_rotation) return;
    ops->set_joint_rotation(ctx, bs->desc.jobj_idx, clampf_nan(bs->desc.x, -20000.0f, 20000.0f),
                            clampf_nan(bs->desc.y, -20000.0f, 20000.0f) + bs->fall_y, theta);
}

static void wear_scale(SbBehaviourState* bs, float sx, const SbHostOps* ops, void* ctx) {
    if (bs->desc.jobj_idx != SB_NO_INDEX && ops && ops->set_joint_scale) ops->set_joint_scale(ctx, bs->desc.jobj_idx, sx);
}

/* One worn crumble's frame; stood: fighters standing on it this frame (each wears it a point). Crumble Tiles'
 * tile: it shows the time left under it, cracks, shakes and darkens past half wear, tumbles out of view without
 * collision, then unfolds back in once its space is clear. */
static void step_worn_crumble(SbBehaviourState* bs, uint16_t index, uint32_t stood,
                              const SbFighterSnapshot* fighters, uint32_t fighter_count, const SbHostOps* ops, void* ctx) {
    uint16_t wmax = wear_max(&bs->desc);
    uint16_t half = (uint16_t)(wmax / 2u);
    uint16_t regrow = bs->desc.period ? bs->desc.period : SB_REGROW_FRAMES;
    if (bs->age < 0xFFFFu) bs->age++;
    if (bs->phase > SB_PHASE_GROWING) bs->phase = SB_PHASE_IDLE;

    if (bs->phase == SB_PHASE_GROWING) {
        if (++bs->timer >= SB_WEAR_GROW_FRAMES) {
            bs->phase = SB_PHASE_IDLE;
            bs->timer = 0;
            wear_scale(bs, 1.0f, ops, ctx);
        } else {
            wear_scale(bs, SB_WEAR_GROW_MIN + (1.0f - SB_WEAR_GROW_MIN) * (float)bs->timer / (float)SB_WEAR_GROW_FRAMES,
                       ops, ctx);
        }
        return; /* nothing wears it while it unfolds, as the old stage */
    }
    if (bs->phase == SB_PHASE_IDLE || bs->phase == SB_PHASE_SHAKING) {
        wear_add(bs, stood);
        if (bs->timer >= wmax) {
            bs->phase = SB_PHASE_FALLING;
            bs->timer = 0;
            bs->fall_y = 0.0f;
            wear_set_solid(bs, false, ops, ctx);
            wear_set_counter(bs, 0u, ops, ctx);
            if (ops && ops->play_sound) ops->play_sound(ctx, SB_WEAR_SFX_FALL);
            return; /* it starts falling next frame, as the old stage */
        } else {
            if (bs->timer >= half && bs->timer > 0u && bs->phase == SB_PHASE_IDLE) {
                bs->phase = SB_PHASE_SHAKING; /* cracked: the crack sounds once */
                if (ops && ops->play_sound) ops->play_sound(ctx, SB_WEAR_SFX_CRACK);
            }
            float dx = 0.0f;
            if (bs->phase == SB_PHASE_SHAKING && wmax > half) {
                float amt = (float)(bs->timer - half) / (float)(wmax - half);
                dx = SB_WEAR_SHAKE_AMP * amt * sinf((float)((uint32_t)bs->age + 7u * index) * SB_WEAR_SHAKE_SPEED);
            }
            wear_offset(bs, dx, 0.0f, ops, ctx);
            float lvl = 1.0f - (1.0f - SB_WEAR_DARKEST) * ((float)bs->timer / (float)wmax);
            uint32_t c = (uint32_t)(255.0f * lvl);
            wear_set_tint(bs, bs->timer ? (0x01000000u | (c << 16) | (c << 8) | c) : 0u, ops, ctx);
            /* the time left, in tenths of a second of one fighter standing, rounded up ("2.0" .. "0.1") */
            uint32_t rem = (uint32_t)(wmax - bs->timer), tenths = rem < 1u ? 1u : (rem * 10u + 59u) / 60u;
            wear_set_counter(bs, bs->timer ? (uint16_t)(tenths > 99u ? 99u : tenths) : 0u, ops, ctx); /* two digits */
            return;
        }
    }
    if (bs->phase == SB_PHASE_FALLING) {
        bs->timer++;
        float t = (float)bs->timer;
        bs->fall_y = -0.5f * SB_WEAR_FALL_G * t * (t + 1.0f);
        wear_offset(bs, 0.0f, bs->fall_y, ops, ctx);
        wear_turn(bs, ((index & 1u) ? SB_WEAR_FALL_SPIN : -SB_WEAR_FALL_SPIN) * t, ops, ctx);
        if (bs->timer >= SB_WEAR_FALL_FRAMES) {
            bs->phase = SB_PHASE_GONE;
            bs->timer = 0;
            if (bs->desc.jobj_idx != SB_NO_INDEX && ops && ops->set_joint_hidden) ops->set_joint_hidden(ctx, bs->desc.jobj_idx, true);
        }
        return;
    }
    /* Gone: back after `regrow` frames, once nobody is in its space, unfolding from a sliver. */
    if (bs->timer < regrow) { bs->timer++; return; }
    if (!shape_clear_of_fighters(&bs->desc, fighters, fighter_count)) return;
    bs->phase = SB_PHASE_GROWING;
    bs->timer = 0;
    bs->fall_y = 0.0f;
    wear_offset(bs, 0.0f, 0.0f, ops, ctx);
    wear_turn(bs, 0.0f, ops, ctx);
    wear_scale(bs, SB_WEAR_GROW_MIN, ops, ctx);
    wear_set_tint(bs, 0u, ops, ctx);
    if (bs->desc.jobj_idx != SB_NO_INDEX && ops && ops->set_joint_hidden) ops->set_joint_hidden(ctx, bs->desc.jobj_idx, false);
    wear_set_solid(bs, true, ops, ctx);
}

/* ---- Topple (Topple Towers' pillars: tools/physics_stages/topple_towers.c in melee-physics-stages) ---- */

static float topple_damage_max(const SbBehaviourDesc* d) {
    float a = clampf_nan(d->param_a, 0.0f, SB_TOPPLE_MAX_DAMAGE);
    return a < 1.0f ? SB_TOPPLE_DEFAULT_DAMAGE : a;
}

/* (x, y) in the standing shape's own frame (from its centre, unrotated). */
static void topple_local(const SbBehaviourDesc* d, float x, float y, float* lx, float* ly) {
    float rot = clampf_nan(d->rot, -2.0f * SB_PI, 2.0f * SB_PI), c = cosf(rot), s = sinf(rot);
    float dx = clampf_nan(x, -20000.0f, 20000.0f) - clampf_nan(d->x, -20000.0f, 20000.0f);
    float dy = clampf_nan(y, -20000.0f, 20000.0f) - clampf_nan(d->y, -20000.0f, 20000.0f);
    *lx = dx * c + dy * s;
    *ly = -dx * s + dy * c;
}

static void topple_counter(SbBehaviourState* bs, const SbHostOps* ops, void* ctx) {
    uint16_t v = 0u;
    if (bs->phase == SB_PHASE_IDLE) {
        float rem = topple_damage_max(&bs->desc) - bs->pending_w;
        int n = (int)rem;
        if ((float)n < rem) n++; /* rounded up: never 0 while it stands */
        if (n < 1) n = 1;
        if (n > 99) n = 99;
        v = (uint16_t)(SB_COUNTER_WHOLE | SB_COUNTER_WHITE | (uint16_t)n);
    } else if (bs->phase == SB_PHASE_DOWN) {
        uint32_t down = bs->desc.period ? bs->desc.period : SB_TOPPLE_DEFAULT_DOWN;
        if (bs->timer < down) {
            uint32_t n = (down - bs->timer + 59u) / 60u;
            v = (uint16_t)(SB_COUNTER_WHOLE | SB_COUNTER_AMBER | (n > 99u ? 99u : n));
        }
    }
    wear_set_counter(bs, v, ops, ctx);
}

/* One topple shape's frame. */
static void step_topple(SbBehaviourState* bs, const SbFighterSnapshot* fighters, uint32_t fighter_count,
                        const SbHostOps* ops, void* ctx) {
    const SbBehaviourDesc* d = &bs->desc;
    bool right = (d->flags & SB_TOPPLE_FLAG_RIGHT) != 0u;
    float hw = clampf_nan(d->w, 1.0f, 4000.0f) * 0.5f, hh = clampf_nan(d->h, 1.0f, 4000.0f) * 0.5f;
    float rot = clampf_nan(d->rot, -2.0f * SB_PI, 2.0f * SB_PI);
    float dmax = topple_damage_max(d);
    float px, py;
    sb_topple_pivot(clampf_nan(d->x, -20000.0f, 20000.0f), clampf_nan(d->y, -20000.0f, 20000.0f), hw * 2.0f, hh * 2.0f,
                    rot, right, &px, &py);
    if (bs->phase != SB_PHASE_IDLE && bs->phase != SB_PHASE_TIPPING && bs->phase != SB_PHASE_DOWN &&
        bs->phase != SB_PHASE_RISING) bs->phase = SB_PHASE_IDLE;
    bs->theta = clampf_nan(bs->theta, 0.0f, SB_PI * 0.5f);
    bs->omega = clampf_nan(bs->omega, 0.0f, 1.0f);
    bs->pending_w = clampf_nan(bs->pending_w, 0.0f, SB_TOPPLE_MAX_DAMAGE * 2.0f);
    for (uint32_t i = 0; i < SB_PEND_SLOTS; i++) if (bs->hit_cd[i]) bs->hit_cd[i]--;

    if (bs->phase == SB_PHASE_IDLE) {
        /* Hits on the standing shape damage it. */
        for (uint32_t f = 0; f < fighter_count; f++) {
            const SbFighterSnapshot* ft = &fighters[f];
            uint8_t slot = ft->slot < SB_PEND_SLOTS ? ft->slot : (uint8_t)(SB_PEND_SLOTS - 1u);
            if (bs->hit_cd[slot]) continue;
            uint8_t nh = ft->hitbox_count > SB_MAX_HITBOXES ? (uint8_t)SB_MAX_HITBOXES : ft->hitbox_count;
            for (uint8_t h = 0; h < nh; h++) {
                const SbHitboxSnapshot* hb = &ft->hitboxes[h];
                float lx, ly;
                topple_local(d, hb->x, hb->y, &lx, &ly);
                float r = clampf_nan(hb->radius, 0.0f, 200.0f) + SB_TOPPLE_REACH;
                if (fabsf(lx) > hw + r || fabsf(ly) > hh + r) continue;
                float dmg = clampf_nan(hb->damage, 0.0f, 999.0f);
                bs->pending_w += dmg + clampf_nan((float)hb->bkb, 0.0f, 999.0f) * SB_PEND_BKB_SCALE
                                 + clampf_nan((float)hb->kbg, 0.0f, 999.0f) * SB_PEND_KBG_SCALE;
                if (ops && ops->attacker_hit) ops->attacker_hit(ctx, ft->gobj, hb->index, (int32_t)dmg);
                bs->hit_cd[slot] = SB_TOPPLE_ATK_CD;
                break;
            }
        }
        if (!bs->hitstop && bs->pending_w >= dmax * 0.5f) {
            bs->hitstop = 1u; /* cracked: the crack sounds once */
            if (ops && ops->play_sound) ops->play_sound(ctx, SB_TOPPLE_SFX_CRACK);
        }
        if (bs->pending_w >= dmax) {
            bs->phase = SB_PHASE_TIPPING;
            bs->omega = SB_TOPPLE_OMEGA0;
            bs->air_mask = 0u;
            wear_set_solid(bs, false, ops, ctx);
            /* Anyone standing on it or hanging on its ledge falls with it. */
            for (uint32_t f = 0; f < fighter_count; f++) {
                const SbFighterSnapshot* ft = &fighters[f];
                bool on = ft->grounded && ft->floor_group >= 0 && (int32_t)d->group_idx == ft->floor_group;
                if (!on && ft->on_ledge) {
                    float lx, ly;
                    topple_local(d, ft->x, ft->y, &lx, &ly);
                    on = fabsf(lx) < hw + 2.0f * SB_TOPPLE_SWEEP_R && ly > 0.0f && ly < hh + 2.0f * SB_TOPPLE_SWEEP_R;
                }
                if (on && ops && ops->command_fighter) {
                    SbFighterCommand cmd;
                    memset(&cmd, 0, sizeof(cmd));
                    cmd.flags = SB_FC_FALL;
                    ops->command_fighter(ctx, ft->gobj, &cmd);
                }
            }
        }
    } else if (bs->phase == SB_PHASE_TIPPING) {
        bs->omega += SB_TOPPLE_FALL_G * (sinf(bs->theta) + SB_TOPPLE_KICK);
        bs->theta += bs->omega;
        /* It sweeps through fighters: its middle line, from its foot to its top, launches each once. */
        float ang = rot + (right ? -bs->theta : bs->theta), c = cosf(ang), s = sinf(ang);
        float mx = right ? -hw : hw; /* the middle line, across from the pivot */
        float bx = px + mx * c, by = py + mx * s;
        float tx = bx - 2.0f * hh * s, ty = by + 2.0f * hh * c;
        for (uint32_t f = 0; f < fighter_count; f++) {
            const SbFighterSnapshot* ft = &fighters[f];
            uint8_t slot = ft->slot < SB_PEND_SLOTS ? ft->slot : (uint8_t)(SB_PEND_SLOTS - 1u);
            uint16_t bit = (uint16_t)(1u << slot);
            if ((bs->air_mask & bit) || ft->state_owns_pos) continue;
            float cx, cy;
            float fx = clampf_nan(ft->x, -20000.0f, 20000.0f), fy = clampf_nan(ft->y, -20000.0f, 20000.0f) + SB_TOPPLE_STAND_TOL;
            if (seg_dist2(fx, fy, bx, by, tx, ty, &cx, &cy) > SB_TOPPLE_SWEEP_R * SB_TOPPLE_SWEEP_R) continue;
            float kb = SB_TOPPLE_LAUNCH_BASE + bs->omega * SB_TOPPLE_LAUNCH_PER;
            if (kb > SB_TOPPLE_LAUNCH_MAX) kb = SB_TOPPLE_LAUNCH_MAX;
            bs->launch_kb[slot] = (uint8_t)kb;
            bs->air_mask |= bit;
        }
        if (bs->theta >= SB_PI * 0.5f) {
            bs->theta = SB_PI * 0.5f;
            bs->omega = 0.0f;
            bs->phase = SB_PHASE_DOWN;
            bs->timer = 0;
            wear_set_solid(bs, true, ops, ctx);
            if (ops && ops->play_sound) ops->play_sound(ctx, SB_TOPPLE_SFX_LAND);
        }
    } else if (bs->phase == SB_PHASE_DOWN) {
        uint32_t down = bs->desc.period ? bs->desc.period : SB_TOPPLE_DEFAULT_DOWN;
        if (bs->timer < 0xFFFFu) bs->timer++;
        if (bs->timer >= down) {
            bool busy = false;
            for (uint32_t f = 0; f < fighter_count && !busy; f++)
                busy = fighters[f].grounded && fighters[f].floor_group >= 0 && (int32_t)d->group_idx == fighters[f].floor_group;
            if (!busy) {
                bs->phase = SB_PHASE_RISING;
                wear_set_solid(bs, false, ops, ctx);
            }
        }
    } else { /* rising */
        bs->theta -= SB_TOPPLE_RISE;
        if (bs->theta <= 0.0f) {
            /* Upright again: solid once nobody is inside it (fighters may stand where it goes). */
            bs->theta = 0.0f;
            bool inside = false;
            for (uint32_t f = 0; f < fighter_count && !inside; f++) {
                float lx, ly;
                topple_local(d, fighters[f].x, fighters[f].y, &lx, &ly);
                inside = fabsf(lx) < hw + SB_TOPPLE_SWEEP_R && ly > -hh - SB_TOPPLE_SWEEP_R && ly < hh - SB_TOPPLE_STAND_TOL;
            }
            if (!inside) {
                bs->phase = SB_PHASE_IDLE;
                bs->pending_w = 0.0f;
                bs->hitstop = 0u;
                wear_set_solid(bs, true, ops, ctx);
            }
        }
    }

    float k = bs->phase == SB_PHASE_IDLE ? bs->pending_w / dmax : 0.0f;
    if (k > 1.0f) k = 1.0f;
    uint32_t c = (uint32_t)(255.0f * (1.0f - (1.0f - SB_TOPPLE_DARKEST) * k));
    wear_set_tint(bs, k > 0.0f ? (0x01000000u | (c << 16) | (c << 8) | c) : 0u, ops, ctx);
    topple_counter(bs, ops, ctx);
    if (ops && ops->set_joint_rotation && d->jobj_idx != SB_NO_INDEX)
        ops->set_joint_rotation(ctx, d->jobj_idx, px, py, right ? -bs->theta : bs->theta);
}

/* ---- Portals (Portal Gap: tools/physics_stages/portal_gap.c in melee-physics-stages) ---- */

typedef struct SbPortalFrame {
    float cx, cy, hw;   /* centre, half the mouth's width */
    float tx, ty;       /* along the mouth */
    float nx, ny;       /* out of its front */
} SbPortalFrame;

static void portal_frame(const SbBehaviourDesc* d, SbPortalFrame* f) {
    float rot = clampf_nan(d->rot, -2.0f * SB_PI, 2.0f * SB_PI);
    f->cx = clampf_nan(d->x, -20000.0f, 20000.0f);
    f->cy = clampf_nan(d->y, -20000.0f, 20000.0f);
    f->hw = clampf_nan(d->w, 1.0f, 4000.0f) * 0.5f;
    f->tx = cosf(rot);
    f->ty = sinf(rot);
    f->nx = -f->ty;
    f->ny = f->tx;
}

static int portal_pair(const SbBehaviourDesc* d) {
    float a = clampf_nan(d->param_a, 0.0f, (float)(SB_PORTAL_MAX_PAIRS - 1u));
    return (int)(a + 0.5f);
}

/* The portal paired with portal i: the next one round with the same pair, or -1. */
static int portal_partner(const SbStageState* st, uint16_t n, uint16_t i) {
    int pair = portal_pair(&st->behaviours[i].desc);
    for (uint16_t k = 1; k < n; k++) {
        uint16_t j = (uint16_t)((i + k) % n);
        const SbBehaviourDesc* d = &st->behaviours[j].desc;
        if (d->kind == SB_BH_PORTAL && portal_pair(d) == pair) return j;
    }
    return -1;
}

static void portal_pulse(SbBehaviourState* bs, const SbHostOps* ops, void* ctx) {
    if (bs->timer) bs->timer--;
    float k = 1.0f + SB_PORTAL_FLASH_SCALE * (float)bs->timer / (float)SB_PORTAL_FLASH;
    if (bs->desc.jobj_idx != SB_NO_INDEX && ops && ops->set_joint_scale && (bs->timer || bs->hitstop)) {
        ops->set_joint_scale(ctx, bs->desc.jobj_idx, k);
        bs->hitstop = bs->timer ? 1u : 0u; /* sends 1 once more after the pulse */
    }
}

static void step_portals(SbStageState* st, const SbFighterSnapshot* fighters, uint32_t fighter_count,
                         const SbHostOps* ops, void* ctx) {
    uint16_t n = st->behav_count > SB_MAX_BEHAVIOURS ? (uint16_t)SB_MAX_BEHAVIOURS : st->behav_count;
    bool any = false;
    for (uint16_t i = 0; i < n; i++) any = any || st->behaviours[i].desc.kind == SB_BH_PORTAL;
    if (!any) return;
    for (uint32_t f = 0; f < fighter_count; f++) {
        const SbFighterSnapshot* ft = &fighters[f];
        uint8_t slot = ft->slot < SB_PEND_SLOTS ? ft->slot : (uint8_t)(SB_PEND_SLOTS - 1u);
        float x = clampf_nan(ft->x, -20000.0f, 20000.0f), y = clampf_nan(ft->y, -20000.0f, 20000.0f);
        if (st->portal_cd[slot]) st->portal_cd[slot]--;
        if (st->portal_seen[slot] && !st->portal_cd[slot] && !ft->busy && !ft->state_owns_pos) {
            float lx = st->portal_lx[slot], ly = st->portal_ly[slot];
            for (uint16_t i = 0; i < n; i++) {
                SbBehaviourState* in = &st->behaviours[i];
                if (in->desc.kind != SB_BH_PORTAL || (in->desc.flags & SB_PORTAL_FLAG_EXIT)) continue;
                SbPortalFrame a;
                portal_frame(&in->desc, &a);
                float n0 = (lx - a.cx) * a.nx + (ly - a.cy) * a.ny;
                float n1 = (x - a.cx) * a.nx + (y - a.cy) * a.ny;
                float t1 = (x - a.cx) * a.tx + (y - a.cy) * a.ty;
                if (!(n0 > 0.0f && n1 <= 0.0f && fabsf(t1) <= a.hw)) continue;
                int j = portal_partner(st, n, i);
                if (j < 0) continue;
                SbBehaviourState* out = &st->behaviours[j];
                SbPortalFrame b;
                portal_frame(&out->desc, &b);
                if (out->desc.flags & SB_PORTAL_FLAG_MIRROR) { b.tx = -b.tx; b.ty = -b.ty; }
                float t = t1 < -b.hw ? -b.hw : t1 > b.hw ? b.hw : t1;
                float depth = n1 - SB_PORTAL_PAD; /* behind the exit's mouth */
                float ex = b.cx + t * b.tx + depth * b.nx, ey = b.cy + t * b.ty + depth * b.ny;
                if (fabsf(ex - x) > SB_PORTAL_MAX_JUMP || fabsf(ey - y) > SB_PORTAL_MAX_JUMP) continue; /* too far */
                SbFighterCommand cmd;
                memset(&cmd, 0, sizeof(cmd));
                cmd.flags = SB_FC_SHIFT | SB_FC_TURN | SB_FC_REFRESH;
                cmd.dx = ex - x;
                cmd.dy = ey - y;
                /* along the mouth stays along the mouth, into it comes out of the other's back */
                cmd.turn[0] = b.tx * a.tx + b.nx * a.nx;
                cmd.turn[1] = b.tx * a.ty + b.nx * a.ny;
                cmd.turn[2] = b.ty * a.tx + b.ny * a.nx;
                cmd.turn[3] = b.ty * a.ty + b.ny * a.ny;
                if (ops && ops->command_fighter) ops->command_fighter(ctx, ft->gobj, &cmd);
                if (ops && ops->play_sound) ops->play_sound(ctx, SB_PORTAL_SFX);
                in->timer = out->timer = SB_PORTAL_FLASH + 1u;
                st->portal_cd[slot] = SB_PORTAL_COOLDOWN;
                x = ex;
                y = ey;
                break;
            }
        }
        st->portal_lx[slot] = x;
        st->portal_ly[slot] = y;
        st->portal_seen[slot] = 1u;
    }
    for (uint16_t i = 0; i < n; i++)
        if (st->behaviours[i].desc.kind == SB_BH_PORTAL) portal_pulse(&st->behaviours[i], ops, ctx);
}

/* ---- Vines (Vine Swing: tools/physics_stages/vine_swing.c in melee-physics-stages) ---- */

typedef struct SbVineGeom {
    float px, py, len, rot0;
} SbVineGeom;

static void vine_geom(const SbBehaviourDesc* d, SbVineGeom* g) {
    g->rot0 = clampf_nan(d->rot, -SB_VINE_MAX_ANGLE, SB_VINE_MAX_ANGLE);
    g->len = clampf_nan(d->h, SB_VINE_MIN_LENGTH, SB_VINE_MAX_LENGTH);
    if (g->len < SB_VINE_MIN_LENGTH) g->len = SB_VINE_MIN_LENGTH; /* not a number: 0 */
    sb_vine_pivot(clampf_nan(d->x, -20000.0f, 20000.0f), clampf_nan(d->y, -20000.0f, 20000.0f), g->len, g->rot0,
                  &g->px, &g->py);
}

static void vine_command(const SbHostOps* ops, void* ctx, void* gobj, uint32_t flags, float dx, float dy, float vx,
                         float vy) {
    if (!ops || !ops->command_fighter) return;
    SbFighterCommand cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.flags = flags;
    cmd.dx = clampf_nan(dx, -1000.0f, 1000.0f);
    cmd.dy = clampf_nan(dy, -1000.0f, 1000.0f);
    cmd.vx = clampf_nan(vx, -20.0f, 20.0f);
    cmd.vy = clampf_nan(vy, -20.0f, 20.0f);
    cmd.jumps = 1u;
    ops->command_fighter(ctx, gobj, &cmd);
}

static bool vine_riding_motion(uint32_t m) {
    return (m >= SB_MS_FALL && m <= SB_MS_FALL_AERIAL_B) || (m >= SB_MS_ATTACK_AIR_N && m <= SB_MS_ATTACK_AIR_LW);
}

static void step_vines(SbStageState* st, const SbFighterSnapshot* fighters, uint32_t fighter_count,
                       const SbHostOps* ops, void* ctx) {
    uint16_t n = st->behav_count > SB_MAX_BEHAVIOURS ? (uint16_t)SB_MAX_BEHAVIOURS : st->behav_count;
    bool any = false;
    for (uint16_t i = 0; i < n; i++) any = any || st->behaviours[i].desc.kind == SB_BH_VINE;
    if (!any) return;
    float sn[SB_MAX_BEHAVIOURS], cs[SB_MAX_BEHAVIOURS], sum_r[SB_MAX_BEHAVIOURS], pump[SB_MAX_BEHAVIOURS];
    uint8_t riders[SB_MAX_BEHAVIOURS];
    SbVineGeom geo[SB_MAX_BEHAVIOURS];
    for (uint16_t k = 0; k < n; k++) {
        SbBehaviourState* v = &st->behaviours[k];
        sum_r[k] = pump[k] = 0.0f;
        riders[k] = 0u;
        if (v->desc.kind != SB_BH_VINE) continue;
        vine_geom(&v->desc, &geo[k]);
        v->theta = clampf_nan(v->theta, -SB_VINE_MAX_ANGLE, SB_VINE_MAX_ANGLE);
        v->omega = clampf_nan(v->omega, -1.0f, 1.0f);
        sn[k] = sinf(v->theta);
        cs[k] = cosf(v->theta);
    }
    uint16_t seen = 0u;
    for (uint32_t f = 0; f < fighter_count; f++) {
        const SbFighterSnapshot* ft = &fighters[f];
        uint8_t slot = ft->slot < SB_PEND_SLOTS ? ft->slot : (uint8_t)(SB_PEND_SLOTS - 1u);
        seen |= (uint16_t)(1u << slot);
        uint32_t mid = ft->motion;
        float x = clampf_nan(ft->x, -20000.0f, 20000.0f), y = clampf_nan(ft->y, -20000.0f, 20000.0f);
        if (st->vine_cd[slot]) st->vine_cd[slot]--;
        if (st->vine_atk_cd[slot]) st->vine_atk_cd[slot]--;
        uint8_t k = st->vine_of[slot];
        if (k >= n || st->behaviours[k].desc.kind != SB_BH_VINE) k = st->vine_of[slot] = SB_VINE_NONE;

        if (k != SB_VINE_NONE) {
            SbBehaviourState* v = &st->behaviours[k];
            float r = clampf_nan(st->vine_r[slot], 0.0f, geo[k].len);
            float vt = r * v->omega, tx = vt * cs[k], ty = vt * sn[k];
            if (mid == SB_MS_ESCAPE_AIR) { /* shield again: stay on */
                vine_command(ops, ctx, ft->gobj, SB_FC_FALL, 0.0f, 0.0f, 0.0f, 0.0f);
                mid = SB_MS_FALL;
            }
            float sy = clampf_nan(ft->stick_y, -1.0f, 1.0f);
            bool jump = mid == SB_MS_JUMP_AERIAL_F || mid == SB_MS_JUMP_AERIAL_B ||
                        (mid >= SB_MS_CHAR_SPECIFIC && ((ft->held & (SB_PAD_X | SB_PAD_Y)) || sy > SB_VINE_UP));
            if (!vine_riding_motion(mid) || ft->busy || ft->damaged) {
                /* off: a jump keeps most of the swing and gives the double jump back */
                if (jump && !ft->grounded && !ft->busy && !ft->damaged)
                    vine_command(ops, ctx, ft->gobj, SB_FC_ADDVEL | SB_FC_JUMPS, 0.0f, 0.0f, tx * SB_VINE_JUMP_KEEP,
                                 ty * SB_VINE_JUMP_KEEP + SB_VINE_JUMP_BOOST);
                st->vine_of[slot] = SB_VINE_NONE;
                st->vine_cd[slot] = SB_VINE_REGRAB_CD;
                continue;
            }
            if (sy < -SB_VINE_DOWN && !(ft->held & SB_PAD_A) && mid >= SB_MS_FALL && mid <= SB_MS_FALL_AERIAL_B) {
                vine_command(ops, ctx, ft->gobj, SB_FC_VEL, 0.0f, 0.0f, tx, ty); /* stick down: drop with the swing */
                st->vine_of[slot] = SB_VINE_NONE;
                st->vine_cd[slot] = SB_VINE_REGRAB_CD;
                continue;
            }
            float hx = geo[k].px + r * sn[k], hy = geo[k].py - r * cs[k] - st->vine_hand[slot];
            vine_command(ops, ctx, ft->gobj, SB_FC_SHIFT | SB_FC_VEL, hx - x, hy - y, tx, ty);
            sum_r[k] += r;
            riders[k]++;
            pump[k] += clampf_nan(ft->stick_x, -1.0f, 1.0f) * SB_VINE_PUMP;
        } else if (!st->vine_cd[slot] && !ft->grounded && !ft->busy && !ft->state_owns_pos &&
                   (mid == SB_MS_ESCAPE_AIR ||
                    (mid >= SB_MS_JUMP_F && mid <= SB_MS_DAMAGE_FALL && (ft->held & (SB_PAD_L | SB_PAD_R))))) {
            float hand = clampf_nan(2.0f * (ft->mid_y - ft->y), 0.0f, 60.0f); /* the ECB's top, above the feet */
            float hx = x, hy = y + hand;
            for (uint16_t v = 0; v < n; v++) {
                if (st->behaviours[v].desc.kind != SB_BH_VINE) continue;
                const SbVineGeom* g = &geo[v];
                float rmin = SB_VINE_R_MIN < g->len * 0.5f ? SB_VINE_R_MIN : g->len * 0.5f;
                float ax = g->px + rmin * sn[v], ay = g->py - rmin * cs[v];
                float bx = g->px + g->len * sn[v], by = g->py - g->len * cs[v];
                float cx, cy;
                if (seg_dist2(hx, hy, ax, ay, bx, by, &cx, &cy) > SB_VINE_GRAB_R * SB_VINE_GRAB_R) continue;
                float dx = cx - g->px, dy = cy - g->py, r = sqrtf(dx * dx + dy * dy);
                if (r < rmin) r = rmin;
                if (r < 1.0f) r = 1.0f;
                if (r > g->len) r = g->len;
                float w = (clampf_nan(ft->vel_x, -50.0f, 50.0f) * cs[v] + clampf_nan(ft->vel_y, -50.0f, 50.0f) * sn[v]) / r;
                bool others = false;
                for (uint32_t j = 0; j < SB_PEND_SLOTS; j++) others = others || st->vine_of[j] == v;
                SbBehaviourState* vs = &st->behaviours[v];
                vs->omega = others ? (vs->omega + w) * 0.5f : w;
                st->vine_of[slot] = (uint8_t)v;
                st->vine_r[slot] = r;
                st->vine_hand[slot] = hand;
                vine_command(ops, ctx, ft->gobj, SB_FC_FALL | SB_FC_SHIFT | SB_FC_VEL | SB_FC_JUMPS,
                             g->px + r * sn[v] - x, g->py - r * cs[v] - hand - y, 0.0f, 0.0f);
                break;
            }
        }

        /* Attacks push vines (not the one this fighter holds). */
        if (st->vine_atk_cd[slot]) continue;
        uint8_t nh = ft->hitbox_count > SB_MAX_HITBOXES ? (uint8_t)SB_MAX_HITBOXES : ft->hitbox_count;
        for (uint8_t h = 0; h < nh; h++) {
            const SbHitboxSnapshot* hb = &ft->hitboxes[h];
            float rr = clampf_nan(hb->radius, 0.0f, 200.0f) + SB_VINE_THICK;
            float hx = clampf_nan(hb->x, -20000.0f, 20000.0f), hy = clampf_nan(hb->y, -20000.0f, 20000.0f);
            int hit = -1;
            for (uint16_t v = 0; v < n && hit < 0; v++) {
                if (st->behaviours[v].desc.kind != SB_BH_VINE || v == st->vine_of[slot]) continue;
                const SbVineGeom* g = &geo[v];
                float cx, cy;
                if (seg_dist2(hx, hy, g->px, g->py, g->px + g->len * sn[v], g->py - g->len * cs[v], &cx, &cy) <= rr * rr)
                    hit = v;
            }
            if (hit < 0) continue;
            float s = (clampf_nan(hb->damage, 0.0f, 999.0f) + clampf_nan((float)hb->bkb, 0.0f, 999.0f) * SB_PEND_BKB_SCALE
                       + clampf_nan((float)hb->kbg, 0.0f, 999.0f) * SB_PEND_KBG_SCALE) * SB_VINE_ATK_K;
            st->behaviours[hit].omega += ft->facing < 0.0f ? -s : s;
            if (ops && ops->attacker_hit) ops->attacker_hit(ctx, ft->gobj, hb->index, 0);
            st->vine_atk_cd[slot] = SB_VINE_ATK_CD;
            break;
        }
    }
    for (uint32_t i = 0; i < SB_PEND_SLOTS; i++) if (!(seen & (1u << i))) st->vine_of[i] = SB_VINE_NONE; /* gone */

    for (uint16_t k = 0; k < n; k++) {
        SbBehaviourState* v = &st->behaviours[k];
        if (v->desc.kind != SB_BH_VINE) continue;
        float reff = riders[k] ? sum_r[k] / (float)riders[k] : geo[k].len * SB_VINE_EMPTY_K;
        if (reff < 1.0f) reff = 1.0f;
        float om = v->omega + (pump[k] - SB_VINE_G * sn[k]) / reff;
        om *= riders[k] ? SB_VINE_DAMP_RIDDEN : SB_VINE_DAMP_EMPTY;
        float wmax = SB_VINE_MAX_V / reff;
        om = clampf_nan(om, -wmax, wmax);
        float th = v->theta + om;
        if (th > SB_VINE_MAX_ANGLE) { th = SB_VINE_MAX_ANGLE; om = 0.0f; }
        if (th < -SB_VINE_MAX_ANGLE) { th = -SB_VINE_MAX_ANGLE; om = 0.0f; }
        v->theta = th;
        v->omega = om;
        if (ops && ops->set_joint_rotation && v->desc.jobj_idx != SB_NO_INDEX)
            ops->set_joint_rotation(ctx, v->desc.jobj_idx, geo[k].px, geo[k].py, th - geo[k].rot0);
    }
}

/* ---- Log (Log Roll: tools/physics_stages/log_roll.c in melee-physics-stages) ----
 * State: theta the drawn turn, omega the top surface's speed (+ right), fall_y the centre's height from where it is
 * drawn, pending_w its vertical speed, age the swell's frame. */
static void step_log(SbBehaviourState* bs, const SbFighterSnapshot* fighters, uint32_t fighter_count,
                     const SbHostOps* ops, void* ctx) {
    float cx = clampf_nan(bs->desc.x, -20000.0f, 20000.0f), cy0 = clampf_nan(bs->desc.y, -20000.0f, 20000.0f);
    float r = clampf_nan(bs->desc.w, 2.0f, 4000.0f) * 0.5f;
    if (r < 1.0f) r = 1.0f; /* not a number: 0 */
    bs->fall_y = clampf_nan(bs->fall_y, -SB_LOG_MAX_DIP, SB_LOG_MAX_RISE);
    bs->pending_w = clampf_nan(bs->pending_w, -SB_LOG_MAX_VY, SB_LOG_MAX_VY);
    bs->omega = clampf_nan(bs->omega, -SB_LOG_MAX_W, SB_LOG_MAX_W);
    bs->theta = clampf_nan(bs->theta, -SB_PI, SB_PI);
    float cy = cy0 + bs->fall_y, load = 0.0f, push = 0.0f;
    for (uint32_t i = 0; i < SB_PEND_SLOTS; i++) if (bs->hit_cd[i]) bs->hit_cd[i]--;

    for (uint32_t f = 0; f < fighter_count; f++) {
        const SbFighterSnapshot* ft = &fighters[f];
        uint8_t slot = ft->slot < SB_PEND_SLOTS ? ft->slot : (uint8_t)(SB_PEND_SLOTS - 1u);
        uint16_t bit = (uint16_t)(1u << slot);
        float w = clampf_nan(ft->weight, 0.0f, 1000.0f);
        bool on = ft->grounded && ft->floor_group >= 0 && (int32_t)bs->desc.group_idx == ft->floor_group &&
                  clampf_nan(ft->y, -20000.0f, 20000.0f) > cy;
        if (on) {
            load += w * SB_LOG_WEIGHT_K;
            if (bs->air_mask & bit) bs->pending_w -= SB_LOG_LAND_K * w * fabsf(clampf_nan(bs->last_vy[slot], -50.0f, 50.0f));
            if (!ft->state_owns_pos && ops && ops->apply_conveyor) ops->apply_conveyor(ctx, ft->gobj, bs->omega, 0.0f);
            push -= SB_LOG_RUN_K * w * clampf_nan(ft->vel_x, -50.0f, 50.0f); /* the feet push the surface back */
        }
        if (ft->grounded) {
            bs->air_mask &= (uint16_t)~bit;
        } else {
            bs->air_mask |= bit;
            bs->last_vy[slot] = clampf_nan(ft->vel_y, -50.0f, 50.0f);
        }

        /* Attacks that touch it: their torque about its centre changes the spin. */
        if (bs->hit_cd[slot]) continue;
        uint8_t nh = ft->hitbox_count > SB_MAX_HITBOXES ? (uint8_t)SB_MAX_HITBOXES : ft->hitbox_count;
        for (uint8_t h = 0; h < nh; h++) {
            const SbHitboxSnapshot* hb = &ft->hitboxes[h];
            float px = clampf_nan(hb->x, -20000.0f, 20000.0f) - cx, py = clampf_nan(hb->y, -20000.0f, 20000.0f) - cy;
            float rr = r + clampf_nan(hb->radius, 0.0f, 200.0f);
            if (px * px + py * py > rr * rr) continue;
            float a = (hb->angle == 361 ? SB_PEND_ANGLE_361 : clampf_nan((float)hb->angle, -360.0f, 360.0f)) * (SB_PI / 180.0f);
            float fx = cosf(a) * (ft->facing < 0.0f ? -1.0f : 1.0f), fy = sinf(a);
            float str = clampf_nan(hb->damage, 0.0f, 999.0f) + clampf_nan((float)hb->bkb, 0.0f, 999.0f) * SB_PEND_BKB_SCALE
                        + clampf_nan((float)hb->kbg, 0.0f, 999.0f) * SB_PEND_KBG_SCALE;
            /* a counter-clockwise torque turns the top surface left */
            bs->omega -= SB_LOG_SPIN_K * str * (px * fy - py * fx) / r;
            bs->pending_w += SB_LOG_HIT_BOB_K * str * fy;
            if (ops && ops->attacker_hit) ops->attacker_hit(ctx, ft->gobj, hb->index, 0);
            bs->hit_cd[slot] = SB_LOG_HIT_CD;
            break;
        }
    }

    bs->omega = clampf_nan((bs->omega + push) * (1.0f - SB_LOG_FRICTION), -SB_LOG_MAX_W, SB_LOG_MAX_W);
    bs->age = (uint16_t)((bs->age + 1u) % SB_LOG_SWELL_FRAMES);
    float rest = SB_LOG_SWELL_AMP * sinf((float)bs->age * (2.0f * SB_PI / (float)SB_LOG_SWELL_FRAMES));
    bs->pending_w = clampf_nan((bs->pending_w + SB_LOG_SPRING * (rest - bs->fall_y) - load) * SB_LOG_DAMP,
                               -SB_LOG_MAX_VY, SB_LOG_MAX_VY);
    bs->fall_y += bs->pending_w;
    if (bs->fall_y < -SB_LOG_MAX_DIP) { bs->fall_y = -SB_LOG_MAX_DIP; if (bs->pending_w < 0.0f) bs->pending_w = 0.0f; }
    if (bs->fall_y > SB_LOG_MAX_RISE) { bs->fall_y = SB_LOG_MAX_RISE; if (bs->pending_w > 0.0f) bs->pending_w = 0.0f; }
    bs->theta -= bs->omega / r; /* the top moving right is a clockwise turn */
    if (bs->theta < -SB_PI) bs->theta += 2.0f * SB_PI;
    if (bs->theta > SB_PI) bs->theta -= 2.0f * SB_PI;
    if (bs->desc.jobj_idx != SB_NO_INDEX && ops) {
        if (ops->set_joint_offset) ops->set_joint_offset(ctx, bs->desc.jobj_idx, 0.0f, bs->fall_y);
        if (ops->set_joint_rotation) ops->set_joint_rotation(ctx, bs->desc.jobj_idx, cx, cy0 + bs->fall_y, bs->theta);
    }
}

/* ---- Quicksand (Quicksand Pit: tools/physics_stages/quicksand_pit.c in melee-physics-stages) ---- */

static void sand_command(const SbHostOps* ops, void* ctx, void* gobj, uint32_t flags, float dx, float scale,
                         float facing) {
    if (!ops || !ops->command_fighter) return;
    SbFighterCommand cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.flags = flags;
    cmd.dx = clampf_nan(dx, -1000.0f, 1000.0f);
    cmd.scale = clampf_nan(scale, 0.0f, 1.0f);
    cmd.facing = facing < 0.0f ? -1.0f : 1.0f;
    ops->command_fighter(ctx, gobj, &cmd);
}

static bool sand_trappable(uint32_t m) {
    return (m >= SB_MS_WAIT && m <= SB_MS_KNEE_BEND) || (m >= SB_MS_SQUAT && m <= SB_MS_LANDING);
}

static void step_sand(SbStageState* st, SbSandState* q, const SbFighterSnapshot* fighters, uint32_t fighter_count,
                      const SbHostOps* ops, void* ctx) {
    uint8_t n = q->n > SB_SAND_MAX_SEGS ? (uint8_t)SB_SAND_MAX_SEGS : q->n;
    float press[SB_SAND_MAX_SEGS + 1];
    uint8_t occ[SB_SAND_MAX_SEGS + 1];
    memset(press, 0, sizeof(press));
    memset(occ, 0, sizeof(occ));
    for (uint8_t i = 0; i <= n; i++) q->d[i] = clampf_nan(q->d[i], 0.0f, SB_SAND_MAX_DEPTH);

    for (uint32_t f = 0; f < fighter_count; f++) {
        const SbFighterSnapshot* ft = &fighters[f];
        uint8_t slot = ft->slot < SB_PEND_SLOTS ? ft->slot : (uint8_t)(SB_PEND_SLOTS - 1u);
        uint32_t m = ft->motion;
        float x = clampf_nan(ft->x, -20000.0f, 20000.0f), y = clampf_nan(ft->y, -20000.0f, 20000.0f);
        bool in_pit = x > q->rx[0] && x < q->rx[n];
        bool held = ft->busy && !ft->on_ledge; /* grabbing or grabbed (or reviving) */
        int j = 0;
        float u = 0.0f, depth = 0.0f, surf = 0.0f;
        bool on_seg = false;
        if (in_pit) {
            while (j < n - 1 && x >= q->rx[j + 1]) j++;
            float span = q->rx[j + 1] - q->rx[j];
            u = span > 0.01f ? (x - q->rx[j]) / span : 0.0f;
            u = clampf_nan(u, 0.0f, 1.0f);
            depth = q->d[j] + (q->d[j + 1] - q->d[j]) * u;
            const SbBehaviourDesc* sd = &st->behaviours[q->member[j]].desc;
            surf = q->ry[j] + (q->ry[j + 1] - q->ry[j]) * u + clampf_nan(sd->h, 0.0f, 4000.0f) * 0.5f - depth;
            for (uint8_t k = 0; k < n && !on_seg; k++)
                on_seg = ft->floor_group >= 0 && (int32_t)st->behaviours[q->member[k]].desc.group_idx == ft->floor_group;
        }
        bool on = ft->grounded && in_pit && on_seg;
        float facing = ft->facing < 0.0f ? -1.0f : 1.0f;

        /* Buried (knocked down on the sand): the game's Bury states do the work; its facing is put back after. */
        if (q->buried[slot]) {
            uint8_t b = (m == SB_MS_BURY || m == SB_MS_BURY_WAIT) ? 1u : (m == SB_MS_BURY_JUMP ? 2u : 0u);
            if (b != q->buried[slot]) {
                sand_command(ops, ctx, ft->gobj, SB_FC_FACING | SB_FC_MODEL_FACING, 0.0f, 1.0f, (float)q->face[slot]);
                q->buried[slot] = b;
            }
            q->immune[slot] = SB_SAND_IMMUNE_FRAMES; /* counts down once it is out */
            q->trap[slot] = 0u;
            q->stuck[slot] = 0u;
            if (b == 1u) {
                if (in_pit) occ[j] = occ[j + 1] = 1u; /* the sand under it holds still */
                q->on_sand[slot] = 0u;
                continue;
            }
        } else if (on && !q->immune[slot] && !held &&
                   ((m >= SB_MS_DOWN_BOUND_U && m <= SB_MS_DOWN_DAMAGE_U) || (m >= SB_MS_DOWN_BOUND_D && m <= SB_MS_DOWN_DAMAGE_D))) {
            q->face[slot] = (int8_t)(facing < 0.0f ? -1 : 1);
            q->stuck[slot] = 0u;
            q->trap[slot] = 0u;
            q->buried[slot] = 1u;
            sand_command(ops, ctx, ft->gobj, SB_FC_BURY, 0.0f, 1.0f, facing);
            occ[j] = occ[j + 1] = 1u;
            q->on_sand[slot] = 0u;
            continue;
        }

        /* Stuck: held where it stands, its rise capped to a hop. */
        if (q->stuck[slot]) {
            bool freed = !in_pit || y - surf > SB_SAND_HOP_TOL || held || ft->damaged;
            int left = q->stuck[slot];
            if (!freed) {
                float dx = clampf_nan(q->pin_x[slot], -20000.0f, 20000.0f) - x;
                float vy = clampf_nan(ft->vel_y, -50.0f, 50.0f);
                if (ft->grounded) {
                    sand_command(ops, ctx, ft->gobj, SB_FC_SHIFT | SB_FC_SLOW, dx, 0.0f, facing);
                } else {
                    sand_command(ops, ctx, ft->gobj, SB_FC_SHIFT | (vy > SB_SAND_STUCK_HOP_V ? SB_FC_SLOW : 0u), dx,
                                 vy > SB_SAND_STUCK_HOP_V ? SB_SAND_STUCK_HOP_V / vy : 1.0f, facing);
                    if (q->on_sand[slot]) left -= (int)SB_SAND_MASH_CUT; /* a jump attempt: struggle free sooner */
                }
                left--;
            }
            if (freed || left <= 0) {
                left = 0;
                q->immune[slot] = SB_SAND_IMMUNE_FRAMES;
                q->trap[slot] = 0u;
            }
            q->stuck[slot] = (uint16_t)left;
        } else if (q->immune[slot]) {
            q->immune[slot]--;
        }
        bool stuck = q->stuck[slot] != 0u;

        if (on) {
            float frac = depth / SB_SAND_MAX_DEPTH;
            occ[j] = occ[j + 1] = 1u;
            float p = SB_SAND_SINK_K * clampf_nan(ft->weight, 0.0f, 1000.0f);
            press[j] += p * (1.0f - u);
            press[j + 1] += p * u;
            if (!stuck) {
                sand_command(ops, ctx, ft->gobj, SB_FC_SLOW, 0.0f, SB_SAND_SLOW_BASE - SB_SAND_SLOW_DEPTH * frac, facing);
                if (!q->immune[slot]) {
                    if (q->trap[slot] < 0xFFFFu) q->trap[slot]++;
                    if (q->trap[slot] >= SB_SAND_TRAP_FRAMES && sand_trappable(m) && !held) {
                        q->stuck[slot] = SB_SAND_STUCK_FRAMES;
                        q->pin_x[slot] = x;
                        q->trap[slot] = 0u;
                    }
                }
            }
            q->last_frac[slot] = frac;
            q->on_sand[slot] = 1u;
        } else {
            /* the first airborne frame of a jump off the sand: part of it is lost */
            if (!stuck && q->on_sand[slot] && !ft->grounded && (m == SB_MS_JUMP_F || m == SB_MS_JUMP_B) && ft->vel_y > 0.0f)
                sand_command(ops, ctx, ft->gobj, SB_FC_SLOW, 0.0f,
                             1.0f - SB_SAND_JUMP_LOSS * clampf_nan(q->last_frac[slot], 0.0f, 1.0f), facing);
            q->on_sand[slot] = 0u;
            q->trap[slot] = (uint16_t)(q->trap[slot] > SB_SAND_DRAIN ? q->trap[slot] - SB_SAND_DRAIN : 0u);
        }
    }

    /* The sand: sinks under weight, rises back where nobody stands, smoothed into bowls. */
    for (uint8_t i = 1; i < n; i++) {
        float dd = press[i] > SB_SAND_MAX_SINK_V ? SB_SAND_MAX_SINK_V : press[i];
        q->d[i] += dd;
        if (!occ[i]) q->d[i] -= SB_SAND_RECOVER_V;
        q->d[i] = clampf_nan(q->d[i], 0.0f, SB_SAND_MAX_DEPTH);
    }
    float prev = q->d[0];
    for (uint8_t i = 1; i < n; i++) {
        float cur = q->d[i];
        q->d[i] = cur + SB_SAND_SMOOTH * ((prev + q->d[i + 1]) * 0.5f - cur);
        prev = cur;
    }
    q->d[0] = q->d[n] = 0.0f;

    /* Each segment follows its two nodes (a rope bridge plank's way: offset, turn and stretch). */
    for (uint8_t k = 0; k < n; k++) {
        const SbBehaviourDesc* sd = &st->behaviours[q->member[k]].desc;
        if (sd->jobj_idx == SB_NO_INDEX || !ops) continue;
        float rdx = q->rx[k + 1] - q->rx[k], rdy = q->ry[k + 1] - q->ry[k];
        float ddx = rdx, ddy = rdy - q->d[k + 1] + q->d[k];
        float ang = atan2f(ddy, ddx) - atan2f(rdy, rdx);
        if (!(ang == ang)) ang = 0.0f;
        float oy = -(q->d[k] + q->d[k + 1]) * 0.5f;
        if (ops->set_joint_offset) ops->set_joint_offset(ctx, sd->jobj_idx, 0.0f, oy);
        if (ops->set_joint_rotation)
            ops->set_joint_rotation(ctx, sd->jobj_idx, (q->rx[k] + q->rx[k + 1]) * 0.5f, (q->ry[k] + q->ry[k + 1]) * 0.5f + oy, ang);
        if (ops->set_joint_scale) {
            float len = sqrtf(ddx * ddx + ddy * ddy), rlen = sqrtf(rdx * rdx + rdy * rdy);
            ops->set_joint_scale(ctx, sd->jobj_idx, clampf_nan(rlen > 0.01f ? len / rlen : 1.0f, 0.25f, 4.0f));
        }
    }
}

/* ---- Crater field (Crater Field: tools/physics_stages/crater_field.c in melee-physics-stages) ---- */

static bool crater_hole(const SbCraterState* c, uint32_t k) { return (c->holes >> k) & 1u; }

/* The ground's height under x (and the segment), false off the field or over a hole. */
static bool crater_surf(const SbCraterState* c, float x, float* y, float* depth) {
    uint8_t n = c->n > SB_CRATER_MAX_SEGS ? (uint8_t)SB_CRATER_MAX_SEGS : c->n;
    if (!n || !(x >= c->rx[0] && x < c->rx[n])) return false;
    uint32_t k = 0;
    while (k + 1u < n && x >= c->rx[k + 1]) k++;
    if (crater_hole(c, k)) return false;
    float span = c->rx[k + 1] - c->rx[k];
    float u = clampf_nan(span > 0.01f ? (x - c->rx[k]) / span : 0.0f, 0.0f, 1.0f);
    float d = c->d[k] + (c->d[k + 1] - c->d[k]) * u;
    *y = c->ry[k] + (c->ry[k + 1] - c->ry[k]) * u - d;
    if (depth) *depth = d;
    return true;
}

/* Blast a crater: deepen the targets in a smooth bowl around x, then lower the higher node of every step steeper than
 * the slope limit (left to right, then right to left). Nothing is ever raised. */
static void crater_dig(SbCraterState* c, float x, float depth) {
    uint8_t n = c->n > SB_CRATER_MAX_SEGS ? (uint8_t)SB_CRATER_MAX_SEGS : c->n;
    depth = clampf_nan(depth, 0.0f, SB_CRATER_MAX_DIG);
    x = clampf_nan(x, -20000.0f, 20000.0f);
    float r = SB_CRATER_R_BASE + SB_CRATER_R_PER * depth, rr = r * r;
    for (uint32_t i = 0; i <= n; i++) {
        float dx = c->rx[i] - x, dd = dx * dx;
        if (dd >= rr) continue;
        float v = c->tgt[i] + depth * (1.0f - dd / rr);
        if (v > c->dmax[i]) v = c->dmax[i];
        if (v > c->tgt[i]) c->tgt[i] = v;
    }
    for (uint32_t i = 1; i <= n; i++) { /* heights: ry - tgt */
        float ms = SB_CRATER_MAX_STEP_K * (c->rx[i] - c->rx[i - 1]);
        float lim = c->ry[i - 1] - c->tgt[i - 1] + ms;
        if (c->ry[i] - c->tgt[i] > lim) c->tgt[i] = clampf_nan(c->ry[i] - lim, 0.0f, c->dmax[i]);
    }
    for (int32_t i = (int32_t)n - 1; i >= 0; i--) {
        float ms = SB_CRATER_MAX_STEP_K * (c->rx[i + 1] - c->rx[i]);
        float lim = c->ry[i + 1] - c->tgt[i + 1] + ms;
        if (c->ry[i] - c->tgt[i] > lim) c->tgt[i] = clampf_nan(c->ry[i] - lim, 0.0f, c->dmax[i]);
    }
}

static void step_crater(SbStageState* st, const SbFighterSnapshot* fighters, uint32_t fighter_count,
                        const SbHostOps* ops, void* ctx) {
    SbCraterState* c = &st->crater;
    uint8_t n = c->n > SB_CRATER_MAX_SEGS ? (uint8_t)SB_CRATER_MAX_SEGS : c->n;
    if (!n) return;
    for (uint32_t i = 0; i <= n; i++) {
        c->dmax[i] = clampf_nan(c->dmax[i], 0.25f, 4000.0f);
        c->d[i] = clampf_nan(c->d[i], 0.0f, c->dmax[i]);
        c->tgt[i] = clampf_nan(c->tgt[i], 0.0f, c->dmax[i]);
    }
    if (c->sw_cd) c->sw_cd--;
    const SbBehaviourDesc* swd = (c->sw && c->sw <= st->behav_count && c->sw <= SB_MAX_BEHAVIOURS)
                                     ? &st->behaviours[c->sw - 1u].desc : NULL;
    bool pressed = false;

    /* Fighters: slams into the ground, and downward attacks that touch it. */
    for (uint32_t f = 0; f < fighter_count; f++) {
        const SbFighterSnapshot* ft = &fighters[f];
        uint8_t slot = ft->slot < SB_PEND_SLOTS ? ft->slot : (uint8_t)(SB_PEND_SLOTS - 1u);
        if (c->cd[slot]) c->cd[slot]--;
        float x = clampf_nan(ft->x, -20000.0f, 20000.0f), y = clampf_nan(ft->y, -20000.0f, 20000.0f), sy = 0.0f;
        float vy = clampf_nan(ft->vel_y, -SB_CRATER_VY_MAX, SB_CRATER_VY_MAX)
                   + clampf_nan(ft->kb_vel_y, -SB_CRATER_VY_MAX, SB_CRATER_VY_MAX);
        float lv = clampf_nan(c->last_vy[slot], -SB_CRATER_VY_MAX, SB_CRATER_VY_MAX);
        /* falling last frame and now stopped (landed, or bounced or slowed by more than half) at the ground: dig by
         * the impact's energy, weight x speed^2 */
        if (lv < 0.0f && crater_surf(c, x, &sy, NULL) && fabsf(y - sy) <= SB_CRATER_NEAR_TOL &&
            (ft->grounded || vy - lv > -lv * 0.5f)) {
            float e = clampf_nan(ft->weight, 0.0f, 1000.0f) * lv * lv;
            if (e > SB_CRATER_IMPACT_E) crater_dig(c, x, (e - SB_CRATER_IMPACT_E) * SB_CRATER_IMPACT_K);
        }
        c->last_vy[slot] = ft->grounded ? 0.0f : clampf_nan(vy, -SB_CRATER_VY_MAX, SB_CRATER_VY_MAX);

        uint8_t nh = ft->hitbox_count > SB_MAX_HITBOXES ? (uint8_t)SB_MAX_HITBOXES : ft->hitbox_count;
        /* The switch: any hitbox touching it while it is up. */
        if (swd && !c->regen && !c->sw_cd && !pressed) {
            float sx = clampf_nan(swd->x, -20000.0f, 20000.0f), scy = clampf_nan(swd->y, -20000.0f, 20000.0f);
            float hw = clampf_nan(swd->w, 0.0f, 4000.0f) * 0.5f, hh = clampf_nan(swd->h, 0.0f, 4000.0f) * 0.5f;
            for (uint8_t h = 0; h < nh; h++) {
                const SbHitboxSnapshot* hb = &ft->hitboxes[h];
                float r = clampf_nan(hb->radius, 0.0f, 200.0f);
                if (fabsf(clampf_nan(hb->x, -20000.0f, 20000.0f) - sx) > hw + r) continue;
                if (fabsf(clampf_nan(hb->y, -20000.0f, 20000.0f) - scy) > hh + r) continue;
                if (ops && ops->attacker_hit)
                    ops->attacker_hit(ctx, ft->gobj, hb->index, (int32_t)clampf_nan(hb->damage, 0.0f, 999.0f));
                pressed = true;
                break;
            }
        }

        if (c->cd[slot]) continue;
        for (uint8_t h = 0; h < nh; h++) {
            const SbHitboxSnapshot* hb = &ft->hitboxes[h];
            if (hb->angle <= 180 || hb->angle >= 360) continue; /* launches downward only (not 361) */
            float hx = clampf_nan(hb->x, -20000.0f, 20000.0f), hy = clampf_nan(hb->y, -20000.0f, 20000.0f);
            if (!crater_surf(c, hx, &sy, NULL)) continue;
            if (hy - clampf_nan(hb->radius, 0.0f, 200.0f) > sy + SB_CRATER_HIT_TOL) continue;
            float str = clampf_nan(hb->damage, 0.0f, 999.0f) + clampf_nan((float)hb->bkb, 0.0f, 999.0f) * SB_PEND_BKB_SCALE
                        + clampf_nan((float)hb->kbg, 0.0f, 999.0f) * SB_PEND_KBG_SCALE;
            if (str < SB_CRATER_HIT_MIN) continue;
            crater_dig(c, hx, str * SB_CRATER_HIT_K);
            if (ops && ops->attacker_hit) ops->attacker_hit(ctx, ft->gobj, hb->index, 0); /* its hit sound */
            c->cd[slot] = (uint8_t)SB_CRATER_DIG_CD;
            break;
        }
    }
    if (pressed) c->regen = 1u;

    if (c->regen) {
        /* Refill: everything rises back to rest; the targets follow the ground. */
        bool done = true;
        for (uint32_t i = 0; i <= n; i++) {
            float nd = c->d[i] - SB_CRATER_REFILL_V;
            if (nd <= 0.0f) nd = 0.0f;
            else done = false;
            c->d[i] = c->tgt[i] = nd;
        }
        /* fighters under the rising ground are lifted onto it (grounded ones ride their line) */
        for (uint32_t f = 0; f < fighter_count; f++) {
            const SbFighterSnapshot* ft = &fighters[f];
            float sy = 0.0f;
            if (ft->state_owns_pos || !crater_surf(c, clampf_nan(ft->x, -20000.0f, 20000.0f), &sy, NULL)) continue;
            float under = sy - clampf_nan(ft->y, -20000.0f, 20000.0f);
            if (!(under > (ft->grounded ? SB_CRATER_HIT_TOL : 0.0f) && under < SB_CRATER_PUSH_TOL)) continue;
            if (!ops || !ops->command_fighter) continue;
            SbFighterCommand cmd;
            memset(&cmd, 0, sizeof(cmd));
            cmd.flags = SB_FC_SHIFT;
            cmd.dy = under + 0.125f;
            cmd.facing = ft->facing < 0.0f ? -1.0f : 1.0f;
            if (!ft->grounded && ft->vel_y < 0.0f) { /* and stops falling */
                cmd.flags |= SB_FC_VEL;
                cmd.vx = clampf_nan(ft->vel_x, -50.0f, 50.0f);
                cmd.vy = 0.0f;
            }
            ops->command_fighter(ctx, ft->gobj, &cmd);
        }
        if (done) {
            c->regen = 0u;
            c->sw_cd = (uint8_t)SB_CRATER_SW_CD;
            crater_new_pattern(c);
        }
    } else {
        /* The ground sinks toward what was dug. */
        for (uint32_t i = 0; i <= n; i++)
            if (c->d[i] < c->tgt[i]) c->d[i] = c->d[i] + SB_CRATER_DIG_SPEED > c->tgt[i] ? c->tgt[i] : c->d[i] + SB_CRATER_DIG_SPEED;
        /* Buried items: once the ground over one is dug down to it, it pops out. */
        float step = (c->rx[n] - c->rx[0]) / 256.0f;
        for (uint32_t b = 0; b < SB_CRATER_BURIED; b++) {
            if (!(c->bur_kind[b] & 0x80u)) continue;
            float x = c->rx[0] + step * (float)c->bur_xb[b], sy = 0.0f, dug = 0.0f;
            if (!crater_surf(c, x, &sy, &dug)) { c->bur_kind[b] &= 0x7Fu; continue; } /* fell into a hole */
            if (dug < (float)c->bur_depth[b]) continue;
            void* g = NULL;
            uint8_t kind = (uint8_t)(c->bur_kind[b] & 0x7Fu);
            if (ops && ops->spawn_drop) g = ops->spawn_drop(ctx, kind, x, sy + SB_CRATER_POP_Y, SB_CRATER_POP_VY);
            else if (ops && ops->spawn_item) g = ops->spawn_item(ctx, kind, x, sy + SB_CRATER_POP_Y);
            else g = (void*)1; /* nothing to spawn it: count it as out */
            if (!g) continue; /* the item limit: try again later */
            c->bur_kind[b] = kind;
        }
    }

    /* Segments: follow their two nodes, earth where dug, holes where dug through. */
    for (uint32_t k = 0; k < n; k++) {
        const SbBehaviourDesc* sd = &st->behaviours[c->member[k]].desc;
        bool through = c->d[k] >= c->dmax[k] - 0.125f && c->d[k + 1] >= c->dmax[k + 1] - 0.125f;
        if (crater_hole(c, k)) {
            if (through) continue;
            c->holes &= ~(1ull << k); /* refilled: solid again */
            if (ops && ops->set_group_enabled) ops->set_group_enabled(ctx, sd->group_idx, true);
            if (ops && ops->set_joint_hidden && sd->jobj_idx != SB_NO_INDEX) ops->set_joint_hidden(ctx, sd->jobj_idx, false);
        }
        if (through) {
            c->holes |= 1ull << k;
            if (ops && ops->set_group_enabled) ops->set_group_enabled(ctx, sd->group_idx, false);
            if (ops && ops->set_joint_hidden && sd->jobj_idx != SB_NO_INDEX) ops->set_joint_hidden(ctx, sd->jobj_idx, true);
            continue;
        }
        if (sd->jobj_idx == SB_NO_INDEX || !ops) continue;
        float rdx = c->rx[k + 1] - c->rx[k], rdy = c->ry[k + 1] - c->ry[k];
        float ddx = rdx, ddy = rdy - c->d[k + 1] + c->d[k];
        float ang = atan2f(ddy, ddx) - atan2f(rdy, rdx);
        if (!(ang == ang)) ang = 0.0f;
        float oy = -(c->d[k] + c->d[k + 1]) * 0.5f;
        float cy = clampf_nan(sd->y, -20000.0f, 20000.0f);
        if (ops->set_joint_offset) ops->set_joint_offset(ctx, sd->jobj_idx, 0.0f, oy);
        if (ops->set_joint_rotation)
            ops->set_joint_rotation(ctx, sd->jobj_idx, (c->rx[k] + c->rx[k + 1]) * 0.5f, cy + oy, ang);
        if (ops->set_joint_scale) {
            float len = sqrtf(ddx * ddx + ddy * ddy), rlen = sqrtf(rdx * rdx + rdy * rdy);
            ops->set_joint_scale(ctx, sd->jobj_idx, clampf_nan(rlen > 0.01f ? len / rlen : 1.0f, 0.25f, 4.0f));
        }
        if (ops->set_tint)
            ops->set_tint(ctx, sd->jobj_idx, c->d[k] + c->d[k + 1] > 2.0f * SB_CRATER_DUG_LEVEL ? SB_CRATER_EARTH_TINT : 0u);
    }

    /* The switch: red and up when ready, grey and pressed while refilling, amber rising on its cooldown. */
    if (swd && swd->jobj_idx != SB_NO_INDEX && ops) {
        float sc = 1.0f;
        uint32_t tint = SB_CRATER_SW_READY_TINT;
        if (c->regen) { sc = SB_CRATER_SW_MIN; tint = SB_CRATER_SW_DOWN_TINT; }
        else if (c->sw_cd) {
            sc = SB_CRATER_SW_MIN + (1.0f - SB_CRATER_SW_MIN) * (1.0f - (float)c->sw_cd / (float)SB_CRATER_SW_CD);
            tint = SB_CRATER_SW_CD_TINT;
        }
        if (ops->set_joint_offset)
            ops->set_joint_offset(ctx, swd->jobj_idx, 0.0f, -(1.0f - sc) * clampf_nan(swd->h, 0.0f, 4000.0f));
        if (ops->set_tint) ops->set_tint(ctx, swd->jobj_idx, tint);
    }
}

/* ---- Gravity Flip's orb (tools/physics_stages/gravity_flip.c in melee-physics-stages) ---- */

static void step_orb(SbStageState* st, uint16_t idx, const SbFighterSnapshot* fighters, uint32_t fighter_count,
                     const SbHostOps* ops, void* ctx) {
    const SbBehaviourDesc* d = &st->behaviours[idx].desc;
    float ox = clampf_nan(d->x, -20000.0f, 20000.0f), oy = clampf_nan(d->y, -20000.0f, 20000.0f);
    float w = clampf_nan(d->w, 1.0f, 4000.0f), h = clampf_nan(d->h, 1.0f, 4000.0f), r = (w < h ? w : h) * 0.5f;
    float axis2 = 2.0f * oy;
    st->orb_charge = clampf_nan(st->orb_charge, 0.0f, SB_ORB_CHARGE);
    if (st->orb_cooldown > SB_ORB_COOLDOWN) st->orb_cooldown = SB_ORB_COOLDOWN;
    if (st->orb_quake > SB_ORB_QUAKE) st->orb_quake = SB_ORB_QUAKE;
    st->orb_flipped = st->orb_flipped ? 1u : 0u;
    bool can_charge = st->orb_cooldown == 0, flip = false;

    for (uint32_t f = 0; f < fighter_count; f++) {
        const SbFighterSnapshot* ft = &fighters[f];
        uint8_t slot = ft->slot < SB_PEND_SLOTS ? ft->slot : (uint8_t)(SB_PEND_SLOTS - 1u);
        if (st->orb_cd[slot]) { st->orb_cd[slot]--; continue; }
        uint8_t nh = ft->hitbox_count > SB_MAX_HITBOXES ? (uint8_t)SB_MAX_HITBOXES : ft->hitbox_count;
        for (uint8_t k = 0; k < nh; k++) {
            const SbHitboxSnapshot* hb = &ft->hitboxes[k];
            float cx, cy, rr = r + clampf_nan(hb->radius, 0.0f, 200.0f);
            if (seg_dist2(ox, oy, clampf_nan(hb->prev_x, -20000.0f, 20000.0f), clampf_nan(hb->prev_y, -20000.0f, 20000.0f),
                          clampf_nan(hb->x, -20000.0f, 20000.0f), clampf_nan(hb->y, -20000.0f, 20000.0f), &cx, &cy) > rr * rr)
                continue;
            float dmg = clampf_nan(hb->damage, 0.0f, 999.0f);
            if (ops && ops->attacker_hit) ops->attacker_hit(ctx, ft->gobj, hb->index, (int32_t)(dmg * SB_ORB_LAG_K));
            st->orb_cd[slot] = (uint8_t)SB_ORB_HIT_CD;
            if (can_charge) {
                st->orb_charge += dmg + clampf_nan((float)hb->bkb, 0.0f, 999.0f) * SB_PEND_BKB_SCALE
                                  + clampf_nan((float)hb->kbg, 0.0f, 999.0f) * SB_PEND_KBG_SCALE;
                if (ft->port != st->orb_owner) {
                    st->orb_owner = ft->port;
                    if (ops && ops->set_owner && d->jobj_idx != SB_NO_INDEX) ops->set_owner(ctx, d->jobj_idx, ft->gobj, ft->port);
                }
                if (st->orb_charge >= SB_ORB_CHARGE) { flip = true; can_charge = false; }
            }
            break;
        }
    }

    if (flip) {
        /* everyone mirrored across the line through the orb; the host turns the view and the camera */
        for (uint32_t f = 0; f < fighter_count; f++) {
            const SbFighterSnapshot* ft = &fighters[f];
            if (ft->busy || ft->state_owns_pos || ft->on_ledge || !ops || !ops->command_fighter) continue;
            SbFighterCommand cmd;
            memset(&cmd, 0, sizeof(cmd));
            cmd.flags = SB_FC_MIRROR;
            cmd.dy = clampf_nan(axis2, -1000.0f, 1000.0f);
            cmd.vx = SB_ORB_ECB_PAD;
            cmd.facing = ft->facing < 0.0f ? -1.0f : 1.0f;
            ops->command_fighter(ctx, ft->gobj, &cmd);
        }
        st->orb_flipped ^= 1u;
        st->orb_quake = (uint8_t)SB_ORB_QUAKE;
        st->orb_charge = 0.0f;
        st->orb_cooldown = (uint16_t)SB_ORB_COOLDOWN;
        if (ops && ops->play_sound) ops->play_sound(ctx, SB_ORB_FLIP_SFX);
    } else if (st->orb_cooldown) {
        st->orb_cooldown--;
    }
    if (st->orb_quake) st->orb_quake--;
    if (ops && ops->set_view_flip) ops->set_view_flip(ctx, st->orb_flipped != 0, axis2, st->orb_quake);

    /* The counter: the seconds of rest left (amber), else how full it is (white, in percent). */
    if (d->jobj_idx != SB_NO_INDEX && ops && ops->set_counter) {
        uint16_t v = 0;
        if (st->orb_cooldown) v = (uint16_t)(SB_COUNTER_WHOLE | SB_COUNTER_AMBER | ((st->orb_cooldown + 59u) / 60u));
        else if (st->orb_charge > 0.0f) {
            uint32_t pc = (uint32_t)(st->orb_charge * (100.0f / SB_ORB_CHARGE));
            v = (uint16_t)(SB_COUNTER_WHOLE | SB_COUNTER_WHITE | (pc < 1u ? 1u : pc > 99u ? 99u : pc));
        }
        ops->set_counter(ctx, d->jobj_idx, v);
    }
}

static void step_behaviours(SbStageState* st, const SbFighterSnapshot* fighters, uint32_t fighter_count,
                            const SbHostOps* ops, void* ctx) {
    uint8_t stood[SB_MAX_BEHAVIOURS]; /* fighters standing on each */
    memset(stood, 0, sizeof(stood));

    /* 1. Fighter floor interactions (crumble contact, bounce launch, conveyor slide). */
    for (uint32_t f = 0; f < fighter_count; f++) {
        const SbFighterSnapshot* ft = &fighters[f];
        if (!ft->grounded || ft->floor_group < 0) continue;
        for (uint16_t i = 0; i < st->behav_count; i++) {
            SbBehaviourState* bs = &st->behaviours[i];
            if ((int32_t)bs->desc.group_idx != ft->floor_group) continue;
            if (bs->phase == SB_PHASE_GONE) continue;

            if (bs->desc.kind == SB_BH_CRUMBLE) {
                if (stood[i] < 255u) stood[i]++;
            } else if (bs->desc.kind == SB_BH_BOUNCE) {
                if (!ft->state_owns_pos && bs->cooldown == 0 && ops && ops->apply_bounce) {
                    float v = clampf_nan(bs->desc.param_a, 0.0f, SB_MAX_SPEED);
                    if (v == 0.0f) v = SB_DEFAULT_BOUNCE_POWER;
                    ops->apply_bounce(ctx, ft->gobj, v);
                    bs->cooldown = 6;
                }
            } else if (bs->desc.kind == SB_BH_CONVEYOR) {
                if (ops && ops->apply_conveyor) {
                    float v = clampf_nan(bs->desc.param_a, -SB_MAX_SPEED, SB_MAX_SPEED);
                    if (v == 0.0f) v = SB_DEFAULT_CONVEYOR_SPEED;
                    ops->apply_conveyor(ctx, ft->gobj, v * cosf(bs->desc.rot), v * sinf(bs->desc.rot));
                }
            }
        }
    }

    /* 2. Ledges and downward hits wear worn crumbles. */
    wear_from_fighters(st, fighters, fighter_count);
    step_portals(st, fighters, fighter_count, ops, ctx);
    step_vines(st, fighters, fighter_count, ops, ctx);
    for (uint32_t c = 0; c < SB_MAX_SANDS; c++)
        if (st->sands[c].n) step_sand(st, &st->sands[c], fighters, fighter_count, ops, ctx);
    step_crater(st, fighters, fighter_count, ops, ctx);

    uint32_t cams = 0; /* pendulum cameras handed out */
    /* 3. Crumble & breakable timers, shake/fall offsets, and fighter-safe regrow; pendulums. */
    for (uint16_t i = 0; i < st->behav_count; i++) {
        SbBehaviourState* bs = &st->behaviours[i];
        if (bs->cooldown > 0) bs->cooldown--;
        uint8_t ty = bs->desc.kind;
        if (ty == SB_BH_PENDULUM) {
            step_pendulum(bs, fighters, fighter_count, ops, ctx);
            pend_camera(bs, cams++, ops, ctx);
            continue;
        }
        if (ty == SB_BH_SEESAW) {
            step_seesaw(bs, fighters, fighter_count, ops, ctx);
            continue;
        }
        if (ty == SB_BH_BUMPER) {
            step_bumper(bs, ops, ctx);
            continue;
        }
        if (ty == SB_BH_ORB) {
            bool first = true; /* one orb a stage: the first runs it */
            for (uint16_t j = 0; j < i && first; j++) if (st->behaviours[j].desc.kind == SB_BH_ORB) first = false;
            if (first) step_orb(st, i, fighters, fighter_count, ops, ctx);
            continue;
        }
        if (ty == SB_BH_CANNON) {
            step_cannon(st, i, fighters, fighter_count, ops, ctx);
            continue;
        }
        if (ty == SB_BH_TOPPLE) {
            step_topple(bs, fighters, fighter_count, ops, ctx);
            continue;
        }
        if (ty == SB_BH_LOG) {
            step_log(bs, fighters, fighter_count, ops, ctx);
            continue;
        }
        if (ty != SB_BH_CRUMBLE && ty != SB_BH_BREAKABLE) continue;
        if (ty == SB_BH_CRUMBLE && crumble_worn(&bs->desc)) {
            step_worn_crumble(bs, i, stood[i], fighters, fighter_count, ops, ctx);
            continue;
        }
        uint16_t regrow = (ty == SB_BH_BREAKABLE && bs->desc.period) ? bs->desc.period : SB_REGROW_FRAMES;

        if (bs->phase == SB_PHASE_GONE) {
            if (bs->timer < regrow) {
                bs->timer++;
                if (ty == SB_BH_CRUMBLE && bs->desc.jobj_idx != SB_NO_INDEX && ops && ops->set_joint_offset) {
                    float t = (float)bs->timer;
                    bs->fall_y = -0.5f * SB_CRUMBLE_FALL_G * t * t;
                    ops->set_joint_offset(ctx, bs->desc.jobj_idx, 0.0f, bs->fall_y);
                }
            } else if (shape_clear_of_fighters(&bs->desc, fighters, fighter_count)) {
                bs->phase = SB_PHASE_IDLE;
                bs->timer = 0;
                bs->fall_y = 0.0f;
                if (bs->desc.jobj_idx != SB_NO_INDEX) {
                    if (ops && ops->set_joint_offset) ops->set_joint_offset(ctx, bs->desc.jobj_idx, 0.0f, 0.0f);
                    if (ops && ops->set_joint_hidden) ops->set_joint_hidden(ctx, bs->desc.jobj_idx, false);
                }
                if (bs->desc.group_idx != SB_NO_INDEX && ops && ops->set_group_enabled) {
                    ops->set_group_enabled(ctx, bs->desc.group_idx, true);
                }
            }
        } else if (ty == SB_BH_BREAKABLE) {
            if (shape_struck(&bs->desc, fighters, fighter_count)) {
                bs->phase = SB_PHASE_GONE;
                bs->timer = 0;
                if (bs->desc.jobj_idx != SB_NO_INDEX && ops && ops->set_joint_hidden) {
                    ops->set_joint_hidden(ctx, bs->desc.jobj_idx, true);
                }
                if (bs->desc.group_idx != SB_NO_INDEX && ops && ops->set_group_enabled) {
                    ops->set_group_enabled(ctx, bs->desc.group_idx, false);
                }
            }
        } else if (ty == SB_BH_CRUMBLE) {
            if (stood[i]) {
                bs->phase = SB_PHASE_SHAKING;
                bs->timer++;
                if (bs->timer >= SB_CRUMBLE_FRAMES) {
                    bs->phase = SB_PHASE_GONE;
                    bs->timer = 0;
                    bs->fall_y = 0.0f;
                    if (bs->desc.jobj_idx != SB_NO_INDEX && ops && ops->set_joint_hidden) {
                        ops->set_joint_hidden(ctx, bs->desc.jobj_idx, true);
                    }
                    if (bs->desc.group_idx != SB_NO_INDEX && ops && ops->set_group_enabled) {
                        ops->set_group_enabled(ctx, bs->desc.group_idx, false);
                    }
                } else if (bs->desc.jobj_idx != SB_NO_INDEX && ops && ops->set_joint_offset) {
                    float sign = (bs->timer & 2u) ? 1.0f : -1.0f;
                    ops->set_joint_offset(ctx, bs->desc.jobj_idx, sign * SB_CRUMBLE_SHAKE_AMP, 0.0f);
                }
            } else if (bs->phase == SB_PHASE_SHAKING) {
                /* Hold accumulated crumble progress (like ISO) and stop jittering while nobody stands on it. */
                if (bs->desc.jobj_idx != SB_NO_INDEX && ops && ops->set_joint_offset) {
                    ops->set_joint_offset(ctx, bs->desc.jobj_idx, 0.0f, 0.0f);
                }
            }
        }
    }
}

static void step_objects(SbStageState* st, const SbHostOps* ops, void* ctx) {
    for (uint16_t j = 0; j < st->obj_count; j++) {
        SbObjectState* os = &st->objects[j];
        if (os->live_gobj && ops && ops->query_item) {
            SbItemStatus s = { false, false, 0.0f, 0.0f };
            ops->query_item(ctx, os->live_gobj, &s);
            bool lost = !s.alive;
            if (!lost && os->desc.kind == SB_OBJ_ITEM) {
                float dx = s.x - os->desc.x, dy = s.y - os->desc.y;
                if (s.held || dx * dx + dy * dy > SB_ITEM_LOST_DIST * SB_ITEM_LOST_DIST) {
                    lost = true;
                }
            }
            if (lost) {
                os->live_gobj = NULL;
                os->timer = os->desc.period ? os->desc.period : SB_DEFAULT_ITEM_RESPAWN;
            }
        }
        if (!os->live_gobj) {
            if (os->timer > 0) {
                os->timer--;
            } else if (os->desc.kind == SB_OBJ_FLIPPER) {
                if (ops && ops->spawn_flipper) {
                    os->live_gobj = ops->spawn_flipper(ctx, os->desc.jobj_idx, os->desc.x, os->desc.y);
                }
            } else if (os->desc.kind == SB_OBJ_ITEM) {
                if (ops && ops->spawn_item) {
                    os->live_gobj = ops->spawn_item(ctx, os->desc.item_kind, os->desc.x, os->desc.y);
                }
            }
        }
    }
}

static void step_title_card(SbStageState* st, const SbHostOps* ops, void* ctx) {
    if (!(st->flags & SB_HDR_FLAG_TITLE_CARD) || st->name[0] == '\0') return;
    if (st->title_age <= SB_TITLE_DURATION) {
        uint8_t a = sb_title_alpha(st->title_age);
        if (ops && ops->update_title_card) {
            ops->update_title_card(ctx, st->name, a, a > 0);
        }
        if (st->title_age < SB_TITLE_DURATION) {
            st->title_age++;
        }
    }
}

void sb_step_frame(SbStageState* st, const SbFighterSnapshot* fighters, uint32_t fighter_count,
                   const SbHostOps* ops, void* ctx) {
    step_behaviours(st, fighters, fighter_count, ops, ctx);
    for (uint32_t c = 0; c < SB_MAX_BRIDGES; c++) step_bridge(st, &st->bridges[c], fighters, fighter_count, ops, ctx);
    step_objects(st, ops, ctx);
    step_title_card(st, ops, ctx);
}
