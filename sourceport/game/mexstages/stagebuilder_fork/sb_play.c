/* Custom stage on stage select. A "Custom stage" tile in the top-left corner of VS stage select
 * opens a list of the .sbstage files in Mods/StageBuilder/exports (then imports, then downloads); D-Pad Up/Down picks one, A plays
 * it, B closes the list. The match then runs on the stage's host (Battlefield, Final Destination, Dream Land, Yoshi's
 * Story or Fountain of Dreams) with the VS
 * rules the players chose: the editor's base stage is served for the host's file (sb_base.c, sb_dvd_override) and
 * the module draws the stage's shapes with its live pool, with the editor shut (mu_gr_stagebuilder.c, sb_play_*).
 *
 * Online (Slippi Direct) the tile works the same, but the pick goes to sb_online.c: the match is played on it only
 * if the opponent has the very same file, else on the plain host stage (sb_online.c). */
#include <mu_native.h>
#include <sysdolphin/baselib/sislib.h>
#include <sysdolphin/baselib/jobj.h>
#include <sysdolphin/baselib/dobj.h>
#include <sysdolphin/baselib/mobj.h>
#include <sysdolphin/baselib/tobj.h>
#include <sysdolphin/baselib/memory.h>
#include "sb_tile_art.h"
#include <string.h>
#if defined(_WIN32) && !defined(_SSIZE_T_DEFINED)
#define _SSIZE_T_DEFINED
#endif
#include "../stagebuilder/sb_editor.h"

int snprintf(char* buffer, __SIZE_TYPE__ size, const char* format, ...); /* the host's (as sb_base.c) */

/* The tile: a stage icon of its own (mnstagesel.c builds it like the special row's icons and hands it over with
 * sb_sss_tile), inside the retail grid so 4:3 shows it too: the empty space left of the random icon, beside the
 * middle rows, with its name and hint under it and the list below.
 * Stage select's world coordinates: 1 unit = 1.19% of the width (16:9), 2.13% of the height, 0,0 at the centre;
 * 4:3 shows x -31.5..31.5 and the cursor is clamped to x -27..27. Retail icon centres (MnSlMap.usd layout, after the
 * slide-in): random -14.1,3.6 (half size 3.6 x 2.7); middle stacked columns from x -4.6, rows y 3.7 and -1.9; top
 * row's large icons -23.1,13.7 and 23.1,14.0; special row y -9.1 from x 1.3. */
#define SB_SSS_LEFT (-27.0f) /* the retail clamp: the tile is inside it */
#define SB_SSS_ICON_X (-22.6f)
#define SB_SSS_ICON_Y (0.9f)
#define SB_SSS_ICON_SCALE (1.2f) /* of a special-row icon; their hover frame is 0.8 */
#define SB_SSS_X0 (-26.2f)
#define SB_SSS_X1 (-19.0f)
#define SB_SSS_Y0 (-1.9f)
#define SB_SSS_Y1 (3.7f)
#define SB_SSS_ART 2 /* the icon's animation frame; its picture is then swapped for the tile's own art */
#define SB_TILE_TOBJS 16
/* Text positions on the canvas: font_size 0.1, so 10 text units per world unit; text y grows downwards, and a
 * line's position is the top of its letters. */
#define SB_SSS_TX(x) ((x) * 10.0f)
#define SB_SSS_TY(y) (-(y) * 10.0f)
#define SB_SSS_NAME_Y (SB_SSS_Y0 - 0.8f)
#define SB_SSS_HINT_Y (SB_SSS_Y0 - 3.2f)
#define SB_SSS_LIST_Y (SB_SSS_Y0 - 5.8f) /* the list's first row; 8 rows end near y -21.7, on screen */
#define SB_SSS_ROW_H (2.0f)
#define SB_SSS_LABEL 16 /* characters of a stage name that fit beside the middle rows at the list's size */
#define SB_SSS_ROWS 8 /* list rows shown at once */
#define SB_SSS_MAX (4 * SB_IMPORT_MAX)

#define SB_PAD_DUP 0x0008u
#define SB_PAD_DDOWN 0x0004u
#define SB_PAD_A 0x0100u
#define SB_PAD_B 0x0200u

static char s_names[SB_SSS_MAX][SB_IMPORT_NAME];
static char s_paths[SB_SSS_MAX][96];
static int s_count;
static int s_open;
static int s_row;
static int s_top;
static int s_hover;
static int s_no_base; /* the last pick needs a base stage this player does not have */
int sb_base_installed(int stage); /* sb_base.c */
static HSD_Text* s_text; /* line 0 the tile's name, 1 its hint, 2.. the list, then "more" */
/* Stage select has no text canvas of its own (HSD_SisLib_803A5ACC faults on an empty camera list), so the list
 * gets one on stage select's camera, made the first time it draws: offline only, as the tile. */
static HSD_GObj* s_cam;
static int s_ctx = -1;
static HSD_JObj* s_icon; /* the tile's stage icon, NULL where the tile is not offered */
void sb_online_pick(const char* path, int host_stage); /* sb_online.c */
void sb_online_clear(void);
const char* sb_online_notice(void);
void sb_online_notice_clear(void);
int sb_online_offered(void);
void mnStageSel_SbTileArt(HSD_JObj* jobj, int frame); /* mnstagesel.c: an icon's picture */
static char s_shown[SB_SSS_ROWS + 3][64];

/* The stage select table's row (mnStageSel_803F06D0) for a host's external stage id. */
static int sb_sss_row(int stage)
{
    switch (stage) {
    case 32: return 25; /* Final Destination */
    case 28: return 26; /* Dream Land */
    case 8: return 6;   /* Yoshi's Story */
    case 2: return 8;   /* Fountain of Dreams */
    default: return 24; /* Battlefield */
    }
}
/* A picked file is read once into a scratch editor first, for its host and to refuse a broken one. On the heap: the
 * game's image must stay inside the console's address window. */
void* sb_p_malloc(__SIZE_TYPE__ n) __asm__("malloc");
void sb_p_free(void* p) __asm__("free");

static void sb_sss_list(void)
{
    /* exports, imports, the launcher's downloads, then stages downloaded from online opponents (sb_online.c) */
    static const char* const dirs[4] = { SB_EXPORT_DIR, SB_IMPORT_DIR, SB_LIBRARY_DIR, "Mods/StageBuilder/downloads" };
    s_count = 0;
    for (int d = 0; d < 4 && s_count < SB_SSS_MAX; d++) {
        uint32_t room = (uint32_t) (SB_SSS_MAX - s_count);
        uint32_t k = sb_list_sbstage(dirs[d], &s_names[s_count], room < SB_IMPORT_MAX ? room : SB_IMPORT_MAX);
        for (uint32_t i = 0; i < k; i++) {
            snprintf(s_paths[s_count + i], sizeof(s_paths[0]), "%s/%s", dirs[d], s_names[s_count + i]);
        }
        s_count += (int) k;
    }
}

/* Plain letters for the menu font: anything else becomes a space; the .sbstage ending goes. */
static void sb_sss_label(char* out, size_t cap, const char* name)
{
    size_t n = 0;
    if (cap > SB_SSS_LABEL + 1) {
        cap = SB_SSS_LABEL + 1;
    }
    for (; *name && n + 1 < cap; name++) {
        if (strcmp(name, ".sbstage") == 0 || strcmp(name, ".SBSTAGE") == 0) {
            break;
        }
        const char c = *name;
        out[n++] = ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) ? c : ' ';
    }
    out[n] = '\0';
}

/* Colours from stage select's own frame (owner 12-20: plain white text there looked bad): its pale blue for the
 * name and the list, a dimmer blue for hints, the gold of a highlighted pick for the row the D-Pad is on. */
enum { SB_INK_NAME, SB_INK_HINT, SB_INK_PICK };
static void sb_sss_line(int line, const char* str, int ink)
{
    static GXColor colours[3] = { { 196, 218, 255, 255 }, { 160, 184, 238, 255 }, { 255, 214, 72, 255 } };
    if (s_text == NULL || line > SB_SSS_ROWS + 2) {
        return;
    }
    if (strcmp(s_shown[line], str) != 0) {
        snprintf(s_shown[line], sizeof(s_shown[0]), "%s", str);
        HSD_SisLib_803A70A0(s_text, line, "%s", str[0] ? str : " ");
    }
    HSD_SisLib_803A74F0(s_text, line, &colours[ink]);
}

static void sb_sss_draw(void)
{
    char buf[64], label[48];
    if (s_text == NULL) {
        if (s_cam == NULL) {
            return;
        }
        if (s_ctx < 0) {
            /* As the character select's canvas (class 7, link 8), drawn on the camera's object layer (4) last. */
            s_ctx = HSD_SisLib_803A611C(0, s_cam, 7, 8, 0x80, 4, 0xFF, 0);
        }
        s_text = HSD_SisLib_803A6754(0, s_ctx);
        if (s_text == NULL) {
            return;
        }
        s_text->default_kerning = 1;
        s_text->default_alignment = 0;
        s_text->font_size.x = 0.1f;
        s_text->font_size.y = 0.1f;
        s_text->pos_z = 1.0f; /* in front of the menu's art */
        for (int i = 0; i < SB_SSS_ROWS + 3; i++) {
            float y, size;
            if (i == 0) {
                y = SB_SSS_NAME_Y, size = 0.32f;
            } else if (i == 1) {
                y = SB_SSS_HINT_Y, size = 0.26f;
            } else {
                y = SB_SSS_LIST_Y - SB_SSS_ROW_H * (float) (i - 2), size = 0.3f;
            }
            const int line = HSD_SisLib_803A6B98(s_text, SB_SSS_TX(SB_SSS_X0), SB_SSS_TY(y), " ");
            HSD_SisLib_803A7548(s_text, line, size, size);
            s_shown[i][0] = '\0';
        }
    }
    /* As the retail stages: the tile's picture alone until the cursor is on it, then its name and what A does. */
    const char* notice = mu_slippi_on_online_sss() ? sb_online_notice() : "";
    sb_sss_line(0, s_hover || s_open ? "Custom stage" : "", s_open ? SB_INK_PICK : SB_INK_NAME);
    sb_sss_line(1, s_open ? (s_no_base ? "Base stage missing" : "B  close") : (s_hover ? "A  open" : notice), notice[0] && !s_open && !s_hover ? SB_INK_PICK : SB_INK_HINT);
    for (int i = 0; i < SB_SSS_ROWS; i++) {
        const int at = s_top + i;
        if (!s_open) {
            buf[0] = '\0';
        } else if (s_count == 0 && i == 0) {
            snprintf(buf, sizeof(buf), "%s", "No stages yet");
        } else if (at < s_count) {
            sb_sss_label(label, sizeof(label), s_names[at]);
            snprintf(buf, sizeof(buf), "%s %s", at == s_row ? ">" : " ", label);
        } else {
            buf[0] = '\0';
        }
        sb_sss_line(2 + i, buf, s_open && at == s_row && at < s_count ? SB_INK_PICK : SB_INK_NAME);
    }
    /* more below */
    sb_sss_line(SB_SSS_ROWS + 2, s_open && s_top + SB_SSS_ROWS < s_count ? "  more" : "", SB_INK_HINT);
}

/* The icon's textures, in walk order. */
static int sb_tile_tobjs(HSD_JObj* j, HSD_TObj** out, int n)
{
    for (; j != NULL; j = j->next) {
        if (!(j->flags & (JOBJ_PTCL | JOBJ_SPLINE))) {
            for (HSD_DObj* d = j->u.dobj; d != NULL; d = d->next) {
                for (HSD_TObj* t = d->mobj != NULL ? d->mobj->tobj : NULL; t != NULL && n < SB_TILE_TOBJS; t = t->next) {
                    out[n++] = t;
                }
            }
        }
        if (!(j->flags & JOBJ_INSTANCE)) {
            n = sb_tile_tobjs(j->child, out, n);
        }
    }
    return n;
}

/* The tile's own picture in place of the stage picture the icon's animation chose. The picture is the texture that
 * changes between two animation frames; it gets an RGBA8 image of the same size (the game's heap, freed with the
 * scene), drawn by sb_tile_art. Anything unexpected leaves the stock picture. */
static void sb_tile_picture(HSD_JObj* icon)
{
    HSD_TObj* t[SB_TILE_TOBJS];
    struct HSD_ImageDesc* before[SB_TILE_TOBJS];
    const int n = sb_tile_tobjs(icon, t, 0);
    for (int i = 0; i < n; i++) {
        before[i] = t[i]->imagedesc;
    }
    mnStageSel_SbTileArt(icon, SB_SSS_ART + 1);
    HSD_TObj* pic = NULL;
    for (int i = 0; i < n; i++) {
        if (t[i]->imagedesc != before[i] && before[i] != NULL) {
            pic = t[i];
        }
        t[i]->imagedesc = before[i];
    }
    mnStageSel_SbTileArt(icon, SB_SSS_ART);
    if (pic == NULL || pic->imagedesc == NULL) {
        OSReport("sb_play: tile picture not found (%d textures)\n", n);
        return;
    }
    const int w = pic->imagedesc->width, h = pic->imagedesc->height;
    if (w < 8 || h < 8 || w > 512 || h > 512 || (w & 3) || (h & 3)) {
        OSReport("sb_play: tile picture %dx%d not replaced\n", w, h);
        return;
    }
    unsigned char* rgba = (unsigned char*) HSD_MemAlloc(w * h * 4);
    unsigned char* tex = (unsigned char*) HSD_MemAlloc(w * h * 4);
    struct HSD_ImageDesc* desc = (struct HSD_ImageDesc*) HSD_MemAlloc(sizeof(struct HSD_ImageDesc));
    if (rgba == NULL || tex == NULL || desc == NULL) {
        return;
    }
    sb_tile_art(rgba, w, h);
    /* GX RGBA8: 4x4 tiles, each 16 AR pairs then 16 GB pairs */
    unsigned char* o = tex;
    for (int ty = 0; ty < h; ty += 4) {
        for (int tx = 0; tx < w; tx += 4) {
            for (int k = 0; k < 16; k++) {
                const unsigned char* p = rgba + 4 * ((ty + k / 4) * w + tx + k % 4);
                o[2 * k] = p[3];
                o[2 * k + 1] = p[0];
                o[32 + 2 * k] = p[1];
                o[32 + 2 * k + 1] = p[2];
            }
            o += 64;
        }
    }
    *desc = *pic->imagedesc;
    desc->image_ptr.raw = (u32) (uintptr_t) tex;
    desc->format = GX_TF_RGBA8;
    desc->mipmap = 0;
    desc->minLOD = 0.0f;
    desc->maxLOD = 0.0f;
    pic->imagedesc = desc;
    pic->tlut = NULL; /* the icon's animation is stopped (do_anim), so nothing swaps it back */
    OSReport("sb_play: tile picture %dx%d drawn\n", w, h);
}

/* Where the tile is offered: offline, and on the online stage select in Slippi Direct (mnstagesel.c). */
int sb_sss_offered(void)
{
    return !mu_slippi_on_online_sss() || sb_online_offered();
}

/* Stage select made the tile's icon (retail layout): place it and give it its picture. */
void sb_sss_tile(void* icon_jobj)
{
    s_icon = (HSD_JObj*) icon_jobj;
    if (s_icon == NULL) {
        return;
    }
    mnStageSel_SbTileArt(s_icon, SB_SSS_ART);
    sb_tile_picture(s_icon);
    HSD_JObjSetTranslateX(s_icon, SB_SSS_ICON_X);
    HSD_JObjSetTranslateY(s_icon, SB_SSS_ICON_Y);
    HSD_JObjSetScaleX(s_icon, SB_SSS_ICON_SCALE);
    HSD_JObjSetScaleY(s_icon, SB_SSS_ICON_SCALE);
}

/* The hover frame's place while the cursor is on the tile (or its list is open): 1 with x, y and scale set. */
int sb_sss_frame(float* x, float* y, float* scale)
{
    if (s_icon == NULL || !(s_hover || s_open)) {
        return 0;
    }
    *x = SB_SSS_ICON_X;
    *y = SB_SSS_ICON_Y;
    *scale = 0.8f * SB_SSS_ICON_SCALE;
    return 1;
}

/* How far left the stage select cursor may go (mnstagesel.c): the retail limit, since the tile is inside it. */
float sb_sss_left(void)
{
    return SB_SSS_LEFT;
}

/* Stage select is being built, its camera made: nothing picked, nothing drawn yet (the scene freed the old text
 * and text canvases with the text heap). */
void sb_sss_enter(void* camera_gobj)
{
    sb_play_end();
    sb_online_clear();
    s_cam = (HSD_GObj*) camera_gobj;
    s_ctx = -1;
    s_icon = NULL;
    s_text = NULL;
    s_open = 0;
    s_hover = 0;
    s_row = 0;
    s_top = 0;
    /* The editor's base stages, made now (a few milliseconds, once a run) so a pick, online too, never waits on it
     * and an online opponent who downloads our stage can answer at once (sb_online.c). */
    for (unsigned h = 0; h < SB_HOST_COUNT; h++) {
        sb_base_prepare(sb_editor_host_stage(h));
    }
}

/* The cursor think, with the cursor's position: whether it is on the tile. */
void sb_sss_cursor(float x, float y)
{
    s_hover = x > SB_SSS_X0 && x < SB_SSS_X1 && y > SB_SSS_Y0 && y < SB_SSS_Y1;
}

int sb_sss_hovered(void)
{
    return s_hover || s_open;
}

/* Each frame stage select takes input. pressed: the buttons pressed this frame. */
int sb_sss_input(unsigned int pressed)
{
    int result = -1;
    if (!s_open) {
        if (s_hover && (pressed & SB_PAD_A)) {
            sb_sss_list();
            sb_online_notice_clear();
            s_open = 1;
            s_row = 0;
            s_top = 0;
            result = -2;
        }
    } else {
        result = -2; /* the list has the buttons while it is open */
        if (pressed & SB_PAD_B) {
            s_open = 0;
        } else if ((pressed & SB_PAD_DDOWN) && s_row + 1 < s_count) {
            s_no_base = 0;
            s_row++;
        } else if ((pressed & SB_PAD_DUP) && s_row > 0) {
            s_no_base = 0;
            s_row--;
        } else if ((pressed & SB_PAD_A) && s_row < s_count) {
            char err[48] = "out of memory";
            SbEditor* probe = (SbEditor*) sb_p_malloc(sizeof(SbEditor));
            int host_stage = 0;
            if (probe != NULL) {
                sb_editor_init(probe, "Custom stage");
                if (sb_editor_import_sbstage(probe, s_paths[s_row], err, sizeof(err)) == 0) {
                    host_stage = sb_editor_host_stage(probe->doc.host); /* 31, 32, 28, 8 or 2 */
                }
                sb_p_free(probe);
            }
            const int online = mu_slippi_on_online_sss();
            s_no_base = host_stage != 0 && !sb_base_installed(host_stage);
            if (s_no_base) {
                OSReport("sb_play: %s needs the base stage for %d, which is not installed\n", s_paths[s_row], host_stage);
            } else if (host_stage != 0) {
                sb_base_prepare(host_stage);
                if (online) {
                    sb_online_pick(s_paths[s_row], host_stage); /* played only if the opponent has it too */
                } else {
                    sb_play_begin(s_paths[s_row]);
                }
                s_open = 0;
                OSReport("sb_play: %s on stage %d\n", s_paths[s_row], host_stage);
                result = sb_sss_row(host_stage);
            } else {
                OSReport("sb_play: %s refused: %s\n", s_paths[s_row], err);
            }
        }
        if (s_row < s_top) {
            s_top = s_row;
        } else if (s_row >= s_top + SB_SSS_ROWS) {
            s_top = s_row - SB_SSS_ROWS + 1;
        }
    }
    sb_sss_draw();
    return result;
}
