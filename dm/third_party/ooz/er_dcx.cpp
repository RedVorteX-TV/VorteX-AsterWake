// SPDX-License-Identifier: GPL-3.0-or-later
//
// liber_dcx.so: one Kraken stream decoded in process, for shader_split.py's er_decode (Elden Ring's KRAK DCX shader archives,
// shader/*.shaderbnd.dcx). The same C entry point as 0xm3trix/elden-native's Rust decoder (decoder/src/lib.rs, oozextract):
//   bool decode(const uint8_t *src, size_t len, uint8_t *dst, size_t size)   true = exactly size bytes were written to dst
// It is built from this folder's kraken.cpp, so ArmadaOS needs no Rust toolchain (linux/tools/linux-pack.sh dcx).
// ooz reads and writes up to 64 bytes past its buffers (SLACK): both are copied into buffers with that room.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned char byte;
int Kraken_Decompress(const byte *src, size_t src_len, byte *dst, size_t dst_len);   // kraken.cpp

// The two decoders kraken.cpp calls from files that carry no licence notice (lzna.cpp, bitknit.cpp): not built in; a stream of theirs fails
struct LznaState; struct BitknitState;
int LZNA_DecodeQuantum(byte *, byte *, byte *, const byte *, const byte *, struct LznaState *) { return -1; }
void LZNA_InitLookup(struct LznaState *) {}
void BitknitState_Init(struct BitknitState *) {}
size_t Bitknit_Decode(const byte *, const byte *, byte *, byte *, byte *, struct BitknitState *) { return (size_t)-1; }

enum { SLACK = 64 };
static const size_t LIMIT = (size_t)1 << 30;   // kraken.cpp keeps offsets in an int

extern "C" __attribute__((visibility("default"))) bool decode(const uint8_t *src, size_t len, uint8_t *dst, size_t size) {
  if (!src || !dst || !len || !size || len > LIMIT || size > LIMIT) return false;
  byte *in = (byte *)calloc(1, len + SLACK), *out = (byte *)calloc(1, size + SLACK);
  bool ok = false;
  if (in && out) {
    memcpy(in, src, len);
    ok = Kraken_Decompress(in, len, out, size) == (int)size;
    if (ok) memcpy(dst, out, size);
  }
  free(in); free(out);
  return ok;
}
