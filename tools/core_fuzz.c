#include "../core/ds.h"
#include "../core/mem.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#ifndef FUZZ_ITERATIONS
#define FUZZ_ITERATIONS 1000000u
#endif

static uint32_t rng_state = 0x9e3779b9u;
static uint32_t rng(void) {
    uint32_t x = rng_state;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    rng_state = x;
    return x;
}

int main(int argc, char **argv) {
    uint32_t iterations = argc > 1 ? (uint32_t)strtoul(argv[1], 0, 10) : FUZZ_ITERATIONS;
    pool po; pool_init(&po, MEM_CORE, 16);
    slab sl; slab_init(&sl, MEM_DOM, 16);
    u32map mp; u32map_init(&mp, MEM_CORE);
    bitset bs; bitset_init(&bs, MEM_CORE);
    strbuf sb; strbuf_init(&sb, MEM_PARSE);
    atoms at; if (!atoms_init(&at, MEM_PARSE)) return 2;
    uint32_t po_ids[256] = {0}, sl_ids[256] = {0};

    for (uint32_t n = 0; n < iterations; n++) {
        uint32_t slot = rng() & 255u;
        switch (rng() & 7u) {
        case 0:
            if (!po_ids[slot]) po_ids[slot] = pool_alloc(&po);
            else pool_release(&po, po_ids[slot]);
            break;
        case 1:
            if (!sl_ids[slot]) sl_ids[slot] = slab_alloc(&sl);
            else slab_release(&sl, sl_ids[slot]);
            break;
        case 2:
            if (po_ids[slot]) pool_release(&po, po_ids[slot]);
            po_ids[slot] = 0;
            break;
        case 3:
            if (sl_ids[slot]) slab_release(&sl, sl_ids[slot]);
            sl_ids[slot] = 0;
            break;
        case 4: {
            uint32_t key = (rng() & 0xfffffffeu) | 1u;
            u32map_put(&mp, key, key ^ (n + 1u));
            uint32_t val;
            if (!u32map_get(&mp, key, &val)) return 3;
            break;
        }
        case 5:
            bitset_set(&bs, rng() & 1023u);
            bitset_clear(&bs, rng() & 1023u);
            if (!bitset_resize(&bs, rng() & 2047u)) return 4;
            break;
        case 6:
            if (rng() & 1u) strbuf_append_cstr(&sb, "x");
            else strbuf_truncate(&sb, rng() % (sb.len + 1u));
            break;
        case 7: {
            char buf[24];
            uint32_t len = (uint32_t)snprintf(buf, sizeof buf, "atom-%u", rng() & 4095u);
            atom_intern(&at, buf, len);
            break;
        }
        }
    }

    for (uint32_t i = 0; i < 256; i++) {
        if (po_ids[i]) pool_release(&po, po_ids[i]);
        if (sl_ids[i]) slab_release(&sl, sl_ids[i]);
    }
    slab_free(&sl); pool_free(&po); u32map_free(&mp);
    bitset_free(&bs); strbuf_free(&sb); atoms_free(&at);
    if (mem_total() != 0) return 5;
    printf("core-fuzz iterations=%u ok\n", iterations);
    return 0;
}
