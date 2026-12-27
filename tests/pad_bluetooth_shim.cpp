// SPDX-License-Identifier: BSD-2-Clause-Patent
// The Bluetooth command filter: what bluetoothd asks for the official keyboard's connection, with real frames cut at every place.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <vector>
#define IOLog(...) ((void)0)
#include "../package/PadBluetoothHciShim.inc"

static std::vector<uint8_t> out, in;
static size_t accept = SIZE_MAX;
static size_t deliver(const uint8_t *p, size_t n) { n = n < accept ? n : accept; out.insert(out.end(), p, p + n); return n; }
static uint32_t take(uint8_t *p, uint32_t n) {
    n = n < in.size() ? n : uint32_t(in.size());
    memcpy(p, in.data(), n); in.erase(in.begin(), in.begin() + n);
    return n;
}
static const uint8_t board[6] = {0x66, 0x55, 0x44, 0x33, 0x22, 0x11}, other[6] = {0x01, 0x55, 0x44, 0x33, 0x22, 0x11};

static std::vector<uint8_t> connected(uint8_t sub, uint8_t status, uint16_t handle, const uint8_t *peer) {
    std::vector<uint8_t> e = {0x04, 0x3e, 0, sub, status, uint8_t(handle), uint8_t(handle >> 8), 0, 0};
    e.insert(e.end(), peer, peer + 6);
    if (sub != 1) e.insert(e.end(), 12, 0);
    for (uint8_t b : {12, 0, 0, 0, 36, 0, 0}) e.push_back(b);
    e[2] = uint8_t(e.size() - 3);
    return e;
}
static void receive(PadBtVscShim &s, std::vector<uint8_t> e, size_t piece) {
    out.clear();
    for (size_t at = 0; at < e.size();) at += s.forwardRealRx(&e[at], std::min(piece, e.size() - at), deliver);
    assert(out == e);                                     // nothing of it is changed on the way
}
static std::vector<uint8_t> update(PadBtVscShim &s, uint16_t handle, uint16_t latency = 22, uint16_t timeout = 200) {
    in = {0x01, 0x13, 0x20, 14, uint8_t(handle), uint8_t(handle >> 8), 12, 0, 12, 0, uint8_t(latency), 0, uint8_t(timeout), uint8_t(timeout >> 8), 4, 0, 4, 0};
    assert(s.pullFrame(take) == 1 && s.txHave == 18);
    std::vector<uint8_t> sent(s.txBuf, s.txBuf + s.txHave);
    s.consumeForwarded();
    return sent;
}
static unsigned latency(const std::vector<uint8_t> &f) { return f[10] | f[11] << 8; }
static unsigned timeout(const std::vector<uint8_t> &f) { return f[12] | f[13] << 8; }

// The own address type that the chip sees in 0x2041 and 0x200b when macOS asks for `type`.
static void scan(PadBtVscShim &s, uint8_t type, uint8_t sees) {
    in = {0x01, 0x41, 0x20, 8, type, 0, 1, 0, 0x30, 0, 0x30, 0};
    assert(s.pullFrame(take) == 1 && s.txHave == 12 && s.txBuf[4] == sees); s.consumeForwarded();
    in = {0x01, 0x0b, 0x20, 7, 0, 0x30, 0, 0x30, 0, type, 0};
    assert(s.pullFrame(take) == 1 && s.txHave == 11 && s.txBuf[9] == sees); s.consumeForwarded();
}
static void randomAddress(PadBtVscShim &s, uint8_t status, size_t piece) {
    in = {0x01, 0x05, 0x20, 6, 1, 2, 3, 4, 5, 0x46};
    assert(s.pullFrame(take) == 1 && s.txHave == 10); s.consumeForwarded();
    receive(s, {0x04, 0x0e, 4, 1, 0x05, 0x20, status}, piece);
}

int main() {
    for (size_t piece = 1; piece < 9; ++piece)
        for (size_t some : {size_t(1), size_t(3), SIZE_MAX}) {
            static PadBtVscShim s; s = {}; s.reset();
            accept = some;
            scan(s, 3, 2); scan(s, 1, 0); scan(s, 0, 0);
            randomAddress(s, 0x0c, piece); scan(s, 3, 2);                       // refused: a connection request was pending
            receive(s, {0x04, 0x0e, 4, 1, 0x06, 0x20, 0}, piece); scan(s, 3, 2); // the answer to another command
            receive(s, {0x04, 0x0f, 4, 0, 1, 0x05, 0x20}, piece); scan(s, 3, 2); // Command Status
            randomAddress(s, 0, piece); scan(s, 3, 3); scan(s, 1, 1);
            randomAddress(s, 0x0c, piece); scan(s, 3, 3);                       // the first one still holds
            in = {0x01, 0x03, 0x0c, 0};
            assert(s.pullFrame(take) == 1); s.consumeForwarded(); scan(s, 3, 2); // reset
        }
    for (uint8_t sub : {0x01, 0x0a, 0x29})
        for (size_t piece = 1; piece < 40; ++piece)
            for (size_t some : {size_t(1), size_t(3), SIZE_MAX}) {
                static PadBtVscShim s; s = {}; s.reset();
                accept = some;
                receive(s, connected(sub, 0, 0x000d, board), piece);
                assert(latency(update(s, 0x000d)) == 22);                       // the keyboard's address is not known yet
                s.keyboard = pad_cover::addressKey(board);
                const auto f = update(s, 0x000d);
                assert(latency(f) == 0 && timeout(f) == 500 && f[6] == 12 && f[8] == 12 && f[14] == 4 && f[4] == 0x0d);
                assert(timeout(update(s, 0x000d, 0, 600)) == 600);
                assert(latency(update(s, 0x000e)) == 22);
                receive(s, connected(sub, 0, 0x000e, other), piece);
                assert(latency(update(s, 0x000e)) == 22 && latency(update(s, 0x000d)) == 0);
                receive(s, connected(sub, 0, 0x000d, other), piece);            // the number goes to another device
                assert(latency(update(s, 0x000d)) == 22);
                receive(s, connected(sub, 2, 0x000f, board), piece);            // this one did not succeed
                assert(latency(update(s, 0x000f)) == 22);
                receive(s, connected(sub, 0, 0x0010, board), piece);
                assert(latency(update(s, 0x0010)) == 0);
                s.reset();
                assert(latency(update(s, 0x0010)) == 22);
            }
    // Short and foreign events after the same first bytes, and bulk data that looks like one.
    static PadBtVscShim s; s = {}; s.reset(); s.keyboard = pad_cover::addressKey(board); accept = SIZE_MAX;
    receive(s, {0x04, 0x3e, 4, 0x01, 0, 0x0d, 0}, 7);
    std::vector<uint8_t> data = {0x02, 0x3e, 0x20, 15, 0};
    auto inner = connected(1, 0, 0x0d, board); data.insert(data.end(), inner.begin(), inner.begin() + 15);
    receive(s, data, 5);
    assert(latency(update(s, 0x0d)) == 22);
    assert(pad_cover::addressKey("11:22:33:44:55:66") == pad_cover::addressKey(board));
    for (const char *bad : {"", "11:22:33:44:55", "11:22:33:44:55:6", "11:22:33:44:55:6g", "11-22-33-44-55-66", "11:22:33:44:55:66:"}) assert(!pad_cover::addressKey(bad));
    puts("pad_bluetooth_shim: OK");
}
