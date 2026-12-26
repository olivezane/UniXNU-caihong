/* SPDX-License-Identifier: GPL-2.0-only */
/* A VP9 stream that changes its size inside one session, against the recording firmware of the upstream session test
 * (sources/UniXNU-sheng/drivers/QcomIris/tests/session_host.c). Built and run by tests/test_pad_video_size_change.py. */
#define main upstream_main
#include "session_host.c"
#undef main

static unsigned passed, passed_drained;
static void last_passed(void *c, struct qcom_iris_session *s, bool drained) {(void)c; (void)s; ++passed; passed_drained += drained;}

static void stream(struct qcom_iris_session *s, uint32_t width, uint32_t height)
{
    const uint32_t resolution = width << 16 | height, crop[2] = {0, 0}, depth = (8u << 16) | 8, frames = HFI_BITMASK_FRAME_MBS_ONLY_FLAG, min = 9;
    changed = false;
    begin(s);
    add(HFI_PROP_BITSTREAM_RESOLUTION, HFI_PORT_BITSTREAM, 0, HFI_PAYLOAD_U32, &resolution, 4);
    add(HFI_PROP_CROP_OFFSETS, HFI_PORT_BITSTREAM, 0, HFI_PAYLOAD_64_PACKED, crop, 8);
    add(HFI_PROP_LUMA_CHROMA_BIT_DEPTH, HFI_PORT_BITSTREAM, 0, HFI_PAYLOAD_U32, &depth, 4);
    add(HFI_PROP_CODED_FRAMES, HFI_PORT_BITSTREAM, 0, HFI_PAYLOAD_U32, &frames, 4);
    add(HFI_PROP_BUFFER_FW_MIN_OUTPUT_COUNT, HFI_PORT_BITSTREAM, 0, HFI_PAYLOAD_U32, &min, 4);
    add(HFI_CMD_SETTINGS_CHANGE, HFI_PORT_BITSTREAM, HFI_FW_FLAGS_SUCCESS, HFI_PAYLOAD_NONE, NULL, 0);
    finish(s);
    assert(changed && info.supported && info.crop_width == width && info.crop_height == height);
}

/* The last picture from before is out: the output side stopped, and started again for what follows. */
static void restart(struct qcom_iris_session *s, uint32_t left)
{
    assert(!qcom_iris_session_stop(s, false) && s->state == QcomIrisInputStreaming);
    assert((s->sub_state & (QcomIrisSubDrc | QcomIrisSubDrcLast)) == (QcomIrisSubDrc | QcomIrisSubDrcLast));
    const unsigned from = count;
    assert(!qcom_iris_decoder_start_output(s, info.output_width, info.output_height));
    const int resume = find(from, HFI_CMD_RESUME, HFI_PORT_BITSTREAM), start = find(from, HFI_CMD_START, HFI_PORT_RAW);
    assert(resume >= 0 && sent[resume].payload0 == HFI_CMD_SETTINGS_CHANGE && start > resume);
    assert(s->state == QcomIrisStreaming && s->sub_state == left);
}

int main(void)
{
    static struct qcom_iris_session s;
    static struct qcom_iris_session_ops with;
    uint32_t header_id = 0, packet_id = 0;
    with = ops;
    with.last_passed = last_passed;
    qcom_iris_session_init(&s, &with, &header_id, &packet_id, 1, false, QcomIrisCodecVp9, 4);
    assert(!qcom_iris_session_open(&s) && !qcom_iris_decoder_set_format(&s, 1280, 720) && !qcom_iris_decoder_start_input(&s));
    stream(&s, 1280, 720);
    assert(!qcom_iris_decoder_start_output(&s, info.output_width, info.output_height) && !s.sub_state);

    /* 1080p follows. The old pictures still come out; the last flag on an empty buffer is no failed picture and ends no drain. */
    stream(&s, 1920, 1080);
    assert(s.sub_state == (QcomIrisSubDrc | QcomIrisSubInputPause));
    output_count = 0;
    buffer_done(&s, HFI_BUFFER_RAW, HFI_PORT_RAW, 0, 0x60000000, 1413120, 0, 29, HFI_GEN2_PICTURE_P);
    assert(output_count == 1 && !outputs[0].last && !outputs[0].error);
    buffer_done(&s, HFI_BUFFER_RAW, HFI_PORT_RAW, 1, 0x61000000, 0, HFI_BUF_FW_FLAG_PSC_LAST, 30, 0);
    assert(output_count == 2 && outputs[1].last && !outputs[1].drained && !outputs[1].error && !passed);
    restart(&s, 0);

    /* 540p follows, a drain asked for meanwhile, the last flag without a buffer: the drain goes on behind the change. */
    stream(&s, 960, 540);
    assert(!qcom_iris_decoder_drain(&s));
    deliver(&s, HFI_INFO_HFI_FLAG_PSC_LAST, HFI_PORT_RAW, 0, NULL, 0);
    assert(passed == 1 && !passed_drained && output_count == 2);
    deliver(&s, HFI_INFO_HFI_FLAG_PSC_LAST, HFI_PORT_RAW, 0, NULL, 0);
    assert(passed == 1);   /* said once */
    restart(&s, QcomIrisSubDrain);
    buffer_done(&s, HFI_BUFFER_RAW, HFI_PORT_RAW, 2, 0x62000000, 0, HFI_BUF_FW_FLAG_LAST, 0, 0);
    assert(outputs[2].last && outputs[2].drained && !outputs[2].error && (s.sub_state & QcomIrisSubDrainLast));
    assert(!qcom_iris_decoder_resume(&s) && !s.sub_state);
    puts("size change, session: ok");
    return 0;
}
