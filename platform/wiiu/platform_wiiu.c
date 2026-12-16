#define _GNU_SOURCE
#include "../platform.h"
#include "wiiu.h"
#include <coreinit/thread.h>
#include <coreinit/mutex.h>
#include <coreinit/condition.h>
#include <coreinit/time.h>
#include <coreinit/memheap.h>
#include <coreinit/memexpheap.h>
#include <coreinit/cache.h>
#include <coreinit/core.h>
#include <coreinit/debug.h>
#include <mbedtls/sha256.h>
#include <mbedtls/platform_time.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <errno.h>
#include <poll.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <ucontext.h>
#include <sys/random.h>

size_t plat_mem_available(void) {
    MEMHeapHandle h = MEMGetBaseHeapHandle(MEM_BASE_HEAP_MEM2);
    uintptr_t end = h ? (uintptr_t)((MEMHeapHeader *)h)->dataEnd : 0, brk = (uintptr_t)sbrk(0);
    size_t unused = end > brk ? (size_t)(end - brk) : 0;
    struct mallinfo m = mallinfo();
    return unused + (size_t)m.fordblks;
}
void *plat_alloc(size_t n) { void *p = memalign(32, n ? n : 1); if (p) memset(p, 0, n); return p; }
void plat_free(void *p, size_t n) { (void)n; free(p); }
uint64_t plat_now_ms(void) { return (uint64_t)OSTicksToMilliseconds(OSGetSystemTime()); }
double plat_wall_ms(void) {
    static double base;
    double ticks = (double)plat_now_ms();
    if (base == 0) base = (double)time(0) * 1000.0 - ticks;
    return base + ticks;
}
double plat_tz_offset_ms(double utc_ms) { (void)utc_ms; return 0; }
void plat_sleep_ms(unsigned ms) { OSSleepTicks(OSMillisecondsToTicks(ms)); }
void plat_log(const char *m) { OSReport("%s\n", m); }

#define SLOTS PLAT_TL_SLOTS
static OSThread *g_slot_thread[SLOTS];
int plat_tl_slot(void) {
    OSThread *me = OSGetCurrentThread();
    for (int i = 0; i < SLOTS; i++) if (__atomic_load_n(&g_slot_thread[i], __ATOMIC_ACQUIRE) == me) return i;
    for (int i = 1; i < SLOTS; i++) { OSThread *z = 0; if (__atomic_compare_exchange_n(&g_slot_thread[i], &z, me, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return i; }
    return SLOTS - 1;
}

static OSMutex g_lock[PLAT_LOCK_N], g_qmu, g_fmu, g_rndmu;
static OSCondition g_qcv, g_fcv;
typedef struct ajob { void (*fn)(void *); void *arg; struct ajob *next; } ajob;
static ajob *g_head, *g_tail;
#define ASYNC_THREADS 3
#define WORKER_STACK (256u << 10)
static OSThread g_worker[ASYNC_THREADS]; static void *g_wstack[ASYNC_THREADS]; static int g_nworkers;
static int worker(int argc, void *argv) {
    (void)argc; (void)argv;
    for (;;) {
        OSLockMutex(&g_qmu); while (!g_head) OSWaitCond(&g_qcv, &g_qmu);
        ajob *j = g_head; g_head = j->next; if (!g_head) g_tail = 0; OSUnlockMutex(&g_qmu);
        j->fn(j->arg); free(j);
    }
    return 0;
}
void plat_wiiu_init(void) {
    OSThread *self = OSGetCurrentThread(); g_slot_thread[0] = self;
    for (int i = 0; i < PLAT_LOCK_N; i++) OSInitMutex(&g_lock[i]);
    OSInitMutex(&g_qmu); OSInitMutex(&g_fmu); OSInitMutex(&g_rndmu); OSInitCond(&g_qcv); OSInitCond(&g_fcv);
    for (int i = 0; i < ASYNC_THREADS; i++) {
        void *stack = memalign(32, WORKER_STACK); if (!stack) break;
        if (!OSCreateThread(&g_worker[i], worker, 0, 0, (uint8_t *)stack + WORKER_STACK, WORKER_STACK, 16, (OSThreadAttributes)(OS_THREAD_ATTRIB_AFFINITY_ANY | OS_THREAD_ATTRIB_DETACHED))) { free(stack); break; }
        g_wstack[i] = stack; OSResumeThread(&g_worker[i]); g_nworkers++;
    }
}
void plat_parallel(int n, void (*fn)(void *), void *arg) { (void)n; fn(arg); }
void plat_lock(int which) { OSLockMutex(&g_lock[which]); }
void plat_unlock(int which) { OSUnlockMutex(&g_lock[which]); }
void plat_async(void (*fn)(void *), void *arg) {
    ajob *j = g_nworkers ? malloc(sizeof *j) : 0; if (!j) { fn(arg); return; }
    j->fn = fn; j->arg = arg; j->next = 0;
    OSLockMutex(&g_qmu); if (g_tail) g_tail->next = j; else g_head = j; g_tail = j; OSSignalCond(&g_qcv); OSUnlockMutex(&g_qmu);
}
void plat_flag_set(int *flag) { OSLockMutex(&g_fmu); __atomic_store_n(flag, 1, __ATOMIC_RELEASE); OSSignalCond(&g_fcv); OSUnlockMutex(&g_fmu); }
int  plat_flag_get(const int *flag) { return __atomic_load_n(flag, __ATOMIC_ACQUIRE); }
void plat_flag_wait(const int *flag) { OSLockMutex(&g_fmu); while (!plat_flag_get(flag)) OSWaitCond(&g_fcv, &g_fmu); OSUnlockMutex(&g_fmu); }

struct plat_socket { int fd; };

plat_socket *plat_socket_open(const char *host, uint16_t port) {
    char service[16]; snprintf(service, sizeof service, "%u", (unsigned)port);
    struct addrinfo hints, *res = 0, *p = 0; memset(&hints, 0, sizeof hints); hints.ai_family = AF_INET; hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, service, &hints, &res) != 0) return 0;
    int fd = -1;
    for (p = res; p; p = p->ai_next) {
        fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol); if (fd < 0) continue;
        if (connect(fd, p->ai_addr, p->ai_addrlen) == 0) break;
        close(fd); fd = -1;
    }
    freeaddrinfo(res); if (fd < 0) return 0;
    plat_socket *s = calloc(1, sizeof *s); if (!s) { close(fd); return 0; } s->fd = fd; return s;
}
int64_t plat_socket_read(plat_socket *s, void *buf, uint32_t len) {
    if (!s || !buf) return -1;
    int zeros = 0;
    for (int tries = 0; tries < 6000; tries++) {
        ssize_t n = recv(s->fd, buf, len > 16384 ? 16384 : len, 0);
        if (n == 0 && zeros++ < 20) { plat_sleep_ms(10); continue; }
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) { plat_sleep_ms(5); continue; }
        return n < 0 ? -1 : (int64_t)n;
    }
    return -1;
}
int64_t plat_socket_write(plat_socket *s, const void *buf, uint32_t len) {
    if (!s || !buf) return -1;
    for (int tries = 0; tries < 6000; tries++) {
        ssize_t n = send(s->fd, buf, len > 4096 ? 4096 : len, 0);
        if (n >= 0) return n == 0 ? -1 : (int64_t)n;
        if (errno != EAGAIN && errno != EINTR) return -1;
        plat_sleep_ms(5);
    }
    return -1;
}
void plat_socket_close(plat_socket *s) { if (!s) return; close(s->fd); free(s); }

static unsigned char g_pool[32];
void plat_wiiu_stir(const void *data, size_t n) {
    uint64_t t = (uint64_t)OSGetSystemTime(); mbedtls_sha256_context c; mbedtls_sha256_init(&c); OSLockMutex(&g_rndmu);
    mbedtls_sha256_starts(&c, 0); mbedtls_sha256_update(&c, g_pool, sizeof g_pool); mbedtls_sha256_update(&c, (const unsigned char *)&t, sizeof t); if (n) mbedtls_sha256_update(&c, data, n);
    mbedtls_sha256_finish(&c, g_pool); OSUnlockMutex(&g_rndmu); mbedtls_sha256_free(&c);
}
void plat_wiiu_random(void *out, size_t n) {
    static uint32_t counter; unsigned char *o = out;
    while (n) {
        unsigned char in[40], block[32]; size_t k = n < 32 ? n : 32; time_t now = time(0);
        plat_wiiu_stir(&now, sizeof now);
        OSLockMutex(&g_rndmu); memcpy(in, g_pool, 32); uint32_t c = ++counter; OSUnlockMutex(&g_rndmu);
        memcpy(in + 32, &c, 4); memcpy(in + 36, "out!", 4); mbedtls_sha256(in, sizeof in, block, 0);
        memcpy(o, block, k); o += k; n -= k;
    }
}
int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen) { (void)data; plat_wiiu_random(output, len); *olen = len; return 0; }
mbedtls_ms_time_t mbedtls_ms_time(void) { return (mbedtls_ms_time_t)plat_now_ms(); }
long getrandom(void *buf, size_t n, unsigned flags) { (void)flags; plat_wiiu_random(buf, n); return (long)n; }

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
