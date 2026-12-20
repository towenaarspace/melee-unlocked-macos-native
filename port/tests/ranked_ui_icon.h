// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Capture the texture animation requested from the rank icon model.
#define DISC_PTR(T) T*
#define DP(pointer) (pointer)
#define DISC_STRUCT
using f32 = float;
struct HSD_JObj {
    struct { float x, y; } translate, scale;
    int frame;
};
static HSD_JObj icon{};
struct DynamicModelDesc { HSD_JObj* joint; };
enum { JOBJ_TYPE, TOBJ_MASK, JOBJ_MASK, HSD_AObjReqAnim, HSD_AObjStopAnim,
       AOBJ_ARG_AF, AOBJ_ARG_AOV, HSD_GObj_JObjKind, HSD_GObj_JObjCallback };
static HSD_JObj* HSD_JObjLoadJoint(HSD_JObj* joint) { return joint; }
static void HSD_JObjSetMtxDirtySub(HSD_JObj*) {}
static void HSD_JObjReqAnimAll(HSD_JObj*, float) {}
static void HSD_JObjAnimAll(HSD_JObj*) {}
static void HSD_ForeachAnim(HSD_JObj* joint, int, int mask, int op, int, float frame) {
    if (mask==TOBJ_MASK && op==HSD_AObjReqAnim) joint->frame=int(frame);
}
static void HSD_ForeachAnim(HSD_JObj*, int, int, int, int, void*, void*) {}
static void gm_8016895C(HSD_JObj*, DynamicModelDesc*, int) {}
static void HSD_GObjObject_80390A70(HSD_GObj* g, int, HSD_JObj* j) { g->hsd_obj=j; }
static void GObj_SetupGXLink(HSD_GObj*, int, int, int) {}
static int mu_slippi_yougame_pick() { return 0; }
static void* mu_slippi_css_slpcss();
static void lbAudioAx_800237A8(int, int, int) {}
static void mu_rui_note_rank_reveal(int,int,int,int,int,int,int,int,int,int,float,float,
                                    const char*,const char*,const char*) {}
const char* mu_test_getenv(const char*) { return nullptr; }
