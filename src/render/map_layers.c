// map_layers.c -- a pixel of the field's map from its layers (map_layers.h). Each rule names the bake's (scene.c).
#include "motion.h"
#include "map_layers.h"
#include "ct_need.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const int kLay[6] = { 2, 1, 0, 1, 0, 2 };              // CtSceneLayers' order: the layer...
static const uint8_t kBit[6] = { 4, 2, 1, 2, 1, 4 };          // ...its bit
static const uint8_t kLvl[6] = { 1, 2, 2, 3, 3, 4 };          // ...and its level against the sprites (scene.c BG_OBJ_LVL)

static int wrap(int v, int n) { v %= n; return v < 0 ? v + n : v; }

// The column a still backdrop shows at canvas column c (scene.c stillCol). 256-511 of its 512: mirrored.
static int stillStep(const CtMapLayers* m, int c) {
  int s = wrap(c - m->stillVw, m->W);
  if (s >= 256 + (m->W - 256) / 2) s -= m->W;
  return wrap(s, 512);
}
static int stillColumn(const CtMapLayers* m, int c) {
  const int s = stillStep(m, c);
  return wrap(m->stillVx + (s >= 256 ? 511 - s : s), m->W);
}
// The screen's column (row) for canvas distance d from the screen's first pixel: the margin before the screen is the
// canvas's end, unless the canvas is no wider than the screen.
static int screenAt(int d, int canvas, int screen) {
  d = wrap(d, canvas);
  return d >= screen && d >= canvas - 16 ? d - canvas : d;
}
// The cell of the tilemap at screen pixel (qx, qy), and the pixel inside it.
static uint32_t ringCell(const CtMapRing* r, int qx, int qy, int* px, int* py) {
  int tx, ty;
  if (r->lh) {
    if (qx < 0 || qx >= 256 || qy < 0 || qy >= 224) return 0;
    tx = (qx + r->lh[qy]) & (r->narrow ? 255 : 511); ty = (qy + r->lv[qy]) & 255;
  } else { tx = (qx + r->hx) & (r->tall || r->narrow ? 255 : 511); ty = (qy + r->vy) & (r->tall ? 511 : 255); }
  *px = tx & 7; *py = ty & 7;
  return r->cell[((ty >> 3) & 31) * 64 + (tx >> 3) + (ty >= 256 ? 32 : 0)];
}
// Layer L's cell at canvas (x, y), both inside the canvas, whatever its priority, and the pixel inside it; 0 = nothing
// there. rows = BG3's line scroll counts.
static uint32_t cellAt(const CtMapLayers* m, int L, int x, int y, int rows, int* px, int* py) {
  if (!m->grid[L]) return 0;
  if ((m->still & (1 << L)) && m->W > 256) x = stillColumn(m, x);   // (draw_pass: drawn apart -- no rows, no cells)
  else {
    const CtMapRing* r = &m->ring[L];
    if (r->mask && r->mask[(size_t)y * m->W + x])                   // the tilemap's cell, not the map's (draw_ring)
      return ringCell(r, screenAt(x - m->ringCx, m->W, 256), screenAt(y - m->ringCy, m->H, 224), px, py);
    if (rows && L == 2 && y >= m->rowY0 && y - m->rowY0 < m->rowN) x += m->rowDx[y - m->rowY0];
  }
  x = wrap(x + m->ox[L], m->gw[L] * 8); y = wrap(y + m->oy[L], m->gh[L] * 8);
  *px = x & 7; *py = y & 7;
  return m->grid[L][(size_t)(y >> 3) * m->gw[L] + (x >> 3)];
}
// The colour number (0 = clear) of a cell's pixel.
static int cellPixel(const CtMapLayers* m, int L, uint32_t c, int px, int py) {
  const uint8_t* chr = (c & CT_CELL_LOW ? m->ring[L].low : m->chr[L]) + (size_t)CT_CELL_CHAR(c) * 64;
  return chr[(c & CT_CELL_FY ? 7 - py : py) * 8 + (c & CT_CELL_FX ? 7 - px : px)];
}
// ...of other art's (CtMapSub): that of its point in the pixel. `flip`: the layer is drawn mirrored there.
// (A pixel's colour here: its number in the cell's row, 0 = clear; or OWN and an RGB of the art's.)
enum { OWN = 1 << 24 };
static int artAt(const CtMapTile* t, int at) {
  const int v = t->px[at];
  if (!v || !t->rgb) return v;
  const uint8_t* const c = t->rgb + at * 3, (* const to)[256] = t->tone[v];
  return OWN | to[0][c[0]] | to[1][c[1]] << 8 | to[2][c[2]] << 16;
}
static int tilePlace(const CtMapSub* sub, const CtMapTile* t, uint32_t c, int px, int py, int flip) {
  const int n = sub->n, x = px * n + (flip ? n - 1 - sub->i : sub->i), y = py * n + sub->j, end = 8 * n - 1;
  return (c & CT_CELL_FY ? end - y : y) * t->stride + (c & CT_CELL_FX ? end - x : x);
}
static int tilePixel(const CtMapSub* sub, const CtMapTile* t, uint32_t c, int px, int py, int flip) {
  return artAt(t, tilePlace(sub, t, c, px, py, flip));
}
static int inRow(uint32_t c, int v) { return v & OWN ? v : CT_CELL_BASE(c) + v; }   // ...its number in the palette
static const uint8_t* colourOf(const CtMapLayers* m, int v, uint8_t own[3]) {
  if (!(v & OWN)) return m->pal[v];
  for (int z = 0; z < 3; z++) own[z] = (uint8_t)(v >> (z * 8));
  return own;
}
int CtMapCellColour(const CtMapLayers* m, const CtMapSub* sub, const CtMapTile* t, int L, uint32_t cell, int px, int py, uint8_t rgb[3]) {
  const int v = sub ? tilePixel(sub, t, cell, px, py, 0) : cellPixel(m, L, cell, px, py);
  if (v) { uint8_t own[3]; memcpy(rgb, colourOf(m, inRow(cell, v), own), 3); }
  return v != 0;
}
void CtMapCellColours(const CtMapLayers* m, const CtMapSub* sub, const CtMapTile* t, int L, uint32_t cell, int py, const int* col, const uint8_t* pt, int k,
                      int n, uint8_t* rgb, uint8_t* cov) {
  int at[4] = { 0 }, from = 0, step = cell & CT_CELL_FX ? -1 : 1; uint8_t own[3];
  if (sub) { const CtMapSub s = { sub->n, 0, sub->j, sub->tile }; from = tilePlace(&s, t, cell, 0, py, 0);
             for (int i = 0; i < k; i++) at[i] = (2 * i + 1) * sub->n / (2 * k); }   // (maphd.h CtMapHdPoint)
  for (int i = 0; i < n; i++) {
    const int px = col[i] & 7, v = sub ? artAt(t, from + (px * sub->n + at[pt[i]]) * step) : cellPixel(m, L, cell, px, py);
    if (!v) continue;
    cov[i] = 1; if (rgb) memcpy(rgb + i * 3, colourOf(m, inRow(cell, v), own), 3);
  }
}
static int subPixel(const CtMapLayers* m, const CtMapSub* sub, int L, uint32_t c, int x, int y, int px, int py, uint8_t* art) {
  CtMapTile t; int mx, my, meta, corner;
  CtMapCellAt(m, L, x, y, &mx, &my, &meta, &corner);
  if (!sub->tile(CtMapCellId(m, L, c), CT_CELL_BASE(c), meta, corner, &t)) return cellPixel(m, L, c, px, py);
  if (art) *art = 1;
  return tilePixel(sub, &t, c, px, py, (m->still & (1 << L)) && m->W > 256 && stillStep(m, x) >= 256);
}
// Layer picture i's pixel (a layer at one priority) at canvas (x, y); NULL = nothing there.
static const uint8_t* layerAt(const CtMapLayers* m, const CtMapSub* sub, int i, int x, int y, int rows, uint8_t own[3]) {
  int px, py;
  const uint32_t c = cellAt(m, kLay[i], x, y, rows, &px, &py);
  if (!(c & CT_CELL_ON) || ((c & CT_CELL_PRIO) != 0) != (i >= 3)) return NULL;
  const int v = sub ? subPixel(m, sub, kLay[i], c, x, y, px, py, NULL) : cellPixel(m, kLay[i], c, px, py);
  return v ? colourOf(m, inRow(c, v), own) : NULL;
}
// A screen's top layer picture at (x, y), -1 = none.
static int screenTop(const CtMapLayers* m, const CtMapSub* sub, int targets, int x, int y, int rows, const uint8_t** px, uint8_t own[3]) {
  for (int i = 5; i >= 0; i--)
    if ((targets & kBit[i]) && (*px = layerAt(m, sub, i, x, y, rows, own))) return i;
  return -1;
}
static void mathPixel(const CtMapLayers* m, const uint8_t* d, const uint8_t* s, uint8_t* out) {   // (5 bits, ppu_handlePixel)
  for (int k = 0; k < 3; k++) {
    int r = m->s.subOp ? (d[k] >> 3) - (s[k] >> 3) : (d[k] >> 3) + (s[k] >> 3);
    if (m->s.half) r >>= 1;
    if (r < 0) r = 0; if (r > 31) r = 31;
    out[k] = (uint8_t)((r << 3) | (r >> 2));
  }
}
uint32_t CtMapCellAt(const CtMapLayers* m, int L, int x, int y, int* px, int* py, int* meta, int* corner) {
  x = wrap(x, m->W); y = wrap(y, m->H);
  const uint32_t c = cellAt(m, L, x, y, 1, px, py);
  *meta = -1; *corner = 0;
  const CtMapRing* r = &m->ring[L]; const int still = (m->still & (1 << L)) && m->W > 256;
  if (!m->grid[L] || !(c & CT_CELL_ON) || (!still && r->mask && r->mask[(size_t)y * m->W + x])) return c;
  if (still) x = stillColumn(m, x);
  else if (L == 2 && y >= m->rowY0 && y - m->rowY0 < m->rowN) x += m->rowDx[y - m->rowY0];
  const int gx = wrap(x + m->ox[L], m->gw[L] * 8) >> 3, gy = wrap(y + m->oy[L], m->gh[L] * 8) >> 3;
  *meta = m->meta[L][(size_t)gy * m->gw[L] + gx]; *corner = (gy & 1) * 2 + (gx & 1);
  return c;
}
uint32_t CtMapCellBeyond(const CtMapLayers* m, int L, int x, int y, int* px, int* py, int* meta, int* corner) {
  *meta = -1; *corner = 0;
  if (!m->grid[L]) return 0;
  if (m->still & (1 << L)) { const int s = wrap(x - m->stillVw, 512); x = m->stillVx + (s < 256 ? s : 511 - s); }   // (fieldStillCol)
  x = wrap(x + m->ox[L], m->gw[L] * 8); y = wrap(y + m->oy[L], m->gh[L] * 8);
  *px = x & 7; *py = y & 7;
  const size_t q = (size_t)(y >> 3) * m->gw[L] + (x >> 3);
  *meta = m->meta[L][q]; *corner = ((y >> 3) & 1) * 2 + ((x >> 3) & 1);
  return m->grid[L][q];
}
static void pixelAt(const CtMapLayers* m, const CtMapSub* sub, int off, int x, int y, CtMapPixel* o) {
  const int mt = m->s.mainT & ~off, st = m->s.subT & ~off;
  const uint8_t* mp = NULL; const uint8_t* sp = NULL;
  memset(o, 0, sizeof *o);
  x = wrap(x, m->W); y = wrap(y, m->H);
  uint8_t own[3][3];
  const int mi = screenTop(m, sub, mt, x, y, 1, &mp, own[0]), si = screenTop(m, sub, st, x, y, 1, &sp, own[1]);
  if (mi >= 0) { o->cov = kBit[mi]; o->mainLvl = kLvl[mi]; }
  if (si >= 0) { o->subCov = kBit[si]; o->subLvl = kLvl[si]; memcpy(o->sub, sp, 3); }
  for (int i = 3; i <= 4 && !o->fgPrio; i++)                   // BG1 / BG2's priority tiles, on either screen
    if (((mt | st) & kBit[i]) && layerAt(m, sub, i, x, y, 1, own[2])) o->fgPrio = 1;
  if (m->glow && (st & 4) && o->cov == 1 && (o->subCov & 4) && y + 1 < m->H &&      // the glow's lowest row: what the
      !layerAt(m, sub, 2, x, y + 1, 0, own[2]) && !layerAt(m, sub, 4, x, y + 1, 0, own[2])) {                 //  main screen holds under BG1
    const int u = screenTop(m, sub, mt & ~1, x, y, 0, &mp, own[0]);
    o->cov = u >= 0 ? kBit[u] : 0; o->fgPrio = 0;
    if (u < 0) mp = NULL;
  }
  if (mp) memcpy(o->pre, mp, 3);
  const int bdMath = !o->cov && sp && m->s.backEn;             // (the backdrop takes the sub pixel: CGADSUB bit 5)
  o->motCov = o->cov ? o->cov : bdMath ? o->subCov : 0;
  if (o->cov ? (o->cov & m->s.blendEn) && sp : bdMath) mathPixel(m, o->cov ? mp : m->s.backdrop, sp, o->rgb);
  else memcpy(o->rgb, o->cov ? mp : m->s.backdrop, 3);
}
static const CtMapSub* s_whole;                                // (CtMapArtWhole)
static void canvasAgain(void);
void CtMapArtWhole(const CtMapSub* sub) { if (sub || s_whole) canvasAgain(); s_whole = sub; }
void CtMapPixelAt(const CtMapLayers* m, int off, int x, int y, CtMapPixel* o) { pixelAt(m, s_whole, off, x, y, o); }
void CtMapArtLayers(const CtMapLayers* m, CtSceneLayers* o) {
  if (!s_whole) return;
  for (int i = 0; i < 6; i++) {
    const int L = i == 0 || i == 5 ? 2 : i == 2 || i == 4 ? 0 : 1;
    if (!m->grid[L] || o->w[i] != m->gw[L] * 8 || o->h[i] != m->gh[L] * 8) continue;
    for (int y = 0; y < o->h[i]; y++)
      for (int x = 0; x < o->w[i]; x++) {
        const uint32_t c = m->grid[L][(size_t)(y >> 3) * m->gw[L] + (x >> 3)]; CtMapTile t;
        if (!(c & CT_CELL_ON) || ((c & CT_CELL_PRIO) != 0) != (i >= 3) || !s_whole->tile(CtMapCellId(m, L, c), CT_CELL_BASE(c), -1, 0, &t)) continue;
        const int v = tilePixel(s_whole, &t, c, x & 7, y & 7, 0); const size_t q = (size_t)y * o->w[i] + x;
        ((uint8_t*)o->cov[i])[q] = v != 0;
        uint8_t own[3]; if (v) memcpy((uint8_t*)o->rgb[i] + q * 3, colourOf(m, inRow(c, v), own), 3);
      }
  }
}
void CtMapLayersAlone(const CtMapLayers* m, int layer, CtMapLayers* out) {
  *out = *m;
  out->s.mainT = layer & ~m->vramOff; out->s.subT = 0; out->s.blendEn = 0; out->s.backEn = 0;
}
// Where layer L's row y starts in its map, at canvas column x0: the cells of the row, the pixel in it, its line.
static const uint32_t* layerRowFrom(const CtMapLayers* m, int L, int x0, int y, int* sx, int* ly) {
  int x = x0 + m->ox[L];
  if (L == 2 && y >= m->rowY0 && y - m->rowY0 < m->rowN) x += m->rowDx[y - m->rowY0];
  *sx = wrap(x, m->gw[L] * 8); *ly = wrap(y + m->oy[L], m->gh[L] * 8);
  return m->grid[L] + (size_t)(*ly >> 3) * m->gw[L];
}
// The pixels of the row that the tilemap in VRAM has over the map (CtMapRing), or NULL: none of these n.
static const uint8_t* layerMask(const CtMapLayers* m, int L, int x0, int y, int n) {
  const uint8_t* mask = m->ring[L].mask ? m->ring[L].mask + (size_t)y * m->W + x0 : NULL; int k = 0;
  while (mask && k < n && !mask[k]) k++;
  return mask && k < n ? mask : NULL;
}

// Layer L's colours along canvas row y from x0, n of them: the palette entry of each pixel (0 = nothing there) and its
// priority. By the cell where nothing but the layer's scroll decides it, else pixel by pixel. `art`: set where a cell has
// other art (`sub`).
static void layerRow(const CtMapLayers* m, const CtMapSub* sub, int L, int x0, int y, int n, int* idx, uint8_t* pri, uint8_t* art) {
  memset(idx, 0, (size_t)n * sizeof *idx);
  if (!m->grid[L]) return;
  const uint8_t* const mask = layerMask(m, L, x0, y, n);
  if (mask || ((m->still & (1 << L)) && m->W > 256)) {
    for (int x = 0; x < n; x++) {
      int px, py; const uint32_t c = cellAt(m, L, x0 + x, y, 1, &px, &py);
      if (!(c & CT_CELL_ON)) continue;
      const int v = sub ? subPixel(m, sub, L, c, x0 + x, y, px, py, art ? art + x : NULL) : cellPixel(m, L, c, px, py);
      if (v) { idx[x] = inRow(c, v); pri[x] = (c & CT_CELL_PRIO) != 0; }
    }
    return;
  }
  int sx, ly; const int GW = m->gw[L] * 8; const uint32_t* row = layerRowFrom(m, L, x0, y, &sx, &ly);
  for (int x = 0; x < n; ) {
    const uint32_t c = row[sx >> 3]; int px = sx & 7, k = 8 - px; if (k > n - x) k = n - x;
    CtMapTile t;
    if ((c & CT_CELL_ON) && sub && sub->tile(CtMapCellId(m, L, c), CT_CELL_BASE(c), m->meta[L][(size_t)(ly >> 3) * m->gw[L] + (sx >> 3)],
                                             ((ly >> 3) & 1) * 2 + ((sx >> 3) & 1), &t)) {
      const int p = (c & CT_CELL_PRIO) != 0, base = CT_CELL_BASE(c), step = c & CT_CELL_FX ? -sub->n : sub->n;
      int at = tilePlace(sub, &t, c, px, ly & 7, 0);
      if (art) memset(art + x, 1, (size_t)k);
      if (t.rgb) for (int q = 0; q < k; q++, at += step) { const int v = artAt(&t, at); if (v) { idx[x + q] = v; pri[x + q] = (uint8_t)p; } }
      else for (int q = 0; q < k; q++, at += step) { const int v = t.px[at]; if (v) { idx[x + q] = base + v; pri[x + q] = (uint8_t)p; } }
    } else if (c & CT_CELL_ON) {
      const uint8_t* s = m->chr[L] + (size_t)CT_CELL_CHAR(c) * 64 + (c & CT_CELL_FY ? 7 - (ly & 7) : ly & 7) * 8;
      const int base = CT_CELL_BASE(c), p = (c & CT_CELL_PRIO) != 0;
      for (int q = 0; q < k; q++) { const int v = s[c & CT_CELL_FX ? 7 - (px + q) : px + q]; if (v) { idx[x + q] = base + v; pri[x + q] = (uint8_t)p; } }
    }
    x += k; sx += k; if (sx >= GW) sx -= GW;
  }
}
// What stands on a pixel of the two screens, for the layers either shows (`all`, BG1-3 = 1, 2, 4) and what each has there (2 bits
// a layer from BG1: 0 nothing, 1 a tile, 2 a priority tile): main, sub = the top layer, 1-3 (0: none); their levels.
typedef struct { uint8_t main, sub, mainLvl, subLvl; } Top;
static Top s_top[8][8][64];                           // [main screen's layers][sub screen's][what is there]
static void topsMake(void) {
  static const uint8_t place[3][3] = { { 0, 3, 5 }, { 0, 2, 4 }, { 0, 1, 6 } };   // from front to back: BG3.1 6, BG1.1 5, BG2.1 4,
  static const uint8_t lvlOf[7] = { 0, 1, 2, 2, 3, 3, 4 };                        //  BG1.0 3, BG2.0 2, BG3.0 1
  if (s_top[7][7][1].main) return;
  for (int i = 0; i < 8 * 8 * 64; i++) {
    Top t = { 0, 0, 0, 0 }; int mr = 0, sr = 0;
    for (int L = 0; L < 3; L++) {
      const int r = (i >> (2 * L) & 3) < 3 ? place[L][i >> (2 * L) & 3] : 0;
      if ((i >> 9 & 7 & (1 << L)) && r > mr) { mr = r; t.main = (uint8_t)(L + 1); }
      if ((i >> 6 & 7 & (1 << L)) && r > sr) { sr = r; t.sub = (uint8_t)(L + 1); }
    }
    t.mainLvl = lvlOf[mr]; t.subLvl = lvlOf[sr];
    s_top[i >> 9][i >> 6 & 7][i & 63] = t;
  }
}
// The planes of n canvas pixels (at most BLK) from (x0, y), into `cv` from its place `at` on.
enum { BLK = 32 };
static void rowDraw(const CtMapLayers* m, const CtMapSub* sub, int off, int x0, int y, int n, CtMapRow cv, size_t at) {
  const int mt = m->s.mainT & ~off, st = m->s.subT & ~off, all = mt | st;
  static const uint8_t bitOf[4] = { 0, 1, 2, 4 };
  if (m->glow) {                                      // (a mod's row takes its neighbour: the pixel's own rule)
    int none[BLK]; uint8_t pri[BLK];
    for (int L = 0; cv.art && L < 3; L++) if (all & (1 << L)) layerRow(m, sub, L, x0, y, n, none, pri, cv.art + at);
    for (int x = 0; x < n; x++) {
      const size_t q = at + x;
      CtMapPixel p; pixelAt(m, sub, off, x0 + x, y, &p);
      memcpy(cv.rgb + q * 3, p.rgb, 3); memcpy(cv.pre + q * 3, p.pre, 3); memcpy(cv.sub + q * 3, p.sub, 3);
      cv.cov[q] = p.cov; cv.subCov[q] = p.subCov; cv.mainLvl[q] = p.mainLvl; cv.subLvl[q] = p.subLvl; cv.prio[q] = p.fgPrio; cv.mot[q] = p.motCov;
    }
    return;
  }
  int idx[3][BLK]; uint8_t pri[3][BLK], key[BLK] = { 0 };
  for (int L = 0; L < 3; L++) {
    if (!(all & (1 << L))) continue;
    layerRow(m, sub, L, x0, y, n, idx[L], pri[L], cv.art ? cv.art + at : NULL);
    for (int x = 0; x < n; x++) key[x] |= (uint8_t)((idx[L][x] ? 1 + (pri[L][x] != 0) : 0) << (2 * L));
  }
  const Top* const top = s_top[mt & 7][st & 7];
  static const uint8_t none[3] = { 0, 0, 0 };
  const uint8_t* const back = m->s.backdrop; const int backEn = m->s.backEn != 0, blendEn = m->s.blendEn;
  uint8_t* rgb = cv.rgb + at * 3, * pre = cv.pre + at * 3, * under = cv.sub + at * 3;
  for (int x = 0; x < n; x++, rgb += 3, pre += 3, under += 3) {
    const size_t q = at + x; const Top t = top[key[x]]; uint8_t own[2][3];
    const uint8_t* const mp = t.main ? colourOf(m, idx[t.main - 1][x], own[0]) : none;
    const uint8_t* const sp = t.sub ? colourOf(m, idx[t.sub - 1][x], own[1]) : none;
    const uint8_t* const shown = t.main ? mp : back;
    const int cov = bitOf[t.main], bdMath = !t.main && t.sub && backEn;
    memcpy(pre, mp, 3); memcpy(under, sp, 3);
    if (t.sub && (t.main ? (cov & blendEn) != 0 : bdMath)) mathPixel(m, shown, sp, rgb); else memcpy(rgb, shown, 3);
    cv.cov[q] = (uint8_t)cov; cv.subCov[q] = bitOf[t.sub]; cv.mainLvl[q] = t.mainLvl; cv.subLvl[q] = t.subLvl;
    cv.prio[q] = ((all & 1) && (key[x] & 3) == 2) || ((all & 2) && (key[x] >> 2 & 3) == 2);
    cv.mot[q] = t.main ? (uint8_t)cov : bdMath ? bitOf[t.sub] : 0;
  }
}
void CtMapRowAt(const CtMapLayers* m, const CtMapSub* sub, int off, int x, int y, int n, const CtMapRow* out) {
  y = wrap(y, m->H);
  for (int at = 0; at < n; ) {
    const int cx = wrap(x + at, m->W); int k = m->W - cx < BLK ? m->W - cx : BLK; if (k > n - at) k = n - at;
    rowDraw(m, sub, off, cx, y, k, *out, (size_t)at);
    at += k;
  }
}

// ---- a row of other art, all its points at once ----
// What CtMapRowAt gives at each `sub->i` of a row, as one row of n * sub->n points: a point is its layer picture's place, front
// to back (topsMake: BG3.1 6 ... BG3.0 1), in the top byte over its colour (B, G, R down), 0 = nothing there, so the front one of
// two is the greater number.
enum { HD_MAX = 256 };                                // (pixels at a time)
static const uint8_t kPlace[3][2] = { { 3, 5 }, { 2, 4 }, { 1, 6 } };   // [layer][priority]
static uint32_t pack(const uint8_t* rgb) { return rgb[0] | (uint32_t)rgb[1] << 8 | (uint32_t)rgb[2] << 16; }
int CtMapHdInksMake(const CtMapLayers* m, CtMapHdInks* o) {
  if (m->glow) return 0;                              // (a mod's row takes its neighbour: CtMapRowAt's)
  for (int L = 0; L < 3; L++)
    for (int p = 0; p < 2; p++)
      for (int v = 0; v < 128; v++) o->ink[L][p][v] = v % (L == 2 ? 4 : 16) ? pack(m->pal[v]) | (uint32_t)kPlace[L][p] << 24 : 0;
  return 1;
}
// One point of a cell's art: its place in the art, `at`.
static uint32_t hdPoint(const CtMapTile* t, int at, const uint32_t* ink, uint32_t place) {
  const int v = t->rgb ? artAt(t, at) : t->px[at];
  return v & OWN ? ((uint32_t)v & 0xFFFFFF) | place : ink[v];
}
static void layerRowHd(const CtMapLayers* m, const CtMapHdInks* inks, const CtMapSub* sub, int L, int x0, int y, int n, uint32_t* to, uint8_t* art) {
  const int k = sub->n;
  memset(to, 0, (size_t)n * k * sizeof *to);
  if (!m->grid[L]) return;
  const uint8_t* const mask = layerMask(m, L, x0, y, n);
  const int still = (m->still & (1 << L)) && m->W > 256;
  if (mask || still) {                                // pixel by pixel, as layerRow
    for (int x = 0; x < n; x++) {
      int px, py, meta, corner; const uint32_t c = CtMapCellAt(m, L, x0 + x, y, &px, &py, &meta, &corner);
      if (!(c & CT_CELL_ON)) continue;
      const int p = (c & CT_CELL_PRIO) != 0; const uint32_t* const ink = inks->ink[L][p] + CT_CELL_BASE(c); CtMapTile t;
      if (!sub->tile(CtMapCellId(m, L, c), CT_CELL_BASE(c), meta, corner, &t)) {
        const uint32_t v = ink[cellPixel(m, L, c, px, py)];
        for (int i = 0; i < k; i++) to[x * k + i] = v;
        continue;
      }
      if (art) art[x] = 1;
      for (int i = 0; i < k; i++) {
        const CtMapSub s = { k, i, sub->j, sub->tile };
        to[x * k + i] = hdPoint(&t, tilePlace(&s, &t, c, px, py, still && stillStep(m, x0 + x) >= 256), ink, (uint32_t)kPlace[L][p] << 24);
      }
    }
    return;
  }
  int sx, ly; const int GW = m->gw[L] * 8; const uint32_t* row = layerRowFrom(m, L, x0, y, &sx, &ly);
  for (int x = 0; x < n; ) {
    const uint32_t c = row[sx >> 3]; const int px = sx & 7; int w = 8 - px; if (w > n - x) w = n - x;
    if (c & CT_CELL_ON) {
      const int p = (c & CT_CELL_PRIO) != 0, base = CT_CELL_BASE(c), step = c & CT_CELL_FX ? -1 : 1;
      const uint32_t* const ink = inks->ink[L][p] + base; uint32_t* d = to + x * k; CtMapTile t;
      if (sub->tile(CtMapCellId(m, L, c), base, m->meta[L][(size_t)(ly >> 3) * m->gw[L] + (sx >> 3)], ((ly >> 3) & 1) * 2 + ((sx >> 3) & 1), &t)) {
        const CtMapSub s = { k, 0, sub->j, sub->tile };
        const int at = tilePlace(&s, &t, c, px, ly & 7, 0);
        if (art) memset(art + x, 1, (size_t)w);
        if (t.rgb) for (int q = 0; q < w * k; q++) d[q] = hdPoint(&t, at + q * step, ink, (uint32_t)kPlace[L][p] << 24);
        else { const uint8_t* const from = t.px + at; for (int q = 0; q < w * k; q++) d[q] = ink[from[q * step]]; }
      } else
        for (int q = 0; q < w; q++) { const uint32_t v = ink[cellPixel(m, L, c, px + q, ly & 7)]; for (int i = 0; i < k; i++) *d++ = v; }
    }
    x += w; sx += w; if (sx >= GW) sx -= GW;
  }
}
// The colour math of five bits a colour, on the three at once (mathPixel).
static uint32_t mathPoint(uint32_t d, uint32_t s, int subOp, int half) {
  d = d >> 3 & 0x1F1F1F; s = s >> 3 & 0x1F1F1F;
  uint32_t r = subOp ? (d | 0x202020) - s : d + s;    // (bit 5 of each: no borrow; past 31)
  const uint32_t top = (r >> 5 & 0x010101) * 31;
  if (subOp) { r = r & 0x1F1F1F & top; if (half) r = r >> 1 & 0x0F0F0F; }
  else if (half) r = r >> 1 & 0x1F1F1F;
  else r = (r | top) & 0x1F1F1F;
  return r << 3 | (r >> 2 & 0x070707);
}
enum { BLOCK = 8 };                                   // (a fixed count: the compiler does them together)
static void nearer(uint32_t* to, const uint32_t* other, int n) {
  for (int x = 0; x < n; x += BLOCK)
    for (int q = 0; q < BLOCK; q++) { const int32_t a = (int32_t)to[x + q], b = (int32_t)other[x + q]; to[x + q] = (uint32_t)(a > b ? a : b); }
}
// fieldColWindowApply's work on a map's pixel, on the points of a row.
static void afterRow(const CtMapHdMath* a, const uint32_t* top, const uint32_t* under, uint32_t* to, int n) {
  const uint32_t fix = (a->fix[0] | (uint32_t)a->fix[1] << 8 | (uint32_t)a->fix[2] << 16) << 3, back = pack(a->back);
  uint8_t on[8] = { (a->on & 0x20) != 0 };
  for (int L = 0; L < 3; L++) on[kPlace[L][0]] = on[kPlace[L][1]] = (a->on >> L) & 1;
  for (int x = 0; x < n; x++) {
    const uint32_t s = under ? under[x] : 0;
    if (a->sub && s) to[x] = top[x] ? top[x] : back;
    if (a->kept || !on[top[x] >> 24] || (a->held && s)) continue;
    to[x] = a->sub && s ? mathPoint(to[x], s, a->subOp, a->half) : mathPoint(to[x], fix, a->subOp, a->halfFix);
  }
}
static void rowDrawHd(const CtMapLayers* m, const CtMapHdInks* inks, const CtMapSub* sub, int off, const CtMapHdMath* after, int x0, int y, int n, uint8_t* rgb, uint8_t* cov, uint8_t* art) {
  const int mt = m->s.mainT & ~off & 7, st = m->s.subT & ~off & 7, all = mt | st, w = n * sub->n;
  uint32_t lay[HD_MAX * 4 + BLOCK], front[HD_MAX * 4 + BLOCK], under[HD_MAX * 4 + BLOCK];
  const int math = st && (m->s.backEn || (m->s.blendEn & mt));
  const uint32_t back = pack(m->s.backdrop); const int both = math || (after && st);
  uint32_t top[HD_MAX * 4 + BLOCK];                   // (for `after`: the main screen before the math)
  int in = 0, inUnder = 0;                            // (what each screen has so far)
  for (int L = 0; L < 3; L++) {
    if (!(all & (1 << L))) continue;
    const int main = (mt >> L) & 1, other = both && (st >> L) & 1;
    uint32_t* const to = main && !in ? front : lay;
    layerRowHd(m, inks, sub, L, x0, y, n, to, art);
    if (other) { if (inUnder) nearer(under, to, w); else memcpy(under, to, (size_t)w * sizeof *to); inUnder = 1; }
    if (main) { if (in) nearer(front, to, w); in = 1; }
  }
  if (!in) memset(front, 0, (size_t)w * sizeof *front);
  if (both && !inUnder) memset(under, 0, (size_t)w * sizeof *under);
  if (cov) { static const uint8_t bit[8] = { 0, 4, 2, 1, 2, 1, 4 }; for (int x = 0; x < w; x++) cov[x] = bit[front[x] >> 24]; }   // (by the place)
  if (after) memcpy(top, front, (size_t)w * sizeof *top);
  if (math) {
    uint8_t on[8] = { m->s.backEn != 0 };             // (by the place in front: whether its layer takes the math)
    for (int L = 0; L < 3; L++) on[kPlace[L][0]] = on[kPlace[L][1]] = (m->s.blendEn >> L) & 1;
    for (int x = 0; x < w; x++) {
      const uint32_t f = front[x] ? front[x] : back;
      front[x] = under[x] && on[front[x] >> 24] ? mathPoint(f, under[x], m->s.subOp != 0, m->s.half != 0) : f;
    }
  } else for (int x = 0; x < w; x += BLOCK)
    for (int q = 0; q < BLOCK; q++) { const uint32_t f = front[x + q]; front[x + q] = f ? f : back; }
  if (after) afterRow(after, top, both ? under : NULL, front, w);
  for (int x = 0; x < w - 1; x++) memcpy(rgb + x * 3, front + x, 4);
  memcpy(rgb + (w - 1) * 3, front + w - 1, 3);
}
void CtMapRowHd(const CtMapLayers* m, const CtMapHdInks* inks, const CtMapSub* sub, int off, const CtMapHdMath* after, int x, int y, int n, uint8_t* rgb, uint8_t* cov, uint8_t* art) {
  y = wrap(y, m->H);
  for (int at = 0; at < n; ) {
    const int cx = wrap(x + at, m->W); int k = m->W - cx < HD_MAX ? m->W - cx : HD_MAX; if (k > n - at) k = n - at;
    rowDrawHd(m, inks, sub, off, after, cx, y, k, rgb + (size_t)at * sub->n * 3, cov ? cov + (size_t)at * sub->n : NULL, art ? art + at : NULL);
    at += k;
  }
}

// ---- the canvas ----
static CtMapCanvas cv;
// One buffer for the whole run, of the largest map there is (64 x 64 tiles) from the first: it was freed and asked for
// again at every room of another size, and a system out of memory then refused it in the middle of a game.
enum { CANVAS_MAX = 1024 * 1024 };
static size_t s_canvasCap;
static int canvasSize(int W, int H) {
  if (cv.rgb && cv.W == W && cv.H == H) return 1;
  const size_t n = (size_t)W * H, blocks = (size_t)((W + BLK - 1) / BLK) * ((H + BLK - 1) / BLK);
  if (!cv.rgb || n > s_canvasCap || blocks > s_canvasCap) {
    const size_t cap = n > CANVAS_MAX ? n : CANVAS_MAX;
    free(cv.rgb); free(cv.done); cv.rgb = cv.done = NULL; cv.gen = 0;
    cv.rgb = (uint8_t*)CtNeed(cap * 15); cv.done = (uint8_t*)CtNeed(cap); s_canvasCap = cap;
    if (getenv("CT_MAPDBG")) printf("mapcanvas: %u bytes for the run\n", (unsigned)(cap * 16));
  }
  memset(cv.rgb, 0, n * 15);
  cv.pre = cv.rgb + n * 3; cv.sub = cv.pre + n * 3;
  cv.cov = cv.sub + n * 3; cv.subCov = cv.cov + n; cv.mainLvl = cv.subCov + n; cv.subLvl = cv.mainLvl + n; cv.prio = cv.subLvl + n; cv.mot = cv.prio + n;
  cv.W = W; cv.H = H;
  return 1;
}
static int canvasBlocks(void) { return ((cv.W + BLK - 1) / BLK) * ((cv.H + BLK - 1) / BLK); }
static void canvasAgain(void) { if (cv.done) memset(cv.done, 0, (size_t)canvasBlocks()); }
static CtMapSeen s_seen[3]; static int s_plain;               // the last bake's cells; it was no more than them
long gMapBlocks[2];
static int layerOn(const CtMapLayers* m, int L) { return (m->s.mainT | m->s.subT) >> L & 1; }
// The blocks the last bake composed that this one shows alike stay. A map that is more than its layers' cells at their places --
// the tilemap's own words, a scroll a line at a time, the glow's row, other art, a still backdrop that looks different -- is
// composed again, and so is one whose screens, math or places changed. A layer on neither screen counts for nothing: the day it
// is on one, the screens have changed.
static void canvasKeep(const CtMapLayers* m) {
  static CtMapLayers was;
  CtMapLayers k = *m; int look[3], full = 0, had = 0; const int blocks = canvasBlocks();
  k.pal = NULL; k.ids = NULL; k.rowDx = NULL; k.ringCx = k.ringCy = 0;
  for (int L = 0; L < 3; L++) {
    k.grid[L] = NULL; k.chr[L] = NULL; k.meta[L] = NULL;
    if (layerOn(m, L)) { look[L] = CtMapSeenLook(&s_seen[L], m, L); full |= look[L] == 2 || (look[L] && (m->still & (1 << L))); continue; }
    look[L] = k.gw[L] = k.gh[L] = k.nchr[L] = k.ox[L] = k.oy[L] = 0; memset(&k.ring[L], 0, sizeof k.ring[L]); k.still &= ~(1 << L);
    if (L == 2) k.rowN = k.rowY0 = 0;
  }
  const int plain = !k.rowN && !k.glow && !k.ring[0].mask && !k.ring[1].mask && !k.ring[2].mask;
  for (int b = 0; b < blocks; b++) { had += cv.done[b] != 0; if (cv.done[b] == 2) cv.done[b] = 0; }
  if (full || !plain || !s_plain || s_whole || memcmp(&k, &was, sizeof k)) canvasAgain();
  else if (look[0] | look[1] | look[2]) {
    const int bw = (cv.W + BLK - 1) / BLK;
    for (int b = 0; b < blocks; b++)
      for (int L = 0; L < 3 && cv.done[b]; L++) {
        if (!look[L]) continue;
        const int gw = m->gw[L], gh = m->gh[L], x = wrap(b % bw * BLK + m->ox[L], gw * 8), y = wrap(b / bw * BLK + m->oy[L], gh * 8);
        for (int r = 0; r < ((y & 7) + BLK + 7) >> 3 && cv.done[b]; r++)
          for (int c = 0; c < ((x & 7) + BLK + 7) >> 3; c++)
            if (CtMapSeenStale(&s_seen[L], m->grid[L][(size_t)(((y >> 3) + r) % gh) * gw + ((x >> 3) + c) % gw])) { cv.done[b] = 0; break; }
      }
  }
  for (int b = 0; b < blocks; b++) { gMapBlocks[0] += cv.done[b]; had -= cv.done[b]; }
  gMapBlocks[1] += had;
  memcpy(&was, &k, sizeof was); s_plain = plain;
}
int CtMapCanvasBake(void* scene) {
  CtMapVerifyBake();
  topsMake();
  const uint32_t gen = CtFieldSceneCommit(scene);
  CtMapLayers m;
  if (!gen || !CtFieldSceneMapLayers(scene, &m) || m.W <= 0 || m.H <= 0) return 0;
  const int same = cv.rgb && cv.W == m.W && cv.H == m.H;
  if (!canvasSize(m.W, m.H)) return 0;
  if (!same) canvasAgain();
  cv.m = m; cv.gen = gen;
  canvasKeep(&m);
  // CT_MAPPOISON: what no frame asked for is magenta, so a pass that reads it shows (a check's).
  static int poison = -1; if (poison < 0) poison = getenv("CT_MAPPOISON") != NULL;
  if (poison) { canvasAgain(); memset(cv.rgb, 0xA5, (size_t)m.W * m.H * 15); for (size_t i = 0; i < (size_t)m.W * m.H; i++) { cv.rgb[i * 3] = cv.rgb[i * 3 + 2] = 255; cv.rgb[i * 3 + 1] = 0; } }
  return 1;
}
const CtMapCanvas* CtMapCanvasOf(void* scene) { return scene && cv.rgb && cv.gen && cv.gen == CtFieldSceneBakeGen(scene) ? &cv : NULL; }
void CtMapCanvasBlock(int block, const CtMapRow* to) {
  const int bw = (cv.W + BLK - 1) / BLK, x0 = block % bw * BLK, y0 = block / bw * BLK;
  const int n = cv.W - x0 < BLK ? cv.W - x0 : BLK, y1 = y0 + BLK < cv.H ? y0 + BLK : cv.H;
  for (int y = y0; y < y1; y++) rowDraw(&cv.m, s_whole, 0, x0, y, n, *to, (size_t)y * cv.W + x0);
}
enum { TODO = 1024 };                                   // (blocks composed at a time: a room of 1024 x 1024 whole)
void CtMapCanvasNeed(int x, int y, int w, int h) {
  if (!cv.rgb || !cv.gen || w <= 0 || h <= 0 || g_picUnseen) return;   // (unseen: the blocks stay to be composed)
  if (w >= cv.W) { x = 0; w = cv.W; }
  if (h >= cv.H) { y = 0; h = cv.H; }
  const int bw = (cv.W + BLK - 1) / BLK, bh = (cv.H + BLK - 1) / BLK;
  x = wrap(x, cv.W); y = wrap(y, cv.H);
  const CtMapRow to = { cv.rgb, cv.pre, cv.sub, cv.cov, cv.subCov, cv.mainLvl, cv.subLvl, cv.prio, cv.mot, NULL };
  int late = -1, todo[TODO], n = 0, i;
  for (int b = 0; b <= bw * bh; b++) {                 // (a block under the rectangle, or under what of it wraps)
    const int bx = b % bw * BLK, by = b / bw * BLK;
    if (b < bw * bh && !cv.done[b] && ((bx + BLK > x && bx < x + w) || bx < x + w - cv.W) && ((by + BLK > y && by < y + h) || by < y + h - cv.H)) todo[n++] = b;
    if (!n || (n < TODO && b < bw * bh)) continue;
    // (the scene can have moved on since its bake: such a block is no picture of what the next one compares with)
    if (late < 0) { late = 0; for (int L = 0; L < 3; L++) late |= layerOn(&cv.m, L) && !CtMapSeenSame(&s_seen[L], &cv.m, L); }
    #pragma omp parallel for schedule(dynamic, 2) if (n > 8)
    for (i = 0; i < n; i++) { CtMapCanvasBlock(todo[i], &to); cv.done[todo[i]] = (uint8_t)(1 + late); }
    n = 0;
  }
}
void CtMapCanvasForget(void) { CtMapVerifyBake(); cv.gen = 0; s_plain = 0; }
void CtMapCanvasNeedAll(void) { CtMapCanvasNeed(0, 0, cv.W, cv.H); }

// ---- the check ----
enum { CK_PLAIN, CK_ROWS, CK_CELLS, CK_LINES, CK_STILL, CK_GLOW, CK_N };
static const char* const kCase[CK_N] = { "plain", "bg3rows", "cells", "bg2lines", "still", "glow" };
enum { PL_RGB, PL_PRE, PL_SUB, PL_COV, PL_SUBCOV, PL_LVL, PL_SUBLVL, PL_PRIO, PL_MOT, PL_N };
static const char* const kPlane[PL_N] = { "rgb", "pre", "sub", "cov", "subcov", "lvl", "sublvl", "prio", "mot" };
static long frames[CK_N], bad[CK_N], plane[PL_N], skipped, told;
static void checkTotals(void) {
  printf("layercheck:");
  for (int c = 0; c < CK_N; c++) printf("%s %s %ld frames %ld differ", c ? "," : "", kCase[c], frames[c], bad[c]);
  printf("; planes");
  for (int k = 0; k < PL_N; k++) printf(" %s %ld", kPlane[k], plane[k]);
  printf("; %ld frames with another canvas\n", skipped);
  fflush(stdout);
}
void CtMapLayersCheck(void* scene, const CtMapLayers* m, const CtFrameMap* map, int frameNo, int loc) {
  static int once; if (!once) { once = 1; atexit(checkTotals); }
  static uint8_t* rgb; static uint8_t* prio; static int W, H; static uint32_t gen;
  if (!rgb || gen != map->gen) { free(rgb); free(prio); prio = NULL; rgb = CtFieldSceneBake(scene, &W, &H, &prio); gen = map->gen; }
  int covW = 0, covH = 0; const uint8_t* mlvl = NULL; const uint8_t* slvl = NULL; const uint8_t* scov = NULL;
  const uint8_t* cov = CtFieldSceneCoverage(scene, &covW, &covH); const uint8_t* mot = CtFieldSceneMotionCoverage(scene);
  const uint8_t* pre = CtFieldSceneMainPre(scene, NULL, NULL, NULL); const uint8_t* sub = CtFieldSceneScreens(scene, &scov, NULL, NULL, NULL, NULL);
  if (!rgb || !map->rgb || m->W != W || m->H != H || covW != W || covH != H || map->W != W || map->H != H || !!sub != !!map->subRgb ||
      !CtFieldSceneObjLevels(scene, &mlvl, &slvl)) { skipped++; return; }
  // A frame counts under every case it has; "plain" is a frame with none of them.
  const int has[CK_N] = { 0, m->rowN > 0, m->ring[0].mask || m->ring[1].mask || m->ring[2].mask, m->ring[1].lh != NULL, m->still != 0, m->glow };
  const int plain = !has[CK_ROWS] && !has[CK_CELLS] && !has[CK_STILL] && !has[CK_GLOW];
  long nb = 0, pb[PL_N] = { 0 };
  for (int y = 0; y < map->ch; y++)
    for (int x = 0; x < map->cw; x++) {
      const int cx = map->camX + x + map->lineD[y][0], cy = map->camY + y + map->lineD[y][1];
      const size_t q = ctFrameMapWrap(map, cx, cy);
      CtMapPixel p; CtMapPixelAt(m, 0, cx, cy, &p);
      #define NE3(a, b, c) (memcmp((a), (b) + q * 3, 3) || memcmp((c) + q * 3, (b) + q * 3, 3))
      #define NE1(a, b, c) ((a) != (b)[q] || (c)[q] != (b)[q])
      const int d[PL_N] = { NE3(p.rgb, rgb, map->rgb), NE3(p.pre, pre, map->mainPre), sub && NE3(p.sub, sub, map->subRgb),
        NE1(p.cov, cov, map->cov), sub && NE1(p.subCov, scov, map->subCov), NE1(p.mainLvl, mlvl, map->mainLvl),
        NE1(p.subLvl, slvl, map->subLvl), NE1(p.fgPrio, prio, map->fgPrio), NE1(p.motCov, mot, map->motCov) };
      int any = 0;
      for (int k = 0; k < PL_N; k++) if (d[k]) { pb[k]++; any = 1; }
      nb += any;
    }
  for (int k = 0; k < PL_N; k++) plane[k] += pb[k];
  for (int c = 0; c < CK_N; c++)
    if (c == CK_PLAIN ? plain : has[c]) { frames[c]++; bad[c] += nb; }
  if (nb && told++ < 20) {
    printf("layercheck: f%d scene %03X differs: %ld px (", frameNo, loc, nb);
    for (int k = 0; k < PL_N; k++) if (pb[k]) printf(" %s %ld", kPlane[k], pb[k]);
    printf(" )\n");
  }
}
