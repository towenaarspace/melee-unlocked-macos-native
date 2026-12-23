/* The in-game editor's base stage. The editor draws every stage with its live pool, a set of
 * joints and collision lines the Stage Builder adds to Battlefield's (or Final Destination's) file. So that nobody
 * has to bake anything or run a command, a Stage Builder session plays on a base stage: the host's file from the
 * player's own disc with only the live pool added. The game makes it itself, in memory, when the stage select opens
 * (sb_play.c) or a session starts:
 *
 *   1. read the retail GrNBa.dat (GrNLa.dat) from the disc;
 *   2. join the release's overlay onto it (StageBuilder/base_<host>.overlay.dat: what the base stage adds, made by
 *      melee-stagebuilder `hsdtool base-overlay` with no game data; sb_base_merge.c). No helper program runs, so
 *      nothing for Windows Security to stop.
 *
 * During a session the disc layer serves that file in place of the host's (shim/mu_dvd.c, sb_dvd_override), from
 * memory: no Mods/Files overlay, no restart, normal matches and online play keep the retail file, and Melee
 * Unlocked's mod fingerprint does not change. A Stage Builder stage the player installed in the host's own slot
 * (it carries the sb_stage_<host> marker) is played as it is instead.
 *
 * Shared stages are then loaded in the editor (stage menu, Load stage) and drawn by the pool: no bake. */
#include <mu_native.h>
#include <dolphin/dvd.h>
#include <dolphin/os.h>
#include <string.h>
/* After the decomp headers (as sb_slots.c): MinGW's C runtime would typedef ssize_t again. */
#if defined(_WIN32) && !defined(_SSIZE_T_DEFINED)
#define _SSIZE_T_DEFINED
#endif
#include <mu_shim.h>

#include "sb_base_merge.h"
#include "../stagebuilder/sb_editor.h"

#include <melee/gr/grdatfiles.h>
#include <melee/gr/types.h>
#include <sysdolphin/baselib/archive.h>

int snprintf(char* buffer, __SIZE_TYPE__ size, const char* format, ...); /* the host's (as shim/mu_controls.c) */

#define SB_BASE_DIR "Mods/StageBuilder/base"
#define SB_KIT_DIR "StageBuilder" /* beside the game: hsdtool, the plans and VERSION, from the release zip */
#define SB_BASE_MAX (8u * 1024u * 1024u)

/* The host C runtime, by symbol name: the decomp's MSL has none of these (sb_editor.c does the same). */
void* sb_b_fopen(const char* path, const char* mode) __asm__("fopen");
size_t sb_b_fread(void* buf, size_t size, size_t n, void* f) __asm__("fread");
size_t sb_b_fwrite(const void* buf, size_t size, size_t n, void* f) __asm__("fwrite");
int sb_b_fclose(void* f) __asm__("fclose");
int sb_b_remove(const char* path) __asm__("remove");
void* sb_b_malloc(size_t n) __asm__("malloc");
void sb_b_free(void* p) __asm__("free");
#ifdef _WIN32
int sb_b_mkdir(const char* path) __asm__("_mkdir");
#else
int sb_b_mkdir_m(const char* path, unsigned int mode) __asm__("mkdir");
#define sb_b_mkdir(p) sb_b_mkdir_m((p), 0755u)
#endif

typedef struct SbBase {
    const char* file;   /* the host's file name on the disc */
    const char* overlay; /* the release's overlay for it */
    const char* marker; /* the public root every Stage Builder file of this host has */
    u8* data;
    uint32_t size;
    int state;          /* 0 not tried, 1 ready, -1 failed this run */
} SbBase;

/* One per Stage Builder host, in sb_editor.c's order (SbHost). The release carries the first two; the others come with
 * a downloaded stage that needs one (SB_LIBRARY_DIR/bases), and without it the game does not offer them. Dream Land, Yoshi's Story and Fountain of Dreams are
 * backdrop hosts: their base stage keeps the stage's backdrop and hazards and drops its floor and platforms. */
#define SB_BASE_COUNT 5
static SbBase s_base[SB_BASE_COUNT] = {
    { "GrNBa.dat", SB_KIT_DIR "/base_battlefield.overlay.dat", "sb_stage_battlefield", NULL, 0, 0 },
    { "GrNLa.dat", SB_KIT_DIR "/base_finaldestination.overlay.dat", "sb_stage_finaldestination", NULL, 0, 0 },
    { "GrOp.dat", SB_LIBRARY_DIR "/bases/base_dreamland.overlay.dat", "sb_stage_dreamland", NULL, 0, 0 },
    { "GrSt.dat", SB_LIBRARY_DIR "/bases/base_yoshistory.overlay.dat", "sb_stage_yoshistory", NULL, 0, 0 },
    { "GrIz.dat", SB_LIBRARY_DIR "/bases/base_fountain.overlay.dat", "sb_stage_fountain", NULL, 0, 0 },
};

/* The base stage entry for external stage id `stage` (31 Battlefield, 32 Final Destination, 28 Dream Land, 8 Yoshi's
 * Story, 2 Fountain of Dreams), or NULL. */
static SbBase* sb_base_of(int stage)
{
    const int host = sb_editor_host_of_stage(stage);
    return host >= 0 && host < SB_BASE_COUNT ? &s_base[host] : NULL;
}

/* Whether the base stage for external stage `stage` can be made here: its overlay file is there (or it was made). */
int sb_base_installed(int stage)
{
    const SbBase* b = sb_base_of(stage);
    if (b == NULL) {
        return 0;
    }
    if (b == &s_base[0] || b == &s_base[1] || b->state == 1) {
        return 1; /* the release's own: a missing file is reported by sb_base_make */
    }
    void* f = sb_b_fopen(b->overlay, "rb");
    if (f == NULL) {
        return 0;
    }
    sb_b_fclose(f);
    return 1;
}

static volatile int s_read_state;

static void sb_base_read_done(int32_t result, void* user)
{
    (void) user;
    s_read_state = result < 0 ? -1 : 1;
}

/* The disc's (or the active overlay's) copy of name, read straight from the host, as sb_slots.c does. */
static u8* sb_base_read_disc(const char* name, uint32_t* size)
{
    uint32_t start, length;
    char path[32];
    snprintf(path, sizeof(path), "/%s", name);
    const int32_t entry = mu_host->disc_entrynum(path);
    if (entry < 0 || !mu_host->disc_file(entry, &start, &length) || length == 0 || length > SB_BASE_MAX) {
        return NULL;
    }
    u8* buf = (u8*) sb_b_malloc(length);
    if (buf == NULL) {
        return NULL;
    }
    s_read_state = 0;
    mu_host->disc_read(start, buf, length, sb_base_read_done, NULL);
    while (s_read_state == 0) {
        mu_host->poll();
    }
    if (s_read_state < 0) {
        sb_b_free(buf);
        return NULL;
    }
    *size = length;
    return buf;
}

static unsigned int sb_base_be32(const u8* p)
{
    return (unsigned int) p[0] << 24 | (unsigned int) p[1] << 16 | (unsigned int) p[2] << 8 | p[3];
}

/* Whether the HSD archive in buf has a public root called name. */
static int sb_base_has_root(const u8* buf, uint32_t size, const char* name)
{
    if (size < 0x20) {
        return 0;
    }
    const unsigned int file_size = sb_base_be32(buf), data_size = sb_base_be32(buf + 4);
    const unsigned int relocs = sb_base_be32(buf + 8), publics = sb_base_be32(buf + 12);
    const unsigned int externs = sb_base_be32(buf + 16);
    if (file_size > size || data_size > file_size || relocs > file_size / 4 || publics > 0x1000 || externs > 0x1000) {
        return 0;
    }
    const unsigned int tail = 0x20 + data_size + 4 * relocs;
    if (tail >= file_size || 8 * (publics + externs) > file_size - tail) {
        return 0;
    }
    const unsigned int strings = tail + 8 * (publics + externs), len = (unsigned int) strlen(name) + 1;
    for (unsigned int i = 0; i < publics; i++) {
        const unsigned int at = strings + sb_base_be32(buf + tail + 8 * i + 4);
        if (at < file_size && file_size - at >= len && memcmp(buf + at, name, len) == 0) {
            return 1;
        }
    }
    return 0;
}

static u8* sb_base_read_file(const char* path, uint32_t* size)
{
    void* f = sb_b_fopen(path, "rb");
    if (f == NULL) {
        return NULL;
    }
    u8* buf = (u8*) sb_b_malloc(SB_BASE_MAX);
    if (buf == NULL) {
        sb_b_fclose(f);
        return NULL;
    }
    const size_t n = sb_b_fread(buf, 1, SB_BASE_MAX, f);
    sb_b_fclose(f);
    if (n == 0 || n >= SB_BASE_MAX) {
        sb_b_free(buf);
        return NULL;
    }
    *size = (uint32_t) n;
    return buf;
}

static int sb_base_write_file(const char* path, const void* data, uint32_t size)
{
    void* f = sb_b_fopen(path, "wb");
    if (f == NULL) {
        return 0;
    }
    const size_t n = sb_b_fwrite(data, 1, size, f);
    return sb_b_fclose(f) == 0 && n == size;
}

static void sb_base_status(const char* text)
{
    sb_b_mkdir("Mods");
    sb_b_mkdir("Mods/StageBuilder");
    sb_b_mkdir(SB_BASE_DIR);
    sb_base_write_file(SB_BASE_DIR "/status.txt", text, (uint32_t) strlen(text));
    OSReport("sb_base: %s", text);
}

/* Make the base stage for one host from the disc's file. */
static void sb_base_make(SbBase* b, const u8* disc, uint32_t disc_size)
{
    char line[160];
    uint32_t n = 0;
    u8* overlay = sb_base_read_file(b->overlay, &n);
    if (overlay == NULL) {
        snprintf(line, sizeof(line), "%s is missing: the StageBuilder folder from the release goes beside the game\n",
                 b->overlay);
        sb_base_status(line);
        b->state = -1;
        return;
    }
    unsigned char* out = NULL;
    unsigned int out_size = 0;
    const char* why = NULL;
    const int ok = sb_base_merge(disc, disc_size, overlay, n, &out, &out_size, &why);
    sb_b_free(overlay);
    if (!ok) {
        snprintf(line, sizeof(line), "cannot make the %s base stage: %s\n", b->file, why != NULL ? why : "?");
        sb_base_status(line);
        b->state = -1;
        return;
    }
    b->data = out;
    b->size = out_size;
    b->state = 1;
    snprintf(line, sizeof(line), "%s base stage ready (%u bytes)\n", b->file, out_size);
    sb_base_status(line);
}

/* Have the base stage for external stage `stage` (any host: sb_base_of) ready: the stage select
 * (sb_play.c), a session start (shim/mu_lab.c) and sb_online.c call it. Takes a few milliseconds, once a run. */
void sb_base_prepare(int stage)
{
    SbBase* b = sb_base_of(stage);
    if (b == NULL || b->state != 0 || !sb_base_installed(stage)) {
        return; /* an optional one downloaded later in the run is picked up then */
    }
    /* A Stage Builder stage installed in the host's own slot (Mods/Files) is played as installed. */
    uint32_t n = 0;
    u8* disc = sb_base_read_disc(b->file, &n);
    if (disc == NULL) {
        sb_base_status("cannot read the host stage from the disc\n");
        b->state = -1;
        return;
    }
    if (sb_base_has_root(disc, n, b->marker)) {
        OSReport("sb_base: %s is a Stage Builder stage already: no base stage\n", b->file);
        b->state = -1;
    } else {
        sb_base_make(b, disc, n);
    }
    sb_b_free(disc);
}

/* sb_online.c: whether the base stage for external stage `stage` is ready to serve. */
int sb_base_ready(int stage)
{
    const SbBase* b = sb_base_of(stage);
    return b != NULL && b->state == 1 && b->data != NULL;
}

int sb_online_agreed(void); /* sb_online.c */

/* shim/mu_dvd.c: the bytes to serve for disc path `path` now, or NULL for the disc's own. Only while a Stage Builder
 * session is on or a custom stage is being played (sb_play.c): offline, or online once both players agreed on the
 * stage (sb_online.c). */
const void* sb_dvd_override(const char* path, unsigned int* size)
{
    const int online = mu_online_active() || mu_online_pending();
    if (path == NULL || (!sb_session_active() && !sb_play_active()) || (online && !sb_online_agreed()) ||
        mu_console_rollback_active())
    {
        return NULL;
    }
    while (*path == '/') {
        path++;
    }
    for (int i = 0; i < SB_BASE_COUNT; i++) {
        SbBase* b = &s_base[i];
        if (b->state == 1 && b->data != NULL) {
            const char* f = b->file;
            const char* p = path;
            while (*f && *p && (*f | 0x20) == (*p | 0x20)) {
                f++, p++;
            }
            if (*f == '\0' && *p == '\0') {
                *size = b->size;
                return b->data;
            }
        }
    }
    return NULL;
}

/* The decomp's stage code (stagebuilder-native.patch): whether the stage file loaded now is a Stage Builder file (a
 * base stage or an installed stage: both carry the sb_behaviours root). Yoshi's Story then skips Randall and Fountain
 * of Dreams its platforms' collision, which the base stage removed. */
int sb_base_loaded(void)
{
    UnkArchiveStruct* files = grDatFiles_801C6330(0);
    HSD_Archive* archive = files != NULL ? files->unk0 : NULL;
    return archive != NULL && HSD_ArchiveGetPublicAddress(archive, "sb_behaviours") != NULL;
}
