/* The versus screen's face (mu_face_rig.c drives it, mu_face_mesh.c moves the skin the model has no bone for). */
#ifndef MU_FACE_MESH_H
#define MU_FACE_MESH_H
#include <sysdolphin/baselib/forward.h>
/* What a face does, each 0 to 1 (x, y: -1 to 1). `mouth`: how much of a smile this face's skin can show; `slide`: 1 when its
 * eyes are spots on the skin; `brow` 0: its brows' skin stays. */
typedef struct MuFaceLook {
    float x, y, open, shut, wink, smile, wide, angry, sad;
    float mouth, slide, brow;
} MuFaceLook;
/* The fighter's real head, where Melee's own head part (`head`) is not it: the joint its eyes are on, or its highest part. */
HSD_JObj* mu_face_mesh_head(HSD_GObj* gobj, HSD_JObj* head);
int mu_face_mesh_start(HSD_GObj* gobj, HSD_JObj* head);   /* 1: the head's mesh was found and copied */
int mu_face_mesh_axes(HSD_JObj* head, float axis[3][3]);  /* the face's right, up and forward in the head joint's own space */
void mu_face_mesh_frame(const MuFaceLook* look);
/* This player's fighter on the versus screen (its model is in). `place`: which of the screen's fighters, for the log. */
void mu_face_rig_start(HSD_GObj* gobj, int place);
void mu_face_rig_stop(void);
#endif
