// Raw global memory's page table (vka_gmem_pages.h, DM_VK_RAWPAGE) read as vka_spv_rawpage's loads read it, against a scan of the pools: random pools (whole 2 MiB chunks,
// parts of a chunk, several in one, neighbours, addresses far apart), each address inside, at the edges and outside. With a file, <spv>: the module rewritten → <out>
#include <stdio.h>
#include "../../gfx/vk_android/vka_gmem_pages.h"
#include "../../gfx/vk_android/vka_spvpatch.h"

enum { BASE = 65536, POOLS = 700 };
static uint32_t *t; static size_t nt; static uint64_t lo[POOLS], hi[POOLS], bda[POOLS];
static uint32_t w(uint32_t i) { if (i < BASE || i - BASE >= nt) { printf("FAIL: word %u past the table\n", i); exit(1); } return t[i - BASE]; }
static uint64_t look(uint64_t a) {   // the loads' arithmetic
    uint32_t x = (uint32_t)a, y = (uint32_t)(a >> 32), ch = y << 11 | x >> 21, e = (((ch + (y >> 5) * w(BASE + 1)) & w(BASE)) << 2) + BASE + 4;
    int hit = w(e) == ch; uint32_t ix = hit ? w(e + 1) + ((x >> 12 & w(e + 2)) << 1) : BASE + 2, off = x & (hit ? w(e + 3) : 4095);
    return ((uint64_t)w(ix + 1) << 32 | w(ix)) + off;
}
static uint64_t r64(void) { static uint64_t s = 88172645463325252ull; s ^= s << 13; s ^= s >> 7; return s ^= s << 17; }
int main(int c, char **v) {
    if (c == 3) {
        FILE *f = fopen(v[1], "rb"); if (!f) return 2;
        fseek(f, 0, SEEK_END); long z = ftell(f); rewind(f); uint32_t *m = malloc((size_t)z); size_t n = fread(m, 1, (size_t)z, f) / 4, on = 0; int fns = 0; char err[200]; fclose(f);
        uint32_t *o = vka_spv_rawpage(m, n, BASE, &on, &fns, err, sizeof err);
        if (!o) { printf("not rewritten: %s\n", err[0] ? err : "no such load"); return 1; }
        f = fopen(v[2], "wb"); fwrite(o, 4, on, f); fclose(f); free(o); free(m); printf("%d functions, %zu -> %zu words\n", fns, n, on); return 0;
    }
    const uint64_t zero = 0x123456789000ull; long bad = 0, lostr = 0, moved = 0, in = 0, all = 0;
    for (int round = 0; round < 40; round++) {
        int k = round ? 1 + (int)(r64() % POOLS) : 0; uint64_t at = 0x4000000000ull;
        for (int i = 0; i < k; i++) {
            if (round % 2 && i == k / 2) at = 0xff0000000000ull + (r64() % 0x4000 << 21) + (at & 0x1fffe00000ull);   // the second half far away, over the first's entries: a sparse pool beside placed memory
            uint64_t gap = r64() % 3 ? r64() % 700 * 4096 : r64() % 40 ? 0 : (r64() % 3000) << 21, len = (1 + r64() % (r64() % 4 ? 300 : 9000)) * 4096;
            if (r64() % 5 == 0) { gap += -(at + gap) & (VKA_GMP_CHUNK - 1); len = (1 + r64() % 8) * VKA_GMP_CHUNK; }
            lo[i] = at + gap; hi[i] = at = lo[i] + len; bda[i] = 0x500000000000ull + (r64() % (1u << 26)) * 4096;
        }
        int lost = 0; t = vka_gmp_build(lo, hi, bda, k, zero, BASE, &nt, &lost);
        int h = round % 2 ? k / 2 : 0; uint64_t a0 = h ? hi[h - 1] - lo[0] : 0, a1 = k ? hi[k - 1] - lo[h] : 0;
        if (lost && a0 + a1 < (64ull << 30)) { printf("FAIL: %d chunks lost of %d pools over %llu GiB\n", lost, k, (unsigned long long)(a0 + a1) >> 30); bad++; }
        lostr += lost != 0; moved += t[1] != 0;
        for (int q = 0; q < 200000 && !lost; q++) {
            uint64_t a; int i = k ? (int)(r64() % (unsigned)k) : 0;
            switch (k ? r64() % 5 : 4) { case 0: a = lo[i]; break; case 1: a = hi[i] - 4; break; case 2: a = hi[i]; break; case 3: a = lo[i] + (r64() % (hi[i] - lo[i]) & ~3ull); break; default: a = r64() & 0xfffffffffcull; }
            uint64_t want = zero + (a & 4095); for (int j = 0; j < k; j++) if (a >= lo[j] && a < hi[j]) { want = bda[j] + (a - lo[j]); in++; break; }
            all++; if (look(a) != want) { if (bad++ < 5) printf("FAIL: %#llx -> %#llx, not %#llx\n", (unsigned long long)a, (unsigned long long)look(a), (unsigned long long)want); }
        }
        free(t);
    }
    printf("t_android_gmem_pages: %ld addresses, %ld in a pool, %ld wrong; %ld tables with a window step, %ld that lost chunks (left out)\n", all, in, bad, moved, lostr); return bad != 0;
}
