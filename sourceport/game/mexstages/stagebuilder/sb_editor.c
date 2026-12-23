#include "sb_editor.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#ifdef MU_NATIVE
#include <printf.h>
static int sb_native_snprintf(char* s, size_t n, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(s, n, fmt, ap);
    va_end(ap);
    return r;
}
#define snprintf sb_native_snprintf

/* The decomp brings its own stdio (MSL), so reach the host C runtime's file functions by symbol name, the way
 * sourceport/game/shim/mu_replay.c does. Paths are relative to the game folder (the working directory). */
void* sb_crt_fopen(const char* path, const char* mode) __asm__("fopen");
size_t sb_crt_fwrite(const void* buf, size_t size, size_t n, void* f) __asm__("fwrite");
size_t sb_crt_fread(void* buf, size_t size, size_t n, void* f) __asm__("fread");
int sb_crt_fclose(void* f) __asm__("fclose");
int sb_crt_remove(const char* path) __asm__("remove");
int sb_crt_rename(const char* from, const char* to) __asm__("rename");
void* sb_crt_malloc(size_t n) __asm__("malloc");
#ifdef _WIN32
int sb_crt_mkdir(const char* path) __asm__("_mkdir");
#define SB_MKDIR(p) sb_crt_mkdir(p)
#else
int sb_crt_mkdir(const char* path, unsigned int mode) __asm__("mkdir");
#define SB_MKDIR(p) sb_crt_mkdir((p), 0755u)
#endif
static int sb_crt_fprintf(void* f, const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n < 0) return n;
    if ((size_t)n >= sizeof(buf)) n = (int)sizeof(buf) - 1;
    return (int)sb_crt_fwrite(buf, 1, (size_t)n, f);
}
/* MSL's <string.h> has no strstr. */
static const char* sb_strstr(const char* hay, const char* needle) {
    size_t n = strlen(needle);
    if (n == 0) return hay;
    for (; *hay; hay++) if (*hay == *needle && strncmp(hay, needle, n) == 0) return hay;
    return NULL;
}
#define strstr sb_strstr
#define SB_FILE void
#define sb_fopen sb_crt_fopen
#define sb_fread sb_crt_fread
#define sb_fwrite sb_crt_fwrite
#define sb_fclose sb_crt_fclose
#define sb_remove sb_crt_remove
#define sb_rename sb_crt_rename
#define fprintf sb_crt_fprintf
#else
#define SB_FILE FILE
#define sb_fopen fopen
#define sb_fread fread
#define sb_fwrite fwrite
#define sb_fclose fclose
#define sb_remove remove
#define sb_rename rename
#include <stdlib.h>
#define sb_crt_malloc malloc
#ifdef _WIN32
#include <direct.h>
#define SB_MKDIR(p) _mkdir(p)
#else
#include <sys/stat.h>
#define SB_MKDIR(p) mkdir((p), 0755)
#endif
#endif

/* Create each missing folder on the way to path (errors are left to the fopen that follows). */
static void sb_make_parent_dirs(const char* path) {
    char dir[512];
    size_t n = strlen(path);
    if (n >= sizeof(dir)) return;
    for (size_t i = 1; i < n; i++) {
        if (path[i] == '/' || path[i] == '\\') {
            memcpy(dir, path, i);
            dir[i] = '\0';
            (void)SB_MKDIR(dir);
        }
    }
}

/* strtod-free float parsing (the decomp's libc has no sscanf): [ws] [+-] digits [. digits] [e[+-]digits] */
static const char* sb_parse_float(const char* p, float* out) {
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    double sign = 1.0, v = 0.0;
    if (*p == '-' || *p == '+') { if (*p == '-') sign = -1.0; p++; }
    bool digits = false;
    while (*p >= '0' && *p <= '9') { v = v * 10.0 + (double)(*p - '0'); p++; digits = true; }
    if (*p == '.') {
        double scale = 0.1;
        p++;
        while (*p >= '0' && *p <= '9') { v += (double)(*p - '0') * scale; scale *= 0.1; p++; digits = true; }
    }
    if (!digits) return NULL;
    if (*p == 'e' || *p == 'E') {
        const char* e = p + 1;
        int esign = 1, ev = 0;
        if (*e == '-' || *e == '+') { if (*e == '-') esign = -1; e++; }
        if (*e >= '0' && *e <= '9') {
            /* cap the exponent: 1e99999 in a shared file must not spin the loader */
            while (*e >= '0' && *e <= '9') { if (ev < 100) ev = ev * 10 + (*e - '0'); e++; }
            if (ev > 60) ev = 60;
            while (ev-- > 0) v = esign > 0 ? v * 10.0 : v / 10.0;
            p = e;
        }
    }
    if (v > 1.0e30) v = 1.0e30; /* keep it finite as a float */
    *out = (float)(sign * v);
    return p;
}

/* Loader limits: the same ranges stagebuilder/stagedoc.py's normalize() accepts, so a stage a shared file or an
 * online peer hands over can hold nothing the baker and the editor do not (sb_parse_float already keeps every value
 * finite). Applied to every number a stage file carries, whoever wrote it. */
#define SB_LOAD_COORD_MAX  20000.0f /* x, y and polygon corners */
#define SB_LOAD_SIZE_MIN   0.5f     /* shape w, h */
#define SB_LOAD_SIZE_MAX   4000.0f
#define SB_LOAD_Z_MAX      200.0f   /* depth offset, either way (stagedoc) */
#define SB_LOAD_BEHAV_MAX  2000.0f  /* move dx/dy, bounce power, conveyor speed */
#define SB_LOAD_PERIOD_MAX 65535.0f /* behaviour period, frames */
#define SB_LOAD_SCALE_MIN  0.25f    /* prop scale */
#define SB_LOAD_SCALE_MAX  8.0f
#define SB_LOAD_RESPAWN_MAX 1092.0f /* item respawn, seconds (65535 frames) */
#define SB_LOAD_POLY_AREA_MIN 0.5f /* a polygon smaller than this (square units) is a line, not a shape */

static float sb_clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static float sb_coord(float v) { return sb_clampf(v, -SB_LOAD_COORD_MAX, SB_LOAD_COORD_MAX); }
/* Degrees into -360..360, the editor's own range, keeping the angle. */
static float sb_wrap_deg(float d) {
    if (d > 360.0f || d < -360.0f) d = fmodf(d, 360.0f);
    return d;
}

static const char* const k_kinds[] = { "box", "wedge", "circle", "slab", "polygon" };
static const char* const k_solidity[] = { "deco", "solid", "platform", "above", "below", "topbottom" };
static const char* const k_textures[] = {
    "grass", "dirt", "stone", "brick", "wood", "metal", "ice", "lava",
    "sand", "checker", "white", "water", "tile", "grate", "cloud", "space"
};
static const char* const k_behaviours[] = {
    "none", "move", "spin", "crumble", "bounce", "conveyor", "breakable", "swing", "pendulum", "seesaw", "bridge",
    "cannon", "loop", "topple", "portal", "vine", "log", "sand", "crater", "bumper", "orb"
};
static const char* const k_props[] = {
    "tree", "bush", "rock", "crate", "pipe", "column", "flag", "torch"
};
static const char* const k_hosts[SB_HOST_COUNT] = {
    "battlefield", "finaldestination", "dreamland", "yoshistory", "fountain"
};
static const char* const k_bgs[] = { "sky", "space", "sunset", "night", "host" };
static const char* const k_music[] = {
    "mutecity", "battlefield", "finaldestination", "fountain", "yoshistory", "corneria",
    "bigblue", "brinstar", "peachcastle", "greatbay", "temple", "rainbowcruise"
};
static const char* const k_lights[] = {
    "day", "morning", "dusk", "night", "cave", "ice", "toxic", "inferno"
};
static const char* const k_items[] = {
    "capsule", "crate", "barrel", "egg", "party_ball", "barrel_cannon", "bob_omb", "mr_saturn", "heart",
    "tomato", "starman", "bat", "beam_sword", "parasol", "green_shell", "red_shell", "ray_gun", "freezie", "food",
    "mine", "flipper", "super_scope", "star_rod", "lips_stick", "fan", "fire_flower", "mushroom",
    "poison_mushroom", "hammer", "warp_star", "screw_attack", "bunny_hood", "metal_box", "cloaking_device",
    "poke_ball"
};
static const char* const k_presets[] = {
    "Starter", "Battlefield", "Final Dest", "Yoshi's", "Stadium", "Fountain", "Dream Land"
};

static float snap_val(float v, bool snap) {
    if (!snap) return v;
    float t = v / 5.0f + 0.5f;
    int ti = (int)t;
    if ((float)ti > t) ti--;
    return (float)ti * 5.0f;
}

static void push_undo(SbEditor* ed) {
    if (ed->undo_count < SB_ED_UNDO_DEPTH) {
        ed->undo_stack[ed->undo_count++] = ed->doc;
    } else {
        memmove(&ed->undo_stack[0], &ed->undo_stack[1], sizeof(SbEdDoc) * (SB_ED_UNDO_DEPTH - 1u));
        ed->undo_stack[SB_ED_UNDO_DEPTH - 1u] = ed->doc;
    }
    ed->redo_count = 0;
}

static void clear_all_selections(SbEditor* ed) {
    for (uint32_t p = 0; p < SB_ED_MAX_PLAYERS; p++) {
        ed->players[p].sel_kind = SB_SEL_NONE;
        ed->players[p].sel_index = -1;
        ed->players[p].sel_pt = -1;
        ed->players[p].grabbing = false;
    }
}

static float orient2d(const float a[2], const float b[2], const float c[2]) {
    return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
}

static bool seg_cross(const float a[2], const float b[2], const float c[2], const float d[2]) {
    return orient2d(c, d, a) * orient2d(c, d, b) < 0.0f &&
           orient2d(a, b, c) * orient2d(a, b, d) < 0.0f;
}

bool sb_poly_crosses(const float pts[][2], uint8_t n) {
    for (uint8_t a = 0; a < n; a++) {
        for (uint8_t b = (uint8_t)(a + 1u); b < n; b++) {
            uint8_t diff = (uint8_t)((b - a) % n);
            if (diff == 1u || diff == (uint8_t)(n - 1u)) continue;
            if (seg_cross(pts[a], pts[(a + 1u) % n], pts[b], pts[(b + 1u) % n])) return true;
        }
    }
    return false;
}

static void add_preset_shape(SbEdDoc* d, uint8_t kind, uint8_t sol, uint8_t tex, uint8_t flags,
                             float x, float y, float w, float h) {
    if (d->shape_count >= SB_ED_MAX_SHAPES) return;
    SbEdShape* s = &d->shapes[d->shape_count++];
    memset(s, 0, sizeof(*s));
    s->kind = kind; s->solidity = sol; s->texture = tex; s->flags = flags;
    s->x = x; s->y = y; s->w = w; s->h = h;
}

void sb_editor_load_preset(SbEditor* ed, uint8_t preset) {
    if (!ed) return;
    push_undo(ed);
    SbEdDoc* d = &ed->doc;
    d->shape_count = 0;
    d->prop_count = 0;
    d->obj_count = 0;
    d->item_pt_count = 0;
    d->spawns[0][0] = -50.0f; d->spawns[0][1] = 10.0f;
    d->spawns[1][0] =  50.0f; d->spawns[1][1] = 10.0f;
    d->spawns[2][0] = -20.0f; d->spawns[2][1] = 10.0f;
    d->spawns[3][0] =  20.0f; d->spawns[3][1] = 10.0f;
    d->respawn[0] = 0.0f; d->respawn[1] = 80.0f;
    d->camera[0] = -170.0f; d->camera[1] = 170.0f; d->camera[2] = 130.0f; d->camera[3] = -70.0f;
    d->blast[0]  = -224.0f; d->blast[1]  = 224.0f; d->blast[2]  = 200.0f; d->blast[3]  = -108.0f;

    switch (preset % SB_PRESET_COUNT) {
    case SB_PRESET_BATTLEFIELD:
        add_preset_shape(d, 0, 1, 2, 1,   0.0f, -15.0f, 136.0f, 30.0f);
        add_preset_shape(d, 3, 2, 4, 0, -38.0f,  27.0f,  38.0f,  4.0f);
        add_preset_shape(d, 3, 2, 4, 0,  38.0f,  27.0f,  38.0f,  4.0f);
        add_preset_shape(d, 3, 2, 4, 0,   0.0f,  54.0f,  38.0f,  4.0f);
        break;
    case SB_PRESET_FINAL_DESTINATION:
        d->host = 1;
        add_preset_shape(d, 0, 1, 5, 1,   0.0f, -15.0f, 170.0f, 30.0f);
        break;
    case SB_PRESET_YOSHIS_STORY:
        d->blast[0] = -175.0f; d->blast[1] = 175.0f; d->blast[2] = 168.0f; d->blast[3] = -91.0f;
        add_preset_shape(d, 0, 1, 0, 1,   0.0f, -15.0f, 112.0f, 30.0f);
        add_preset_shape(d, 3, 2, 4, 0, -35.0f,  23.0f,  30.0f,  4.0f);
        add_preset_shape(d, 3, 2, 4, 0,  35.0f,  23.0f,  30.0f,  4.0f);
        add_preset_shape(d, 3, 2, 14, 0,  0.0f,  42.0f,  30.0f,  4.0f);
        break;
    case SB_PRESET_POKEMON_STADIUM:
        add_preset_shape(d, 0, 1, 0, 1,   0.0f, -15.0f, 175.0f, 30.0f);
        add_preset_shape(d, 3, 2, 5, 0, -40.0f,  25.0f,  30.0f,  4.0f);
        add_preset_shape(d, 3, 2, 5, 0,  40.0f,  25.0f,  30.0f,  4.0f);
        break;
    case SB_PRESET_FOUNTAIN:
        add_preset_shape(d, 0, 1, 11, 1,  0.0f, -15.0f, 126.0f, 30.0f);
        add_preset_shape(d, 3, 2, 12, 0, -34.0f, 20.0f,  28.0f,  4.0f);
        d->shapes[d->shape_count - 1].behav_kind = SB_BH_MOVE;
        d->shapes[d->shape_count - 1].behav_b = 14.0f;
        d->shapes[d->shape_count - 1].behav_period = 360;
        add_preset_shape(d, 3, 2, 12, 0,  34.0f, 28.0f,  28.0f,  4.0f);
        d->shapes[d->shape_count - 1].behav_kind = SB_BH_MOVE;
        d->shapes[d->shape_count - 1].behav_b = -14.0f;
        d->shapes[d->shape_count - 1].behav_period = 360;
        add_preset_shape(d, 3, 2, 12, 0,   0.0f, 43.0f,  28.0f,  4.0f);
        break;
    case SB_PRESET_DREAM_LAND: /* Dream Land N64: a long floor and three platforms */
        d->blast[0] = -255.0f; d->blast[1] = 255.0f; d->blast[2] = 250.0f; d->blast[3] = -123.0f;
        add_preset_shape(d, 0, 1, 1, 1,   0.0f, -15.0f, 154.0f, 30.0f);
        add_preset_shape(d, 3, 2, 4, 0, -43.0f,  30.0f,  38.0f,  4.0f);
        add_preset_shape(d, 3, 2, 4, 0,  43.0f,  30.0f,  38.0f,  4.0f);
        add_preset_shape(d, 3, 2, 4, 0,   0.0f,  51.0f,  38.0f,  4.0f);
        break;
    default: /* SB_PRESET_STARTER */
        add_preset_shape(d, 0, 1, 0, 1,   0.0f, -15.0f, 180.0f, 30.0f);
        break;
    }
    clear_all_selections(ed);
}

uint32_t sb_editor_size(void) { return (uint32_t)sizeof(SbEditor); }

void sb_editor_init(SbEditor* ed, const char* name) {
    memset(ed, 0, sizeof(*ed));
    ed->active = false;
    for (uint32_t p = 0; p < SB_ED_MAX_PLAYERS; p++) {
        ed->players[p].joined = (p == 0);
        ed->players[p].snap = true;
        ed->players[p].tool = SB_TOOL_BOX;
        ed->players[p].sel_kind = SB_SEL_NONE;
        ed->players[p].sel_index = -1;
        ed->players[p].sel_pt = -1;
        ed->players[p].cursor_x = (p == 0) ? -30.0f : (p == 1 ? 30.0f : 0.0f);
        ed->players[p].cursor_y = 20.0f;
        ed->players[p].zoom = 1.0f;
    }

    const char* nm = (name && name[0]) ? name : "InGame Stage";
    strncpy(ed->doc.name, nm, 23);
    ed->doc.name[23] = '\0';
    ed->doc.host = 0;
    ed->doc.music = 1; /* battlefield */
    ed->doc.light = 0; /* day */
    ed->doc.bg_count = 1;
    ed->doc.backgrounds[0] = 0; /* sky */
    for (uint32_t i = 0; i < SB_ED_MAX_ITEMS; i++) ed->doc.item_rates[i] = -1;
    ed->doc.title_card = 1;

    ed->doc.spawns[0][0] = -60.0f; ed->doc.spawns[0][1] = 10.0f;
    ed->doc.spawns[1][0] =  60.0f; ed->doc.spawns[1][1] = 10.0f;
    ed->doc.spawns[2][0] = -20.0f; ed->doc.spawns[2][1] = 10.0f;
    ed->doc.spawns[3][0] =  20.0f; ed->doc.spawns[3][1] = 10.0f;
    ed->doc.respawn[0] = 0.0f; ed->doc.respawn[1] = 80.0f;
    ed->doc.camera[0] = -170.0f; ed->doc.camera[1] = 170.0f;
    ed->doc.camera[2] =  130.0f; ed->doc.camera[3] = -70.0f;
    ed->doc.blast[0]  = -240.0f; ed->doc.blast[1]  = 240.0f;
    ed->doc.blast[2]  =  200.0f; ed->doc.blast[3]  = -140.0f;

    add_preset_shape(&ed->doc, 0, 1, 0, 1, 0.0f, -15.0f, 180.0f, 30.0f);
}

bool sb_editor_undo(SbEditor* ed) {
    if (ed->undo_count == 0) return false;
    if (ed->redo_count < SB_ED_UNDO_DEPTH) {
        ed->redo_stack[ed->redo_count++] = ed->doc;
    }
    ed->doc = ed->undo_stack[--ed->undo_count];
    clear_all_selections(ed);
    return true;
}

bool sb_editor_redo(SbEditor* ed) {
    if (ed->redo_count == 0) return false;
    if (ed->undo_count < SB_ED_UNDO_DEPTH) {
        ed->undo_stack[ed->undo_count++] = ed->doc;
    }
    ed->doc = ed->redo_stack[--ed->redo_count];
    clear_all_selections(ed);
    return true;
}

bool sb_editor_mirror_selected(SbEditor* ed, uint8_t port) {
    if (!ed || port >= SB_ED_MAX_PLAYERS) return false;
    SbPlayerState* pl = &ed->players[port];
    if ((pl->sel_kind == SB_SEL_SHAPE || pl->sel_kind == SB_SEL_POLY_PT) &&
        pl->sel_index >= 0 && pl->sel_index < (int32_t)ed->doc.shape_count) {
        if (ed->doc.shape_count >= SB_ED_MAX_SHAPES) return false;
        push_undo(ed);
        SbEdShape copy = ed->doc.shapes[pl->sel_index];
        copy.x = -copy.x;
        copy.rot_deg = -copy.rot_deg;
        if (copy.kind == 1) copy.flags ^= SB_SHAPE_MIRROR;
        if (copy.kind == 4) {
            for (uint8_t j = 0; j < copy.poly_count; j++) copy.poly_pts[j][0] = -copy.poly_pts[j][0];
        }
        if (copy.behav_kind == SB_BH_MOVE || copy.behav_kind == SB_BH_CONVEYOR || copy.behav_kind == SB_BH_SWING ||
            copy.behav_kind == SB_BH_PENDULUM || copy.behav_kind == SB_BH_SPIN || /* a spin's pivot offset */
            copy.behav_kind == SB_BH_CANNON || copy.behav_kind == SB_BH_LOOP) /* a cannon's apex, a loop's way */
            copy.behav_a = -copy.behav_a;
        if (copy.behav_kind == SB_BH_TOPPLE) copy.behav_cw ^= SB_TOPPLE_FLAG_RIGHT; /* it falls the other way */
        uint16_t idx = ed->doc.shape_count++;
        ed->doc.shapes[idx] = copy;
        pl->sel_kind = SB_SEL_SHAPE;
        pl->sel_index = (int32_t)idx;
        return true;
    }
    if (pl->sel_kind == SB_SEL_PROP && pl->sel_index >= 0 && pl->sel_index < (int32_t)ed->doc.prop_count) {
        if (ed->doc.prop_count >= SB_ED_MAX_PROPS) return false;
        push_undo(ed);
        SbEdProp copy = ed->doc.props[pl->sel_index];
        copy.x = -copy.x; copy.rot_deg = -copy.rot_deg;
        uint16_t idx = ed->doc.prop_count++;
        ed->doc.props[idx] = copy;
        pl->sel_index = (int32_t)idx;
        return true;
    }
    if (pl->sel_kind == SB_SEL_OBJECT && pl->sel_index >= 0 && pl->sel_index < (int32_t)ed->doc.obj_count) {
        if (ed->doc.obj_count >= SB_ED_MAX_OBJECTS) return false;
        push_undo(ed);
        SbEdObject copy = ed->doc.objects[pl->sel_index];
        copy.x = -copy.x;
        uint16_t idx = ed->doc.obj_count++;
        ed->doc.objects[idx] = copy;
        pl->sel_index = (int32_t)idx;
        return true;
    }
    return false;
}

static bool is_locked_by_other(const SbEditor* ed, uint8_t port, uint8_t kind, int32_t idx) {
    for (uint32_t p = 0; p < SB_ED_MAX_PLAYERS; p++) {
        if (p == port) continue;
        if (ed->players[p].grabbing && ed->players[p].sel_kind == kind && ed->players[p].sel_index == idx) {
            return true;
        }
    }
    return false;
}

static void hit_test_player(SbEditor* ed, uint8_t port, float x, float y) {
    SbPlayerState* pl = &ed->players[port];
    /* Check polygon vertex handles first if this player already selected a polygon. */
    if ((pl->sel_kind == SB_SEL_SHAPE || pl->sel_kind == SB_SEL_POLY_PT) &&
        pl->sel_index >= 0 && pl->sel_index < (int32_t)ed->doc.shape_count) {
        const SbEdShape* s = &ed->doc.shapes[pl->sel_index];
        if (s->kind == 4) {
            for (uint8_t vi = 0; vi < s->poly_count; vi++) {
                float wx = s->x + s->poly_pts[vi][0], wy = s->y + s->poly_pts[vi][1];
                if (fabsf(wx - x) <= 7.0f && fabsf(wy - y) <= 7.0f) {
                    pl->sel_kind = SB_SEL_POLY_PT;
                    pl->sel_pt = (int32_t)vi;
                    return;
                }
            }
        }
    }
    for (int i = 0; i < 4; i++) {
        if (fabsf(ed->doc.spawns[i][0] - x) <= 8.0f && fabsf(ed->doc.spawns[i][1] - y) <= 8.0f) {
            pl->sel_kind = SB_SEL_SPAWN; pl->sel_index = i; return;
        }
    }
    if (fabsf(ed->doc.respawn[0] - x) <= 8.0f && fabsf(ed->doc.respawn[1] - y) <= 8.0f) {
        pl->sel_kind = SB_SEL_RESPAWN; pl->sel_index = 0; return;
    }
    for (int i = (int)ed->doc.item_pt_count - 1; i >= 0; i--) {
        if (fabsf(ed->doc.item_pts[i][0] - x) <= 8.0f && fabsf(ed->doc.item_pts[i][1] - y) <= 8.0f) {
            pl->sel_kind = SB_SEL_ITEM_PT; pl->sel_index = i; return;
        }
    }
    for (int i = (int)ed->doc.obj_count - 1; i >= 0; i--) {
        if (fabsf(ed->doc.objects[i].x - x) <= 10.0f && fabsf(ed->doc.objects[i].y - y) <= 10.0f) {
            pl->sel_kind = SB_SEL_OBJECT; pl->sel_index = i; return;
        }
    }
    for (int i = (int)ed->doc.prop_count - 1; i >= 0; i--) {
        if (fabsf(ed->doc.props[i].x - x) <= 14.0f && fabsf(ed->doc.props[i].y + 8.0f - y) <= 16.0f) {
            pl->sel_kind = SB_SEL_PROP; pl->sel_index = i; return;
        }
    }
    for (int i = (int)ed->doc.shape_count - 1; i >= 0; i--) {
        const SbEdShape* s = &ed->doc.shapes[i];
        if (fabsf(s->x - x) <= s->w * 0.5f && fabsf(s->y - y) <= s->h * 0.5f) {
            pl->sel_kind = SB_SEL_SHAPE; pl->sel_index = i; return;
        }
    }
    pl->sel_kind = SB_SEL_NONE;
    pl->sel_index = -1;
    pl->sel_pt = -1;
}

/* Whether the cursor still points at the player's selection (a little looser than hit testing). */
static bool cursor_over_selection(const SbEditor* ed, const SbPlayerState* pl) {
    float x = pl->cursor_x, y = pl->cursor_y;
    int32_t i = pl->sel_index;
    const float m = 6.0f;
    switch (pl->sel_kind) {
    case SB_SEL_SHAPE:
    case SB_SEL_POLY_PT:
        if (i < 0 || i >= (int32_t)ed->doc.shape_count) return false;
        {
            const SbEdShape* s = &ed->doc.shapes[i];
            float hw = s->w * 0.5f, hh = s->h * 0.5f;
            if (s->rot_deg != 0.0f) { float r = hw > hh ? hw : hh; hw = r; hh = r; }
            return fabsf(s->x - x) <= hw + m && fabsf(s->y - y) <= hh + m;
        }
    case SB_SEL_PROP:
        if (i < 0 || i >= (int32_t)ed->doc.prop_count) return false;
        return fabsf(ed->doc.props[i].x - x) <= 14.0f + m && fabsf(ed->doc.props[i].y + 8.0f - y) <= 16.0f + m;
    case SB_SEL_OBJECT:
        if (i < 0 || i >= (int32_t)ed->doc.obj_count) return false;
        return fabsf(ed->doc.objects[i].x - x) <= 10.0f + m && fabsf(ed->doc.objects[i].y - y) <= 10.0f + m;
    case SB_SEL_ITEM_PT:
        if (i < 0 || i >= (int32_t)ed->doc.item_pt_count) return false;
        return fabsf(ed->doc.item_pts[i][0] - x) <= 8.0f + m && fabsf(ed->doc.item_pts[i][1] - y) <= 8.0f + m;
    case SB_SEL_SPAWN:
        if (i < 0 || i >= 4) return false;
        return fabsf(ed->doc.spawns[i][0] - x) <= 8.0f + m && fabsf(ed->doc.spawns[i][1] - y) <= 8.0f + m;
    case SB_SEL_RESPAWN:
        return fabsf(ed->doc.respawn[0] - x) <= 8.0f + m && fabsf(ed->doc.respawn[1] - y) <= 8.0f + m;
    default:
        return false;
    }
}

static bool commit_polygon_draft(SbEditor* ed, SbPlayerState* pl) {
    if (pl->poly_draft_n < 3u) {
        pl->poly_draft_n = 0;
        return false;
    }
    /* A crossing outline keeps the draft so the player can take corners back with B. */
    if (sb_poly_crosses(pl->poly_draft, pl->poly_draft_n) || ed->doc.shape_count >= SB_ED_MAX_SHAPES) {
        return false;
    }
    push_undo(ed);
    float minx = pl->poly_draft[0][0], maxx = minx;
    float miny = pl->poly_draft[0][1], maxy = miny;
    for (uint8_t i = 1; i < pl->poly_draft_n; i++) {
        if (pl->poly_draft[i][0] < minx) minx = pl->poly_draft[i][0];
        if (pl->poly_draft[i][0] > maxx) maxx = pl->poly_draft[i][0];
        if (pl->poly_draft[i][1] < miny) miny = pl->poly_draft[i][1];
        if (pl->poly_draft[i][1] > maxy) maxy = pl->poly_draft[i][1];
    }
    float cx = (minx + maxx) * 0.5f, cy = (miny + maxy) * 0.5f;
    float w = maxx - minx, h = maxy - miny;
    if (w < 1.0f) w = 1.0f;
    if (h < 1.0f) h = 1.0f;

    uint16_t idx = ed->doc.shape_count++;
    SbEdShape* s = &ed->doc.shapes[idx];
    memset(s, 0, sizeof(*s));
    s->kind = 4; /* polygon */
    s->solidity = 1;
    s->texture = 2; /* stone */
    s->x = cx; s->y = cy; s->w = w; s->h = h;
    s->poly_count = pl->poly_draft_n;
    for (uint8_t i = 0; i < pl->poly_draft_n; i++) {
        s->poly_pts[i][0] = pl->poly_draft[i][0] - cx;
        s->poly_pts[i][1] = pl->poly_draft[i][1] - cy;
    }
    pl->poly_draft_n = 0;
    pl->sel_kind = SB_SEL_SHAPE;
    pl->sel_index = (int32_t)idx;
    return true;
}

static void place_active_tool_player(SbEditor* ed, SbPlayerState* pl) {
    float x = snap_val(pl->cursor_x, pl->snap);
    float y = snap_val(pl->cursor_y, pl->snap);
    if (pl->tool == SB_TOOL_POLYGON) {
        /* Clicking near the first vertex with >= 3 points closes the polygon. */
        if (pl->poly_draft_n >= 3u &&
            fabsf(x - pl->poly_draft[0][0]) <= 6.0f && fabsf(y - pl->poly_draft[0][1]) <= 6.0f) {
            commit_polygon_draft(ed, pl);
            return;
        }
        if (pl->poly_draft_n > 0u &&
            fabsf(x - pl->poly_draft[pl->poly_draft_n - 1u][0]) < 0.01f &&
            fabsf(y - pl->poly_draft[pl->poly_draft_n - 1u][1]) < 0.01f) {
            return;
        }
        if (pl->poly_draft_n < SB_ED_MAX_POLY_PTS) {
            pl->poly_draft[pl->poly_draft_n][0] = x;
            pl->poly_draft[pl->poly_draft_n][1] = y;
            pl->poly_draft_n++;
        }
        return;
    }
    push_undo(ed);
    if (pl->tool <= SB_TOOL_SLAB) {
        if (ed->doc.shape_count >= SB_ED_MAX_SHAPES) return;
        uint16_t idx = ed->doc.shape_count++;
        SbEdShape* s = &ed->doc.shapes[idx];
        memset(s, 0, sizeof(*s));
        s->kind = pl->tool;
        s->solidity = (pl->tool == SB_TOOL_SLAB) ? 2 : 1;
        s->texture = (pl->tool == SB_TOOL_SLAB) ? 4 : 2;
        s->x = x; s->y = y;
        s->w = (pl->tool == SB_TOOL_SLAB) ? 50.0f : 40.0f;
        s->h = (pl->tool == SB_TOOL_SLAB) ? 4.0f : 20.0f;
        pl->sel_kind = SB_SEL_SHAPE;
        pl->sel_index = (int32_t)idx;
    } else if (pl->tool == SB_TOOL_PROP) {
        if (ed->doc.prop_count >= SB_ED_MAX_PROPS) return;
        uint16_t idx = ed->doc.prop_count++;
        SbEdProp* p = &ed->doc.props[idx];
        memset(p, 0, sizeof(*p));
        p->kind = 3; /* crate */
        p->x = x; p->y = y; p->scale = 1.0f;
        pl->sel_kind = SB_SEL_PROP;
        pl->sel_index = (int32_t)idx;
    } else if (pl->tool == SB_TOOL_FLIPPER || pl->tool == SB_TOOL_ITEM_SPAWNER) {
        if (ed->doc.obj_count >= SB_ED_MAX_OBJECTS) return;
        uint16_t idx = ed->doc.obj_count++;
        SbEdObject* ob = &ed->doc.objects[idx];
        memset(ob, 0, sizeof(*ob));
        ob->kind = (pl->tool == SB_TOOL_FLIPPER) ? SB_OBJ_FLIPPER : SB_OBJ_ITEM;
        ob->item_kind = 9; /* tomato */
        ob->period = 600;
        ob->x = x; ob->y = y;
        pl->sel_kind = SB_SEL_OBJECT;
        pl->sel_index = (int32_t)idx;
    } else if (pl->tool == SB_TOOL_ITEM_PT) {
        if (ed->doc.item_pt_count >= SB_ED_MAX_ITEM_SPAWNS) return;
        uint16_t idx = ed->doc.item_pt_count++;
        ed->doc.item_pts[idx][0] = x;
        ed->doc.item_pts[idx][1] = y;
        pl->sel_kind = SB_SEL_ITEM_PT;
        pl->sel_index = (int32_t)idx;
    }
}

#define SB_STAGE_ROWS 7u /* host, music, light, sky, title card, name, export */
#define SB_STAGE_ROW_NAME 5u
#define SB_STAGE_ROW_EXPORT 6u
#ifdef MU_NATIVE
int sb_base_installed(int stage); /* stagebuilder_fork/sb_base.c */
/* The Dream Land template came with the downloadable Dream Land base stage: the game's own list ends before it. */
#define SB_PRESETS_SHOWN ((unsigned)SB_PRESET_DREAM_LAND)
#else
#define SB_PRESETS_SHOWN ((unsigned)SB_PRESET_COUNT)
#endif
/* The next host the Host row offers: Battlefield, Final Destination, and the ones whose base stage is installed. */
static uint8_t next_host(uint8_t host) {
    for (unsigned k = 0; k < SB_HOST_COUNT; k++) {
        host = (uint8_t)((host + 1u) % SB_HOST_COUNT);
#ifdef MU_NATIVE
        if (host > SB_HOST_FINAL_DESTINATION && !sb_base_installed(sb_editor_host_stage(host))) continue;
#endif
        break;
    }
    return host;
}
/* Music, light and sky are for baking a stage into a file on a PC; the game plays none of them, so its own menu leaves
 * them out (they are kept in the stage as loaded). */
static bool stage_row_shown(unsigned row) {
#ifdef MU_NATIVE
    return row != 1u && row != 2u && row != 3u;
#else
    (void)row;
    return true;
#endif
}

/* The name page's keyboard: four rows of keys that type, then a row of Caps, Space and Done (each SB_KB_COLS cells
 * across, starting at cells 0, 3 and 8). Only these characters, and a space, can be typed: every one of them is
 * safe in the stage's JSON, its export file name and the game's text. Letters type in capitals while Caps is on. */
static const char* const k_kb_rows[SB_KB_ROWS - 1u] = { "1234567890-", "QWERTYUIOP_", "ASDFGHJKL'&", "ZXCVBNM.!" };
static const uint8_t k_kb_bottom_col[3] = { 0u, 3u, 8u };
static const uint8_t k_kb_bottom_width[3] = { 3u, 5u, 3u };
static const char* const k_kb_bottom_label[3] = { "Caps", "Space", "Done" };
#define SB_KB_BOTTOM ((uint8_t)(SB_KB_ROWS - 1u))
#define SB_NAME_MAX ((uint8_t)(sizeof(((SbEdDoc*)0)->name) - 1u))
#define SB_KB_STICK 0.6f        /* how far the stick goes over before it moves to the next key */
#define SB_KB_REPEAT_FIRST 16u  /* frames held before it repeats ... */
#define SB_KB_REPEAT_EVERY 5u   /* ... then a key every this many frames */

static uint8_t kb_row_len(uint8_t row) {
    return row < SB_KB_BOTTOM ? (uint8_t)strlen(k_kb_rows[row]) : 3u;
}

/* Which of Caps, Space and Done a column on the bottom row falls in. */
static uint8_t kb_bottom_key(uint8_t col) {
    return col < k_kb_bottom_col[1] ? 0u : col < k_kb_bottom_col[2] ? 1u : 2u;
}

static char kb_char(uint8_t row, uint8_t col, bool caps) {
    if (row >= SB_KB_BOTTOM || col >= kb_row_len(row)) return '\0';
    char c = k_kb_rows[row][col];
    if (!caps && c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return c;
}

static void kb_move(SbPlayerState* pl, int dx, int dy) {
    if (pl->kb_row >= SB_KB_ROWS) pl->kb_row = 0;
    if (pl->kb_col >= SB_KB_COLS) pl->kb_col = 0;
    if (dy) {
        /* Keeps the column, so going down to Space and back up returns to the same key; a shorter row clamps it. */
        pl->kb_row = (uint8_t)((pl->kb_row + SB_KB_ROWS + (unsigned)(dy > 0 ? 1 : -1)) % SB_KB_ROWS);
        if (pl->kb_row < SB_KB_BOTTOM && pl->kb_col >= kb_row_len(pl->kb_row))
            pl->kb_col = (uint8_t)(kb_row_len(pl->kb_row) - 1u);
    }
    if (dx) {
        if (pl->kb_row == SB_KB_BOTTOM) {
            uint8_t k = (uint8_t)((kb_bottom_key(pl->kb_col) + 3u + (unsigned)(dx > 0 ? 1 : -1)) % 3u);
            pl->kb_col = k_kb_bottom_col[k];
        } else {
            uint8_t n = kb_row_len(pl->kb_row);
            pl->kb_col = (uint8_t)((pl->kb_col + n + (unsigned)(dx > 0 ? 1 : -1)) % n);
        }
    }
}

static void name_insert(char* name, SbPlayerState* pl, char c) {
    uint8_t len = (uint8_t)strlen(name);
    if (len >= SB_NAME_MAX || pl->menu_row > len) return;
    memmove(name + pl->menu_row + 1, name + pl->menu_row, (size_t)(len - pl->menu_row) + 1u);
    name[pl->menu_row++] = c;
}

static void close_name_menu(SbEditor* ed, SbPlayerState* pl) {
    char* name = ed->doc.name;
    uint8_t len = (uint8_t)strlen(name);
    while (len > 0 && name[len - 1u] == ' ') name[--len] = '\0'; /* spaces at either end go */
    uint8_t lead = 0;
    while (lead < len && name[lead] == ' ') lead++;
    if (lead) memmove(name, name + lead, (size_t)(len - lead) + 1u);
    pl->menu_page = SB_MENU_STAGE;
    pl->menu_row = SB_STAGE_ROW_NAME;
    pl->kb_repeat = 0;
}

/* The name page, like the game's name entry: the stick picks a key on the keyboard and A types it at the text
 * cursor, B deletes the letter before the cursor (mashing it never leaves the page), X switches Caps, D-Pad Left /
 * Right moves the cursor, Y (or the Done key) is done. */
static void step_name_menu(SbEditor* ed, SbPlayerState* pl, const SbEditorInput* in) {
    char* name = ed->doc.name;
    name[SB_NAME_MAX] = '\0';
    uint8_t len = (uint8_t)strlen(name);
    if (pl->menu_row > len) pl->menu_row = len;
    if (pl->kb_row >= SB_KB_ROWS) pl->kb_row = 0;
    if (pl->kb_col >= SB_KB_COLS || (pl->kb_row < SB_KB_BOTTOM && pl->kb_col >= kb_row_len(pl->kb_row))) pl->kb_col = 0;

    /* The stick moves one key at once, then repeats while held; the axis it is pushed further along wins. */
    float sx = in->stick_x, sy = in->stick_y;
    int dx = 0, dy = 0;
    if (fabsf(sx) >= fabsf(sy)) dx = sx > SB_KB_STICK ? 1 : sx < -SB_KB_STICK ? -1 : 0;
    else dy = sy > SB_KB_STICK ? -1 : sy < -SB_KB_STICK ? 1 : 0; /* stick up = the row above */
    if (!dx && !dy) {
        pl->kb_repeat = 0;
    } else {
        bool move = pl->kb_repeat == 0u ||
                    (pl->kb_repeat >= SB_KB_REPEAT_FIRST && (pl->kb_repeat - SB_KB_REPEAT_FIRST) % SB_KB_REPEAT_EVERY == 0u);
        if (move) kb_move(pl, dx, dy);
        pl->kb_repeat++;
        if (pl->kb_repeat >= SB_KB_REPEAT_FIRST + SB_KB_REPEAT_EVERY) pl->kb_repeat = SB_KB_REPEAT_FIRST;
    }

    if (in->pressed & SB_BTN_DLEFT) {
        if (pl->menu_row > 0) pl->menu_row--;
    }
    if (in->pressed & SB_BTN_DRIGHT) {
        if (pl->menu_row < len) pl->menu_row++;
    }
    if (in->pressed & SB_BTN_X) pl->kb_caps = pl->kb_caps ? 0u : 1u;
    if (in->pressed & SB_BTN_B) {
        if (pl->menu_row > 0) {
            memmove(name + pl->menu_row - 1, name + pl->menu_row, (size_t)(len - pl->menu_row) + 1u);
            pl->menu_row--;
            len--;
        }
    }
    if (in->pressed & SB_BTN_A) {
        if (pl->kb_row == SB_KB_BOTTOM) {
            uint8_t k = kb_bottom_key(pl->kb_col);
            if (k == 0u) pl->kb_caps = pl->kb_caps ? 0u : 1u;
            else if (k == 1u) name_insert(name, pl, ' ');
            else { close_name_menu(ed, pl); return; }
        } else {
            char c = kb_char(pl->kb_row, pl->kb_col, pl->kb_caps != 0u);
            if (c) name_insert(name, pl, c);
        }
    }
    if (in->pressed & SB_BTN_Y) close_name_menu(ed, pl);
}

/* The menu's pages, in D-Pad Left / Right order. */
static uint8_t next_menu_page(uint8_t page, bool back) {
    static const uint8_t order[3] = { SB_MENU_STAGE, SB_MENU_PRESET, SB_MENU_IMPORT };
    unsigned i = 0;
    while (i < 3u && order[i] != page) i++;
    if (i >= 3u) return SB_MENU_STAGE;
    return order[back ? (i + 2u) % 3u : (i + 1u) % 3u];
}

static void step_private_menu(SbEditor* ed, SbPlayerState* pl, const SbEditorInput* in) {
    if (pl->menu_page == SB_MENU_NAME) {
        step_name_menu(ed, pl, in);
        return;
    }
    bool stage_page = pl->menu_page == SB_MENU_STAGE;
    if (in->pressed & SB_BTN_DUP) {
        if (pl->menu_row > 0) pl->menu_row--;
        while (stage_page && pl->menu_row > 0 && !stage_row_shown(pl->menu_row)) pl->menu_row--;
    }
    uint8_t last_row = (pl->menu_page == SB_MENU_PRESET) ? (uint8_t)(SB_PRESETS_SHOWN - 1u)
                     : (pl->menu_page == SB_MENU_IMPORT) ? (uint8_t)(ed->import_count ? ed->import_count - 1u : 0u)
                     : (uint8_t)(SB_STAGE_ROWS - 1u);
    if (in->pressed & SB_BTN_DDOWN) {
        if (pl->menu_row < last_row) pl->menu_row++;
        while (stage_page && pl->menu_row < last_row && !stage_row_shown(pl->menu_row)) pl->menu_row++;
    }
    /* D-Pad Left / Right goes through the pages: stage settings, templates, load stage. */
    if (in->pressed & (SB_BTN_DRIGHT | SB_BTN_DLEFT)) {
        pl->menu_page = next_menu_page(pl->menu_page, (in->pressed & SB_BTN_DLEFT) != 0u);
        pl->menu_row = 0;
        if (pl->menu_page == SB_MENU_IMPORT) ed->import_refresh = (uint8_t)(1u + (uint8_t)(pl - ed->players));
        return;
    }
    if (in->pressed & (SB_BTN_B | SB_BTN_Y)) { /* Y opens the menu and closes it */
        pl->menu_page = SB_MENU_NONE;
        return;
    }
    if (in->pressed & SB_BTN_A) {
        if (pl->menu_page == SB_MENU_STAGE && pl->menu_row == SB_STAGE_ROW_NAME) {
            push_undo(ed);
            pl->menu_page = SB_MENU_NAME;
            pl->menu_row = (uint8_t)strlen(ed->doc.name); /* the cursor after the last letter */
            if (pl->menu_row > SB_NAME_MAX) pl->menu_row = SB_NAME_MAX;
            pl->kb_caps = ed->doc.name[0] ? pl->kb_caps : 1u; /* a new name starts in capitals */
            pl->kb_repeat = 1u; /* a stick held as the page opens waits before it moves */
        } else if (pl->menu_page == SB_MENU_STAGE && pl->menu_row == SB_STAGE_ROW_EXPORT) {
            ed->export_request = (uint8_t)(1u + (uint8_t)(pl - ed->players)); /* changes nothing: no undo step */
        } else if (pl->menu_page == SB_MENU_STAGE) {
            push_undo(ed);
            if (pl->menu_row == 0) ed->doc.host = next_host(ed->doc.host);
            else if (pl->menu_row == 1) ed->doc.music = (uint8_t)((ed->doc.music + 1u) % 12u);
            else if (pl->menu_row == 2) ed->doc.light = (uint8_t)((ed->doc.light + 1u) % 8u);
            else if (pl->menu_row == 3) ed->doc.backgrounds[0] = (uint8_t)((ed->doc.backgrounds[0] + 1u) % 5u);
            else if (pl->menu_row == 4) ed->doc.title_card = ed->doc.title_card ? 0u : 1u;
        } else if (pl->menu_page == SB_MENU_PRESET) {
            sb_editor_load_preset(ed, pl->menu_row);
            pl->menu_page = SB_MENU_NONE;
        } else if (pl->menu_page == SB_MENU_IMPORT && pl->menu_row < ed->import_count) {
            ed->import_request = (uint8_t)(1u + pl->menu_row); /* the host loads the file */
            pl->menu_page = SB_MENU_NONE;
        }
    }
}

static void step_one_player(SbEditor* ed, uint8_t port, const SbEditorInput* in) {
    SbPlayerState* pl = &ed->players[port];
    pl->held = in->held;

    /* Any player can toggle in-game editor with L + R + D-Pad Up. */
    if ((in->held & SB_BTN_L) && (in->held & SB_BTN_R) && (in->pressed & SB_BTN_DUP)) {
        ed->active = !ed->active;
        pl->joined = true;
        pl->grabbing = false;
        pl->menu_page = SB_MENU_NONE;
        return;
    }
    if (!ed->active) return;

    /* Auto-join any player port that moves stick or presses a button while editor is active. */
    if (fabsf(in->stick_x) > 0.18f || fabsf(in->stick_y) > 0.18f || in->pressed != 0u) {
        pl->joined = true;
    }
    if (!pl->joined) return;

    /* X finishes a polygon draft. Melee pauses the match on Start, so the HUD offers X (and
     * L + R + D-Pad Up to playtest); Start still works where the game does not pause. */
    if ((in->pressed & SB_BTN_X) && !(in->held & SB_BTN_L) && pl->tool == SB_TOOL_POLYGON &&
        pl->poly_draft_n >= 3u && pl->menu_page == SB_MENU_NONE) {
        commit_polygon_draft(ed, pl);
        return;
    }

    /* Start: finish polygon draft if in progress, otherwise exit edit mode to live playtest. */
    if (in->pressed & SB_BTN_START) {
        if (pl->poly_draft_n >= 3u) {
            commit_polygon_draft(ed, pl);
            return;
        }
        ed->active = false;
        clear_all_selections(ed);
        return;
    }

    if (pl->menu_page != SB_MENU_NONE) {
        step_private_menu(ed, pl, in);
        return;
    }
    /* Y with nothing selected opens this player's PRIVATE text menu (never visible to other players online). Not
     * Z + D-Pad Up: Melee Unlocked's lobby chat opens with that. With a shape selected, Y changes its effect. */
    if ((in->pressed & SB_BTN_Y) && pl->sel_kind == SB_SEL_NONE && !pl->grabbing) {
        pl->menu_page = SB_MENU_STAGE;
        pl->menu_row = 0;
        return;
    }

    /* Z alone toggles this player's grid snap; Z + L = Undo; Z + R = Redo. */
    if ((in->held & SB_BTN_Z) && (in->pressed & SB_BTN_L)) { sb_editor_undo(ed); return; }
    if ((in->held & SB_BTN_Z) && (in->pressed & SB_BTN_R)) { sb_editor_redo(ed); return; }
    if (in->pressed & SB_BTN_Z) pl->snap = !pl->snap;

    /* L + X mirrors this player's selection across X=0. */
    if ((in->held & SB_BTN_L) && (in->pressed & SB_BTN_X)) {
        sb_editor_mirror_selected(ed, port);
        return;
    }

    /* D-Pad Left / Right cycles this player's independent placement tool. */
    if (in->pressed & SB_BTN_DRIGHT) {
        pl->tool = (uint8_t)((pl->tool + 1u) % SB_TOOL_COUNT);
        pl->poly_draft_n = 0;
    }
    if (in->pressed & SB_BTN_DLEFT) {
        pl->tool = (uint8_t)((pl->tool + SB_TOOL_COUNT - 1u) % SB_TOOL_COUNT);
        pl->poly_draft_n = 0;
    }

    /* Move this player's independent cursor with Left Stick. */
    if (fabsf(in->stick_x) > 0.18f) pl->cursor_x += in->stick_x * 3.0f;
    if (fabsf(in->stick_y) > 0.18f) pl->cursor_y += in->stick_y * 3.0f;

    /* What you point at is what you edit: moving the cursor off the selection lets it go, so the C-Stick
     * zooms the camera again. */
    if (!pl->grabbing && pl->sel_kind != SB_SEL_NONE && !cursor_over_selection(ed, pl)) {
        pl->sel_kind = SB_SEL_NONE;
        pl->sel_index = -1;
        pl->sel_pt = -1;
    }
    if (pl->sel_kind == SB_SEL_NONE && fabsf(in->cstick_y) > 0.2f) {
        /* C-Stick up zooms in, down zooms out. */
        pl->zoom *= 1.0f - in->cstick_y * 0.03f;
        if (pl->zoom < SB_ED_ZOOM_MIN) pl->zoom = SB_ED_ZOOM_MIN;
        if (pl->zoom > SB_ED_ZOOM_MAX) pl->zoom = SB_ED_ZOOM_MAX;
    }

    /* Drag grabbed selection. */
    if (pl->grabbing && pl->sel_index >= 0) {
        float gx = snap_val(pl->cursor_x, pl->snap), gy = snap_val(pl->cursor_y, pl->snap);
        if (pl->sel_kind == SB_SEL_POLY_PT && pl->sel_pt >= 0 && pl->sel_index < (int32_t)ed->doc.shape_count) {
            SbEdShape* s = &ed->doc.shapes[pl->sel_index];
            if (pl->sel_pt < (int32_t)s->poly_count) {
                s->poly_pts[pl->sel_pt][0] = gx - s->x;
                s->poly_pts[pl->sel_pt][1] = gy - s->y;
            }
        } else if (pl->sel_kind == SB_SEL_SHAPE && pl->sel_index < (int32_t)ed->doc.shape_count) {
            ed->doc.shapes[pl->sel_index].x = gx; ed->doc.shapes[pl->sel_index].y = gy;
        } else if (pl->sel_kind == SB_SEL_PROP && pl->sel_index < (int32_t)ed->doc.prop_count) {
            ed->doc.props[pl->sel_index].x = gx; ed->doc.props[pl->sel_index].y = gy;
        } else if (pl->sel_kind == SB_SEL_OBJECT && pl->sel_index < (int32_t)ed->doc.obj_count) {
            ed->doc.objects[pl->sel_index].x = gx; ed->doc.objects[pl->sel_index].y = gy;
        } else if (pl->sel_kind == SB_SEL_ITEM_PT && pl->sel_index < (int32_t)ed->doc.item_pt_count) {
            ed->doc.item_pts[pl->sel_index][0] = gx; ed->doc.item_pts[pl->sel_index][1] = gy;
        } else if (pl->sel_kind == SB_SEL_SPAWN && pl->sel_index < 4) {
            ed->doc.spawns[pl->sel_index][0] = gx; ed->doc.spawns[pl->sel_index][1] = gy;
        } else if (pl->sel_kind == SB_SEL_RESPAWN) {
            ed->doc.respawn[0] = gx; ed->doc.respawn[1] = gy;
        }
    }

    /* A: release grab, place polygon vertex, or select+grab (respecting multiplayer locks) / place new item. */
    if (in->pressed & SB_BTN_A) {
        if (pl->grabbing) {
            pl->grabbing = false;
        } else if (pl->tool == SB_TOOL_POLYGON) {
            place_active_tool_player(ed, pl);
        } else {
            hit_test_player(ed, port, pl->cursor_x, pl->cursor_y);
            if (pl->sel_kind != SB_SEL_NONE) {
                if (!is_locked_by_other(ed, port, pl->sel_kind, pl->sel_index)) {
                    push_undo(ed);
                    pl->grabbing = true;
                }
            } else {
                place_active_tool_player(ed, pl);
            }
        }
    }

    /* B: cancel polygon draft, delete selected item, or undo. */
    if (in->pressed & SB_BTN_B) {
        if (pl->poly_draft_n > 0u) {
            pl->poly_draft_n--;
            return;
        }
        pl->grabbing = false;
        if (pl->sel_kind == SB_SEL_SHAPE && pl->sel_index >= 0 && pl->sel_index < (int32_t)ed->doc.shape_count) {
            if (!is_locked_by_other(ed, port, SB_SEL_SHAPE, pl->sel_index)) {
                push_undo(ed);
                for (uint16_t i = (uint16_t)pl->sel_index; i + 1u < ed->doc.shape_count; i++)
                    ed->doc.shapes[i] = ed->doc.shapes[i + 1u];
                ed->doc.shape_count--;
                clear_all_selections(ed);
            }
        } else if (pl->sel_kind == SB_SEL_PROP && pl->sel_index >= 0 && pl->sel_index < (int32_t)ed->doc.prop_count) {
            push_undo(ed);
            for (uint16_t i = (uint16_t)pl->sel_index; i + 1u < ed->doc.prop_count; i++)
                ed->doc.props[i] = ed->doc.props[i + 1u];
            ed->doc.prop_count--;
            clear_all_selections(ed);
        } else if (pl->sel_kind == SB_SEL_OBJECT && pl->sel_index >= 0 && pl->sel_index < (int32_t)ed->doc.obj_count) {
            push_undo(ed);
            for (uint16_t i = (uint16_t)pl->sel_index; i + 1u < ed->doc.obj_count; i++)
                ed->doc.objects[i] = ed->doc.objects[i + 1u];
            ed->doc.obj_count--;
            clear_all_selections(ed);
        } else if (pl->sel_kind == SB_SEL_ITEM_PT && pl->sel_index >= 0 && pl->sel_index < (int32_t)ed->doc.item_pt_count) {
            push_undo(ed);
            for (uint16_t i = (uint16_t)pl->sel_index; i + 1u < ed->doc.item_pt_count; i++) {
                ed->doc.item_pts[i][0] = ed->doc.item_pts[i + 1u][0];
                ed->doc.item_pts[i][1] = ed->doc.item_pts[i + 1u][1];
            }
            ed->doc.item_pt_count--;
            clear_all_selections(ed);
        } else {
            sb_editor_undo(ed);
        }
    }

    /* Property edits on this player's selected shape / object. */
    if ((pl->sel_kind == SB_SEL_SHAPE || pl->sel_kind == SB_SEL_POLY_PT) &&
        pl->sel_index >= 0 && pl->sel_index < (int32_t)ed->doc.shape_count) {
        SbEdShape* s = &ed->doc.shapes[pl->sel_index];
        if (in->held & SB_BTN_DUP) {
            /* Hold D-Pad Up: the C-Stick sets the depth (towards / away from the camera) instead of the size. */
            if (fabsf(in->cstick_y) > 0.2f) {
                float d = (s->depth > 0.0f ? s->depth : SB_ED_DEFAULT_DEPTH) + in->cstick_y * 2.0f;
                if (d < SB_ED_DEPTH_MIN) d = SB_ED_DEPTH_MIN;
                if (d > SB_ED_DEPTH_MAX) d = SB_ED_DEPTH_MAX;
                s->depth = d;
            }
        } else if (s->kind != 4) {
            if (fabsf(in->cstick_x) > 0.2f) { s->w += in->cstick_x * 2.0f; if (s->w < 4.0f) s->w = 4.0f; }
            if (fabsf(in->cstick_y) > 0.2f) { s->h += in->cstick_y * 2.0f; if (s->h < 2.0f) s->h = 2.0f; }
        }
        if (in->pressed & SB_BTN_L) s->rot_deg += 15.0f;
        if (in->pressed & SB_BTN_R) s->rot_deg -= 15.0f;
        /* X cycles the type; with D-Pad Up held it turns the ledges on or off instead. */
        if ((in->pressed & SB_BTN_X) && (in->held & SB_BTN_DUP)) s->flags ^= SB_SHAPE_LEDGES;
        else if (in->pressed & SB_BTN_X) s->solidity = (uint8_t)((s->solidity + 1u) % SB_SOLIDITY_COUNT);
        if (in->pressed & SB_BTN_DDOWN) s->texture = (uint8_t)((s->texture + 1u) % 16u);
        if (in->pressed & SB_BTN_Y) {
            s->behav_kind = (uint8_t)((s->behav_kind + 1u) % SB_BH_COUNT);
            s->behav_period = 0;
            s->behav_cw = 0; /* a spin's direction is not a topple's side */
            s->behav_a = (s->behav_kind == SB_BH_MOVE) ? 30.0f :
                         (s->behav_kind == SB_BH_BOUNCE) ? SB_DEFAULT_BOUNCE_POWER :
                         (s->behav_kind == SB_BH_CONVEYOR) ? SB_DEFAULT_CONVEYOR_SPEED :
                         (s->behav_kind == SB_BH_SWING) ? SB_DEFAULT_SWING_ANGLE :
                         (s->behav_kind == SB_BH_LOOP) ? 60.0f : 0.0f;
            s->behav_b = (s->behav_kind == SB_BH_SWING) ? SB_DEFAULT_SWING_LENGTH :
                         (s->behav_kind == SB_BH_PENDULUM) ? SB_DEFAULT_PEND_LENGTH :
                         (s->behav_kind == SB_BH_CANNON) ? 100.0f : /* a cannon shoots straight up by default */
                         (s->behav_kind == SB_BH_LOOP) ? 25.0f : 0.0f;
        }
    } else if (pl->sel_kind == SB_SEL_OBJECT && pl->sel_index >= 0 && pl->sel_index < (int32_t)ed->doc.obj_count) {
        SbEdObject* ob = &ed->doc.objects[pl->sel_index];
        if (in->pressed & SB_BTN_X && ob->kind == SB_OBJ_ITEM) {
            ob->item_kind = (uint8_t)((ob->item_kind + 1u) % SB_ED_MAX_ITEMS);
        }
    }
}

void sb_editor_step_multi(SbEditor* ed, const SbEditorInput* inputs, uint32_t player_count) {
    if (!ed || !inputs) return;
    if (player_count > SB_ED_MAX_PLAYERS) player_count = SB_ED_MAX_PLAYERS;
    for (uint32_t p = 0; p < player_count; p++) {
        step_one_player(ed, (uint8_t)p, &inputs[p]);
    }
}

void sb_editor_step(SbEditor* ed, const SbEditorInput* in) {
    sb_editor_step_multi(ed, in, 1u);
}

static void put_be16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void put_be32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}
static void put_bef32(uint8_t* p, float f) { uint32_t b = 0; memcpy(&b, &f, 4); put_be32(p, b); }

/* Behaviours the native module runs from the SBB2 table (move, spin and swing are animations). */
static bool sb_native_behaviour(uint8_t k) {
    return (k >= SB_BH_CRUMBLE && k <= SB_BH_BREAKABLE) || k == SB_BH_PENDULUM || k == SB_BH_SEESAW || k == SB_BH_BRIDGE ||
           k == SB_BH_CANNON || k == SB_BH_TOPPLE || k == SB_BH_PORTAL ||
           k == SB_BH_VINE || k == SB_BH_LOG || k == SB_BH_SAND || k == SB_BH_CRATER || k == SB_BH_BUMPER ||
           k == SB_BH_ORB;
}

int sb_editor_build_sbb2(const SbEditor* ed, uint8_t* out, uint32_t cap) {
    uint16_t nbh = 0;
    for (uint16_t i = 0; i < ed->doc.shape_count; i++) {
        uint8_t k = ed->doc.shapes[i].behav_kind;
        if (sb_native_behaviour(k)) nbh++;
    }
    uint16_t nob = ed->doc.obj_count;
    uint32_t need = SB_BEHAV_HEADER_SIZE + (uint32_t)nbh * SB_BEHAV_ENTRY_SIZE + (uint32_t)nob * SB_OBJ_ENTRY_SIZE;
    if (!out || cap < need) return -1;
    memset(out, 0, need);
    put_be32(out + 0, SB_BEHAV_MAGIC);
    put_be16(out + 4, SB_BEHAV_VERSION);
    put_be16(out + 6, nbh);
    put_be16(out + 8, nob);
    put_be16(out + 10, ed->doc.title_card ? SB_HDR_FLAG_TITLE_CARD : 0u);
    memcpy(out + 12, ed->doc.name, 23);

    uint32_t off = SB_BEHAV_HEADER_SIZE;
    for (uint16_t i = 0; i < ed->doc.shape_count; i++) {
        const SbEdShape* s = &ed->doc.shapes[i];
        if (!sb_native_behaviour(s->behav_kind)) continue;
        out[off + 0] = s->behav_kind;
        out[off + 1] = s->behav_cw; /* topple: falls right; portal: mirror, exit only */
        if (sb_editor_shape_pristine(ed, i)) {
            /* still drawn by the baked stage: its effect works on the baked group and joint, as baked */
            const int16_t* ref = ed->baked_ref[s->baked - 1u];
            put_be16(out + off + 2, ref[0] >= 0 ? (uint16_t)ref[0] : SB_NO_INDEX);
            put_be16(out + off + 4, ref[2] >= 0 ? (uint16_t)(1 + 2 * ref[2]) : SB_NO_INDEX);
        } else {
            put_be16(out + off + 2, SB_ED_SHAPE_KEY(i)); /* group: the host maps pool slots to shapes */
            put_be16(out + off + 4, SB_ED_SHAPE_KEY(i)); /* joint: the host hides or moves the shape's slots */
        }
        put_be16(out + off + 6, s->behav_period);
        put_bef32(out + off + 8, s->x);
        put_bef32(out + off + 12, s->y);
        put_bef32(out + off + 16, s->w);
        put_bef32(out + off + 20, s->h);
        put_bef32(out + off + 24, s->rot_deg * 3.14159265f / 180.0f);
        put_bef32(out + off + 28, s->behav_a);
        put_bef32(out + off + 32, s->behav_b);
        off += SB_BEHAV_ENTRY_SIZE;
    }
    for (uint16_t j = 0; j < nob; j++) {
        const SbEdObject* ob = &ed->doc.objects[j];
        out[off + 0] = ob->kind;
        out[off + 1] = ob->item_kind;
        put_be16(out + off + 2, SB_NO_INDEX);
        put_be16(out + off + 4, ob->period);
        put_be16(out + off + 6, 0);
        put_bef32(out + off + 8, ob->x);
        put_bef32(out + off + 12, ob->y);
        off += SB_OBJ_ENTRY_SIZE;
    }
    return (int)need;
}

static int save_json_to(const SbEditor* ed, const char* path);

/* Written to <path>.tmp and renamed over path, so a reader (or a crash) never sees half of it. */
int sb_editor_save_json(const SbEditor* ed, const char* path) {
    if (!ed || !path) return -1;
    char tmp[512];
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int)sizeof(tmp)) return -1;
    sb_make_parent_dirs(path);
    if (save_json_to(ed, tmp) != 0) return -1;
#ifdef _WIN32
    (void)sb_remove(path); /* Windows' rename does not replace */
#endif
    if (sb_rename(tmp, path) != 0) {
        (void)sb_remove(tmp);
        return -1;
    }
    return 0;
}

static int save_json_to(const SbEditor* ed, const char* path) {
    SB_FILE* f = sb_fopen(path, "wb");
    if (!f) return -1;
    const SbEdDoc* d = &ed->doc;
    fprintf(f, "{\n");
    fprintf(f, "  \"name\": \"%s\",\n", d->name);
    fprintf(f, "  \"host\": \"%s\",\n", k_hosts[d->host % SB_HOST_COUNT]);
    fprintf(f, "  \"music\": \"%s\",\n", k_music[d->music % 12u]);
    fprintf(f, "  \"light\": \"%s\",\n", k_lights[d->light % 8u]);
    fprintf(f, "  \"backgrounds\": [");
    uint8_t nbg = (d->bg_count >= 1u && d->bg_count <= 3u) ? d->bg_count : 1u;
    for (uint8_t i = 0; i < nbg; i++) {
        fprintf(f, "\"%s\"%s", k_bgs[d->backgrounds[i] % 5u], (i + 1u < nbg) ? ", " : "");
    }
    fprintf(f, "],\n");
    fprintf(f, "  \"title_card\": %s,\n", d->title_card ? "true" : "false");
    /* The launch whose baked shapes this file holds as well (stagebuilder/ingame.py is_whole). */
    if (ed->baked_count && ed->bake_id[0]) fprintf(f, "  \"bake_id\": \"%s\",\n", ed->bake_id);
    if (d->has_cam_dist) {
        fprintf(f, "  \"camera_distance\": [%d, %d],\n", d->cam_dist[0], d->cam_dist[1]);
    }
    fprintf(f, "  \"blast\": [%.2f, %.2f, %.2f, %.2f],\n", d->blast[0], d->blast[1], d->blast[2], d->blast[3]);
    fprintf(f, "  \"camera\": [%.2f, %.2f, %.2f, %.2f],\n", d->camera[0], d->camera[1], d->camera[2], d->camera[3]);
    fprintf(f, "  \"spawns\": [[%.2f, %.2f], [%.2f, %.2f], [%.2f, %.2f], [%.2f, %.2f]],\n",
            d->spawns[0][0], d->spawns[0][1], d->spawns[1][0], d->spawns[1][1],
            d->spawns[2][0], d->spawns[2][1], d->spawns[3][0], d->spawns[3][1]);
    fprintf(f, "  \"respawn\": [%.2f, %.2f],\n", d->respawn[0], d->respawn[1]);
    fprintf(f, "  \"items\": [");
    for (uint16_t i = 0; i < d->item_pt_count; i++) {
        fprintf(f, "[%.2f, %.2f]%s", d->item_pts[i][0], d->item_pts[i][1], (i + 1u < d->item_pt_count) ? ", " : "");
    }
    fprintf(f, "],\n");
    fprintf(f, "  \"shapes\": [\n");
    for (uint16_t i = 0; i < d->shape_count; i++) {
        const SbEdShape* s = &d->shapes[i];
        fprintf(f, "    {\"kind\": \"%s\", \"solidity\": \"%s\", \"texture\": \"%s\", \"x\": %.2f, \"y\": %.2f",
                k_kinds[s->kind % 5u], k_solidity[s->solidity % SB_SOLIDITY_COUNT], k_textures[s->texture % 16u], s->x, s->y);
        if (s->kind == 4) {
            fprintf(f, ", \"points\": [");
            for (uint8_t j = 0; j < s->poly_count; j++) {
                fprintf(f, "[%.2f, %.2f]%s", s->poly_pts[j][0], s->poly_pts[j][1], (j + 1u < s->poly_count) ? ", " : "");
            }
            fprintf(f, "]");
        } else {
            fprintf(f, ", \"w\": %.2f, \"h\": %.2f", s->w, s->h);
        }
        fprintf(f, ", \"rot\": %.2f", s->rot_deg);
        if (s->depth > 0.0f) {
            int steps = (int)(s->depth / 5.0f + 0.5f); /* stagedoc keeps depth in 5-unit steps */
            if (steps < 1) steps = 1;
            if (steps * 5 != (int)SB_ED_DEFAULT_DEPTH) fprintf(f, ", \"depth\": %d", steps * 5);
        }
        if (s->z != 0.0f) fprintf(f, ", \"z\": %.2f", s->z);
        if (s->flags & SB_SHAPE_LEDGES) fprintf(f, ", \"ledges\": true");
        if (s->flags & SB_SHAPE_MIRROR) fprintf(f, ", \"mirror\": true");
        if (s->baked && ed->baked_count) fprintf(f, ", \"baked\": %u", (unsigned)(s->baked - 1u));
        if (s->behav_kind > 0 && s->behav_kind < SB_BH_COUNT) {
            fprintf(f, ", \"behaviour\": {\"type\": \"%s\"", k_behaviours[s->behav_kind]);
            if (s->behav_period && s->behav_kind != SB_BH_CANNON) fprintf(f, ", \"period\": %u", s->behav_period);
            if (s->behav_kind == SB_BH_MOVE) fprintf(f, ", \"dx\": %.2f, \"dy\": %.2f", s->behav_a, s->behav_b);
            else if (s->behav_kind == SB_BH_SPIN) {
                fprintf(f, ", \"clockwise\": %s", (s->behav_cw & SB_SPIN_FLAG_CW) ? "true" : "false");
                if (s->behav_cw & SB_SPIN_FLAG_EASE) fprintf(f, ", \"ease\": true");
                if (s->behav_a != 0.0f || s->behav_b != 0.0f) /* a shared pivot, in world units (stagedoc) */
                    fprintf(f, ", \"pivot\": [%.2f, %.2f]", s->x + s->behav_a, s->y + s->behav_b);
            }
            else if (s->behav_kind == SB_BH_BOUNCE) fprintf(f, ", \"power\": %.2f", s->behav_a);
            else if (s->behav_kind == SB_BH_CONVEYOR) fprintf(f, ", \"speed\": %.2f", s->behav_a);
            else if (s->behav_kind == SB_BH_CRUMBLE && s->behav_a >= 1.0f)
                fprintf(f, ", \"wear\": %.0f, \"meteor\": %.2f", s->behav_a, s->behav_b);
            else if (s->behav_kind == SB_BH_SWING || s->behav_kind == SB_BH_PENDULUM)
                fprintf(f, ", \"angle\": %.2f, \"length\": %.2f", s->behav_a, s->behav_b);
            else if (s->behav_kind == SB_BH_SEESAW && s->behav_a != 0.0f) fprintf(f, ", \"tilt\": %.2f", s->behav_a);
            else if (s->behav_kind == SB_BH_BRIDGE && s->behav_a >= 0.5f) fprintf(f, ", \"chain\": %d", (int)(s->behav_a + 0.5f));
            else if (s->behav_kind == SB_BH_LOOP) fprintf(f, ", \"width\": %.2f, \"height\": %.2f", s->behav_a, s->behav_b);
            else if (s->behav_kind == SB_BH_SAND && s->behav_a >= 0.5f) fprintf(f, ", \"pit\": %d", (int)(s->behav_a + 0.5f));
            else if (s->behav_kind == SB_BH_CRATER && (s->behav_cw & SB_CRATER_FLAG_SWITCH)) fprintf(f, ", \"switch\": true");
            else if (s->behav_kind == SB_BH_BUMPER && (s->behav_cw & SB_BUMPER_FLAG_UP)) fprintf(f, ", \"up\": true");
            else if (s->behav_kind == SB_BH_TOPPLE) {
                if (s->behav_a >= 1.0f) fprintf(f, ", \"damage\": %.0f", s->behav_a);
                if (s->behav_cw & SB_TOPPLE_FLAG_RIGHT) fprintf(f, ", \"falls\": \"right\"");
            }
            else if (s->behav_kind == SB_BH_PORTAL) {
                fprintf(f, ", \"pair\": %d", (int)(s->behav_a + 0.5f));
                if (s->behav_cw & SB_PORTAL_FLAG_MIRROR) fprintf(f, ", \"mirror\": true");
                if (s->behav_cw & SB_PORTAL_FLAG_EXIT) fprintf(f, ", \"exit\": true");
            }
            else if (s->behav_kind == SB_BH_CANNON) {
                fprintf(f, ", \"apex\": [%.2f, %.2f]", s->x + s->behav_a, s->y + s->behav_b);
                if (s->behav_period & 0xFFu) fprintf(f, ", \"hold\": %u", (unsigned)(s->behav_period & 0xFFu));
                if (s->behav_period >> 8) fprintf(f, ", \"flight\": %u", (unsigned)(s->behav_period >> 8));
            }
            fprintf(f, "}");
        }
        fprintf(f, "}%s\n", (i + 1u < d->shape_count) ? "," : "");
    }
    fprintf(f, "  ],\n");
    fprintf(f, "  \"props\": [\n");
    for (uint16_t i = 0; i < d->prop_count; i++) {
        const SbEdProp* p = &d->props[i];
        fprintf(f, "    {\"kind\": \"%s\", \"solid\": %s, \"x\": %.2f, \"y\": %.2f, \"scale\": %.2f, \"rot\": %.2f}%s\n",
                k_props[p->kind % 8u], p->solid ? "true" : "false", p->x, p->y, p->scale, p->rot_deg,
                (i + 1u < d->prop_count) ? "," : "");
    }
    fprintf(f, "  ],\n");
    fprintf(f, "  \"objects\": [\n");
    for (uint16_t i = 0; i < d->obj_count; i++) {
        const SbEdObject* ob = &d->objects[i];
        if (ob->kind == SB_OBJ_ITEM) {
            fprintf(f, "    {\"kind\": \"item\", \"item\": \"%s\", \"respawn\": %.2f, \"x\": %.2f, \"y\": %.2f}%s\n",
                    k_items[ob->item_kind % SB_ED_MAX_ITEMS], ob->period / 60.0f, ob->x, ob->y,
                    (i + 1u < d->obj_count) ? "," : "");
        } else {
            fprintf(f, "    {\"kind\": \"flipper\", \"x\": %.2f, \"y\": %.2f}%s\n",
                    ob->x, ob->y, (i + 1u < d->obj_count) ? "," : "");
        }
    }
    fprintf(f, "  ]\n");
    fprintf(f, "}\n");
    sb_fclose(f);
    return 0;
}

static int find_name_idx(const char* val, const char* const* table, int count) {
    for (int i = 0; i < count; i++) {
        if (strcmp(val, table[i]) == 0) return i;
    }
    return -1;
}

static bool json_extract_str(const char* obj, const char* key, char* out, size_t cap) {
    char pat[48];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* p = strstr(obj, pat);
    if (!p) return false;
    p = strchr(p + strlen(pat), ':');
    if (!p) return false;
    p = strchr(p + 1, '"');
    if (!p) return false;
    p++;
    size_t n = 0;
    while (*p && *p != '"' && n + 1 < cap) out[n++] = *p++;
    out[n] = '\0';
    return true;
}

static bool json_extract_num(const char* obj, const char* key, float* out) {
    char pat[48];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* p = strstr(obj, pat);
    if (!p) return false;
    p = strchr(p + strlen(pat), ':');
    if (!p) return false;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    float v = 0.0f;
    if (!sb_parse_float(p, &v)) return false;
    *out = v;
    return true;
}

/* "key": [x, y] within the object's first {...} level (as a spin's pivot is read). */
static bool json_extract_vec2(const char* obj, const char* key, float out[2]) {
    char pat[40];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* pv = strstr(obj, pat);
    const char* lb = pv ? strchr(pv, '[') : NULL;
    const char* end = strchr(obj, '}');
    if (!lb || (end && lb > end)) return false;
    float x = 0.0f, y = 0.0f;
    const char* ep = sb_parse_float(lb + 1, &x);
    while (ep && (*ep == ' ' || *ep == '\t')) ep++;
    if (!(ep && *ep == ',' && sb_parse_float(ep + 1, &y))) return false;
    out[0] = x;
    out[1] = y;
    return true;
}

static bool json_extract_bool(const char* obj, const char* key, bool* out) {
    char pat[48];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* p = strstr(obj, pat);
    if (!p) return false;
    p = strchr(p + strlen(pat), ':');
    if (!p) return false;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    if (strncmp(p, "true", 4) == 0) { *out = true; return true; }
    if (strncmp(p, "false", 5) == 0) { *out = false; return true; }
    return false;
}

/* One shape's JSON object into s. Returns false when s cannot hold it as written (an unknown name, more corners
 * than SB_ED_MAX_POLY_PTS, an unknown effect): s then holds the nearest it can. */
static bool parse_shape(const char* item, SbEdShape* s) {
    char tmp[32];
    int idx;
    bool exact = true;
    memset(s, 0, sizeof(*s));
    s->solidity = 1; s->w = 40.0f; s->h = 20.0f;
    if (json_extract_str(item, "kind", tmp, sizeof(tmp))) {
        if ((idx = find_name_idx(tmp, k_kinds, 5)) >= 0) s->kind = (uint8_t)idx; else exact = false;
    }
    if (json_extract_str(item, "solidity", tmp, sizeof(tmp))) {
        if ((idx = find_name_idx(tmp, k_solidity, SB_SOLIDITY_COUNT)) >= 0) s->solidity = (uint8_t)idx; else exact = false;
    }
    if (json_extract_str(item, "texture", tmp, sizeof(tmp))) {
        if ((idx = find_name_idx(tmp, k_textures, 16)) >= 0) s->texture = (uint8_t)idx; else exact = false;
    }
    json_extract_num(item, "x", &s->x);
    json_extract_num(item, "y", &s->y);
    json_extract_num(item, "w", &s->w);
    json_extract_num(item, "h", &s->h);
    json_extract_num(item, "rot", &s->rot_deg);
    s->x = sb_coord(s->x);
    s->y = sb_coord(s->y);
    s->w = sb_clampf(s->w, SB_LOAD_SIZE_MIN, SB_LOAD_SIZE_MAX);
    s->h = sb_clampf(s->h, SB_LOAD_SIZE_MIN, SB_LOAD_SIZE_MAX);
    s->rot_deg = sb_wrap_deg(s->rot_deg);
    json_extract_num(item, "depth", &s->depth);
    if (s->depth < 0.0f) s->depth = 0.0f; /* 0 = the default depth */
    if (s->depth != 0.0f && s->depth < SB_ED_DEPTH_MIN) s->depth = SB_ED_DEPTH_MIN;
    if (s->depth > SB_ED_DEPTH_MAX) s->depth = SB_ED_DEPTH_MAX;
    /* How far in front of (+) or behind (-) the fighters' plane: a backdrop's -20, a portal's face over its rim. */
    json_extract_num(item, "z", &s->z);
    s->z = s->z == s->z ? sb_clampf(s->z, -SB_LOAD_Z_MAX, SB_LOAD_Z_MAX) : 0.0f;
    bool bval = false;
    if (json_extract_bool(item, "ledges", &bval) && bval) s->flags |= SB_SHAPE_LEDGES;
    if (json_extract_bool(item, "mirror", &bval) && bval) s->flags |= SB_SHAPE_MIRROR;
    if (s->kind == 4) {
        const char* pts = strstr(item, "\"points\"");
        if (pts) {
            const char* q = strchr(pts, '[');
            if (q) q++;
            while (q && s->poly_count < SB_ED_MAX_POLY_PTS) {
                const char* lp = strchr(q, '[');
                if (!lp) break;
                float px = 0.0f, py = 0.0f;
                const char* ep = sb_parse_float(lp + 1, &px);
                while (ep && (*ep == ' ' || *ep == '\t')) ep++;
                if (ep && *ep == ',' && sb_parse_float(ep + 1, &py)) {
                    s->poly_pts[s->poly_count][0] = sb_coord(px);
                    s->poly_pts[s->poly_count][1] = sb_coord(py);
                    s->poly_count++;
                }
                const char* rp = strchr(lp, ']');
                if (!rp) break;
                q = rp + 1;
                while (*q == ' ' || *q == '\t') q++;
                if (*q == ']') break;
                if (s->poly_count == SB_ED_MAX_POLY_PTS) exact = false; /* more corners than a shape holds */
            }
        }
        if (s->poly_count < 3u) exact = false;
    }
    const char* bh = strstr(item, "\"behaviour\"");
    if (bh && json_extract_str(bh, "type", tmp, sizeof(tmp)) && find_name_idx(tmp, k_behaviours, SB_BH_COUNT) < 0) exact = false;
    if (bh && json_extract_str(bh, "type", tmp, sizeof(tmp)) && (idx = find_name_idx(tmp, k_behaviours, SB_BH_COUNT)) >= 0) {
        s->behav_kind = (uint8_t)idx;
        float fv = 0.0f;
        if (json_extract_num(bh, "period", &fv)) s->behav_period = (uint16_t)sb_clampf(fv, 0.0f, SB_LOAD_PERIOD_MAX);
        if (s->behav_kind == SB_BH_MOVE) { json_extract_num(bh, "dx", &s->behav_a); json_extract_num(bh, "dy", &s->behav_b); }
        else if (s->behav_kind == SB_BH_SPIN) {
            if (json_extract_bool(bh, "clockwise", &bval)) s->behav_cw = bval ? SB_SPIN_FLAG_CW : 0u;
            if (json_extract_bool(bh, "ease", &bval) && bval) s->behav_cw |= SB_SPIN_FLAG_EASE;
            /* pivot: [x, y] in world units, kept as the offset from the shape's centre (stagedoc.normalize) */
            const char* pv = strstr(bh, "\"pivot\"");
            const char* lb = pv ? strchr(pv, '[') : NULL;
            const char* end = strchr(bh, '}');
            if (lb && (!end || lb < end)) {
                float px = 0.0f, py = 0.0f;
                const char* ep = sb_parse_float(lb + 1, &px);
                while (ep && (*ep == ' ' || *ep == '\t')) ep++;
                if (ep && *ep == ',' && sb_parse_float(ep + 1, &py)) {
                    s->behav_a = px - s->x;
                    s->behav_b = py - s->y;
                } else {
                    exact = false;
                }
            }
            if (!(s->behav_a == s->behav_a) || !(s->behav_b == s->behav_b)) { s->behav_a = 0.0f; s->behav_b = 0.0f; }
            s->behav_a = sb_clampf(s->behav_a, -SB_SPIN_PIVOT_MAX, SB_SPIN_PIVOT_MAX);
            s->behav_b = sb_clampf(s->behav_b, -SB_SPIN_PIVOT_MAX, SB_SPIN_PIVOT_MAX);
        }
        else if (s->behav_kind == SB_BH_BOUNCE) json_extract_num(bh, "power", &s->behav_a);
        else if (s->behav_kind == SB_BH_CONVEYOR) json_extract_num(bh, "speed", &s->behav_a);
        else if (s->behav_kind == SB_BH_CRUMBLE) {
            /* wear: frames of wear to fall (0: the classic crumble); meteor: wear per point of downward hit
             * strength (stagedoc.normalize) */
            json_extract_num(bh, "wear", &s->behav_a);
            json_extract_num(bh, "meteor", &s->behav_b);
            if (!(s->behav_a == s->behav_a)) s->behav_a = 0.0f;
            if (!(s->behav_b == s->behav_b)) s->behav_b = 0.0f;
            s->behav_a = sb_clampf(s->behav_a, 0.0f, SB_WEAR_MAX_FRAMES);
            s->behav_a = (float)(int)s->behav_a;
            s->behav_b = s->behav_a >= 1.0f ? sb_clampf(s->behav_b, 0.0f, SB_WEAR_METEOR_MAX) : 0.0f;
        }
        else if (s->behav_kind == SB_BH_SWING || s->behav_kind == SB_BH_PENDULUM) {
            /* angle: swing either way / starting angle, degrees; length: centre to pivot (stagedoc.normalize) */
            json_extract_num(bh, "angle", &s->behav_a);
            json_extract_num(bh, "length", &s->behav_b);
            s->behav_a = sb_clampf(s->behav_a, -180.0f, 180.0f);
            s->behav_b = sb_clampf(s->behav_b, 0.0f, SB_PEND_MAX_LENGTH);
        }
        else if (s->behav_kind == SB_BH_SEESAW) {
            /* tilt: the stops, degrees either way (0: the default 25; stagedoc.normalize) */
            json_extract_num(bh, "tilt", &s->behav_a);
            if (!(s->behav_a == s->behav_a)) s->behav_a = 0.0f;
            s->behav_a = sb_clampf(s->behav_a, 0.0f, SB_SEESAW_MAX_TILT);
        }
        else if (s->behav_kind == SB_BH_LOOP) {
            /* width: along the top edge (+ left first); height: down; period: frames a loop (stagedoc.normalize) */
            json_extract_num(bh, "width", &s->behav_a);
            json_extract_num(bh, "height", &s->behav_b);
            if (!(s->behav_a == s->behav_a)) s->behav_a = 0.0f;
            if (!(s->behav_b == s->behav_b)) s->behav_b = 0.0f;
            s->behav_a = sb_clampf(s->behav_a, -SB_LOOP_MAX_SIZE, SB_LOOP_MAX_SIZE);
            s->behav_b = sb_clampf(s->behav_b, -SB_LOOP_MAX_SIZE, SB_LOOP_MAX_SIZE);
        }
        else if (s->behav_kind == SB_BH_CANNON) {
            /* apex: where the shot tops out, world units (kept as the offset from the centre); hold, flight: frames
             * (1..120; 0 the defaults), kept in period as hold | flight << 8 (stagedoc.normalize) */
            float ap[2] = { 0.0f, 0.0f }, hold = 0.0f, flight = 0.0f;
            s->behav_a = 0.0f;
            s->behav_b = 100.0f;
            if (json_extract_vec2(bh, "apex", ap) && ap[0] == ap[0] && ap[1] == ap[1]) {
                s->behav_a = sb_clampf(ap[0] - s->x, -SB_LOAD_BEHAV_MAX, SB_LOAD_BEHAV_MAX);
                s->behav_b = sb_clampf(ap[1] - s->y, -SB_LOAD_BEHAV_MAX, SB_LOAD_BEHAV_MAX);
            }
            json_extract_num(bh, "hold", &hold);
            json_extract_num(bh, "flight", &flight);
            if (!(hold == hold)) hold = 0.0f;
            if (!(flight == flight)) flight = 0.0f;
            s->behav_period = (uint16_t)((uint32_t)sb_clampf(hold, 0.0f, (float)SB_CANNON_MAX_FRAMES) |
                                         ((uint32_t)sb_clampf(flight, 0.0f, (float)SB_CANNON_MAX_FRAMES) << 8));
        }
        else if (s->behav_kind == SB_BH_TOPPLE) {
            /* damage: to topple it (1..999 whole; 0 the default 30); falls: "left" or "right"; period: frames it lies
             * down (stagedoc.normalize) */
            json_extract_num(bh, "damage", &s->behav_a);
            if (!(s->behav_a == s->behav_a)) s->behav_a = 0.0f;
            s->behav_a = (float)(int)sb_clampf(s->behav_a, 0.0f, SB_TOPPLE_MAX_DAMAGE);
            s->behav_b = 0.0f;
            s->behav_cw = (json_extract_str(bh, "falls", tmp, sizeof(tmp)) && strcmp(tmp, "right") == 0)
                              ? SB_TOPPLE_FLAG_RIGHT : 0u;
        }
        else if (s->behav_kind == SB_BH_SAND) {
            /* pit: which pit (0 or 1) the segment belongs to (stagedoc.normalize) */
            json_extract_num(bh, "pit", &s->behav_a);
            if (!(s->behav_a == s->behav_a)) s->behav_a = 0.0f;
            s->behav_a = (float)(int)(sb_clampf(s->behav_a, 0.0f, (float)(SB_MAX_SANDS - 1u)) + 0.5f);
            s->behav_b = 0.0f;
            s->behav_cw = 0u;
        }
        else if (s->behav_kind == SB_BH_BUMPER) {
            /* up: launches straight up (a plunger pad), not away from it (stagedoc.normalize) */
            s->behav_a = s->behav_b = 0.0f;
            s->behav_cw = (json_extract_bool(bh, "up", &bval) && bval) ? SB_BUMPER_FLAG_UP : 0u;
        }
        else if (s->behav_kind == SB_BH_CRATER) {
            /* switch: this shape is the field's switch, not a segment (stagedoc.normalize) */
            s->behav_a = s->behav_b = 0.0f;
            s->behav_cw = (json_extract_bool(bh, "switch", &bval) && bval) ? SB_CRATER_FLAG_SWITCH : 0u;
        }
        else if (s->behav_kind == SB_BH_VINE || s->behav_kind == SB_BH_LOG || s->behav_kind == SB_BH_ORB) {
            s->behav_a = s->behav_b = 0.0f; /* nothing to set: it hangs from its top edge, as long as it is tall */
            s->behav_cw = 0u;
        }
        else if (s->behav_kind == SB_BH_PORTAL) {
            /* pair: which pair (0..7); mirror: comes out mirrored along its mouth; exit: sends nobody
             * (stagedoc.normalize) */
            json_extract_num(bh, "pair", &s->behav_a);
            if (!(s->behav_a == s->behav_a)) s->behav_a = 0.0f;
            s->behav_a = (float)(int)(sb_clampf(s->behav_a, 0.0f, (float)(SB_PORTAL_MAX_PAIRS - 1u)) + 0.5f);
            s->behav_b = 0.0f;
            s->behav_cw = 0u;
            if (json_extract_bool(bh, "mirror", &bval) && bval) s->behav_cw |= SB_PORTAL_FLAG_MIRROR;
            if (json_extract_bool(bh, "exit", &bval) && bval) s->behav_cw |= SB_PORTAL_FLAG_EXIT;
        }
        else if (s->behav_kind == SB_BH_BRIDGE) {
            /* chain: which bridge (0 or 1) the plank belongs to (stagedoc.normalize) */
            json_extract_num(bh, "chain", &s->behav_a);
            if (!(s->behav_a == s->behav_a)) s->behav_a = 0.0f;
            s->behav_a = (float)(int)(sb_clampf(s->behav_a, 0.0f, (float)(SB_MAX_BRIDGES - 1u)) + 0.5f);
        }
        s->behav_a = sb_clampf(s->behav_a, -SB_LOAD_BEHAV_MAX, SB_LOAD_BEHAV_MAX);
        s->behav_b = sb_clampf(s->behav_b, -SB_LOAD_BEHAV_MAX, SB_LOAD_BEHAV_MAX);
    }
    float bk = 0.0f;
    if (json_extract_num(item, "baked", &bk) && bk >= 0.0f && bk < (float)SB_ED_MAX_SHAPES) s->baked = (uint8_t)(bk + 1.5f);
    return exact;
}

static void parse_object(const char* item, SbEdObject* o) {
    char tmp[32];
    int idx;
    memset(o, 0, sizeof(*o));
    if (json_extract_str(item, "kind", tmp, sizeof(tmp)) && strcmp(tmp, "item") == 0) o->kind = SB_OBJ_ITEM;
    if (json_extract_str(item, "item", tmp, sizeof(tmp)) && (idx = find_name_idx(tmp, k_items, SB_ED_MAX_ITEMS)) >= 0) o->item_kind = (uint8_t)idx;
    float resp = 10.0f;
    if (json_extract_num(item, "respawn", &resp)) o->period = (uint16_t)(sb_clampf(resp, 0.0f, SB_LOAD_RESPAWN_MAX) * 60.0f + 0.5f);
    json_extract_num(item, "x", &o->x);
    json_extract_num(item, "y", &o->y);
    o->x = sb_coord(o->x);
    o->y = sb_coord(o->y);
}

/* Whether a loaded shape can go into the game. A polygon must be one the editors and the baker accept: 3 or more
 * corners, no crossing edges (commit_polygon_draft, stagedoc._polygon) and some area. A hand-edited file can hold
 * any outline, and a crossing or flat one would reach the game's collision as a loop that runs over itself. */
static bool sb_load_shape_ok(const SbEdShape* s) {
    if (s->kind != 4u) return true;
    if (s->poly_count < 3u || s->poly_count > SB_ED_MAX_POLY_PTS) return false;
    if (sb_poly_crosses((const float (*)[2])s->poly_pts, s->poly_count)) return false;
    float area = 0.0f;
    for (uint8_t i = 0; i < s->poly_count; i++) {
        const float* a = s->poly_pts[i];
        const float* b = s->poly_pts[(i + 1u) % s->poly_count];
        area += a[0] * b[1] - b[0] * a[1];
    }
    return fabsf(area) * 0.5f >= SB_LOAD_POLY_AREA_MIN;
}

int sb_editor_load_json(SbEditor* ed, const char* path) {
    if (!ed || !path) return -1;
    SB_FILE* f = sb_fopen(path, "rb");
    if (!f) return -1;
    char buf[32768];
    size_t nread = sb_fread(buf, 1, sizeof(buf) - 1, f);
    sb_fclose(f);
    buf[nread] = '\0';

    char name[24] = "InGame Stage";
    json_extract_str(buf, "name", name, sizeof(name));
    sb_editor_init(ed, name);
    char tmp[32];
    int idx;
    if (json_extract_str(buf, "host", tmp, sizeof(tmp)) && (idx = find_name_idx(tmp, k_hosts, SB_HOST_COUNT)) >= 0) ed->doc.host = (uint8_t)idx;
    if (json_extract_str(buf, "music", tmp, sizeof(tmp)) && (idx = find_name_idx(tmp, k_music, 12)) >= 0) ed->doc.music = (uint8_t)idx;
    if (json_extract_str(buf, "light", tmp, sizeof(tmp)) && (idx = find_name_idx(tmp, k_lights, 8)) >= 0) ed->doc.light = (uint8_t)idx;
    bool tc = true;
    if (json_extract_bool(buf, "title_card", &tc)) ed->doc.title_card = tc ? 1u : 0u;
    json_extract_str(buf, "bake_id", ed->layer_bake_id, sizeof(ed->layer_bake_id));

    const char* shapes_sec = strstr(buf, "\"shapes\"");
    const char* props_sec = strstr(buf, "\"props\"");
    const char* objs_sec = strstr(buf, "\"objects\"");

    if (shapes_sec) {
        ed->doc.shape_count = 0;
        const char* end = props_sec ? props_sec : (objs_sec ? objs_sec : buf + nread);
        const char* cur = strchr(shapes_sec, '[');
        while (cur && cur < end && ed->doc.shape_count < SB_ED_MAX_SHAPES) {
            const char* ob = strchr(cur, '{');
            if (!ob || ob >= end) break;
            int depth = 0;
            const char* p = ob;
            while (p < end && *p) {
                if (*p == '{') depth++;
                else if (*p == '}') { if (--depth == 0) break; }
                p++;
            }
            if (depth != 0 || p >= end) break;
            char item[768];
            size_t ilen = (size_t)(p - ob + 1);
            if (ilen >= sizeof(item)) ilen = sizeof(item) - 1;
            memcpy(item, ob, ilen);
            item[ilen] = '\0';

            SbEdShape* s = &ed->doc.shapes[ed->doc.shape_count++];
            (void)parse_shape(item, s);
            if (!sb_load_shape_ok(s)) {
                memset(s, 0, sizeof(*s));
                ed->doc.shape_count--; /* a shape no editor or baker makes: left out, the same on every game */
            }
            cur = p + 1;
        }
    }

    if (props_sec) {
        ed->doc.prop_count = 0;
        const char* end = objs_sec ? objs_sec : buf + nread;
        const char* cur = strchr(props_sec, '[');
        while (cur && cur < end && ed->doc.prop_count < SB_ED_MAX_PROPS) {
            const char* ob = strchr(cur, '{');
            if (!ob || ob >= end) break;
            const char* cl = strchr(ob, '}');
            if (!cl || cl >= end) break;
            char item[256];
            size_t ilen = (size_t)(cl - ob + 1);
            if (ilen >= sizeof(item)) ilen = sizeof(item) - 1;
            memcpy(item, ob, ilen);
            item[ilen] = '\0';
            SbEdProp* pr = &ed->doc.props[ed->doc.prop_count++];
            memset(pr, 0, sizeof(*pr));
            pr->scale = 1.0f;
            if (json_extract_str(item, "kind", tmp, sizeof(tmp)) && (idx = find_name_idx(tmp, k_props, 8)) >= 0) pr->kind = (uint8_t)idx;
            bool bval = false;
            if (json_extract_bool(item, "solid", &bval)) pr->solid = bval ? 1u : 0u;
            json_extract_num(item, "x", &pr->x);
            json_extract_num(item, "y", &pr->y);
            json_extract_num(item, "scale", &pr->scale);
            json_extract_num(item, "rot", &pr->rot_deg);
            pr->x = sb_coord(pr->x);
            pr->y = sb_coord(pr->y);
            pr->scale = sb_clampf(pr->scale, SB_LOAD_SCALE_MIN, SB_LOAD_SCALE_MAX);
            pr->rot_deg = sb_wrap_deg(pr->rot_deg);
            cur = cl + 1;
        }
    }

    if (objs_sec) {
        ed->doc.obj_count = 0;
        const char* end = buf + nread;
        const char* cur = strchr(objs_sec, '[');
        while (cur && cur < end && ed->doc.obj_count < SB_ED_MAX_OBJECTS) {
            const char* ob = strchr(cur, '{');
            if (!ob || ob >= end) break;
            const char* cl = strchr(ob, '}');
            if (!cl || cl >= end) break;
            char item[256];
            size_t ilen = (size_t)(cl - ob + 1);
            if (ilen >= sizeof(item)) ilen = sizeof(item) - 1;
            memcpy(item, ob, ilen);
            item[ilen] = '\0';
            parse_object(item, &ed->doc.objects[ed->doc.obj_count++]);
            cur = cl + 1;
        }
    }
    return (int)ed->doc.shape_count;
}

int sb_read_text_file(const char* path, char* buf, uint32_t cap) {
    if (!path || !buf || cap == 0u) return -1;
    buf[0] = '\0';
    SB_FILE* f = sb_fopen(path, "rb");
    if (!f) return -1;
    size_t n = sb_fread(buf, 1, cap - 1u, f);
    sb_fclose(f);
    buf[n] = '\0';
    return (int)n;
}

int sb_remove_file(const char* path) {
    return path ? sb_remove(path) : -1;
}

/* ---- shareable export (.sbstage) ---- */

static uint32_t sb_crc32(const uint8_t* p, uint32_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

static void sb_le16(uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void sb_le32(uint8_t* p, uint32_t v) { sb_le16(p, v & 0xFFFFu); sb_le16(p + 2, v >> 16); }

/* The stage name as a file name: lower case letters and digits, other runs as one '-'. */
static void sb_slug(const char* name, char* out, size_t cap) {
    size_t n = 0;
    bool dash = false;
    for (const char* c = name; *c && n + 1 < cap; c++) {
        char ch = *c;
        if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
        if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) {
            if (dash && n > 0 && n + 2 < cap) out[n++] = '-';
            out[n++] = ch;
            dash = false;
        } else {
            dash = true;
        }
    }
    if (n == 0) {
        const char* d = "stage";
        while (*d && n + 1 < cap) out[n++] = *d++;
    }
    out[n] = '\0';
}

typedef struct SbZipEntry {
    const char* name;
    const uint8_t* data;
    uint32_t size, crc, offset;
} SbZipEntry;

/* A zip with every entry stored (no compression), which any unzip tool and Python's zipfile read. */
static int sb_write_zip(const char* path, SbZipEntry* e, uint32_t count) {
    SB_FILE* f = sb_fopen(path, "wb");
    if (!f) return -1;
    uint8_t h[46];
    uint32_t off = 0;
    int ok = 1;
    for (uint32_t i = 0; i < count && ok; i++) {
        uint32_t nl = (uint32_t)strlen(e[i].name);
        e[i].crc = sb_crc32(e[i].data, e[i].size);
        e[i].offset = off;
        memset(h, 0, 30);
        sb_le32(h, 0x04034B50u);
        sb_le16(h + 4, 20u);          /* version needed: 2.0 */
        sb_le32(h + 14, e[i].crc);
        sb_le32(h + 18, e[i].size);   /* compressed = uncompressed: stored */
        sb_le32(h + 22, e[i].size);
        sb_le16(h + 26, nl);
        ok = sb_fwrite(h, 1, 30, f) == 30 && sb_fwrite(e[i].name, 1, nl, f) == nl &&
             sb_fwrite(e[i].data, 1, e[i].size, f) == e[i].size;
        off += 30u + nl + e[i].size;
    }
    uint32_t cd = off, cd_size = 0;
    for (uint32_t i = 0; i < count && ok; i++) {
        uint32_t nl = (uint32_t)strlen(e[i].name);
        memset(h, 0, 46);
        sb_le32(h, 0x02014B50u);
        sb_le16(h + 4, 20u);
        sb_le16(h + 6, 20u);
        sb_le32(h + 16, e[i].crc);
        sb_le32(h + 20, e[i].size);
        sb_le32(h + 24, e[i].size);
        sb_le16(h + 28, nl);
        sb_le32(h + 42, e[i].offset);
        ok = sb_fwrite(h, 1, 46, f) == 46 && sb_fwrite(e[i].name, 1, nl, f) == nl;
        cd_size += 46u + nl;
    }
    if (ok) {
        memset(h, 0, 22);
        sb_le32(h, 0x06054B50u);
        sb_le16(h + 8, count);
        sb_le16(h + 10, count);
        sb_le32(h + 12, cd_size);
        sb_le32(h + 16, cd);
        ok = sb_fwrite(h, 1, 22, f) == 22;
    }
    sb_fclose(f);
    if (!ok) (void)sb_remove(path);
    return ok ? 0 : -1;
}

/* Whether the stage needs the native module to play as built (behaviours past move and spin, or objects). */
static bool sb_needs_native(const SbEdDoc* d) {
    if (d->obj_count) return true;
    for (uint16_t i = 0; i < d->shape_count; i++) {
        uint8_t k = d->shapes[i].behav_kind;
        if (k != SB_BH_NONE && k != SB_BH_MOVE && k != SB_BH_SPIN && k != SB_BH_SWING) return true;
    }
    return false;
}

#define SB_SBSTAGE_MAX_JSON (256u * 1024u)
static uint8_t s_sbstage_json[SB_SBSTAGE_MAX_JSON];

/* The local date and time for an export's file name: year, month, day, hour, minute. */
#if defined(MU_NATIVE) && defined(_WIN32)
typedef struct { uint16_t year, month, dow, day, hour, minute, second, ms; } SbSystemTime; /* SYSTEMTIME */
void __stdcall GetLocalTime(SbSystemTime* t);
static void sb_local_time(int out[5]) {
    SbSystemTime t;
    GetLocalTime(&t);
    out[0] = t.year; out[1] = t.month; out[2] = t.day; out[3] = t.hour; out[4] = t.minute;
}
#elif defined(MU_NATIVE)
typedef struct { int sec, min, hour, mday, mon, year, wday, yday, isdst; long gmtoff; const char* zone; } SbTm; /* glibc */
long sb_crt_time(long* t) __asm__("time");
SbTm* sb_crt_localtime_r(const long* t, SbTm* out) __asm__("localtime_r");
static void sb_local_time(int out[5]) {
    long now = sb_crt_time(NULL);
    SbTm tm;
    memset(&tm, 0, sizeof(tm));
    if (!sb_crt_localtime_r(&now, &tm)) tm.year = 70, tm.mday = 1;
    out[0] = tm.year + 1900; out[1] = tm.mon + 1; out[2] = tm.mday; out[3] = tm.hour; out[4] = tm.min;
}
#else
#include <time.h>
static void sb_local_time(int out[5]) {
    time_t now = time(NULL);
    struct tm* tm = localtime(&now);
    if (!tm) { out[0] = 1970; out[1] = 1; out[2] = 1; out[3] = 0; out[4] = 0; return; }
    out[0] = tm->tm_year + 1900; out[1] = tm->tm_mon + 1; out[2] = tm->tm_mday; out[3] = tm->tm_hour; out[4] = tm->tm_min;
}
#endif

static bool sb_file_exists(const char* path) {
    SB_FILE* f = sb_fopen(path, "rb");
    if (!f) return false;
    sb_fclose(f);
    return true;
}

/* Whether the stage has a name of the player's own (Stage Settings, Name), not the editor's default: then an export
 * is named after it. */
bool sb_editor_export_named(const SbEditor* ed) {
    if (!ed) return false;
    const char* n = ed->doc.name;
    bool any = false;
    for (const char* c = n; *c; c++) any |= (*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9');
    return any && strcmp(n, "Stage Builder") != 0 && strcmp(n, "Custom stage") != 0;
}

/* A stage with a name of its own exports to <slug>.sbstage (My Stage: my-stage.sbstage), replacing that file, so
 * exporting it again updates it. Otherwise each export gets its own file, <date>_<time>_<slug>.sbstage
 * (2026_12_09_14_55_stage-builder.sbstage), so it never overwrites an earlier one; a second export in the same minute
 * gets _2, _3, ... */
int sb_editor_export_sbstage(const SbEditor* ed, const char* dir, char* out_path, uint32_t cap) {
    if (!ed || !dir) return -1;
    char slug[64], base[96], path[512], tmp[512];
    sb_slug(ed->doc.name, slug, sizeof(slug));
    if (sb_editor_export_named(ed)) {
        if (snprintf(base, sizeof(base), "%s", slug) >= (int)sizeof(base)) return -1;
        if (snprintf(path, sizeof(path), "%s/%s.sbstage", dir, base) >= (int)sizeof(path)) return -1;
    } else {
        int when[5];
        sb_local_time(when);
        for (int i = 0; i < 5; i++) when[i] = when[i] < 0 ? 0 : when[i] % (i ? 100 : 10000);
        if (snprintf(base, sizeof(base), "%04d_%02d_%02d_%02d_%02d_%s", when[0], when[1], when[2], when[3], when[4],
                     slug) >= (int)sizeof(base))
            return -1;
        if (snprintf(path, sizeof(path), "%s/%s.sbstage", dir, base) >= (int)sizeof(path)) return -1;
        for (int n = 2; sb_file_exists(path); n++) {
            if (n > 99) return -1;
            if (snprintf(path, sizeof(path), "%s/%s_%d.sbstage", dir, base, n) >= (int)sizeof(path)) return -1;
        }
    }
    if (snprintf(tmp, sizeof(tmp), "%s/%s.stage.json.tmp", dir, base) >= (int)sizeof(tmp)) return -1;
    sb_make_parent_dirs(path);
    if (save_json_to(ed, tmp) != 0) return -1;
    SB_FILE* f = sb_fopen(tmp, "rb");
    if (!f) return -1;
    size_t n = sb_fread(s_sbstage_json, 1, SB_SBSTAGE_MAX_JSON, f);
    sb_fclose(f);
    (void)sb_remove(tmp);
    if (n == 0 || n >= SB_SBSTAGE_MAX_JSON) return -1;

    char name[64];
    size_t k = 0;
    for (const char* c = ed->doc.name; *c && k + 1 < sizeof(name); c++) {
        if (*c == '"' || *c == '\\' || (unsigned char)*c < 0x20) continue; /* JSON-safe */
        name[k++] = *c;
    }
    name[k] = '\0';
    char meta[512];
    int mn = snprintf(meta, sizeof(meta),
                      "{\n  \"format\": \"sbstage\",\n  \"format_version\": %d,\n  \"name\": \"%s\",\n"
                      "  \"host\": \"%s\",\n  \"needs_native\": %s,\n  \"made_with\": \"in-game editor\"\n}\n",
                      SB_SBSTAGE_FORMAT_VERSION, name, k_hosts[ed->doc.host % SB_HOST_COUNT],
                      sb_needs_native(&ed->doc) ? "true" : "false");
    if (mn <= 0 || mn >= (int)sizeof(meta)) return -1;

    SbZipEntry e[2] = {
        { "stage.json", s_sbstage_json, (uint32_t)n, 0, 0 },
        { "meta.json", (const uint8_t*)meta, (uint32_t)mn, 0, 0 },
    };
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int)sizeof(tmp)) return -1;
    if (sb_write_zip(tmp, e, 2) != 0) return -1;
#ifdef _WIN32
    (void)sb_remove(path);
#endif
    if (sb_rename(tmp, path) != 0) {
        (void)sb_remove(tmp);
        return -1;
    }
    if (out_path && cap) snprintf(out_path, cap, "%s", path);
    return 0;
}

/* ---- import (.sbstage) ---- */

/* Directory listing. Native builds reach the C runtime by symbol name (the decomp's MSL has no dirent): the fork
 * builds the game library for x86-64 Linux (glibc) and 64-bit Windows only, so the two layouts are fixed. */
#if defined(MU_NATIVE) && defined(_WIN32)
typedef struct { uint32_t attrs; uint32_t times[6]; uint32_t size_hi, size_lo, r0, r1; char name[260]; char alt[14];
                 uint32_t pad[3]; } SbFindData; /* WIN32_FIND_DATAA */
void* __stdcall FindFirstFileA(const char* pattern, SbFindData* data);
int __stdcall FindNextFileA(void* h, SbFindData* data);
int __stdcall FindClose(void* h);
#define SB_INVALID_HANDLE ((void*)(intptr_t)-1)
#elif defined(MU_NATIVE)
typedef struct { uint64_t ino; int64_t off; uint16_t reclen; uint8_t type; char name[256]; } SbDirent; /* glibc x86-64 */
void* sb_crt_opendir(const char* path) __asm__("opendir");
SbDirent* sb_crt_readdir(void* d) __asm__("readdir");
int sb_crt_closedir(void* d) __asm__("closedir");
#elif defined(_WIN32)
#include <windows.h>
#else
#include <dirent.h>
#endif

static bool sb_is_sbstage_name(const char* n) {
    size_t len = strlen(n);
    if (len <= 8u || n[0] == '.') return false;
    const char* e = n + len - 8u;
    const char* want = ".sbstage";
    for (unsigned i = 0; i < 8u; i++) {
        char c = e[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c != want[i]) return false;
    }
    return true;
}

static void sb_add_name(char (*names)[SB_IMPORT_NAME], uint32_t* n, uint32_t max, const char* name) {
    if (*n >= max || !sb_is_sbstage_name(name) || strlen(name) >= SB_IMPORT_NAME) return; /* too long to name back */
    uint32_t at = *n;
    while (at > 0u && strcmp(names[at - 1u], name) > 0) { /* sorted insert */
        memcpy(names[at], names[at - 1u], SB_IMPORT_NAME);
        at--;
    }
    snprintf(names[at], SB_IMPORT_NAME, "%s", name);
    (*n)++;
}

uint32_t sb_list_sbstage(const char* dir, char (*names)[SB_IMPORT_NAME], uint32_t max) {
    uint32_t n = 0;
    if (!dir || !names || !max) return 0;
#if defined(_WIN32)
    char pattern[512];
    if (snprintf(pattern, sizeof(pattern), "%s/*.sbstage", dir) >= (int)sizeof(pattern)) return 0;
#if defined(MU_NATIVE)
    SbFindData fd;
    void* h = FindFirstFileA(pattern, &fd);
    if (h == SB_INVALID_HANDLE) return 0;
    do {
        if (!(fd.attrs & 0x10u)) sb_add_name(names, &n, max, fd.name);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) sb_add_name(names, &n, max, fd.cFileName);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#endif
#elif defined(MU_NATIVE)
    void* d = sb_crt_opendir(dir);
    if (!d) return 0;
    for (SbDirent* e; (e = sb_crt_readdir(d)) != NULL;) sb_add_name(names, &n, max, e->name);
    sb_crt_closedir(d);
#else
    DIR* d = opendir(dir);
    if (!d) return 0;
    for (struct dirent* e; (e = readdir(d)) != NULL;) sb_add_name(names, &n, max, e->d_name);
    closedir(d);
#endif
    return n;
}

static uint32_t sb_rd16(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8); }
static uint32_t sb_rd32(const uint8_t* p) { return sb_rd16(p) | (sb_rd16(p + 2) << 16); }

#define SB_IMPORT_MAX_FILE (2u * 1024u * 1024u) /* preview.png included; sbstage.py allows 8 MB, the game reads 2 */
/* On the heap, taken at the first import and kept: 2 MB of statics pushed the Linux image past the GX window
 * (game-linux-layout.ld). It only holds the file being read, never anything GX draws from. */
static uint8_t* s_import_buf;

static int import_fail(char* err, uint32_t cap, const char* why) {
    if (err && cap) snprintf(err, cap, "%s", why);
    return -1;
}

int sb_editor_import_sbstage(SbEditor* ed, const char* path, char* err, uint32_t cap) {
    if (err && cap) err[0] = '\0';
    if (!ed || !path) return import_fail(err, cap, "no file");
    if (!s_import_buf) s_import_buf = (uint8_t*)sb_crt_malloc(SB_IMPORT_MAX_FILE);
    if (!s_import_buf) return import_fail(err, cap, "out of memory");
    SB_FILE* f = sb_fopen(path, "rb");
    if (!f) return import_fail(err, cap, "cannot open it");
    size_t n = sb_fread(s_import_buf, 1, SB_IMPORT_MAX_FILE, f);
    sb_fclose(f);
    if (n < 22u || n >= SB_IMPORT_MAX_FILE) return import_fail(err, cap, n < 22u ? "not a .sbstage" : "too big");
    const uint8_t* b = s_import_buf;
    if (sb_rd32(b) != 0x04034b50u) return import_fail(err, cap, "not a .sbstage");

    /* End of central directory: the last 22 bytes (the export writes no comment), else search back a little. */
    size_t eocd = n - 22u, stop = n > 22u + 1024u ? n - 22u - 1024u : 0u;
    while (sb_rd32(b + eocd) != 0x06054b50u) {
        if (eocd == stop) return import_fail(err, cap, "damaged file");
        eocd--;
    }
    uint32_t count = sb_rd16(b + eocd + 10), cd_size = sb_rd32(b + eocd + 12), cd_off = sb_rd32(b + eocd + 16);
    if (count == 0u || count > 3u || (size_t)cd_off + cd_size > eocd) return import_fail(err, cap, "damaged file");

    const uint8_t* json = NULL;
    uint32_t json_len = 0;
    const uint8_t* meta = NULL;
    uint32_t meta_len = 0;
    size_t at = cd_off;
    uint8_t seen = 0;
    for (uint32_t i = 0; i < count; i++) {
        if (at + 46u > eocd || sb_rd32(b + at) != 0x02014b50u) return import_fail(err, cap, "damaged file");
        uint32_t method = sb_rd16(b + at + 10), flags = sb_rd16(b + at + 8), crc = sb_rd32(b + at + 16);
        uint32_t csize = sb_rd32(b + at + 20), usize = sb_rd32(b + at + 24);
        uint32_t nlen = sb_rd16(b + at + 28), xlen = sb_rd16(b + at + 30), clen = sb_rd16(b + at + 32);
        uint32_t loff = sb_rd32(b + at + 42);
        if (at + 46u + nlen > eocd || nlen == 0u || nlen > 32u) return import_fail(err, cap, "damaged file");
        char name[33];
        memcpy(name, b + at + 46u, nlen);
        name[nlen] = '\0';
        bool is_json = strcmp(name, "stage.json") == 0, is_meta = strcmp(name, "meta.json") == 0;
        bool is_preview = strcmp(name, "preview.png") == 0;
        if (!is_json && !is_meta && !is_preview) return import_fail(err, cap, "unexpected file in it");
        /* Each file once: with two stage.json entries, a reader that takes the first and one that takes the last
         * would see two different stages (the online key is the first's). */
        uint8_t bit = is_json ? 1u : is_meta ? 2u : 4u;
        if (seen & bit) return import_fail(err, cap, "a file in it twice");
        seen |= bit;
        if (flags & 1u) return import_fail(err, cap, "encrypted");
        if (method != 0u || csize != usize) return import_fail(err, cap, "compressed: re-save it");
        if ((size_t)loff + 30u > cd_off || sb_rd32(b + loff) != 0x04034b50u) return import_fail(err, cap, "damaged file");
        size_t data = loff + 30u + sb_rd16(b + loff + 26) + sb_rd16(b + loff + 28);
        if (data + usize > cd_off) return import_fail(err, cap, "damaged file");
        if ((is_json || is_meta) && sb_crc32(b + data, usize) != crc) return import_fail(err, cap, "damaged file");
        if (is_json) { json = b + data; json_len = usize; }
        if (is_meta) { meta = b + data; meta_len = usize; }
        at += 46u + nlen + xlen + clen;
    }
    if (!json || !meta) return import_fail(err, cap, "not a .sbstage");
    if (json_len == 0u || json_len > SB_IMPORT_MAX_JSON) return import_fail(err, cap, "stage too big");

    char mbuf[1024];
    uint32_t ml = meta_len < sizeof(mbuf) - 1u ? meta_len : (uint32_t)sizeof(mbuf) - 1u;
    memcpy(mbuf, meta, ml);
    mbuf[ml] = '\0';
    char fmt[16];
    float ver = 0.0f;
    if (!json_extract_str(mbuf, "format", fmt, sizeof(fmt)) || strcmp(fmt, "sbstage") != 0)
        return import_fail(err, cap, "not a .sbstage");
    if (!json_extract_num(mbuf, "format_version", &ver) || ver < 1.0f) return import_fail(err, cap, "not a .sbstage");
    if (ver > (float)SB_SBSTAGE_FORMAT_VERSION + 0.5f) return import_fail(err, cap, "made by a newer version");

    /* sb_editor_load_json reads a file: write stage.json beside the editor's own, then load it. */
    char tmp[256];
    snprintf(tmp, sizeof(tmp), "%s.import", SB_INGAME_STAGE);
    sb_make_parent_dirs(tmp);
    SB_FILE* o = sb_fopen(tmp, "wb");
    if (!o) return import_fail(err, cap, "cannot write Mods");
    size_t w = sb_fwrite(json, 1, json_len, o);
    sb_fclose(o);
    if (w != json_len) { (void)sb_remove(tmp); return import_fail(err, cap, "cannot write Mods"); }

    /* Keep who is editing where; the stage, undo history and baked-shape state start over, as on load. */
    SbPlayerState players[SB_ED_MAX_PLAYERS];
    memcpy(players, ed->players, sizeof(players));
    bool active = ed->active;
    int r = sb_editor_load_json(ed, tmp);
    (void)sb_remove(tmp);
    memcpy(ed->players, players, sizeof(players));
    ed->active = active;
    clear_all_selections(ed);
    for (uint8_t p = 0; p < SB_ED_MAX_PLAYERS; p++) ed->players[p].menu_page = SB_MENU_NONE;
    if (r < 0) return import_fail(err, cap, "unreadable stage");
    ed->layer_bake_id[0] = '\0';
    for (uint16_t i = 0; i < ed->doc.shape_count; i++) ed->doc.shapes[i].baked = 0; /* nothing of it is baked */
    return 0;
}

/* ---- the baked stage's shapes ---- */

static bool near2(float a, float b) { return fabsf(a - b) <= 0.011f; } /* the layer file keeps two decimals */

static bool same_shape(const SbEdShape* a, const SbEdShape* b) {
    if (a->kind != b->kind || a->solidity != b->solidity || a->texture != b->texture || a->flags != b->flags) return false;
    if (a->behav_kind != b->behav_kind || a->behav_cw != b->behav_cw || a->behav_period != b->behav_period) return false;
    if (!near2(a->x, b->x) || !near2(a->y, b->y) || !near2(a->depth, b->depth)) return false;
    if (!near2(a->behav_a, b->behav_a) || !near2(a->behav_b, b->behav_b)) return false;
    float t = fmodf(a->rot_deg - b->rot_deg, 360.0f);
    if (t < 0.0f) t += 360.0f;
    if (t > 0.011f && t < 359.989f) return false;
    if (a->kind == 4u) {
        if (a->poly_count != b->poly_count) return false;
        for (uint8_t k = 0; k < a->poly_count && k < SB_ED_MAX_POLY_PTS; k++)
            if (!near2(a->poly_pts[k][0], b->poly_pts[k][0]) || !near2(a->poly_pts[k][1], b->poly_pts[k][1])) return false;
        return true;
    }
    return near2(a->w, b->w) && near2(a->h, b->h);
}

bool sb_editor_shape_pristine(const SbEditor* ed, uint16_t i) {
    if (!ed || i >= ed->doc.shape_count) return false;
    const SbEdShape* s = &ed->doc.shapes[i];
    if (!s->baked || s->baked > ed->baked_count || !ed->baked_ok[s->baked - 1u]) return false;
    /* a pendulum moves by what happens in the match: the live pool always draws it, never the baked copy */
    if (s->behav_kind == SB_BH_PENDULUM || s->behav_kind == SB_BH_SEESAW || s->behav_kind == SB_BH_BRIDGE ||
        s->behav_kind == SB_BH_LOOP || s->behav_kind == SB_BH_TOPPLE || s->behav_kind == SB_BH_PORTAL ||
        s->behav_kind == SB_BH_VINE || s->behav_kind == SB_BH_LOG || s->behav_kind == SB_BH_SAND ||
        s->behav_kind == SB_BH_CRATER || s->behav_kind == SB_BH_BUMPER || s->behav_kind == SB_BH_ORB) return false; /* a loop is never baked as it moves */
    /* nor a worn crumble: it darkens and falls without collision, which only the pool can draw */
    if (s->behav_kind == SB_BH_CRUMBLE && s->behav_a >= 1.0f) return false;
    /* the first shape carrying this tag is the baked one; a copy (pasted, mirrored) is a new shape */
    for (uint16_t j = 0; j < i; j++) if (ed->doc.shapes[j].baked == s->baked) return false;
    return same_shape(s, &ed->baked[s->baked - 1u]);
}

bool sb_editor_baked_shown(const SbEditor* ed, uint16_t b) {
    if (!ed || b >= ed->baked_count) return false;
    if (!ed->baked_ok[b]) return true; /* never in the editor: always as baked */
    for (uint16_t i = 0; i < ed->doc.shape_count; i++)
        if (ed->doc.shapes[i].baked == b + 1u) return sb_editor_shape_pristine(ed, i);
    return false; /* deleted */
}

/* The n-th [a, b, c] triple of integers after key (bake_map), or false. */
static bool json_int_triples(const char* buf, const char* key, int16_t (*out)[3], uint16_t cap, uint16_t* n) {
    char pat[48];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* p = strstr(buf, pat);
    *n = 0;
    if (!p) return false;
    p = strchr(p + strlen(pat), '[');
    if (!p) return false;
    p++;
    while (*n < cap) {
        while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == ',') p++;
        if (*p != '[') break;
        p++;
        for (int k = 0; k < 3; k++) {
            float v = 0.0f;
            while (*p == ' ' || *p == ',') p++;
            const char* e = sb_parse_float(p, &v);
            if (!e) return false;
            out[*n][k] = (int16_t)(v < 0.0f ? -1 : (int)(v + 0.5f));
            p = e;
        }
        p = strchr(p, ']');
        if (!p) return false;
        p++;
        (*n)++;
    }
    return true;
}

int sb_editor_load_baked(SbEditor* ed, const char* path) {
    if (!ed || !path) return -1;
    ed->baked_count = 0;
    ed->bake_id[0] = '\0';
    SB_FILE* f = sb_fopen(path, "rb");
    if (!f) return -1;
    static char buf[65536];
    size_t nread = sb_fread(buf, 1, sizeof(buf) - 1, f);
    sb_fclose(f);
    buf[nread] = '\0';
    if (nread >= sizeof(buf) - 1) return -1; /* too big to read whole */
    char id[32] = "";
    if (!json_extract_str(buf, "bake_id", id, sizeof(id)) || !id[0]) return -1;
    float fv = 0.0f;
    if (json_extract_num(buf, "bake_static", &fv)) ed->baked_static = (uint16_t)sb_clampf(fv, 0.0f, 65535.0f);
    if (json_extract_num(buf, "bake_movers", &fv)) ed->baked_movers = (uint16_t)sb_clampf(fv, 0.0f, 65535.0f);
    uint16_t nmap = 0;
    if (!json_int_triples(buf, "bake_map", ed->baked_ref, SB_ED_MAX_SHAPES, &nmap)) return -1;
    const char* sec = strstr(buf, "\"shapes\"");
    if (!sec) return -1;
    const char* cur = strchr(sec, '[');
    uint16_t n = 0;
    while (cur && *cur) {
        const char* ob = cur + 1;
        while (*ob == ' ' || *ob == '\t' || *ob == '\n' || *ob == '\r' || *ob == ',') ob++;
        if (*ob != '{') break; /* the end of the list */
        int depth = 0;
        const char* p = ob;
        while (*p) {
            if (*p == '{') depth++;
            else if (*p == '}') { if (--depth == 0) break; }
            p++;
        }
        if (depth != 0) return -1;
        if (n >= SB_ED_MAX_SHAPES) return -1; /* more than the editor holds: leave the baked stage alone */
        char item[2048];
        size_t ilen = (size_t)(p - ob + 1);
        bool fits = ilen < sizeof(item);
        if (!fits) ilen = sizeof(item) - 1;
        memcpy(item, ob, ilen);
        item[ilen] = '\0';
        ed->baked_ok[n] = parse_shape(item, &ed->baked[n]) && fits;
        ed->baked[n].baked = (uint8_t)(n + 1u);
        n++;
        cur = p;
    }
    if (n != nmap) return -1;
    ed->baked_obj_count = 0;
    const char* osec = strstr(buf, "\"objects\"");
    const char* oc = osec ? strchr(osec, '[') : NULL;
    while (oc && ed->baked_obj_count < SB_ED_MAX_OBJECTS) {
        const char* ob = strchr(oc, '{');
        const char* close = strchr(oc, ']');
        if (!ob || (close && close < ob)) break;
        const char* cl = strchr(ob, '}');
        if (!cl) break;
        char item[256];
        size_t ilen = (size_t)(cl - ob + 1);
        if (ilen >= sizeof(item)) ilen = sizeof(item) - 1;
        memcpy(item, ob, ilen);
        item[ilen] = '\0';
        parse_object(item, &ed->baked_objects[ed->baked_obj_count++]);
        oc = cl + 1;
    }
    memcpy(ed->bake_id, id, sizeof(ed->bake_id));
    memset(ed->baked_name, 0, sizeof(ed->baked_name));
    json_extract_str(buf, "name", ed->baked_name, sizeof(ed->baked_name));
    bool tc = true;
    json_extract_bool(buf, "title_card", &tc);
    ed->baked_title_card = tc ? 1u : 0u;
    ed->baked_count = n;
    return n;
}

bool sb_editor_adopt_baked(SbEditor* ed) {
    if (!ed || !ed->baked_count) return false;
    SbEdDoc* d = &ed->doc;
    if (strcmp(ed->layer_bake_id, ed->bake_id) == 0) {
        /* written for this launch: it holds the baked shapes as they are now (edited, or deleted) */
        for (uint16_t i = 0; i < d->shape_count; i++)
            if (d->shapes[i].baked > ed->baked_count) d->shapes[i].baked = 0;
        return true;
    }
    /* a fresh launch: the layer holds only what the game placed since (any tag is from an older launch) */
    uint16_t nb = 0;
    for (uint16_t b = 0; b < ed->baked_count; b++) nb += ed->baked_ok[b] ? 1u : 0u;
    if ((uint32_t)nb + d->shape_count > SB_ED_MAX_SHAPES) {
        ed->baked_count = 0; /* no room: the baked stage stays as it is */
        for (uint16_t i = 0; i < d->shape_count; i++) d->shapes[i].baked = 0;
        return false;
    }
    for (int i = (int)d->shape_count - 1; i >= 0; i--) {
        d->shapes[i + nb] = d->shapes[i];
        d->shapes[i + nb].baked = 0;
    }
    uint16_t k = 0;
    for (uint16_t b = 0; b < ed->baked_count; b++) if (ed->baked_ok[b]) d->shapes[k++] = ed->baked[b];
    d->shape_count = (uint16_t)(d->shape_count + nb);
    /* its flippers and item spawners too, ahead of the game's own (as many as fit) */
    uint16_t no = ed->baked_obj_count;
    if ((uint32_t)no + d->obj_count > SB_ED_MAX_OBJECTS) no = (uint16_t)(SB_ED_MAX_OBJECTS - d->obj_count);
    for (int i = (int)d->obj_count - 1; i >= 0; i--) d->objects[i + no] = d->objects[i];
    for (uint16_t j = 0; j < no; j++) d->objects[j] = ed->baked_objects[j];
    d->obj_count = (uint16_t)(d->obj_count + no);
    /* the launched stage's name and title card (the editor's table carries them from now on) */
    if (ed->baked_name[0]) memcpy(d->name, ed->baked_name, sizeof(d->name));
    d->title_card = ed->baked_title_card;
    memcpy(ed->layer_bake_id, ed->bake_id, sizeof(ed->layer_bake_id));
    return true;
}

int sb_editor_save_slot(const SbEditor* ed, const char* dir, uint32_t slot) {
    char path[512];
    if (!ed || !dir) return -1;
    snprintf(path, sizeof(path), "%s/slot_%u.json", dir, slot);
    return sb_editor_save_json(ed, path);
}

int sb_editor_load_slot(SbEditor* ed, const char* dir, uint32_t slot) {
    char path[512];
    if (!ed || !dir) return -1;
    snprintf(path, sizeof(path), "%s/slot_%u.json", dir, slot);
    return sb_editor_load_json(ed, path);
}

/* Display names for the HUD (the k_* tables above are the JSON names). */
static const char* const k_tool_names[] = {
    "Box", "Wedge", "Circle", "Slab", "Polygon", "Prop", "Flipper", "Item Spawner", "Item Point"
};
static const char* const k_kind_names[] = { "Box", "Wedge", "Circle", "Slab", "Polygon" };
static const char* const k_solidity_names[] = { "Decoration", "Solid", "Platform", "Solid from above", "Solid from below",
                                                     "Top and bottom" };
static const char* const k_texture_names[] = {
    "Grass", "Dirt", "Stone", "Brick", "Wood", "Metal", "Ice", "Lava",
    "Sand", "Checker", "White", "Water", "Tile", "Grate", "Cloud", "Space"
};
static const char* const k_effect_names[] = { "None", "Move", "Spin", "Crumble", "Bounce", "Conveyor", "Breakable",
                                              "Swing", "Pendulum", "Seesaw", "Bridge", "Cannon", "Loop", "Topple", "Portal", "Vine", "Log", "Sand",
                                              "Crater", "Bumper", "Orb" };
static const char* const k_host_names[SB_HOST_COUNT] = {
    "Battlefield", "Final Dest", "Dream Land", "Yoshi's Story", "Fountain"
};

const char* sb_editor_host_key(unsigned h) { return k_hosts[h % SB_HOST_COUNT]; }
const char* sb_editor_host_label(unsigned h) { return k_host_names[h % SB_HOST_COUNT]; }

static const int k_host_stages[SB_HOST_COUNT] = { 31, 32, 28, 8, 2 };

int sb_editor_host_stage(unsigned h) { return k_host_stages[h % SB_HOST_COUNT]; }

int sb_editor_host_of_stage(int stage) {
    for (int h = 0; h < SB_HOST_COUNT; h++) {
        if (k_host_stages[h] == stage) return h;
    }
    return -1;
}
static const char* const k_music_names[] = {
    "Mute City", "Battlefield", "Final Dest", "Fountain", "Yoshi's Story", "Corneria",
    "Big Blue", "Brinstar", "Peach's Castle", "Great Bay", "Temple", "Rainbow Cruise"
};
static const char* const k_light_names[] = { "Day", "Morning", "Dusk", "Night", "Cave", "Ice", "Toxic", "Inferno" };
static const char* const k_bg_names[] = { "Sky", "Space", "Sunset", "Night", "Host Stage" };

static const char* const k_glyph_names[SB_GLYPH_COUNT] = {
    "", "A", "B", "X", "Y", "Z", "L", "R", "Start", "Stick", "C-Stick",
    "D-Pad Up", "D-Pad Down", "D-Pad Left", "D-Pad Right", "D-Pad Up or Down", "D-Pad Left or Right"
};
static const char* const k_glyph_letters[SB_GLYPH_COUNT] = {
    "", "A", "B", "X", "Y", "Z", "L", "R", "S", "", "C", "", "", "", "", "", ""
};

const char* sb_glyph_name(uint8_t glyph) { return glyph < SB_GLYPH_COUNT ? k_glyph_names[glyph] : ""; }
const char* sb_glyph_letter(uint8_t glyph) { return glyph < SB_GLYPH_COUNT ? k_glyph_letters[glyph] : ""; }

/* The symbols the game's font has as full-width Shift-JIS pairs (lbl_8040C8C0), as Melee Unlocked's sis_text. */
static const struct { char c; uint8_t hi, lo; } k_sis_symbols[] = {
    { '!', 0x81, 0x49 }, { '#', 0x81, 0x94 }, { '$', 0x81, 0x90 }, { '%', 0x81, 0x93 }, { '&', 0x81, 0x95 },
    { '(', 0x81, 0x69 }, { ')', 0x81, 0x6A }, { '*', 0x81, 0x96 }, { '+', 0x81, 0x7B }, { '/', 0x81, 0x5E },
    { ';', 0x81, 0x47 }, { '<', 0x81, 0x83 }, { '=', 0x81, 0x81 }, { '>', 0x81, 0x84 }, { '?', 0x81, 0x48 },
    { '@', 0x81, 0x97 }, { '[', 0x81, 0x6D }, { '\\', 0x81, 0x8F }, { ']', 0x81, 0x6E }, { '^', 0x81, 0x4F },
    { '_', 0x81, 0x51 }, { '{', 0x81, 0x6F }, { '|', 0x81, 0x62 }, { '}', 0x81, 0x70 }, { '~', 0x81, 0x60 },
};
/* The retail encoder's buffer is 128 bytes (less its closing byte); Melee Unlocked's native one holds 8200, so there
 * only its 0x80-character input limit applies (cap is below it). */
#ifdef MU_NATIVE
#define SB_SIS_ENCODED_MAX 0x7FFFFFFFu
#else
#define SB_SIS_ENCODED_MAX 127u
#endif

uint32_t sb_sis_text(char* out, uint32_t cap, const char* in) {
    uint32_t n = 0, enc = 0;
    bool kern = false;
    if (!out || cap == 0u) return 0;
    if (cap > 0x80u) cap = 0x80u; /* the encoder reads at most 0x80 bytes */
    for (; in && *in; in++) {
        unsigned char c = (unsigned char)*in;
        uint8_t pair[2] = { 0, 0 };
        uint32_t len = 1, cost;
        bool begins = c == ' ' || c == '.' || c == ':' || (c >= '0' && c <= '9');
        bool plain = begins || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '"' || c == '\'' ||
                     c == ',' || c == '-';
        if (!plain) {
            size_t i;
            for (i = 0; i < sizeof(k_sis_symbols) / sizeof(k_sis_symbols[0]); i++)
                if ((unsigned char)k_sis_symbols[i].c == c) break;
            if (i < sizeof(k_sis_symbols) / sizeof(k_sis_symbols[0])) {
                pair[0] = k_sis_symbols[i].hi;
                pair[1] = k_sis_symbols[i].lo;
                len = 2;
            } else {
                c = ' '; /* control bytes, other bytes and anything past ASCII */
                begins = true;
            }
        }
        /* What HSD_SisLib_803A67EC writes for it: a space, '.', ':' or a digit starts kerning (5 bytes) unless it
         * is on; anything else ends it (1 byte); then the glyph's 2 bytes. One more byte closes open kerning. */
        cost = (begins ? (kern ? 0u : 5u) : 1u) + 2u;
        if (n + len + 1u > cap || enc + cost + (begins ? 1u : 0u) > SB_SIS_ENCODED_MAX) break;
        if (len == 2u) { out[n++] = (char)pair[0]; out[n++] = (char)pair[1]; }
        else out[n++] = (char)c;
        enc += cost;
        kern = begins;
    }
    out[n] = '\0';
    return n;
}

static void hud_put(SbHud* h, int row, int col, uint8_t g0, uint8_t g1, uint8_t g2, uint8_t combo, const char* fmt, ...) {
    if (row < 0 || row >= SB_HUD_ROWS || col < 0 || col >= SB_HUD_COLS) return;
    SbHudEntry* e = &h->entries[row][col];
    e->glyphs[0] = g0; e->glyphs[1] = g1; e->glyphs[2] = g2;
    e->combo = combo;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(e->label, sizeof(e->label), fmt, ap);
    va_end(ap);
}

#define G(x) SB_GLYPH_##x
#define HOLD 1u
#define ANY 0u

bool sb_editor_hud_layout(const SbEditor* ed, uint8_t local_port, SbHud* h) {
    if (!h) return false;
    memset(h, 0, sizeof(*h));
    if (!ed || local_port >= SB_ED_MAX_PLAYERS || !ed->active) return false;
    const SbPlayerState* pl = &ed->players[local_port];
    unsigned P = (unsigned)(local_port + 1u);
    const char* tool = k_tool_names[pl->tool % SB_TOOL_COUNT];

    if (pl->menu_page == SB_MENU_STAGE) {
        snprintf(h->title, sizeof(h->title), "P%u  Stage Settings", P);
        char shown_name[20]; /* a row is 26 characters: "> Name: " and at most 16 of the name, then ".." */
        if (!ed->doc.name[0]) snprintf(shown_name, sizeof(shown_name), "none");
        else if (strlen(ed->doc.name) <= 16u) snprintf(shown_name, sizeof(shown_name), "%s", ed->doc.name);
        else snprintf(shown_name, sizeof(shown_name), "%.16s..", ed->doc.name);
        const char* vals[SB_STAGE_ROWS] = {
            k_host_names[ed->doc.host % SB_HOST_COUNT], k_music_names[ed->doc.music % 12u],
            k_light_names[ed->doc.light % 8u], k_bg_names[ed->doc.backgrounds[0] % 5u],
            ed->doc.title_card ? "On" : "Off", shown_name,
            sb_editor_export_named(ed) ? "named file" : "dated file"
        };
        static const char* const rows[SB_STAGE_ROWS] = { "Host", "Music", "Light", "Sky", "Title", "Name", "Export" };
        unsigned shown[SB_STAGE_ROWS], count = 0, at = 0;
        for (unsigned r = 0; r < SB_STAGE_ROWS; r++) {
            if (!stage_row_shown(r)) continue;
            if (r == pl->menu_row) at = count;
            shown[count++] = r;
        }
        unsigned first = (at >= SB_HUD_ROWS) ? at - SB_HUD_ROWS + 1u : 0u;
        for (unsigned r = 0; r < SB_HUD_ROWS && first + r < count; r++) {
            unsigned row = shown[first + r];
            hud_put(h, (int)r, 0, 0, 0, 0, ANY, "%s %s: %s", (pl->menu_row == row) ? ">" : " ", rows[row], vals[row]);
        }
        hud_put(h, 0, 1, G(DUPDOWN), 0, 0, ANY, "Pick setting");
        hud_put(h, 1, 1, G(A), 0, 0, ANY, pl->menu_row == SB_STAGE_ROW_EXPORT ? "Export the stage"
                                           : pl->menu_row == SB_STAGE_ROW_NAME ? "Type a name" : "Change it");
        hud_put(h, 2, 1, G(DLEFTRIGHT), 0, 0, ANY, "Other pages");
        hud_put(h, 3, 1, G(B), 0, 0, ANY, "Close menu");
        return true;
    }
    if (pl->menu_page == SB_MENU_NAME) {
        snprintf(h->title, sizeof(h->title), "P%u  Stage name (the exported file's name)", P);
        /* The name with the letter at the cursor in parentheses (the game's text drops brackets), at most 24
         * characters around the cursor; an underscore stands for a space or the place after the last letter. */
        char shown[2 * sizeof(ed->doc.name) + 4];
        size_t k = 0, len = strlen(ed->doc.name);
        for (size_t i = 0; i <= len && k + 4 < sizeof(shown); i++) {
            char c = i < len ? ed->doc.name[i] : '\0';
            if (i == pl->menu_row) {
                shown[k++] = '(';
                shown[k++] = (c == ' ' || c == '\0') ? '_' : c;
                shown[k++] = ')';
            } else if (c) {
                shown[k++] = c;
            }
        }
        shown[k] = '\0';
        const char* from = shown;
        size_t at = pl->menu_row + 2u; /* the cursor's place in shown */
        if (k > 24u) from = shown + (at > 20u ? (at - 20u < k - 24u ? at - 20u : k - 24u) : 0u);
        hud_put(h, 0, 0, 0, 0, 0, ANY, "  %.24s", from);
        hud_put(h, 1, 0, G(STICK), 0, 0, ANY, "Pick a key");
        hud_put(h, 1, 1, G(A), 0, 0, ANY, "Type it");
        hud_put(h, 2, 0, G(B), 0, 0, ANY, "Delete letter");
        hud_put(h, 2, 1, G(X), 0, 0, ANY, "Caps: %s", pl->kb_caps ? "On" : "Off");
        hud_put(h, 3, 0, G(DLEFTRIGHT), 0, 0, ANY, "Move in the name");
        hud_put(h, 3, 1, G(Y), 0, 0, ANY, "Done");
        /* The keyboard under the box. */
        bool caps = pl->kb_caps != 0u;
        uint8_t n = 0;
        for (uint8_t r = 0; r < SB_KB_BOTTOM; r++) {
            for (uint8_t c = 0; c < kb_row_len(r) && n < SB_KB_MAX; c++, n++) {
                SbHudKey* k = &h->kb[n];
                k->label[0] = kb_char(r, c, caps);
                k->row = r; k->col = c; k->width = 1u;
                if (pl->kb_row == r && pl->kb_col == c) h->kb_sel = n;
            }
        }
        for (uint8_t b = 0; b < 3u && n < SB_KB_MAX; b++, n++) {
            SbHudKey* k = &h->kb[n];
            snprintf(k->label, sizeof(k->label), "%s", k_kb_bottom_label[b]);
            k->row = SB_KB_BOTTOM; k->col = k_kb_bottom_col[b]; k->width = k_kb_bottom_width[b];
            if (pl->kb_row == SB_KB_BOTTOM && kb_bottom_key(pl->kb_col) == b) h->kb_sel = n;
        }
        h->kb_count = n;
        return true;
    }
    if (pl->menu_page == SB_MENU_IMPORT) {
        snprintf(h->title, sizeof(h->title), "P%u  Load stage (replaces yours)", P);
        if (!ed->import_count) {
            hud_put(h, 0, 0, 0, 0, 0, ANY, "  No .sbstage files yet");
            hud_put(h, 1, 0, 0, 0, 0, ANY, "  Put them in Mods/");
            hud_put(h, 2, 0, 0, 0, 0, ANY, "  StageBuilder/imports");
        }
        unsigned first = (pl->menu_row >= SB_HUD_ROWS) ? (unsigned)(pl->menu_row - SB_HUD_ROWS + 1u) : 0u;
        for (unsigned r = 0; r < SB_HUD_ROWS && first + r < ed->import_count; r++) {
            hud_put(h, (int)r, 0, 0, 0, 0, ANY, "%s %s", (pl->menu_row == first + r) ? ">" : " ",
                    ed->import_names[first + r]);
        }
        hud_put(h, 0, 1, G(DUPDOWN), 0, 0, ANY, "Pick stage");
        if (ed->import_count) hud_put(h, 1, 1, G(A), 0, 0, ANY, "Load it");
        hud_put(h, 2, 1, G(DLEFTRIGHT), 0, 0, ANY, "Other pages");
        hud_put(h, 3, 1, G(B), 0, 0, ANY, "Close menu");
        return true;
    }
    if (pl->menu_page == SB_MENU_PRESET) {
        snprintf(h->title, sizeof(h->title), "P%u  Templates (replace your stage)", P);
        unsigned first = (pl->menu_row >= SB_HUD_ROWS) ? (unsigned)(pl->menu_row - SB_HUD_ROWS + 1u) : 0u;
        for (unsigned r = 0; r < SB_HUD_ROWS && first + r < SB_PRESETS_SHOWN; r++) {
            hud_put(h, (int)r, 0, 0, 0, 0, ANY, "%s %s", (pl->menu_row == first + r) ? ">" : " ", k_presets[first + r]);
        }
        hud_put(h, 0, 1, G(DUPDOWN), 0, 0, ANY, "Pick template");
        hud_put(h, 1, 1, G(A), 0, 0, ANY, "Load it");
        hud_put(h, 2, 1, G(DLEFTRIGHT), 0, 0, ANY, "Other pages");
        hud_put(h, 3, 1, G(B), 0, 0, ANY, "Close menu");
        return true;
    }
    if (pl->tool == SB_TOOL_POLYGON && pl->poly_draft_n > 0u) {
        snprintf(h->title, sizeof(h->title), "P%u  Drawing a polygon: %u corners", P, (unsigned)pl->poly_draft_n);
        hud_put(h, 0, 0, G(STICK), 0, 0, ANY, "Move cursor");
        hud_put(h, 0, 1, G(A), 0, 0, ANY, "Add corner");
        hud_put(h, 1, 0, G(B), 0, 0, ANY, "Remove last corner");
        if (pl->poly_draft_n >= 3u) hud_put(h, 1, 1, G(X), 0, 0, ANY, "Finish shape");
        else hud_put(h, 1, 1, 0, 0, 0, ANY, "  Add 3 corners to finish");
        hud_put(h, 2, 0, G(Z), 0, 0, ANY, "Grid snap: %s", pl->snap ? "On" : "Off");
        hud_put(h, 2, 1, G(DLEFTRIGHT), 0, 0, ANY, "Other tool (cancel)");
        return true;
    }
    if ((pl->sel_kind == SB_SEL_SHAPE || pl->sel_kind == SB_SEL_POLY_PT) &&
        pl->sel_index >= 0 && pl->sel_index < (int32_t)ed->doc.shape_count) {
        const SbEdShape* s = &ed->doc.shapes[pl->sel_index];
        snprintf(h->title, sizeof(h->title), "P%u  %s %d: %.0f x %.0f, %.0f deep, turned %.0f", P,
                 k_kind_names[s->kind % 5u], pl->sel_index + 1, s->w, s->h,
                 s->depth > 0.0f ? s->depth : SB_ED_DEFAULT_DEPTH, s->rot_deg);
        const char* ledges = !(s->flags & SB_SHAPE_LEDGES) ? "Off" : (s->solidity != SB_SOLID_DECO ? "On" : "On, no effect");
        if (pl->held & SB_BTN_DUP) {
            /* The D-Pad Up layer: what D-Pad Up and another button do to the shape. */
            hud_put(h, 0, 0, G(CSTICK), 0, 0, ANY, "Depth: %.0f", s->depth > 0.0f ? s->depth : SB_ED_DEFAULT_DEPTH);
            hud_put(h, 0, 1, G(X), 0, 0, ANY, "Ledges: %s", ledges);
            hud_put(h, 1, 0, 0, 0, 0, ANY, "  Ledges: grab the ends");
            hud_put(h, 1, 1, 0, 0, 0, ANY, "  of the shape's top");
            hud_put(h, 4, 0, G(DUP), 0, 0, ANY, "Let go: back");
            hud_put(h, 4, 1, G(L), G(R), G(DUP), HOLD, "Playtest");
            return true;
        }
        hud_put(h, 0, 0, G(A), 0, 0, ANY, pl->grabbing ? "Drop it here" : "Pick up and move");
        hud_put(h, 0, 1, G(B), 0, 0, ANY, "Delete shape");
        if (s->kind == 4) hud_put(h, 1, 0, G(A), 0, 0, ANY, "Corner: drag it");
        else hud_put(h, 1, 0, G(CSTICK), 0, 0, ANY, "Resize");
        hud_put(h, 1, 1, G(L), G(R), 0, ANY, "Turn");
        hud_put(h, 2, 0, G(X), 0, 0, ANY, "Type: %s", k_solidity_names[s->solidity % SB_SOLIDITY_COUNT]);
        hud_put(h, 2, 1, G(DDOWN), 0, 0, ANY, "Texture: %s", k_texture_names[s->texture % 16u]);
        hud_put(h, 3, 0, G(Y), 0, 0, ANY, "Effect: %s", k_effect_names[s->behav_kind % SB_BH_COUNT]);
        hud_put(h, 3, 1, G(L), G(X), 0, HOLD, "Mirror");
        hud_put(h, 4, 0, G(DUP), 0, 0, HOLD, "Depth, Ledges: %s", (s->flags & SB_SHAPE_LEDGES) ? "On" : "Off");
        hud_put(h, 4, 1, G(L), G(R), G(DUP), HOLD, "Playtest");
        return true;
    }
    if (pl->sel_kind == SB_SEL_OBJECT && pl->sel_index >= 0 && pl->sel_index < (int32_t)ed->doc.obj_count) {
        const SbEdObject* ob = &ed->doc.objects[pl->sel_index];
        bool item = ob->kind == SB_OBJ_ITEM;
        snprintf(h->title, sizeof(h->title), "P%u  %s %d", P, item ? "Item Spawner" : "Flipper", pl->sel_index + 1);
        hud_put(h, 0, 0, G(A), 0, 0, ANY, pl->grabbing ? "Drop it here" : "Pick up and move");
        hud_put(h, 0, 1, G(B), 0, 0, ANY, item ? "Delete spawner" : "Delete flipper");
        if (item) hud_put(h, 1, 0, G(X), 0, 0, ANY, "Item: %s", k_items[ob->item_kind % SB_ED_MAX_ITEMS]);
        else hud_put(h, 1, 0, 0, 0, 0, ANY, "  Bumps fighters away");
        hud_put(h, 4, 0, G(STICK), 0, 0, ANY, "Move off to deselect");
        hud_put(h, 4, 1, G(L), G(R), G(DUP), HOLD, "Playtest");
        return true;
    }
    if (pl->sel_kind != SB_SEL_NONE) {
        static const char* const k_sel_names[] = { "", "Shape", "Prop", "Object", "Spawn Point", "Respawn Point",
                                                   "Item Point", "Corner" };
        snprintf(h->title, sizeof(h->title), "P%u  %s", P, k_sel_names[pl->sel_kind % 8u]);
        hud_put(h, 0, 0, G(A), 0, 0, ANY, pl->grabbing ? "Drop it here" : "Pick up and move");
        if (pl->sel_kind == SB_SEL_PROP || pl->sel_kind == SB_SEL_ITEM_PT) hud_put(h, 0, 1, G(B), 0, 0, ANY, "Delete");
        hud_put(h, 4, 0, G(STICK), 0, 0, ANY, "Move off to deselect");
        hud_put(h, 4, 1, G(L), G(R), G(DUP), HOLD, "Playtest");
        return true;
    }
    snprintf(h->title, sizeof(h->title), "P%u  Placing: %s     %u shapes, %u objects", P, tool,
             (unsigned)ed->doc.shape_count, (unsigned)ed->doc.obj_count);
    hud_put(h, 0, 0, G(STICK), 0, 0, ANY, "Move cursor");
    hud_put(h, 0, 1, G(A), 0, 0, ANY, pl->tool == SB_TOOL_POLYGON ? "First corner" : "Place %s", tool);
    hud_put(h, 1, 0, G(DLEFTRIGHT), 0, 0, ANY, "Change tool");
    hud_put(h, 1, 1, G(CSTICK), 0, 0, ANY, "Zoom camera");
    hud_put(h, 2, 0, G(Z), 0, 0, ANY, "Grid snap: %s", pl->snap ? "On" : "Off");
    hud_put(h, 2, 1, G(A), 0, 0, ANY, "On a shape: edit it");
    hud_put(h, 3, 0, G(Z), G(L), 0, HOLD, "Undo");
    hud_put(h, 3, 1, G(Z), G(R), 0, HOLD, "Redo");
    hud_put(h, 4, 0, G(Y), 0, 0, ANY, "Stage menu");
    hud_put(h, 4, 1, G(L), G(R), G(DUP), HOLD, "Playtest");
    return true;
}

#undef G
#undef HOLD
#undef ANY

/* Text form of an entry: "A: Place Box", "L or R: Turn", "Hold Z and L: Undo". */
static int hud_entry_text(const SbHudEntry* e, char* out, size_t cap) {
    if (e->glyphs[0] == SB_GLYPH_NONE) return snprintf(out, cap, "%s", e->label);
    char keys[48] = "";
    size_t n = 0;
    for (int g = 0; g < 3 && e->glyphs[g] != SB_GLYPH_NONE; g++) {
        int w = snprintf(keys + n, sizeof(keys) - n, "%s%s", g ? (e->combo ? " and " : " or ") : "",
                         sb_glyph_name(e->glyphs[g]));
        if (w < 0 || (size_t)w >= sizeof(keys) - n) break;
        n += (size_t)w;
    }
    return snprintf(out, cap, "%s%s: %s", e->combo ? "Hold " : "", keys, e->label);
}

int sb_editor_hud_text_for_player(const SbEditor* ed, uint8_t local_port, char* buf, uint32_t cap) {
    if (!ed || !buf || cap == 0 || local_port >= SB_ED_MAX_PLAYERS) return -1;
    SbHud h;
    if (!sb_editor_hud_layout(ed, local_port, &h)) {
        buf[0] = '\0';
        return 0;
    }
    int len = snprintf(buf, cap, "%s", h.title);
    for (int r = 0; r < SB_HUD_ROWS; r++) {
        char row[160] = "";
        size_t rn = 0;
        for (int c = 0; c < SB_HUD_COLS; c++) {
            const SbHudEntry* e = &h.entries[r][c];
            if (e->glyphs[0] == SB_GLYPH_NONE && e->label[0] == '\0') continue;
            char t[96];
            hud_entry_text(e, t, sizeof(t));
            if (rn) {
                int w = snprintf(row + rn, sizeof(row) - rn, "   ");
                if (w > 0) rn += (size_t)w;
            }
            int w = snprintf(row + rn, sizeof(row) - rn, "%s", t);
            if (w > 0) rn += (size_t)w;
            if (rn >= sizeof(row)) rn = sizeof(row) - 1;
        }
        if (rn == 0) continue;
        if (len >= 0 && (uint32_t)len < cap) len += snprintf(buf + len, cap - (uint32_t)len, "\n%s", row);
    }
    /* The keyboard, a row per line, the picked key in parentheses. */
    for (uint8_t r = 0; r < SB_KB_ROWS && h.kb_count; r++) {
        if (len < 0 || (uint32_t)len >= cap) break;
        len += snprintf(buf + len, cap - (uint32_t)len, "\n");
        for (uint8_t i = 0; i < h.kb_count && len >= 0 && (uint32_t)len < cap; i++) {
            if (h.kb[i].row != r) continue;
            len += snprintf(buf + len, cap - (uint32_t)len, i == h.kb_sel ? "(%s)" : " %s ", h.kb[i].label);
        }
    }
    return len;
}

int sb_editor_hud_text(const SbEditor* ed, char* buf, uint32_t cap) {
    return sb_editor_hud_text_for_player(ed, 0u, buf, cap);
}
