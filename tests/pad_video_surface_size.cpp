// SPDX-License-Identifier: BSD-2-Clause-Patent
// What the kernel asks of the guest's pixel buffers (pixelBufferAttributes, cut out of the patched VtHost.cpp by
// tests/test_pad_video_surface_size.py): "sizes" compares the memory with the decoder's own buffer size, otherwise the message goes to stdout.
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "VtWire.h"
#include "VtStreamSize.h"
extern "C" {
#include "QcomIrisBuffers.h"
}
using namespace vtwire;
struct Session { uint32_t width, height, extendBottom; bool tenBit; uint8_t uuid[16]; void *client; };
static bool direct = true;
static bool directLayout() { return direct; }
static bool sendToGuest(void *, const Writer &w, const uint8_t *buffer) { assert(w.ok() && w.size() <= 512); fwrite(buffer, 1, w.size(), stdout); return true; }
#include "Attributes.inc"
int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "sizes")) {
        unsigned n = 0;
        for (int ten = 0; ten < 2; ++ten) for (uint32_t w = 96; w <= 4096; w += 2) for (uint32_t h = 96; h <= 2304; h += 46) {
            const uint32_t rows = (h + 31) & ~31u, wide = ten ? ((w * 2 + 255) & ~255u) / 2 : (w + 127) & ~127u;
            struct qcom_iris_buffer_query q = {};
            q.codec = QcomIrisCodecHevc; q.src_width = w; q.src_height = h; q.dst_width = wide; q.dst_height = rows; q.num_vpp_pipe = 4; q.ten_bit = ten;
            assert(pictureBytes(w, rows, ten) == qcom_iris_buffer_size(&q, QcomIrisBufOutput)); ++n;
        }
        printf("%u sizes ok\n", n);
        return 0;
    }
    Session s = {}; s.width = atoi(argv[1]); s.height = atoi(argv[2]); s.tenBit = atoi(argv[3]); direct = atoi(argv[4]);
    s.extendBottom = direct ? ((s.height + 31) & ~31u) - s.height : 0;
    pixelBufferAttributes(&s);
}
