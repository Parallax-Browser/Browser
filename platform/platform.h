#ifndef PLATFORM_H
#define PLATFORM_H
#include <stddef.h>
#include <stdint.h>

void    *plat_alloc(size_t n);
size_t   plat_mem_available(void);
void     plat_free(void *p, size_t n);
uint64_t plat_now_ms(void);
void     plat_sleep_ms(unsigned ms);
void     plat_log(const char *msg);
double   plat_wall_ms(void);
double   plat_tz_offset_ms(double utc_ms);
typedef struct plat_socket plat_socket;
plat_socket *plat_socket_open(const char *host, uint16_t port);
int64_t      plat_socket_read(plat_socket *s, void *buf, uint32_t len);
int64_t      plat_socket_write(plat_socket *s, const void *buf, uint32_t len);
void         plat_socket_close(plat_socket *s);
enum { PLAT_LOCK_TLS, PLAT_LOCK_COOKIES, PLAT_LOCK_N };
void plat_parallel(int n, void (*fn)(void *), void *arg);
void plat_lock(int which);
void plat_unlock(int which);
void plat_async(void (*fn)(void *), void *arg);
void plat_flag_set(int *flag);
int  plat_flag_get(const int *flag);
void plat_flag_wait(const int *flag);
#ifdef PLAT_NO_TLS
#define PLAT_TL
#ifndef PLAT_TL_SLOTS
#define PLAT_TL_SLOTS 2
#endif
int plat_tl_slot(void);
#else
#define PLAT_TL _Thread_local
#define PLAT_TL_SLOTS 1
#define plat_tl_slot() 0
#endif
#endif
