// SPDX-License-Identifier: BSD-2-Clause-Patent
// The answer of kern.monotoniclock_offset_usecs (Apple's spelling), which /usr/libexec/timed of 26C91 asks at its start.
//
// timed keeps the last network time and the counter's value of that moment in /var/db/timed/com.apple.timed.plist, and at the next start it
// works out the time from them. It throws the file away when (read in its code, in this order) the file has another format, the counter is
// below the one in the file, this value is 0, or the file is of another computer. On Apple's devices the value lies beside the counter and
// is lost with it. Without the sysctl timed took 0, and the clock started at the time of the last write to that file.
//
// The stock firmware of this tablet has no place for such a value in the PMK8550 (live.dts: the cells of sdam@7000 and sdam@7100 are
// for the restart reason, a charger part, over-current, thermal, alarm and "fmd-set" records), so nothing is written there. The answer before timed sets a value is therefore only
// "the counter runs". That a counter was reset is still seen by timed's comparison, except when the tablet was off for longer after the
// reset than the counter had run before it: then the clock is slow until the network time arrives, as it was at every start.
#ifndef PAD_CLOCK_OFFSET_H
#define PAD_CLOCK_OFFSET_H

enum { PAD_CLOCK_OFFSET_UNKNOWN = 1 };      // one microsecond: not zero, and no time of day

static inline long long
pad_clock_offset_answer(long long stored, int counterReadable)
{
    return stored ? stored : counterReadable ? PAD_CLOCK_OFFSET_UNKNOWN : 0;
}

static inline int
pad_clock_offset_valid(long long value)
{
    return value > 0;
}
#endif
