#include "../js/es3.h"
#include <stdio.h>
#include <string.h>
static const struct { const char *code, *expect; } es3_cases[] = {
#include "es3_cases.inc"
};
static int es3_run_cases(int verbose, int *total, int stress) {
    int pass = 0, n = (int)(sizeof es3_cases / sizeof es3_cases[0]);
    for (int i = 0; i < n; i++) {
        JS *J = js_new(); jv r; char buf[4096]; if (stress) { J->gc_stress = 1; J->gc_threshold = 0; }
        if (js_run(J, es3_cases[i].code, (uint32_t)strlen(es3_cases[i].code), &r)) { char t[512]; js_exc_text(J, t, sizeof t); snprintf(buf, sizeof buf, "EXCEPTION %s", t); }
        else js_to_cstr(J, r, buf, sizeof buf);
        if (!strcmp(buf, es3_cases[i].expect)) pass++;
        else if (verbose) printf("FAIL #%d: %s\n   got:      %s\n   expected: %s\n", i, es3_cases[i].code, buf, es3_cases[i].expect);
        js_free(J);
    }
    *total = n; return pass;
}
