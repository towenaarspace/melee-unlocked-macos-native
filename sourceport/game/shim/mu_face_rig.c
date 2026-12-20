/* Your own face on the versus screen (owner 12-20: "you can move the character's face around", "open the mouth and make the
 * eyes move and be expressive").
 *
 * Melee's fighters have real faces: a jaw bone with the inside of the mouth modelled behind it, an upper lip, lids on Fox,
 * Falco, Yoshi and Ganondorf, a ring of bones around Kirby's and Jigglypuff's mouths, and the artists' own pictures of each
 * eye looking left and right, half shut and shut. This turns those bones and picks those pictures. The brows, the cheeks and
 * the corners of the mouth have no bones: mu_face_mesh.c moves their skin, a little.
 *
 *   stick    look around: the eyes first, then the head
 *   A, L, R  open the mouth (L and R as far as they are pressed)
 *   B        shut the eyes          X  wink
 *   C-stick  right: smile   up: surprised   left: angry   down: sad
 *
 * Picture only, on this machine: the fighters here are the intro's own models, gone before the match loads.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <Runtime/platform.h>
#include <math.h>
#include <string.h>
#include <melee/ft/ftanim.h>
#include <melee/ft/ftparts.h>
#include <melee/ft/types.h>
#include <sysdolphin/baselib/controller.h>
#include <sysdolphin/baselib/gobj.h>
#include <sysdolphin/baselib/gobjproc.h>
#include <sysdolphin/baselib/jobj.h>
#include <sysdolphin/baselib/mtx.h>
#include <mu_native.h>
#include "mu_face_mesh.h"

extern const char* mu_test_getenv(const char* name);
extern int mu_slippi_splash_active(void);

enum { CH_OPEN, CH_SHUT_R, CH_SHUT_L, CH_LOOK_X, CH_LOOK_Y, CH_WIDE, CH_ANGRY, CH_SAD, CH_COUNT };
/* One bone's turn for one channel at 1, in degrees. Over the face's own axes (right, up, forward: x+ lowers the front, y+
 * turns it to the face's right, z+ lifts its right side) or, with `own`, over the bone's own (lids lie at a slant). */
typedef struct FaceTurn { u8 kind, bone, channel, own; s8 x, y, z; } FaceTurn;
#define JAW(kind, jaw, deg) { kind, jaw, CH_OPEN, 0, deg, 0, 0 }
/* A ring of bones from the middle of the top lip (a) round one side to the bottom lip, with the other side's five numbers on. */
#define RING(kind, a, b) \
    { kind, a, CH_OPEN, 0, -4, 3, 0 }, { kind, a + 1, CH_OPEN, 0, -3, 8, 0 }, { kind, a + 2, CH_OPEN, 0, 5, 10, 0 }, \
    { kind, a + 3, CH_OPEN, 0, 14, 8, 0 }, { kind, a + 4, CH_OPEN, 0, 18, 3, 0 }, \
    { kind, b, CH_OPEN, 0, -4, -3, 0 }, { kind, b + 1, CH_OPEN, 0, -3, -8, 0 }, { kind, b + 2, CH_OPEN, 0, 5, -10, 0 }, \
    { kind, b + 3, CH_OPEN, 0, 14, -8, 0 }, { kind, b + 4, CH_OPEN, 0, 18, -3, 0 }
#define PLUMBER(kind) \
    JAW(kind, 26, 24), { kind, 25, CH_OPEN, 0, -5, 0, 0 }, { kind, 28, CH_OPEN, 0, -5, 0, 0 }, { kind, 27, CH_OPEN, 0, -4, 0, 0 }, \
    { kind, 25, CH_SAD, 0, 4, 0, -5 }, { kind, 28, CH_SAD, 0, 4, 0, 5 }
static const FaceTurn turns[] = {
    PLUMBER(Ft_Kind_Mario), PLUMBER(Ft_Kind_Luigi), PLUMBER(Ft_Kind_DrMario),
    JAW(Ft_Kind_Fox, 51, 24),
    { Ft_Kind_Fox, 43, CH_SHUT_R, 1, 38, 0, 0 }, { Ft_Kind_Fox, 44, CH_SHUT_R, 1, -26, 0, 0 },
    { Ft_Kind_Fox, 47, CH_SHUT_L, 1, -38, 0, 0 }, { Ft_Kind_Fox, 48, CH_SHUT_L, 1, 26, 0, 0 },
    { Ft_Kind_Fox, 43, CH_WIDE, 1, -4, 0, 0 }, { Ft_Kind_Fox, 47, CH_WIDE, 1, 4, 0, 0 },
    { Ft_Kind_Fox, 43, CH_ANGRY, 1, 6, 0, 16 }, { Ft_Kind_Fox, 47, CH_ANGRY, 1, -6, 0, 16 },
    { Ft_Kind_Fox, 43, CH_SAD, 1, 10, 0, -22 }, { Ft_Kind_Fox, 47, CH_SAD, 1, -10, 0, -22 },
    { Ft_Kind_Fox, 50, CH_SAD, 0, 8, 0, -16 }, { Ft_Kind_Fox, 52, CH_SAD, 0, 8, 0, 16 },
    { Ft_Kind_Fox, 50, CH_ANGRY, 0, -14, 0, -6 }, { Ft_Kind_Fox, 52, CH_ANGRY, 0, -14, 0, 6 },
    JAW(Ft_Kind_Falco, 46, 27),
    { Ft_Kind_Falco, 41, CH_SHUT_R, 1, -45, 0, 0 }, { Ft_Kind_Falco, 44, CH_SHUT_L, 1, 45, 0, 0 },
    { Ft_Kind_Falco, 41, CH_WIDE, 1, 12, 0, 0 }, { Ft_Kind_Falco, 44, CH_WIDE, 1, -12, 0, 0 },
    { Ft_Kind_Falco, 41, CH_SAD, 1, -18, 0, 20 }, { Ft_Kind_Falco, 44, CH_SAD, 1, 18, 0, 20 },
    JAW(Ft_Kind_Captain, 41, 17), { Ft_Kind_Captain, 40, CH_OPEN, 0, -7, 0, 0 },
    JAW(Ft_Kind_Donkey, 46, 21), { Ft_Kind_Donkey, 45, CH_OPEN, 0, -6, 0, 0 },
    RING(Ft_Kind_Kirby, 11, 16), { Ft_Kind_Kirby, 21, CH_OPEN, 0, 18, 0, 0 },
    JAW(Ft_Kind_Koopa, 54, 18),
    JAW(Ft_Kind_Link, 47, 18), { Ft_Kind_Link, 48, CH_OPEN, 0, -5, 0, 0 },
    JAW(Ft_Kind_CLink, 49, 20), { Ft_Kind_CLink, 50, CH_OPEN, 0, -5, 0, 0 },
    JAW(Ft_Kind_Ness, 27, 20), { Ft_Kind_Ness, 28, CH_OPEN, 0, -4, 0, 0 },
    JAW(Ft_Kind_Peach, 94, 17), { Ft_Kind_Peach, 93, CH_OPEN, 0, -4, 0, 0 },
    JAW(Ft_Kind_Popo, 20, 22), JAW(Ft_Kind_Nana, 20, 22),
    JAW(Ft_Kind_Pikachu, 19, 28),
    { Ft_Kind_Pikachu, 17, CH_SAD, 0, 0, 0, -20 }, { Ft_Kind_Pikachu, 20, CH_SAD, 0, 0, 0, 20 },
    { Ft_Kind_Pikachu, 17, CH_WIDE, 0, 0, 0, 14 }, { Ft_Kind_Pikachu, 20, CH_WIDE, 0, 0, 0, -14 },
    { Ft_Kind_Pikachu, 17, CH_ANGRY, 0, -24, 0, 0 }, { Ft_Kind_Pikachu, 20, CH_ANGRY, 0, -24, 0, 0 },
    JAW(Ft_Kind_Pichu, 20, 24),
    { Ft_Kind_Pichu, 18, CH_SAD, 0, 0, 0, -20 }, { Ft_Kind_Pichu, 21, CH_SAD, 0, 0, 0, 20 },
    { Ft_Kind_Pichu, 18, CH_WIDE, 0, 0, 0, 12 }, { Ft_Kind_Pichu, 21, CH_WIDE, 0, 0, 0, -12 },
    { Ft_Kind_Pichu, 18, CH_ANGRY, 0, -24, 0, 0 }, { Ft_Kind_Pichu, 21, CH_ANGRY, 0, -24, 0, 0 },
    JAW(Ft_Kind_Yoshi, 40, 26), { Ft_Kind_Yoshi, 42, CH_OPEN, 0, -9, 0, 0 },
    { Ft_Kind_Yoshi, 45, CH_SHUT_R, 0, 42, 0, 0 }, { Ft_Kind_Yoshi, 48, CH_SHUT_R, 0, -24, 0, 0 },
    { Ft_Kind_Yoshi, 50, CH_SHUT_L, 0, 42, 0, 0 }, { Ft_Kind_Yoshi, 53, CH_SHUT_L, 0, -24, 0, 0 },
    { Ft_Kind_Yoshi, 45, CH_WIDE, 0, -10, 0, 0 }, { Ft_Kind_Yoshi, 50, CH_WIDE, 0, -10, 0, 0 },
    { Ft_Kind_Yoshi, 45, CH_ANGRY, 0, 16, 0, 10 }, { Ft_Kind_Yoshi, 50, CH_ANGRY, 0, 16, 0, -10 },
    { Ft_Kind_Yoshi, 45, CH_SAD, 0, 16, 0, -10 }, { Ft_Kind_Yoshi, 50, CH_SAD, 0, 16, 0, 10 },
    RING(Ft_Kind_Purin, 14, 19), { Ft_Kind_Purin, 24, CH_OPEN, 0, 16, 0, 0 }, { Ft_Kind_Purin, 25, CH_OPEN, 0, -4, 0, 0 },
    JAW(Ft_Kind_Mewtwo, 46, 26),
    JAW(Ft_Kind_Mars, 64, 16), { Ft_Kind_Mars, 63, CH_OPEN, 0, -4, 0, 0 },
    JAW(Ft_Kind_Emblem, 66, 18), { Ft_Kind_Emblem, 65, CH_OPEN, 0, -4, 0, 0 },
    JAW(Ft_Kind_Zelda, 95, 17), { Ft_Kind_Zelda, 94, CH_OPEN, 0, -4, 0, 0 },
    JAW(Ft_Kind_Ganon, 59, 19),
    { Ft_Kind_Ganon, 56, CH_SHUT_R, 0, 34, 0, 0 }, { Ft_Kind_Ganon, 57, CH_SHUT_R, 0, -12, 0, 0 },
    { Ft_Kind_Ganon, 61, CH_SHUT_L, 0, 34, 0, 0 }, { Ft_Kind_Ganon, 62, CH_SHUT_L, 0, -12, 0, 0 },
    { Ft_Kind_Ganon, 56, CH_WIDE, 0, -9, 0, 0 }, { Ft_Kind_Ganon, 61, CH_WIDE, 0, -9, 0, 0 },
    { Ft_Kind_Ganon, 56, CH_SAD, 0, 14, 0, 0 }, { Ft_Kind_Ganon, 61, CH_SAD, 0, 14, 0, 0 },
    { Ft_Kind_Ganon, 55, CH_LOOK_X, 0, 0, 22, 0 }, { Ft_Kind_Ganon, 60, CH_LOOK_X, 0, 0, 22, 0 },
    { Ft_Kind_Ganon, 55, CH_LOOK_Y, 0, -14, 0, 0 }, { Ft_Kind_Ganon, 60, CH_LOOK_Y, 0, -14, 0, 0 },
};

/* The numbers of the pictures an eye has, by what it shows (-1: none of its own). 4 and 5 look left and right on every
 * fighter that has them. `brow` 0: a cap or a mirror sits on the brows, so their skin stays. */
typedef struct FaceEyes { u8 kind; s8 left, right, half, shut, wink, wide, angry, happy; float mouth, slide, brow; } FaceEyes;
#define HUMAN(kind, mouth) { kind, 4, 5, 1, 2, 3, -1, -1, -1, mouth, 0.0f, 1.0f }
#define CAPPED(kind) { kind, 4, 5, 1, 2, 3, -1, -1, -1, 0.7f, 0.0f, 0.0f }
static const FaceEyes eyes_of[] = {
    CAPPED(Ft_Kind_Mario), CAPPED(Ft_Kind_Luigi), CAPPED(Ft_Kind_DrMario),
    HUMAN(Ft_Kind_Donkey, 0.5f), HUMAN(Ft_Kind_Koopa, 0.35f), HUMAN(Ft_Kind_Link, 1.0f), HUMAN(Ft_Kind_CLink, 1.0f),
    HUMAN(Ft_Kind_Mars, 1.0f), HUMAN(Ft_Kind_Emblem, 1.0f), HUMAN(Ft_Kind_Peach, 1.0f), HUMAN(Ft_Kind_Zelda, 1.0f),
    HUMAN(Ft_Kind_Seak, 0.0f),
    { Ft_Kind_Purin, 4, 5, 1, 2, -1, 3, -1, -1, 0.8f, 0.0f, 1.0f },
    { Ft_Kind_Fox, 4, 5, -1, -1, -1, -1, -1, -1, 0.5f, 0.0f, 1.0f },
    { Ft_Kind_Falco, 4, 5, -1, -1, -1, -1, -1, -1, 0.0f, 0.0f, 1.0f },
    { Ft_Kind_Yoshi, 4, 5, -1, -1, -1, -1, -1, -1, 0.3f, 0.0f, 1.0f },
    { Ft_Kind_Mewtwo, 4, 5, 1, 2, -1, -1, 1, -1, 0.4f, 0.0f, 1.0f },
    { Ft_Kind_Kirby, -1, -1, 1, 2, -1, -1, -1, -1, 0.8f, 1.0f, 1.0f },
    { Ft_Kind_Ness, -1, -1, -1, 2, 3, -1, -1, -1, 1.0f, 1.0f, 1.0f },
    { Ft_Kind_Popo, -1, -1, 1, 2, 3, -1, -1, -1, 1.0f, 1.0f, 1.0f }, { Ft_Kind_Nana, -1, -1, 1, 2, 3, -1, -1, -1, 1.0f, 1.0f, 1.0f },
    { Ft_Kind_Pikachu, -1, -1, 1, 2, 3, -1, 6, 7, 1.0f, 1.0f, 1.0f },
    { Ft_Kind_Pichu, -1, -1, 1, 2, -1, 3, -1, -1, 1.0f, 1.0f, 1.0f },
    { Ft_Kind_Captain, -1, -1, -1, -1, -1, -1, -1, -1, 1.0f, 0.0f, 1.0f }, { Ft_Kind_Ganon, -1, -1, -1, -1, -1, -1, -1, -1, 1.0f, 0.0f, 1.0f },
};

typedef struct FaceBone {
    HSD_JObj* jobj;
    Quaternion base, wrote;   /* the intro motion's own rotation, and what this left on the joint last frame */
    int held, index;
} FaceBone;
#define FACE_BONES 24
static struct {
    HSD_GObj* gobj;
    HSD_JObj* head;
    FaceBone neck, skull, part[FACE_BONES];
    float neck_share;
    int parts, kind, mesh, age, shown, blink, rest;
    const FaceEyes* eyes;
    float axis[3][3];         /* the face's right, up and forward in the head joint's own space */
    float turn[2], turn_v[2]; /* the head, after the eyes */
    MuFaceLook look;
    Vec3 scale, scale_wrote;
    float stretch[2];
    u32 seed;
} mf;

/* ---- turning a joint about a direction in the world ---- */
static void axis_in(HSD_JObj* parent, const float world[3], Vec3* out)
{
    float c[3];
    int i, r;
    for (i = 0; i < 3; i++) {
        float len = 0.0f, dot = 0.0f;
        for (r = 0; r < 3; r++) { len += parent->mtx[r][i] * parent->mtx[r][i]; dot += parent->mtx[r][i] * world[r]; }
        c[i] = len > 1e-12f ? dot / sqrtf(len) : 0.0f;
    }
    out->x = c[0]; out->y = c[1]; out->z = c[2];
}
static void spin(Quaternion* q, const Vec3* axis, float angle)   /* q = turn(axis, angle) * q */
{
    const float s = sinf(angle * 0.5f), w = cosf(angle * 0.5f), x = axis->x * s, y = axis->y * s, z = axis->z * s;
    const Quaternion a = *q;
    q->x = w * a.x + x * a.w + y * a.z - z * a.y;
    q->y = w * a.y - x * a.z + y * a.w + z * a.x;
    q->z = w * a.z + x * a.y - y * a.x + z * a.w;
    q->w = w * a.w - x * a.x - y * a.y - z * a.z;
}
static void spin_own(Quaternion* q, int axis, float angle)   /* q = q * turn(its own axis, angle) */
{
    const float s = sinf(angle * 0.5f), w = cosf(angle * 0.5f);
    const float x = axis == 0 ? s : 0.0f, y = axis == 1 ? s : 0.0f, z = axis == 2 ? s : 0.0f;
    const Quaternion a = *q;
    q->x = a.w * x + a.x * w + a.y * z - a.z * y;
    q->y = a.w * y - a.x * z + a.y * w + a.z * x;
    q->z = a.w * z + a.x * y - a.y * x + a.z * w;
    q->w = a.w * w - a.x * x - a.y * y - a.z * z;
}
static void from_euler(const Quaternion* r, Quaternion* q)
{
    static const Vec3 ax = { 1, 0, 0 }, ay = { 0, 1, 0 }, az = { 0, 0, 1 };
    q->x = q->y = q->z = 0.0f; q->w = 1.0f;
    spin(q, &ax, r->x);
    spin(q, &ay, r->y);
    spin(q, &az, r->z);
}
/* The pose the motion gave this joint. It writes a joint only while it plays: what is still ours from last frame is not it. */
static int bone_begin(FaceBone* b, Quaternion* q)
{
    HSD_JObj* j = b->jobj;
    const int quat = j != NULL && (j->flags & JOBJ_USE_QUATERNION) != 0;
    if (j == NULL || j->parent == NULL) return 0;
    if (!b->held || memcmp(&j->rotate, &b->wrote, quat ? sizeof b->wrote : sizeof(Vec3)) != 0) b->base = j->rotate;
    if (quat) *q = b->base; else from_euler(&b->base, q);
    HSD_JObjSetupMatrix(j->parent);
    return 1;
}
static void bone_end(FaceBone* b, const Quaternion* q)
{
    HSD_JObj* j = b->jobj;
    if (j->flags & JOBJ_USE_QUATERNION) {
        j->rotate = *q;
    } else {   /* back to the joint's own X, Y, Z angles */
        const float s = 2.0f * (q->w * q->y - q->z * q->x);
        j->rotate.x = atan2f(2.0f * (q->w * q->x + q->y * q->z), 1.0f - 2.0f * (q->x * q->x + q->y * q->y));
        j->rotate.y = asinf(s > 1.0f ? 1.0f : s < -1.0f ? -1.0f : s);
        j->rotate.z = atan2f(2.0f * (q->w * q->z + q->x * q->y), 1.0f - 2.0f * (q->y * q->y + q->z * q->z));
    }
    b->wrote = j->rotate;
    b->held = 1;
    HSD_JObjSetMtxDirty(j);
}
static void turn_head(FaceBone* b, float share)   /* about the screen's own axes: up is up however the fighter stands */
{
    static const float across[3] = { 1, 0, 0 }, upright[3] = { 0, 1, 0 };
    Quaternion q;
    Vec3 axis;
    if (!bone_begin(b, &q)) return;
    axis_in(b->jobj->parent, across, &axis);
    spin(&q, &axis, -mf.turn[1] * share);
    axis_in(b->jobj->parent, upright, &axis);
    spin(&q, &axis, mf.turn[0] * share);
    bone_end(b, &q);
}

/* ---- the face's own bones ---- */
/* The n-th joint of the model, down before across. (The fighter's own part list leaves numbers out: two of Kirby's.) */
static HSD_JObj* nth_joint(HSD_JObj* j, int* left)
{
    for (; j != NULL; j = j->next) {
        if ((*left)-- == 0) return j;
        if (!(j->flags & JOBJ_INSTANCE)) {
            HSD_JObj* found = nth_joint(j->child, left);
            if (found != NULL) return found;
        }
    }
    return NULL;
}
static void find_bones(HSD_JObj* root)
{
    int i, k;
    mf.parts = 0;
    for (i = 0; i < (int) ARRAY_SIZE(turns); i++) {
        HSD_JObj *j, *up;
        int left = turns[i].bone;
        if (turns[i].kind != mf.kind) continue;
        for (k = 0; k < mf.parts && mf.part[k].index != turns[i].bone; k++) {}
        if (k < mf.parts || mf.parts == FACE_BONES) continue;
        j = nth_joint(root, &left);
        for (up = j; up != NULL && up != mf.head; up = up->parent) {}
        if (j == NULL || j == mf.head || up == NULL) continue;   /* a costume with another skeleton: that part stays still */
        memset(&mf.part[mf.parts], 0, sizeof mf.part[0]);
        mf.part[mf.parts].jobj = j;
        mf.part[mf.parts++].index = turns[i].bone;
    }
}
static void turn_bones(const float ch[CH_COUNT])
{
    float world[3][3];
    int i, k, q, r;
    if (mf.parts == 0) return;
    HSD_JObjSetupMatrix(mf.head);
    for (q = 0; q < 3; q++) {
        float len = 0.0f;
        for (r = 0; r < 3; r++) {
            world[q][r] = mf.head->mtx[r][0] * mf.axis[q][0] + mf.head->mtx[r][1] * mf.axis[q][1] + mf.head->mtx[r][2] * mf.axis[q][2];
            len += world[q][r] * world[q][r];
        }
        len = len > 1e-12f ? 1.0f / sqrtf(len) : 0.0f;
        for (r = 0; r < 3; r++) world[q][r] *= len;
    }
    for (k = 0; k < mf.parts; k++) {   /* a parent's number is always lower: in this order its turn is done before its child's */
        FaceBone* b = &mf.part[k];
        Quaternion q0;
        if (!bone_begin(b, &q0)) continue;
        for (i = 0; i < (int) ARRAY_SIZE(turns); i++) {
            const FaceTurn* t = &turns[i];
            const float amount = t->kind == mf.kind && t->bone == b->index ? ch[t->channel] * 0.0174533f : 0.0f;
            const float by[3] = { t->x * amount, t->y * amount, t->z * amount };
            if (amount == 0.0f) continue;
            for (q = 0; q < 3; q++) {
                Vec3 axis;
                if (by[q] == 0.0f) continue;
                if (t->own) { spin_own(&q0, q, by[q]); continue; }
                axis_in(b->jobj->parent, world[q], &axis);
                spin(&q0, &axis, by[q]);
            }
        }
        bone_end(b, &q0);
    }
}

/* ---- the eyes' pictures ---- */
static int eye_picture(void)
{
    const FaceEyes* e = mf.eyes;
    const MuFaceLook* l = &mf.look;
    if (e == NULL) return 0;
    if (l->shut > 0.7f && e->shut >= 0) return e->shut;
    if (l->shut > 0.25f && e->half >= 0) return e->half;
    if (l->wink > 0.5f && e->wink >= 0) return e->wink;
    if (l->smile > 0.5f && e->happy >= 0) return e->happy;
    if (l->angry > 0.5f && e->angry >= 0) return e->angry;
    if (l->wide > 0.5f && e->wide >= 0) return e->wide;
    if (l->x < -0.35f && e->left >= 0) return e->left;
    if (l->x > 0.35f && e->right >= 0) return e->right;
    if ((l->sad > 0.5f || l->y < -0.6f) && e->half >= 0) return e->half;   /* looking down lowers the lids */
    return 0;
}
static void show_eyes(HSD_GObj* gobj)
{
    Fighter* fp = gobj->user_data;
    const int n = (int) fp->tobj_list.n_costume_tobjs;
    int picture = eye_picture(), i;
    if (mf.kind == Ft_Kind_Mewtwo && n >= 4) {   /* his lids are pieces of their own: eye, lid, eye, lid */
        const MuFaceLook* l = &mf.look;
        const int lids = l->shut > 0.7f ? 2 : l->shut > 0.25f || l->angry > 0.5f || l->sad > 0.5f ? 1 : l->wink > 0.5f ? 2 : 0;
        picture = l->x < -0.35f ? 4 : l->x > 0.35f ? 5 : 0;
        if (picture != 0 || lids != 0 || mf.shown != 0)
            for (i = 0; i < 4; i++) ftAnim_800704F0(gobj, i, (float) (i & 1 ? (i == 1 || l->wink <= 0.5f ? lids : 0) : picture));
        mf.shown = picture | lids;
        return;
    }
    if (picture != 0 || mf.shown != 0)   /* else they stay the motion's own */
        for (i = 0; i < n && i < 2; i++) ftAnim_800704F0(gobj, i, (float) picture);
    mf.shown = picture;
}

static void ease(float* at, float to, float rate) { *at += (to - *at) * rate; if (fabsf(to - *at) < 0.002f) *at = to; }

static void face_proc(HSD_GObj* gobj)
{
    MuFaceLook want;
    float stick[4] = { 0, 0, 0, 0 }, press = 0.0f, blink = 0.0f, ch[CH_COUNT];
    int i, k;
    if (gobj != mf.gobj || mf.head == NULL || !mu_slippi_splash_active()) return;
    memset(&want, 0, sizeof want);
    for (i = 0; i < 4; i++) {   /* whichever controller is pushed furthest: one person plays this screen */
        const HSD_PadStatus* p = &HSD_PadCopyStatus[i];
        const float in[4] = { p->nml_stickX, p->nml_stickY, p->nml_subStickX, p->nml_subStickY };
        if (p->err != 0) continue;
        for (k = 0; k < 4; k++) if (fabsf(in[k]) > 0.12f && fabsf(in[k]) > fabsf(stick[k])) stick[k] = in[k];
        if (p->nml_analogL > press) press = p->nml_analogL;
        if (p->nml_analogR > press) press = p->nml_analogR;
        if (p->button & HSD_PAD_A) want.open = 1.0f;
        if (p->button & HSD_PAD_B) want.shut = 1.0f;
        if (p->button & HSD_PAD_X) want.wink = 1.0f;
    }
    if (press < 0.15f) press = 0.0f;
    if (mu_test_getenv("MELEE_TEST_SPLASH_FACE") != NULL) {   /* tests only: each thing a face can do, in turn */
        static int t;
        const int at = t++ % 140;
        memset(&want, 0, sizeof want);
        memset(stick, 0, sizeof stick);
        press = 0.0f;
        if (at < 44) { stick[0] = sinf((float) at * 0.1428f); stick[1] = cosf((float) at * 0.1428f); }
        else if (at < 60) want.open = 1.0f;
        else if (at < 76) stick[2] = 1.0f;
        else if (at < 92) stick[3] = 1.0f;
        else if (at < 108) stick[2] = -1.0f;
        else if (at < 124) stick[3] = -1.0f;
        else if (at < 132) want.shut = 1.0f;
        else want.wink = 1.0f;
    }
    want.x = stick[0]; want.y = stick[1];
    if (stick[2] > 0) want.smile = stick[2]; else want.angry = -stick[2];
    if (stick[3] > 0) want.wide = stick[3]; else want.sad = -stick[3];
    if (press > want.open) want.open = press;
    {   /* a smile and a fright open the mouth a little by themselves */
        const float by_look = want.wide * 0.55f + want.smile * 0.20f + want.angry * 0.16f;
        if (by_look > want.open) want.open = by_look;
    }
    if (++mf.age == 3) {
        HSD_JObj* eyes = mu_face_mesh_head(gobj, mf.head);
        HSD_JObj* j = eyes;
        while (j != NULL && j != mf.head) j = j->parent;
        if (eyes != NULL && j == NULL && eyes->parent != NULL) {   /* not on Melee's head joint: theirs is the head */
            OSReport("online splash: this fighter's head is another joint\n");
            memset(&mf.neck, 0, sizeof mf.neck);
            memset(&mf.skull, 0, sizeof mf.skull);
            mf.skull.jobj = mf.head = eyes;
            mf.neck.jobj = eyes->parent->parent != NULL ? eyes->parent : NULL;
            mf.neck_share = mf.neck.jobj != NULL ? 0.3f : 0.0f;
            mf.scale = mf.scale_wrote = eyes->scale;
        }
        mf.mesh = mu_face_mesh_start(gobj, mf.head);
        if (mu_face_mesh_axes(mf.head, mf.axis)) find_bones(gobj->hsd_obj);
        OSReport("online splash: %d of the face's bones, %d eye pictures\n", mf.parts, (int) ((Fighter*) gobj->user_data)->tobj_list.n_costume_tobjs);
    }
    /* It blinks now and then, as people do. (Its own numbers: the game's random ones belong to the match.) */
    if (--mf.blink < 0) { mf.seed = mf.seed * 1103515245u + 12345u; mf.blink = 80 + (int) ((mf.seed >> 16) % 110u); }
    if (mf.blink < 7) blink = mf.blink == 0 || mf.blink == 6 ? 0.45f : 1.0f;
    if (want.wide > 0.3f || want.open > 0.6f) blink = 0.0f;

    ease(&mf.look.x, want.x, 0.45f); ease(&mf.look.y, want.y, 0.45f);
    ease(&mf.look.open, want.open, 0.34f); ease(&mf.look.smile, want.smile, 0.26f);
    ease(&mf.look.wide, want.wide, 0.32f); ease(&mf.look.angry, want.angry, 0.26f); ease(&mf.look.sad, want.sad, 0.22f);
    ease(&mf.look.wink, want.wink, 0.5f); ease(&mf.look.shut, want.shut, 0.5f);
    if (blink > mf.look.shut) mf.look.shut = blink;
    mf.look.mouth = mf.eyes != NULL ? mf.eyes->mouth : 0.0f;
    mf.look.brow = mf.eyes != NULL ? mf.eyes->brow : 0.0f;
    mf.look.slide = mf.eyes != NULL ? mf.eyes->slide : 0.0f;

    for (k = 0; k < 2; k++) {   /* the head follows the eyes, without swinging past */
        const float to = (k == 0 ? want.x * 0.62f : want.y * 0.40f + want.wide * 0.06f - want.sad * 0.12f);
        mf.turn_v[k] = (mf.turn_v[k] + (to - mf.turn[k]) * 0.085f) * 0.60f;
        mf.turn[k] += mf.turn_v[k];
    }
    if (mf.neck.jobj != NULL) turn_head(&mf.neck, mf.neck_share);
    turn_head(&mf.skull, 1.0f - mf.neck_share);

    ch[CH_OPEN] = mf.look.open;
    ch[CH_SHUT_L] = mf.look.shut;
    ch[CH_SHUT_R] = mf.look.shut > mf.look.wink ? mf.look.shut : mf.look.wink;
    ch[CH_LOOK_X] = mf.look.x; ch[CH_LOOK_Y] = mf.look.y;
    ch[CH_WIDE] = mf.look.wide; ch[CH_ANGRY] = mf.look.angry; ch[CH_SAD] = mf.look.sad;
    turn_bones(ch);
    if (mf.mesh) mu_face_mesh_frame(&mf.look);
    show_eyes(gobj);

    if (mf.kind == Ft_Kind_GameWatch) {   /* cut from a sheet: the whole head stretches instead */
        const float to_w = want.smile * 0.35f - want.angry * 0.20f, to_t = want.wide * 0.35f + want.open * 0.25f - want.sad * 0.20f;
        HSD_JObj* head = mf.head;
        float wide, tall, c[3];
        Vec3 up;
        static const float upright[3] = { 0, 1, 0 };
        ease(&mf.stretch[0], to_w, 0.25f); ease(&mf.stretch[1], to_t, 0.25f);
        wide = 1.0f + mf.stretch[0] - mf.stretch[1] * 0.5f; tall = 1.0f + mf.stretch[1] - mf.stretch[0] * 0.5f;
        if (memcmp(&head->scale, &mf.scale_wrote, sizeof(Vec3)) != 0) mf.scale = head->scale;
        HSD_JObjSetupMatrix(head);
        axis_in(head, upright, &up);   /* taller goes along whichever of its own axes points up the screen */
        c[0] = up.x * up.x; c[1] = up.y * up.y; c[2] = up.z * up.z;
        head->scale.x = mf.scale.x * (wide + (tall - wide) * c[0]);
        head->scale.y = mf.scale.y * (wide + (tall - wide) * c[1]);
        head->scale.z = mf.scale.z * (wide + (tall - wide) * c[2]);
        mf.scale_wrote = head->scale;
        HSD_JObjSetMtxDirty(head);
    }
}

void mu_face_rig_stop(void) { mf.gobj = NULL; }

void mu_face_rig_start(HSD_GObj* gobj, int place)
{
    static const Fighter_Part part[] = { FtPart_HeadN, FtPart_NeckN, FtPart_BustN, FtPart_WaistN, FtPart_HipN };
    Fighter* fp;
    int i;
    memset(&mf, 0, sizeof mf);
    if (gobj == NULL || (fp = gobj->user_data) == NULL) return;
    mf.kind = (int) fp->kind;
    mf.blink = 45;
    mf.seed = 0x1120u + (u32) mf.kind;
    for (i = 0; i < (int) ARRAY_SIZE(eyes_of); i++) if (eyes_of[i].kind == mf.kind) mf.eyes = &eyes_of[i];
    for (i = 0; i < 5; i++) {
        const unsigned at = (unsigned) ftParts_GetBoneIndex(fp, part[i]);
        HSD_JObj* j = at < 0x80 ? fp->parts[at].joint : NULL;
        if (j == NULL || j->parent == NULL || j == mf.skull.jobj) continue;
        if (mf.skull.jobj == NULL) {
            mf.skull.jobj = j;
            if (i != 0) break;   /* no head of its own (Kirby, Jigglypuff): the whole body looks */
        } else {
            mf.neck.jobj = j;
            mf.neck_share = 0.4f;
            break;
        }
    }
    if (mf.skull.jobj == NULL) return;
    mf.gobj = gobj;
    mf.head = mf.skull.jobj;
    mf.scale = mf.scale_wrote = mf.head->scale;
    HSD_GObj_SetupProc(gobj, face_proc, 0x17);   /* after the motion and the intro's own placing (0x16) */
    OSReport("online splash: the sticks move this player's face (place %d, kind %d, neck %d)\n", place, mf.kind, mf.neck.jobj != NULL);
}
