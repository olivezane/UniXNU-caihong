// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// When a storage command that the device answered with an error is sent again.
//
// Stock kernel of 17.0.0.101 (boot.img, 6.1.157): scsi_check_sense passes UNIT ATTENTION (sense key 6) upwards, and
// scsi_io_completion_action (0x39e7f4, its table at 0x1235678) sends the command again at once unless the medium is removable. The
// device did not carry the command out: it only says that something happened since the last one, such as a reset, and says it once.
namespace PadUfsRetry {
constexpr uint32_t CheckCondition = 0x02, Busy = 0x08, TaskSetFull = 0x28;
constexpr uint32_t UnitAttention = 6;
constexpr uint32_t Lost = 0x80000000;   // no answer at all: a reset made the controller forget the command (PadUfsRecover.inc)

// The sense key of a response (UPIU of a SCSI command, from its first byte), 0 without one. From the command's own response: the
// record in gRootDiagnostic is shared by all commands under way.
inline uint32_t senseKey(const uint8_t *rsp)
{
    const uint32_t segment = uint32_t(rsp[10]) << 8 | rsp[11], length = uint32_t(rsp[32]) << 8 | rsp[33];
    if (segment < 2 || length > segment - 2) return 0;
    const uint8_t *sense = rsp + 34;
    const uint8_t format = length ? sense[0] & 0x7f : 0;
    if (format == 0x70 && length >= 3) return sense[2] & 15;
    if (format == 0x72 && length >= 2) return sense[1] & 15;
    return 0;   // 0x71 and 0x73 tell of an earlier command
}

// A status with the sense key above its 16 bits (response and SCSI status), for `again`.
inline uint32_t withSense(uint32_t status, const uint8_t *rsp) { return status == CheckCondition ? status | senseKey(rsp) << 16 : status; }
inline bool attention(uint32_t status) { return status == (CheckCondition | UnitAttention << 16); }
inline bool again(uint32_t status) { return status == Busy || status == TaskSetFull || status == Lost || attention(status); }
// Before the next try, in microseconds: a busy device gets time, one that only had something to say does not need any.
inline unsigned pauseUs(uint32_t status, unsigned attempt) { return attention(status) || status == Lost ? 0 : attempt < 4 ? 50U << attempt : 1000U; }
}
