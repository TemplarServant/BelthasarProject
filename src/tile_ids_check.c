// tile_ids_check.c -- CT_TILECHECK: do the map's cells show what their ids name (tile_ids.h)? Each visible cell's character
// is read again from the packet its id names and compared with the one the map draws; each cell of the map is compared with
// the metatile it says it is a corner of; and the visible picture is worked out a second time with every named character
// taken from its packet, against the canvas. Reads only.
#include "tile_ids_check.h"
#include "romview.h"
#include "lz.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WHY_LOW, WHY_FONT, WHY_DMA, WHY_UNLOADED, WHY_N };
static const char* const kWhy[WHY_N] = { "the sprites' characters", "another program's layer", "a DMA of no packet", "never loaded" };
static struct { long cells, agree, anim, wrong, none[WHY_N], meta, metaBad; } tot[3];
static long frames, pixels, px, told;
static void totals(void) {
  static const char* const name[3] = { "BG1", "BG2", "BG3" };
  for (int L = 0; L < 3; L++) {
    printf("tilecheck: %s cells %ld agree %ld (%ld of them animated) wrong %ld | no id", name[L], tot[L].cells, tot[L].agree, tot[L].anim, tot[L].wrong);
    for (int k = 0; k < WHY_N; k++) printf("%s %s %ld", k ? "," : "", kWhy[k], tot[L].none[k]);
    printf(" | metatiles %ld wrong %ld\n", tot[L].meta, tot[L].metaBad);
  }
  printf("tilecheck: %ld frames, %ld with a pixel that differs (%ld px)\n", frames, px, pixels);
  fflush(stdout);
}
static const uint8_t* stream(long table, int i, size_t* n) {
  uint8_t e[3]; CtRomCopy(e, NULL, 0, table + i * 3L, 3);
  return ct_lz_asset(ct_lz_hirom_offset((unsigned)(e[0] | e[1] << 8 | e[2] << 16)), n, NULL, NULL);
}
// The character `id` names, from its packet: 64 colour numbers; 0 when there is none.
static int resource(int32_t id, int bpp, uint8_t* out) {
  size_t n = 0; const uint8_t* s = stream(0x362220L, CT_TILE_PACKET(id), &n);
  const size_t o = (size_t)CT_TILE_PLACE(id) * 8 * (size_t)bpp;
  if (!s || o + 8 * (size_t)bpp > n) return 0;
  for (int k = 0; k < 64; k++) {
    out[k] = 0;
    for (int p = 0; p < bpp; p++) out[k] |= (uint8_t)(((s[o + (size_t)(p >> 1) * 16 + (size_t)(k >> 3) * 2 + (p & 1)] >> (7 - (k & 7))) & 1) << p);
  }
  return 1;
}
// Does metatile `t`'s corner k hold this cell's word?
static int metaHolds(const CtTileIds* ids, int L, int t, int k, uint32_t c) {
  const int set = L == 2 ? ids->set3 : ids->set12; size_t n = 0;
  const uint8_t* s = set < 0 ? NULL : stream(L == 2 ? 0x3621C0L : 0x362100L, set, &n);
  const size_t o = (size_t)t * 8 + (size_t)k * 2;
  if (!s || o + 2 > n) return 0;
  const int v = s[o] | s[o + 1] << 8;
  return (v & 0x3FF) == (int)CT_CELL_CHAR(c) + (L == 2 ? 0 : 256) && ((v >> 10) & 7) * (L == 2 ? 4 : 16) == (int)CT_CELL_BASE(c) &&
         !(v & 0x2000) == !(c & CT_CELL_PRIO) && !(v & 0x4000) == !(c & CT_CELL_FX) && !(v & 0x8000) == !(c & CT_CELL_FY);
}
int CtTileIdCheckOn(void) {
  static int on = -1;
  if (on < 0) { const char* v = getenv("CT_TILECHECK"); on = v && *v ? atoi(v) : 0; if (on) atexit(totals); }
  return on;
}
void CtTileIdCheck(const CtMapLayers* m, const CtFrameMap* map, int frameNo, int loc) {
  if (!map->rgb || map->W != m->W || map->H != m->H) return;
  static uint8_t chr[3][768 * 64]; static uint8_t have[3][768]; static int32_t of[3][768];   // the characters as their packets have them, and whose
  CtMapLayers r = *m;
  frames++;
  for (int L = 0; L < 3; L++) {
    if (!m->grid[L]) continue;
    r.chr[L] = chr[L];
    if (L == 1 && m->grid[0]) { r.chr[1] = chr[0]; memcpy(have[1], have[0], 768); continue; }   // (BG1's)
    for (int c = 0; c < (L == 2 ? 256 : 768); c++) {
      const int32_t id = CtMapCellId(m, L, CT_CELL_ON | (uint32_t)c);
      if (id == CT_TILE_NONE) have[L][c] = 2;
      else if (of[L][c] != id + 1) have[L][c] = (uint8_t)resource(id, L == 2 ? 2 : 4, chr[L] + c * 64);
      of[L][c] = have[L][c] == 1 ? id + 1 : 0;
      if (have[L][c] == 2 && c < m->nchr[L]) memcpy(chr[L] + c * 64, m->chr[L] + c * 64, 64);
    }
  }
  const int shown = m->s.mainT | m->s.subT; long bad = 0;
  for (int y = 0; y < map->ch; y++)
    for (int x = 0; x < map->cw; x++) {
      const int cx = map->camX + x + map->lineD[y][0], cy = map->camY + y + map->lineD[y][1];
      CtMapPixel p; CtMapPixelAt(&r, 0, cx, cy, &p);
      bad += memcmp(p.rgb, map->rgb + ctFrameMapWrap(map, cx, cy) * 3, 3) != 0;
      for (int L = 0; L < 3; L++) {
        int ix, iy, t; uint32_t c;
        if (!((shown | m->vramOff) & (1 << L)) || !((c = CtMapCellAt(m, L, cx, cy, &ix, &iy, &t)) & CT_CELL_ON)) continue;
        if ((ix && x) || (iy && y)) continue;                      // (a cell counts once, at its first pixel in the view)
        const int ch = (int)CT_CELL_CHAR(c); const int32_t id = CtMapCellId(m, L, c);
        tot[L].cells++;
        if (id == CT_TILE_NONE) {
          tot[L].none[c & CT_CELL_LOW ? WHY_LOW : m->vramOff & (1 << L) ? WHY_FONT : L < 2 && m->ids->dma[ch] ? WHY_DMA : WHY_UNLOADED]++;
        } else if (have[L][ch] == 1 && !memcmp(chr[L == 1 && m->grid[0] ? 0 : L] + ch * 64, m->chr[L] + ch * 64, 64)) {
          tot[L].agree++;
          tot[L].anim += L < 2 && (CT_TILE_PACKET(id) == m->ids->anim[0] || CT_TILE_PACKET(id) == m->ids->anim[1]);
        } else {
          tot[L].wrong++;
          if (told++ < 20) printf("tilecheck: f%d scene %03X BG%d character %d is not packet %d's %d, at %d,%d\n", frameNo, loc, L + 1, ch, CT_TILE_PACKET(id), CT_TILE_PLACE(id), x, y);
        }
        if (t < 0) continue;
        // (the cell's corner: its place in the grid, whose cells go two by two)
        tot[L].meta++;
        int k = 0; while (k < 4 && !metaHolds(m->ids, L, t, k, c)) k++;
        if (k == 4) { tot[L].metaBad++; if (told++ < 20) printf("tilecheck: f%d scene %03X BG%d metatile %d has no such corner, at %d,%d\n", frameNo, loc, L + 1, t, x, y); }
      }
    }
  pixels += bad; px += bad != 0;
  if (bad && told++ < 20) printf("tilecheck: f%d scene %03X %ld px differ\n", frameNo, loc, bad);
}
