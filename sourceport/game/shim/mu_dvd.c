/* The disc. The host owns the image and its filesystem table; the game names files by path or entry
 * number exactly as on the console, and reads complete through the event queue as the drive's
 * interrupt did. */
#include <dolphin/dvd.h>

#include "mu_shim.h"

#include <string.h>

const void* sb_dvd_override(const char* path, unsigned int* size); /* mexstages/stagebuilder_fork/sb_base.c */

void DVDInit(void) {}
BOOL DVDCheckDisk(void) { mu_poll(); return 1; }
s32 DVDGetDriveStatus(void) { mu_poll(); return mu_host->disc_status(); }

/* Stage Builder fork: a file the game library supplies from memory while a Stage Builder session is on (the
 * editor's base stage, mexstages/stagebuilder_fork/sb_base.c). It gets an entry number past the disc's, and a file
 * opened under it reads from that memory, completing through the event queue like a disc read. The number must fit
 * the preload cache's s16 PreloadEntry.entry_num (lb/types.h): a larger one came back as 0 there, and opening entry
 * 0 stopped the game in lbFile_8001634C. The disc and its mods have far fewer files than 0x7FF0. */
#define MU_DVD_SB_ENTRY 0x7FF0
#define MU_DVD_SB_FILES 4
static struct { const void* data; uint32_t size; } s_sb_files[MU_DVD_SB_FILES];
static DVDFileInfo* s_sb_open[16];
static int s_sb_open_file[16];

s32 DVDConvertPathToEntrynum(const char* path)
{
    unsigned int size = 0;
    const void* data = sb_dvd_override(path, &size);
    if (data != NULL) {
        for (int i = 0; i < MU_DVD_SB_FILES; i++) {
            if (s_sb_files[i].data == data || s_sb_files[i].data == NULL) {
                s_sb_files[i].data = data;
                s_sb_files[i].size = size;
                return MU_DVD_SB_ENTRY + i;
            }
        }
    }
    return mu_host->disc_entrynum(path);
}

static int mu_dvd_sb_file(const DVDFileInfo* fileInfo)
{
    for (int i = 0; i < 16; i++)
        if (s_sb_open[i] == fileInfo) return s_sb_open_file[i];
    return -1;
}

/* The disc header the console's boot loader copied to the start of MEM1; the host does the same. */
struct DVDDiskID* DVDGetCurrentDiskID(void) { return (struct DVDDiskID*) (MU_HI | 0x80000000u); }

BOOL DVDFastOpen(s32 entrynum, DVDFileInfo* fileInfo)
{
    uint32_t start, length;
    /* A DVDFileInfo is often reused without DVDClose (devcom.c keeps one static one for every streamed read): forget
     * what it named before, or a disc file opened on it later would read from the in-memory one (the audio heap
     * overflow in synth.c, from a sound bank header read out of the base stage). */
    for (int i = 0; i < 16; i++)
        if (s_sb_open[i] == fileInfo) s_sb_open[i] = NULL;
    if (entrynum >= MU_DVD_SB_ENTRY && entrynum < MU_DVD_SB_ENTRY + MU_DVD_SB_FILES) {
        const int f = entrynum - MU_DVD_SB_ENTRY;
        int slot = -1;
        for (int i = 0; i < 16 && slot < 0; i++)
            if (s_sb_open[i] == NULL) slot = i;
        if (slot < 0) slot = 0; /* sixteen opened and never closed: reuse the oldest rather than fail */
        if (s_sb_files[f].data == NULL) return 0;
        s_sb_open[slot] = fileInfo;
        s_sb_open_file[slot] = f;
        fileInfo->startAddr = 0;
        fileInfo->length = s_sb_files[f].size;
        fileInfo->callback = 0;
        fileInfo->cb.state = 0;
        return 1;
    }
    if (!mu_host->disc_file(entrynum, &start, &length))
        return 0;
    fileInfo->startAddr = start;
    fileInfo->length = length;
    fileInfo->callback = 0;
    fileInfo->cb.state = 0;   /* DVD_STATE_END: idle */
    return 1;
}

BOOL DVDClose(DVDFileInfo* fileInfo)
{
    for (int i = 0; i < 16; i++)
        if (s_sb_open[i] == fileInfo) s_sb_open[i] = NULL;
    return 1;
}

static void mu_dvd_finish(void* a, intptr_t result)
{
    DVDFileInfo* fileInfo = (DVDFileInfo*) a;
    fileInfo->cb.state = result < 0 ? -1 : 0;
    fileInfo->cb.transferredSize = result < 0 ? 0 : (u32) result;
    if (fileInfo->callback)
        fileInfo->callback((s32) result, fileInfo);
}

/* From the host, inside poll(): queued so it runs when the interrupt would have. */
static void mu_dvd_done(int32_t result, void* user)
{
    mu_post(mu_dvd_finish, user, result);
}

BOOL DVDReadAsyncPrio(DVDFileInfo* fileInfo, void* addr, s32 length, s32 offset, DVDCallback callback, s32 prio)
{
    (void) prio;
    fileInfo->callback = callback;
    fileInfo->cb.state = 1;   /* DVD_STATE_BUSY */
    fileInfo->cb.addr = addr;
    fileInfo->cb.length = (u32) length;
    fileInfo->cb.offset = fileInfo->startAddr + (u32) offset;
    fileInfo->cb.transferredSize = 0;
    const int f = mu_dvd_sb_file(fileInfo);
    if (f >= 0) {
        const uint32_t size = s_sb_files[f].size;
        const uint32_t at = (uint32_t) offset < size ? (uint32_t) offset : size;
        const uint32_t n = (uint32_t) length < size - at ? (uint32_t) length : size - at;
        memcpy(addr, (const uint8_t*) s_sb_files[f].data + at, n);
        mu_post(mu_dvd_finish, fileInfo, (intptr_t) n);
        return 1;
    }
    mu_host->disc_read(fileInfo->startAddr + (u32) offset, addr, (uint32_t) length, mu_dvd_done, fileInfo);
    return 1;
}
