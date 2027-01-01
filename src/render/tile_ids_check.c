// tile_ids_check.c -- CT_TILECHECK: do the map's cells show what their ids name (tile_ids.h)? Each visible cell's character
// is read again from the packet its id names and compared with the one the map draws; each cell of the map is compared with
// the metatile it says it is a corner of; and the visible picture is worked out a second time with every named character
// taken from its packet, against the canvas. Reads only.
#include "rom_tables.h"
#include "tile_ids_check.h"
#include "romview.h"
#include "lz.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WHY_LOW, WHY_FONT, WHY_DMA, WHY_UNLOADED, WHY_N };
static const char* const kWhy[WHY_N] = { "the sprites' characters", "another program's layer", "a DMA of no packet", "never loaded" };
typedef struct { long cells, agree, anim, wrong, none[WHY_N], meta, metaBad, past; } Tot;
static Tot tot[2][3];                                              // the 256 x 224 view; the mods' picture around it
static long frames, pixels, px, told, outFrames, outPixels, outPx;
static void line(const char* what, const Tot* t) {
  printf("tilecheck: %s cells %ld agree %ld (%ld of them animated) wrong %ld | no id", what, t->cells, t->agree, t->anim, t->wrong);
  for (int k = 0; k < WHY_N; k++) printf("%s %s %ld", k ? "," : "", kWhy[k], t->none[k]);
  printf(" | metatiles %ld wrong %ld", t->meta, t->metaBad);
}
static void totals(void) {
  static const char* const name[2][3] = { { "BG1", "BG2", "BG3" }, { "outside BG1", "outside BG2", "outside BG3" } };
  for (int o = 0; o < 1 + (outFrames > 0); o++) {
    for (int L = 0; L < 3; L++) { line(name[o][L], &tot[o][L]); if (o) printf(" | past the room's edge %ld", tot[o][L].past); printf("\n"); }
    if (o) printf("tilecheck: outside %ld frames, %ld with a pixel that differs (%ld px)\n", outFrames, outPx, outPixels);
    else printf("tilecheck: %ld frames, %ld with a pixel that differs (%ld px)\n", frames, px, pixels);
  }
  fflush(stdout);
}
static const uint8_t* stream(long table, int i, size_t* n) {
  uint8_t e[3]; CtRomCopy(e, NULL, 0, table + i * 3L, 3);
  return ct_lz_asset(ct_lz_hirom_offset((unsigned)(e[0] | e[1] << 8 | e[2] << 16)), n, NULL, NULL);
}
// The character `id` names, from its packet: 64 colour numbers; 0 when there is none.
static int resource(int32_t id, int bpp, uint8_t* out) {
  uint8_t s[32];
  if (!CtTileIdBytes(id, 8 * bpp, s)) return 0;
  for (int k = 0; k < 64; k++) {
    out[k] = 0;
    for (int p = 0; p < bpp; p++) out[k] |= (uint8_t)(((s[(size_t)(p >> 1) * 16 + (size_t)(k >> 3) * 2 + (p & 1)] >> (7 - (k & 7))) & 1) << p);
  }
  return 1;
}
// Does metatile `t`'s corner k hold this cell's word?
static int metaHolds(const CtTileIds* ids, int L, int t, int k, uint32_t c) {
  const int set = L == 2 ? ids->set3 : ids->set12; size_t n = 0;
  const uint8_t* s = set < 0 ? NULL : stream(L == 2 ? ROM_BG3_ASSEMBLY_PTRS : ROM_TILE_ASSEMBLY_PTRS, set, &n);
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
// Past the room's edge the picture is the six layers' own (CtFrameMap.layers): is the cell's pixel the one there?
static int beyondDiffers(const CtMapLayers* r, const CtSceneLayers* s, int L, uint32_t c, int ix, int iy, int cx, int cy) {
  static const int lay[6] = { 2, 1, 0, 1, 0, 2 };
  int d = 0;
  if (r->still & (1 << L)) { int v = (cx - r->stillVw) % 512; if (v < 0) v += 512; cx = r->stillVx + (v < 256 ? v : 511 - v); }
  for (int i = 0; i < 6; i++) {
    if (lay[i] != L || !s->rgb[i] || s->w[i] <= 0 || s->h[i] <= 0) continue;
    int x = (cx + r->ox[L]) % s->w[i], y = (cy + r->oy[L]) % s->h[i]; if (x < 0) x += s->w[i]; if (y < 0) y += s->h[i];
    const size_t q = (size_t)y * s->w[i] + x;
    const int v = (c & CT_CELL_ON) && !(c & CT_CELL_PRIO) == (i < 3) ? r->chr[L][(size_t)CT_CELL_CHAR(c) * 64 + (c & CT_CELL_FY ? 7 - iy : iy) * 8 + (c & CT_CELL_FX ? 7 - ix : ix)] : 0;
    d |= !v != !s->cov[i][q] || (v && memcmp(r->pal[CT_CELL_BASE(c) + v], s->rgb[i] + q * 3, 3));
  }
  return d;
}
// The line whose scroll row y of the picture takes: in the view its own; around it the nearest one of the arena's (a fight's
// HUD lines have none: field_bcompose.c bwD, field_tall.c shk).
static int scrollLine(const CtFrameMap* map, int y, int inView) {
  if (inView) return y;
  if (y < 0 || y >= map->ch) {
    for (int k = 0; map->lineShift && k < map->ch; k++) { const int r = y < 0 ? k : map->ch - 1 - k; if (map->lineRow[r] == 3) return r; }
    return y < 0 ? 0 : map->ch - 1;
  }
  int src = y; const int dir = y < map->ch / 2 ? 1 : -1;
  for (int d = 1; map->lineShift && map->lineRow[src] != 3 && d < map->ch; d++) {
    const int a = y + dir * d, b = y - dir * d;
    if (a >= 0 && a < map->ch && map->lineRow[a] == 3) src = a; else if (b >= 0 && b < map->ch && map->lineRow[b] == 3) src = b;
  }
  return src;
}
// Canvas pixel (x, y) past the room's edge: the layers whose own map goes on there, else 0; -1 = inside the room.
static int pastEdge(const CtFrameEdge* e, int x, int y) {
  if (!e->wrapY && (y < e->y0 || y >= e->y1)) return e->bg;
  if (!e->wrapX && x < e->x0) return e->bgL;
  if (!e->wrapX && x >= e->x1) return e->bgR;
  return -1;
}
void CtTileIdCheck(const CtMapLayers* m, const CtFrameMap* map, int frameNo, int loc, int viewX, const int box[4]) {
  if (!map->rgb || map->W != m->W || map->H != m->H) return;
  static uint8_t chr[3][1024 * 64]; static uint8_t have[3][1024]; static int32_t of[3][1024];   // the characters as their packets have them, and whose
  CtMapLayers r = *m;
  frames++;
  for (int L = 0; L < 3; L++) {
    if (!m->grid[L]) continue;
    r.chr[L] = chr[L];
    if (L == 1 && m->grid[0]) { r.chr[1] = chr[0]; memcpy(have[1], have[0], 768); continue; }   // (BG1's)
    for (int c = 0; c < (L == 2 ? 1024 : 768); c++) {
      const int32_t id = CtMapCellId(m, L, CT_CELL_ON | (uint32_t)c);
      if (id == CT_TILE_NONE) have[L][c] = 2;
      else if (of[L][c] != id + 1) have[L][c] = (uint8_t)resource(id, L == 2 ? 2 : 4, chr[L] + c * 64);
      of[L][c] = have[L][c] == 1 ? id + 1 : 0;
      if (have[L][c] == 2 && c < m->nchr[L]) memcpy(chr[L] + c * 64, m->chr[L] + c * 64, 64);
    }
  }
  const int shown = m->s.mainT | m->s.subT, around = map->layers && (box[0] < viewX || box[1] > viewX + 256 || box[2] < 0 || box[3] > map->ch);
  long bad[2] = { 0, 0 };
  for (int y = box[2]; y < box[3]; y++)
    for (int x = box[0]; x < box[1]; x++) {
      const int out = x < viewX || x >= viewX + 256 || y < 0 || y >= map->ch, ln = scrollLine(map, y, !out);
      const int cx = map->camX + x + map->lineD[ln][0], cy = map->camY + y + map->lineD[ln][1];
      const int on = out ? pastEdge(&map->edge, cx, cy) : -1;       // (-1: the map's canvas; else the layers going on there)
      if (on < 0) { CtMapPixel p; CtMapPixelAt(&r, 0, cx, cy, &p); bad[out] += memcmp(p.rgb, map->rgb + ctFrameMapWrap(map, cx, cy) * 3, 3) != 0; }
      for (int L = 0; L < 3; L++) {
        int ix, iy, t, k; uint32_t c;
        if (on >= 0) {
          if (!(on & m->s.mainT & (1 << L))) continue;
          c = CtMapCellBeyond(m, L, cx, cy, &ix, &iy, &t, &k);
          if (map->layers) bad[1] += beyondDiffers(&r, map->layers, L, c, ix, iy, cx, cy);
          if (!(c & CT_CELL_ON)) continue;
        } else if (!((shown | m->vramOff) & (1 << L)) || !((c = CtMapCellAt(m, L, cx, cy, &ix, &iy, &t, &k)) & CT_CELL_ON)) continue;
        if ((ix && x > box[0]) || (iy && y > box[2])) continue;    // (a cell counts once, at its first pixel in the picture)
        Tot* const o = &tot[out][L];
        const int ch = (int)CT_CELL_CHAR(c); const int32_t id = CtMapCellId(m, L, c);
        o->cells++; o->past += on >= 0;
        if (id == CT_TILE_NONE) {
          o->none[c & CT_CELL_LOW ? WHY_LOW : m->vramOff & (1 << L) ? WHY_FONT : L < 2 && m->ids->dma[ch] ? WHY_DMA : WHY_UNLOADED]++;
        } else if (have[L][ch] == 1 && !memcmp(chr[L == 1 && m->grid[0] ? 0 : L] + ch * 64, m->chr[L] + ch * 64, 64)) {
          o->agree++;
          o->anim += L < 2 && (CT_TILE_PACKET(id) == m->ids->anim[0] || CT_TILE_PACKET(id) == m->ids->anim[1]);
        } else {
          o->wrong++;
          if (told++ < 20) printf("tilecheck: f%d scene %03X BG%d character %d is not packet %d's %d, at %d,%d\n", frameNo, loc, L + 1, ch, CT_TILE_PACKET(id), CT_TILE_PLACE(id), x, y);
        }
        if (t < 0) continue;
        o->meta++;
        if (!metaHolds(m->ids, L, t, k, c)) { o->metaBad++; if (told++ < 20) printf("tilecheck: f%d scene %03X BG%d metatile %d has another corner %d, at %d,%d\n", frameNo, loc, L + 1, t, k, x, y); }
      }
    }
  pixels += bad[0]; px += bad[0] != 0; outFrames += around; outPixels += bad[1]; outPx += bad[1] != 0;
  if (bad[0] + bad[1] && told++ < 20) printf("tilecheck: f%d scene %03X %ld px differ, %ld outside the view\n", frameNo, loc, bad[0], bad[1]);
}
