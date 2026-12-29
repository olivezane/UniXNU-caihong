// SPDX-License-Identifier: BSD-2-Clause-Patent
// Run by tests/test_pad_audio_queue.py, which cuts the real functions out of package/PadAudio.cpp into audio.inc.
// A stand-in audio processor plays one period every 10 ms from the real buffers, and a stand-in HAL adds sound to the ring by the clock.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <vector>
#include <stdint.h>
extern "C" {
#include "PadAudioReach.h"
}
extern "C" {
#include "ShengGpr.h"
#include "PadAw882xx.h"
}
#include "PadAudioAbi.h"
#include "PadAudioQueue.h"
#include "PadOrient.h"
static int angle;
static int opd2404_orient_angle() { return angle; }
struct Region {}; struct GeniI2c {}; struct IOLock {}; struct IOSimpleLock {};
struct IOBufferMemoryDescriptor {}; struct IOMemoryMap {};
template <class T> struct OSSharedPtr { T *p = nullptr; };
constexpr uint64_t Ms = 24000;
static uint64_t now = 1000 * Ms;
static uint64_t mach_absolute_time() { return now; }
static void nanoseconds_to_absolutetime(uint64_t ns, uint64_t *t) { *t = ns * 24 / 1000; }
static void absolutetime_to_nanoseconds(uint64_t t, uint64_t *ns) { *ns = t * 1000 / 24; }
static void IOSimpleLockLock(IOSimpleLock *) {}
static void IOSimpleLockUnlock(IOSimpleLock *) {}
static void cacheClean(const void *, size_t) {}
static bool refuse;
static bool sendPacket(const uint8_t *packet, uint32_t length);
static void refreshAmpStatus() {}
#include "audio.inc"

static unsigned stream = PadAudioClkSpeaker;
struct Out { uint32_t token; };
static std::deque<Out> held;
static bool sendPacket(const uint8_t *packet, uint32_t length)
{
    assert(length > 24);
    if (refuse) return false;
    uint32_t token; memcpy(&token, packet + 16, 4);
    held.push_back({token});
    return true;
}
// Left and right of a frame always add up to Sum, so sound that was mixed twice shows.
constexpr int Range = 12000, Sum = Range + 2;
static int16_t left(uint64_t f) { return int16_t(f % Range + 1); }
static uint64_t written;
static void hal()
{
    int16_t *ring = stream == PadAudioClkDp ? gAudio.dpOut : stream == PadAudioClkHph ? gAudio.hphOut : gAudio.out;
    const uint64_t to = framesSinceAt(gAudio.clk[stream].anchor_host, now) + 960;
    for (; written < to; ++written) {
        int16_t *p = ring + 2 * (written % kRingFrames);
        p[0] = int16_t(p[0] + left(written)); p[1] = int16_t(p[1] + Sum - left(written));
    }
    if (stream == PadAudioClkDp) { gAudio.dpCtl->dp_out_written = written; gAudio.dpCtl->dp_out_written_host = now; }
    else if (stream == PadAudioClkHph) { gAudio.hphCtl->hph_out_written = written; gAudio.hphCtl->hph_out_written_host = now; }
    else { gAudio.ctl->out_written = written; gAudio.ctl->out_written_host = now; }
}
struct Heard { uint64_t at; bool sound; bool clean; int first; };
static std::vector<Heard> heard;
static void play(uint32_t token)
{
    // The speakers get 8 slots of 32 bits, the others left and right of 16 bits.
    const auto *wide = reinterpret_cast<const int32_t *>(gAudio.bufferVa + token % kSlots * kSlotStride);
    const auto *dp = reinterpret_cast<const int16_t *>(gAudio.bufferVa + kDpOffset + token % kDpSlots * kDpSlotStride);
    const auto *hph = reinterpret_cast<const int16_t *>(gAudio.bufferVa + kHphOffset + token % kHphSlots * kHphSlotStride);
    auto at = [&](unsigned i, unsigned side) -> int {
        return stream == PadAudioClkDp ? dp[2 * i + side] : stream == PadAudioClkHph ? hph[2 * i + side] : wide[8 * i + (angle >= 180 ? 1 - side : side)] >> 16;
    };
    Heard h{now, false, true, at(0, 0)};
    for (unsigned i = 0; i < kPeriodFrames; ++i) {
        const int l = at(i, 0), r = at(i, 1);
        if (stream == PadAudioClkSpeaker) assert(wide[8 * i + 2] == wide[8 * i] && wide[8 * i + 6] == wide[8 * i] &&
            wide[8 * i + 3] == wide[8 * i + 1] && wide[8 * i + 5] == wide[8 * i + 1]);
        if (l || r) h.sound = true;
        if (l + r != Sum || (i && l != at(i - 1, 0) % Range + 1)) h.clean = false;
    }
    heard.push_back(h);
}
int main(int argc, char **argv)
{
    assert(argc == 3);
    const char *name = argv[1];
    if (!strcmp(name, "turned")) angle = 180;         // only the speakers change sides
    const bool dp = !strcmp(argv[2], "dp"), hph = !strcmp(argv[2], "hph");
    assert(dp || hph || !strcmp(argv[2], "speaker"));
    stream = dp ? PadAudioClkDp : hph ? PadAudioClkHph : PadAudioClkSpeaker;
    PadAudioQueue &queue = dp ? gAudio.dpQueue : hph ? gAudio.hphQueue : gAudio.queue;
    uint64_t &next = dp ? gAudio.dpNext : hph ? gAudio.hphNext : gAudio.next;
    const unsigned port = dp ? PAD_AR_IID_DP_SHMEM : hph ? PAD_AR_IID_HPH_SHMEM : 0;
    auto is = [&](const char *n) { return !strcmp(name, n); };
    static ShengAudioControl control; static PadAudioDpState dpState; static PadAudioHphState hphState; static PadAudioClockEntry clocks[PadAudioClkCount];
    static int16_t ring[kRingFrames * 2], dpRing[kRingFrames * 2], hphRing[kRingFrames * 2]; static uint8_t buffer[kBufferBytes] __attribute__((aligned(16384)));
    gAudio.ctl = &control; gAudio.clk = clocks; gAudio.out = ring; gAudio.dpOut = dpRing; gAudio.hphOut = hphRing; gAudio.dpCtl = &dpState; gAudio.hphCtl = &hphState; gAudio.bufferVa = reinterpret_cast<decltype(gAudio.bufferVa)>(buffer);
    control.ticks_per_frame_q32 = 500ull << 32;
    gAudio.pacedMinTicks = 7 * Ms; gAudio.stuckTicks = PadAudioQueue::kStuckMs * Ms;
    gAudio.want = dp ? PadAudioDpRunning : hph ? PadAudioHphRunning : ShengAudioOutputRunning;
    clocks[stream].anchor_host = now;
    resetOutStreamSync(stream, false);
    (dp ? gAudio.dpRunning : hph ? gAudio.hphRunning : gAudio.running) = true;
    const uint64_t begin = now;
    dp ? pumpDpOutput() : hph ? pumpHphOutput() : pumpSpeakerOutput();
    uint64_t clockWas = 0;
    unsigned dropped = 0;
    for (unsigned ms = 1; ms <= 9000; ++ms) {
        now = begin + ms * Ms;
        hal();
        const bool fault = ms >= 3000;
        const bool stopped = (is("halt") || is("late")) && fault && ms < 5300;
        refuse = is("refused") && fault && ms < 4500;
        if (is("late") && ms == 5300) held.clear();
        if (ms % 10 == 0 && !stopped && !held.empty()) {
            const uint32_t token = held.front().token; held.pop_front();
            play(token);
            bool drop = false;
            if (is("one") && ms == 3000) drop = true;
            if (is("spread") && ms >= 3000 && ms < 5000 && ms % 200 == 0) drop = true;
            if (is("four") && fault && dropped < 4) drop = true;
            if (drop) ++dropped;
            else { PadArAnswer a{}; a.opcode = PAD_AR_OP_WRITE_DONE; a.src_port = port; a.token = token; handleAnswer(a, now); }
        }
        // Answers from long ago must not end anything.
        if (ms % 700 == 0 && fault && next > 40) {
            const uint32_t before = queue.count; const uint64_t pace = gAudio.outSync[stream].lastWriteDoneHost;
            PadArAnswer a{}; a.opcode = PAD_AR_OP_WRITE_DONE; a.src_port = port; a.token = uint32_t(next - 9); handleAnswer(a, now);
            assert(queue.count == before && gAudio.outSync[stream].lastWriteDoneHost == pace);
        }
        if (ms % 50 == 0) checkQueues();
        assert(queue.count <= kInFlight && held.size() <= 2 * kInFlight + 4);
        const uint64_t clock = clocks[stream].host_time;     // must run on and stay near the real time
        assert(clock >= clockWas && clock <= now); clockWas = clock;
        assert(clocks[stream].host_time == 0 || llabs((long long)(clocks[stream].sample_time * 500 + begin) - (long long)clock) < 60 * (long long)Ms);
    }
    uint64_t firstBad = 0, lastBad = 0, sounds = 0; int before = -1;
    for (const auto &h : heard) {
        const uint64_t ms = (h.at - begin) / Ms;
        if (ms < 1000) { before = h.first; continue; }
        const bool joined = before < 0 || h.first == (before - 1 + int(kPeriodFrames)) % Range + 1;
        if (h.sound) ++sounds;
        if (!h.sound || !h.clean || !joined) { if (!firstBad) firstBad = ms; lastBad = ms; }
        before = h.first;
    }
    printf("%-7s %-8s heard %llu, bad %llu..%llu ms, lost %u, stale %u, again %u\n", argv[2], name, (unsigned long long)sounds, (unsigned long long)firstBad,
           (unsigned long long)lastBad, gAudio.lostDone, gAudio.staleDone, gAudio.resyncs);
    assert(heard.back().at >= now - 20 * Ms && heard.back().sound && queue.count == kInFlight);
    if (is("clean") || is("turned") || is("one") || is("spread")) assert(!firstBad && !gAudio.resyncs);
    if (is("one")) assert(gAudio.lostDone == 1);
    if (is("spread")) assert(gAudio.lostDone == 10);
    if (is("four")) { assert(gAudio.resyncs == 1 && gAudio.lostDone == 4 && lastBad < 3000 + 1200); }
    if (is("halt") || is("late")) assert(gAudio.resyncs >= 1 && lastBad < 5300 + 1200);
    if (is("refused")) assert(lastBad < 4500 + 200);
    // Reads as far behind the clock as before the fault.
    auto lag = [&](const Heard &h) { return int((framesSinceAt(begin, h.at) % Range + 1 + Range - h.first) % Range); };
    const Heard *early = nullptr;
    for (const auto &h : heard) if (h.at < begin + 2900 * Ms) early = &h;
    printf("         behind the clock: %d frames, then %d\n", lag(*early), lag(heard.back()));
    assert(abs(lag(*early) - lag(heard.back())) <= 48);
    return 0;
}
