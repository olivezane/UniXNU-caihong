// SPDX-License-Identifier: BSD-2-Clause-Patent
// The decoder sessions of kernel/VtHost.cpp (the real file) with a simulated program and a simulated decoder: a player that waits for all frames
// after every one, a session that starts in the middle, frames without a picture. The decoder behaves as measured on the tablet: no picture
// before an IDR or I picture (scripts/tablet/step_decode_check.m). Time runs ten times as fast. argv[1]: the case.
#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>
using std::chrono::steady_clock;
constexpr uint64_t Speed = 10;

// --- the kernel -------------------------------------------------------------------------------------------------------------
typedef int IOReturn, kern_return_t, wait_result_t;
typedef uint32_t IOOptionBits, mach_port_t, mach_port_name_t;
typedef uint64_t AbsoluteTime;
typedef void *task_t, *ipc_space_t;
typedef std::thread *thread_t;
enum { kIOReturnSuccess = 0, KERN_SUCCESS = 0, THREAD_TIMED_OUT = 1, THREAD_AWAKENED = 0, THREAD_UNINT = 0, kIODirectionInOut = 3, kIODirectionIn = 1, kIODirectionOut = 2,
       kIOMemoryPageable = 0x10000, kIOMemoryIncoherentIOFlush = 1, kIOMemoryPhysicallyContiguous = 16, kIOMemoryKernelUserShared = 0, kMillisecondScale = 1000000, kIOMapAnywhere = 1,
       kIOExternalMethodArgumentsCurrentVersion = 2 };
static task_t kernel_task;
static uint64_t mach_absolute_time() { return uint64_t(steady_clock::now().time_since_epoch().count()) * Speed; }
static void nanoseconds_to_absolutetime(uint64_t n, uint64_t *t) { *t = n; }
static void absolutetime_to_nanoseconds(uint64_t t, uint64_t *n) { *n = t; }
static void clock_interval_to_deadline(uint32_t n, uint32_t scale, uint64_t *t) { *t = mach_absolute_time() + uint64_t(n) * scale; }
static void IOSleep(unsigned ms) { std::this_thread::sleep_for(std::chrono::nanoseconds(uint64_t(ms) * 1000000 / Speed)); }
struct IOLock { std::mutex m; std::condition_variable c; };
static IOLock *IOLockAlloc() { return new IOLock; }
static void IOLockFree(IOLock *) {}      // kept: a waker may still hold it
static void IOLockLock(IOLock *l) { l->m.lock(); }
static void IOLockUnlock(IOLock *l) { l->m.unlock(); }
static void IOLockWakeup(IOLock *l, void *, bool) { l->c.notify_all(); }
static int IOLockSleep(IOLock *l, void *, int) { std::unique_lock<std::mutex> u(l->m, std::adopt_lock); l->c.wait(u); u.release(); return 0; }
static int IOLockSleepDeadline(IOLock *l, void *, uint64_t t, int) {
    std::unique_lock<std::mutex> u(l->m, std::adopt_lock);
    const bool late = l->c.wait_until(u, steady_clock::time_point(steady_clock::duration(t / Speed))) == std::cv_status::timeout;
    u.release();
    return late ? THREAD_TIMED_OUT : 0;
}
static void *IOMalloc(size_t n) { return malloc(n); }
static void *IOMallocZero(size_t n) { return calloc(1, n); }
static void IOFree(void *p, size_t) { free(p); }
#define IOMallocData IOMalloc
#define IOFreeData IOFree
static bool verbose;
static void IOLog(const char *f, ...) { if (!verbose) return; va_list a; va_start(a, f); vfprintf(stderr, f, a); va_end(a); }
static int kernel_thread_start(void (*f)(void *, int), void *a, thread_t *t) { std::thread(f, a, 0).detach(); *t = nullptr; return 0; }
static void thread_deallocate(thread_t) {}
static thread_t current_thread() { return nullptr; }
static void thread_terminate(thread_t) {}
static task_t current_task() { return nullptr; }
static bool OSCompareAndSwapPtr(void *a, void *b, void *p) { return __sync_bool_compare_and_swap(static_cast<void **>(p), a, b); }
template <class T> static bool PE_parse_boot_argn(const char *name, T *v, size_t) { if (strcmp(name, "vt-direct")) return false; *v = 0; return true; }      // copied, not in place
static char *strnstr(const char *a, const char *b, size_t) { return const_cast<char *>(strstr(a, b)); }
#define OSSafeReleaseNULL(p) do { if (p) { (p)->release(); (p) = nullptr; } } while (0)
struct OSObject { virtual ~OSObject() {} void retain() {} void release() { delete this; } };
struct IOMemoryMap : OSObject { uint64_t getAddress() { return 0; } uint64_t getVirtualAddress() { return 0; } };
struct IOMemoryDescriptor : OSObject {
    int prepare(int = 0) { return 0; } int complete(int = 0) { return 0; } int performOperation(int, uint64_t, uint64_t) { return 0; }
    static IOMemoryDescriptor *withAddressRange(uint64_t, uint64_t, int, task_t) { return new IOMemoryDescriptor; }
    IOMemoryMap *map(int = 0) { return new IOMemoryMap; } IOMemoryMap *createMappingInTask(task_t, uint64_t, int, uint64_t = 0, uint64_t = 0) { return new IOMemoryMap; }
    uint64_t getLength() { return 0; } uint64_t getPhysicalSegment(uint64_t, uint64_t *, int = 0) { return 0; } uint64_t readBytes(uint64_t, void *, uint64_t) { return 0; }
};
struct IOBufferMemoryDescriptor : IOMemoryDescriptor {
    std::vector<uint8_t> bytes;
    static IOBufferMemoryDescriptor *inTaskWithOptions(task_t, IOOptionBits, uint64_t n, uint64_t = 0) { auto *b = new IOBufferMemoryDescriptor; b->bytes.resize(n); return b; }
    static IOBufferMemoryDescriptor *inTaskWithPhysicalMask(task_t t, IOOptionBits o, uint64_t n, uint64_t) { return inTaskWithOptions(t, o, n); }
    void *getBytesNoCopy() { return bytes.data(); }
};
struct IOService : OSObject {};
struct IOUserClient : OSObject { int clientClose() { return 0; } };

// --- the decoder (kernel/IrisMedia.h) -----------------------------------------------------------------------------------------
#include "IrisMedia.h"
#include "VtHost.inc"

struct Device {
    std::deque<std::pair<V4l2Buffer, std::vector<uint8_t>>> in; std::deque<V4l2Buffer> room; std::deque<std::pair<int64_t, bool>> ready;      // ready: a picture, or the end
    bool started = false, told = false;
};
static std::recursive_mutex deviceLock;
static std::map<uint32_t, Device> devices;
static uint32_t opened, open_now;
static std::atomic<int> closing;
static unsigned closeMs;
static std::set<int64_t> silent;      // frames the decoder gives no picture for
static bool deaf;                    // STOP is not answered
static void (*sink)(void *, const uint8_t *, uint32_t);
static void tell(uint32_t kind, uint32_t id, const void *body, uint32_t n) {
    std::vector<uint8_t> e(8 + n); memcpy(e.data(), &kind, 4); memcpy(e.data() + 4, &id, 4); memcpy(e.data() + 8, body, n);
    std::thread([e] { std::this_thread::sleep_for(std::chrono::microseconds(100)); sink(nullptr, e.data(), uint32_t(e.size())); }).detach();
}
static void tellBuffer(uint32_t id, const V4l2Buffer &b) { tell(1, id, &b, sizeof b); }
static void pump(uint32_t id, Device &d) {
    while (!d.in.empty()) {
        auto [b, bytes] = d.in.front(); d.in.pop_front();
        const uint8_t *nal = bytes.data() + bytes.size() - 6;      // the frame's NAL unit is the last, six bytes long
        if (!d.told) { d.told = true; const uint32_t change[14] = {EventSourceChange}; tell(2, id, change, sizeof change); }
        const bool intra = nal[1] == 0x88;
        if (intra) d.started = true;
        if (d.started && !silent.count(b.sec)) d.ready.push_back({b.sec, false});
        tellBuffer(id, b);
    }
    while (!d.ready.empty() && !d.room.empty()) {
        V4l2Buffer b = d.room.front(); d.room.pop_front();
        b.sec = d.ready.front().first; b.flags = d.ready.front().second ? uint32_t(BufFlagLast) : 0; b.plane.bytesused = d.ready.front().second ? 0 : 64; d.ready.pop_front();
        tellBuffer(id, b);
    }
}
unsigned iris_media_devices(void) { return 1; }
bool iris_media_is_up(unsigned) { return true; }
const char *iris_media_card(unsigned) { return "simulated decoder"; }
void iris_media_set_sink(unsigned, void (*f)(void *, const uint8_t *, uint32_t), void *) { sink = f; }
int iris_media_open(unsigned, uint32_t *id) { std::lock_guard g(deviceLock); *id = ++opened; ++open_now; devices[*id]; return 0; }
int iris_media_close(unsigned, uint32_t id) { ++closing; IOSleep(closeMs); std::lock_guard g(deviceLock); devices.erase(id); --open_now; return 0; }
int iris_media_qbuf(unsigned, uint32_t id, void *p, IOMemoryDescriptor *m) {
    std::lock_guard g(deviceLock); V4l2Buffer b; memcpy(&b, p, sizeof b); Device &d = devices[id];
    if (b.type == TypeOutputMplane) { const uint8_t *at = static_cast<uint8_t *>(static_cast<IOBufferMemoryDescriptor *>(m)->getBytesNoCopy()); d.in.push_back({b, {at, at + b.plane.bytesused}}); }
    else d.room.push_back(b);
    pump(id, d); return 0;
}
int iris_media_ioctl(unsigned, uint32_t id, uint32_t code, void *p, uint32_t, uint32_t) {
    std::lock_guard g(deviceLock); Device &d = devices[id]; uint32_t w[2]; 
    switch (code) {
    case IocQuerybuf: { V4l2Buffer b; memcpy(&b, p, sizeof b); b.plane.length = b.type == TypeOutputMplane ? 1 << 20 : 4096; memcpy(p, &b, sizeof b); return 0; }
    case IocGFmt: { V4l2Format f; memcpy(&f, p, sizeof f); f.width = 128; f.height = 96; f.pixelformat = cc("21VN"); f.num_planes = 1; f.planes[0] = {4096, 128, {}}; memcpy(p, &f, sizeof f); return 0; }
    case IocDecoderCmd: memcpy(w, p, 4); if (w[0] == DecCmdStop && !deaf) { d.ready.push_back({0, true}); pump(id, d); } return 0;
    case IocGCtrl: memcpy(w, p, 8); w[1] = 4; memcpy(p, w, 8); return 0;
    case IocStreamoff: memcpy(w, p, 4); if (w[0] == TypeCaptureMplane) d.room.clear(); return 0;
    case IocEnumFramesizes: case IocGSelection: return 22;
    default: return 0;
    }
}

// --- the program (VideoToolbox in it) -----------------------------------------------------------------------------------------
static const uint8_t uuid[16] = {1, 2, 3};
static void *host;
static std::mutex guestLock;
static std::condition_variable guestWake;
static std::map<uint64_t, int32_t> replies;
static std::deque<std::vector<uint8_t>> mail;
static std::set<int64_t> forgotten;
static std::map<int64_t, bool> pictures;      // handed over: with a picture or dropped
static int crashes;
static uint64_t nextRequest = 100;
static bool fromHost(void *, const uint8_t *m, uint32_t n) { std::lock_guard g(guestLock); mail.emplace_back(m, m + n); guestWake.notify_all(); return true; }
static void mailman() {
    for (;;) {
        std::unique_lock u(guestLock); guestWake.wait(u, [] { return !mail.empty(); });
        const std::vector<uint8_t> m = mail.front(); mail.pop_front(); Header h; assert(header(m.data(), uint32_t(m.size()), h));
        if (h.flags & FlagReply) { int32_t e = 0; paramS32(m.data(), uint32_t(m.size()), cc(",err"), e); replies[h.request] = e; guestWake.notify_all(); continue; }
        if (h.type == cc("Demt")) {
            int64_t frame = -1; Param p; paramS64(m.data(), uint32_t(m.size()), cc(",frm"), frame);
            if (forgotten.count(frame)) ++crashes;      // VTRemoteDecompressionServerEmitDecodedFrameXPC with a frame the service gave up
            assert(!pictures.count(frame)); pictures[frame] = param(m.data(), uint32_t(m.size()), cc(",uui"), p);
        }
        u.unlock();
        if (!(h.flags & FlagHostRequest) || !h.request) continue;
        uint8_t out[128]; Writer w(out, sizeof out); w.header(h.type, FlagGuestReply, h.uuid, h.request); w.s32(cc(",err"), 0); if (h.type == cc("Dbuf")) w.uuid(cc(",uui"), uuid);
        const uint32_t surface = 7; vt_host_message(host, out, w.size(), &surface, h.type == cc("Dbuf"));
    }
}
static double now() { return double(mach_absolute_time()) / 1e6; }      // milliseconds of the simulated time
static bool send(uint32_t type, const std::vector<uint8_t> &body, double limit, double *took = nullptr) {
    std::vector<uint8_t> m(HeaderBytes); uint8_t head[HeaderBytes]; uint64_t request; { std::lock_guard g(guestLock); request = nextRequest++; }
    Writer w(head, sizeof head); w.header(type, FlagRequest, uuid, request); memcpy(m.data(), head, HeaderBytes); m.insert(m.end(), body.begin(), body.end());
    const double t = now(); vt_host_message(host, m.data(), uint32_t(m.size()), nullptr, 0);
    std::unique_lock u(guestLock); const bool ok = guestWake.wait_for(u, std::chrono::nanoseconds(uint64_t(limit * 1e6 / Speed)), [&] { return replies.count(request) != 0; });
    if (took) *took = now() - t;
    return ok;
}
static void atom(std::vector<uint8_t> &v, uint32_t type, const std::vector<uint8_t> &b) { uint8_t h[8]; put32(h, uint32_t(b.size()) + 8); put32(h + 4, type); v.insert(v.end(), h, h + 8); v.insert(v.end(), b.begin(), b.end()); }
static void para(std::vector<uint8_t> &v, uint32_t key, uint32_t kind, const std::vector<uint8_t> &b) { std::vector<uint8_t> x(8); put32(x.data(), key); put32(x.data() + 4, kind); x.insert(x.end(), b.begin(), b.end()); atom(v, cc("para"), x); }
static std::vector<uint8_t> be(uint64_t v, unsigned n) { std::vector<uint8_t> b(n); for (unsigned i = 0; i < n; ++i) b[i] = uint8_t(v >> (8 * (n - 1 - i))); return b; }
static void open() {
    std::vector<uint8_t> m; para(m, cc(",cod"), cc("=s32"), be(cc("avc1"), 4)); assert(send(cc("+dec"), m, 1000));
    const std::vector<uint8_t> sps = {0x67, 66, 0, 30, 0xf4, 0x0a, 0x0c, 0x80}, pps = {0x68, 0xce, 0x38, 0x80};
    std::vector<uint8_t> avcc = {1, 66, 0, 30, 0xff, 0xe1, 0, 8}; avcc.insert(avcc.end(), sps.begin(), sps.end()); avcc.insert(avcc.end(), {1, 0, 4}); avcc.insert(avcc.end(), pps.begin(), pps.end());
    std::vector<uint8_t> d(86); put32(&d[4], cc("avc1")); d[33] = 128; d[35] = 96; atom(d, cc("avcC"), avcc); put32(&d[0], uint32_t(d.size()));
    m.clear(); para(m, cc(",fds"), cc("=dat"), d); assert(send(cc("dsta"), m, 1000));
}
static double slowest; static int given;
static bool decode(int64_t frame, char kind, bool wait = true) {      // kind: K an IDR picture, I another one of I slices, P
    std::vector<uint8_t> nal = be(6, 4), sbuf, m; nal.insert(nal.end(), {uint8_t(kind == 'K' ? 0x65 : 0x41), uint8_t(kind == 'P' ? 0x98 : 0x88), 0x55, 0x55, 0x55, 0x55});
    atom(sbuf, cc("sdat"), nal); std::vector<uint8_t> s; atom(s, cc("sbuf"), sbuf);
    para(m, cc(",frm"), cc("=s64"), be(uint64_t(frame), 8)); para(m, cc(",sbf"), cc("=dat"), s); para(m, cc(",dfl"), cc("=s32"), be(0, 4));
    double a = 0, b = 0; ++given;
    const bool one = send(cc("dfrm"), m, 10000, &a);
    if (!one) { std::lock_guard g(guestLock); if (!pictures.count(frame)) forgotten.insert(frame); }
    const bool two = !wait || send(cc("dfin"), {}, 1100, &b);
    if (a + b > slowest) slowest = a + b;
    if (verbose) fprintf(stderr, "frame %d %c: %s %.0f, %s %.0f\n", int(frame), kind, one ? "answered" : "NO REPLY", a, two ? "answered" : "NO REPLY", b);
    return one && two;
}
static int shown() { std::lock_guard g(guestLock); int n = 0; for (auto &p : pictures) n += p.second; return n; }
static unsigned openNow() { std::lock_guard g(deviceLock); return open_now; }

#define CHECK(x) do { if (!(x)) { printf("line %d: %s; %d given, %d pictures, %u device sessions, slowest %.0f ms, %d crashes\n", __LINE__, #x, given, shown(), opened, slowest, crashes); fflush(stdout); _Exit(1); } } while (0)
int main(int argc, char **argv) {
    const std::string what = argc > 1 ? argv[1] : ""; verbose = argc > 2; closeMs = 60;
    host = vt_host_client_open(nullptr, fromHost, nullptr, 1); std::thread(mailman).detach();
    open();
    if (what == "step") {      // FFmpeg: a dfin after every frame
        for (int i = 0; i < 60; ++i) CHECK(decode(i, i ? 'P' : 'K'));
        CHECK(shown() == 60); CHECK(opened == 1);
    } else if (what == "pause") {      // a pause with few and with many frames since the last IDR
        for (int i = 0; i < 10; ++i) CHECK(decode(i, i ? 'P' : 'K'));
        IOSleep(2600); CHECK(openNow() == 0);
        for (int i = 10; i < 30; ++i) CHECK(decode(i, 'P'));
        CHECK(opened == 2); IOSleep(4000); CHECK(openNow() == 1);
        for (int i = 30; i < 40; ++i) CHECK(decode(i, 'P'));
        CHECK(shown() == 40);
    } else if (what == "middle") {      // a new session that starts between two IDR pictures
        for (int i = 5; i < 40; ++i) CHECK(decode(i, i % 15 ? 'P' : 'K'));
        CHECK(shown() == 25); CHECK(slowest < 1000);
    } else if (what == "intra") {      // ... and at an I picture that is no IDR one
        for (int i = 0; i < 20; ++i) CHECK(decode(i, i ? 'P' : 'I'));
        CHECK(shown() == 20);
    } else if (what == "end") {      // a clip read to its end: the device session goes, but not at once
        for (int i = 0; i < 30; ++i) CHECK(decode(i, i ? 'P' : 'K', i == 29));
        IOSleep(500); CHECK(openNow() == 1); IOSleep(2200); CHECK(openNow() == 0); CHECK(shown() == 30);
    } else if (what == "closing") {      // a dfin while the device session is being closed
        closeMs = 600; for (int i = 0; i < 5; ++i) CHECK(decode(i, i ? 'P' : 'K'));
        while (!closing) IOSleep(1);
        double t; CHECK(send(cc("dfin"), {}, 1100, &t)); CHECK(decode(5, 'P')); CHECK(shown() == 6);
    } else if (what == "silent" || what == "deaf") {      // a frame without a picture, and no dfin after it; "deaf": nor the end of a drain
        deaf = what == "deaf"; silent = {20};
        for (int i = 0; i < 40; ++i) CHECK(decode(i, i % 30 ? 'P' : 'K', false));
        CHECK(shown() == (deaf ? 30 : 39)); CHECK(slowest < 6000);
    } else return 2;
    CHECK(!crashes); CHECK(send(cc("dinv"), {}, 3000)); CHECK(openNow() == 0);
    puts("ok"); fflush(stdout); _Exit(0);
}
