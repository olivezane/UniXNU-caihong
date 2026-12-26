// kern.monotoniclock_offset_usecs through the check that timed (macOS 26C91) makes of its file at a start.
#include <assert.h>
#include <stdio.h>
#include "../package/PadClockOffset.h"

static int fileUsed(long long counter, long long counterInFile, long long offset) { return counter >= counterInFile && offset != 0; }

int main(void)
{
    const long long network = 1798298773LL * 1000000, before = 174464LL * 1000000;
    // A start after a network time: nothing is stored in the kernel yet, and the file counts.
    long long offset = pad_clock_offset_answer(0, 1);
    assert(fileUsed(before + 60000000, before, offset));
    // timed then sets the offset and reads it back.
    assert(pad_clock_offset_valid(network - before));
    offset = pad_clock_offset_answer(network - before, 0);
    assert(offset == network - before);
    // The counter began again: the file does not count, whatever this says.
    assert(!fileUsed(3394LL * 1000000, before, pad_clock_offset_answer(0, 1)));
    // Without a readable counter there is no clock.
    assert(!fileUsed(before, before, pad_clock_offset_answer(0, 0)));
    assert(!pad_clock_offset_valid(0) && !pad_clock_offset_valid(-1));
    puts("ok");
    return 0;
}
