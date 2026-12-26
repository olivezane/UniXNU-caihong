// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026, UniXNU contributors. All rights reserved.
// Which size the guest's pixel buffers get at a stream's start and after a change inside it.
// c++ -std=c++17 -Wall -Wextra -fsanitize=address,undefined -I package/iris33 tests/pad_video_stream_size.cpp -o /tmp/t && /tmp/t
#include "VtStreamSize.h"
#include <cassert>
#include <cstdio>

int main() {
    struct { uint32_t visibleWidth, visibleHeight; bool change; uint32_t width, height; bool again; uint32_t newWidth, newHeight; } cases[] = {
        {1920, 1080, false, 1920, 1080, false, 1920, 1080},
        {1920, 1088, false, 1920, 1080, false, 1920, 1080},   // the coded size of a stream whose crop nobody gave: the container's
        {1920, 1080, false, 1280, 720, true, 1920, 1080},     // the container is wrong: a session started again behind a change
        {1920, 1080, true, 1280, 720, true, 1920, 1080},
        {960, 540, true, 1920, 1080, true, 960, 540},
        {1920, 1080, true, 1920, 1088, true, 1920, 1080},     // inside a stream every difference counts
        {1920, 1080, true, 1920, 1080, false, 1920, 1080},    // a change of something else
        {0, 0, true, 1920, 1080, false, 1920, 1080},          // nothing known
    };
    for (const auto &c : cases) {
        uint32_t width = c.width, height = c.height;
        assert(vtwire::takeStreamSize(c.visibleWidth, c.visibleHeight, c.change, width, height) == c.again);
        assert(width == c.newWidth && height == c.newHeight);
    }
    puts("stream size: ok");
}
