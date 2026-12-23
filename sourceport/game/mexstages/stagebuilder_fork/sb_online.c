/* Custom stages online: Slippi Direct 1v1, with the stage downloaded from the opponent when the host
 * can (phase B).
 *
 * On the online stage select the Custom stage tile works as offline, but a pick only says which stage this player
 * wants: the match is played on it only when both players have the very same .sbstage file. Slippi itself carries
 * just the host stage (Battlefield, Final Destination, Dream Land, Yoshi's Story or Fountain of Dreams), so everything
 * else falls back to that stage by itself.
 *
 * When the online match scene starts (before it loads the stage), the two games compare through Slippi's quick chat,
 * as Melee Maker exchanges builds (maker/platform/online_sync.c): 3 bits per message plus a sequence bit, strict
 * ping-pong, resends on a timeout. Only when the stage the match is on is a Stage Builder host (sb_on_is_host):
 *
 *   - the player who picked a custom stage on that host (the proposer) sends a tag and a 64-bit key: the first 8
 *     bytes of SHA-256(StageBuilder/VERSION, the file's stage.json);
 *   - the other game looks through its exports, imports and downloads for a stage with that key. Without one, and if
 *     both hosts carry the Stage Builder transfer (NP_MSG_MU_SB_STAGE, port/runtime/hle/sb_stage_wire.h), it asks
 *     the opponent's host for the stage.json the proposer offered, checks its hash, has the stage parsed, and only
 *     then writes Mods/StageBuilder/downloads/<key>.sbstage, a name it makes itself. It makes its base stage
 *     (sb_base.c) and answers HAVE or MISSING;
 *   - the proposer ends with the decision, sent a few times; both then play the custom stage (sb_play_begin with
 *     each player's own copy of the file, sb_dvd_override online) or the plain host stage.
 *
 * Who proposes: the player in slot 0 if it picked one, else the player in slot 1. A game that proposes nothing only
 * listens for a short while, so a match on a host stage against a game without this fork starts
 * at most SB_ON_LISTEN_MS later; between two games that have it, the one proposing nothing says so and neither waits. Any failure plays the plain host stage on both.
 *
 * With more than one opponent (a YouGame Friends room of 3 to 6, Team Battle included: Slippi Direct for this game,
 * and only its host picks the stage) quick chat cannot tell who said what, so the games agree over their hosts'
 * Stage Builder channel instead (sb_on_group, sb_stage_wire.h Agreement). Every game's host must carry it: the
 * player who picked the stage proposes its key to all; each other game looks for the stage, downloads it if it may,
 * and answers HAVE or MISSING; the proposer decides PLAY only when every other game has it, else PLAIN. Each game
 * plays the custom stage only on the proposer's PLAY, so one player without the stage means the plain host stage
 * for everyone (a match where some play another stage would not stay in sync).
 *
 * A matchmade YouGame Doubles match has no stage select: the room draws the stage. A Doubles home picks its custom
 * stage on the home's panel instead (D-Pad Left/Right, sb_online_doubles_input), and the same agreement runs at the
 * splash, before the match's stage is preloaded (sb_online_splash, from mu_slippi_splash_init). When every game has
 * the stage, each one replaces the drawn stage with the custom stage's host, so all four play the same stage.
 *
 * Called from: maker/platform/hooks.c (scene enter and exit), sb_play.c (the pick), sb_base.c (sb_dvd_override).
 * State: the pick until the next online match, the agreement during it. */
#include <mu_native.h>
#include <dolphin/os.h>
#include <string.h>
#if defined(_WIN32) && !defined(_SSIZE_T_DEFINED)
#define _SSIZE_T_DEFINED
#endif
#include "../stagebuilder/sb_editor.h"

int snprintf(char* buffer, __SIZE_TYPE__ size, const char* format, ...); /* the host's (as sb_base.c) */
void* sb_o_fopen(const char* path, const char* mode) __asm__("fopen");
size_t sb_o_fread(void* buf, size_t size, size_t n, void* f) __asm__("fread");
int sb_o_fclose(void* f) __asm__("fclose");
void* sb_o_malloc(size_t n) __asm__("malloc");
void sb_o_free(void* p) __asm__("free");

int sb_o_rename(const char* from, const char* to) __asm__("rename");
int sb_o_remove(const char* path) __asm__("remove");
size_t sb_o_fwrite(const void* buf, size_t size, size_t n, void* f) __asm__("fwrite");
#ifdef _WIN32
int sb_o_mkdir(const char* path) __asm__("_mkdir");
#else
int sb_o_mkdir_m(const char* path, unsigned int mode) __asm__("mkdir");
#define sb_o_mkdir(p) sb_o_mkdir_m((p), 0755u)
#endif

void sb_play_begin(const char* path); /* stagebuilder/mu_gr_stagebuilder.c */
void sb_play_end(void);
void sb_base_prepare(int stage);  /* sb_base.c */
int sb_base_ready(int stage);

#define SB_ON_DIRECT 2          /* mu_slippi_selected_mode(): Slippi Direct */
#define SB_ON_DOWNLOAD_DIR "Mods/StageBuilder/downloads" /* phase B writes here; already looked through */
#define SB_ON_MAX_FILE (2u * 1024u * 1024u) /* as the import reads */
#define SB_ON_FLUSH_MS 300      /* chat still coming in from before (Melee Maker's exchange) */
#define SB_ON_LISTEN_MS 1500    /* a game that proposes nothing */
#define SB_ON_SECOND_MS 600     /* a slot 1 proposer first listens for slot 0's proposal */
#define SB_ON_CONTACT_MS 3000   /* a proposer, for the first answer */
#define SB_ON_PROGRESS_MS 8000  /* any later message */
#define SB_ON_CHECK_MS 20000    /* the answer that may wait for the base stage to be made */
#define SB_ON_RESEND_MS 300
#define SB_ON_MAGIC0 7
#define SB_ON_MAGIC1 5
#define SB_ON_HASH_SYMS 22      /* 64 bits in 3-bit symbols */
#define SB_ON_P1_SYMS (2 + SB_ON_HASH_SYMS)
#define SB_ON_CHAT_DISABLED 0x10
#define SB_ON_FETCH_MS 6000     /* the opponent's host sends the stage */
#define SB_ON_DOWNLOADS_KEEP 24 /* downloads kept; the first by name goes to make room */
/* The host's transfer (port/runtime/hle/sb_stage_wire.h): command and operations. */
#define SB_ON_CMD 0xCDu         /* host command (port/runtime/hle/sb_stage_wire.h kCommand); 0xDA clashed with 1.0.65+ CSS frames */
#define SB_ON_OP_PROBE 0
#define SB_ON_OP_OFFER_BEGIN 1
#define SB_ON_OP_OFFER_PART 2
#define SB_ON_OP_FETCH 3
#define SB_ON_OP_STATUS 4
#define SB_ON_OP_READ 5
#define SB_ON_CHUNK 1024u
#define SB_ON_FETCH_OFF 4u      /* kOpFetch's reply: Opponent stages is off in the launcher (sb_stage_wire.h kFetchOff) */
/* The agreement with several opponents (sb_stage_wire.h kOpPeers..kOpReset and kPropose..kPlain). */
#define SB_ON_OP_PEERS 6
#define SB_ON_OP_SAY 7
#define SB_ON_OP_HEARD 8
#define SB_ON_OP_TALLY 9
#define SB_ON_OP_RESET 10
#define SB_ON_K_PROPOSE 4
#define SB_ON_K_HAVE 5
#define SB_ON_K_MISSING 6
#define SB_ON_K_PLAY 7
#define SB_ON_K_PLAIN 8
#define SB_ON_GROUP_DECIDE_MS (SB_ON_CHECK_MS + 5000) /* an answerer waits for the decision a little past the proposer */

static const unsigned char sb_on_chat_ids[16] = {
    0x81, 0x82, 0x84, 0x88, 0x11, 0x12, 0x14, 0x18, 0x21, 0x22, 0x24, 0x28, 0x41, 0x42, 0x44, 0x48,
};

static char s_pick_path[96];
static int s_pick_stage;
static int s_agreed;
static int s_splash; /* a Doubles match agreed at the splash: 1 until the splash scene ends, 2 until the match starts */
static char s_play_copy[96];
static const char* s_notice = ""; /* the last online match's outcome, for the tile's hint (sb_play.c) */

static struct {
    int initiator;
    unsigned k;
    unsigned char last_reply;
    int have_reply;
} s_x;

#ifdef MU_NO_SLIPPI
static int sb_on_opp_chat(void) { return 0; }
static void sb_on_send(unsigned char id) { (void) id; }
static int sb_on_host(const unsigned char* p, unsigned n, unsigned char* r, unsigned cap, unsigned* got)
{
    (void) p, (void) n, (void) r, (void) cap;
    *got = 0;
    return -1;
}
#else
/* The host's Stage Builder transfer: 0 on success. A host without it answers "unknown command". */
static int sb_on_host(const unsigned char* p, unsigned n, unsigned char* r, unsigned cap, unsigned* got)
{
    *got = 0;
    return mu_slippi_cmd(SB_ON_CMD, p, n, r, cap, got);
}
static int sb_on_opp_chat(void)
{
    MuMatchState m;
    if (mu_slippi_load_match_state(&m) != 0) {
        return 0;
    }
    return m.opp_chat_msg;
}
static void sb_on_send(unsigned char id) { mu_slippi_send_chat(id); }
#endif

/* ---- SHA-256 ------------------------------------------------------------------------------------------------- */

typedef struct SbSha {
    uint32_t h[8];
    uint64_t len;
    unsigned char buf[64];
    uint32_t used;
} SbSha;

static const uint32_t sb_sha_k[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98,
    0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
    0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8,
    0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819,
    0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
    0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7,
    0xc67178f2,
};

#define SB_ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void sb_sha_block(SbSha* s, const unsigned char* p)
{
    uint32_t w[64], a, b, c, d, e, f, g, h;
    for (int i = 0; i < 16; i++) {
        w[i] = (uint32_t) p[4 * i] << 24 | (uint32_t) p[4 * i + 1] << 16 | (uint32_t) p[4 * i + 2] << 8 | p[4 * i + 3];
    }
    for (int i = 16; i < 64; i++) {
        const uint32_t s0 = SB_ROR(w[i - 15], 7) ^ SB_ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const uint32_t s1 = SB_ROR(w[i - 2], 17) ^ SB_ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4], f = s->h[5], g = s->h[6], h = s->h[7];
    for (int i = 0; i < 64; i++) {
        const uint32_t t1 = h + (SB_ROR(e, 6) ^ SB_ROR(e, 11) ^ SB_ROR(e, 25)) + ((e & f) ^ (~e & g)) + sb_sha_k[i] + w[i];
        const uint32_t t2 = (SB_ROR(a, 2) ^ SB_ROR(a, 13) ^ SB_ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g, g = f, f = e, e = d + t1, d = c, c = b, b = a, a = t1 + t2;
    }
    s->h[0] += a, s->h[1] += b, s->h[2] += c, s->h[3] += d, s->h[4] += e, s->h[5] += f, s->h[6] += g, s->h[7] += h;
}

static void sb_sha_init(SbSha* s)
{
    static const uint32_t iv[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                    0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    memcpy(s->h, iv, sizeof(iv));
    s->len = 0;
    s->used = 0;
}

static void sb_sha_add(SbSha* s, const unsigned char* p, size_t n)
{
    s->len += n;
    while (n > 0) {
        size_t take = 64u - s->used;
        if (take > n) {
            take = n;
        }
        memcpy(s->buf + s->used, p, take);
        s->used += (uint32_t) take, p += take, n -= take;
        if (s->used == 64u) {
            sb_sha_block(s, s->buf);
            s->used = 0;
        }
    }
}

static void sb_sha_end(SbSha* s, unsigned char out[32])
{
    const uint64_t bits = s->len * 8u;
    unsigned char pad = 0x80, len[8];
    sb_sha_add(s, &pad, 1);
    pad = 0;
    while (s->used != 56u) {
        sb_sha_add(s, &pad, 1);
    }
    for (int i = 0; i < 8; i++) {
        len[i] = (unsigned char) (bits >> (56 - 8 * i));
    }
    sb_sha_add(s, len, 8);
    for (int i = 0; i < 8; i++) {
        out[4 * i] = (unsigned char) (s->h[i] >> 24), out[4 * i + 1] = (unsigned char) (s->h[i] >> 16);
        out[4 * i + 2] = (unsigned char) (s->h[i] >> 8), out[4 * i + 3] = (unsigned char) s->h[i];
    }
}

/* ---- the stage's identity ------------------------------------------------------------------------------------ */

static uint32_t sb_on_rd16(const unsigned char* p) { return (uint32_t) p[0] | (uint32_t) p[1] << 8; }
static uint32_t sb_on_rd32(const unsigned char* p) { return sb_on_rd16(p) | sb_on_rd16(p + 2) << 16; }

/* The stage.json in a .sbstage (a stored zip, as stagebuilder/sb_editor.c reads it), into json: its length, 0 if
 * there is none. buf holds the file (SB_ON_MAX_FILE). */
static uint32_t sb_on_read_json(const char* path, unsigned char* buf, const unsigned char** json)
{
    void* f = sb_o_fopen(path, "rb");
    if (f == NULL) {
        return 0;
    }
    const size_t n = sb_o_fread(buf, 1, SB_ON_MAX_FILE, f);
    sb_o_fclose(f);
    if (n < 22u || n >= SB_ON_MAX_FILE) {
        return 0;
    }
    size_t eocd = n - 22u;
    const size_t stop = n > 22u + 1024u ? n - 22u - 1024u : 0u;
    while (sb_on_rd32(buf + eocd) != 0x06054b50u) {
        if (eocd == stop) {
            return 0;
        }
        eocd--;
    }
    const uint32_t count = sb_on_rd16(buf + eocd + 10), cd_off = sb_on_rd32(buf + eocd + 16);
    /* As the importer (sb_editor_import_sbstage), which plays the file: at most 3 entries, each name once, so the
     * stage.json this key is made from is the one the game loads. */
    if (count == 0u || count > 3u) {
        return 0;
    }
    const unsigned char* found = NULL;
    uint32_t found_len = 0;
    size_t at = cd_off;
    for (uint32_t i = 0; i < count; i++) {
        if (at + 46u > eocd || sb_on_rd32(buf + at) != 0x02014b50u) {
            return 0;
        }
        const uint32_t method = sb_on_rd16(buf + at + 10), csize = sb_on_rd32(buf + at + 20);
        const uint32_t usize = sb_on_rd32(buf + at + 24), nlen = sb_on_rd16(buf + at + 28);
        const uint32_t xlen = sb_on_rd16(buf + at + 30), clen = sb_on_rd16(buf + at + 32);
        const uint32_t loff = sb_on_rd32(buf + at + 42);
        if (at + 46u + nlen > eocd) {
            return 0;
        }
        if (nlen == 10u && memcmp(buf + at + 46u, "stage.json", 10) == 0) {
            if (found != NULL || method != 0u || csize != usize || usize == 0u || usize > SB_IMPORT_MAX_JSON ||
                (size_t) loff + 30u > cd_off || sb_on_rd32(buf + loff) != 0x04034b50u)
            {
                return 0; /* stage.json twice: the importer refuses the file */
            }
            const size_t data = loff + 30u + sb_on_rd16(buf + loff + 26) + sb_on_rd16(buf + loff + 28);
            if (data + usize > cd_off) {
                return 0;
            }
            found = buf + data;
            found_len = usize;
        }
        at += 46u + nlen + xlen + clen;
    }
    if (found != NULL) {
        *json = found;
    }
    return found_len;
}

/* SHA-256(StageBuilder/VERSION, stage.json). The release's version goes in too, as the base stage each game makes
 * for itself comes from that release's plan. */
static void sb_on_json_hash(const unsigned char* json, uint32_t len, unsigned char out[32])
{
    unsigned char v[256];
    SbSha s;
    sb_sha_init(&s);
    void* f = sb_o_fopen("StageBuilder/VERSION", "rb");
    if (f != NULL) {
        const size_t n = sb_o_fread(v, 1, sizeof(v), f);
        sb_o_fclose(f);
        sb_sha_add(&s, v, n);
    }
    sb_sha_add(&s, (const unsigned char*) "\0sbstage-json\0", 14);
    sb_sha_add(&s, json, len);
    sb_sha_end(&s, out);
}

static uint64_t sb_on_key(const unsigned char d[32])
{
    uint64_t h = 0;
    for (int i = 0; i < 8; i++) {
        h = h << 8 | d[i];
    }
    return h != 0 ? h : 1;
}

/* The key of the stage in a .sbstage (0 if it cannot be read); its stage.json into *json_copy (malloc'd) if asked. */
static uint64_t sb_on_file_key(const char* path, unsigned char** json_copy, uint32_t* json_len)
{
    unsigned char* buf = (unsigned char*) sb_o_malloc(SB_ON_MAX_FILE);
    if (buf == NULL) {
        return 0;
    }
    const unsigned char* json = NULL;
    const uint32_t n = sb_on_read_json(path, buf, &json);
    uint64_t h = 0;
    if (n != 0) {
        unsigned char d[32];
        sb_on_json_hash(json, n, d);
        h = sb_on_key(d);
        if (json_copy != NULL && (*json_copy = (unsigned char*) sb_o_malloc(n)) != NULL) {
            memcpy(*json_copy, json, n);
            *json_len = n;
        }
    }
    sb_o_free(buf);
    return h;
}

/* Whether the game will play the file (sb_editor_import_sbstage, as sb_play_begin loads it): a copy that has the key
 * but does not load would be played as the starter stage on this side only. */
static int sb_on_loads(const char* path)
{
    char err[48];
    SbEditor* probe = (SbEditor*) sb_o_malloc(sizeof(SbEditor));
    if (probe == NULL) {
        return 0;
    }
    sb_editor_init(probe, "Custom stage");
    const int ok = sb_editor_import_sbstage(probe, path, err, sizeof(err)) == 0;
    sb_o_free(probe);
    if (!ok) {
        OSReport("sb_online: %s has the stage's key but does not load (%s): not used\n", path, err);
    }
    return ok;
}

/* This player's copy of the stage with hash h, into s_play_copy: 1 if found. */
static int sb_on_find(uint64_t h)
{
    static const char* const dirs[4] = { SB_EXPORT_DIR, SB_IMPORT_DIR, SB_LIBRARY_DIR, SB_ON_DOWNLOAD_DIR };
    static char names[SB_IMPORT_MAX][SB_IMPORT_NAME];
    char path[96];
    for (int d = 0; d < 4; d++) {
        const uint32_t k = sb_list_sbstage(dirs[d], names, SB_IMPORT_MAX);
        for (uint32_t i = 0; i < k; i++) {
            snprintf(path, sizeof(path), "%s/%s", dirs[d], names[i]);
            if (sb_on_file_key(path, NULL, NULL) == h && sb_on_loads(path)) {
                snprintf(s_play_copy, sizeof(s_play_copy), "%s", path);
                return 1;
            }
        }
    }
    return 0;
}

/* ---- the host's transfer (phase B) ------------------------------------------------------------------------------ */

static int s_host_transfer; /* this match: the host carries the transfer */
static int s_downloads_off; /* this match: a download was skipped, Opponent stages is off in the launcher */
static uint32_t sb_on_now_ms(void);
static void sb_on_wait_ms(uint32_t ms);

static void sb_on_be32(unsigned char* p, uint32_t v)
{
    p[0] = (unsigned char) (v >> 24), p[1] = (unsigned char) (v >> 16), p[2] = (unsigned char) (v >> 8);
    p[3] = (unsigned char) v;
}

static int sb_on_host_probe(void)
{
    unsigned char op = SB_ON_OP_PROBE, r[4];
    unsigned got = 0;
    return sb_on_host(&op, 1, r, sizeof(r), &got) == 0 && got >= 1 && r[0] >= 1;
}

/* The proposer's host keeps the stage.json to send if the opponent asks for it (empty: nothing offered). */
static void sb_on_offer(uint64_t key, const unsigned char* json, uint32_t len)
{
    unsigned char b[5 + SB_ON_CHUNK], r[8];
    unsigned got = 0;
    b[0] = SB_ON_OP_OFFER_BEGIN;
    for (int i = 0; i < 8; i++) {
        b[1 + i] = (unsigned char) (key >> (56 - 8 * i));
    }
    sb_on_be32(b + 9, json != NULL ? len : 0);
    if (sb_on_host(b, 13, r, sizeof(r), &got) != 0 || json == NULL) {
        return;
    }
    for (uint32_t at = 0; at < len; at += SB_ON_CHUNK) {
        const uint32_t n = len - at < SB_ON_CHUNK ? len - at : SB_ON_CHUNK;
        b[0] = SB_ON_OP_OFFER_PART;
        sb_on_be32(b + 1, at);
        memcpy(b + 5, json + at, n);
        if (sb_on_host(b, 5 + n, r, sizeof(r), &got) != 0) {
            return;
        }
    }
}

static uint32_t s_crc[256];

static uint32_t sb_on_crc32(const unsigned char* p, uint32_t n)
{
    if (s_crc[1] == 0) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) {
                c = c & 1u ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            }
            s_crc[i] = c;
        }
    }
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c = s_crc[(c ^ *p++) & 0xFFu] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFu;
}

static void sb_on_le16(unsigned char* p, uint32_t v) { p[0] = (unsigned char) v, p[1] = (unsigned char) (v >> 8); }
static void sb_on_le32(unsigned char* p, uint32_t v) { sb_on_le16(p, v), sb_on_le16(p + 2, v >> 16); }

/* A stored zip of stage.json (the bytes the opponent sent, already checked) and a meta.json of our own. */
static int sb_on_write_sbstage(const char* path, const unsigned char* json, uint32_t len)
{
    static const char meta[] = "{\n  \"format\": \"sbstage\",\n  \"format_version\": 1,\n"
                               "  \"name\": \"Downloaded stage\",\n  \"source\": \"online\"\n}\n";
    const char* names[2] = { "stage.json", "meta.json" };
    const unsigned char* data[2] = { json, (const unsigned char*) meta };
    const uint32_t sizes[2] = { len, (uint32_t) (sizeof(meta) - 1) };
    uint32_t crcs[2], offs[2], at = 0;
    unsigned char h[46];
    void* f = sb_o_fopen(path, "wb");
    if (f == NULL) {
        return 0;
    }
    int ok = 1;
    for (int i = 0; i < 2; i++) {
        const uint32_t nl = (uint32_t) strlen(names[i]);
        crcs[i] = sb_on_crc32(data[i], sizes[i]);
        offs[i] = at;
        memset(h, 0, 30);
        sb_on_le32(h, 0x04034b50u);
        sb_on_le16(h + 4, 20);
        sb_on_le32(h + 14, crcs[i]);
        sb_on_le32(h + 18, sizes[i]);
        sb_on_le32(h + 22, sizes[i]);
        sb_on_le16(h + 26, nl);
        ok &= sb_o_fwrite(h, 1, 30, f) == 30 && sb_o_fwrite(names[i], 1, nl, f) == nl &&
              sb_o_fwrite(data[i], 1, sizes[i], f) == sizes[i];
        at += 30u + nl + sizes[i];
    }
    const uint32_t cd = at;
    for (int i = 0; i < 2; i++) {
        const uint32_t nl = (uint32_t) strlen(names[i]);
        memset(h, 0, 46);
        sb_on_le32(h, 0x02014b50u);
        sb_on_le16(h + 4, 20);
        sb_on_le16(h + 6, 20);
        sb_on_le32(h + 16, crcs[i]);
        sb_on_le32(h + 20, sizes[i]);
        sb_on_le32(h + 24, sizes[i]);
        sb_on_le16(h + 28, nl);
        sb_on_le32(h + 42, offs[i]);
        ok &= sb_o_fwrite(h, 1, 46, f) == 46 && sb_o_fwrite(names[i], 1, nl, f) == nl;
        at += 46u + nl;
    }
    memset(h, 0, 22);
    sb_on_le32(h, 0x06054b50u);
    sb_on_le16(h + 8, 2);
    sb_on_le16(h + 10, 2);
    sb_on_le32(h + 12, at - cd);
    sb_on_le32(h + 16, cd);
    ok &= sb_o_fwrite(h, 1, 22, f) == 22;
    sb_o_fclose(f);
    return ok;
}

/* The stage with key h from the opponent's host, saved to downloads/ and into s_play_copy: 1 if it is here now.
 * Nothing is written unless the bytes hash to h and the stage parses (sb_editor_import_sbstage, as Load stage). */
static int sb_on_download(uint64_t h)
{
    unsigned char b[16], r[8];
    unsigned got = 0;
    b[0] = SB_ON_OP_FETCH;
    for (int i = 0; i < 8; i++) {
        b[1 + i] = (unsigned char) (h >> (56 - 8 * i));
    }
    if (sb_on_host(b, 9, r, sizeof(r), &got) != 0 || got < 1 || r[0] != 0) {
        if (got >= 1 && r[0] == SB_ON_FETCH_OFF) {
            s_downloads_off = 1; /* the player has Opponent stages off in the launcher */
        }
        return 0;
    }
    uint32_t len = 0;
    const uint32_t t = sb_on_now_ms();
    for (;;) {
        sb_on_wait_ms(20);
        b[0] = SB_ON_OP_STATUS;
        if (sb_on_host(b, 1, r, sizeof(r), &got) != 0 || got < 5 || r[0] >= 2) {
            OSReport("sb_online: the opponent's host has no such stage\n");
            return 0;
        }
        if (r[0] == 1) {
            len = (uint32_t) r[1] << 24 | (uint32_t) r[2] << 16 | (uint32_t) r[3] << 8 | r[4];
            break;
        }
        if (sb_on_now_ms() - t >= SB_ON_FETCH_MS) {
            OSReport("sb_online: the stage did not arrive\n");
            return 0;
        }
    }
    if (len == 0 || len > SB_IMPORT_MAX_JSON) {
        return 0;
    }
    unsigned char* json = (unsigned char*) sb_o_malloc(len);
    if (json == NULL) {
        return 0;
    }
    int ok = 1;
    for (uint32_t at = 0; at < len && ok; at += SB_ON_CHUNK) {
        static unsigned char part[SB_ON_CHUNK + 64];
        const uint32_t n = len - at < SB_ON_CHUNK ? len - at : SB_ON_CHUNK;
        b[0] = SB_ON_OP_READ;
        sb_on_be32(b + 1, at);
        ok = sb_on_host(b, 5, part, sizeof(part), &got) == 0 && got == n;
        if (ok) {
            memcpy(json + at, part, n);
        }
    }
    if (!ok) {
        OSReport("sb_online: reading the stage from the host failed\n");
    }
    unsigned char d[32];
    if (ok) {
        sb_on_json_hash(json, len, d);
        ok = sb_on_key(d) == h;
        if (!ok) {
            OSReport("sb_online: the stage sent does not match its key: refused\n");
        }
    }
    char path[96], tmp[100];
    snprintf(path, sizeof(path), SB_ON_DOWNLOAD_DIR "/%08x%08x.sbstage", (unsigned) (h >> 32), (unsigned) h);
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    if (ok) {
        sb_o_mkdir("Mods");
        sb_o_mkdir("Mods/StageBuilder");
        sb_o_mkdir(SB_ON_DOWNLOAD_DIR);
        /* room: the first download by name goes (only ever files in downloads/ named by this code) */
        static char names[SB_IMPORT_MAX][SB_IMPORT_NAME];
        const uint32_t k = sb_list_sbstage(SB_ON_DOWNLOAD_DIR, names, SB_IMPORT_MAX);
        if (k >= SB_ON_DOWNLOADS_KEEP) {
            char old[96];
            snprintf(old, sizeof(old), SB_ON_DOWNLOAD_DIR "/%s", names[0]);
            sb_o_remove(old);
        }
        ok = sb_on_write_sbstage(tmp, json, len);
    }
    sb_o_free(json);
    if (ok) {
        char err[48] = "out of memory";
        SbEditor* probe = (SbEditor*) sb_o_malloc(sizeof(SbEditor));
        ok = probe != NULL;
        if (ok) {
            sb_editor_init(probe, "Downloaded stage");
            ok = sb_editor_import_sbstage(probe, tmp, err, sizeof(err)) == 0;
            sb_o_free(probe);
        }
        if (!ok) {
            OSReport("sb_online: the stage sent does not load (%s): refused\n", err);
        }
    }
    if (ok) {
        sb_o_remove(path); /* Windows rename does not replace */
        ok = sb_o_rename(tmp, path) == 0;
    }
    if (!ok) {
        sb_o_remove(tmp);
        return 0;
    }
    snprintf(s_play_copy, sizeof(s_play_copy), "%s", path);
    OSReport("sb_online: downloaded the opponent's stage to %s\n", path);
    return 1;
}

/* ---- quick chat, as maker/platform/online_sync.c ---------------------------------------------------------------- */

static uint32_t sb_on_now_ms(void) { return (uint32_t) (OSGetTime() / (OS_TIMER_CLOCK / 1000)); }

static void sb_on_wait_ms(uint32_t ms)
{
    const uint32_t t = sb_on_now_ms();
    while (sb_on_now_ms() - t < ms) {
        mu_poll(); /* the network and the retrace go on while the game waits */
    }
}

/* A message 0..15, -1 none, -2 the opponent has quick chat off. */
static int sb_on_poll(void)
{
    const int id = sb_on_opp_chat();
    if (id == 0) {
        return -1;
    }
    if (id == SB_ON_CHAT_DISABLED) {
        return -2;
    }
    for (int i = 0; i < 16; i++) {
        if (sb_on_chat_ids[i] == id) {
            return i;
        }
    }
    return -1;
}

static unsigned char sb_on_msg(unsigned k, unsigned data) { return sb_on_chat_ids[((k & 1u) << 3) | (data & 7u)]; }

/* 1v1: the opponent's game said it proposes no custom stage for this match (SB_ON_K_PLAIN with key 0, over the hosts'
 * channel). -1 while there is no such channel to it (an older game), and the quick chat listen runs its full time. */
static int s_none_port = -1;
static void sb_on_tally(uint64_t h, int port, int* answered, int* have, int* missing, int* decision);
static int sb_on_peer_none(void)
{
    int answered, have, missing, decision;
    if (s_none_port < 0) {
        return 0;
    }
    sb_on_tally(0, s_none_port, &answered, &have, &missing, &decision);
    return decision == 2;
}

static void sb_on_flush(uint32_t ms)
{
    const uint32_t t = sb_on_now_ms();
    while (sb_on_now_ms() - t < ms && !sb_on_peer_none()) {
        sb_on_wait_ms(5);
        (void) sb_on_poll();
    }
}

/* Exchanges n symbols each way, the initiator first. A responder's first message must be the proposal's tag (other
 * chat is not answered). before_reply, if set, runs when the responder has symbol `at` and before it answers it (its
 * answer is then out[at]). Returns 1 on success. */
static int sb_on_phase(unsigned char* out, unsigned char* in, int n, uint32_t first_ms, int at,
                       void (*before_reply)(unsigned char* out, const unsigned char* in))
{
    uint32_t limit = first_ms;
    for (int i = 0; i < n; i++) {
        const unsigned k = s_x.k;
        uint32_t start = sb_on_now_ms(), sent = 0;
        if (s_x.initiator) {
            sb_on_send(sb_on_msg(k, out[i]));
            sent = sb_on_now_ms();
        }
        for (;;) {
            sb_on_wait_ms(2);
            const int m = sb_on_poll();
            if (m == -2) {
                OSReport("sb_online: the opponent has quick chat off\n");
                return 0;
            }
            if (m >= 0) {
                const unsigned char data = (unsigned char) (m & 7);
                if (!s_x.initiator && k == 0 && data != SB_ON_MAGIC0) {
                    /* not a proposal: older chat (Melee Maker's), not answered */
                } else if ((unsigned) ((m >> 3) & 1) == (k & 1u)) {
                    in[i] = data;
                    if (!s_x.initiator) {
                        if (before_reply != NULL && i == at) {
                            before_reply(out, in);
                        }
                        s_x.last_reply = sb_on_msg(k, out[i]);
                        s_x.have_reply = 1;
                        sb_on_send(s_x.last_reply);
                    }
                    break;
                } else if (!s_x.initiator && s_x.have_reply) {
                    sb_on_send(s_x.last_reply); /* our answer got lost: the previous message again */
                }
            }
            if (s_x.initiator && sb_on_now_ms() - sent >= SB_ON_RESEND_MS) {
                sb_on_send(sb_on_msg(k, out[i]));
                sent = sb_on_now_ms();
            }
            if (!s_x.initiator && k == 0 && !s_x.have_reply && sb_on_peer_none()) {
                return 0; /* nothing will be proposed */
            }
            if (sb_on_now_ms() - start >= limit) {
                OSReport("sb_online: no answer to message %u\n", k);
                return 0;
            }
        }
        s_x.k = k + 1u;
        limit = SB_ON_PROGRESS_MS;
    }
    return 1;
}

/* The responder's check, between the proposal's last symbol and its answer to the question that follows. */
static uint64_t s_offer;
static int s_have;

static void sb_on_unpack(const unsigned char* syms, uint64_t* h)
{
    uint64_t v = 0;
    for (int i = 0; i < 64; i++) {
        v = v << 1 | ((syms[i / 3] >> (2 - i % 3)) & 1u);
    }
    *h = v;
}

static void sb_on_pack(unsigned char* syms, uint64_t h)
{
    memset(syms, 0, SB_ON_HASH_SYMS);
    for (int i = 0; i < 64; i++) {
        syms[i / 3] |= (unsigned char) (((h >> (63 - i)) & 1u) << (2 - i % 3));
    }
}

/* ---- the exchange ---------------------------------------------------------------------------------------------- */

/* Initiator: the proposal, the question, the decision. Returns 1 to play the custom stage. */
static int sb_on_propose(uint64_t h, uint32_t first_ms)
{
    unsigned char out[SB_ON_P1_SYMS], in[SB_ON_P1_SYMS];
    out[0] = SB_ON_MAGIC0;
    out[1] = SB_ON_MAGIC1;
    sb_on_pack(out + 2, h);
    s_x.initiator = 1;
    if (!sb_on_phase(out, in, SB_ON_P1_SYMS, first_ms, -1, NULL)) {
        s_notice = "no answer";
        return 0;
    }
    unsigned char q = 0, a = 0;
    if (!sb_on_phase(&q, &a, 1, SB_ON_CHECK_MS, -1, NULL)) {
        s_notice = "no answer";
        return 0;
    }
    const int play = a == 1;
    /* The decision, a few times: the responder plays only if one arrives. */
    for (int i = 0; i < 4; i++) {
        sb_on_send(sb_on_msg(s_x.k, play ? 1u : 2u));
        sb_on_wait_ms(40);
    }
    s_notice = play ? "" : "they lack it";
    return play;
}

static void sb_on_check(unsigned char* out, const unsigned char* in)
{
    (void) in;
    out[0] = (unsigned char) (s_have ? 1 : 0);
}

/* Whether external stage `stage` is a Stage Builder host (sb_editor.c's: Battlefield, Final Destination, Dream Land,
 * Yoshi's Story, Fountain of Dreams): only a match there can play a custom stage. */
static int sb_on_is_host(int stage)
{
    return sb_editor_host_of_stage(stage) >= 0;
}

static int sb_on_file_host(const char* path); /* below: a stage file's host, 0 if it does not load */

/* A stage found or downloaded for an offer is played only on its own host: an offer is the opponent's word, and a
 * stage on another host's base stage is not what the proposer plays. */
static int sb_on_fits(int stage)
{
    const int host = sb_on_file_host(s_play_copy);
    if (host != stage) {
        OSReport("sb_online: %s is for stage %d, the match is on %d: not played\n", s_play_copy, host, stage);
        return 0;
    }
    return 1;
}

/* Responder: listens up to listen_ms for a proposal. Returns 1 to play the custom stage, 0 for the plain one, -1 if
 * no proposal came. */
static int sb_on_answer(uint32_t listen_ms, int stage)
{
    unsigned char out[SB_ON_P1_SYMS], in[SB_ON_P1_SYMS];
    memset(out, 0, sizeof(out));
    s_x.initiator = 0;
    s_x.have_reply = 0;
    if (!sb_on_phase(out, in, 1, listen_ms, -1, NULL)) {
        return -1;
    }
    if (!sb_on_phase(out + 1, in + 1, SB_ON_P1_SYMS - 1, SB_ON_PROGRESS_MS, -1, NULL) ||
        in[1] != SB_ON_MAGIC1)
    {
        s_notice = "no answer";
        return 0;
    }
    sb_on_unpack(in + 2, &s_offer);
    s_have = 0;
    int downloaded = 0, found = sb_on_find(s_offer);
    if (!found && s_host_transfer) {
        found = downloaded = sb_on_download(s_offer);
    }
    if (found && sb_on_fits(stage)) {
        sb_base_prepare(stage);
        s_have = sb_base_ready(stage);
    }
    OSReport("sb_online: offered %08x%08x: %s\n", (unsigned) (s_offer >> 32), (unsigned) s_offer,
             s_have ? s_play_copy : "not here");
    unsigned char q = 0, a = 0;
    if (!sb_on_phase(&a, &q, 1, SB_ON_CHECK_MS, 0, sb_on_check)) {
        s_notice = "no answer";
        return 0;
    }
    /* The decision. */
    const uint32_t t = sb_on_now_ms();
    while (sb_on_now_ms() - t < 2000u) {
        sb_on_wait_ms(2);
        const int m = sb_on_poll();
        if (m < 0) {
            continue;
        }
        if ((unsigned) ((m >> 3) & 1) == (s_x.k & 1u)) {
            const int play = (m & 7) == 1;
            s_notice = play ? (downloaded ? "got their stage" : "")
                            : s_have ? "no answer" : s_downloads_off ? "downloads off" : "you lack theirs";
            return play && s_have;
        }
        if (s_x.have_reply) {
            sb_on_send(s_x.last_reply);
        }
    }
    s_notice = "no answer";
    return 0;
}

/* The stage the match is on (external id, from Slippi's game info), and the two players' slots. */
static int sb_on_stage(int* local, int* remote)
{
#ifdef MU_NO_SLIPPI
    (void) local, (void) remote;
    return -1;
#else
    MuMatchState m;
    if (mu_slippi_load_match_state(&m) != 0) {
        return -1;
    }
    *local = m.local_index;
    *remote = m.remote_index;
    return (int) ((unsigned) m.game_info[0xE] << 8 | m.game_info[0xF]);
#endif
}

/* ---- several opponents (a Friends room of 3 to 6): agreement over the hosts' channel ----------------------------- */

static void sb_on_key8(unsigned char* b, uint64_t h)
{
    for (int i = 0; i < 8; i++) {
        b[i] = (unsigned char) (h >> (56 - 8 * i));
    }
}

static uint64_t sb_on_unkey8(const unsigned char* b)
{
    uint64_t h = 0;
    for (int i = 0; i < 8; i++) {
        h = h << 8 | b[i];
    }
    return h;
}

/* The other games in this match (one per connection) and those whose host takes Stage Builder messages; this game's
 * port. -1 when this host has no such operation (an older Stage Builder host). */
static int s_match_kind; /* the last sb_on_peers: 2 a YouGame Doubles match, 1 another Friends lobby match, 0 other */

static int sb_on_peers(int* takers, int* port)
{
    unsigned char op = SB_ON_OP_PEERS, r[8];
    unsigned got = 0;
    s_match_kind = 0;
    if (sb_on_host(&op, 1, r, sizeof(r), &got) != 0 || got < 3) {
        return -1;
    }
    *takers = r[1];
    *port = r[2];
    s_match_kind = got >= 4 ? r[3] : 0;
    return r[0];
}

/* Sends kind (SB_ON_K_*) about the stage with key h to every other game that takes it. */
static void sb_on_say(unsigned kind, uint64_t h)
{
    unsigned char b[10], r[4];
    unsigned got = 0;
    b[0] = SB_ON_OP_SAY;
    b[1] = (unsigned char) kind;
    sb_on_key8(b + 2, h);
    (void) sb_on_host(b, sizeof(b), r, sizeof(r), &got);
}

/* The proposal heard from the lowest port: that port, with its key in *h, or -1. */
static int sb_on_heard(uint64_t* h)
{
    unsigned char op = SB_ON_OP_HEARD, r[16];
    unsigned got = 0;
    if (sb_on_host(&op, 1, r, sizeof(r), &got) != 0 || got != 10 || r[0] != 1) {
        return -1;
    }
    *h = sb_on_unkey8(r + 2);
    return r[1];
}

/* About the stage with key h: how many other games answered (asking for it counts), have it, lack it; and what the
 * game at `port` decided (0 nothing yet, 1 play, 2 plain). */
static void sb_on_tally(uint64_t h, int port, int* answered, int* have, int* missing, int* decision)
{
    unsigned char b[10], r[8];
    unsigned got = 0;
    b[0] = SB_ON_OP_TALLY;
    sb_on_key8(b + 1, h);
    b[9] = (unsigned char) port;
    *answered = *have = *missing = *decision = 0;
    if (sb_on_host(b, sizeof(b), r, sizeof(r), &got) == 0 && got == 4) {
        *answered = r[0], *have = r[1], *missing = r[2], *decision = r[3];
    }
}

/* Forget what the other games proposed, answered and decided (after a match). */
static void sb_on_reset(void)
{
    unsigned char op = SB_ON_OP_RESET, r[4];
    unsigned got = 0;
    (void) sb_on_host(&op, 1, r, sizeof(r), &got);
}

static int s_play_host; /* the host of the stage sb_on_group agreed to play (a host's stage id) */

/* The agreement with `games` other games, every one of them taking Stage Builder messages. mine: this game's pick's
 * key (0: none), its copy already in s_play_copy and offered to the host. Returns 1 to play the custom stage (the copy
 * in s_play_copy, on host s_play_host), 0 for the plain host stage. stage: the match's host stage, or 0 when the
 * stage found decides it (a Doubles match, sb_online_splash). */
static int sb_on_group(uint64_t mine, int stage, int games, int my_port)
{
    const uint32_t t = sb_on_now_ms();
    s_play_host = stage;
    int proposing = mine != 0;
    int answered_port = -1, have = 0, downloaded = 0;
    uint64_t answered_key = 0;
    if (proposing) {
        sb_on_say(SB_ON_K_PROPOSE, mine);
    }
    for (;;) {
        sb_on_wait_ms(20);
        const uint32_t elapsed = sb_on_now_ms() - t;
        uint64_t heard = 0;
        const int port = sb_on_heard(&heard);
        if (proposing && port >= 0 && port < my_port) {
            /* Another game proposed too (it should not happen: only a Friends room's host picks): the lower port
             * goes first, this game answers it. */
            OSReport("sb_online: port %d proposed too, answering it\n", port);
            proposing = 0;
        }
        int answered = 0, yes = 0, no = 0, decision = 0;
        if (proposing) {
            sb_on_tally(mine, my_port, &answered, &yes, &no, &decision);
            const int all = yes >= games;
            if (all || no > 0 || (answered < games && elapsed >= SB_ON_CONTACT_MS) || elapsed >= SB_ON_CHECK_MS) {
                sb_on_say(all ? SB_ON_K_PLAY : SB_ON_K_PLAIN, mine);
                OSReport("sb_online: %d of %d have the stage, %d lack it: %s\n", yes, games, no,
                         all ? "custom stage" : "plain stage");
                s_notice = all ? "" : no > 0 ? "someone lacks it" : "no answer";
                return all;
            }
            continue;
        }
        if (port < 0) {
            if (elapsed >= SB_ON_LISTEN_MS) {
                return 0; /* nobody proposed: the plain stage, nothing to tell */
            }
            continue;
        }
        if (port != answered_port || heard != answered_key) {
            /* A proposal (or a lower port's, after ours): look for the stage, download it if this game may. */
            s_play_copy[0] = '\0';
            downloaded = 0;
            int found = sb_on_find(heard);
            if (!found && s_host_transfer) {
                found = downloaded = sb_on_download(heard);
            }
            have = 0;
            if (found) {
                const int host = stage != 0 ? (sb_on_fits(stage) ? stage : 0) : sb_on_file_host(s_play_copy);
                if (host != 0) {
                    sb_base_prepare(host);
                    have = sb_base_ready(host);
                    s_play_host = host;
                }
            }
            OSReport("sb_online: port %d offered %08x%08x: %s\n", port, (unsigned) (heard >> 32), (unsigned) heard,
                     have ? s_play_copy : "not here");
            sb_on_say(have ? SB_ON_K_HAVE : SB_ON_K_MISSING, heard);
            answered_port = port;
            answered_key = heard;
        }
        sb_on_tally(heard, port, &answered, &yes, &no, &decision);
        if (decision == 1) {
            if (!have) {
                OSReport("sb_online: the proposer decided to play a stage this game lacks: plain stage\n");
            }
            s_notice = have ? (downloaded ? "got their stage" : "") : "you lack theirs";
            return have;
        }
        if (decision == 2 || elapsed >= SB_ON_GROUP_DECIDE_MS) {
            s_notice = !have ? (s_downloads_off ? "downloads off" : "you lack theirs")
                             : decision == 2 ? "someone lacks it" : "no answer";
            return 0;
        }
    }
}

/* ---- entry points ---------------------------------------------------------------------------------------------- */

/* sb_play.c: a custom stage picked on the online stage select, played only if the opponent has it too. */
void sb_online_pick(const char* path, int host_stage)
{
    snprintf(s_pick_path, sizeof(s_pick_path), "%s", path != NULL ? path : "");
    s_pick_stage = host_stage;
    s_notice = "";
}

/* sb_play.c: the stage select starts again: no pick. */
void sb_online_clear(void)
{
    s_pick_path[0] = '\0';
    s_pick_stage = 0;
}

/* sb_play.c: the tile's hint after an online match: why the custom stage did not play, or "". */
const char* sb_online_notice(void) { return s_notice; }

void sb_online_notice_clear(void) { s_notice = ""; }


/* sb_base.c: the players agreed to play a custom stage in this online match. */
int sb_online_agreed(void) { return s_agreed; }

/* The tile is offered on the online stage select in Slippi Direct only: players who know each other, 1v1 or a
 * YouGame Friends room (which is Direct for this game; only its host's stage select takes input). */
int sb_online_offered(void) { return mu_slippi_selected_mode() == SB_ON_DIRECT; }

/* maker/platform/hooks.c: a scene starts, its stage not loaded yet. */
void sb_online_scene_enter(void)
{
    if (!mu_slippi_in_online_game()) {
        return;
    }
    if (s_splash) {
        /* a Doubles match agreed before its splash: the splash (1) and then the match (2) keep its stage */
        if (s_splash == 2) {
            s_splash = 0;
        }
        return;
    }
    s_agreed = 0;
    sb_play_end();
    char pick[96];
    const int pick_stage = s_pick_stage;
    snprintf(pick, sizeof(pick), "%s", s_pick_path);
    sb_online_clear();
    if (mu_slippi_selected_mode() != SB_ON_DIRECT) {
        return;
    }
    int local = -1, remote = -1;
    const int stage = sb_on_stage(&local, &remote);
    if (!sb_on_is_host(stage)) {
        return;
    }
    s_host_transfer = sb_on_host_probe();
    /* How many other games: one is the quick chat exchange below, more is the agreement over the hosts (sb_on_group,
     * which needs every game's host to take Stage Builder messages). */
    int takers = 0, my_port = 0;
    const int games = s_host_transfer ? sb_on_peers(&takers, &my_port) : -1;
    const int group = games >= 2;
    if (s_match_kind == 2) {
        return; /* a Doubles match agrees at its splash (sb_online_splash) */
    }
    if (group && takers < games) {
        OSReport("sb_online: %d of %d other games take Stage Builder messages: plain stage\n", takers, games);
        if (pick[0] && pick_stage == stage) {
            s_notice = "someone lacks it";
        }
        return;
    }
    if (!group && (local > 1 || remote > 1 || local == remote)) {
        return;
    }
    uint64_t mine = 0;
    s_downloads_off = 0;
    s_play_copy[0] = '\0';
    if (pick[0] && pick_stage == stage) {
        sb_base_prepare(stage);
        if (sb_base_ready(stage)) {
            unsigned char* json = NULL;
            uint32_t len = 0;
            mine = sb_on_file_key(pick, s_host_transfer ? &json : NULL, &len);
            if (json != NULL) {
                sb_on_offer(mine, json, len); /* for the opponent's host to ask for */
                sb_o_free(json);
            }
        }
    }
    const uint32_t t = sb_on_now_ms();
    int play = 0;
    if (group) {
        if (mine != 0) {
            snprintf(s_play_copy, sizeof(s_play_copy), "%s", pick);
        }
        play = sb_on_group(mine, stage, games, my_port);
        if (s_host_transfer && mine != 0) {
            sb_on_offer(0, NULL, 0); /* as below: nothing offered during the match */
        }
        OSReport("sb_online: %s on stage %d with %d other games after %u ms%s%s\n",
                 play > 0 ? "custom stage" : "plain stage", stage, games, (unsigned) (sb_on_now_ms() - t),
                 play > 0 ? ": " : "", play > 0 ? s_play_copy : "");
        if (play > 0) {
            s_agreed = 1;
            sb_play_begin(s_play_copy);
        }
        return;
    }
    /* A Battlefield or Final Destination match with nobody's custom stage stood on a black screen for the whole listen,
     * 2.1 s (owner 12-19). Each game now says so at once when it proposes nothing, and the listen ends on it. */
    s_none_port = s_host_transfer && games == 1 && takers == 1 ? remote : -1;
    if (s_none_port >= 0 && mine == 0) {
        sb_on_say(SB_ON_K_PLAIN, 0);
    }
    s_x.k = 0;
    s_x.have_reply = 0;
    sb_on_flush(SB_ON_FLUSH_MS);
    if (mine != 0 && local == 0) {
        play = sb_on_propose(mine, SB_ON_CONTACT_MS);
        snprintf(s_play_copy, sizeof(s_play_copy), "%s", pick);
    } else if (mine != 0) {
        /* slot 1: slot 0's proposal goes first, if it has one */
        play = sb_on_answer(SB_ON_SECOND_MS, stage);
        if (play < 0) {
            s_x.k = 0;
            play = sb_on_propose(mine, SB_ON_CONTACT_MS - SB_ON_SECOND_MS);
            snprintf(s_play_copy, sizeof(s_play_copy), "%s", pick);
        }
    } else {
        play = sb_on_answer(SB_ON_LISTEN_MS, stage);
        if (play < 0) {
            play = 0; /* nobody proposed: the plain stage, nothing to tell */
        }
    }
    if (s_host_transfer && mine != 0) {
        /* The opponent had its one chance to download the stage during the check: nothing is offered during the
         * match itself, so a modified game cannot keep asking for it (the host also answers each peer once). */
        sb_on_offer(0, NULL, 0);
    }
    sb_on_flush(SB_ON_FLUSH_MS); /* the decision's repeats, before Melee Maker's second exchange */
    OSReport("sb_online: %s on stage %d after %u ms%s%s\n", play > 0 ? "custom stage" : "plain stage", stage,
             (unsigned) (sb_on_now_ms() - t), play > 0 ? ": " : "", play > 0 ? s_play_copy : "");
    if (play > 0) {
        s_agreed = 1;
        sb_play_begin(s_play_copy);
    }
}

/* maker/platform/hooks.c: a scene ends. After an online match on a custom stage, the stage goes. */
void sb_online_scene_exit(void)
{
    if (s_splash == 1) {
        s_splash = 2; /* the splash scene ends: the agreed stage goes on into the match */
        return;
    }
    if (s_host_transfer) {
        s_host_transfer = 0;
        sb_on_offer(0, NULL, 0); /* nothing offered any more */
        sb_on_reset();           /* and what the other games said about this match is over */
    }
    if (s_agreed) {
        s_agreed = 0;
        sb_play_end();
    }
}

/* ---- matchmade Doubles: the home's pick, and the agreement at the splash ---------------------------------------- */

static char s_dbl_path[96];   /* the Doubles home's custom stage, "" none */
static int s_dbl_stage;       /* its host's stage id */
static int s_dbl_index = -1;  /* its place in the list the last press saw */
static char s_dbl_line[48];

/* The .sbstage files a pick can choose from (exports, imports, downloads), into paths; their count. */
static int sb_on_dbl_list(char (*paths)[96], int max)
{
    static const char* const dirs[4] = { SB_EXPORT_DIR, SB_IMPORT_DIR, SB_LIBRARY_DIR, SB_ON_DOWNLOAD_DIR };
    static char names[SB_IMPORT_MAX][SB_IMPORT_NAME];
    int n = 0;
    for (int d = 0; d < 4 && n < max; d++) {
        const uint32_t k = sb_list_sbstage(dirs[d], names, SB_IMPORT_MAX);
        for (uint32_t i = 0; i < k && n < max; i++) {
            snprintf(paths[n++], 96, "%s/%s", dirs[d], names[i]);
        }
    }
    return n;
}

/* The stage's host (its stage id: 31, 32, 28, 8 or 2) if the file loads, else 0. */
static int sb_on_file_host(const char* path)
{
    if (path == NULL || !path[0]) {
        return 0;
    }
    char err[48];
    int host = 0;
    SbEditor* probe = (SbEditor*) sb_o_malloc(sizeof(SbEditor));
    if (probe == NULL) {
        return 0;
    }
    sb_editor_init(probe, "Custom stage");
    if (sb_editor_import_sbstage(probe, path, err, sizeof(err)) == 0) {
        host = sb_editor_host_stage(probe->doc.host);
    } else {
        OSReport("sb_online: %s does not load (%s)\n", path, err);
    }
    sb_o_free(probe);
    return host;
}

/* mu_friends4_css.inc, each frame of the Doubles home: D-Pad Right/Left steps through the stages (and "off") while the
 * home is idle (not searching, no match started). */
void sb_online_doubles_input(unsigned int trigger, int idle)
{
    const int step = (trigger & 0x2u) ? 1 : (trigger & 0x1u) ? -1 : 0; /* HSD_PAD_DPADRIGHT, HSD_PAD_DPADLEFT */
    if (!idle || step == 0) {
        return;
    }
    static char paths[4 * SB_IMPORT_MAX][96];
    const int n = sb_on_dbl_list(paths, 4 * SB_IMPORT_MAX);
    int at = s_dbl_index;
    if (at >= n) {
        at = -1;
    }
    /* -1 is "off"; a file that does not load is skipped, at most once round the list */
    for (int tries = 0; tries <= n; tries++) {
        at += step;
        if (at >= n) {
            at = -1;
        } else if (at < -1) {
            at = n - 1;
        }
        if (at < 0) {
            s_dbl_path[0] = '\0';
            s_dbl_stage = 0;
            break;
        }
        const int host = sb_on_file_host(paths[at]);
        if (host != 0) {
            snprintf(s_dbl_path, sizeof(s_dbl_path), "%s", paths[at]);
            s_dbl_stage = host;
            sb_base_prepare(host);
            break;
        }
    }
    s_dbl_index = at;
    s_notice = "";
    OSReport("sb_online: Doubles custom stage %s\n", s_dbl_path[0] ? s_dbl_path : "off");
}

/* The Doubles panel's row: the pick (or how to make one), and why it did not play last time. At most 30 letters. */
const char* sb_online_doubles_line(void)
{
    if (!s_dbl_path[0]) {
        return "D-Pad: custom stage";
    }
    /* the file's name without its folder and ".sbstage" (MSL has no strrchr / strstr under MU_NATIVE) */
    const char* name = s_dbl_path;
    for (const char* c = s_dbl_path; *c; c++) {
        if (*c == '/') {
            name = c + 1;
        }
    }
    size_t len = strlen(name);
    if (len > 8 && memcmp(name + len - 8, ".sbstage", 8) == 0) {
        len -= 8;
    }
    char shown[24];
    if (len > sizeof(shown) - 1) {
        len = sizeof(shown) - 1;
    }
    memcpy(shown, name, len);
    shown[len] = '\0';
    if (s_notice[0]) {
        snprintf(s_dbl_line, sizeof(s_dbl_line), "%.12s: %.16s", shown, s_notice);
    } else {
        snprintf(s_dbl_line, sizeof(s_dbl_line), "Stage: %.22s", shown);
    }
    return s_dbl_line;
}

/* mu_slippi_splash_init, after the match's setup is in the VS data: a Doubles match's agreement, before its stage is
 * preloaded. Returns the stage every game plays instead of the drawn one (its host's stage id), or 0 to keep the drawn
 * stage. */
int sb_online_splash(void)
{
    s_splash = 0;
    if (s_agreed) {
        s_agreed = 0; /* a match before this one that never reached its end hook */
        sb_play_end();
    }
    s_host_transfer = sb_on_host_probe();
    if (!s_host_transfer) {
        return 0;
    }
    int takers = 0, my_port = 0;
    const int games = sb_on_peers(&takers, &my_port);
    if (s_match_kind != 2 || games < 1) {
        /* Not a Doubles match: this splash agreed nothing, so its end must not reset what the opponent's game already
         * said about the match (sb_online_scene_exit): a guest lost "no custom stage" that way and waited 2.1 s. */
        s_host_transfer = 0;
        return 0;
    }
    s_downloads_off = 0;
    s_play_copy[0] = '\0';
    if (takers < games) {
        OSReport("sb_online: Doubles: %d of %d other games take Stage Builder messages: the drawn stage\n", takers,
                 games);
        if (s_dbl_path[0]) {
            s_notice = "someone lacks it";
        }
        return 0;
    }
    /* Every game gets this far; the agreement decides, and the splash's end and the match scene keep what it decided
     * (sb_online_scene_exit, sb_online_scene_enter). */
    s_splash = 1;
    uint64_t mine = 0;
    int stage = 0;
    if (s_dbl_path[0] && sb_on_is_host(s_dbl_stage)) {
        sb_base_prepare(s_dbl_stage);
        if (sb_base_ready(s_dbl_stage)) {
            unsigned char* json = NULL;
            uint32_t len = 0;
            mine = sb_on_file_key(s_dbl_path, &json, &len);
            if (json != NULL) {
                sb_on_offer(mine, json, len);
                sb_o_free(json);
            }
            if (mine != 0) {
                snprintf(s_play_copy, sizeof(s_play_copy), "%s", s_dbl_path);
                stage = s_dbl_stage;
            }
        }
    }
    const uint32_t t = sb_on_now_ms();
    const int play = sb_on_group(mine, stage, games, my_port);
    if (mine != 0) {
        sb_on_offer(0, NULL, 0);
    }
    OSReport("sb_online: Doubles: %s with %d other games after %u ms%s%s\n", play > 0 ? "custom stage" : "drawn stage",
             games, (unsigned) (sb_on_now_ms() - t), play > 0 ? ": " : "", play > 0 ? s_play_copy : "");
    if (play <= 0 || !sb_on_is_host(s_play_host)) {
        return 0;
    }
    s_agreed = 1;
    sb_play_begin(s_play_copy);
    return s_play_host;
}
