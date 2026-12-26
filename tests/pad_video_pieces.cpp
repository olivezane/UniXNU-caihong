// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026, UniXNU contributors. All rights reserved.
// Frames larger than one VideoToolbox message. From GuangYiDing/OPPO-Pad-Mini-macOS-Release at 55fb074 (tests/video_host_test.cpp).
// c++ -std=c++17 -Wall -Wextra -fsanitize=address,undefined -I package/iris33 -I sources/UniXNU-sheng/drivers/QcomIris/kernel
//   tests/pad_video_pieces.cpp -o /tmp/t && /tmp/t
#include "VtPieces.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

// The guest's side here is Apple's, from the code of VideoToolbox of macOS 27 (VtPieces.h names the functions), not from ours: a
// message of at most 0x200000 bytes, a remainder of the sample in the next, flag 0x10 in place of 1 on all but the last.
namespace pieces {

using Bytes = std::vector<uint8_t>;
constexpr uint32_t kLimit = 0x200000;
// The decoder's input buffer up to 4096x2304, as Linux's iris driver works it out: half of a frame of that size in 4:2:0.
constexpr uint32_t kInput = 4096 * 2304 * 3 / 2 / 2;
constexpr uint32_t kAround = 48 + 24 + 20 + 16;   // a first message up to its sample
uint32_t gHeld, gLargest;   // what the joiner has of memory, and the most it may ask for at once

struct Memory {
    static uint8_t *get(uint32_t size) {
        if (size > gLargest) return nullptr;
        gHeld += size;
        return new uint8_t[size];
    }
    static void put(uint8_t *bytes, uint32_t size) { gHeld -= size; delete[] bytes; }
};
using Joiner = vtwire::Pieces<Memory>;
using Result = Joiner::Result;

void add32(Bytes &b, uint32_t v) { for (int i = 24; i >= 0; i -= 8) b.push_back(uint8_t(v >> i)); }
void addName(Bytes &b, const char *name) { b.insert(b.end(), name, name + 4); }

Bytes begin(uint8_t session) {
    Bytes m;
    add32(m, 48); addName(m, "vtpv"); addName(m, "dfrm"); add32(m, 1);
    m.insert(m.end(), 16, session);
    m.resize(48);
    return m;
}

// One serialized sample buffer: the timing, then the coded picture.
Bytes sample(uint32_t pictureBytes, uint8_t seed) {
    Bytes b;
    add32(b, 8 + 80 + 8 + pictureBytes); addName(b, "sbuf");
    add32(b, 80); addName(b, "stia"); b.resize(b.size() + 72);
    add32(b, 8 + pictureBytes); addName(b, "sdat");
    for (uint32_t i = 0; i < pictureBytes; ++i) b.push_back(uint8_t(seed + i * 7 + (i >> 11)));
    return b;
}

// A dfrm as the guest sends it, cut at `limit` bytes a message.
std::vector<Bytes> frame(uint8_t session, uint8_t id, uint8_t request, const Bytes &sbuf, uint32_t limit = kLimit) {
    std::vector<Bytes> out;
    Bytes m = begin(session);
    add32(m, 24); addName(m, "para"); addName(m, ",frm"); addName(m, "=s64"); add32(m, 0); add32(m, id);
    add32(m, 20); addName(m, "para"); addName(m, ",dfl"); addName(m, "=u32"); add32(m, 1);
    for (size_t at = 0;;) {
        const size_t room = limit - m.size() - 16, chunk = room < sbuf.size() - at ? room : sbuf.size() - at;
        add32(m, uint32_t(16 + chunk)); addName(m, "para"); addName(m, ",sbf"); addName(m, "=sbf");
        m.insert(m.end(), sbuf.begin() + ptrdiff_t(at), sbuf.begin() + ptrdiff_t(at + chunk));
        at += chunk;
        if (at == sbuf.size()) break;
        m[15] = 0x10;
        out.push_back(m);
        m = begin(session);
    }
    m[39] = request;
    out.push_back(m);
    return out;
}

// What the host does with a message.
Result give(Joiner &joiner, const Bytes &message, const uint8_t *&m, uint32_t &n, uint32_t input = kInput) {
    vtwire::Header h;
    m = message.data();
    n = uint32_t(message.size());
    assert(vtwire::header(m, n, h));
    const Result r = joiner.take(h, m, n, vtwire::joinedLimit(input));
    assert(gHeld <= vtwire::joinedLimit(input) + kLimit);
    return r;
}

// The coded picture as the host reads it (queueFrame): null if it cannot.
const uint8_t *picture(const uint8_t *m, uint32_t n, uint32_t &size) {
    using namespace vtwire;
    Param sbf;
    Atom sbuf, sdat;
    if (!param(m, n, cc(",sbf"), sbf) || !find(sbf.value, sbf.size, cc("sbuf"), sbuf) || !find(sbuf.body, sbuf.size, cc("sdat"), sdat)) return nullptr;
    size = sdat.size;
    return sdat.body;
}

// The last piece of a frame that is lost: its own parameters are there to say so, and no picture.
void expectDamaged(Joiner &joiner, const Bytes &last, int64_t id) {
    const uint8_t *m;
    uint32_t n, size;
    int64_t frm = -1;
    int32_t flags = -1;
    assert(give(joiner, last, m, n) == Result::Damaged);
    assert(!picture(m, n, size));
    assert(vtwire::paramS64(m, n, vtwire::cc(",frm"), frm) == (id >= 0) && frm == id);
    if (id >= 0) assert(vtwire::paramS32(m, n, vtwire::cc(",dfl"), flags) && flags == 1);
    joiner.drop();
    assert(!joiner.held());
}

void expectWhole(Joiner &joiner, const std::vector<Bytes> &messages, const Bytes &uncut) {
    const uint8_t *m = nullptr;
    uint32_t n = 0;
    for (size_t i = 0; i + 1 < messages.size(); ++i) assert(give(joiner, messages[i], m, n) == Result::Held);
    assert(give(joiner, messages.back(), m, n) == (messages.size() > 1 ? Result::Joined : Result::Whole));
    assert(n == uncut.size() && !memcmp(m, uncut.data(), n));   // as if it had never been cut, flags and request too
    joiner.drop();
}

}  // namespace pieces

static void testFrameInPieces() {
    using namespace pieces;
    gLargest = ~0u;
    const uint8_t *m;
    uint32_t n, size = 0;
    {
        // hevc-bigpicture-4k.mp4: pictures 1, 3 and 4 (sample sizes from the file). The third was never decoded: neither of its two
        // messages holds a sample that can be read.
        Joiner joiner;
        for (const uint32_t bytes : {2075871u, 2210642u, 508746u}) {
            const Bytes sbuf = sample(bytes, 3);
            const std::vector<Bytes> sent = frame(1, 9, 0x6d, sbuf);
            assert(sent.size() == (bytes == 2210642u ? 2u : 1u) && sent[0].size() <= kLimit);
            if (sent.size() > 1) {
                assert(sent[0].size() == kLimit);
                for (const Bytes &piece : sent) assert(!picture(piece.data(), uint32_t(piece.size()), size));
            }
            const Bytes uncut = frame(1, 9, 0x6d, sbuf, ~0u)[0];
            expectWhole(joiner, sent, uncut);
            assert(picture(uncut.data(), uint32_t(uncut.size()), size) && size == bytes);
            assert(!gHeld);
        }
        // To the byte at the limit.
        const uint32_t most = kLimit - 48 - 24 - 20 - 16 - 96;
        for (const uint32_t bytes : {most, most + 1, most + (kLimit - 64), most + (kLimit - 64) + 1}) {
            const Bytes sbuf = sample(bytes, 5);
            const std::vector<Bytes> sent = frame(1, 2, 3, sbuf);
            assert(sent.size() == (bytes == most ? 1u : bytes <= most + (kLimit - 64) ? 2u : 3u));
            expectWhole(joiner, sent, frame(1, 2, 3, sbuf, ~0u)[0]);
        }
    }
    const Bytes big = sample(5000000, 1), small = sample(1000, 2);
    const std::vector<Bytes> a = frame(1, 7, 4, big), b = frame(2, 8, 5, sample(4300000, 9));
    assert(a.size() == 3 && b.size() == 3);
    {
        // Two sessions at the same time.
        Joiner first, second;
        for (size_t i = 0; i < 2; ++i) assert(give(first, a[i], m, n) == Result::Held && give(second, b[i], m, n) == Result::Held);
        assert(give(second, b[2], m, n) == Result::Joined && picture(m, n, size) && size == 4300000u);
        assert(give(first, a[2], m, n) == Result::Joined && picture(m, n, size) && size == 5000000u);
    }
    assert(!gHeld);   // and a session that ends gives everything back
    {
        // A piece lost: the frame fails once, by its own ID, and the next one is whole.
        Joiner joiner;
        const Bytes after = frame(1, 10, 6, small)[0];
        assert(give(joiner, a[0], m, n) == Result::Held);
        expectDamaged(joiner, a[2], 7);                       // the middle one
        expectWhole(joiner, {after}, after);
        assert(give(joiner, a[1], m, n) == Result::Held);
        expectDamaged(joiner, a[2], -1);                      // the first: nothing tells which frame it was
        expectWhole(joiner, {after}, after);
        assert(give(joiner, a[0], m, n) == Result::Held && give(joiner, a[1], m, n) == Result::Held && joiner.held());
        expectWhole(joiner, {after}, after);                  // the last: the guest gave it up
        assert(!joiner.held() && !gHeld);
        assert(give(joiner, a[0], m, n) == Result::Held);
        expectWhole(joiner, frame(1, 11, 6, big), frame(1, 11, 6, big, ~0u)[0]);   // the same, before another in pieces
        // One twice, one with something behind the sample, one whose sample has another size than it says.
        assert(give(joiner, a[0], m, n) == Result::Held && give(joiner, a[1], m, n) == Result::Held && give(joiner, a[1], m, n) == Result::Held);
        expectDamaged(joiner, a[2], 7);
        Bytes odd = a[1];
        odd[48 + 8] = 'x';
        assert(give(joiner, a[0], m, n) == Result::Held && give(joiner, odd, m, n) == Result::Held);
        assert(give(joiner, a[2], m, n) == Result::Damaged);
        joiner.drop();
        Bytes wrong = a[0];
        wrong[48 + 24 + 20 + 16 + 3] ^= 1;
        assert(give(joiner, wrong, m, n) == Result::Held && give(joiner, a[1], m, n) == Result::Held);
        expectDamaged(joiner, a[2], 7);
        assert(!gHeld);
    }
    {
        // The largest picture the decoder's input buffer holds is put together and goes in; one byte more is refused, not cut, and
        // so is one that only fits without the parameter sets, or any without a decoder.
        Joiner joiner;
        const Bytes most = sample(kInput, 4);
        expectWhole(joiner, frame(1, 7, 4, most), frame(1, 7, 4, most, ~0u)[0]);
        assert(kInput == 7077888 && vtwire::pictureFits(kInput, 0, kInput) && vtwire::pictureFits(kInput - 90, 90, kInput));
        assert(!vtwire::pictureFits(kInput + 1, 0, kInput) && !vtwire::pictureFits(kInput - 89, 90, kInput) && !vtwire::pictureFits(1, 0, 0));
        assert(!vtwire::pictureFits(~0u, ~0u, kInput));

        // A picture that cannot fit, whole in its pieces, and first pieces that only say so: the frame fails by its ID, and nothing
        // of it is kept meanwhile but the parameters.
        const std::vector<Bytes> large = frame(1, 7, 4, sample(kInput + (1u << 20), 4));
        for (size_t i = 0; i + 1 < large.size(); ++i) assert(give(joiner, large[i], m, n) == Result::Held && gHeld == 48 + 24 + 20);
        assert(joiner.tooLarge());
        expectDamaged(joiner, large.back(), 7);
        const uint32_t room = vtwire::joinedLimit(kInput) - kAround;
        for (const uint32_t says : {room, room + 1, 64u << 20, ~0u}) {
            Bytes lie = a[0];
            vtwire::put32(lie.data() + kAround, says);
            assert(give(joiner, lie, m, n) == Result::Held && joiner.tooLarge() == (says > room));
            assert(gHeld == (says > room ? 48 + 24 + 20 : vtwire::joinedLimit(kInput)));
            for (int i = 0; i < 40; ++i) assert(give(joiner, a[1], m, n) == Result::Held);
            assert(gHeld == 48 + 24 + 20);
            expectDamaged(joiner, a[2], 7);
            assert(!joiner.tooLarge());
        }
        // Before the decoder is there no piece of 2 MiB is kept.
        assert(give(joiner, a[0], m, n, 0) == Result::Held && joiner.tooLarge() && gHeld == 48 + 24 + 20);
        joiner.drop();

        // More than there is memory for.
        gLargest = 1u << 20;
        assert(give(joiner, a[0], m, n) == Result::Held && give(joiner, a[1], m, n) == Result::Held && gHeld == 48 + 24 + 20);
        expectDamaged(joiner, a[2], 7);
        gLargest = 0;
        assert(give(joiner, a[0], m, n) == Result::Held);
        expectDamaged(joiner, a[2], -1);
        gLargest = ~0u;
        expectWhole(joiner, a, frame(1, 7, 4, big, ~0u)[0]);
    }
    assert(!gHeld);
}

int main() { testFrameInPieces(); puts("video pieces ok"); }
