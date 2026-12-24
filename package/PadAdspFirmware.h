/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
struct PadAdspFirmware;
/* name: "adsp" or "adsp_dtb". Returns an errno; ENXIO while the UFS driver is not ready. One thread only. */
int pad_adsp_fw_open(const char *name, struct PadAdspFirmware **out, uint64_t *size);
int pad_adsp_fw_read(struct PadAdspFirmware *fw, uint64_t offset, void *to, size_t length);
void pad_adsp_fw_close(struct PadAdspFirmware *fw);
/* The partition in use, "none" before the first successful open. */
const char *pad_adsp_fw_partition(void);
#ifdef __cplusplus
}
#endif
