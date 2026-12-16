#define FRAME 112
#define R(r) (16 + (r))
#define X_VARS 19
#define X_BUDGET 20
#define X_CTX 21
static void word(as *a, uint32_t w) {
    if (a->n + 4 > MAX_CODE) { a->bad = 1; return; }
    memcpy(a->c + a->n, &w, 4); a->n += 4;
}
static void mov_imm(as *a, int rd, uint64_t v) {
    word(a, 0xD2800000u | (uint32_t)(v & 0xffff) << 5 | (uint32_t)rd);
    for (int s = 1; s < 4; s++) { uint32_t h = (uint32_t)(v >> (16 * s)) & 0xffff; if (h) word(a, 0xF2800000u | (uint32_t)s << 21 | h << 5 | (uint32_t)rd); }
}
static void fmov(as *a, int d, int s) { word(a, 0x1E604000u | (uint32_t)s << 5 | (uint32_t)d); }
static void fop(as *a, uint32_t op, int d, int n, int m) { word(a, op | (uint32_t)m << 16 | (uint32_t)n << 5 | (uint32_t)d); }
static void ldr_d(as *a, int d, int base, int off) { word(a, 0xFD400000u | (uint32_t)(off / 8) << 10 | (uint32_t)base << 5 | (uint32_t)d); }
static void str_d(as *a, int d, int base, int off) { word(a, 0xFD000000u | (uint32_t)(off / 8) << 10 | (uint32_t)base << 5 | (uint32_t)d); }
static void ldr_x(as *a, int r, int base, int off) { word(a, 0xF9400000u | (uint32_t)(off / 8) << 10 | (uint32_t)base << 5 | (uint32_t)r); }
static void fcmp(as *a, int n, int m) { word(a, 0x1E602000u | (uint32_t)m << 16 | (uint32_t)n << 5); }

static void be_patch(as *a, uint32_t at, uint32_t target) {
    uint32_t w; int32_t rel = (int32_t)(target - at) / 4; memcpy(&w, a->c + at, 4);
    if ((w & 0xFC000000u) == 0x14000000u) w = (w & 0xFC000000u) | ((uint32_t)rel & 0x03ffffffu);
    else w = (w & 0xFF00001Fu) | (((uint32_t)rel & 0x7ffffu) << 5);
    memcpy(a->c + at, &w, 4);
}
static void be_jump(as *a, label *l) { add_fixup(a, l); word(a, 0x14000000u); }
static void be_jump_back(as *a, uint32_t target) { uint32_t at = a->n; word(a, 0x14000000u); if (!a->bad) be_patch(a, at, target); }
enum { C_EQ = 0, C_NE = 1, C_HS = 2, C_MI = 4, C_PL = 5, C_VS = 6, C_HI = 8, C_LS = 9, C_GE = 10, C_LT = 11, C_GT = 12, C_LE = 13 };
static void bcond(as *a, int cond, label *l) { add_fixup(a, l); word(a, 0x54000000u | (uint32_t)cond); }

static void be_mov(as *a, int d, int s) { if (d != s) fmov(a, R(d), R(s)); }
static void be_load_mem(as *a, int reg, int slot) { ldr_d(a, R(reg), X_VARS, slot * 8); }
static void be_store_mem(as *a, int slot, int reg) { str_d(a, R(reg), X_VARS, slot * 8); }
static void be_const(as *a, int reg, double v) { uint64_t u; memcpy(&u, &v, 8); mov_imm(a, 9, u); word(a, 0x9E670000u | 9u << 5 | (uint32_t)R(reg)); }
static void be_add(as *a, int d, int s) { fop(a, 0x1E602800u, R(d), R(d), R(s)); }
static void be_sub(as *a, int d, int s) { fop(a, 0x1E603800u, R(d), R(d), R(s)); }
static void be_mul(as *a, int d, int s) { fop(a, 0x1E600800u, R(d), R(d), R(s)); }
static void be_div(as *a, int d, int s) { fop(a, 0x1E601800u, R(d), R(d), R(s)); }
static void be_neg(as *a, int d) { word(a, 0x1E614000u | (uint32_t)R(d) << 5 | (uint32_t)R(d)); }
static void call_fn(as *a, uintptr_t fn) { mov_imm(a, 9, (uint64_t)fn); word(a, 0xD63F0120u); }
static void spill(as *a, int n, int restore) { for (int k = 0; k < n && k < MAX_DEPTH; k++) { if (restore) ldr_d(a, R(k), 31, k * 8); else str_d(a, R(k), 31, k * 8); } }
static void be_call(as *a, double (*fn)(double, double), int d) {
    spill(a, d, 0);
    cache_flush(a);
    fmov(a, 0, R(d)); fmov(a, 1, R(d + 1));
    call_fn(a, (uintptr_t)fn);
    fmov(a, R(d), 0);
    cache_reload(a);
    spill(a, d, 1);
}
static void sat_check(as *a, int xr, label *slow) {
    word(a, 0xD2F00009u);
    word(a, 0xAA2903EAu);
    word(a, 0xEB09001Fu | (uint32_t)xr << 5);
    word(a, 0xFA400000u | 10u << 16 | 1u << 12 | (uint32_t)xr << 5 | 4u);
    bcond(a, C_EQ, slow);
}
static void be_bitop(as *a, int op, int d) {
    label slow = { 0 }, done = { 0 };
    word(a, 0x9E780000u | (uint32_t)R(d) << 5); sat_check(a, 0, &slow);
    if (op != OP_BNOT) { word(a, 0x9E780000u | (uint32_t)R(d + 1) << 5 | 1u); sat_check(a, 1, &slow); }
    double (*h)(double, double) = h_bnot;
    switch (op) {
    case OP_AND: word(a, 0x0A010000u); h = h_and; break;
    case OP_OR: word(a, 0x2A010000u); h = h_or; break;
    case OP_XOR: word(a, 0x4A010000u); h = h_xor; break;
    case OP_SHL: word(a, 0x1AC12000u); h = h_shl; break;
    case OP_SHR: word(a, 0x1AC12800u); h = h_shr; break;
    case OP_USHR: word(a, 0x1AC12400u); h = h_ushr; break;
    default: word(a, 0x2A2003E0u); break;
    }
    word(a, (op == OP_USHR ? 0x1E630000u : 0x1E620000u) | (uint32_t)R(d));
    be_jump(a, &done); be_place(a, &slow); be_call(a, h, d); be_place(a, &done);
}
static void be_compare(as *a, int x, int y, int rel, int sense, label *l) {
    fcmp(a, R(x), R(y));
    switch (rel) {
    case REL_LT: bcond(a, sense ? C_MI : C_PL, l); return;
    case REL_GT: bcond(a, sense ? C_GT : C_LE, l); return;
    case REL_LE: bcond(a, sense ? C_LS : C_HI, l); return;
    case REL_GE: bcond(a, sense ? C_GE : C_LT, l); return;
    default: bcond(a, sense ? C_EQ : C_NE, l); return;
    }
}
static void be_truthy(as *a, int d, int sense, label *l) {
    label skip = { 0 };
    word(a, 0x1E602008u | (uint32_t)R(d) << 5);
    if (sense) { bcond(a, C_VS, &skip); bcond(a, C_NE, l); be_place(a, &skip); }
    else { bcond(a, C_VS, l); bcond(a, C_EQ, l); }
}
static void be_index(as *a, int ai, int d, label *out) {
    word(a, 0x9E780000u | (uint32_t)R(d) << 5 | 3u);
    word(a, 0x9E620000u | 3u << 5 | 3u);
    fcmp(a, 3, R(d)); bcond(a, C_VS, out); bcond(a, C_NE, out);
    size_t at = offsetof(jitctx, a) + (size_t)ai * 16;
    ldr_x(a, 5, X_CTX, (int)at + 8);
    word(a, 0xEB05007Fu | 3u << 5);
    bcond(a, C_HS, out);
    ldr_x(a, 4, X_CTX, (int)at);
}
static void be_load(as *a, int kind, int d) {
    switch (kind) {
    case EL_F64: case EL_NUMS: word(a, 0xFC607800u | 3u << 16 | 4u << 5 | (uint32_t)R(d)); return;
    case EL_F32: word(a, 0xBC607800u | 3u << 16 | 4u << 5 | 3u); word(a, 0x1E22C000u | 3u << 5 | (uint32_t)R(d)); return;
    case EL_I32: word(a, 0xB8A07800u | 3u << 16 | 4u << 5 | 5u); break;
    case EL_U32: word(a, 0xB8607800u | 3u << 16 | 4u << 5 | 5u); break;
    case EL_I16: word(a, 0x78A07800u | 3u << 16 | 4u << 5 | 5u); break;
    case EL_U16: word(a, 0x78607800u | 3u << 16 | 4u << 5 | 5u); break;
    case EL_I8: word(a, 0x38A06800u | 3u << 16 | 4u << 5 | 5u); break;
    default: word(a, 0x38606800u | 3u << 16 | 4u << 5 | 5u); break;
    }
    word(a, 0x9E620000u | 5u << 5 | (uint32_t)R(d));
}
static void be_store_prepare(as *a, int kind, int v) {
    fmov(a, 1, R(v));
    if (kind == EL_U8C) {
        word(a, 0x9E6703E2u);
        fop(a, 0x1E606800u, 1, 1, 2);
        mov_imm(a, 9, 0x406fe00000000000ull); word(a, 0x9E670000u | 9u << 5 | 2u);
        fop(a, 0x1E607800u, 1, 1, 2);
    } else if (kind < EL_F32) {
        label fits = { 0 }, bad = { 0 };
        word(a, 0x9E780000u | 1u << 5 | 5u);
        word(a, 0xD2F00009u); word(a, 0xAA2903EAu);
        word(a, 0xEB09001Fu | 5u << 5);
        word(a, 0xFA400000u | 10u << 16 | 1u << 12 | 5u << 5 | 4u);
        bcond(a, C_NE, &fits);
        be_place(a, &bad);
        spill(a, v + 1, 0);
        cache_flush(a);
        fmov(a, 0, 1);
        call_fn(a, (uintptr_t)h_toint);
        fmov(a, 1, 0);
        cache_reload(a);
        spill(a, v + 1, 1);
        be_place(a, &fits);
    }
}
static void be_store(as *a, int kind) {
    switch (kind) {
    case EL_F64: word(a, 0xFC207800u | 3u << 16 | 4u << 5 | 1u); return;
    case EL_F32: word(a, 0x1E624000u | 1u << 5 | 2u); word(a, 0xBC207800u | 3u << 16 | 4u << 5 | 2u); return;
    case EL_U8C: word(a, 0x9E600000u | 1u << 5 | 5u); word(a, 0x38206800u | 3u << 16 | 4u << 5 | 5u); return;
    default: word(a, 0x9E780000u | 1u << 5 | 5u);
    }
    if (kind == EL_I32 || kind == EL_U32) word(a, 0xB8207800u | 3u << 16 | 4u << 5 | 5u);
    else if (kind == EL_I16 || kind == EL_U16) word(a, 0x78207800u | 3u << 16 | 4u << 5 | 5u);
    else word(a, 0x38206800u | 3u << 16 | 4u << 5 | 5u);
}
static void be_prologue(as *a) {
    word(a, 0xD10003FFu | (uint32_t)FRAME << 10);
    word(a, 0xA9000000u | (uint32_t)(80 / 8) << 15 | 20u << 10 | 31u << 5 | 19u);
    word(a, 0xA9000000u | (uint32_t)(96 / 8) << 15 | 30u << 10 | 31u << 5 | 21u);
    word(a, 0xAA0003F3u);
    word(a, 0x2A0103F4u);
    word(a, 0xAA0203F5u);
}
static void be_finish(as *a) { (void)a; }
static void be_if_no_budget(as *a, label *l) { add_fixup(a, l); word(a, 0xB4000000u | (uint32_t)X_BUDGET); }
static void be_loop_back(as *a, uint32_t target) { word(a, 0xF1000400u | (uint32_t)X_BUDGET << 5 | (uint32_t)X_BUDGET); uint32_t at = a->n; word(a, 0x54000001u); if (!a->bad) be_patch(a, at, target); }
static void be_budget(as *a) {
    label go_on = { 0 };
    word(a, 0xF1000400u | (uint32_t)X_BUDGET << 5 | (uint32_t)X_BUDGET); bcond(a, C_NE, &go_on);
    cache_flush(a);
    word(a, 0xAA1503E0u);
    call_fn(a, (uintptr_t)h_more);
    word(a, 0xAA0003F4u);
    cache_reload(a);
    add_fixup(a, &a->halt); word(a, 0xB4000000u);
    be_place(a, &go_on);
}
static void be_exit(as *a, uint64_t flag, int with_budget) {
    if (with_budget) word(a, 0xAA1403E0u); else word(a, 0xD2800000u);
    if (flag) { word(a, 0xD2E00001u | (uint32_t)(flag >> 48) << 5); word(a, 0xAA010000u); }
    word(a, 0xA9400000u | (uint32_t)(80 / 8) << 15 | 31u << 5 | 19u | 20u << 10);
    word(a, 0xA9400000u | (uint32_t)(96 / 8) << 15 | 31u << 5 | 21u | 30u << 10);
    word(a, 0x910003FFu | (uint32_t)FRAME << 10);
    word(a, 0xD65F03C0u);
}
#define SCRATCH 0
#define CACHE0 MAX_DEPTH
#define NCACHE 6
