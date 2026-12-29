// SPDX-License-Identifier: BSD-2-Clause-Patent
// Run by tests/test_pad_clofork_persona.py, which cuts the real functions and cases out of the patched kernel into the .inc files.
#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <sys/types.h>
#include "names.inc"
enum { FP_CLOEXEC = 1, FP_CLOFORK = 2 };
typedef enum { DTYPE_VNODE = 1, DTYPE_KQUEUE = 5, DTYPE_NETPOLICY = 9, DTYPE_CHANNEL = 10, DTYPE_NEXUS = 11 } file_type_t;
struct fileglob { file_type_t type; };
struct fileproc { unsigned fp_flags, fp_guard_attrs; struct fileglob *fp_glob; };
#define FILEGLOB_DTYPE(fg) ((fg)->type)
#define GUARD_DUP 2
#define kGUARD_EXC_DUP 2
#define kGUARD_EXC_NOCLOEXEC 4
#define CAST_DOWN_EXPLICIT(type, value) ((type)(value))
#define AUDIT_ARG(...)
typedef struct proc { int pid, version; bool root, exists; struct persona *persona; } *proc_t;
typedef void *kauth_cred_t;
typedef uint64_t user_addr_t;
static int dupFlags, exceptions;
static bool fp_isguarded(struct fileproc *fp, unsigned attrs) { return fp->fp_guard_attrs & attrs; }
static int fp_guard_exception(proc_t p, int fd, struct fileproc *fp, unsigned what) { ++exceptions; return EPERM; }
static int proc_limitgetcur_nofile(proc_t p) { return 256; }
static int fdalloc(proc_t p, int want, int *result) { *result = want; return 0; }
static kauth_cred_t current_cached_proc_cred(proc_t p) { return 0; }
static int finishdup(proc_t p, kauth_cred_t c, int from, int to, int flags, int32_t *retval) { dupFlags = flags; *retval = to; return 0; }
#include "clofork.inc"
struct fcntl_args { int fd, cmd; int64_t arg; };
static int control(struct fileproc *fp, int cmd, int64_t arg, int32_t *retval)
{
    struct fcntl_args args = {3, cmd, arg}, *uap = &args;
    proc_t p = 0; kauth_cred_t p_cred; int fd = 3, error = ENOSYS, newmin, i;
    *retval = 0;
    switch (cmd) {
#include "cases.inc"
    default: error = EINVAL; break;
    }
out:
    return error;
}
static void descriptors(void)
{
    struct fileglob file = {DTYPE_VNODE};
    struct fileproc fp = {0, 0, &file};
    int32_t v;
    assert(!control(&fp, 115, 40, &v) && v == 40 && dupFlags == FP_CLOFORK);
    assert(!control(&fp, 67, 41, &v) && v == 41 && dupFlags == FP_CLOEXEC);
    assert(!control(&fp, 0, 42, &v) && v == 42 && dupFlags == 0);
    assert(control(&fp, 115, 300, &v) == EINVAL);
    for (unsigned was = 0; was < 4; ++was) for (unsigned want = 0; want < 4; ++want) {
        fp.fp_flags = was;
        assert(!control(&fp, F_GETFD, 0, &v) && v == (int)was);
        assert(!control(&fp, F_SETFD, want, &v) && fp.fp_flags == want);
    }
    // Guarded: both flags stay, and taking close-on-exec away is still an offence.
    fp.fp_guard_attrs = 1; fp.fp_flags = 3;
    assert(!control(&fp, F_SETFD, 1, &v) && fp.fp_flags == 3 && !exceptions);
    assert(control(&fp, F_SETFD, 0, &v) == EPERM && fp.fp_flags == 3 && exceptions == 1);
    fp.fp_guard_attrs = GUARD_DUP;
    assert(control(&fp, 115, 40, &v) == EPERM);
    // A child must not get the kernel's own kinds.
    const file_type_t own[] = {DTYPE_KQUEUE, DTYPE_NETPOLICY, DTYPE_CHANNEL, DTYPE_NEXUS};
    for (unsigned k = 0; k < 4; ++k) {
        file.type = own[k]; fp.fp_guard_attrs = 0; fp.fp_flags = 3;
        assert(!control(&fp, F_SETFD, 1, &v) && fp.fp_flags == 3);
        assert(!control(&fp, F_SETFD, 0, &v) && fp.fp_flags == FP_CLOFORK);
    }
}

typedef struct { unsigned val[8]; } audit_token_t;
struct persona { int id, refs; };
struct kpersona_info { int id; };
#define PROC_NULL ((proc_t)0)
static struct persona personas[2] = {{501, 0}, {502, 0}};
static struct proc self = {100, 7, false, true, &personas[0]}, other = {200, 9, false, true, &personas[1]};
static int procRefs; static bool entitled; static const char *asked;
static int copyin(user_addr_t from, void *to, size_t n) { if (!from) return EFAULT; memcpy(to, (void *)from, n); return 0; }
static proc_t current_proc(void) { return &self; }
static int proc_getpid(proc_t p) { return p->pid; }
static int proc_pidversion(proc_t p) { return p->version; }
static kauth_cred_t kauth_cred_get(void) { return 0; }
static int kauth_cred_issuser(kauth_cred_t c) { return self.root; }
static bool IOCurrentTaskHasEntitlement(const char *name) { asked = name; return entitled; }
static proc_t proc_find_audit_token(const audit_token_t t)
{
    proc_t all[] = {&self, &other};
    for (int i = 0; i < 2; ++i)
        if (all[i]->exists && all[i]->pid == (int)t.val[5] && all[i]->version == (int)t.val[7]) { ++procRefs; return all[i]; }
    return PROC_NULL;
}
static void proc_rele(proc_t p) { --procRefs; }
static struct persona *proc_persona_get(proc_t p) { assert(procRefs == 1); if (p->persona) ++p->persona->refs; return p->persona; }
static void persona_put(struct persona *p) { --p->refs; }
static void kpersona_populate(struct kpersona_info *k, struct persona *p) { k->id = p->id; }
static int kpersona_copyout(struct kpersona_info *k, user_addr_t to) { if (!to) return EFAULT; memcpy((void *)to, k, sizeof(*k)); return 0; }
#include "persona.inc"
static int ask(int pid, int version, int *id)
{
    audit_token_t t = {{0}}; struct kpersona_info info = {0};
    t.val[5] = pid; t.val[7] = version; asked = 0;
    const int error = kpersona_pidinfo_audit_token_syscall((user_addr_t)&t, (user_addr_t)&info);
    assert(!procRefs && !personas[0].refs && !personas[1].refs);
    *id = info.id;
    return error;
}
int main(void)
{
    int id;
    descriptors();
    assert(PERSONA_OP_PIDINFO_AUDIT_TOKEN == 10);
    assert(!ask(100, 7, &id) && id == 501 && !asked);
    assert(ask(200, 9, &id) == EPERM && !strcmp(asked, "com.apple.private.persona-proc-info"));
    assert(ask(100, 6, &id) == EPERM);          // the same pid, but an earlier program
    assert(ask(300, 1, &id) == EPERM);          // does not tell whether it exists
    entitled = true;
    assert(!ask(200, 9, &id) && id == 502);
    assert(ask(200, 8, &id) == ESRCH && ask(100, 6, &id) == ESRCH && ask(300, 1, &id) == ESRCH);
    entitled = false; self.root = true;
    assert(!ask(200, 9, &id) && id == 502 && !asked);
    other.persona = 0;
    assert(ask(200, 9, &id) == ESRCH);
    assert(kpersona_pidinfo_audit_token_syscall(0, 0) == EFAULT);
    return 0;
}
