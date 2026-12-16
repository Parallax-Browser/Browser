#ifndef OOM_H
#define OOM_H
#include <setjmp.h>
#include <stddef.h>

typedef struct oom_frame { jmp_buf jb; struct oom_frame *up; } oom_frame;

void oom_push_(oom_frame *f);
void oom_leave(oom_frame *f);
int  oom_active(void);
void oom_fail(size_t n);
unsigned oom_count(void);

#define OOM_LIMIT (256u * 1024u)

#endif
