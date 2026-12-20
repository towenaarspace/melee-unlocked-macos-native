/* The versus screen's face: brows, cheeks and the corners of the mouth (owner 12-20: "the faces and eyes and mouth need to
 * move ... but don't break the graphics").
 *
 * The fighter on the versus screen is the intro's own model. Its jaw, lips and lids have bones (mu_face_rig.c); its brows,
 * cheeks and the corners of its mouth are part of one skinned mesh, so those vertices are moved. They are never moved in
 * place: the mesh data belongs to the loaded costume, which the match draws next. The head's pieces get their own copy of the
 * positions (as floats, so nothing steps or overflows) and draw from that copy; it goes away with this scene's models. Every
 * point moves by one smooth function of where it rests on the head, so pieces that meet stay together, and the neck's share
 * fades out with its own bone weights.
 *
 * Picture only, on this machine: no fighter state, no match data.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <Runtime/platform.h>
#include <math.h>
#include <string.h>
#include <melee/ft/ftparts.h>
#include <melee/ft/types.h>
#include <sysdolphin/baselib/aobj.h>
#include <sysdolphin/baselib/dobj.h>
#include <sysdolphin/baselib/gobj.h>
#include <sysdolphin/baselib/initialize.h>
#include <sysdolphin/baselib/jobj.h>
#include <sysdolphin/baselib/list.h>
#include <sysdolphin/baselib/memory.h>
#include <sysdolphin/baselib/mobj.h>
#include <sysdolphin/baselib/mtx.h>
#include <sysdolphin/baselib/pobj.h>
#include <sysdolphin/baselib/tobj.h>
#include <mu_native.h>
#include "mu_face_mesh.h"

#define FM_ARRAYS 24
#define FM_DESCS 48
#define FM_PIECES 320
#define FM_SLOTS 10
#define FM_SMOOTH(t) ((t) <= 0.0f ? 0.0f : (t) >= 1.0f ? 1.0f : (t) * (t) * (3.0f - 2.0f * (t)))

typedef struct FmVert {
    float h[3];        /* where it rests on the head: right, up, forward (the head joint's units) */
    float weight;      /* the head's share of it: 1 on the head, less across the neck */
    float to[3][3];    /* one unit right, up, forward, in the mesh's own space */
    float base[3];
    f32* out;          /* the copy's x, y, z (big end) */
} FmVert;
typedef struct FmArray { const u8* from; int stride, comps, type, frac, count; u8* copy; u16* seen; } FmArray;
typedef struct FmDesc { HSD_VtxDescList *from, *copy; } FmDesc;
typedef struct FmPiece { HSD_PObj* pobj; HSD_JObj* jobj; int eye; } FmPiece;
typedef struct FmAttr { int pnmtx, pos, pos_size, size; } FmAttr;   /* byte offsets in one vertex */

static struct {
    FmVert* vert;
    int verts;
    /* The face, in the head's units: the eyes' middle, half the space between them, an eye's half height, the nose, the mouth. */
    float eye_u, eye_f, eye_r, eye_h, nose_u, nose_f, mouth_u, mouth_f, size;
} fm;

static void put_f32(f32* at, float v)   /* as the disc's own arrays: big end */
{
    union { float f; u32 u; } x;
    x.f = v;
    x.u = __builtin_bswap32(x.u);
    memcpy(at, &x, 4);
}

static float component(const u8* p, int type, int frac)
{
    switch (type) {
    case GX_U8: return (float) p[0] / (float) (1 << frac);
    case GX_S8: return (float) (s8) p[0] / (float) (1 << frac);
    case GX_U16: return (float) (u16) ((p[0] << 8) | p[1]) / (float) (1 << frac);
    case GX_S16: return (float) (s16) ((p[0] << 8) | p[1]) / (float) (1 << frac);
    default: {
        union { float f; u32 u; } x;
        memcpy(&x, p, 4);
        x.u = __builtin_bswap32(x.u);
        return x.f;
    }
    }
}
/* A soft edge: 1 at 0, as exp(-x) falls. (Melee's own expf, lb_00CE.c, is a series that does not end for these.) */
static float fade(float x) { return 1.0f / (1.0f + x * (1.0f + x * (0.5f + x * (0.1666667f + x * 0.0416667f)))); }

static int component_size(int type) { return type == GX_U8 || type == GX_S8 ? 1 : type == GX_F32 ? 4 : 2; }

/* One vertex of this piece in its display list. 0: something this code does not read (a colour or position sent directly). */
static int read_layout(HSD_VtxDescList* list, FmAttr* a)
{
    HSD_VtxDescList* d;
    memset(a, 0, sizeof *a);
    a->pnmtx = a->pos = -1;
    for (d = list; d->attr != GX_VA_NULL; ++d) {
        const int attr = (int) d->attr, kind = (int) d->attr_type;
        int n;
        if (attr <= GX_VA_TEX7MTXIDX) n = kind == GX_DIRECT ? 1 : 0;
        else if (kind == GX_INDEX8) n = 1;
        else if (kind == GX_INDEX16) n = 2;
        else if (kind == GX_NONE) n = 0;
        else if (kind == GX_DIRECT && (attr == GX_VA_CLR0 || attr == GX_VA_CLR1) && (unsigned) d->comp_type < 6) {   /* Captain Falcon's */
            static const u8 bytes[6] = { 2, 3, 4, 2, 3, 4 };
            n = bytes[(int) d->comp_type];
        }
        else return 0;
        if (n == 0) continue;
        if (attr == GX_VA_PNMTXIDX) a->pnmtx = a->size;
        if (attr == GX_VA_POS) { a->pos = a->size; a->pos_size = n; }
        if (attr == GX_VA_NBT) return 0;
        a->size += n;
    }
    return a->pos >= 0 && a->size > 0;
}

/* Each vertex of a piece. Returns the next one's bytes, NULL at the end. */
typedef struct FmWalk { const u8 *at, *end; int left, size; } FmWalk;
static void walk_start(FmWalk* w, HSD_PObj* pobj, int size)
{
    w->at = pobj->display;
    w->end = pobj->display + (pobj->n_display << 5);
    w->left = 0;
    w->size = size;
}
static const u8* walk_next(FmWalk* w)
{
    const u8* p;
    while (w->left == 0) {
        if (w->at + 3 > w->end || w->at[0] < 0x80 || w->at[0] >= 0xC0) return NULL;   /* the padding after the last strip */
        w->left = (w->at[1] << 8) | w->at[2];
        w->at += 3;
    }
    if (w->at + w->size > w->end) return NULL;
    p = w->at;
    w->at += w->size;
    --w->left;
    return p;
}
static int index_at(const u8* v, int at, int size) { return size == 1 ? v[at] : (v[at] << 8) | v[at + 1]; }

static int under(HSD_JObj* j, HSD_JObj* head)
{
    for (; j != NULL; j = j->parent) if (j == head) return 1;
    return 0;
}

/* The matrices a piece draws with (as HSD_PObj's set-up loads them, without the camera) and the head's share of each. */
static int piece_slots(HSD_JObj* jobj, HSD_PObj* pobj, HSD_JObj* head, Mtx m[FM_SLOTS], float share[FM_SLOTS])
{
    const int type = pobj->flags & (POBJ_SHAPEANIM | POBJ_ENVELOPE);
    HSD_SList* list;
    Mtx node, tmp;
    MtxPtr right;
    int n = 0;
    if (type == POBJ_SHAPEANIM) return 0;
    HSD_JObjSetupMatrix(jobj);
    if (type == POBJ_SKIN) {
        PSMTXCopy(jobj->mtx, m[0]);
        share[0] = under(jobj, head) ? 1.0f : 0.0f;
        if (pobj->u.jobj == NULL) return 1;
        HSD_JObjSetupMatrix(pobj->u.jobj);
        PSMTXCopy(pobj->u.jobj->mtx, m[1]);
        share[1] = under(pobj->u.jobj, head) ? 1.0f : 0.0f;
        return 2;
    }
    {
        extern MtxPtr _HSD_mkEnvelopeModelNodeMtx(HSD_JObj*, MtxPtr);
        right = _HSD_mkEnvelopeModelNodeMtx(jobj, node);
    }
    for (list = pobj->u.envelope_list; list != NULL && n < FM_SLOTS; list = list->next, ++n) {
        HSD_Envelope* e = list->data;
        if (e == NULL || e->jobj == NULL) return 0;
        share[n] = 0.0f;
        if (e->weight >= 1.0f) {
            HSD_JObjSetupMatrix(e->jobj);
            if (right != NULL && e->jobj->envelopemtx == NULL) return 0;
            if (right != NULL) PSMTXConcat(e->jobj->mtx, e->jobj->envelopemtx, m[n]);
            else PSMTXCopy(e->jobj->mtx, m[n]);
            share[n] = under(e->jobj, head) ? 1.0f : 0.0f;
        } else {
            memset(m[n], 0, sizeof(Mtx));
            for (; e != NULL; e = e->next) {
                int r, c;
                if (e->jobj == NULL || e->jobj->envelopemtx == NULL) return 0;
                HSD_JObjSetupMatrix(e->jobj);
                PSMTXConcat(e->jobj->mtx, e->jobj->envelopemtx, tmp);
                for (r = 0; r < 3; ++r) for (c = 0; c < 4; ++c) m[n][r][c] += e->weight * tmp[r][c];
                if (under(e->jobj, head)) share[n] += e->weight;
            }
        }
        if (right != NULL) {
            PSMTXConcat(m[n], right, tmp);
            PSMTXCopy(tmp, m[n]);
        }
    }
    return n;
}

static int invert3(const float a[3][3], float o[3][3])
{
    const float c0 = a[1][1] * a[2][2] - a[1][2] * a[2][1], c1 = a[1][2] * a[2][0] - a[1][0] * a[2][2],
                c2 = a[1][0] * a[2][1] - a[1][1] * a[2][0];
    const float det = a[0][0] * c0 + a[0][1] * c1 + a[0][2] * c2;
    float k;
    if (!(fabsf(det) > 1e-9f)) return 0;
    k = 1.0f / det;
    o[0][0] = c0 * k; o[1][0] = c1 * k; o[2][0] = c2 * k;
    o[0][1] = (a[0][2] * a[2][1] - a[0][1] * a[2][2]) * k;
    o[1][1] = (a[0][0] * a[2][2] - a[0][2] * a[2][0]) * k;
    o[2][1] = (a[0][1] * a[2][0] - a[0][0] * a[2][1]) * k;
    o[0][2] = (a[0][1] * a[1][2] - a[0][2] * a[1][1]) * k;
    o[1][2] = (a[0][2] * a[1][0] - a[0][0] * a[1][2]) * k;
    o[2][2] = (a[0][0] * a[1][1] - a[0][1] * a[1][0]) * k;
    return 1;
}

/* The face's right, up and forward as directions in the head joint's own space. Every fighter is modelled facing +Z, and a
 * skinned joint keeps the matrix that takes the model into its own space, so this needs no list of fighters. */
int mu_face_mesh_axes(HSD_JObj* head, float axis[3][3])
{
    HSD_JObj* j = head;
    float m[3][3];
    int r, c, k;
    while (j != NULL && j->envelopemtx == NULL) j = j->parent;
    if (j == NULL) return 0;
    if (j == head) {
        for (r = 0; r < 3; ++r) for (c = 0; c < 3; ++c) m[r][c] = head->envelopemtx[r][c];
    } else {
        Mtx whole;
        float hm[3][3], inv[3][3];
        HSD_JObjSetupMatrix(head);
        HSD_JObjSetupMatrix(j);
        PSMTXConcat(j->mtx, j->envelopemtx, whole);
        for (r = 0; r < 3; ++r) for (c = 0; c < 3; ++c) hm[r][c] = head->mtx[r][c];
        if (!invert3(hm, inv)) return 0;
        for (r = 0; r < 3; ++r)
            for (c = 0; c < 3; ++c) { m[r][c] = 0.0f; for (k = 0; k < 3; ++k) m[r][c] += inv[r][k] * whole[k][c]; }
    }
    for (c = 0; c < 3; ++c) {
        const float len = sqrtf(m[0][c] * m[0][c] + m[1][c] * m[1][c] + m[2][c] * m[2][c]);
        if (!(len > 1e-6f)) return 0;
        for (r = 0; r < 3; ++r) axis[c][r] = m[r][c] / len;
    }
    return 1;
}

static int eye_piece(Fighter* fp, HSD_DObj* dobj)
{
    HSD_TObj* t;
    int i;
    if (dobj->mobj == NULL) return -1;
    for (t = dobj->mobj->tobj; t != NULL; t = t->next)
        for (i = 0; i < (int) fp->tobj_list.n_costume_tobjs && i < 5; ++i)
            if (fp->tobj_list.costume_tobjs[i] == t) return i;
    return -1;
}

/* Every piece, hidden ones too: Melee shows a fighter's pieces (the near or the far model's) only while it draws them. */
static int gather(Fighter* fp, HSD_JObj* j, FmPiece* out, int n)
{
    for (; j != NULL; j = j->next) {
        if (union_type_dobj(j) && !(j->flags & JOBJ_INSTANCE)) {
            HSD_DObj* d;
            for (d = j->u.dobj; d != NULL; d = d->next) {
                HSD_PObj* p;
                const int eye = eye_piece(fp, d);
                for (p = d->pobj; p != NULL && n < FM_PIECES; p = p->next) {
                    if (p->verts == NULL || p->display == NULL || p->n_display == 0) continue;
                    out[n].pobj = p; out[n].jobj = j; out[n].eye = eye;
                    ++n;
                }
            }
        }
        if (!(j->flags & JOBJ_INSTANCE)) n = gather(fp, j->child, out, n);
    }
    return n;
}

static HSD_VtxDescList* find_attr(HSD_VtxDescList* d, int attr)
{
    for (; d->attr != GX_VA_NULL; ++d) if ((int) d->attr == attr) return d;
    return NULL;
}
static FmArray* array_for(FmArray* a, int* n, HSD_VtxDescList* d)
{
    const u8* from = DP(d->vertex);
    int i;
    for (i = 0; i < *n; ++i) if (a[i].from == from && a[i].stride == d->stride && a[i].type == (int) d->comp_type && a[i].frac == d->frac) return &a[i];
    if (*n == FM_ARRAYS || from == NULL) return NULL;
    a[i].from = from; a[i].stride = d->stride; a[i].type = (int) d->comp_type; a[i].frac = d->frac;
    a[i].comps = d->comp_cnt == GX_POS_XYZ ? 3 : 2;
    a[i].count = 0; a[i].copy = NULL; a[i].seen = NULL;
    ++*n;
    return &a[i];
}

/* The face's own landmarks from its points: the eyes from the pieces with the eye textures, the nose as the furthest point
 * forward under them, the chin as the lowest one still at the front, the mouth between. */
static void landmarks(int eye_points, const float eye_sum[3], float eye_abs, float eye_low, float eye_high)
{
    float lo[3] = { 1e9f, 1e9f, 1e9f }, hi[3] = { -1e9f, -1e9f, -1e9f }, chin;
    int i, k;
    for (i = 0; i < fm.verts; ++i)
        for (k = 0; k < 3 && fm.vert[i].weight > 0.99f; ++k) {
            if (fm.vert[i].h[k] < lo[k]) lo[k] = fm.vert[i].h[k];
            if (fm.vert[i].h[k] > hi[k]) hi[k] = fm.vert[i].h[k];
        }
    if (eye_points > 2) {
        fm.eye_u = eye_sum[1] / (float) eye_points;
        fm.eye_f = eye_sum[2] / (float) eye_points;
        fm.eye_r = eye_abs / (float) eye_points;
        fm.eye_h = (eye_high - eye_low) * 0.5f;
    } else {   /* a helmet or a visor: the usual place on a head this size */
        fm.eye_r = (hi[0] - lo[0]) * 0.16f;
        fm.eye_u = lo[1] + (hi[1] - lo[1]) * 0.55f;
        fm.eye_f = lo[2] + (hi[2] - lo[2]) * 0.8f;
        fm.eye_h = fm.eye_r * 0.6f;
    }
    if (fm.eye_r < 0.05f * (hi[0] - lo[0])) fm.eye_r = 0.05f * (hi[0] - lo[0]);
    if (fm.eye_h > fm.eye_r * 1.6f) fm.eye_h = fm.eye_r * 1.6f;
    fm.nose_f = -1e9f;
    for (i = 0; i < fm.verts; ++i) {
        const FmVert* v = &fm.vert[i];
        if (v->weight < 0.99f || fabsf(v->h[0]) > fm.eye_r * 0.7f || v->h[1] > fm.eye_u + fm.eye_h * 0.3f ||
            v->h[1] < fm.eye_u - fm.eye_r * 3.5f) continue;
        if (v->h[2] > fm.nose_f) { fm.nose_f = v->h[2]; fm.nose_u = v->h[1]; }
    }
    if (fm.nose_f < -1e8f) { fm.nose_f = fm.eye_f; fm.nose_u = fm.eye_u - fm.eye_r; }
    chin = fm.nose_u - fm.eye_r * 0.4f;
    for (i = 0; i < fm.verts; ++i) {
        const FmVert* v = &fm.vert[i];
        const float back = fm.eye_f - fm.eye_r * 1.1f;
        if (v->weight < 0.8f || fabsf(v->h[0]) > fm.eye_r || v->h[2] < back || v->h[1] < fm.eye_u - fm.eye_r * 4.5f) continue;
        if (v->h[1] < chin) chin = v->h[1];
    }
    fm.mouth_u = fm.nose_u - (fm.nose_u - chin) * 0.5f;
    fm.mouth_f = -1e9f;
    fm.size = fm.eye_u - chin;
    if (fm.size < fm.eye_r * 1.2f) fm.size = fm.eye_r * 1.2f;
    for (i = 0; i < fm.verts; ++i) {
        const FmVert* v = &fm.vert[i];
        if (v->weight > 0.8f && fabsf(v->h[0]) < fm.eye_r && fabsf(v->h[1] - fm.mouth_u) < fm.size * 0.2f && v->h[2] > fm.mouth_f) fm.mouth_f = v->h[2];
    }
    if (fm.mouth_f < -1e8f) fm.mouth_f = fm.nose_f;
}

/* How many of the pieces' corners are on this joint or below it, and how high they are on the screen on average. */
static float carried(const FmPiece* piece, int pieces, HSD_JObj* joint, float* height)
{
    float n = 0, up = 0;
    int i;
    for (i = 0; i < pieces; ++i) {
        HSD_PObj* p = piece[i].pobj;
        HSD_VtxDescList* d = find_attr(p->verts, GX_VA_POS);
        Mtx m[FM_SLOTS];
        float share[FM_SLOTS];
        FmAttr at;
        FmWalk w;
        const u8* v;
        const int slots = piece_slots(piece[i].jobj, p, joint, m, share);
        if (slots == 0 || d == NULL || !read_layout(p->verts, &at)) continue;
        for (walk_start(&w, p, at.size); (v = walk_next(&w)) != NULL;) {
            const int slot = at.pnmtx >= 0 ? v[at.pnmtx] / 3 : 0;
            if (slot >= slots || share[slot] <= 0.5f) continue;
            n += 1.0f;
            if (height != NULL) {
                const u8* at_p = (const u8*) DP(d->vertex) + index_at(v, at.pos, at.pos_size) * d->stride;
                const int size = component_size((int) d->comp_type);
                int c;
                up += m[slot][1][3];
                for (c = 0; c < (d->comp_cnt == GX_POS_XYZ ? 3 : 2); ++c) up += m[slot][1][c] * component(at_p + c * size, (int) d->comp_type, d->frac);
            }
        }
    }
    if (height != NULL) *height = n > 0 ? up / n : 0.0f;
    return n;
}

/* No eyes to go by (Ganondorf's are painted on): the highest part that carries a head's share of the model. */
static void highest(const FmPiece* piece, int pieces, HSD_JObj* j, float total, HSD_JObj** best, float* best_up)
{
    for (; j != NULL; j = j->next) {
        float up;
        const float n = (j->flags & JOBJ_INSTANCE) ? 0.0f : carried(piece, pieces, j, &up);
        if (n < total * 0.06f) continue;   /* nothing below it carries more */
        if (n < total * 0.45f && (*best == NULL || up > *best_up)) { *best = j; *best_up = up; }
        highest(piece, pieces, j->child, total, best, best_up);
    }
}

/* The joint that carries most of the eyes: Melee's own head part is not the head on every fighter (Yoshi's is a small
 * joint by his saddle). */
HSD_JObj* mu_face_mesh_head(HSD_GObj* gobj, HSD_JObj* head)
{
    static FmPiece piece[FM_PIECES];
    struct { HSD_JObj* j; float points; } tally[12];
    const int pieces = gather(gobj->user_data, gobj->hsd_obj, piece, 0);
    int i, k, n = 0, best = -1;
    for (i = 0; i < pieces; ++i) {
        HSD_PObj* p = piece[i].pobj;
        HSD_JObj* of[FM_SLOTS] = { NULL };
        FmAttr at;
        FmWalk w;
        const u8* v;
        if (piece[i].eye < 0 || piece[i].eye > 1 || !read_layout(p->verts, &at)) continue;
        if ((p->flags & (POBJ_SHAPEANIM | POBJ_ENVELOPE)) == POBJ_ENVELOPE) {
            HSD_SList* list;
            for (k = 0, list = p->u.envelope_list; list != NULL && k < FM_SLOTS; list = list->next, ++k) {
                HSD_Envelope* e = list->data;
                float most = 0.0f;
                for (; e != NULL; e = e->next) if (e->weight > most) { most = e->weight; of[k] = e->jobj; }
            }
        } else of[0] = piece[i].jobj;
        for (walk_start(&w, p, at.size); (v = walk_next(&w)) != NULL;) {
            const int slot = at.pnmtx >= 0 ? v[at.pnmtx] / 3 : 0;
            if (slot >= FM_SLOTS || of[slot] == NULL) continue;
            for (k = 0; k < n && tally[k].j != of[slot]; ++k) {}
            if (k == n) { if (n == 12) continue; tally[n].j = of[slot]; tally[n++].points = 0.0f; }
            tally[k].points += 1.0f;
        }
    }
    for (k = 0; k < n; ++k) if (best < 0 || tally[k].points > tally[best].points) best = k;
    if (best < 0) {
        HSD_JObj* top = NULL;
        const float total = carried(piece, pieces, gobj->hsd_obj, NULL);
        float up = 0;
        if (carried(piece, pieces, head, NULL) >= total * 0.04f) return NULL;   /* Melee's own head part is one */
        highest(piece, pieces, gobj->hsd_obj, total, &top, &up);
        return top;
    }
    {   /* Eyes on bones of their own (Yoshi): up to the joint that carries a head. */
        HSD_JObj* j = tally[best].j;
        float eyes = 0;
        for (k = 0; k < n; ++k) eyes += tally[k].points;
        for (k = 0; k < 4 && j->parent != NULL && carried(piece, pieces, j, NULL) < eyes * 3.0f; ++k) j = j->parent;
        return j;
    }
}

int mu_face_mesh_start(HSD_GObj* gobj, HSD_JObj* head)
{
    Fighter* fp = gobj->user_data;
    static FmPiece piece[FM_PIECES];
    FmArray pos[FM_ARRAYS];
    FmDesc desc[FM_DESCS];
    u8 used[FM_PIECES];
    float axis[3][3], hm[3][3], hinv[3][3], eye_sum[3] = { 0, 0, 0 }, eye_abs = 0, eye_low = 1e9f, eye_high = -1e9f;
    int pieces, n_pos = 0, n_desc = 0, i, k, r, total = 0, eye_points = 0;
    u32 need = 0;
    u8* mem;

    memset(&fm, 0, sizeof fm);
    /* Mr. Game & Watch is cut from a sheet, his mouth an opening in it: his whole head turns and stretches instead. */
    if (fp == NULL || fp->kind == Ft_Kind_GameWatch || head == NULL || !mu_face_mesh_axes(head, axis)) return 0;
    HSD_JObjSetupMatrix(head);
    for (r = 0; r < 3; ++r) for (k = 0; k < 3; ++k) hm[r][k] = head->mtx[r][k];
    if (!invert3(hm, hinv)) return 0;
    pieces = gather(fp, gobj->hsd_obj, piece, 0);

    /* What the head's pieces use. A piece is in if any of its points is at least partly the head's, so the neck's shared
     * points are the same copy on both sides of it. */
    for (i = 0; i < pieces; ++i) {
        HSD_PObj* p = piece[i].pobj;
        FmAttr at;
        FmWalk w;
        FmArray* a;
        const u8* v;
        Mtx m[FM_SLOTS];
        float share[FM_SLOTS];
        const int slots = piece_slots(piece[i].jobj, p, head, m, share);
        int top = -1, any = 0;
        used[i] = 0;
        if (slots == 0 || !read_layout(p->verts, &at)) continue;
        for (walk_start(&w, p, at.size); (v = walk_next(&w)) != NULL;) {
            const int slot = at.pnmtx >= 0 ? v[at.pnmtx] / 3 : 0, ix = index_at(v, at.pos, at.pos_size);
            if (slot >= slots) { any = 0; break; }
            if (share[slot] > 0.0f) any = 1;
            if (ix > top) top = ix;
        }
        if (!any || top < 0 || (a = array_for(pos, &n_pos, find_attr(p->verts, GX_VA_POS))) == NULL) continue;
        if (top + 1 > a->count) a->count = top + 1;
        used[i] = 1;
        for (k = 0; k < n_desc; ++k) if (desc[k].from == p->verts) break;
        if (k == n_desc) {
            if (n_desc == FM_DESCS) { used[i] = 0; continue; }
            desc[n_desc].from = p->verts; desc[n_desc].copy = NULL;
            ++n_desc;
        }
    }
    for (i = 0; i < n_pos; ++i) { total += pos[i].count; need += (u32) pos[i].count * 14u + 64u; }
    for (i = 0; i < n_desc; ++i) { HSD_VtxDescList* d = desc[i].from; for (k = 1; d->attr != GX_VA_NULL; ++d) ++k; need += (u32) k * sizeof(HSD_VtxDescList) + 32u; }
    need += (u32) total * sizeof(FmVert) + 256u;
    if (total < 12) { OSReport("face mesh: no head to bend (%d pieces)\n", pieces); return 0; }
    if (total > 16000 || OSCheckHeap(HSD_GetHeap()) < (s32) (need + 0x40000)) {
        OSReport("face mesh: left as it is (%d points, %u bytes)\n", total, (unsigned) need);
        return 0;
    }
    mem = HSD_MemAlloc((ssize_t) need);
    if (mem == NULL) return 0;
    memset(mem, 0, need);
    mem = (u8*) (((uintptr_t) mem + 31u) & ~(uintptr_t) 31u);
#define FM_TAKE(T, n) ((T*) (mem += 0, ({ u8* at_ = mem; mem += (((n) * sizeof(T)) + 31u) & ~31u; at_; })))
    fm.vert = FM_TAKE(FmVert, total);
    for (i = 0; i < n_pos; ++i) {
        pos[i].copy = FM_TAKE(u8, pos[i].count * 12);
        for (k = 0; k < pos[i].count; ++k)
            for (r = 0; r < 3; ++r)
                put_f32((f32*) (pos[i].copy + k * 12 + r * 4), r < pos[i].comps ? component(pos[i].from + k * pos[i].stride + r * component_size(pos[i].type), pos[i].type, pos[i].frac) : 0.0f);
        pos[i].seen = FM_TAKE(u16, pos[i].count);
    }
    for (i = 0; i < n_desc; ++i) {
        HSD_VtxDescList* d = desc[i].from;
        for (k = 1; d->attr != GX_VA_NULL; ++d) ++k;
        desc[i].copy = FM_TAKE(HSD_VtxDescList, k);
        memcpy(desc[i].copy, desc[i].from, (size_t) k * sizeof(HSD_VtxDescList));
        for (d = desc[i].copy; d->attr != GX_VA_NULL; ++d) {
            FmArray* a = d->attr == GX_VA_POS ? array_for(pos, &n_pos, d) : NULL;
            if (a == NULL || a->copy == NULL) continue;
            d->comp_cnt = GX_POS_XYZ;
            d->comp_type = GX_F32;
            d->frac = 0;
            d->stride = 12;
            d->vertex.raw = (u32) (uintptr_t) a->copy;
        }
    }

    /* Each point of the head once: where it rests, and how to move it. */
    for (i = 0; i < pieces; ++i) {
        HSD_PObj* p = piece[i].pobj;
        FmAttr at;
        FmWalk w;
        FmArray* a;
        const u8* v;
        Mtx m[FM_SLOTS];
        float share[FM_SLOTS], inv[FM_SLOTS][3][3];
        int slots, ok[FM_SLOTS];
        if (!used[i]) continue;
        slots = piece_slots(piece[i].jobj, p, head, m, share);
        read_layout(p->verts, &at);
        a = array_for(pos, &n_pos, find_attr(p->verts, GX_VA_POS));
        for (k = 0; k < slots; ++k) {
            float lin[3][3];
            int c;
            for (r = 0; r < 3; ++r) for (c = 0; c < 3; ++c) lin[r][c] = m[k][r][c];
            ok[k] = share[k] > 0.0f && invert3(lin, inv[k]);
        }
        for (walk_start(&w, p, at.size); (v = walk_next(&w)) != NULL;) {
            const int slot = at.pnmtx >= 0 ? v[at.pnmtx] / 3 : 0, ix = index_at(v, at.pos, at.pos_size);
            float raw[3], world[3], local[3], h[3];
            int c, q;
            if (slot >= slots || !ok[slot] || ix >= a->count) continue;
            for (c = 0; c < 3; ++c) raw[c] = component((const u8*) a->copy + ix * 12 + c * 4, GX_F32, 0);
            for (r = 0; r < 3; ++r) world[r] = m[slot][r][0] * raw[0] + m[slot][r][1] * raw[1] + m[slot][r][2] * raw[2] + m[slot][r][3] - head->mtx[r][3];
            for (r = 0; r < 3; ++r) local[r] = hinv[r][0] * world[0] + hinv[r][1] * world[1] + hinv[r][2] * world[2];
            for (q = 0; q < 3; ++q) h[q] = axis[q][0] * local[0] + axis[q][1] * local[1] + axis[q][2] * local[2];
            if (a->seen[ix] == 0 && fm.verts < total) {
                FmVert* o = &fm.vert[fm.verts++];
                a->seen[ix] = 1;
                memcpy(o->h, h, sizeof h);
                o->weight = share[slot] > 1.0f ? 1.0f : share[slot];
                memcpy(o->base, raw, sizeof raw);
                o->out = (f32*) (a->copy + ix * 12);
                for (q = 0; q < 3; ++q) {   /* one unit along the face's axis: out of the head's space, into this matrix's */
                    float d[3];
                    for (r = 0; r < 3; ++r) d[r] = hm[r][0] * axis[q][0] + hm[r][1] * axis[q][1] + hm[r][2] * axis[q][2];
                    for (r = 0; r < 3; ++r) o->to[q][r] = inv[slot][r][0] * d[0] + inv[slot][r][1] * d[1] + inv[slot][r][2] * d[2];
                }
            }
            if (piece[i].eye >= 0 && piece[i].eye < 2) {
                ++eye_points;
                for (c = 0; c < 3; ++c) eye_sum[c] += h[c];
                eye_abs += fabsf(h[0]);
                if (h[1] < eye_low) eye_low = h[1];
                if (h[1] > eye_high) eye_high = h[1];
            }
        }
    }
    landmarks(eye_points, eye_sum, eye_abs, eye_low, eye_high);
    for (i = 0; i < pieces; ++i) {
        if (!used[i]) continue;
        for (k = 0; k < n_desc; ++k)
            if (desc[k].from == piece[i].pobj->verts) { piece[i].pobj->verts = desc[k].copy; break; }
    }
    HSD_ClearVtxDesc();
    OSReport("face mesh: %d points (%d of the eyes'), eyes %.2f up %.2f out, nose %.2f %.2f, mouth %.2f, size %.2f, %u bytes\n",
             fm.verts, eye_points, fm.eye_u, fm.eye_r, fm.nose_u, fm.nose_f, fm.mouth_u, fm.size, (unsigned) need);
    return 1;
}

/* This frame's face: brows, cheeks, the corners of the mouth, and the eyes' own height. The jaw, the lips, the lids and the
 * pictures of the eyes are the model's own (mu_face_rig.c); this only adds what Melee's faces have no bone for. All 0 to 1. */
void mu_face_mesh_frame(const MuFaceLook* look)
{
    const float s = fm.size, er = fm.eye_r, eh = fm.eye_h;
    const float smile = look->smile - look->sad * 0.75f - look->angry * 0.35f;
    const float tall = look->wide * 0.16f - look->angry * 0.16f - look->smile * 0.08f;
    const float lift = look->wide * 0.13f + look->smile * 0.03f;
    int i, k, q;
    if (fm.verts == 0) return;
    for (i = 0; i < fm.verts; ++i) {
        const FmVert* v = &fm.vert[i];
        const float r = v->h[0], u = v->h[1], f = v->h[2];
        const float front = FM_SMOOTH((f - (fm.eye_f - 1.5f * s)) / (1.5f * s)) * v->weight;   /* the back of the head stays */
        float d[3] = { 0, 0, 0 };
        if (front > 0.001f) {
            const float mu = u - fm.mouth_u, away = fabsf(r) / er;
            const float wide = fade(r * r / (4.4f * er * er) + mu * mu / (0.16f * s * s)) * front;
            const float corner = away > 1.2f ? 1.0f : away * away / 1.44f;
            const float bu = u - (fm.eye_u + eh * 1.7f), brow = fade(bu * bu / (0.07f * s * s + 0.7f * eh * eh)) * front * look->brow;
            const float inner = away < 1.4f ? 1.4f - away : 0.0f, outer = away > 0.8f ? (away < 2.0f ? away - 0.8f : 1.2f) : 0.0f;
            const float er2 = fabsf(r) - er, eu = u - fm.eye_u;
            const float eye = fade((er2 * er2 + eu * eu) / (1.9f * eh * eh + 0.25f * er * er)) * front;
            /* the corners of the mouth: up and out, or down; the cheeks go up with a smile */
            d[1] += smile * s * look->mouth * 0.17f * corner * wide;
            d[0] += fabsf(smile) * look->mouth * r * 0.10f * wide;
            d[1] += look->smile * look->mouth * s * 0.05f * fade((er2 * er2) / (er * er) + (eu + eh * 1.6f) * (eu + eh * 1.6f) / (0.12f * s * s)) * front;
            /* the brows: raised, pulled together and down, or up in the middle */
            d[1] += (lift - look->angry * 0.15f * inner + look->sad * (0.09f * inner - 0.07f * outer)) * s * brow;
            d[0] -= look->angry * 0.05f * r * brow;
            d[1] += eu * tall * eye;
            /* eyes that are a spot on the skin (Kirby, Ness, the Ice Climbers, Pikachu, Pichu) slide to where they look */
            d[0] += look->x * look->slide * eh * 0.42f * eye; d[1] += look->y * look->slide * eh * 0.26f * eye;
        }
        for (k = 0; k < 3; ++k) {
            float p = v->base[k];
            for (q = 0; q < 3; ++q) p += d[q] * v->to[q][k];
            put_f32(v->out + k, p);
        }
    }
}
