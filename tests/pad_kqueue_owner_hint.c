// SPDX-License-Identifier: BSD-2-Clause-Patent
// Run by tests/test_pad_kqueue_owner_hint.py, which cuts the real workloop filter out of the patched kernel source into filter.inc.
// Threads, locks and the thread pool are stand-ins; ownership, references, wake-ups and answers are checked.
#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define OS_FALLTHROUGH __attribute__((fallthrough))
#define __improbable(x) (x)
#define __unused __attribute__((unused))
#define CAST_USER_ADDR_T(x) ((user_addr_t)(x))
typedef uint64_t user_addr_t; typedef uint32_t mach_port_name_t; typedef unsigned kq_index_t, thread_qos_t;
typedef struct thread { int refs, override, woken; uint32_t name; } *thread_t;
#define THREAD_NULL ((thread_t)0)
#define MACH_PORT_NULL 0
#define THREAD_QOS_UNSPECIFIED 0
#define TURNSTILE_NULL ((struct turnstile *)0)
#define PORT_INTRANS_THREAD_IN_CURRENT_TASK 1
#define TURNSTILE_IMMEDIATE_UPDATE 1
#define TURNSTILE_INTERLOCK_NOT_HELD 0
#define THREAD_AWAKENED 0
#define EVFILT_WORKLOOP_EFAULT_RETRY_COUNT 100
#define EV_EXTIDX_WL_ADDR 1
#define EV_EXTIDX_WL_MASK 2
#define EV_EXTIDX_WL_VALUE 3
#define EV_ADD 1
#define EV_DELETE 2
#define EV_ENABLE 4
#define EV_DISABLE 8
#define EV_CLEAR 0x20
#define EV_ERROR 0x4000
#define KQ_WORKLOOP 0x80
#define FILTER_ACTIVE 1
#define FILTER_REGISTER_WAIT 2
#define FILTER_UPDATE_REQ_QOS 4
#define FILTER_THREADREQ_NODEFEER 0x80
#include "notes.inc"
enum { FILT_WLATTACH, FILT_WLTOUCH, FILT_WLDROP };
enum { KQWL_UTQ_NONE, KQWL_UTQ_SET_QOS_INDEX, KQWL_UTQ_REDRIVE_EVENTS };
struct turnstile { int ts_waitq; };
typedef struct { unsigned tr_kq_qos_index; int state; thread_t tr_thread; } *workq_threadreq_t;
enum { IDLE, PENDING, BOUND };
struct kqueue { unsigned kq_state; };
struct kqworkloop { struct kqueue kq; __typeof__(*(workq_threadreq_t)0) kqwl_request; thread_t kqwl_owner; bool kqwl_owner_hinted;
    unsigned kqwl_wakeup_qos; struct turnstile *kqwl_turnstile; uint64_t kqwl_dynamicid; void *kqwl_p; };
struct kevent_qos_s { uint64_t ident; int16_t filter; uint16_t flags; int32_t qos; uint64_t udata; uint32_t fflags, xflags; int64_t data; uint64_t ext[4]; };
struct knote { struct kqworkloop *kq; uint64_t kn_id; uint16_t kn_flags; int32_t kn_qos; uint32_t kn_sfflags, kn_fflags; int64_t kn_sdata; thread_t kn_thread; uint64_t kn_ext[4]; };
#define knote_get_kq(kn) ((struct kqueue *)(kn)->kq)
static struct thread A = {1, 0, 0, 0x103}, B = {1, 0, 0, 0x203}, W = {1, 0, 0, 0x303}, *self = &W;
static uint64_t state;
static int redriven, locked, kqlocked, noPreempt;
static thread_t current_thread(void) { return self; }
static void filt_wllock(struct kqworkloop *k) { assert(!locked++); }
static void filt_wlunlock(struct kqworkloop *k) { assert(!--locked); }
#define kqlock(k) assert(!kqlocked++)
#define kqunlock(k) assert(!--kqlocked)
static int copyin_atomic64(user_addr_t a, uint64_t *v) { *v = *(uint64_t *)a; return 0; }
#define ipc_entry_name_mask(n) ((n) | 3)
static thread_t port_name_to_thread(mach_port_name_t n, int f)
{ thread_t all[] = {&A, &B, &W}; for (int i = 0; i < 3; ++i) if (all[i]->name == n) { ++all[i]->refs; return all[i]; } return 0; }
static thread_t kqr_thread(workq_threadreq_t r) { return r->state == BOUND ? r->tr_thread : 0; }
static bool kqr_thread_requested_pending(workq_threadreq_t r) { return r->state == PENDING; }
static bool kqr_thread_requested(workq_threadreq_t r) { return r->state != IDLE; }
static unsigned kqworkloop_override(struct kqworkloop *k) { return k->kqwl_request.tr_kq_qos_index > k->kqwl_wakeup_qos ? k->kqwl_request.tr_kq_qos_index : k->kqwl_wakeup_qos; }
static void thread_add_kevent_override(thread_t t, unsigned q) { assert(!t->override); t->override = q; }
static void thread_drop_kevent_override(thread_t t) { assert(t->override); t->override = 0; }
static void kqworkloop_update_threads_qos(struct kqworkloop *k, int op, unsigned q)
{   // as in the kernel: a thread is asked for when there is work and neither an owner nor a request
    const unsigned old = kqworkloop_override(k);
    if (op == KQWL_UTQ_SET_QOS_INDEX) k->kqwl_request.tr_kq_qos_index = q;
    if (k->kqwl_owner && old != kqworkloop_override(k)) k->kqwl_owner->override = kqworkloop_override(k);
    if (!kqr_thread_requested(&k->kqwl_request) && !k->kqwl_owner && k->kqwl_wakeup_qos) { k->kqwl_request.state = PENDING; ++redriven; }
}
static bool filt_wlturnstile_interlock_is_workq(struct kqworkloop *k) { return k->kqwl_request.state == PENDING; }
#define workq_kern_threadreq_lock(p)
#define workq_kern_threadreq_unlock(p)
#define workq_kern_threadreq_update_inheritor(...)
static thread_t inheritor;
static void filt_wlupdate_inheritor(struct kqworkloop *k, struct turnstile *t, int f) { inheritor = k->kqwl_owner ?: kqr_thread(&k->kqwl_request); }
#define turnstile_reference(t)
#define turnstile_deallocate(t)
#define turnstile_update_inheritor_complete(t, f)
#define knote_filt_wev64(k) 0
static void waitq_wakeup64_thread(void *q, int e, thread_t t, int r) { ++t->woken; }
static void disable_preemption(void) { ++noPreempt; }
static void thread_deallocate_safe(thread_t t) { assert(--t->refs > 0); }
static int filt_wlupdate_sync_ipc(struct kqworkloop *k, struct knote *n, struct kevent_qos_s *e, int op) { return 0; }
static unsigned _pthread_priority_thread_qos(int q) { return q; }
static void knote_set_error(struct knote *k, int e) { k->kn_flags |= EV_ERROR; k->kn_sdata = e; }
static int kevent_register_wait_prepare(struct knote *k, struct kevent_qos_s *e, int r) { k->kn_thread = self; return r | FILTER_REGISTER_WAIT; }
#include "filter.inc"

static struct turnstile ts;
static struct kqworkloop wl;
static struct kevent_qos_s ev(thread_t who, unsigned flags, unsigned fflags)
{
    struct kevent_qos_s e = {.ident = who ? who->name : wl.kqwl_dynamicid, .flags = flags, .fflags = fflags};
    e.ext[EV_EXTIDX_WL_VALUE] = state; e.ext[EV_EXTIDX_WL_MASK] = ~0ull; e.ext[EV_EXTIDX_WL_ADDR] = (uint64_t)&state;
    return e;
}
static void fresh(void)
{
    memset(&wl, 0, sizeof wl); wl.kq.kq_state = KQ_WORKLOOP; wl.kqwl_dynamicid = 0x9000; wl.kqwl_turnstile = &ts;
    A = (struct thread){1, 0, 0, 0x103}; B = (struct thread){1, 0, 0, 0x203}; W = (struct thread){1, 0, 0, 0x303};
    self = &W; redriven = 0; inheritor = 0; noPreempt = 0; state = A.name;
}
// Answers whether a knote stays, as kevent_register() decides it.
static bool attach(struct knote *k, struct kevent_qos_s e, int *error)
{
    *k = (struct knote){.kq = &wl, .kn_id = e.ident, .kn_flags = e.flags, .kn_qos = e.qos, .kn_sfflags = e.fflags};
    filt_wlattach(k, &e); assert(!locked && !kqlocked);
    *error = k->kn_flags & EV_ERROR ? (int)k->kn_sdata : 0;
    return !(k->kn_flags & EV_ERROR);
}
static int touch(struct knote *k, struct kevent_qos_s e, int *result)
{ *result = filt_wltouch(k, &e); assert(!locked && !kqlocked); return e.flags & EV_ERROR ? (int)e.data : 0; }
#define HINT (NOTE_WL_SYNC_WAKE | NOTE_WL_DISCOVER_OWNER | NOTE_WL_IGNORE_ESTALE | 0x200)      // 0x388, what libdispatch of 26C91 sends
#define ASK (EV_ADD | EV_DISABLE)
#define REFS(a) assert(A.refs == (a) && B.refs == 1 && W.refs == 1)
int main(void)
{
    struct knote k, n; int error, result;
    _Static_assert(HINT == 0x388, "the flags of 26C91");

    fresh(); wl.kqwl_wakeup_qos = 4;                                       // the holder becomes the owner and gets the priority; no knote, no error
    assert(!attach(&k, ev(&A, ASK, HINT), &error) && !error);
    assert(wl.kqwl_owner == &A && wl.kqwl_owner_hinted && A.override == 4 && inheritor == &A && !A.woken); REFS(2);
    assert(!attach(&k, ev(&A, ASK, HINT), &error) && !error); REFS(2);      // the same question again

    self = &A;                                                             // its own wait later on the same workloop must really wait
    { struct kevent_qos_s e = ev(&A, ASK, NOTE_WL_SYNC_WAIT); e.ext[1] = 0; assert(attach(&n, e, &error) && n.kn_thread == &A); }
    assert(!touch(&n, ev(&A, ASK, HINT), &result) && !result && !A.woken && !(n.kn_sfflags & NOTE_WL_SYNC_WAKE)); REFS(2);    // while it waits

    self = &W;                                                              // a thread request takes the hint away and gets its thread
    { struct kevent_qos_s e = ev(0, EV_ADD | EV_ENABLE, NOTE_WL_THREAD_REQUEST); e.qos = 5;
      assert(attach(&k, e, &error)); }
    assert(!wl.kqwl_owner && !wl.kqwl_owner_hinted && !A.override && redriven == 1); REFS(1);

    fresh(); wl.kqwl_wakeup_qos = 4;                                        // a real discovery makes the hint a normal owner; the request leaves that
    assert(!attach(&k, ev(&A, ASK, HINT), &error) && wl.kqwl_owner_hinted);
    self = &A; { struct kevent_qos_s e = ev(&A, ASK, NOTE_WL_SYNC_WAIT); e.ext[1] = 0; assert(attach(&n, e, &error)); }
    self = &B; assert(!touch(&n, ev(&A, ASK, NOTE_WL_SYNC_WAKE | NOTE_WL_DISCOVER_OWNER), &result) && A.woken == 1 && noPreempt == 1);
    assert(wl.kqwl_owner == &A && !wl.kqwl_owner_hinted); REFS(2);
    { struct kevent_qos_s e = ev(0, EV_ADD | EV_ENABLE, NOTE_WL_THREAD_REQUEST); e.qos = 5; assert(attach(&k, e, &error)); }
    assert(wl.kqwl_owner == &A && !redriven); REFS(2);

    fresh(); wl.kqwl_owner = &B; ++B.refs;                                  // an owner stays
    assert(!attach(&k, ev(&A, ASK, HINT), &error) && !error && wl.kqwl_owner == &B && !wl.kqwl_owner_hinted && A.refs == 1 && B.refs == 2);
    fresh(); wl.kqwl_request.state = BOUND; wl.kqwl_request.tr_thread = &B; // so does a thread that works on it
    assert(!attach(&k, ev(&A, ASK, HINT), &error) && !error && !wl.kqwl_owner); REFS(1);
    fresh(); state = 0;                                                    // nobody holds the queue
    assert(!attach(&k, ev(&A, ASK, HINT), &error) && !error && !wl.kqwl_owner); REFS(1);
    fresh(); { struct kevent_qos_s e = ev(&A, ASK, HINT); state = B.name; assert(!attach(&k, e, &error) && !error && !wl.kqwl_owner); } REFS(1);
    fresh(); state = 0x7703; assert(!attach(&k, ev(&A, ASK, HINT), &error) && error == EOWNERDEAD && !wl.kqwl_owner);

    fresh(); assert(!attach(&k, ev(&A, ASK, HINT & ~NOTE_WL_DISCOVER_OWNER), &error) && error == EINVAL);     // what Apple's kernel refuses
    { struct kevent_qos_s e = ev(&A, ASK, HINT); e.qos = 4; assert(!attach(&k, e, &error) && error == EINVAL); }
    assert(touch(&n, ev(&A, EV_DELETE, HINT), &result) == EINVAL);

    fresh(); assert(attach(&n, ev(&A, ASK, NOTE_WL_SYNC_WAKE | NOTE_WL_DISCOVER_OWNER), &error));       // without the bit all is as before
    assert(wl.kqwl_owner == &A && !wl.kqwl_owner_hinted); REFS(2);
    puts("kqueue owner hint: ok");
    return 0;
}
