#define FRAME 192
#define V(d) (14 + (d))
static void word(as *a, uint32_t w) {
    if (a->n + 4 > MAX_CODE) { a->bad = 1; return; }
    memcpy(a->c + a->n, &w, 4); a->n += 4;
}
static void dform(as *a, int op, int rt, int ra, int imm) { word(a, (uint32_t)op << 26 | (uint32_t)rt << 21 | (uint32_t)ra << 16 | ((uint32_t)imm & 0xffff)); }
static void xform(as *a, int rt, int ra, int rb, int xo) { word(a, 31u << 26 | (uint32_t)rt << 21 | (uint32_t)ra << 16 | (uint32_t)rb << 11 | (uint32_t)xo << 1); }
static void aform(as *a, int frt, int fra, int frb, int frc, int xo) { word(a, 63u << 26 | (uint32_t)frt << 21 | (uint32_t)fra << 16 | (uint32_t)frb << 11 | (uint32_t)frc << 6 | (uint32_t)xo << 1); }
static void lwz(as *a, int r, int off, int ra) { dform(a, 32, r, ra, off); }
static void stw(as *a, int r, int off, int ra) { dform(a, 36, r, ra, off); }
static void lfd(as *a, int f, int off, int ra) { dform(a, 50, f, ra, off); }
static void stfd(as *a, int f, int off, int ra) { dform(a, 54, f, ra, off); }
static void addi(as *a, int r, int ra, int imm) { dform(a, 14, r, ra, imm); }
static void li(as *a, int r, int imm) { addi(a, r, 0, imm); }
static void lis(as *a, int r, int imm) { dform(a, 15, r, 0, imm); }
static void address(as *a, int r, uint32_t v) { lis(a, r, (int)(v >> 16)); dform(a, 24, r, r, (int)(v & 0xffff)); }
static void mr(as *a, int r, int rs) { xform(a, rs, r, rs, 444); }
static void fmr(as *a, int d, int s) { aform(a, d, 0, s, 0, 72); }
static void fsub(as *a, int d, int x, int y) { aform(a, d, x, y, 0, 20); }
static void fcmpu(as *a, int x, int y) { aform(a, 0, x, y, 0, 0); }

static void be_patch(as *a, uint32_t at, uint32_t target) {
    uint32_t w, rel = target - at; memcpy(&w, a->c + at, 4);
    w |= (w >> 26) == 18 ? rel & 0x03fffffc : rel & 0xfffc;
    memcpy(a->c + at, &w, 4);
}
static void be_jump(as *a, label *l) { add_fixup(a, l); word(a, 18u << 26); }
static void be_jump_back(as *a, uint32_t target) { uint32_t at = a->n; word(a, 18u << 26); if (!a->bad) be_patch(a, at, target); }
static void bc(as *a, int bi, int when_set, label *l) { add_fixup(a, l); word(a, 16u << 26 | (uint32_t)(when_set ? 12 : 4) << 21 | (uint32_t)bi << 16); }

static void be_mov(as *a, int d, int s) { if (d != s) fmr(a, V(d), V(s)); }
static void be_load_mem(as *a, int reg, int slot) { lfd(a, V(reg), slot * 8, 31); }
static void be_store_mem(as *a, int slot, int reg) { stfd(a, V(reg), slot * 8, 31); }
static void load_constant(as *a, int freg, double v) {
    uint64_t u; memcpy(&u, &v, 8);
    int k = 0; while (k < a->npool && a->pool[k] != u) k++;
    if (k == a->npool) { if (k == MAX_POOL) { a->bad = 1; return; } a->pool[a->npool++] = u; }
    if (a->npfix == MAX_PFIX) { a->bad = 1; return; }
    a->pfix[a->npfix].at = a->n; a->pfix[a->npfix].k = (uint16_t)k; a->npfix++;
    lfd(a, freg, 0, 28);
}
static void be_const(as *a, int reg, double v) { load_constant(a, V(reg), v); }
static void be_add(as *a, int d, int s) { aform(a, V(d), V(d), V(s), 0, 21); }
static void be_sub(as *a, int d, int s) { fsub(a, V(d), V(d), V(s)); }
static void be_mul(as *a, int d, int s) { aform(a, V(d), V(d), 0, V(s), 25); }
static void be_div(as *a, int d, int s) { aform(a, V(d), V(d), V(s), 0, 18); }
static void be_neg(as *a, int d) { aform(a, V(d), 0, V(d), 0, 40); }
static void be_compare(as *a, int x, int y, int rel, int sense, label *l) {
    fcmpu(a, V(x), V(y));
    switch (rel) {
    case REL_LT: bc(a, 0, sense, l); return;
    case REL_GT: bc(a, 1, sense, l); return;
    case REL_LE: word(a, 19u << 26 | 2u << 21 | 0u << 16 | 2u << 11 | 449u << 1); bc(a, 2, sense, l); return;
    case REL_GE: word(a, 19u << 26 | 2u << 21 | 1u << 16 | 2u << 11 | 449u << 1); bc(a, 2, sense, l); return;
    default: bc(a, 2, sense, l); return;
    }
}
static void be_truthy(as *a, int d, int sense, label *l) {
    fcmpu(a, V(d), 29);
    word(a, 19u << 26 | 2u << 21 | 0u << 16 | 1u << 11 | 449u << 1);
    bc(a, 2, sense, l);
}
static void call_address(as *a, uintptr_t fn) { address(a, 12, (uint32_t)fn); word(a, 0x7D8903A6u); word(a, 0x4E800421u); }
static void be_call(as *a, double (*fn)(double, double), int d) {
    fmr(a, 1, V(d)); fmr(a, 2, V(d + 1));
    call_address(a, (uintptr_t)fn);
    fmr(a, V(d), 1);
}
static void to_int(as *a, int r, int freg) { aform(a, 0, 0, freg, 0, 15); stfd(a, 0, 16, 1); lwz(a, r, 20, 1); }
static void if_limited(as *a, int r, label *l) {
    dform(a, 27, r, 6, 0x8000); addi(a, 6, 6, 1);
    dform(a, 10, 0, 6, 1); bc(a, 1, 0, l);
}
static void from_int(as *a, int freg, int r, int is_unsigned) {
    if (!is_unsigned) { dform(a, 27, r, 0, 0x8000); stw(a, 0, 12, 1); } else stw(a, r, 12, 1);
    lis(a, 0, 0x4330); stw(a, 0, 8, 1); lfd(a, freg, 8, 1);
    fsub(a, freg, freg, is_unsigned ? 30 : 31);
}
static void shift_left(as *a, int d, int s, int n) { word(a, 21u << 26 | (uint32_t)s << 21 | (uint32_t)d << 16 | (uint32_t)n << 11 | (uint32_t)(31 - n) << 1); }
static void be_bitop(as *a, int op, int d) {
    label slow = { 0 }, done = { 0 };
    to_int(a, 3, V(d)); if_limited(a, 3, &slow);
    if (op != OP_BNOT) { to_int(a, 4, V(d + 1)); if_limited(a, 4, &slow); }
    if (op == OP_SHL || op == OP_SHR || op == OP_USHR) word(a, 21u << 26 | 4u << 21 | 4u << 16 | 27u << 6 | 31u << 1);
    double (*h)(double, double) = h_bnot;
    switch (op) {
    case OP_AND: xform(a, 3, 3, 4, 28); h = h_and; break;
    case OP_OR: xform(a, 3, 3, 4, 444); h = h_or; break;
    case OP_XOR: xform(a, 3, 3, 4, 316); h = h_xor; break;
    case OP_SHL: xform(a, 3, 3, 4, 24); h = h_shl; break;
    case OP_SHR: xform(a, 3, 3, 4, 792); h = h_shr; break;
    case OP_USHR: xform(a, 3, 3, 4, 536); h = h_ushr; break;
    default: xform(a, 3, 3, 3, 124); break;
    }
    from_int(a, V(d), 3, op == OP_USHR);
    be_jump(a, &done); be_place(a, &slow); be_call(a, h, d); be_place(a, &done);
}
static void be_index(as *a, int ai, int d, label *out) {
    to_int(a, 4, V(d));
    from_int(a, 0, 4, 0); fcmpu(a, 0, V(d)); bc(a, 2, 0, out);
    size_t at = offsetof(jitctx, a) + (size_t)ai * sizeof(((jitctx *)0)->a[0]);
    lwz(a, 0, (int)(at + offsetof(jitctx, a[0].len) - offsetof(jitctx, a[0]) + 4), 29);
    xform(a, 0, 4, 0, 32); bc(a, 0, 0, out);
    lwz(a, 5, (int)(at + offsetof(jitctx, a[0].data) - offsetof(jitctx, a[0])), 29);
}
static int scaled(as *a, int kind) {
    int size = kind == EL_F64 || kind == EL_NUMS ? 3 : kind == EL_F32 || kind == EL_I32 || kind == EL_U32 ? 2 : kind == EL_I16 || kind == EL_U16 ? 1 : 0;
    if (!size) return 4;
    shift_left(a, 6, 4, size); return 6;
}
static void be_load(as *a, int kind, int d) {
    int ix = scaled(a, kind);
    switch (kind) {
    case EL_F64: case EL_NUMS: xform(a, V(d), 5, ix, 599); return;
    case EL_F32: xform(a, V(d), 5, ix, 535); return;
    case EL_I32: case EL_U32: xform(a, 3, 5, ix, 23); break;
    case EL_I16: xform(a, 3, 5, ix, 343); break;
    case EL_U16: xform(a, 3, 5, ix, 279); break;
    case EL_I8: xform(a, 3, 5, ix, 87); xform(a, 3, 3, 0, 954); break;
    default: xform(a, 3, 5, ix, 87); break;
    }
    from_int(a, V(d), 3, kind == EL_U32);
}
static void be_store_prepare(as *a, int kind, int v) {
    if (kind == EL_F64) fmr(a, 13, V(v));
    else if (kind == EL_F32) aform(a, 13, 0, V(v), 0, 12);
    else if (kind == EL_U8C) {
        label low = { 0 }, high = { 0 };
        fmr(a, 13, V(v));
        fcmpu(a, 13, 29); bc(a, 1, 1, &low); fmr(a, 13, 29); be_place(a, &low);
        load_constant(a, 0, 255.0); fcmpu(a, 13, 0); bc(a, 1, 0, &high); fmr(a, 13, 0); be_place(a, &high);
        aform(a, 0, 0, 13, 0, 14); stfd(a, 0, 16, 1); lwz(a, 7, 20, 1);
    } else {
        label slow = { 0 }, done = { 0 };
        to_int(a, 7, V(v)); if_limited(a, 7, &slow); be_jump(a, &done);
        be_place(a, &slow);
        fmr(a, 1, V(v)); fmr(a, 2, V(v)); call_address(a, (uintptr_t)h_toint); to_int(a, 7, 1);
        be_place(a, &done);
    }
}
static void be_store(as *a, int kind) {
    int ix = scaled(a, kind);
    switch (kind) {
    case EL_F64: xform(a, 13, 5, ix, 727); return;
    case EL_F32: xform(a, 13, 5, ix, 663); return;
    case EL_I32: case EL_U32: xform(a, 7, 5, ix, 151); return;
    case EL_I16: case EL_U16: xform(a, 7, 5, ix, 407); return;
    default: xform(a, 7, 5, ix, 215); return;
    }
}
static void saved_registers(as *a, int restore) {
    for (int r = 28; r <= 31; r++) if (restore) lwz(a, r, 24 + (r - 28) * 4, 1); else stw(a, r, 24 + (r - 28) * 4, 1);
    for (int f = 14; f <= 31; f++) if (restore) lfd(a, f, 40 + (f - 14) * 8, 1); else stfd(a, f, 40 + (f - 14) * 8, 1);
}
static void be_prologue(as *a) {
    dform(a, 37, 1, 1, -FRAME);
    word(a, 0x7C0802A6u); stw(a, 0, FRAME + 4, 1);
    saved_registers(a, 0);
    mr(a, 31, 3); mr(a, 30, 4); mr(a, 29, 5);
    word(a, 0x48000005u); a->pbase = a->n; word(a, 0x7F8802A6u);
    load_constant(a, 29, 0.0); load_constant(a, 30, 4503599627370496.0); load_constant(a, 31, 4503601774854144.0);
}
static void be_finish(as *a) {
    if (a->bad) return;
    while (a->n & 7) word(a, 0x60000000u);
    uint32_t at = a->n;
    for (int k = 0; k < a->npool; k++) { uint32_t w[2]; memcpy(w, &a->pool[k], 8); word(a, w[0]); word(a, w[1]); }
    if (a->bad) return;
    for (int i = 0; i < a->npfix; i++) {
        uint32_t disp = at + 8u * a->pfix[i].k - a->pbase, w;
        if (disp > 32767) { a->bad = 1; return; }
        memcpy(&w, a->c + a->pfix[i].at, 4); w |= disp; memcpy(a->c + a->pfix[i].at, &w, 4);
    }
}
static void be_if_no_budget(as *a, label *l) { dform(a, 11, 0, 30, 0); bc(a, 2, 1, l); }
static void be_loop_back(as *a, uint32_t target) { addi(a, 30, 30, -1); dform(a, 11, 0, 30, 0); uint32_t at = a->n; word(a, 16u << 26 | 4u << 21 | 2u << 16); if (!a->bad) be_patch(a, at, target); }
static void be_budget(as *a) {
    label go_on = { 0 };
    addi(a, 30, 30, -1); dform(a, 11, 0, 30, 0); bc(a, 2, 0, &go_on);
    mr(a, 3, 29); call_address(a, (uintptr_t)h_more);
    mr(a, 30, 4); dform(a, 11, 0, 30, 0); bc(a, 2, 1, &a->halt);
    be_place(a, &go_on);
}
static void be_exit(as *a, uint64_t flag, int with_budget) {
    if (with_budget) mr(a, 4, 30); else li(a, 4, 0);
    lis(a, 3, (int)(flag >> 48));
    saved_registers(a, 1);
    lwz(a, 0, FRAME + 4, 1); word(a, 0x7C0803A6u); addi(a, 1, 1, FRAME); word(a, 0x4E800020u);
}
#define SCRATCH 0
#define CACHE0 MAX_DEPTH
#define NCACHE 6
