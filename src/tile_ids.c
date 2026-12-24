// tile_ids.c -- the ids of the field map's characters (tile_ids.h).
#include "tile_ids.h"
#include "romview.h"
#include "lz.h"

// The characters packet p holds at `size` bytes each; 0 when the container has no copy of it.
static int packetChars(int p, int size) {
  uint8_t e[3]; size_t n = 0;
  CtRomCopy(e, NULL, 0, 0x362220L + p * 3, 3);                    // C0/6D42 `LDA $F62220,X`
  return ct_lz_asset(ct_lz_hirom_offset((unsigned)(e[0] | e[1] << 8 | e[2] << 16)), &n, NULL, NULL) ? (int)(n / (size_t)size) : 0;
}
void CtTileIdsLoad(CtTileIds* t, const uint8_t* rec) {
  for (int i = 0; i < 768; i++) { t->bg12[i] = CT_TILE_NONE; t->dma[i] = 0; }
  for (int i = 0; i < 256; i++) t->bg3[i] = CT_TILE_NONE;
  t->set12 = t->set3 = t->anim[0] = t->anim[1] = -1; t->animN[0] = t->animN[1] = 0;
  if (!CtRomViewHas(0x361C00L) || !CtRomViewHas(0x362220L)) return;
  if (rec[1] != 0xFF) {                                          // C0/0966 `CMP #FF`
    uint8_t list[8]; CtRomCopy(list, NULL, 0, 0x361C00L + rec[1] * 8L, 8);
    t->set12 = rec[1];
    for (int s = 0; s < 6; s++) {
      if (list[s] == 0xFF) continue;                             // C0/6D31
      int n = packetChars(list[s], 32); const int most = s == 5 ? 0x0F80 / 32 : 0x1000 / 32;   // C0/09D0: slot 5's DMA is shorter
      if (n > most) n = most;
      for (int k = 0; k < n; k++) t->bg12[s * 128 + k] = CT_TILE_ID(list[s], k);
    }
    for (int s = 0; s < 2; s++) if (list[6 + s] != 0xFF) { t->anim[s] = list[6 + s]; t->animN[s] = packetChars(list[6 + s], 32); }   // C0/6D67, C0/6D9E
  }
  if (rec[2] != 0xFF) {                                          // C0/6DD5
    int n = packetChars(rec[2], 16); if (n > 256) n = 256;       // (C0/6E19: $1000 bytes)
    t->set3 = rec[2];
    for (int k = 0; k < n; k++) t->bg3[k] = CT_TILE_ID(rec[2], k);
  }
}
void CtTileIdsDma(CtTileIds* t, int vramWord, int bytes, int src) {
  const int c0 = (vramWord - 0x2000) >> 4;
  for (int j = 0; j < bytes / 32; j++) {
    if (c0 + j < 0 || c0 + j >= 768) continue;
    int id = CT_TILE_NONE; const int a = src + j * 32;
    if (src >= 0 && a >= 0x6000 && a < 0x8000 && !(a & 31)) {
      // $7F:6000 holds the list's entry 6 whole, past $7000 too unless entry 7 lies over it (C0/6D65, C0/6D97).
      const int s = a >= 0x7000 && t->anim[1] >= 0, k = (a - (s ? 0x7000 : 0x6000)) / 32;
      if (t->anim[s] >= 0 && k < t->animN[s]) id = CT_TILE_ID(t->anim[s], k);
    }
    t->bg12[c0 + j] = id; t->dma[c0 + j] = 1;
  }
}
