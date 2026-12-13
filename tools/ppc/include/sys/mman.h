#ifndef PARALLAX_PPC_MMAN_H
#define PARALLAX_PPC_MMAN_H
#include <sys/types.h>
#define PROT_NONE 0
#define PROT_READ 1
#define PROT_WRITE 2
#define PROT_EXEC 4
#define MAP_PRIVATE 2
#define MAP_ANONYMOUS 32
#define MAP_NORESERVE 0
#define MAP_FAILED ((void *)-1)
void *mmap(void *at, size_t n, int prot, int flags, int fd, off_t off);
int munmap(void *p, size_t n);
int mprotect(void *p, size_t n, int prot);
#endif
