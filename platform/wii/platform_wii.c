#include "../platform.h"
#include "wii.h"
#include <gccore.h>
#include <network.h>
#include <ogc/cond.h>
#include <ogc/mutex.h>
#include <errno.h>
#include <poll.h>
#include <ogc/lwp_watchdog.h>
#include <mbedtls/sha256.h>
#include <mbedtls/platform_time.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <ucontext.h>
#include <sys/random.h>

size_t plat_mem_available(void) { struct mallinfo m = mallinfo(); return (size_t)SYS_GetArena1Size() + (size_t)SYS_GetArena2Size() + (size_t)m.fordblks; }
void *plat_alloc(size_t n) { void *p = memalign(32, n ? n : 1); if (p) memset(p, 0, n); return p; }
void plat_free(void *p, size_t n) { (void)n; free(p); }
uint64_t plat_now_ms(void) { return ticks_to_millisecs(gettime()); }
double plat_wall_ms(void) {
    static double base;
    double ticks = (double)ticks_to_millisecs(gettime());
    if (base == 0) base = (double)time(0) * 1000.0 - ticks;
    return base + ticks;
}
double plat_tz_offset_ms(double utc_ms) { (void)utc_ms; return 0; }
void plat_sleep_ms(unsigned ms) { usleep(ms * 1000u); }
void plat_log(const char *m) { SYS_Report("%s\n", m); }

typedef struct job { void (*fn)(void *); void *arg; struct job *next; } job;
static mutex_t g_lock[PLAT_LOCK_N], g_qmu, g_fmu, g_netmu, g_rndmu; static cond_t g_qcv, g_fcv; static job *g_head, *g_tail; static lwp_t g_worker; static int g_threads;
#define WORKER_STACK (256u << 10)
static void *worker(void *unused) {
    (void)unused;
    for (;;) {
        LWP_MutexLock(g_qmu); while (!g_head) LWP_CondWait(g_qcv, g_qmu);
        job *j = g_head; g_head = j->next; if (!g_head) g_tail = 0; LWP_MutexUnlock(g_qmu);
        j->fn(j->arg); free(j);
    }
    return 0;
}
void plat_wii_init(void) {
    for (int i = 0; i < PLAT_LOCK_N; i++) LWP_MutexInit(&g_lock[i], false);
    LWP_MutexInit(&g_qmu, false); LWP_MutexInit(&g_fmu, false); LWP_MutexInit(&g_netmu, false); LWP_MutexInit(&g_rndmu, false);
    LWP_CondInit(&g_qcv); LWP_CondInit(&g_fcv);
    void *stack = memalign(32, WORKER_STACK); g_threads = stack && LWP_CreateThread(&g_worker, worker, 0, stack, WORKER_STACK, 50) >= 0;
}
int plat_tl_slot(void) { return g_threads && LWP_GetSelf() == g_worker; }
void plat_parallel(int n, void (*fn)(void *), void *arg) { (void)n; fn(arg); }
void plat_lock(int which) { LWP_MutexLock(g_lock[which]); }
void plat_unlock(int which) { LWP_MutexUnlock(g_lock[which]); }
void plat_async(void (*fn)(void *), void *arg) {
    job *j = g_threads ? malloc(sizeof *j) : 0; if (!j) { fn(arg); return; }
    j->fn = fn; j->arg = arg; j->next = 0;
    LWP_MutexLock(g_qmu); if (g_tail) g_tail->next = j; else g_head = j; g_tail = j; LWP_CondSignal(g_qcv); LWP_MutexUnlock(g_qmu);
}
void plat_flag_set(int *flag) { LWP_MutexLock(g_fmu); __atomic_store_n(flag, 1, __ATOMIC_RELEASE); LWP_CondBroadcast(g_fcv); LWP_MutexUnlock(g_fmu); }
int  plat_flag_get(const int *flag) { return __atomic_load_n(flag, __ATOMIC_ACQUIRE); }
void plat_flag_wait(const int *flag) { LWP_MutexLock(g_fmu); while (!plat_flag_get(flag)) LWP_CondWait(g_fcv, g_fmu); LWP_MutexUnlock(g_fmu); }

struct plat_socket { s32 fd; };
static int net_up(void) {
    static int state; int ok;
    LWP_MutexLock(g_netmu);
    if (!state) { s32 r; int tries = 0; while ((r = net_init()) == -EAGAIN && tries++ < 100) usleep(100000); state = r < 0 ? 0 : 1; if (r < 0) SYS_Report("[parallax] network: net_init failed %d\n", (int)r); }
    ok = state; LWP_MutexUnlock(g_netmu); return ok;
}
plat_socket *plat_socket_open(const char *host, uint16_t port) {
    if (!net_up()) return 0;
    struct in_addr ip; int found = 0; LWP_MutexLock(g_netmu);
    struct hostent *h = net_gethostbyname(host); if (h && h->h_addr_list && h->h_addr_list[0]) { memcpy(&ip, h->h_addr_list[0], sizeof ip); found = 1; }
    LWP_MutexUnlock(g_netmu); if (!found) return 0;
    s32 fd = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP); if (fd < 0) return 0;
    struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_len = sizeof a; a.sin_port = htons(port); a.sin_addr = ip;
    if (net_connect(fd, (struct sockaddr *)&a, sizeof a) < 0) { net_close(fd); return 0; }
    plat_socket *s = calloc(1, sizeof *s); if (!s) { net_close(fd); return 0; } s->fd = fd; return s;
}
int64_t plat_socket_read(plat_socket *s, void *buf, uint32_t len) {
    if (!s || !buf) return -1;
    uint64_t end = plat_now_ms() + 30000;
    while (plat_now_ms() < end) {
        struct pollsd p = { s->fd, POLLIN, 0 }; s32 r = net_poll(&p, 1, 1000); if (r == 0 || r == -EAGAIN) continue; if (r < 0) return -1;
        s32 n = net_recv(s->fd, buf, len > 16384 ? 16384 : (s32)len, 0); if (n == -EAGAIN) { usleep(5000); continue; } return n < 0 ? -1 : n;
    }
    return -1;
}
int64_t plat_socket_write(plat_socket *s, const void *buf, uint32_t len) {
    if (!s || !buf) return -1;
    uint64_t end = plat_now_ms() + 30000;
    for (;;) { s32 n = net_send(s->fd, buf, len > 4096 ? 4096 : (s32)len, 0); if (n != -EAGAIN) return n <= 0 ? -1 : n; if (plat_now_ms() >= end) return -1; usleep(5000); }
}
void plat_socket_close(plat_socket *s) { if (!s) return; net_close(s->fd); free(s); }

static unsigned char g_pool[32];
void plat_wii_stir(const void *data, size_t n) {
    uint64_t t = gettime(); mbedtls_sha256_context c; mbedtls_sha256_init(&c); LWP_MutexLock(g_rndmu);
    mbedtls_sha256_starts(&c, 0); mbedtls_sha256_update(&c, g_pool, sizeof g_pool); mbedtls_sha256_update(&c, (const unsigned char *)&t, sizeof t); if (n) mbedtls_sha256_update(&c, data, n);
    mbedtls_sha256_finish(&c, g_pool); LWP_MutexUnlock(g_rndmu); mbedtls_sha256_free(&c);
}
void plat_wii_random(void *out, size_t n) {
    static uint32_t counter; unsigned char *o = out;
    while (n) {
        unsigned char in[40], block[32]; size_t k = n < 32 ? n : 32; time_t now = time(0);
        plat_wii_stir(&now, sizeof now);
        LWP_MutexLock(g_rndmu); memcpy(in, g_pool, 32); uint32_t c = ++counter; LWP_MutexUnlock(g_rndmu);
        memcpy(in + 32, &c, 4); memcpy(in + 36, "out!", 4); mbedtls_sha256(in, sizeof in, block, 0);
        memcpy(o, block, k); o += k; n -= k;
    }
}
int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen) { (void)data; plat_wii_random(output, len); *olen = len; return 0; }
mbedtls_ms_time_t mbedtls_ms_time(void) { return (mbedtls_ms_time_t)plat_now_ms(); }
long getrandom(void *buf, size_t n, unsigned flags) { (void)flags; plat_wii_random(buf, n); return (long)n; }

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
