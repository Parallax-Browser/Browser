static int tok_is(const vlist *vl, int i, const char *kw) { return i < vl->n && ident_is(vl, &vl->v[i], kw); }
static int has_word(const char *s, uint32_t n, const char *w) { size_t m = strlen(w); for (uint32_t i = 0; i + m <= n; i++) if (!strncasecmp(s + i, w, m)) return 1; return 0; }
static int align_word(const vlist *vl, int *i) {
    static const struct { const char *n; uint8_t v; } w[] = { { "normal", AL_NORMAL }, { "auto", AL_NORMAL }, { "start", AL_START }, { "flex-start", AL_START }, { "self-start", AL_START }, { "left", AL_START }, { "end", AL_END }, { "flex-end", AL_END },
        { "self-end", AL_END }, { "right", AL_END }, { "center", AL_CENTER }, { "-webkit-center", AL_CENTER }, { "stretch", AL_STRETCH }, { "baseline", AL_BASELINE }, { "space-between", AL_BETWEEN }, { "space-around", AL_AROUND }, { "space-evenly", AL_EVENLY }, { 0, 0 } };
    while (tok_is(vl, *i, "safe") || tok_is(vl, *i, "unsafe") || tok_is(vl, *i, "first") || tok_is(vl, *i, "last") || tok_is(vl, *i, "legacy")) (*i)++;
    for (int k = 0; w[k].n; k++) if (tok_is(vl, *i, w[k].n)) { (*i)++; return w[k].v; }
    return -1;
}
static int flex_num(const vlist *vl, int i, int32_t *out) {
    if (i >= vl->n || vl->v[i].type != T_NUM || vl->v[i].num < 0) return 0;
    double v = vl->v[i].num * 100 + 0.5; *out = v > 65535 ? 65535 : (int32_t)v; return 1;
}
static uint32_t raw_add(emit *e, const char *s, uint32_t n) {
    while (n && isspace((unsigned char)*s)) { s++; n--; } while (n && isspace((unsigned char)s[n - 1])) n--;
    if (!n || (n == 4 && !strncasecmp(s, "none", 4)) || (n == 4 && !strncasecmp(s, "auto", 4))) return 0;
    return cs_extra_add(e->s, s, n);
}
static void put_text(emit *e, int prop, const char *s, uint32_t n) { put(e, prop, K_LIST, (int32_t)raw_add(e, s, n), 0); }
static int split_slash(const char *s, uint32_t n, const char *part[4], uint32_t len[4]) {
    int np = 0, depth = 0; char q = 0; uint32_t from = 0;
    for (uint32_t i = 0; i <= n; i++) {
        char c = i < n ? s[i] : '/';
        if (q) { if (c == q) q = 0; if (i < n) continue; }
        if (c == '"' || c == '\'') q = c; else if (c == '(' || c == '[') depth++; else if (c == ')' || c == ']') depth--;
        else if (c == '/' && (depth <= 0 || i == n) && np < 4) { part[np] = s + from; len[np] = i - from; np++; from = i + 1; }
    }
    return np;
}
static void put_translate(emit *e, const vlist *vl) {
    int32_t a[2] = { 0, 0 }, b[2] = { UN_PX, UN_PX };
    for (int i = 0; i < vl->n; i++) {
        if (vl->v[i].type != T_FUNC) continue;
        char fn[16]; uint32_t len = vl->v[i].e - vl->v[i].s; if (len >= sizeof fn) continue; memcpy(fn, vl->l->p + vl->v[i].s, len); fn[len] = 0; char *par = strchr(fn, '('); if (par) *par = 0;
        int x = !strcasecmp(fn, "translate") || !strcasecmp(fn, "translate3d") || !strcasecmp(fn, "translatex"), y = !strcasecmp(fn, "translatey");
        int j = i + 1, axis = y ? 1 : 0;
        for (; j < vl->n && vl->v[j].type != T_RPAREN; j++) {
            if (vl->v[j].type == T_COMMA) { axis++; continue; }
            int32_t va, vb; if ((x || y) && axis < 2 && parse_len(vl, &vl->v[j], 1, 1, &va, &vb)) { a[axis] = va; b[axis] = vb; }
        }
        i = j;
    }
    put(e, P_TX, K_LEN, a[0], b[0]); put(e, P_TY, K_LEN, a[1], b[1]);
}
static int pair_len(emit *e, const vlist *vl, int p0, int p1, int allow_auto) {
    int32_t a[2], b[2]; int kind[2]; if (vl->n < 1 || vl->n > 2) return 0;
    for (int i = 0; i < vl->n; i++) { if (allow_auto && tok_is(vl, i, "auto")) { kind[i] = K_AUTO; a[i] = b[i] = 0; } else if (parse_len(vl, &vl->v[i], 1, 1, &a[i], &b[i])) kind[i] = K_LEN; else return 0; }
    put(e, p0, kind[0], a[0], b[0]); put(e, p1, kind[vl->n - 1], a[vl->n - 1], b[vl->n - 1]); return 1;
}
static uint32_t intern_hash(const char *str, uint32_t len) { uint32_t h = 2166136261u; for (uint32_t i = 0; i < len; i++) h = (h ^ (unsigned char)str[i]) * 16777619u; return h; }
static int intern_grow(cs_set *s) {
    uint32_t cap = s->interncap ? s->interncap * 2 : 256, *t = calloc(cap, sizeof *t); if (!t) return 0;
    for (uint32_t i = 0; i < s->interncap; i++) {
        uint32_t off = s->intern[i]; if (!off || off >= s->extra.len) continue;
        const char *str = (const char *)s->extra.data + off; uint32_t k = intern_hash(str, (uint32_t)strlen(str)) & (cap - 1);
        while (t[k]) k = (k + 1) & (cap - 1);
        t[k] = off;
    }
    free(s->intern); s->intern = t; s->interncap = cap; return 1;
}
static uint32_t extra_intern(cs_set *s, const char *str, uint32_t len) {
    if ((s->ninterned + 1) * 2 > s->interncap && !intern_grow(s)) return cs_extra_add(s, str, len);
    uint32_t k = intern_hash(str, len) & (s->interncap - 1);
    for (; s->intern[k]; k = (k + 1) & (s->interncap - 1)) {
        uint32_t off = s->intern[k]; const char *have = (const char *)s->extra.data + off;
        if (off + len < s->extra.len && !have[-1] && !have[len] && !memcmp(have, str, len)) return off;
    }
    s->ninterned++; return s->intern[k] = cs_extra_add(s, str, len);
}
static int css_time(const vlist *vl, uint32_t i) {
    if (i >= (uint32_t)vl->n || vl->v[i].type != T_DIM) return -1;
    const vtok *t = &vl->v[i]; const char *u = vl->l->p + t->s; uint32_t n = t->e - t->s; double v = t->num;
    if (n == 1 && (u[0] | 32) == 's') v *= 100; else if (n == 2 && (u[0] | 32) == 'm' && (u[1] | 32) == 's') v /= 10; else return -1;
    return v <= 0 ? 0 : v > 65000 ? 65000 : v < 1 ? 1 : (int)(v + .5);
}
static int css_count(double v) { return v <= 1 ? 0 : v > 60000 ? 60000 : (int)v; }
static int declare_flex(emit *e, int prop, vlist *vl) {
    int inherit = vl->n == 1 && tok_is(vl, 0, "inherit"); int i = 0, a, b; int32_t la, lb;
    switch (prop) {
    case P_DISPLAY: {
        static const struct { const char *n; uint8_t d; } w[] = { { "-webkit-flex", D_FLEX }, { "-ms-flexbox", D_FLEX }, { "-webkit-box", D_BLOCK }, { "-webkit-inline-flex", D_INLINE_FLEX }, { "-webkit-inline-box", D_INLINE_BLOCK }, { 0, 0 } };
        for (int k = 0; w[k].n; k++) if (tok_is(vl, 0, w[k].n)) { put(e, prop, K_KW, w[k].d, 0); return 1; }
        if (vl->n == 2) { int inl = tok_is(vl, 0, "inline"); if (tok_is(vl, 1, "flex")) { put(e, prop, K_KW, inl ? D_INLINE_FLEX : D_FLEX, 0); return 1; } if (tok_is(vl, 1, "grid")) { put(e, prop, K_KW, inl ? D_INLINE_GRID : D_GRID, 0); return 1; } if (tok_is(vl, 1, "flow-root")) { put(e, prop, K_KW, inl ? D_INLINE_BLOCK : D_FLOW_ROOT, 0); return 1; } }
        return -1; }
    case P_JUSTIFY_CONTENT: case P_ALIGN_ITEMS: case P_ALIGN_SELF: case P_ALIGN_CONTENT: case P_JUSTIFY_ITEMS: case P_JUSTIFY_SELF:
        if (inherit) { put(e, prop, K_INHERIT, 0, 0); return 1; }
        if ((a = align_word(vl, &i)) < 0) return 0; put(e, prop, K_KW, a, 0); return 1;
    case P_PLACE_CONTENT: case P_PLACE_ITEMS: case P_PLACE_SELF: {
        if ((a = align_word(vl, &i)) < 0) return 0; if (i >= vl->n) b = a; else if ((b = align_word(vl, &i)) < 0) return 0;
        put(e, prop == P_PLACE_CONTENT ? P_ALIGN_CONTENT : prop == P_PLACE_ITEMS ? P_ALIGN_ITEMS : P_ALIGN_SELF, K_KW, a, 0);
        put(e, prop == P_PLACE_CONTENT ? P_JUSTIFY_CONTENT : prop == P_PLACE_ITEMS ? P_JUSTIFY_ITEMS : P_JUSTIFY_SELF, K_KW, b, 0); return 1; }
    case P_FLEX_GROW: case P_FLEX_SHRINK: if (!flex_num(vl, 0, &la)) return 0; put(e, prop, K_KW, la, 0); return 1;
    case P_ORDER: if (vl->v[0].type != T_NUM) return 0; { double v = vl->v[0].num; put(e, prop, K_KW, v > 32000 ? 32000 : v < -32000 ? -32000 : (int32_t)v, 0); } return 1;
    case P_FLEX: {
        int32_t g = 100, s = 100, ba = 0, bb = UN_PCT; int bk = K_LEN, have_num = 0;
        if (tok_is(vl, 0, "none")) { g = 0; s = 0; bk = K_AUTO; }
        else if (tok_is(vl, 0, "auto")) { bk = K_AUTO; }
        else if (tok_is(vl, 0, "initial")) { g = 0; bk = K_AUTO; }
        else {
            int have_basis = 0;
            for (i = 0; i < vl->n; i++) {
                if (!have_num && flex_num(vl, i, &g)) { have_num = 1; if (flex_num(vl, i + 1, &s)) i++; }
                else if (tok_is(vl, i, "auto") || tok_is(vl, i, "content")) { bk = K_AUTO; have_basis = 1; }
                else if (parse_len(vl, &vl->v[i], 1, 1, &la, &lb)) { ba = la; bb = lb; bk = K_LEN; have_basis = 1; }
                else return 0;
            }
            if (have_basis && !have_num) g = 100;
        }
        put(e, P_FLEX_GROW, K_KW, g, 0); put(e, P_FLEX_SHRINK, K_KW, s, 0); put(e, P_FLEX_BASIS, bk, bk == K_LEN ? ba : 0, bk == K_LEN ? bb : 0); return 1; }
    case P_FLEX_FLOW: {
        static const char *const d[] = { "row", "row-reverse", "column", "column-reverse", 0 }, *const w[] = { "nowrap", "wrap", "wrap-reverse", 0 };
        int dir = 0, wr = 0;
        for (i = 0; i < vl->n; i++) { int k = kw_lookup(vl, &vl->v[i], d); if (k >= 0) { dir = k; continue; } k = kw_lookup(vl, &vl->v[i], w); if (k < 0) return 0; wr = k; }
        put(e, P_FLEX_DIRECTION, K_KW, dir, 0); put(e, P_FLEX_WRAP, K_KW, wr, 0); return 1; }
    case P_GAP:
        if (tok_is(vl, 0, "normal") && vl->n == 1) { put(e, P_ROW_GAP, K_LEN, 0, UN_PX); put(e, P_COL_GAP, K_LEN, 0, UN_PX); return 1; }
        return pair_len(e, vl, P_ROW_GAP, P_COL_GAP, 0);
    case P_ROW_GAP: case P_COL_GAP: if (tok_is(vl, 0, "normal")) { put(e, prop, K_LEN, 0, UN_PX); return 1; } return -1;
    case P_OPACITY: {
        if (vl->v[0].type != T_NUM && vl->v[0].type != T_PCT) return 0; double o = vl->v[0].type == T_PCT ? vl->v[0].num / 100 : vl->v[0].num; o = o < 0 ? 0 : o > 1 ? 1 : o;
        put(e, prop, K_KW, o <= 0.01 ? 255 : 255 - (int)(o * 255 + .5), 0); return 1; }
    case P_TEXT_ALIGN: if (vl->n == 1 && (tok_is(vl, 0, "start") || tok_is(vl, 0, "end"))) { put(e, prop, K_KW, tok_is(vl, 0, "start") ? TA_LEFT : TA_RIGHT, 0); return 1; } return -1;
    case P_ANIMATION: case P_ANIM_NAME: case P_ANIM_FILL: {
        if (inherit) return 1;
        static const char *const words[] = { "ease", "ease-in", "ease-out", "ease-in-out", "linear", "step-start", "step-end", "infinite", "normal", "reverse", "alternate", "alternate-reverse",
            "none", "forwards", "backwards", "both", "running", "paused", "initial", "unset", "revert", 0 };
        char names[256]; size_t n = 0; int fill = 0, infinite = 0, have = 0, depth = 0; size_t from = 0;
        for (i = 0; i < vl->n; i++) {
            const vtok *t = &vl->v[i];
            if (t->type == T_FUNC || t->type == T_LPAREN) depth++; else if (t->type == T_RPAREN) depth--;
            if (depth) continue;
            if (t->type == T_COMMA) { if (infinite) n = from; from = n; infinite = 0; have = 0; continue; }
            if (tok_is(vl, i, "forwards") || tok_is(vl, i, "both")) fill = 1;
            if (tok_is(vl, i, "infinite")) infinite = 1;
            if (prop == P_ANIM_FILL || have || (t->type != T_IDENT && t->type != T_STR)) continue;
            int reserved = 0; if (prop == P_ANIMATION) for (int k = 0; words[k]; k++) if (tok_is(vl, i, words[k])) reserved = 1;
            if (reserved || tok_is(vl, i, "none")) continue;
            char one[64]; tok tt = { 0, t->s, t->e, 0, 0 }; uint32_t len = tok_str(vl->l, &tt, one, sizeof one, t->type == T_STR);
            if (len && n + len + 2 < sizeof names) { memcpy(names + n, one, len); n += len; names[n++] = ' '; }
            have = prop == P_ANIMATION;
        }
        if (infinite) n = from;
        if (prop != P_ANIM_FILL) { if (n) put(e, P_ANIM_NAME, K_URL, (int32_t)extra_intern(e->s, names, (uint32_t)n), 0); else put(e, P_ANIM_NAME, K_NONE, 0, 0); }
        if (prop != P_ANIM_NAME) put(e, P_ANIM_FILL, K_KW, fill, 0);
        if (prop == P_ANIMATION) {
            int dur = 0, delay = 0, iter = 0, times = 0;
            for (i = 0; i < vl->n && vl->v[i].type != T_COMMA; i++) {
                int t = css_time(vl, i);
                if (t >= 0) { if (times++) delay = t; else dur = t; }
                else if (vl->v[i].type == T_NUM) iter = css_count(vl->v[i].num);
                else if (tok_is(vl, i, "infinite")) iter = 0xffff;
            }
            put(e, P_ANIM_DUR, K_KW, dur, 0); put(e, P_ANIM_DELAY, K_KW, delay, 0); put(e, P_ANIM_ITER, K_KW, iter, 0);
        }
        return 1; }
    case P_ANIM_DUR: case P_ANIM_DELAY: case P_TRANS_DUR: case P_TRANS_DELAY: { if (inherit) { put(e, prop, K_INHERIT, 0, 0); return 1; } int t = css_time(vl, 0); put(e, prop, K_KW, t < 0 ? 0 : t, 0); return 1; }
    case P_ANIM_ITER: if (inherit) { put(e, prop, K_INHERIT, 0, 0); return 1; } put(e, prop, K_KW, vl->v[0].type == T_NUM ? css_count(vl->v[0].num) : tok_is(vl, 0, "infinite") ? 0xffff : 0, 0); return 1;
    case P_TRANSITION: {
        if (inherit) return 1;
        int best_d = 0, best_w = 0, dur = 0, delay = 0, times = 0, depth = 0;
        for (i = 0; i <= vl->n; i++) {
            if (i < vl->n && (vl->v[i].type == T_FUNC || vl->v[i].type == T_LPAREN)) depth++; else if (i < vl->n && vl->v[i].type == T_RPAREN) depth--;
            if (i == vl->n || (!depth && vl->v[i].type == T_COMMA)) { if (dur + delay > best_d + best_w) { best_d = dur; best_w = delay; } dur = delay = times = 0; continue; }
            if (depth) continue;
            int t = css_time(vl, i); if (t >= 0) { if (times++) delay = t; else dur = t; }
        }
        put(e, P_TRANS_DUR, K_KW, best_d, 0); put(e, P_TRANS_DELAY, K_KW, best_w, 0);
        return 1; }
    case P_POINTER_EVENTS: if (inherit) { put(e, prop, K_INHERIT, 0, 0); return 1; } put(e, prop, K_KW, tok_is(vl, 0, "none"), 0); return 1;
    case P_LINE_CLAMP: { int n = vl->v[0].type == T_NUM && vl->v[0].num >= 1 && vl->v[0].num < 1000 ? (int)vl->v[0].num : 0; put(e, prop, K_KW, n, 0); return 1; }
    case P_RADIUS_TL: case P_RADIUS_TR: case P_RADIUS_BR: case P_RADIUS_BL: { int32_t x, y; if (!parse_len(vl, &vl->v[0], 1, 1, &x, &y) || x < 0) return 0; put(e, prop, K_LEN, x, y); return 1; }
    case P_BORDER_RADIUS: {
        int32_t x[4], y[4]; int n = 0;
        for (i = 0; i < vl->n && n < 4; i++) { if (vl->v[i].type == T_DELIM && vl->v[i].delim == '/') break; if (!parse_len(vl, &vl->v[i], 1, 1, &x[n], &y[n]) || x[n] < 0) return 0; n++; }
        if (!n) return 0; for (i = 0; i < 4; i++) { int k = i < n ? i : i == 3 && n > 1 ? 1 : 0; put(e, P_RADIUS_TL + i, K_LEN, x[k], y[k]); } return 1; }
    case P_BOX_SHADOW: case P_TEXT_SHADOW: case P_CLIP_PATH: case P_MASK_SIZE: case P_TEXT_OVERFLOW: {
        if (inherit) { put(e, prop, K_INHERIT, 0, 0); return 1; }
        if (vl->n == 1 && tok_is(vl, 0, "none")) { put(e, prop, K_NONE, 0, 0); return 1; }
        if (!e->raw || e->nraw > 500) return 0; put(e, prop, K_URL, (int32_t)extra_intern(e->s, e->raw, e->nraw), 0); return 1; }
    case P_MASK_IMAGE: case P_MASK: {
        int got = 0;
        for (i = 0; i < vl->n && !got; i++) {
            const vtok *t = &vl->v[i];
            if (t->type == T_URI) { put(e, P_MASK_IMAGE, K_URL, (int32_t)str_of(e, vl, t, 0), 0); got = 1; }
            else if (t->type == T_FUNC && i + 2 < vl->n && vl->v[i + 1].type == T_STR && vl->v[i + 2].type == T_RPAREN && !strncasecmp(vl->l->p + t->s, "url", 3)) { put(e, P_MASK_IMAGE, K_URL, (int32_t)str_of(e, vl, &vl->v[i + 1], 1), 0); got = 1; }
        }
        if (!got) { put(e, P_MASK_IMAGE, K_NONE, 0, 0); return 1; }
        if (prop == P_MASK && e->raw) {
            const char *p = e->raw, *end = p + e->nraw, *q = end; while (q > p && q[-1] != ')') q--; const char *sl = q < end ? memchr(q, '/', (size_t)(end - q)) : 0;
            if (sl && end - sl - 1 > 0 && end - sl - 1 < 100) put(e, P_MASK_SIZE, K_URL, (int32_t)extra_intern(e->s, sl + 1, (uint32_t)(end - sl - 1)), 0); }
        return 1; }
    case P_ASPECT: {
        double r[2] = { 0, 1 }; int k = 0;
        for (i = 0; i < vl->n; i++) if (vl->v[i].type == T_NUM && k < 2) r[k++] = vl->v[i].num;
        if (k && r[0] > 0 && r[1] > 0 && r[0] / r[1] < 100000) put(e, prop, K_NUM, (int32_t)(r[0] / r[1] * 1000), 0); else put(e, prop, K_AUTO, 0, 0);
        return 1; }
    case P_GRID_FLOW: {
        int f = 0; for (i = 0; i < vl->n; i++) { if (tok_is(vl, i, "column")) f |= 1; else if (tok_is(vl, i, "dense")) f |= 2; else if (!tok_is(vl, i, "row")) return 0; }
        put(e, prop, K_KW, f, 0); return 1; }
    case P_GRID_COLS: case P_GRID_ROWS: case P_GRID_AREAS: case P_GRID_ACOLS: case P_GRID_AROWS: case P_GRID_CS: case P_GRID_CE: case P_GRID_RS: case P_GRID_RE:
        if (inherit) { put(e, prop, K_INHERIT, 0, 0); return 1; }
        put_text(e, prop, e->raw, e->nraw); return 1;
    case P_GRID_COLUMN: case P_GRID_ROW: {
        const char *p[4]; uint32_t n[4]; int np = split_slash(e->raw, e->nraw, p, n); if (np < 1) return 0;
        put_text(e, prop == P_GRID_COLUMN ? P_GRID_CS : P_GRID_RS, p[0], n[0]);
        put_text(e, prop == P_GRID_COLUMN ? P_GRID_CE : P_GRID_RE, np > 1 ? p[1] : "", np > 1 ? n[1] : 0); return 1; }
    case P_GRID_AREA: {
        const char *p[4]; uint32_t n[4]; int np = split_slash(e->raw, e->nraw, p, n); if (np < 1) return 0;
        static const int order[4] = { P_GRID_RS, P_GRID_CS, P_GRID_RE, P_GRID_CE };
        int name = vl->n && vl->v[0].type == T_IDENT && !tok_is(vl, 0, "span") && !tok_is(vl, 0, "auto");
        for (i = 0; i < 4; i++) { if (i < np) put_text(e, order[i], p[i], n[i]); else if (name) put_text(e, order[i], p[0], n[0]); else put_text(e, order[i], "", 0); }
        return 1; }
    case P_GRID_TEMPLATE: case P_GRID: {
        const char *p[4]; uint32_t n[4];
        if (tok_is(vl, 0, "none") && vl->n == 1) { put_text(e, P_GRID_COLS, "", 0); put_text(e, P_GRID_ROWS, "", 0); put_text(e, P_GRID_AREAS, "", 0); return 1; }
        int np = split_slash(e->raw, e->nraw, p, n); if (np < 1 || np > 2) return 0;
        if (memchr(p[0], '"', n[0]) || memchr(p[0], '\'', n[0])) {
            strbuf areas, rows; strbuf_init(&areas, MEM_STYLE); strbuf_init(&rows, MEM_STYLE); const char *q = p[0], *end = p[0] + n[0]; int pending = 0;
            while (q < end) {
                if (*q == '"' || *q == '\'') { char c = *q; const char *f = q++; while (q < end && *q != c) q++; if (q < end) q++; if (pending) strbuf_append_cstr(&rows, "auto "); strbuf_append(&areas, f, (size_t)(q - f)); strbuf_append(&areas, " ", 1); pending = 1; continue; }
                if (isspace((unsigned char)*q)) { q++; continue; }
                const char *f = q; int depth = 0; while (q < end && (depth > 0 || (!isspace((unsigned char)*q) && *q != '"' && *q != '\''))) { if (*q == '(' || *q == '[') depth++; else if (*q == ')' || *q == ']') depth--; q++; }
                if (*f != '[') { strbuf_append(&rows, f, (size_t)(q - f)); strbuf_append(&rows, " ", 1); pending = 0; }
            }
            if (pending) strbuf_append_cstr(&rows, "auto");
            put_text(e, P_GRID_AREAS, strbuf_cstr(&areas), areas.len); put_text(e, P_GRID_ROWS, strbuf_cstr(&rows), rows.len);
            put_text(e, P_GRID_COLS, np > 1 ? p[1] : "", np > 1 ? n[1] : 0); strbuf_free(&areas); strbuf_free(&rows); return 1; }
        if (np != 2) return 0;
        int flow_left = has_word(p[0], n[0], "auto-flow"), flow_right = has_word(p[1], n[1], "auto-flow");
        if (flow_left) { put_text(e, P_GRID_COLS, p[1], n[1]); put_text(e, P_GRID_ROWS, "", 0); put(e, P_GRID_FLOW, K_KW, 0, 0); }
        else if (flow_right) { put_text(e, P_GRID_ROWS, p[0], n[0]); put_text(e, P_GRID_COLS, "", 0); put(e, P_GRID_FLOW, K_KW, 1, 0); }
        else { put_text(e, P_GRID_ROWS, p[0], n[0]); put_text(e, P_GRID_COLS, p[1], n[1]); }
        put_text(e, P_GRID_AREAS, "", 0); return 1; }
    case P_INSET: {
        static const int map[4][4] = { { 0, 0, 0, 0 }, { 0, 1, 0, 1 }, { 0, 1, 2, 1 }, { 0, 1, 2, 3 } };
        if (vl->n < 1 || vl->n > 4) return 0; int kind[4]; int32_t va[4], vb[4];
        for (i = 0; i < vl->n; i++) { if (tok_is(vl, i, "auto")) { kind[i] = K_AUTO; va[i] = vb[i] = 0; } else if (parse_len(vl, &vl->v[i], 1, 1, &va[i], &vb[i])) kind[i] = K_LEN; else return 0; }
        for (i = 0; i < 4; i++) { int k = map[vl->n - 1][i]; put(e, P_TOP + i, kind[k], va[k], vb[k]); }
        return 1; }
    case P_MARGIN_INLINE: return pair_len(e, vl, P_MARGIN_LEFT, P_MARGIN_RIGHT, 1);
    case P_MARGIN_BLOCK: return pair_len(e, vl, P_MARGIN_TOP, P_MARGIN_BOTTOM, 1);
    case P_PADDING_INLINE: return pair_len(e, vl, P_PADDING_LEFT, P_PADDING_RIGHT, 0);
    case P_PADDING_BLOCK: return pair_len(e, vl, P_PADDING_TOP, P_PADDING_BOTTOM, 0);
    case P_INSET_INLINE: return pair_len(e, vl, P_LEFT, P_RIGHT, 1);
    case P_INSET_BLOCK: return pair_len(e, vl, P_TOP, P_BOTTOM, 1);
    case P_TRANSFORM: put_translate(e, vl); return 1;
    case P_TRANSLATE: {
        int32_t ty = 0, tu = UN_PX; la = 0; lb = UN_PX;
        if (!(vl->n == 1 && tok_is(vl, 0, "none"))) { if (!parse_len(vl, &vl->v[0], 1, 1, &la, &lb)) return 0; if (vl->n > 1 && !parse_len(vl, &vl->v[1], 1, 1, &ty, &tu)) return 0; }
        put(e, P_TX, K_LEN, la, lb); put(e, P_TY, K_LEN, ty, tu); return 1; }
    default: return -1;
    }
}
