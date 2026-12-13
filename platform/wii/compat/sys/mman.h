#ifndef PARALLAX_WII_MMAN_H
#define PARALLAX_WII_MMAN_H
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#define PROT_NONE 0
#define PROT_READ 1
#define PROT_WRITE 2
#define MAP_PRIVATE 2
#define MAP_ANONYMOUS 32
#define MAP_NORESERVE 0
#define MAP_FAILED ((void *)-1)
static inline void *mmap(void *a, size_t n, int prot, int flags, int fd, long off) { (void)a; (void)prot; (void)flags; (void)fd; (void)off; void *p = memalign(32, n); return p ? p : MAP_FAILED; }
static inline int munmap(void *p, size_t n) { (void)n; free(p); return 0; }
static inline int mprotect(void *p, size_t n, int prot) { (void)p; (void)n; (void)prot; return 0; }
#endif
