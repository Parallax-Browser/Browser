#include <errno.h>
#include <stdio.h>
#include <reent.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <stdarg.h>
#include <stdint.h>
#include <ucontext.h>

extern long sys(long n, ...);
extern int main(int argc, char **argv);
extern char **environ;
enum { SYS_exit = 1, SYS_read = 3, SYS_write = 4, SYS_open = 5, SYS_close = 6, SYS_lseek = 19, SYS_brk = 45,
       SYS_gettimeofday = 78, SYS_mmap = 90, SYS_munmap = 91, SYS_mprotect = 125 };

void ppc_main(int argc, char **argv) {
    environ = argv + argc + 1;
    int r = main(argc, argv);
    fflush(0);
    sys(SYS_exit, r);
    for (;;) {}
}
void _exit(int status) { sys(SYS_exit, status); for (;;) {} }
static long result(struct _reent *r, long v) { if (v < 0) { r->_errno = (int)-v; return -1; } return v; }
void *_sbrk_r(struct _reent *r, ptrdiff_t n) {
    static char *brk_now;
    if (!brk_now) brk_now = (char *)sys(SYS_brk, 0);
    char *old = brk_now;
    if ((char *)sys(SYS_brk, old + n) != old + n) { r->_errno = ENOMEM; return (void *)-1; }
    brk_now = old + n; return old;
}
_ssize_t _write_r(struct _reent *r, int fd, const void *p, size_t n) { return result(r, sys(SYS_write, fd, p, n)); }
_ssize_t _read_r(struct _reent *r, int fd, void *p, size_t n) { return result(r, sys(SYS_read, fd, p, n)); }
int _open_r(struct _reent *r, const char *path, int flags, int mode) { return (int)result(r, sys(SYS_open, path, flags & 3, mode)); }
int _close_r(struct _reent *r, int fd) { return (int)result(r, sys(SYS_close, fd)); }
_off_t _lseek_r(struct _reent *r, int fd, _off_t off, int whence) { return (_off_t)result(r, sys(SYS_lseek, (long)fd, (long)off, (long)whence)); }
int _fstat_r(struct _reent *r, int fd, struct stat *st) { (void)r; memset(st, 0, sizeof *st); st->st_mode = fd < 3 ? S_IFCHR : S_IFREG; return 0; }
int _isatty_r(struct _reent *r, int fd) { (void)r; return fd < 3; }
int _kill_r(struct _reent *r, int pid, int sig) { (void)r; (void)pid; sys(SYS_exit, 128 + sig); return 0; }
int _getpid_r(struct _reent *r) { (void)r; return 1; }
int _gettimeofday_r(struct _reent *r, struct timeval *tv, void *tz) {
    long t[2] = { 0, 0 }; (void)tz;
    sys(SYS_gettimeofday, t, 0); tv->tv_sec = t[0]; tv->tv_usec = t[1]; (void)r; return 0;
}
int gettimeofday(struct timeval *tv, void *tz) { return _gettimeofday_r(_REENT, tv, tz); }
int clock_gettime(clockid_t id, struct timespec *ts) {
    struct timeval tv; (void)id; _gettimeofday_r(_REENT, &tv, 0); ts->tv_sec = tv.tv_sec; ts->tv_nsec = tv.tv_usec * 1000; return 0;
}
void *mmap(void *at, size_t n, int prot, int flags, int fd, off_t off) {
    (void)flags; long p = sys(SYS_mmap, at, n, (long)prot, (long)0x22, (long)fd, (long)off);
    return p < 0 && p > -4096 ? MAP_FAILED : (void *)p;
}
int munmap(void *p, size_t n) { return (int)sys(SYS_munmap, p, n); }
int mprotect(void *p, size_t n, int prot) { return (int)sys(SYS_mprotect, p, n, (long)prot); }

void __eabi(void) {}
void *plat_alloc(size_t n) { return calloc(1, n ? n : 1); }
size_t plat_mem_available(void) { return (size_t)-1; }
void plat_free(void *p, size_t n) { (void)n; free(p); }
double plat_wall_ms(void) { struct timeval tv; gettimeofday(&tv, 0); return (double)tv.tv_sec * 1000.0 + tv.tv_usec / 1000; }
double plat_tz_offset_ms(double utc_ms) { (void)utc_ms; return 0; }

extern void ppc_swap(ppc_regs *from, const ppc_regs *to);
extern void ppc_start(void);
int getcontext(ucontext_t *c) { memset(c, 0, sizeof *c); return 0; }
void makecontext(ucontext_t *c, void (*fn)(void), int argc, ...) {
    va_list ap; va_start(ap, argc); unsigned a = argc > 0 ? va_arg(ap, unsigned) : 0, b = argc > 1 ? va_arg(ap, unsigned) : 0; va_end(ap);
    uint32_t top = ((uint32_t)(uintptr_t)c->uc_stack.ss_sp + (uint32_t)c->uc_stack.ss_size - 64) & ~15u;
    *(uint32_t *)(uintptr_t)top = 0;
    c->r.r1 = top; c->r.lr = (uint32_t)(uintptr_t)ppc_start;
    __asm__ volatile("stw 2, 0(%0); stw 13, 0(%1)" : : "b"(&c->r.r2), "b"(&c->r.r13) : "memory");
    c->r.gpr[0] = (uint32_t)(uintptr_t)fn; c->r.gpr[1] = a; c->r.gpr[2] = b;
}
int swapcontext(ucontext_t *from, const ucontext_t *to) { ppc_swap(&from->r, &to->r); return 0; }
