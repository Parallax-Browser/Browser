#define _POSIX_C_SOURCE 200809L
#include "platform.h"
#include <stdio.h>
#include <math.h>
#include <time.h>
#include <unistd.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <errno.h>
#include <string.h>
#include <stdlib.h>
struct plat_socket { int fd; };
#ifdef PLAT_NO_MMAP
#include <stdlib.h>
void *plat_alloc(size_t n) { return calloc(1, n); }
void plat_free(void *p, size_t n) { (void)n; free(p); }
#else
#include <sys/mman.h>
#include <malloc.h>
size_t plat_mem_available(void) {
    static long cap = -1; if (cap < 0) { const char *e = getenv("PARALLAX_MEMORY_MB"); cap = e ? atol(e) : 0; }
    if (cap <= 0) return (size_t)-1;
#ifdef __GLIBC__
    struct mallinfo2 m = mallinfo2(); size_t used = m.uordblks + m.hblkhd, all = (size_t)cap << 20; return used < all ? all - used : 0;
#else
    return (size_t)-1;
#endif
}
#define PLAT_MMAP_MIN (128u * 1024u)
void *plat_alloc(size_t n) {
    if (n < PLAT_MMAP_MIN) return calloc(1, n ? n : 1);
    void *p = mmap(0, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return p == MAP_FAILED ? 0 : p;
}
void plat_free(void *p, size_t n) { if (!p) return; if (n < PLAT_MMAP_MIN) free(p); else munmap(p, n); }
#endif
uint64_t plat_now_ms(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)(t.tv_nsec / 1000000);
}
double plat_wall_ms(void) {
    struct timespec t; clock_gettime(CLOCK_REALTIME, &t);
    return (double)t.tv_sec * 1000.0 + (double)(t.tv_nsec / 1000000);
}
double plat_tz_offset_ms(double utc_ms) {
    if (!(utc_ms == utc_ms) || utc_ms < -8.64e15 || utc_ms > 8.64e15) return 0;
    time_t s = (time_t)floor(utc_ms / 1000.0);
    struct tm lt, gt;
    if (!localtime_r(&s, &lt) || !gmtime_r(&s, &gt)) return 0;
    gt.tm_isdst = lt.tm_isdst;
    time_t as_local = mktime(&gt);
    return (double)(s - as_local) * 1000.0;
}
void plat_sleep_ms(unsigned ms) { struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000L }; while (nanosleep(&t, &t) && errno == EINTR) {} }
#ifdef __ANDROID_PORT__
#include <android/log.h>
void plat_log(const char *m) { __android_log_print(ANDROID_LOG_INFO, "parallax", "%s", m); }
#else
void plat_log(const char *m) { fputs(m, stderr); fputc('\n', stderr); }
#endif
plat_socket *plat_socket_open(const char *host, uint16_t port) {
    char service[16]; snprintf(service,sizeof service,"%u",(unsigned)port);
    struct addrinfo hints,*res=0,*p=0;
    memset(&hints,0,sizeof hints);hints.ai_family=AF_UNSPEC;hints.ai_socktype=SOCK_STREAM;
    if(getaddrinfo(host,service,&hints,&res)!=0)return 0;
    int fd=-1;
    for(p=res;p;p=p->ai_next){
        fd=socket(p->ai_family,p->ai_socktype,p->ai_protocol);
        if(fd<0)continue;
        if(connect(fd,p->ai_addr,p->ai_addrlen)==0)break;
        close(fd);fd=-1;
    }
    freeaddrinfo(res);if(fd<0)return 0;
    struct plat_socket*s=calloc(1,sizeof *s);if(!s){close(fd);return 0;}
    struct timeval tv={30,0};setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof tv);setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&tv,sizeof tv);
    s->fd=fd;return s;
}
int64_t plat_socket_read(plat_socket*s,void*buf,uint32_t len){
    if(!s||!buf)return -1;
    ssize_t n;
    do n=recv(s->fd,buf,len,0); while(n<0&&errno==EINTR);
    return n<0?-1:(int64_t)n;
}
int64_t plat_socket_write(plat_socket*s,const void*buf,uint32_t len){
    if(!s||!buf)return -1;
    ssize_t n;
    do n=send(s->fd,buf,len,MSG_NOSIGNAL); while(n<0&&errno==EINTR);
    return n<0?-1:(int64_t)n;
}
void plat_socket_close(plat_socket*s){if(!s)return;close(s->fd);free(s);}

#ifdef PLAT_NO_THREADS
void plat_parallel(int n, void (*fn)(void *), void *arg) { (void)n; fn(arg); }
void plat_lock(int which) { (void)which; }
void plat_unlock(int which) { (void)which; }
void plat_async(void (*fn)(void *), void *arg) { fn(arg); }
void plat_flag_set(int *flag) { *flag = 1; }
int  plat_flag_get(const int *flag) { return *flag; }
void plat_flag_wait(const int *flag) { (void)flag; }
#else
#include <pthread.h>
static pthread_mutex_t g_locks[PLAT_LOCK_N] = { PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER };
void plat_lock(int which) { pthread_mutex_lock(&g_locks[which]); }
void plat_unlock(int which) { pthread_mutex_unlock(&g_locks[which]); }
typedef struct { void (*fn)(void *); void *arg; } pjob;
static void *par_run(void *p) { pjob *j = p; j->fn(j->arg); return 0; }
void plat_parallel(int n, void (*fn)(void *), void *arg) {
    pthread_t t[16]; pjob j = { fn, arg }; int started = 0; if (n > 16) n = 16;
    for (int i = 1; i < n; i++) if (!pthread_create(&t[started], 0, par_run, &j)) started++;
    fn(arg);
    for (int i = 0; i < started; i++) pthread_join(t[i], 0);
}
#define ASYNC_THREADS 8
typedef struct ajob { void (*fn)(void *); void *arg; struct ajob *next; } ajob;
static pthread_mutex_t g_amu = PTHREAD_MUTEX_INITIALIZER, g_fmu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_acv = PTHREAD_COND_INITIALIZER, g_fcv = PTHREAD_COND_INITIALIZER;
static ajob *g_ahead, *g_atail; static int g_athreads, g_aidle;
static void *async_run(void *unused) {
    (void)unused; pthread_mutex_lock(&g_amu);
    for (;;) {
        while (!g_ahead) { g_aidle++; pthread_cond_wait(&g_acv, &g_amu); g_aidle--; }
        ajob *j = g_ahead; g_ahead = j->next; if (!g_ahead) g_atail = 0;
        pthread_mutex_unlock(&g_amu); j->fn(j->arg); free(j); pthread_mutex_lock(&g_amu);
    }
    return 0;
}
void plat_async(void (*fn)(void *), void *arg) {
    ajob *j = malloc(sizeof *j); if (!j) { fn(arg); return; }
    j->fn = fn; j->arg = arg; j->next = 0;
    pthread_mutex_lock(&g_amu);
    if (!g_aidle && g_athreads < ASYNC_THREADS) { pthread_t t; if (!pthread_create(&t, 0, async_run, 0)) { pthread_detach(t); g_athreads++; } }
    if (!g_athreads) { pthread_mutex_unlock(&g_amu); free(j); fn(arg); return; }
    if (g_atail) g_atail->next = j; else g_ahead = j; g_atail = j;
    pthread_cond_signal(&g_acv); pthread_mutex_unlock(&g_amu);
}
void plat_flag_set(int *flag) { pthread_mutex_lock(&g_fmu); __atomic_store_n(flag, 1, __ATOMIC_RELEASE); pthread_cond_broadcast(&g_fcv); pthread_mutex_unlock(&g_fmu); }
int  plat_flag_get(const int *flag) { return __atomic_load_n(flag, __ATOMIC_ACQUIRE); }
void plat_flag_wait(const int *flag) { pthread_mutex_lock(&g_fmu); while (!plat_flag_get(flag)) pthread_cond_wait(&g_fcv, &g_fmu); pthread_mutex_unlock(&g_fmu); }
#endif
