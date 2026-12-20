// SPDX-License-Identifier: GPL-2.0-or-later
// Compile the game's C implementation with the native allocator names on Darwin.
#include <CommonCrypto/CommonDigest.h>
#include <stdlib.h>
#define SB_MERGE_NO_HOST_ALLOC
#define sb_mg_malloc malloc
#define sb_mg_free free
#include "sb_base_merge.c"

static int rejects(const u8_t* disc, unsigned size, const u8_t* kit, unsigned bytes)
{
    unsigned char* result = NULL;
    unsigned length = 0;
    const char* reason = NULL;
    int success = sb_base_merge(disc, size, kit, bytes, &result, &length, &reason);
    int ok = !success && !result && !length && reason && *reason;
    sb_base_merge_free(result);
    return ok;
}

int check_join(const u8_t* disc, unsigned size, const u8_t* kit, unsigned bytes,
               const char* marker, unsigned char digest[CC_SHA256_DIGEST_LENGTH])
{
    SbArc base, overlay, joined;
    unsigned char* result = NULL;
    unsigned length = 0;
    const char* reason = NULL;
    if (!arc_open(&base, disc, size) || !arc_open(&overlay, kit, bytes) ||
        !rejects(disc, 16, kit, bytes) || !rejects(disc, size, kit, 16) ||
        !sb_base_merge(disc, size, kit, bytes, &result, &length, &reason)) return 0;

    const unsigned shift = align32(base.data);
    const char* additions[] = { "coll_data", "sb_behaviours", marker };
    int ok = !reason && arc_open(&joined, result, length) && joined.size == length &&
             joined.nroot == base.nroot + 2 && joined.nref == base.nref &&
             arc_root(&base, "map_head") != SB_NULLP &&
             arc_root(&joined, "map_head") == arc_root(&base, "map_head");
    for (unsigned i = 0; ok && i < 3; i++) {
        const unsigned original = arc_root(&overlay, additions[i]);
        ok = original != SB_NULLP && arc_root(&joined, additions[i]) == shift + original;
    }
    unsigned previous = 0;
    for (unsigned i = 0; ok && i < joined.nrel; i++) {
        const unsigned slot = be32(result + joined.rel_at + 4 * i);
        ok = (!i || slot > previous) && !(slot & 3) && slot + 4 <= joined.data &&
             be32(result + 0x20 + slot) < joined.data;
        previous = slot;
    }
    if (ok) ok = rejects(result, length, kit, bytes);
    if (ok) ok = CC_SHA256(result, length, digest) != NULL;
    sb_base_merge_free(result);
    return ok;
}
