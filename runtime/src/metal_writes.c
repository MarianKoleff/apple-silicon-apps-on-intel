/*
 * LOCAL ADDITION: calls in which macOS itself writes into the program's memory. A page that may only be read makes them fail (EFAULT)
 * where an ordinary write would fault and be repaired. Buffers with a copy in the graphics card's memory have such pages
 * (metal_copies.m), so libhao_metal is told before and after. __interpose tuples apply process-wide, also to fread and Foundation.
 */
#include <aio.h>
#include <errno.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <stdatomic.h>
#include <stddef.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>

static _Atomic(int (*)(const void *, size_t)) begin;
static _Atomic(void (*)(int)) end;
void hao_identity_set_write_guard(int (*b)(const void *, size_t), void (*e)(int)) { atomic_store(&end, e); atomic_store(&begin, b); }

static inline int enter(const void *p, size_t n)
{
    int (*f)(const void *, size_t) = atomic_load_explicit(&begin, memory_order_acquire);
    return f && n >= 1 ? f(p, n) : 0;
}
static inline void leave(int k) { if (k) { const int e = errno; atomic_load(&end)(k); errno = e; } }
#define GUARDED(type, p, n, call) do { const int k_ = enter(p, n); const type r_ = (call); leave(k_); return r_; } while (0)

ssize_t read_nc(int, void *, size_t) __asm("___read_nocancel");
ssize_t pread_nc(int, void *, size_t, off_t) __asm("___pread_nocancel");
ssize_t recvfrom_nc(int, void *, size_t, int, struct sockaddr *, socklen_t *) __asm("___recvfrom_nocancel");

static ssize_t w_read(int f, void *p, size_t n) { GUARDED(ssize_t, p, n, read(f, p, n)); }
static ssize_t w_read_nc(int f, void *p, size_t n) { GUARDED(ssize_t, p, n, read_nc(f, p, n)); }
static ssize_t w_pread(int f, void *p, size_t n, off_t o) { GUARDED(ssize_t, p, n, pread(f, p, n, o)); }
static ssize_t w_pread_nc(int f, void *p, size_t n, off_t o) { GUARDED(ssize_t, p, n, pread_nc(f, p, n, o)); }
static ssize_t w_recvfrom(int f, void *p, size_t n, int g, struct sockaddr *a, socklen_t *l) { GUARDED(ssize_t, p, n, recvfrom(f, p, n, g, a, l)); }
static ssize_t w_recvfrom_nc(int f, void *p, size_t n, int g, struct sockaddr *a, socklen_t *l) { GUARDED(ssize_t, p, n, recvfrom_nc(f, p, n, g, a, l)); }

enum { PARTS = 64 };                                              /* of a list; more are taken one by one without an end: safe, only slower */
static int enter_all(const struct iovec *v, int n, int k[PARTS])
{
    if (!atomic_load_explicit(&begin, memory_order_acquire) || !v) return 0;
    for (int i = 0; i < n && i < 1024; i++) { const int x = enter(v[i].iov_base, v[i].iov_len); if (i < PARTS) k[i] = x; }
    return n < PARTS ? n : PARTS;
}
#define GUARDED_LIST(v, n, call) do { int k_[PARTS]; const int c_ = enter_all(v, n, k_); const ssize_t r_ = (call); for (int i_ = 0; i_ < c_; i_++) leave(k_[i_]); return r_; } while (0)
static ssize_t w_readv(int f, const struct iovec *v, int n) { GUARDED_LIST(v, n, readv(f, v, n)); }
static ssize_t w_preadv(int f, const struct iovec *v, int n, off_t o) { GUARDED_LIST(v, n, preadv(f, v, n, o)); }
static ssize_t w_recvmsg(int f, struct msghdr *m, int g) { GUARDED_LIST(m ? m->msg_iov : NULL, m ? m->msg_iovlen : 0, recvmsg(f, m, g)); }

/* it writes later, nobody says when it is done here: no copy for that buffer any more (begin without end) */
static int w_aio_read(struct aiocb *a) { if (a) (void)enter((const void *)a->aio_buf, a->aio_nbytes); return aio_read(a); }
static int w_lio_listio(int mode, struct aiocb *const list[], int n, struct sigevent *s)
{
    for (int i = 0; list && i < n; i++) if (list[i] && list[i]->aio_lio_opcode == LIO_READ) (void)enter((const void *)list[i]->aio_buf, list[i]->aio_nbytes);
    return lio_listio(mode, list, n, s);
}
static kern_return_t w_mach_vm_read_overwrite(vm_map_read_t t, mach_vm_address_t a, mach_vm_size_t n, mach_vm_address_t to, mach_vm_size_t *out)
{ GUARDED(kern_return_t, (const void *)to, n, mach_vm_read_overwrite(t, a, n, to, out)); }
static kern_return_t w_vm_read_overwrite(vm_map_read_t t, vm_address_t a, vm_size_t n, vm_address_t to, vm_size_t *out)
{ GUARDED(kern_return_t, (const void *)to, n, vm_read_overwrite(t, a, n, to, out)); }
static kern_return_t w_mach_vm_copy(vm_map_t t, mach_vm_address_t a, mach_vm_size_t n, mach_vm_address_t to)
{ GUARDED(kern_return_t, (const void *)to, n, mach_vm_copy(t, a, n, to)); }
static kern_return_t w_vm_copy(vm_map_t t, vm_address_t a, vm_size_t n, vm_address_t to)
{ GUARDED(kern_return_t, (const void *)to, n, vm_copy(t, a, n, to)); }

__attribute__((used, section("__DATA,__interpose")))
static const struct { const void *replacement, *original; } interposers[] = {
#define I(f) {(const void *)w_##f, (const void *)f}
    I(read), I(read_nc), I(pread), I(pread_nc), I(recvfrom), I(recvfrom_nc), I(readv), I(preadv), I(recvmsg), I(aio_read), I(lio_listio),
    I(mach_vm_read_overwrite), I(vm_read_overwrite), I(mach_vm_copy), I(vm_copy),
};
const void *hao_metal_writes_original(const void *fn)
{
    for (size_t k = 0; k < sizeof interposers / sizeof *interposers; k++)
        if (interposers[k].replacement == fn) return interposers[k].original;
    return NULL;
}
