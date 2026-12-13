#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../js/es3.h"
#include "script.h"

int main(void) {
    SYS_STDIO_Report(true);
    if (!strncmp((const char *)script, "//nojit", 7)) setenv("DISABLE_JIT", "1", 1);
    JS *J = js_new();
    jv out = JV_UNDEF; static char text[1 << 14];
    u64 start = gettime();
    int e = J ? js_run(J, (const char *)script, script_len, &out) : 1;
    u32 ms = (u32)ticks_to_millisecs(diff_ticks(start, gettime()));
    if (!e && jv_isstr(out)) { u32 n = js_str_to_utf8(jv_str(out), text, sizeof text - 1); text[n < sizeof text - 1 ? n : sizeof text - 1] = 0; }
    else if (J) js_exc_text(J, text, sizeof text);
    for (char *p = strtok(text, ";"); p; p = strtok(0, ";")) SYS_Report("[jstest] %s\n", p);
    SYS_Report("[jstest] done in %u ms, exception %d\n", ms, e);
    return 0;
}
