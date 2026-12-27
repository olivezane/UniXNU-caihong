/* SPDX-License-Identifier: GPL-2.0-only */
/* The buffer layer (IrisMedia.cpp) through a size change, with the stand-ins of the upstream test
 * (sources/UniXNU-sheng/drivers/QcomIris/tests/media_host.cpp). Built and run by tests/test_pad_video_size_change.py. */
#define main upstream_main
#include "media_host.cpp"
#undef main

extern "C" {   /* the encoder's calls, which this test never makes */
#define NEVER(name, ...) int name(struct qcom_iris_session *, ##__VA_ARGS__) { abort(); }
NEVER(qcom_iris_encoder_set_format, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t)
NEVER(qcom_iris_encoder_set_bit_depth, bool)
NEVER(qcom_iris_encoder_set_fps_q16, uint32_t)
NEVER(qcom_iris_encoder_start_input)
NEVER(qcom_iris_encoder_start_output)
NEVER(qcom_iris_encoder_drain)
NEVER(qcom_iris_encoder_resume)
NEVER(qcom_iris_encoder_request_sync_frame)
static uint32_t closing;
static unsigned unmapsAtClose;
int qcom_iris_core_close_session(struct qcom_iris_core *, struct qcom_iris_session *) {
    unmapsAtClose = unmaps;
    if (closing) {   /* the wait for the firmware, the lock dropped: nothing more is taken for the session */
        uint32_t type = Output;
        CHECK(io(closing, IocStreamon, &type, 4) == 5);
    }
    return 0;
}
void qcom_iris_encoder_set_color(struct qcom_iris_session *, uint32_t, uint32_t, uint32_t, bool) { abort(); }
}

static struct qcom_iris_stream_info size(uint32_t width, uint32_t height) {
    struct qcom_iris_stream_info i = {};
    i.coded_width = width; i.coded_height = height; i.crop_width = width; i.crop_height = height;
    i.output_width = (width + 127) & ~127u; i.output_height = (height + 31) & ~31u; i.output_min_count = 6;
    i.output_size = i.output_width * i.output_height * 3 / 2;
    i.bit_depth = 8 << 16 | 8; i.supported = true;
    return i;
}

int main(void) {
    enum : uint32_t { IocGSelection = 94, FlagLast = 0x00100000 };
    iris_media_set_sink(IrisMediaDecoder, sink, nullptr);
    uint32_t id = 0;
    CHECK(iris_media_open(IrisMediaDecoder, &id) == 0);
    V4l2Format f = {};
    f.type = Output; f.width = 1280; f.height = 720; f.pixelformat = 0x30395056; f.num_planes = 1; f.planes[0].sizeimage = 2 << 20;
    uint32_t type = Output, request[5] = {4, Output, 2, 0, 0}, selection[16] = {1, 0x100};
    CHECK(io(id, IocSFmt, &f, sizeof f) == 0 && io(id, IocReqbufs, request, sizeof request) == 0 && io(id, IocStreamon, &type, 4) == 0);
    CHECK(io(id, IocGSelection, selection, sizeof selection) != 0);   /* nothing known yet */
    const uint32_t sizes[][2] = {{1280, 720}, {1920, 1080}, {960, 540}};
    IOMemoryDescriptor pictures[3][2];
    bool draining = false;
    for (unsigned n = 0; n < 3; ++n) {
        const struct qcom_iris_stream_info now = size(sizes[n][0], sizes[n][1]);
        if (n) session->sub_state |= QcomIrisSubDrc | QcomIrisSubInputPause;
        seenCount = 0;
        ops->settings_change(ops->context, session, &now);
        pump();
        CHECK(seenCount == 1 && seen[0].kind == 2 && seen[0].event == 5);
        if (n) {
            /* a picture from before comes out, and its buffer goes back at the size it has: the decoder still needs it */
            struct qcom_iris_frame old = {};
            const struct qcom_iris_stream_info before = size(sizes[n - 1][0], sizes[n - 1][1]);
            old.data_size = before.output_size;
            ops->output_done(ops->context, session, &old);
            pump();
            V4l2Buffer again = {};
            again.type = Capture;
            CHECK(io(id, IocQuerybuf, &again, sizeof again) == 0 && again.plane.length == before.output_size);
            const unsigned given = asked.queuedOut;
            CHECK(iris_media_qbuf(IrisMediaDecoder, id, &again, &pictures[n - 1][0]) == 0 && asked.queuedOut == given + 1 &&
                  lastOut.size == before.output_size);
            if (n == 1) {   /* a drain asked for while the change is under way */
                uint32_t stop[18] = {1};
                CHECK(io(id, IocDecoderCmd, stop, sizeof stop) == 0);
                draining = true;
            }
            seenCount = 0;
            session->sub_state |= QcomIrisSubDrcLast | QcomIrisSubOutputPause;
            if (n == 1) {
                struct qcom_iris_frame last = {};
                last.index = 1; last.last = true;
                ops->output_done(ops->context, session, &last);
                pump();
                CHECK(seenCount == 1 && seen[0].kind == 1 && (seen[0].buffer.flags & FlagLast));   /* no EOS: the drain is not over */
            } else {
                ops->last_passed(ops->context, session, false);
                pump();
                CHECK(seenCount == 1 && seen[0].kind == 2 && seen[0].event == 2);
            }
            type = Capture;
            uint32_t none[5] = {0, Capture, 2, 0, 0};
            CHECK(io(id, IocReqbufs, none, sizeof none) != 0);   /* not while it streams */
            CHECK(io(id, IocStreamoff, &type, 4) == 0 && io(id, IocReqbufs, none, sizeof none) == 0);
        }
        memset(selection, 0, sizeof selection);
        selection[0] = 1; selection[1] = 0x100;
        CHECK(io(id, IocGSelection, selection, sizeof selection) == 0 && selection[5] == sizes[n][0] && selection[6] == sizes[n][1]);
        V4l2Format c = {};
        c.type = Capture;
        CHECK(io(id, IocGFmt, &c, sizeof c) == 0 && c.width == now.output_width && c.height == now.output_height);
        uint32_t captures[5] = {8, Capture, 2, 0, 0};
        CHECK(io(id, IocReqbufs, captures, sizeof captures) == 0);
        const unsigned queued = asked.queuedOut;
        for (unsigned i = 0; i < 2; ++i) {
            pictures[n][i].length = now.output_size;
            V4l2Buffer p = {};
            p.type = Capture; p.index = i;
            CHECK(io(id, IocQuerybuf, &p, sizeof p) == 0 && p.plane.length == now.output_size);
            CHECK(iris_media_qbuf(IrisMediaDecoder, id, &p, &pictures[n][i]) == 0);
        }
        type = Capture;
        CHECK(io(id, IocStreamon, &type, 4) == 0 && asked.queuedOut == queued + 2);
        session->sub_state = 0;
    }
    /* the drain asked for during the first change ends with its own last buffer */
    CHECK(draining);
    struct qcom_iris_frame end = {};
    end.last = end.drained = true;
    seenCount = 0;
    ops->output_done(ops->context, session, &end);
    pump();
    CHECK(seenCount == 2 && seen[0].kind == 1 && (seen[0].buffer.flags & FlagLast) && seen[1].kind == 2 && seen[1].event == 2);
    const unsigned before = unmaps;
    closing = id;
    CHECK(iris_media_close(IrisMediaDecoder, id) == 0);
    CHECK(unmapsAtClose == before && unmaps >= before + 2);   /* the client's buffers only after the firmware is done */
    puts("size change, buffers: ok");
    return 0;
}
