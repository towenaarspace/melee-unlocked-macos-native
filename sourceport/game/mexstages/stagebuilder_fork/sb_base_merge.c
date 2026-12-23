/* The in-game editor's base stage, made by the game itself: the release's overlay file
 * (StageBuilder/base_<host>.overlay.dat, melee-stagebuilder `hsdtool base-overlay`: everything the base stage adds,
 * baked into a stand-in host, no game data) joined onto the player's own retail stage file. The result is the same
 * stage `hsdtool bake <retail> <base plan>` makes, with the retail data the bake drops left in place, unreferenced:
 *
 *   - the map groups the host's roles use (static, movers, backgrounds) take the overlay's model, joint animations
 *     and collision links; their camera, lights and fog stay retail (Kit.ReplaceModel);
 *   - the host's other map groups keep their joints and joint animations but lose their meshes and material/shape
 *     animations (Bake.StripLeftovers);
 *   - the general points get the overlay's spawns, respawns, camera and blast zone; item spawns go (Bake.Points);
 *   - coll_data is the overlay's; the sb_behaviours and sb_stage_<host> roots are added.
 *
 * A version 2 overlay (a backdrop host: Dream Land, Yoshi's Story, Fountain of Dreams) also names the host's
 * backdrop groups, which are kept as they are but for the joints it lists (platform parts sharing a group with the
 * backdrop), which lose their meshes; and every group it does not replace loses its collision links, which name
 * the host's own collision groups (Bake.StripLeftovers).
 *
 * An HSD archive is a data block, a table of the data offsets that hold pointers (relocations), and named roots.
 * The join appends the overlay's data block after the retail one (its pointers shifted), keeps one bit per data word
 * for "holds a pointer", rewrites the few fields above, and writes the relocation table back from the bits (sorted,
 * as hsdtool writes it). Any input that does not look as expected fails with a reason: the game then plays the
 * plain stage. Plain C with no headers, so a host test (tests in .github/workflows/stagebuilder.yml) builds it too. */
#include "sb_base_merge.h"

#ifndef SB_MERGE_NO_HOST_ALLOC
void* sb_mg_malloc(__SIZE_TYPE__ n) __asm__("malloc");
void sb_mg_free(void* p) __asm__("free");
#endif

typedef unsigned char u8_t;
typedef unsigned int u32_t;

#define SB_NULLP 0xFFFFFFFFu
#define SB_JOINT 0x40u      /* HSD_Joint */
#define SB_MAPGOBJ 0x34u    /* struct UnkStageDat_x8_t */
#define SB_MAX_WALK 65536u  /* joints in one tree, a guard against cycles */
#define SB_MAX_POINTS 1024u
#define SB_ITEM_FIRST 127   /* PointType ItemSpawn1..ItemSpawn20 */
#define SB_ITEM_LAST 146

typedef struct SbArc {
    const u8_t* b;
    u32_t size, data, nrel, nroot, nref, rel_at, root_at, ref_at, str_at;
} SbArc;

typedef struct SbOut {
    u8_t* d;     /* the joined data block */
    u32_t* bits; /* one per word of d: holds a pointer */
    u32_t n;
} SbOut;

static u32_t be32(const u8_t* p)
{
    return (u32_t) p[0] << 24 | (u32_t) p[1] << 16 | (u32_t) p[2] << 8 | p[3];
}

static void put32(u8_t* p, u32_t v)
{
    p[0] = (u8_t) (v >> 24), p[1] = (u8_t) (v >> 16), p[2] = (u8_t) (v >> 8), p[3] = (u8_t) v;
}

static u32_t align32(u32_t v)
{
    return (v + 31u) & ~31u;
}

static void mg_copy(u8_t* to, const u8_t* from, u32_t n)
{
    for (u32_t i = 0; i < n; i++) {
        to[i] = from[i];
    }
}

static int mg_streq(const char* a, const char* b)
{
    while (*a && *a == *b) {
        a++, b++;
    }
    return *a == *b;
}

static int mg_prefix(const char* s, const char* prefix)
{
    while (*prefix && *s == *prefix) {
        s++, prefix++;
    }
    return *prefix == '\0';
}

static u32_t mg_strlen(const char* s)
{
    u32_t n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

static int arc_open(SbArc* a, const u8_t* b, u32_t size)
{
    if (b == 0 || size < 0x20) {
        return 0;
    }
    a->b = b;
    a->size = be32(b);
    a->data = be32(b + 4);
    a->nrel = be32(b + 8);
    a->nroot = be32(b + 12);
    a->nref = be32(b + 16);
    if (a->size > size || a->size < 0x20 || a->data > a->size - 0x20 || (a->data & 3u) != 0 ||
        a->nrel > a->size / 4 || a->nroot > 0x1000 || a->nref > 0x1000)
    {
        return 0;
    }
    a->rel_at = 0x20 + a->data;
    if (4 * a->nrel > a->size - a->rel_at) {
        return 0;
    }
    a->root_at = a->rel_at + 4 * a->nrel;
    if (8 * (a->nroot + a->nref) > a->size - a->root_at) {
        return 0;
    }
    a->ref_at = a->root_at + 8 * a->nroot;
    a->str_at = a->ref_at + 8 * a->nref;
    return 1;
}

/* Root or reference i's name (i counts roots first, then references), NULL when it runs off the file. */
static const char* arc_name(const SbArc* a, u32_t i)
{
    const u32_t at = a->str_at + be32(a->b + a->root_at + 8 * i + 4);
    if (at < a->str_at || at >= a->size) {
        return 0;
    }
    for (u32_t k = at; k < a->size; k++) {
        if (a->b[k] == 0) {
            return (const char*) a->b + at;
        }
    }
    return 0;
}

/* The data offset of root `name`, SB_NULLP when there is none. */
static u32_t arc_root(const SbArc* a, const char* name)
{
    for (u32_t i = 0; i < a->nroot; i++) {
        const char* n = arc_name(a, i);
        const u32_t off = be32(a->b + a->root_at + 8 * i);
        if (n != 0 && mg_streq(n, name) && off < a->data) {
            return off;
        }
    }
    return SB_NULLP;
}

static int is_ptr(const SbOut* o, u32_t off)
{
    return (o->bits[off >> 7] >> ((off >> 2) & 31u)) & 1u;
}

/* The pointer at off (a data offset), SB_NULLP when the field holds none. */
static u32_t get_ptr(const SbOut* o, u32_t off)
{
    if (off == SB_NULLP || off > o->n - 4 || (off & 3u) != 0 || !is_ptr(o, off)) {
        return SB_NULLP;
    }
    const u32_t v = be32(o->d + off);
    return v < o->n ? v : SB_NULLP;
}

static void set_ptr(SbOut* o, u32_t off, u32_t target)
{
    if (target == SB_NULLP) {
        put32(o->d + off, 0);
        o->bits[off >> 7] &= ~(1u << ((off >> 2) & 31u));
    } else {
        put32(o->d + off, target);
        o->bits[off >> 7] |= 1u << ((off >> 2) & 31u);
    }
}

/* Whether a struct of `size` bytes at off is inside the data block. */
static int fits(const SbOut* o, u32_t off, u32_t size)
{
    return off != SB_NULLP && (off & 3u) == 0 && off <= o->n && size <= o->n - off;
}

/* Joint tree from `root` in HSDRaw TreeList order (the joint, its children, then its next siblings), calling fn (if
 * any) on each. Returns the want'th joint, or joint `find` with its index in *index, or (both SB_NULLP) 0 once the
 * whole tree was walked; SB_NULLP when not found or the tree runs off the data. */
typedef void (*SbJointFn)(SbOut* o, u32_t joint);

static u32_t walk(SbOut* o, u32_t root, SbJointFn fn, u32_t want, u32_t find, u32_t* index)
{
    static u32_t stack[512];
    u32_t sp = 0, count = 0, j = root;
    while (j != SB_NULLP || sp > 0) {
        if (j == SB_NULLP) {
            j = stack[--sp];
            continue;
        }
        if (!fits(o, j, SB_JOINT) || count >= SB_MAX_WALK) {
            return SB_NULLP;
        }
        if (fn != 0) {
            fn(o, j);
        }
        if (find != SB_NULLP && j == find && index != 0) {
            *index = count;
            return j;
        }
        if (want != SB_NULLP && count == want) {
            return j;
        }
        count++;
        const u32_t next = get_ptr(o, j + 0x0C), child = get_ptr(o, j + 0x08);
        if (child != SB_NULLP) {
            if (next != SB_NULLP) {
                if (sp >= sizeof(stack) / sizeof(stack[0])) {
                    return SB_NULLP;
                }
                stack[sp++] = next;
            }
            j = child;
        } else {
            j = next;
        }
    }
    return want == SB_NULLP && find == SB_NULLP ? 0 : SB_NULLP;
}

static void strip_joint(SbOut* o, u32_t joint)
{
    set_ptr(o, joint + 0x10, SB_NULLP); /* the DObj */
}

static void copy_ptr(SbOut* o, u32_t to, u32_t from)
{
    set_ptr(o, to, get_ptr(o, from));
}

int sb_base_merge(const unsigned char* retail, unsigned int retail_size, const unsigned char* overlay,
                  unsigned int overlay_size, unsigned char** out, unsigned int* out_size, const char** why)
{
    SbArc r, v;
    SbOut o = { 0, 0, 0 };
    u8_t* file = 0;
    *out = 0;
    *out_size = 0;
#define FAIL(text)        \
    do {                  \
        *why = (text);    \
        goto fail;        \
    } while (0)
    if (!arc_open(&r, retail, retail_size)) {
        FAIL("the host stage file is not an HSD archive");
    }
    if (!arc_open(&v, overlay, overlay_size) || v.nref != 0) {
        FAIL("the base overlay file is damaged");
    }
    for (u32_t i = 0; i < r.nroot; i++) {
        const char* n = arc_name(&r, i);
        if (n == 0) {
            FAIL("the host stage file is not an HSD archive");
        }
        if (mg_streq(n, "sb_behaviours") || mg_prefix(n, "sb_stage_")) {
            FAIL("the host stage file is a Stage Builder stage already");
        }
    }

    /* The overlay's instructions. */
    const u32_t info = arc_root(&v, "sb_base_overlay");
    if (info == SB_NULLP || v.data - info < 20) {
        FAIL("the base overlay file is damaged");
    }
    const u8_t* ib = v.b + 0x20 + info;
    const u32_t version = be32(ib + 4), groups = be32(ib + 8), movers = be32(ib + 12), nrep = be32(ib + 16);
    if (be32(ib) != 0x5342424Fu || (version != 1u && version != 2u) || groups == 0 || groups > 64 ||
        movers >= groups || nrep == 0 || nrep > 16 || (v.data - info - 20) / 4 < nrep)
    {
        FAIL("the base overlay file is from another Stage Builder version");
    }
    u32_t replaced[16], kept[16], nkeep = 0, nstrip = 0;
    const u8_t* strip_at = 0; /* (group, joint) pairs, version 2 */
    for (u32_t k = 0; k < nrep; k++) {
        replaced[k] = be32(ib + 20 + 4 * k);
        if (replaced[k] >= groups) {
            FAIL("the base overlay file is damaged");
        }
    }
    if (version == 2u) {
        if ((v.data - info - 20) / 4 < nrep + 1u) {
            FAIL("the base overlay file is damaged");
        }
        nkeep = be32(ib + 20 + 4 * nrep);
        if (nkeep > 16 || (v.data - info - 20) / 4 < nrep + 1u + nkeep) {
            FAIL("the base overlay file is damaged");
        }
        for (u32_t k = 0; k < nkeep; k++) {
            kept[k] = be32(ib + 24 + 4 * nrep + 4 * k);
            if (kept[k] >= groups) {
                FAIL("the base overlay file is damaged");
            }
        }
        if ((v.data - info - 20) / 4 < nrep + 2u + nkeep) {
            FAIL("the base overlay file is damaged");
        }
        strip_at = ib + 28 + 4 * nrep + 4 * nkeep;
        nstrip = be32(strip_at - 4);
        if (nstrip > 256 || (v.data - info - 20) / 4 - (nrep + 2u + nkeep) < 2u * nstrip) {
            FAIL("the base overlay file is damaged");
        }
    }

    /* The joined data block: retail data, the overlay's at ob, then room for new point joints and the point list. */
    const u32_t ob = align32(r.data), xb = ob + align32(v.data);
    const u32_t xsize = align32(SB_JOINT * SB_MAX_POINTS / 8 + 4 * 2 * SB_MAX_POINTS);
    o.n = xb + xsize;
    o.d = (u8_t*) sb_mg_malloc(o.n);
    o.bits = (u32_t*) sb_mg_malloc((o.n / 128 + 1) * 4);
    if (o.d == 0 || o.bits == 0) {
        FAIL("out of memory");
    }
    for (u32_t i = 0; i < o.n; i++) {
        o.d[i] = 0;
    }
    for (u32_t i = 0; i <= o.n / 128; i++) {
        o.bits[i] = 0;
    }
    mg_copy(o.d, r.b + 0x20, r.data);
    mg_copy(o.d + ob, v.b + 0x20, v.data);
    for (u32_t i = 0; i < r.nrel; i++) {
        const u32_t at = be32(r.b + r.rel_at + 4 * i);
        if ((at & 3u) != 0 || at > r.data - 4 || be32(o.d + at) >= r.data) {
            FAIL("the host stage file is not an HSD archive");
        }
        set_ptr(&o, at, be32(o.d + at));
    }
    for (u32_t i = 0; i < v.nrel; i++) {
        const u32_t at = be32(v.b + v.rel_at + 4 * i);
        if ((at & 3u) != 0 || at > v.data - 4 || be32(o.d + ob + at) >= v.data) {
            FAIL("the base overlay file is damaged");
        }
        set_ptr(&o, ob + at, be32(o.d + ob + at) + ob);
    }

    const u32_t rmh = arc_root(&r, "map_head"), vmh = arc_root(&v, "map_head");
    const u32_t rcd = arc_root(&r, "coll_data"), vcd = arc_root(&v, "coll_data");
    const u32_t vbh = arc_root(&v, "sb_behaviours");
    if (rmh == SB_NULLP || rcd == SB_NULLP || !fits(&o, rmh, 0x10)) {
        FAIL("the host stage file has no map_head or coll_data");
    }
    if (vmh == SB_NULLP || vcd == SB_NULLP || vbh == SB_NULLP) {
        FAIL("the base overlay file is damaged");
    }

    /* Map groups. */
    const u32_t rg = get_ptr(&o, rmh + 0x08), vg = get_ptr(&o, ob + vmh + 0x08);
    if (be32(o.d + rmh + 0x0C) < groups || !fits(&o, rg, groups * SB_MAPGOBJ)) {
        FAIL("the host stage file has fewer map groups than the host stage");
    }
    if (be32(o.d + ob + vmh + 0x0C) < groups || !fits(&o, vg, groups * SB_MAPGOBJ) || vg < ob) {
        FAIL("the base overlay file is damaged");
    }
    for (u32_t i = 0; i < groups; i++) {
        const u32_t to = rg + i * SB_MAPGOBJ, from = vg + i * SB_MAPGOBJ;
        int rep = 0;
        for (u32_t k = 0; k < nrep; k++) {
            rep |= replaced[k] == i;
        }
        if (rep) { /* Kit.ReplaceModel */
            copy_ptr(&o, to + 0x00, from + 0x00);
            copy_ptr(&o, to + 0x04, from + 0x04);
            set_ptr(&o, to + 0x08, SB_NULLP);
            set_ptr(&o, to + 0x0C, SB_NULLP);
            copy_ptr(&o, to + 0x20, from + 0x20);
            put32(o.d + to + 0x24, be32(o.d + from + 0x24));
            set_ptr(&o, to + 0x2C, SB_NULLP);
            put32(o.d + to + 0x30, 0);
            if (i == movers) {
                copy_ptr(&o, to + 0x28, from + 0x28); /* Bake.SetAnimLoops */
            }
        } else { /* Bake.StripLeftovers */
            const u32_t root = get_ptr(&o, to);
            if (root == SB_NULLP) {
                continue;
            }
            int keep = 0;
            for (u32_t k = 0; k < nkeep; k++) {
                keep |= kept[k] == i;
            }
            if (version == 2u) { /* the host's collision groups are gone */
                set_ptr(&o, to + 0x20, SB_NULLP);
                put32(o.d + to + 0x24, 0);
            }
            if (keep) {
                if (walk(&o, root, 0, SB_NULLP, SB_NULLP, 0) == SB_NULLP) {
                    FAIL("the host stage file's map groups are damaged");
                }
                for (u32_t k = 0; k < nstrip; k++) {
                    if (be32(strip_at + 8 * k) == i) {
                        const u32_t joint = walk(&o, root, 0, be32(strip_at + 8 * k + 4), SB_NULLP, 0);
                        if (joint != SB_NULLP) {
                            strip_joint(&o, joint);
                        }
                    }
                }
                continue;
            }
            if (walk(&o, root, 0, SB_NULLP, SB_NULLP, 0) == SB_NULLP) {
                FAIL("the host stage file's map groups are damaged");
            }
            walk(&o, root, strip_joint, SB_NULLP, SB_NULLP, 0);
            set_ptr(&o, to + 0x08, SB_NULLP);
            set_ptr(&o, to + 0x0C, SB_NULLP);
        }
    }

    /* General points (Bake.Points): the overlay's list names every point the base stage sets. */
    {
        const u32_t rgp = get_ptr(&o, rmh + 0x00), vgp = get_ptr(&o, ob + vmh + 0x00);
        if (be32(o.d + rmh + 0x04) == 0 || !fits(&o, rgp, 12) || !fits(&o, vgp, 12)) {
            FAIL("the host stage file has no general points");
        }
        const u32_t rroot = get_ptr(&o, rgp), rinfo = get_ptr(&o, rgp + 4), rcount = be32(o.d + rgp + 8);
        const u32_t vroot = get_ptr(&o, vgp), vinfo = get_ptr(&o, vgp + 4), vcount = be32(o.d + vgp + 8);
        if (rroot == SB_NULLP || rcount > SB_MAX_POINTS || (rcount > 0 && !fits(&o, rinfo, 4 * rcount))) {
            FAIL("the host stage file's general points are damaged");
        }
        if (vroot == SB_NULLP || vcount == 0 || vcount > SB_MAX_POINTS / 8 || !fits(&o, vinfo, 4 * vcount)) {
            FAIL("the base overlay file is damaged");
        }
        /* The new point list is put together at the end of the block (`list`, room for all) and moved down after
         * the new joints at the end, where the data block then ends: HSDRaw sizes an array by the gap after it. */
        const u32_t list = xb + SB_JOINT * SB_MAX_POINTS / 8;
        u32_t n = 0, joints = 0;
        for (u32_t i = 0; i < rcount; i++) { /* the host's points but its item spawns */
            const int type = (short) (o.d[rinfo + 4 * i + 2] << 8 | o.d[rinfo + 4 * i + 3]);
            if (type < SB_ITEM_FIRST || type > SB_ITEM_LAST) {
                mg_copy(o.d + list + 4 * n++, o.d + rinfo + 4 * i, 4);
            }
        }
        for (u32_t i = 0; i < vcount; i++) {
            const u8_t* p = o.d + vinfo + 4 * i;
            const u32_t vj = walk(&o, vroot, 0, (u32_t) (p[0] << 8 | p[1]), SB_NULLP, 0);
            const int type = (short) (p[2] << 8 | p[3]);
            if (vj == SB_NULLP) {
                FAIL("the base overlay file is damaged");
            }
            u32_t at = SB_NULLP;
            for (u32_t k = 0; k < n && at == SB_NULLP; k++) {
                if ((short) (o.d[list + 4 * k + 2] << 8 | o.d[list + 4 * k + 3]) == type) {
                    at = list + 4 * k;
                }
            }
            for (u32_t k = 0; k < rcount && at == SB_NULLP; k++) { /* an item spawn the plan keeps */
                if ((short) (o.d[rinfo + 4 * k + 2] << 8 | o.d[rinfo + 4 * k + 3]) == type) {
                    at = list + 4 * n;
                    mg_copy(o.d + at, o.d + rinfo + 4 * k, 4);
                    n++;
                }
            }
            if (at == SB_NULLP) { /* a point the host lacks: a new joint at the end of the root's children */
                const u32_t nj = xb + SB_JOINT * joints++;
                u32_t idx = SB_NULLP;
                put32(o.d + nj + 0x20, 0x3F800000u);
                put32(o.d + nj + 0x24, 0x3F800000u);
                put32(o.d + nj + 0x28, 0x3F800000u);
                u32_t last = get_ptr(&o, rroot + 0x08);
                if (last == SB_NULLP) {
                    set_ptr(&o, rroot + 0x08, nj);
                } else {
                    for (u32_t guard = 0; get_ptr(&o, last + 0x0C) != SB_NULLP; guard++) {
                        last = get_ptr(&o, last + 0x0C);
                        if (guard >= SB_MAX_WALK || !fits(&o, last, SB_JOINT)) {
                            FAIL("the host stage file's general points are damaged");
                        }
                    }
                    set_ptr(&o, last + 0x0C, nj);
                }
                if (walk(&o, rroot, 0, SB_NULLP, nj, &idx) != nj || idx > 0x7FFF) {
                    FAIL("the host stage file's general points are damaged");
                }
                at = list + 4 * n++;
                o.d[at] = (u8_t) (idx >> 8), o.d[at + 1] = (u8_t) idx;
                o.d[at + 2] = p[2], o.d[at + 3] = p[3];
            }
            const u32_t rj = walk(&o, rroot, 0, (u32_t) (o.d[at] << 8 | o.d[at + 1]), SB_NULLP, 0);
            if (rj == SB_NULLP) {
                FAIL("the host stage file's general points are damaged");
            }
            mg_copy(o.d + rj + 0x2C, o.d + vj + 0x2C, 8); /* x, y */
            put32(o.d + rj + 0x34, 0);                 /* z */
        }
        const u32_t at = xb + SB_JOINT * joints;
        for (u32_t k = 0; k < 4 * n; k++) {
            o.d[at + k] = o.d[list + k];
        }
        set_ptr(&o, rgp + 4, at);
        put32(o.d + rgp + 8, n);
        o.n = at + 4 * n;
    }

    /* The file: header, data, relocations from the bits, roots (coll_data the overlay's, then the overlay's
     * sb_behaviours and sb_stage_<host>), the host's references, names. */
    {
        u32_t nrel = 0, nroot = r.nroot, strings = 0;
        for (u32_t at = 0; at < o.n; at += 4) {
            nrel += is_ptr(&o, at);
        }
        for (u32_t i = 0; i < r.nroot + r.nref; i++) {
            const char* name = arc_name(&r, i);
            if (name == 0) {
                FAIL("the host stage file is not an HSD archive");
            }
            strings += mg_strlen(name) + 1;
        }
        for (u32_t i = 0; i < v.nroot; i++) {
            const char* name = arc_name(&v, i);
            if (name != 0 && (mg_streq(name, "sb_behaviours") || mg_prefix(name, "sb_stage_"))) {
                strings += mg_strlen(name) + 1;
                nroot++;
            }
        }
        const u32_t total = 0x20 + o.n + 4 * nrel + 8 * (nroot + r.nref) + strings;
        file = (u8_t*) sb_mg_malloc(total);
        if (file == 0) {
            FAIL("out of memory");
        }
        mg_copy(file, r.b, 0x20);
        put32(file, total);
        put32(file + 4, o.n);
        put32(file + 8, nrel);
        put32(file + 12, nroot);
        put32(file + 16, r.nref);
        mg_copy(file + 0x20, o.d, o.n);
        u8_t* p = file + 0x20 + o.n;
        for (u32_t at = 0; at < o.n; at += 4) {
            if (is_ptr(&o, at)) {
                put32(p, at);
                p += 4;
            }
        }
        u8_t* table = p;
        u8_t* names = table + 8 * (nroot + r.nref);
        u32_t str = 0, slot = 0;
#define ADD_NAME(off, name)                                         \
    do {                                                            \
        const u32_t len_ = mg_strlen(name) + 1;                     \
        put32(table + 8 * slot, (off));                             \
        put32(table + 8 * slot + 4, str);                           \
        mg_copy(names + str, (const u8_t*) (name), len_);           \
        str += len_;                                                \
        slot++;                                                     \
    } while (0)
        for (u32_t i = 0; i < r.nroot; i++) {
            const char* name = arc_name(&r, i);
            ADD_NAME(mg_streq(name, "coll_data") ? ob + vcd : be32(r.b + r.root_at + 8 * i), name);
        }
        for (u32_t i = 0; i < v.nroot; i++) {
            const char* name = arc_name(&v, i);
            if (name != 0 && (mg_streq(name, "sb_behaviours") || mg_prefix(name, "sb_stage_"))) {
                ADD_NAME(ob + be32(v.b + v.root_at + 8 * i), name);
            }
        }
        for (u32_t i = 0; i < r.nref; i++) {
            const char* name = arc_name(&r, r.nroot + i);
            ADD_NAME(be32(r.b + r.ref_at + 8 * i), name);
        }
#undef ADD_NAME
        *out = file;
        *out_size = total;
        file = 0;
    }
    sb_mg_free(o.d);
    sb_mg_free(o.bits);
    *why = 0;
    return 1;
#undef FAIL
fail:
    if (o.d != 0) {
        sb_mg_free(o.d);
    }
    if (o.bits != 0) {
        sb_mg_free(o.bits);
    }
    if (file != 0) {
        sb_mg_free(file);
    }
    return 0;
}

void sb_base_merge_free(unsigned char* data)
{
    if (data != 0) {
        sb_mg_free(data);
    }
}
