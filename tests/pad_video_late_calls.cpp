// The connection of a program to the video codecs (kernel/VtParavirt.cpp, the real file) when the program that opened it ends while another
// one still uses it: the kernel then calls clientDied() without waiting for the calls inside.
#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>

typedef int IOReturn;
typedef uint32_t UInt32, mach_port_t, IOOptionBits;
typedef uintptr_t io_user_reference_t;
typedef void *task_t;
typedef const char *kmod_name_t;
struct kmod_info_t { kmod_name_t name; };
enum { kIOReturnSuccess = 0, kIOReturnNoMemory = 1, kIOReturnBadArgument, kIOReturnUnsupported, kIOReturnNotReady, kIOReturnNotAttached };
enum { kIODirectionInOut = 3, kIOMemoryKernelUserShared = 0, kIOMemoryPhysicallyContiguous = 0, kIOMapAnywhere = 1, kIOMemoryMapperNone = 0,
       kIOServiceSynchronous = 2, kMillisecondScale = 1000000, THREAD_UNINT = 0 };
static const uint64_t page_size = 16384;
static task_t kernel_task;
kmod_info_t g_kernel_kmod_info;
#define bzero(p, n) memset(p, 0, n)
#define OSDeclareDefaultStructors(c)
#define OSDefineMetaClassAndStructors(c, s)
#define OSTypeAlloc(c) new c
#define OSSafeReleaseNULL(p) do { if (p) { (p)->release(); (p) = nullptr; } } while (0)
#define IOLog(...)
struct OSObject {
    void *operator new(size_t n) { return calloc(1, n); }      // as the kernel does: zeroed
    void operator delete(void *p) { ::free(p); }
    virtual ~OSObject() {} void retain() {} virtual void release() { delete this; } };
struct OSDictionary;
struct IOExternalMethodDispatch;
struct IOExternalMethodArguments {
    const uint64_t *scalarInput; uint32_t scalarInputCount; uint32_t structureInputSize; uint64_t *scalarOutput; uint32_t scalarOutputCount;
};
struct IOService : OSObject {
    static IOService *getResourceService() { return nullptr; }
    virtual bool start(IOService *) { return true; }
    bool init() { return true; }
    bool attach(IOService *) { return true; }
    void detach(IOService *) {}
    void setProperty(const char *, const char *) {}
    void registerService(int) {}
};
static std::atomic<int> maps;
struct IOMemoryMap : OSObject { uint64_t getAddress() { return 0x1000; } };
struct IOMemoryDescriptor : OSObject { IOMemoryMap *createMappingInTask(task_t, uint64_t, int) { ++maps; return new IOMemoryMap; } };
struct IOBufferMemoryDescriptor : IOMemoryDescriptor {
    uint8_t *bytes;
    static IOBufferMemoryDescriptor *inTaskWithOptions(task_t, IOOptionBits, uint64_t n, uint64_t) {
        auto *b = new IOBufferMemoryDescriptor; b->bytes = static_cast<uint8_t *>(calloc(1, n)); return b;
    }
    static IOBufferMemoryDescriptor *inTaskWithPhysicalMask(task_t t, IOOptionBits o, uint64_t n, uint64_t) { return inTaskWithOptions(t, o, n, 0); }
    void *getBytesNoCopy() { return bytes; }
    uint64_t getPhysicalSegment(uint64_t, void *, int) { return 0; }
    ~IOBufferMemoryDescriptor() override { free(bytes); }
};
static std::atomic<bool> queueFull;
struct IOSharedDataQueue : OSObject {
    static IOSharedDataQueue *withCapacity(uint32_t) { return new IOSharedDataQueue; }
    IOMemoryDescriptor *getMemoryDescriptor() { return new IOMemoryDescriptor; }
    bool enqueue(void *, uint32_t) { return !queueFull; }
    void setNotificationPort(mach_port_t) {}
};
struct IOUserClient : IOService {
    bool inactive = false;
    virtual bool initWithTask(task_t, void *, UInt32, OSDictionary *) { return true; }
    virtual IOReturn clientClose() { return 0; }
    virtual void free() { delete this; }
    virtual IOReturn externalMethod(uint32_t, IOExternalMethodArguments *, IOExternalMethodDispatch *, OSObject *, void *) { return 0; }
    virtual IOReturn registerNotificationPort(mach_port_t, UInt32, io_user_reference_t) { return 0; }
    bool isInactive() { return inactive; }
    void terminate() { inactive = true; }
};
struct IOLock { std::mutex m; std::condition_variable_any c; };
static IOLock *IOLockAlloc() { return new IOLock; }
static void IOLockFree(IOLock *l) { delete l; }
static void IOLockLock(IOLock *l) { l->m.lock(); }
static void IOLockUnlock(IOLock *l) { l->m.unlock(); }
static void IOLockWakeup(IOLock *l, void *, bool) { l->c.notify_all(); }
static void clock_interval_to_deadline(uint32_t n, uint32_t scale, uint64_t *d) { *d = uint64_t(n) * scale; }
static int IOLockSleepDeadline(IOLock *l, void *, uint64_t d, int) { l->c.wait_for(l->m, std::chrono::nanoseconds(d)); return 0; }
struct sysctl_req { const void *newptr; };
struct sysctl_oid_list {} sysctl__kern_children;
struct sysctl_oid {
    sysctl_oid_list *oid_parent; int oid_number, oid_kind; const char *oid_name, *oid_fmt, *oid_descr; int oid_version;
    int (*oid_handler)(sysctl_oid *, void *, int, sysctl_req *);
};
enum { OID_AUTO, CTLTYPE_INT = 0, CTLFLAG_RW = 0, CTLFLAG_LOCKED = 0, CTLFLAG_OID2 = 0, SYSCTL_OID_VERSION = 0 };
static int sysctl_handle_int(sysctl_oid *, int *, int, sysctl_req *) { return 0; }
static void sysctl_register_oid(sysctl_oid *) {}
static bool PE_parse_boot_argn(const char *, void *, int) { return false; }
extern "C" int proc_selfpid(void) { return 1; }
#define EIO 5
#define EINVAL 22

#define VT_NATIVE_KEXT 1
#include "VtParavirt.cpp"

// The host's side: its sessions are gone once it is closed.
struct Host { uint32_t frames; bool (*send)(void *, const uint8_t *, uint32_t); void *transport; };
static std::atomic<bool> inside;
static std::atomic<int> handled;
extern "C" {
void *vt_host_client_open(void *transport, bool (*send)(void *, const uint8_t *, uint32_t), task_t, int) { return new Host{0, send, transport}; }
bool vt_host_available(void) { return true; }
void vt_host_client_close(void *host) { delete static_cast<Host *>(host); }
int vt_host_message(void *host, const uint8_t *m, uint32_t n, const uint32_t *, unsigned) {
    auto *h = static_cast<Host *>(host);
    inside = true;
    for (int i = 0; i < 50; ++i) { h->frames++; std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
    h->send(h->transport, m, n);        // the answer
    h->frames++;
    ++handled;
    return 0;
}
}

using Client = AppleVideoToolboxParavirtualizationUserClient;
static Client *open() {
    auto *c = new Client;
    IOService provider;
    assert(c->initWithTask(nullptr, nullptr, 0, nullptr) && c->start(&provider));
    uint64_t in = 0x4000, out[3];
    IOExternalMethodArguments a{&in, 1, 0, out, 3};
    assert(c->externalMethod(0, &a, nullptr, nullptr, nullptr) == kIOReturnSuccess);
    return c;
}
static IOReturn message(Client *c) {
    uint64_t in = 64, out = 0;
    IOExternalMethodArguments a{&in, 1, 0, &out, 1};
    return c->externalMethod(3, &a, nullptr, nullptr, nullptr);
}

int main() {
    // One program alone: as before.
    Client *c = open();
    assert(message(c) == kIOReturnSuccess && handled == 1 && vt_paravirt_sent == 1);
    assert(c->registerNotificationPort(1, 0, 0) == kIOReturnSuccess);
    c->clientClose();
    assert(vt_paravirt_late == 0);
    c->free();

    // The end of the program that opened the connection, with a call of the other program inside, and no room for its answer.
    c = open();
    inside = false;
    queueFull = true;
    IOReturn result = -1;
    std::thread other([&] { result = message(c); });
    while (!inside) std::this_thread::yield();
    const auto start = std::chrono::steady_clock::now();
    c->clientClose();
    const int ended = handled;
    const auto took = std::chrono::steady_clock::now() - start;
    other.join();                       // without the patch the call uses the sessions after they are gone
    assert(ended == 2);                 // the call has ended before the sessions went
    assert(took < std::chrono::milliseconds(400));      // and did not wait for room
    assert(result == kIOReturnSuccess);

    // Later calls find nothing and map nothing into the program that is gone.
    const int before = maps;
    uint64_t in = 1 << 20, out[3];
    IOExternalMethodArguments a{&in, 1, 0, out, 3};
    assert(c->externalMethod(0, &a, nullptr, nullptr, nullptr) == kIOReturnNotAttached);
    assert(message(c) == kIOReturnNotAttached);
    assert(c->registerNotificationPort(1, 0, 0) == kIOReturnNotAttached);
    assert(c->externalMethod(4, &a, nullptr, nullptr, nullptr) == kIOReturnSuccess);
    assert(maps == before && handled == 2 && vt_paravirt_late == 3);
    c->clientClose();                   // a second close does no harm
    c->free();
    puts("ok");
}
