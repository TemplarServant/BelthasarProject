// tile_ids.c -- the ids of the field map's characters (tile_ids.h).
#include "rom_tables.h"
#include "tile_ids.h"
#include "romview.h"
#include "lz.h"
#include <string.h>

// The characters packet p holds at `size` bytes each; 0 when the container has no copy of it.
static const uint8_t* packet(int p, size_t* n) {
  uint8_t e[3]; *n = 0;
  CtRomCopy(e, NULL, 0, ROM_TILE_PACKET_PTRS + p * 3, 3);                    // C0/6D42 `LDA $F62220,X`
  return ct_lz_asset(ct_lz_hirom_offset((unsigned)(e[0] | e[1] << 8 | e[2] << 16)), n, NULL, NULL);
}
int CtTilePacketChars(int p, int size) { size_t n; return packet(p, &n) ? (int)(n / (size_t)size) : 0; }
int CtTileIdBytes(int32_t id, int size, uint8_t* out) {
  size_t n; const uint8_t* s = id < 0 ? NULL : packet(CT_TILE_PACKET(id), &n);
  const size_t o = (size_t)CT_TILE_PLACE(id) * (size_t)size;
  if (!s || o + (size_t)size > n) return 0;
  memcpy(out, s + o, (size_t)size);
  return 1;
}
// What $7F:6000 and $7F:7000 hold, from one location to the next: `$FF` in a list loads nothing there (C0/6D67, C0/6D9E).
static int heldP[2] = { -1, -1 }, heldN[2];
void CtTileIdsLoad(CtTileIds* t, const uint8_t* rec) {
  for (int i = 0; i < 768; i++) { t->bg12[i] = CT_TILE_NONE; t->dma[i] = 0; }
  for (int i = 0; i < 256; i++) t->bg3[i] = CT_TILE_NONE;
  t->set12 = t->set3 = -1;
  for (int s = 0; s < 2; s++) { t->anim[s] = heldP[s]; t->animN[s] = heldN[s]; t->animKept[s] = 1; }
  if (!CtRomViewHas(ROM_TILESET_PACKETS) || !CtRomViewHas(ROM_TILE_PACKET_PTRS)) return;
  if (rec[1] != 0xFF) {                                          // C0/0966 `CMP #FF`
    uint8_t list[8]; CtRomCopy(list, NULL, 0, ROM_TILESET_PACKETS + rec[1] * 8L, 8);
    t->set12 = rec[1];
    for (int s = 0; s < 6; s++) {
      if (list[s] == 0xFF) continue;                             // C0/6D31
      int n = CtTilePacketChars(list[s], 32); const int most = s == 5 ? 0x0F80 / 32 : 0x1000 / 32;   // C0/09D0: slot 5's DMA is shorter
      if (n > most) n = most;
      for (int k = 0; k < n; k++) t->bg12[s * 128 + k] = CT_TILE_ID(list[s], k);
    }
    for (int s = 0; s < 2; s++) if (list[6 + s] != 0xFF) {
      t->anim[s] = heldP[s] = list[6 + s]; t->animN[s] = heldN[s] = CtTilePacketChars(list[6 + s], 32); t->animKept[s] = 0;
    }
  }
  if (rec[2] != 0xFF) {                                          // C0/6DD5
    int n = CtTilePacketChars(rec[2], 16); if (n > 256) n = 256;       // (C0/6E19: $1000 bytes)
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
void CtTileIdsEra(CtTileIds* t, int vramWord, int bytes, int era) {
  for (int j = 0; j < bytes / 32; j++) {
    const int c = ((vramWord - 0x2000) >> 4) + j, k = c >> 7;     // D1/ED3C..: packet k to VRAM $2000 + k * $800
    uint8_t p = 0xFF;
    if (c < 0 || k > 3) continue;
    if (CtRomViewHas(ROM_ERA_BG_TILE_PACKETS)) CtRomCopy(&p, NULL, 0, ROM_ERA_BG_TILE_PACKETS + era * 4L + k, 1);   // D1/ED0B `LDA $D1ECDB,X`
    t->bg12[c] = p != 0xFF && (c & 127) < CtTilePacketChars(p, 32) ? CT_TILE_ID(p, c & 127) : CT_TILE_NONE; t->dma[c] = 1;
  }
}
