#ifndef PLAT_TLS_H
#define PLAT_TLS_H
#include "platform.h"
typedef struct plat_tls plat_tls;
int       plat_tls_available(void);
plat_tls *plat_tls_open(plat_socket *s, const char *host);
int64_t   plat_tls_read(plat_tls *t, void *buf, uint32_t len);
int       plat_tls_write(plat_tls *t, const void *buf, uint32_t len);
void      plat_tls_close(plat_tls *t);
const char *plat_tls_error(void);
#endif
