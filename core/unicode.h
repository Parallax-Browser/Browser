#ifndef UNICODE_H
#define UNICODE_H
#include <stdint.h>
enum { UNI_Cn, UNI_Lu, UNI_Ll, UNI_Lt, UNI_Lm, UNI_Lo, UNI_Mn, UNI_Mc, UNI_Me, UNI_Nd, UNI_Nl,
       UNI_No, UNI_Pc, UNI_Pd, UNI_Ps, UNI_Pe, UNI_Pi, UNI_Pf, UNI_Po, UNI_Sm, UNI_Sc, UNI_Sk,
       UNI_So, UNI_Zs, UNI_Zl, UNI_Zp, UNI_Cc, UNI_Cf, UNI_Cs, UNI_Co };
uint8_t  uni_category(uint32_t cp);
uint32_t uni_to_upper(uint32_t cp);
uint32_t uni_to_lower(uint32_t cp);
enum { UP_BINARY, UP_SCRIPT, UP_SCRIPTX };
int uni_prop_find(const char *name, int kind);
void uni_prop_ranges(int prop, void (*fn)(void *ctx, uint32_t lo, uint32_t hi), void *ctx);
uint32_t *uni_normalize(const uint32_t *in, uint32_t n, int compose, int compat, uint32_t *outn);
uint32_t uni_checksum(void);
uint32_t uni_expected_checksum(void);
#endif
