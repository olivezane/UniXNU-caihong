/* SPDX-License-Identifier: GPL-2.0-only */
/* Closing a video session whose firmware answers late or never: nothing the firmware may still use is let go. The real IrisCore.c and
 * IrisSession.c against the registers, queues and platform of the upstream core test (sources/UniXNU-sheng/drivers/QcomIris/tests/core_host.c)
 * and a firmware that remembers which sessions it has. Built and run by tests/test_pad_video_close.py.
 * With -DBEFORE it does what the driver did before opd2404-close-wait.patch. */
#include "QcomIrisHfi.h"
#undef QCOM_IRIS_QUEUE_BYTES
#define QCOM_IRIS_QUEUE_BYTES (3u * 1024u * 1024u)     /* this tablet's firmware has more behind the queues */
#define main upstream_main
#include "core_host.c"
#undef main

#ifdef BEFORE
#define QCOM_IRIS_ERROR_STOPPED 0
static bool qcom_iris_core_answer_pending(const struct qcom_iris_core *c, const struct qcom_iris_session *s) {(void)c; return !s->responded && s->state != QcomIrisError;}
static int qcom_iris_core_close_session(struct qcom_iris_core *c, struct qcom_iris_session *s)
{
    const int r = qcom_iris_session_close(s);
    qcom_iris_core_remove_session(c, s);
    return r;
}
#endif
#define CHECK(x) do {if (!(x)) {fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1);}} while (0)

/* ---- the firmware's sessions ---- */
static bool has[64];                  /* by session id: opened, and neither closed nor the firmware stopped */
static unsigned unloads, closes, stops, opens;
static int close_after, stop_after;   /* waiting steps until the answer; -1: none */
static bool watchdog;                 /* in the next wait the firmware dies and the recovery runs */
static int close_due = -1, stop_due = -1;
static uint32_t close_id, stop_id, stop_port;

static void answer(uint32_t id, uint32_t type, uint32_t port, uint32_t flags)
{
    uint8_t out[256];
    struct qcom_iris_hfi_writer w;
    qcom_iris_hfi_begin(&w, out, sizeof out, id, 0);
    qcom_iris_hfi_add(&w, type, flags, HFI_PAYLOAD_NONE, port, 0, NULL, 0);
    fw_write(QcomIrisMsgQ, out, qcom_iris_hfi_size(&w));
}
static void firmware(void)
{
    static uint8_t in[4096];
    while (fw_read(in)) {
        const uint32_t id = ((const struct qcom_iris_hfi_header *)in)->session_id;
        for (const struct qcom_iris_hfi_packet *p = qcom_iris_hfi_next(in, NULL); p; p = qcom_iris_hfi_next(in, p)) {
            if (p->type == HFI_CMD_OPEN) {has[p->payload[0]] = true; ++opens;}
            if (p->type == HFI_CMD_CLOSE) {++closes; close_id = id; close_due = close_after;}
            if (p->type == HFI_CMD_STOP) {++stops; stop_id = id; stop_port = p->port; stop_due = stop_after;}
        }
    }
    if (stop_due >= 0 && stop_due-- == 0) answer(stop_id, HFI_CMD_STOP, stop_port, HFI_FW_FLAGS_SUCCESS);
    if (close_due >= 0 && close_due-- == 0) {has[close_id] = false; answer(close_id, HFI_CMD_CLOSE, HFI_PORT_NONE, HFI_FW_FLAGS_SUCCESS);}
}
static bool thread(uint32_t status) {regs[0xb000c / 4] = status; return qcom_iris_core_thread(&core);}
static void stopped(void *c) {unload(c); ++unloads; memset(has, 0, sizeof has); close_due = stop_due = -1;}
static void recover(void)
{
    CHECK(scheduled_recovery == (int)QCOM_IRIS_RECOVERY_MS);
    scheduled_recovery = -1;
    regs[0xa0048 / 4] = 0;
    qcom_iris_core_recover(&core);
}

/* ---- a client ---- */
struct client {struct qcom_iris_session s; struct qcom_iris_session_ops ops; unsigned buffers, failures; uint32_t failed_with;};
static int c_allocate(void *c, uint32_t bytes, uint64_t *address, void **handle)
{
    static uint64_t at = 0x30000000;
    *address = at; at += (bytes + 4095) & ~4095u;
    ++((struct client *)c)->buffers;
    *handle = c;
    return 0;
}
static void let_go(struct client *c)
{
    CHECK(!has[c->s.session_id]);     /* the firmware may still write to it */
    CHECK(core.powered);              /* the SMMU is told with the hardware on */
}
static void c_release(void *c, void *handle) {(void)handle; let_go(c); --((struct client *)c)->buffers;}
static void c_failed(void *c, struct qcom_iris_session *s, uint32_t e) {(void)s; ++((struct client *)c)->failures; ((struct client *)c)->failed_with = e;}
static bool c_wait(void *c, struct qcom_iris_session *s, unsigned ms)
{
    (void)c;
    CHECK(ms == 1000);
    for (unsigned step = 0; step < 10 && qcom_iris_core_answer_pending(&core, s); ++step) {
        firmware();
        if (watchdog) {
            watchdog = false;
            irq_enabled = false;
            CHECK(!thread(1u << 3));
            recover();
        } else thread(1u << 2);
    }
    return s->responded;
}
static void start(struct client *c)
{
    memset(c, 0, sizeof *c);
    c->ops = (struct qcom_iris_session_ops){.context = c, .send = s_send, .allocate = c_allocate, .release = c_release, .wait = c_wait, .failed = c_failed};
    qcom_iris_session_init(&c->s, &c->ops, &core.header_id, &core.packet_id, qcom_iris_core_session_id(&core), false, QcomIrisCodecH264, 4);
    CHECK(!qcom_iris_core_add_session(&core, &c->s) && !qcom_iris_session_open(&c->s));
    CHECK(!qcom_iris_decoder_set_format(&c->s, 1280, 720) && !qcom_iris_decoder_start_input(&c->s));
    firmware();
    CHECK(c->buffers && has[c->s.session_id] && c->s.state == QcomIrisInputStreaming);
}
static void ended(struct client *c)
{
    let_go(c);     /* now the client's own buffers are unmapped */
    CHECK(!c->buffers && c->s.state == QcomIrisDeinit && !core.usage);
    for (unsigned i = 0; i < QcomIrisMaxSessions; ++i) CHECK(core.sessions[i] != &c->s);
}
static void counters(void) {unloads = closes = stops = 0; trace[0] = 0; close_after = stop_after = 0; scheduled_recovery = -1;}

int main(void)
{
    static struct qcom_iris_core_ops platform;
    static struct client a, b;
    platform = ops;
    platform.unload_firmware = stopped;
    qcom_iris_core_setup(&core, &platform, &vpu, &queues, sfr, 0x26400000, 4);
    CHECK(!qcom_iris_core_init(&core));

    /* All well. */
    counters(); start(&a);
    CHECK(!qcom_iris_session_stop(&a.s, true) && !qcom_iris_core_close_session(&core, &a.s));
    ended(&a);
    CHECK(closes == 1 && stops == 1 && !unloads && !a.failures);

    /* The firmware failed the session (a bad stream) and takes a while to close it. Another one plays on. */
    counters(); start(&a); start(&b);
    answer(a.s.session_id, HFI_ERROR_FATAL, HFI_PORT_NONE, 0);
    thread(1u << 2);
    CHECK(a.failures == 1 && a.s.state == QcomIrisError);
    close_after = 5;
    CHECK(!qcom_iris_core_close_session(&core, &a.s));
    ended(&a);
    CHECK(closes == 1 && !unloads && !b.failures && has[b.s.session_id]);

    /* No answer to STOP: closed then, once, and the late answer to STOP is not the one to CLOSE. */
    counters(); stop_after = 12; close_after = 8;
    CHECK(qcom_iris_session_stop(&b.s, true) && b.s.state == QcomIrisError && stops == 1);
    CHECK(!qcom_iris_core_close_session(&core, &b.s));
    ended(&b);
    CHECK(closes == 1 && !unloads);

    /* No answer to CLOSE: the firmware is stopped, then the buffers go, with the hardware on. The other session is told. */
    counters(); start(&a); start(&b);
    close_after = -1;
    CHECK(qcom_iris_core_close_session(&core, &a.s));
    ended(&a);
    CHECK(closes == 1 && unloads == 1 && b.failures == 1 && b.failed_with == QCOM_IRIS_ERROR_STOPPED && core.state == QcomIrisCoreError);
    CHECK(qcom_iris_core_close_session(&core, &b.s));     /* before the recovery */
    ended(&b);
    CHECK(closes == 1 && unloads == 1);
    trace[0] = 0;
    recover();
    CHECK(!strncmp(trace, "hw-off ctrl-off irq-off ctrl-on hw-on irq-on load ", 50) && unloads == 1 && core.state == QcomIrisCoreInit);

    /* The firmware dies in the wait and is started again: the new one is not this session's and stays. */
    counters(); start(&a);
    close_after = -1; watchdog = true;
    CHECK(qcom_iris_core_close_session(&core, &a.s));
    ended(&a);
    CHECK(unloads == 1 && core.state == QcomIrisCoreInit && scheduled_recovery == -1);

    /* A session left from the firmware before, closed when the new one sleeps: no command for it, the hardware is woken. */
    counters(); start(&a);
    irq_enabled = false;
    CHECK(!thread(1u << 3) && a.failures == 1);
    recover();
    now += 5000; pc_ready = true;
    qcom_iris_core_autosuspend(&core);
    CHECK(core.suspended && !core.powered);
    pc_ready = false;
    CHECK(qcom_iris_core_close_session(&core, &a.s));
    ended(&a);
    firmware();
    CHECK(!closes && unloads == 1 && core.state == QcomIrisCoreInit);

    /* A system error, closed before the recovery: the firmware may still run, so it is stopped first. */
    counters(); start(&a);
    irq_enabled = false;
    CHECK(!thread(1u << 3) && has[a.s.session_id]);
    CHECK(qcom_iris_core_close_session(&core, &a.s));
    ended(&a);
    CHECK(unloads == 1);
    recover();
    CHECK(unloads == 1 && core.state == QcomIrisCoreInit);

    /* A recovery nobody asks for any more leaves a good core alone. */
    counters();
    qcom_iris_core_recover(&core);
    CHECK(!unloads && core.state == QcomIrisCoreInit);

    /* The new firmware does not answer or refuses: off, and the next one that opens tries again. */
    for (unsigned i = 0; i < 2; ++i) {
        counters(); start(&a);
        close_after = -1;
        CHECK(qcom_iris_core_close_session(&core, &a.s));
        mode = i ? Refuse : Silent;
        recover();
        CHECK(core.state == QcomIrisCoreDeinit && !core.powered && !irq_enabled && unloads == 2);
        mode = Answer;
        CHECK(!qcom_iris_core_init(&core));
        counters(); start(&a);
        CHECK(!qcom_iris_core_close_session(&core, &a.s));
        ended(&a);
    }
    puts("ok");
    return 0;
}
