static void byte(as *a, uint8_t b) { if (a->n >= MAX_CODE) { a->bad = 1; return; } a->c[a->n++] = b; }
static void bytes(as *a, const char *s, int n) { for (int i = 0; i < n; i++) byte(a, (uint8_t)s[i]); }
#define B(a, s) bytes(a, s, (int)sizeof(s) - 1)
static void imm32(as *a, uint32_t v) { for (int i = 0; i < 4; i++) byte(a, (uint8_t)(v >> (8 * i))); }
static void imm64(as *a, uint64_t v) { for (int i = 0; i < 8; i++) byte(a, (uint8_t)(v >> (8 * i))); }
static void sse(as *a, uint8_t prefix, uint8_t op, int reg, int rm) {
    byte(a, prefix); if (reg > 7 || rm > 7) byte(a, (uint8_t)(0x40 | (reg > 7 ? 4 : 0) | (rm > 7 ? 1 : 0)));
    byte(a, 0x0f); byte(a, op); byte(a, (uint8_t)(0xc0 | (reg & 7) << 3 | (rm & 7)));
}
static void be_mov(as *a, int dst, int src) {
    if (dst == src) return;
    if (dst > 7 || src > 7) byte(a, (uint8_t)(0x40 | (dst > 7 ? 4 : 0) | (src > 7 ? 1 : 0)));
    byte(a, 0x0f); byte(a, 0x28); byte(a, (uint8_t)(0xc0 | (dst & 7) << 3 | (src & 7)));
}
static void movm(as *a, int store, int reg, int rsp, uint32_t disp) {
    byte(a, 0xf2); if (reg > 7) byte(a, 0x44); byte(a, 0x0f); byte(a, store ? 0x11 : 0x10);
    byte(a, (uint8_t)(0x80 | (reg & 7) << 3 | (rsp ? 4 : 3))); if (rsp) byte(a, 0x24); imm32(a, disp);
}
static void be_load_mem(as *a, int reg, int slot) { movm(a, 0, reg, 0, (uint32_t)slot * 8); }
static void be_store_mem(as *a, int slot, int reg) { movm(a, 1, reg, 0, (uint32_t)slot * 8); }
static void be_const(as *a, int reg, double v) {
    uint64_t u; memcpy(&u, &v, 8); B(a, "\x48\xb8"); imm64(a, u);
    byte(a, 0x66); byte(a, (uint8_t)(0x48 | (reg > 7 ? 4 : 0))); byte(a, 0x0f); byte(a, 0x6e); byte(a, (uint8_t)(0xc0 | (reg & 7) << 3));
}
static void jcc(as *a, int cc, label *l) {
    if (cc) { byte(a, 0x0f); byte(a, (uint8_t)cc); } else byte(a, 0xe9);
    add_fixup(a, l); imm32(a, 0);
}
static void be_patch(as *a, uint32_t at, uint32_t target) { uint32_t rel = target - (at + 4); for (int i = 0; i < 4; i++) a->c[at + i] = (uint8_t)(rel >> (8 * i)); }
static void be_jump(as *a, label *l) { jcc(a, 0, l); }
static void be_jump_back(as *a, uint32_t target) { byte(a, 0xe9); imm32(a, 0); if (!a->bad) be_patch(a, a->n - 4, target); }
static void be_call(as *a, double (*fn)(double, double), int d) {
    for (int k = 0; k < d; k++) movm(a, 1, k, 1, (uint32_t)k * 8);
    cache_flush(a);
    be_mov(a, 0, d); be_mov(a, 1, d + 1);
    B(a, "\x48\xb8"); imm64(a, (uint64_t)(uintptr_t)fn); B(a, "\xff\xd0");
    be_mov(a, d, 0);
    cache_reload(a);
    for (int k = 0; k < d; k++) movm(a, 0, k, 1, (uint32_t)k * 8);
}
static void be_bitop(as *a, int op, int d) {
    label slow = { 0 }, done = { 0 };
    byte(a, 0xf2); byte(a, (uint8_t)(0x48 | (d > 7 ? 1 : 0))); B(a, "\x0f\x2c"); byte(a, (uint8_t)(0xc0 | (d & 7)));
    B(a, "\x48\x83\xf8\x01"); jcc(a, 0x80, &slow);
    if (op != OP_BNOT) {
        int e = d + 1; byte(a, 0xf2); byte(a, (uint8_t)(0x48 | (e > 7 ? 1 : 0))); B(a, "\x0f\x2c"); byte(a, (uint8_t)(0xc8 | (e & 7)));
        B(a, "\x48\x83\xf9\x01"); jcc(a, 0x80, &slow);
    }
    double (*h)(double, double) = h_bnot;
    switch (op) {
    case OP_AND: B(a, "\x21\xc8"); h = h_and; break;
    case OP_OR: B(a, "\x09\xc8"); h = h_or; break;
    case OP_XOR: B(a, "\x31\xc8"); h = h_xor; break;
    case OP_SHL: B(a, "\xd3\xe0"); h = h_shl; break;
    case OP_SHR: B(a, "\xd3\xf8"); h = h_shr; break;
    case OP_USHR: B(a, "\xd3\xe8"); h = h_ushr; break;
    default: B(a, "\xf7\xd0"); break;
    }
    byte(a, 0xf2); if (op == OP_USHR) byte(a, (uint8_t)(0x48 | (d > 7 ? 4 : 0))); else if (d > 7) byte(a, 0x44);
    B(a, "\x0f\x2a"); byte(a, (uint8_t)(0xc0 | (d & 7) << 3));
    be_jump(a, &done); be_place(a, &slow); be_call(a, h, d); be_place(a, &done);
}
static void be_add(as *a, int dst, int src_) { sse(a, 0xf2, 0x58, dst, src_); }
static void be_sub(as *a, int dst, int src_) { sse(a, 0xf2, 0x5c, dst, src_); }
static void be_mul(as *a, int dst, int src_) { sse(a, 0xf2, 0x59, dst, src_); }
static void be_div(as *a, int dst, int src_) { sse(a, 0xf2, 0x5e, dst, src_); }
static void be_neg(as *a, int d) { be_const(a, 15, -0.0); sse(a, 0x66, 0x57, d, 15); }
static void be_compare(as *a, int x, int y, int rel, int sense, label *l) {
    switch (rel) {
    case REL_LT: sse(a, 0x66, 0x2e, y, x); jcc(a, sense ? 0x87 : 0x86, l); return;
    case REL_GT: sse(a, 0x66, 0x2e, x, y); jcc(a, sense ? 0x87 : 0x86, l); return;
    case REL_LE: sse(a, 0x66, 0x2e, y, x); jcc(a, sense ? 0x83 : 0x82, l); return;
    case REL_GE: sse(a, 0x66, 0x2e, x, y); jcc(a, sense ? 0x83 : 0x82, l); return;
    default:
        sse(a, 0x66, 0x2e, x, y);
        if (sense) { label skip = { 0 }; jcc(a, 0x8a, &skip); jcc(a, 0x84, l); be_place(a, &skip); }
        else { jcc(a, 0x8a, l); jcc(a, 0x85, l); }
    }
}
static void be_truthy(as *a, int d, int sense, label *l) {
    sse(a, 0x66, 0x57, 15, 15); sse(a, 0x66, 0x2e, d, 15);
    jcc(a, sense ? 0x85 : 0x84, l);
}
static void be_index(as *a, int ai, int d, label *out) {
    byte(a, 0xf2); byte(a, (uint8_t)(0x48 | (d > 7 ? 1 : 0))); B(a, "\x0f\x2c"); byte(a, (uint8_t)(0xc0 | (d & 7)));
    byte(a, 0xf2); B(a, "\x4c\x0f\x2a\xf8");
    sse(a, 0x66, 0x2e, 15, d); jcc(a, 0x8a, out); jcc(a, 0x85, out);
    B(a, "\x49\x8b\x8d"); imm32(a, (uint32_t)(offsetof(jitctx, a) + (size_t)ai * 16 + 8));
    B(a, "\x48\x39\xc8"); jcc(a, 0x83, out);
    B(a, "\x49\x8b\x8d"); imm32(a, (uint32_t)(offsetof(jitctx, a) + (size_t)ai * 16));
}
static void be_load(as *a, int kind, int d) {
    uint8_t rexr = d > 7 ? 0x44 : 0;
    switch (kind) {
    case EL_F64: case EL_NUMS: byte(a, 0xf2); if (rexr) byte(a, rexr); B(a, "\x0f\x10"); byte(a, (uint8_t)(0x04 | (d & 7) << 3)); byte(a, 0xc1); return;
    case EL_F32: byte(a, 0xf3); if (rexr) byte(a, rexr); B(a, "\x0f\x5a"); byte(a, (uint8_t)(0x04 | (d & 7) << 3)); byte(a, 0x81); return;
    case EL_I32: B(a, "\x48\x63\x04\x81"); break;
    case EL_U32: B(a, "\x8b\x04\x81"); break;
    case EL_I16: B(a, "\x48\x0f\xbf\x04\x41"); break;
    case EL_U16: B(a, "\x0f\xb7\x04\x41"); break;
    case EL_I8: B(a, "\x48\x0f\xbe\x04\x01"); break;
    default: B(a, "\x0f\xb6\x04\x01"); break;
    }
    byte(a, 0xf2); byte(a, (uint8_t)(0x48 | (d > 7 ? 4 : 0))); B(a, "\x0f\x2a"); byte(a, (uint8_t)(0xc0 | (d & 7) << 3));
}
static void be_store_prepare(as *a, int kind, int v) {
    be_mov(a, 14, v);
    if (kind == EL_U8C) { sse(a, 0x66, 0x57, 15, 15); sse(a, 0xf2, 0x5f, 14, 15); be_const(a, 15, 255.0); sse(a, 0xf2, 0x5d, 14, 15); }
    else if (kind < EL_F32) {
        label fits = { 0 };
        B(a, "\xf2\x49\x0f\x2c\xd6");
        B(a, "\x48\x83\xfa\x01"); jcc(a, 0x81, &fits);
        for (int k = 0; k <= v && k < MAX_DEPTH; k++) movm(a, 1, k, 1, (uint32_t)k * 8);
        cache_flush(a);
        be_mov(a, 0, 14);
        B(a, "\x48\xb8"); imm64(a, (uint64_t)(uintptr_t)h_toint); B(a, "\xff\xd0");
        be_mov(a, 14, 0);
        cache_reload(a);
        for (int k = 0; k <= v && k < MAX_DEPTH; k++) movm(a, 0, k, 1, (uint32_t)k * 8);
        be_place(a, &fits);
    }
}
static void be_store(as *a, int kind) {
    switch (kind) {
    case EL_F64: B(a, "\xf2\x44\x0f\x11\x34\xc1"); break;
    case EL_F32: B(a, "\xf2\x45\x0f\x5a\xfe\xf3\x44\x0f\x11\x3c\x81"); break;
    case EL_U8C: B(a, "\xf2\x49\x0f\x2d\xd6\x88\x14\x01"); break;
    default:
        B(a, "\xf2\x49\x0f\x2c\xd6");
        if (kind == EL_I32 || kind == EL_U32) B(a, "\x89\x14\x81");
        else if (kind == EL_I16 || kind == EL_U16) B(a, "\x66\x89\x14\x41");
        else B(a, "\x88\x14\x01");
    }
}
static void be_prologue(as *a) {
    B(a, "\x53\x41\x54\x41\x55\x48\x81\xec\x80\x00\x00\x00");
    B(a, "\x48\x89\xfb\x41\x89\xf4\x49\x89\xd5");
}
static void be_if_no_budget(as *a, label *l) { B(a, "\x4d\x85\xe4"); jcc(a, 0x84, l); }
static void be_loop_back(as *a, uint32_t target) { B(a, "\x49\xff\xcc\x0f\x85"); imm32(a, 0); if (!a->bad) be_patch(a, a->n - 4, target); }
static void be_budget(as *a) {
    label go_on = { 0 };
    B(a, "\x49\xff\xcc"); jcc(a, 0x85, &go_on);
    cache_flush(a);
    B(a, "\x4c\x89\xef\x48\xb8"); imm64(a, (uint64_t)(uintptr_t)h_more); B(a, "\xff\xd0");
    B(a, "\x49\x89\xc4"); cache_reload(a); B(a, "\x48\x85\xc0"); jcc(a, 0x84, &a->halt);
    be_place(a, &go_on);
}
static void be_exit(as *a, uint64_t flag, int with_budget) {
    if (with_budget) B(a, "\x4c\x89\xe0"); else B(a, "\x31\xc0");
    if (flag) { B(a, "\x48\xba"); imm64(a, flag); B(a, "\x48\x09\xd0"); }
    B(a, "\x48\x81\xc4\x80\x00\x00\x00\x41\x5d\x41\x5c\x5b\xc3");
}
#define SCRATCH 0
#define CACHE0 MAX_DEPTH
#define NCACHE 5
static void be_finish(as *a) { (void)a; }
