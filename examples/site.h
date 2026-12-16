#ifndef PARALLAX_SITE_H
#define PARALLAX_SITE_H
#include "../include/parallax.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SITE_SCRIPTS 8
#define SITE_BLOCKS 128

typedef struct {
    char url[1024]; int no_cors, keyboard, nscripts, nblocks;
    char *scripts[SITE_SCRIPTS], blocks[SITE_BLOCKS][128];
} site;

static int site_line(site *s, const char *key, const char *value, const char *dir);
static int site_file(site *s, const char *path, int blocklist);

static char *site_read(const char *path) {
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *data = n >= 0 && n < 1 << 20 ? malloc((size_t)n + 1) : 0;
    if (data) data[fread(data, 1, (size_t)n, f)] = 0;
    fclose(f); return data;
}
static void site_path(char *out, size_t cap, const char *dir, const char *name) {
    if (name[0] == '/' || strchr(name, ':')) snprintf(out, cap, "%s", name); else snprintf(out, cap, "%s%s", dir, name);
}
static int site_file(site *s, const char *path, int blocklist) {
    char *data = site_read(path), dir[512]; if (!data) { fprintf(stderr, "cannot read %s\n", path); return 0; }
    const char *slash = strrchr(path, '/'); snprintf(dir, sizeof dir, "%.*s", slash ? (int)(slash - path + 1) : 0, path);
    for (char *line = data; *line;) {
        size_t n = strcspn(line, "\r\n"); char *next = line + n + (line[n] != 0); line[n] = 0;
        if (blocklist) { if (n) site_line(s, "block", line, dir); }
        else if (n) {
            char *value = line + strcspn(line, " \t"); if (*value) { *value++ = 0; value += strspn(value, " \t"); }
            if (!site_line(s, line, value, dir)) fprintf(stderr, "%s: cannot use '%s'\n", path, line);
        }
        line = next;
    }
    free(data); return 1;
}
static int site_line(site *s, const char *key, const char *value, const char *dir) {
    char path[600];
    if (!strcmp(key, "url")) snprintf(s->url, sizeof s->url, "%s", value);
    else if (!strcmp(key, "nocors")) s->no_cors = 1;
    else if (!strcmp(key, "keyboard")) s->keyboard = 1;
    else if (!strcmp(key, "block")) { if (s->nblocks < SITE_BLOCKS) snprintf(s->blocks[s->nblocks++], sizeof s->blocks[0], "%s", value); }
    else if (!strcmp(key, "blocklist")) { site_path(path, sizeof path, dir, value); return site_file(s, path, 1); }
    else if (!strcmp(key, "script")) {
        site_path(path, sizeof path, dir, value);
        char *code = s->nscripts < SITE_SCRIPTS ? site_read(path) : 0;
        if (!code) { fprintf(stderr, "cannot read %s\n", path); return 0; }
        s->scripts[s->nscripts++] = code;
    } else return 0;
    return 1;
}
static void site_config(const site *s, plx_config *c) { c->disable_cors = s->no_cors; if (s->keyboard) c->keyboard = PLX_KEYBOARD_ON; }
static void site_apply(const site *s, const plx_api *px, plx_view *view) {
    for (int i = 0; i < s->nblocks; i++) px->block(view, s->blocks[i]);
    for (int i = 0; i < s->nscripts; i++) px->add_user_script(view, s->scripts[i], 0, strstr(s->scripts[i], "@run-at") ? PLX_DOCUMENT_END : PLX_DOCUMENT_START);
}
static void site_free(site *s) { for (int i = 0; i < s->nscripts; i++) free(s->scripts[i]); s->nscripts = 0; }
#endif
