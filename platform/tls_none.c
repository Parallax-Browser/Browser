#include "tls.h"
int plat_tls_available(void) { return 0; }
plat_tls *plat_tls_open(plat_socket *s, const char *host) { (void)s; (void)host; return 0; }
int64_t plat_tls_read(plat_tls *t, void *buf, uint32_t len) { (void)t; (void)buf; (void)len; return -1; }
int plat_tls_write(plat_tls *t, const void *buf, uint32_t len) { (void)t; (void)buf; (void)len; return 0; }
void plat_tls_close(plat_tls *t) { (void)t; }
const char *plat_tls_error(void) { return "built without TLS"; }
