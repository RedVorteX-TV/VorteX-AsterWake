// The page table of raw global memory (DM_VK_RAWPAGE; vka_draw.c gmem_map puts it after the pool table, vka_spvpatch.c vka_spv_rawpage's loads read it; t_android_gmem_pages):
// a guest address's device address in two table reads that depend on each other, with no search. In 32-bit words from its head:
//   0 the directory's mask, 1 the window step K, 2-3 the zero page's device address (where an access in no pool reads: it gives 0, as the pool table's helpers do)
//   4 the directory: mask + 1 entries of four words for 2 MiB chunks, at (chunk + (chunk >> 16) x K) & mask: the chunk (~0: none), its pages' place (a word of the whole buffer), the page
//     mask, the offset mask. A chunk one pool holds whole has one page: its device address, page mask 0, offset mask 2 MiB - 1; any other has 512 of 4 KiB
//   then the pages, two words each: the device address of the page, the zero page's for a page no pool holds
// The directory is doubled until no two chunks share an entry (at most VKA_GMP_DIR_MAX entries). Chunks of one 128 GiB window (chunk >> 16) never do in the largest; those of
// two windows may, so for each size a few K are tried, which move the windows against each other: PRAGMATA's sparse pools lie at 0xff.. ........ and its placed memory at
// 0x48.. ........, and with chunk & mask alone 5 chunks replaced others, whose loads read another place's data. Chunks no K keeps apart replace each other and are counted
#ifndef VKA_GMEM_PAGES_H
#define VKA_GMEM_PAGES_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum { VKA_GMP_DIR_MIN = 1024, VKA_GMP_DIR_MAX = 65536, VKA_GMP_HEAD_WORDS = 4, VKA_GMP_STEPS = 64 };
#define VKA_GMP_CHUNK (2ull << 20)
#define VKA_GMP_PAGE 4096ull

static inline uint32_t vka_gmp_slot(uint32_t chunk, uint32_t step, uint32_t dir) { return (chunk + (chunk >> 16) * step) & (dir - 1); }

// The table for the pools [lo, hi) in address order, not overlapping, at device addresses bda: malloc'd, *words long; base: the head's word in the buffer it goes to.
// *lost: chunks replaced by another at their entry. NULL without memory
static inline uint32_t *vka_gmp_build(const uint64_t *lo, const uint64_t *hi, const uint64_t *bda, int k, uint64_t zero, uint32_t base, size_t *words, int *lost) {
    // the chunks some pool touches, in order, each once
    size_t n = 0, cap = 0; uint32_t *ch = NULL;
    for (int i = 0; i < k; i++) if (hi[i] > lo[i]) for (uint64_t c = lo[i] / VKA_GMP_CHUNK, e = (hi[i] - 1) / VKA_GMP_CHUNK; c <= e; c++) {
        if (n && ch[n - 1] == (uint32_t)c) continue;
        if (n == cap) { uint32_t *p = realloc(ch, (cap = cap ? cap * 2 : 1024) * sizeof *p); if (!p) { free(ch); return NULL; } ch = p; }
        ch[n++] = (uint32_t)c;
    }
    uint32_t dir = VKA_GMP_DIR_MIN, step = 0;
    static __thread uint8_t seen[VKA_GMP_DIR_MAX / 8];
    for (;; dir *= 2) {
        size_t i = 0;
        for (int q = 0; q < VKA_GMP_STEPS && (!q || i < n); q++) {
            step = (uint32_t)q * 0x9e35u; memset(seen, 0, dir / 8);
            for (i = 0; i < n; i++) { uint32_t s = vka_gmp_slot(ch[i], step, dir); if (seen[s / 8] >> (s % 8) & 1) break; seen[s / 8] |= (uint8_t)(1u << (s % 8)); }
        }
        if (i == n || dir == VKA_GMP_DIR_MAX) break;
    }
    size_t at = VKA_GMP_HEAD_WORDS + (size_t)dir * 4, max = at + n * 1024;
    uint32_t *t = malloc(max * 4); if (!t) { free(ch); return NULL; }
    t[0] = dir - 1; t[1] = step; t[2] = (uint32_t)zero; t[3] = (uint32_t)(zero >> 32);
    for (uint32_t s = 0; s < dir; s++) { uint32_t *d = t + VKA_GMP_HEAD_WORDS + (size_t)s * 4; d[0] = ~0u; d[1] = base + 2; d[2] = 0; d[3] = VKA_GMP_PAGE - 1; }
    *lost = 0;
    int p = 0;
    for (size_t i = 0; i < n; i++) {
        uint64_t c0 = ch[i] * VKA_GMP_CHUNK, c1 = c0 + VKA_GMP_CHUNK; uint32_t *d = t + VKA_GMP_HEAD_WORDS + (size_t)vka_gmp_slot(ch[i], step, dir) * 4;
        while (p < k && hi[p] <= c0) p++;
        if (d[0] != ~0u) ++*lost;
        d[0] = ch[i]; d[1] = base + (uint32_t)at;
        if (lo[p] <= c0 && hi[p] >= c1) {
            uint64_t a = bda[p] + (c0 - lo[p]); t[at++] = (uint32_t)a; t[at++] = (uint32_t)(a >> 32); d[2] = 0; d[3] = (uint32_t)(VKA_GMP_CHUNK - 1); continue;
        }
        d[2] = 511; d[3] = VKA_GMP_PAGE - 1;
        int q = p;
        for (uint64_t a = c0; a < c1; a += VKA_GMP_PAGE) {
            while (q < k && hi[q] <= a) q++;
            uint64_t v = q < k && lo[q] < a + VKA_GMP_PAGE ? bda[q] + (a - lo[q]) : zero;
            t[at++] = (uint32_t)v; t[at++] = (uint32_t)(v >> 32);
        }
    }
    free(ch); *words = at; return t;
}
#endif
