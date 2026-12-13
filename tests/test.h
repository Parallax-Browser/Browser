#ifndef TEST_H
#define TEST_H
#include <stdio.h>
extern int t_pass, t_total;
#define CHECK(c) do { t_total++; if (c) t_pass++; else fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } while (0)
#endif
