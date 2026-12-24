// SPDX-License-Identifier: BSD-2-Clause-Patent
// The ADSP's own signed firmware, read in place from this tablet's firmware partition (FAT, /image). Nothing is copied, installed or
// written, and the boot image does not carry it. Adapted from UniXNU-sheng's AdspFirmware.c.
//
// The tablet runs from slot b, so modem_b matches the secure world that authenticates the image; modem_a is only a fallback.
// An image is either split (NAME.b00, NAME.b01, ...) or one NAME.mbn file.
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/errno.h>
#include <IOKit/IOLib.h>
#include "../sources/UniXNU-sheng/package/FatVolume.h"
#include "../sources/UniXNU-sheng/package/QcomMdt.h"
#include "PadAdspFirmware.h"

extern int native_ufs_part_find(const char *name, uint32_t *lun, uint64_t *first, uint64_t *blocks) __attribute__((weak_import));
extern int native_ufs_part_read(uint32_t lun, uint64_t lba, uint32_t blocks, void *dst) __attribute__((weak_import));

enum { kBlock = 4096 };

struct partition {
    uint32_t lun;
    uint64_t first, blocks;
    uint64_t cached;  // block held in block[]; UINT64_MAX: none
    uint8_t block[kBlock];
};
static struct partition *gPart;
static FatVolume *gVolume;
static const char *gName = "none";

// Whole blocks go straight to the caller's buffer, the ends of a range through the one-block cache.
static int partitionRead(void *context, uint64_t offset, void *to, size_t length)
{
    struct partition *p = context;
    uint8_t *out = to;
    if (offset > p->blocks * kBlock || length > p->blocks * kBlock - offset) return EIO;
    while (length) {
        const uint64_t lba = offset / kBlock;
        const size_t within = (size_t)(offset % kBlock);
        if (!within && length >= kBlock) {
            const uint32_t n = length / kBlock > 256 ? 256 : (uint32_t)(length / kBlock);
            if (!native_ufs_part_read(p->lun, p->first + lba, n, out)) return EIO;
            out += (size_t)n * kBlock; offset += (uint64_t)n * kBlock; length -= (size_t)n * kBlock;
            continue;
        }
        if (p->cached != lba) {
            p->cached = UINT64_MAX;
            if (!native_ufs_part_read(p->lun, p->first + lba, 1, p->block)) return EIO;
            p->cached = lba;
        }
        const size_t take = kBlock - within < length ? kBlock - within : length;
        memcpy(out, p->block + within, take);
        out += take; offset += take; length -= take;
    }
    return 0;
}

static int mountPartition(void)
{
    static const char *const names[] = {"modem_b", "modem_a"};
    if (gVolume) return 0;
    if (!native_ufs_part_find || !native_ufs_part_read) return ENXIO;
    struct partition *p = IOMallocType(struct partition);
    FatVolume *v = IOMallocType(FatVolume);
    int rc = ENXIO;
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]) && rc; ++i) {
        // Not found also while the UFS driver is not ready yet: the caller tries again later.
        if (!native_ufs_part_find(names[i], &p->lun, &p->first, &p->blocks)) continue;
        p->cached = UINT64_MAX;
        rc = fat_mount(v, p->blocks * kBlock, partitionRead, p) ? EFTYPE : 0;
        if (!rc) gName = names[i];
    }
    if (rc) {
        IOFreeType(p, struct partition);
        IOFreeType(v, FatVolume);
        return rc;
    }
    gPart = p;
    gVolume = v;
    return 0;
}

struct PadAdspFirmware {
    int split;
    FatFile whole;
    QcomMdtSplit layout;
    FatFile piece[QCOM_MDT_MAX_SEGMENTS];
};

static int pieceRead(void *context, unsigned piece, uint64_t offset, void *to, size_t length)
{
    struct PadAdspFirmware *fw = context;
    return fat_read(gVolume, &fw->piece[piece], offset, to, length);
}

static int openSplit(struct PadAdspFirmware *fw, const char *name, uint64_t *size)
{
    char path[48];
    FatFile headers;
    snprintf(path, sizeof path, "image/%s.b00", name);
    int rc = fat_open(gVolume, path, &headers);
    if (rc) return rc == FatNotFound ? ENOENT : EIO;
    if (headers.size < 52 || headers.size > 64 * 1024) return EFTYPE;
    const uint32_t bytes = headers.size;
    uint8_t *data = IOMallocData(bytes);
    if (!data) return ENOMEM;
    rc = fat_read(gVolume, &headers, 0, data, bytes) ? EIO : qcom_mdt_split(&fw->layout, data, bytes) ? EFTYPE : 0;
    IOFreeData(data, bytes);
    for (unsigned i = 0; !rc && i < fw->layout.count; ++i) {
        if (!fw->layout.piece[i].size) continue;
        snprintf(path, sizeof path, "image/%s.b%02u", name, i);
        if (fat_open(gVolume, path, &fw->piece[i])) rc = ENOENT;
        else if (fw->piece[i].size < fw->layout.piece[i].size) rc = EFTYPE;
    }
    if (!rc) {
        fw->split = 1;
        *size = fw->layout.size;
    }
    return rc;
}

int pad_adsp_fw_open(const char *name, struct PadAdspFirmware **out, uint64_t *size)
{
    int rc = mountPartition();
    if (rc) return rc;
    struct PadAdspFirmware *fw = IOMallocType(struct PadAdspFirmware);
    rc = openSplit(fw, name, size);
    if (rc == ENOENT) {
        char path[48];
        snprintf(path, sizeof path, "image/%s.mbn", name);
        const int whole = fat_open(gVolume, path, &fw->whole);
        if (!whole) {
            *size = fw->whole.size;
            rc = 0;
        } else if (whole != FatNotFound) {
            rc = EIO;
        }
    }
    if (rc) {
        IOFreeType(fw, struct PadAdspFirmware);
        return rc;
    }
    *out = fw;
    return 0;
}

int pad_adsp_fw_read(struct PadAdspFirmware *fw, uint64_t offset, void *to, size_t length)
{
    if (fw->split) return qcom_mdt_split_read(&fw->layout, pieceRead, fw, offset, to, length) ? EIO : 0;
    return fat_read(gVolume, &fw->whole, offset, to, length) ? EIO : 0;
}

void pad_adsp_fw_close(struct PadAdspFirmware *fw)
{
    if (fw) IOFreeType(fw, struct PadAdspFirmware);
}

const char *pad_adsp_fw_partition(void) { return gName; }
