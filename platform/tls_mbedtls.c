#define _POSIX_C_SOURCE 200809L
#include "tls.h"
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <mbedtls/error.h>
#include <psa/crypto.h>
#include <mbedtls/version.h>
#if MBEDTLS_VERSION_NUMBER < 0x04000000
#include <mbedtls/psa_util.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct plat_tls { mbedtls_ssl_context ssl; plat_socket *sock; };
static mbedtls_ssl_config g_conf; static mbedtls_x509_crt g_ca; static int g_state;
static PLAT_TL char g_err_tl[PLAT_TL_SLOTS][200];
#define g_err g_err_tl[plat_tl_slot()]
int plat_tls_available(void) { return 1; }
const char *plat_tls_error(void) { return g_err; }
static int bypass(void) { const char *e = getenv("SSL_BYPASS"); return e && *e && strcmp(e, "0"); }
#ifdef PLAT_CA_EMBEDDED
extern const unsigned char plat_ca_pem[]; extern const unsigned int plat_ca_pem_size;
static int load_ca(void) { return mbedtls_x509_crt_parse(&g_ca, plat_ca_pem, plat_ca_pem_size); }
#else
static int load_ca(void) { const char *ca = getenv("PARALLAX_CA_FILE"); if (!ca || !*ca) ca = "/etc/ssl/certs/ca-certificates.crt"; return mbedtls_x509_crt_parse_file(&g_ca, ca); }
#endif
static int setup(void) {
    if (g_state) return g_state > 0;
    g_state = -1;
    if (psa_crypto_init() != PSA_SUCCESS) { snprintf(g_err, sizeof g_err, "crypto initialization failed"); return 0; }
    mbedtls_ssl_config_init(&g_conf); mbedtls_x509_crt_init(&g_ca);
    int off = bypass();
    if (load_ca() < 0 && !off) { snprintf(g_err, sizeof g_err, "certificate store not readable"); return 0; }
    if (mbedtls_ssl_config_defaults(&g_conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT)) return 0;
#if MBEDTLS_VERSION_NUMBER < 0x04000000
    mbedtls_ssl_conf_rng(&g_conf, mbedtls_psa_get_random, MBEDTLS_PSA_RANDOM_STATE);
#endif
    mbedtls_ssl_conf_authmode(&g_conf, off ? MBEDTLS_SSL_VERIFY_NONE : MBEDTLS_SSL_VERIFY_REQUIRED);
    if (off) fprintf(stderr, "[tls] SSL_BYPASS is set: certificates are not verified\n"); mbedtls_ssl_conf_ca_chain(&g_conf, &g_ca, 0);
    g_state = 1; return 1;
}
static int bio_send(void *ctx, const unsigned char *b, size_t n) { plat_unlock(PLAT_LOCK_TLS); int64_t r = plat_socket_write(ctx, b, (uint32_t)(n > 16384 ? 16384 : n)); plat_lock(PLAT_LOCK_TLS); return r <= 0 ? -1 : (int)r; }
static int bio_recv(void *ctx, unsigned char *b, size_t n) { plat_unlock(PLAT_LOCK_TLS); int64_t r = plat_socket_read(ctx, b, (uint32_t)(n > 16384 ? 16384 : n)); plat_lock(PLAT_LOCK_TLS); return r < 0 ? -1 : (int)r; }
static plat_tls *open_locked(plat_socket *s, const char *host) {
    g_err[0] = 0; if (!s || !setup()) return 0;
    plat_tls *t = calloc(1, sizeof *t); if (!t) return 0; t->sock = s; mbedtls_ssl_init(&t->ssl);
    int r = mbedtls_ssl_setup(&t->ssl, &g_conf); if (!r) r = mbedtls_ssl_set_hostname(&t->ssl, host);
    if (!r) { mbedtls_ssl_set_bio(&t->ssl, s, bio_send, bio_recv, 0); do r = mbedtls_ssl_handshake(&t->ssl); while (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE); }
    if (r) {
        if (mbedtls_ssl_get_verify_result(&t->ssl) && mbedtls_ssl_get_verify_result(&t->ssl) != (uint32_t)-1) snprintf(g_err, sizeof g_err, "invalid certificate");
        else snprintf(g_err, sizeof g_err, "TLS handshake failed (-0x%04x)", (unsigned)-r);
        mbedtls_ssl_free(&t->ssl); free(t); return 0;
    }
    return t;
}
plat_tls *plat_tls_open(plat_socket *s, const char *host) { plat_lock(PLAT_LOCK_TLS); plat_tls *t = open_locked(s, host); plat_unlock(PLAT_LOCK_TLS); return t; }
static int64_t read_locked(plat_tls *t, void *buf, uint32_t len) {
    for (;;) {
        int r = mbedtls_ssl_read(&t->ssl, buf, len);
        if (r >= 0) return r;
        if (r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) return 0;
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE || r == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) continue;
        return r == MBEDTLS_ERR_SSL_CONN_EOF ? 0 : -1;
    }
}
int64_t plat_tls_read(plat_tls *t, void *buf, uint32_t len) { plat_lock(PLAT_LOCK_TLS); int64_t r = read_locked(t, buf, len); plat_unlock(PLAT_LOCK_TLS); return r; }
static int write_locked(plat_tls *t, const void *buf, uint32_t len) {
    const unsigned char *p = buf;
    while (len) { int r = mbedtls_ssl_write(&t->ssl, p, len); if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue; if (r <= 0) return 0; p += r; len -= (uint32_t)r; }
    return 1;
}
int plat_tls_write(plat_tls *t, const void *buf, uint32_t len) { plat_lock(PLAT_LOCK_TLS); int r = write_locked(t, buf, len); plat_unlock(PLAT_LOCK_TLS); return r; }
void plat_tls_close(plat_tls *t) { if (!t) return; plat_lock(PLAT_LOCK_TLS); mbedtls_ssl_close_notify(&t->ssl); mbedtls_ssl_free(&t->ssl); plat_unlock(PLAT_LOCK_TLS); free(t); }
