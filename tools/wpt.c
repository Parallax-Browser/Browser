#include "../embed/page.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>

static void run(const char *path, int port, int fd) {
    page_opts o; memset(&o, 0, sizeof o); o.js = 1; o.js_ops_limit = 20000000;
    page *p = page_open(&o); char url[1024], out[2048] = ""; if (!p) _exit(1);
    snprintf(url, sizeof url, "http://127.0.0.1:%d%s", port, path);
    if (page_load(p, url)) {
        for (int i = 0; i < 1500; i++) {
            page_eval(p, "window.__wpt || ''", out, sizeof out); if (*out) break;
            page_tick(p, 10); if (page_follow(p) == 0) continue;
        }
    }
    char line[3200]; int n = snprintf(line, sizeof line, "%s\t%s\n", path, *out ? out + (out[0] && out[1] == '\t' ? 2 : 0) : "0\t0\tno result");
    if (*out) { char *tab = strchr(out, '\t'); if (tab) { *tab = 0; char *t2 = strchr(tab + 1, '\t'), *t3 = t2 ? strchr(t2 + 1, '\t') : 0; if (t3) { *t2 = 0; *t3 = 0; n = snprintf(line, sizeof line, "%s\t%s\t%s\t%s\t%s\n", path, tab + 1, t2 + 1, out, t3 + 1); } } }
    if (n > 0 && write(fd, line, (size_t)n < sizeof line ? (size_t)n : sizeof line - 1) < 0) _exit(1);
    _exit(0);
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: wpt <list> [results]\n"); return 2; }
    FILE *list = fopen(argv[1], "r"), *res = argc > 2 ? fopen(argv[2], "w") : stdout; if (!list || !res) return 2;
    int port = getenv("WPT_PORT") ? atoi(getenv("WPT_PORT")) : 8099, jobs = getenv("WPT_JOBS") ? atoi(getenv("WPT_JOBS")) : 4;
    if (jobs < 1) jobs = 1; if (jobs > 16) jobs = 16;
    struct { pid_t pid; int fd; char path[512]; } job[16]; int live = 0, more = 1; memset(job, 0, sizeof job);
    long files = 0, pass = 0, total = 0, silent = 0;
    while (more || live) {
        for (int i = 0; i < jobs && more; i++) {
            if (job[i].pid) continue;
            if (!fgets(job[i].path, sizeof job[i].path, list)) { more = 0; break; }
            job[i].path[strcspn(job[i].path, "\r\n")] = 0; if (!job[i].path[0]) continue;
            int fd[2]; if (pipe(fd)) return 2; fflush(0);
            pid_t pid = fork(); if (pid < 0) return 2;
            if (!pid) { close(fd[0]); if (!freopen("/dev/null", "w", stdout) || !freopen("/dev/null", "w", stderr)) _exit(1); alarm(20); run(job[i].path, port, fd[1]); }
            close(fd[1]); job[i].pid = pid; job[i].fd = fd[0]; live++;
        }
        if (!live) continue;
        int st = 0; pid_t done = wait(&st); if (done < 0) break;
        for (int i = 0; i < jobs; i++) {
            if (job[i].pid != done) continue;
            char line[3200]; ssize_t n = read(job[i].fd, line, sizeof line - 1); close(job[i].fd); job[i].pid = 0; live--;
            if (n <= 0) snprintf(line, sizeof line, "%s\t0\t0\t-\t%s\n", job[i].path, WIFSIGNALED(st) ? "crash or timeout" : "no output"); else line[n] = 0;
            fputs(line, res); files++;
            const char *a = strchr(line, '\t'); long pp = a ? atol(a + 1) : 0; const char *b = a ? strchr(a + 1, '\t') : 0; long tt = b ? atol(b + 1) : 0;
            pass += pp; total += tt; if (!tt) silent++;
        }
    }
    fprintf(stderr, "wpt: %ld files, %ld/%ld subtests passed, %ld files without a result\n", files, pass, total, silent);
    return 0;
}
