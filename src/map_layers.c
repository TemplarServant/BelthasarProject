// map_layers.c -- a pixel of the field's map from its layers (map_layers.h). Each rule names the bake's (scene.c).
#include "map_layers.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const int kLay[6] = { 2, 1, 0, 1, 0, 2 };              // CtSceneLayers' order: the layer...
static const uint8_t kBit[6] = { 4, 2, 1, 2, 1, 4 };          // ...its bit
static const uint8_t kLvl[6] = { 1, 2, 2, 3, 3, 4 };          // ...and its level against the sprites (scene.c BG_OBJ_LVL)

static int wrap(int v, int n) { v %= n; return v < 0 ? v + n : v; }

// The column a still backdrop shows at canvas column c (scene.c stillCol).
static int stillColumn(const CtMapLayers* m, int c) {
  int s = wrap(c - m->stillVw, m->W);
  if (s >= 256 + (m->W - 256) / 2) s -= m->W;
  s = wrap(s, 512);
  return wrap(m->stillVx + (s >= 256 ? 511 - s : s), m->W);
}
// The cells' picture's column (row) for canvas distance d from the screen's first pixel: the margin before the screen is
// the canvas's end, unless the canvas is no wider than the screen.
static int ringAt(int d, int canvas, int screen) {
  d = wrap(d, canvas);
  if (d >= screen && d >= canvas - CT_MAP_RING_M) d -= canvas;
  return d + CT_MAP_RING_M;
}
// Layer picture i's pixel at canvas (x, y), both inside the canvas; NULL = nothing there. rows = BG3's line scroll counts.
static const uint8_t* layerAt(const CtMapLayers* m, int i, int x, int y, int rows) {
  const int L = kLay[i];
  if (!m->s.rgb[i] || !m->s.cov[i] || m->s.w[i] <= 0 || m->s.h[i] <= 0) return NULL;
  if ((m->still & kBit[i]) && m->W > 256) x = stillColumn(m, x);    // (draw_pass: drawn apart -- no rows, no cells)
  else {
    if (m->ringMask[L] && m->ringMask[L][(size_t)y * m->W + x]) {   // the tilemap's cell, not the map's (draw_ring)
      const int rx = ringAt(x - m->ringCx, m->W, 256), ry = ringAt(y - m->ringCy, m->H, 224);
      if (rx >= CT_MAP_RING_W || ry >= CT_MAP_RING_H) return NULL;
      const size_t q = (size_t)ry * CT_MAP_RING_W + rx;
      return m->ringCov[i][q] ? m->ringRgb[i] + q * 3 : NULL;
    }
    if (rows && L == 2 && y >= m->rowY0 && y - m->rowY0 < m->rowN) x += m->rowDx[y - m->rowY0];
  }
  const size_t q = (size_t)wrap(y + m->oy[L], m->s.h[i]) * m->s.w[i] + wrap(x + m->ox[L], m->s.w[i]);
  return m->s.cov[i][q] ? m->s.rgb[i] + q * 3 : NULL;
}
// A screen's top layer picture at (x, y), -1 = none.
static int screenTop(const CtMapLayers* m, int targets, int x, int y, int rows, const uint8_t** px) {
  for (int i = 5; i >= 0; i--)
    if ((targets & kBit[i]) && (*px = layerAt(m, i, x, y, rows))) return i;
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
void CtMapPixelAt(const CtMapLayers* m, int off, int x, int y, CtMapPixel* o) {
  const int mt = m->s.mainT & ~off, st = m->s.subT & ~off;
  const uint8_t* mp = NULL; const uint8_t* sp = NULL;
  memset(o, 0, sizeof *o);
  x = wrap(x, m->W); y = wrap(y, m->H);
  const int mi = screenTop(m, mt, x, y, 1, &mp), si = screenTop(m, st, x, y, 1, &sp);
  if (mi >= 0) { o->cov = kBit[mi]; o->mainLvl = kLvl[mi]; }
  if (si >= 0) { o->subCov = kBit[si]; o->subLvl = kLvl[si]; memcpy(o->sub, sp, 3); }
  for (int i = 3; i <= 4 && !o->fgPrio; i++)                   // BG1 / BG2's priority tiles, on either screen
    if (((mt | st) & kBit[i]) && layerAt(m, i, x, y, 1)) o->fgPrio = 1;
  if (m->glow && (st & 4) && o->cov == 1 && (o->subCov & 4) && y + 1 < m->H &&      // the glow's lowest row: what the
      !layerAt(m, 2, x, y + 1, 0) && !layerAt(m, 4, x, y + 1, 0)) {                 //  main screen holds under BG1
    const int u = screenTop(m, mt & ~1, x, y, 0, &mp);
    o->cov = u >= 0 ? kBit[u] : 0; o->fgPrio = 0;
    if (u < 0) mp = NULL;
  }
  if (mp) memcpy(o->pre, mp, 3);
  const int bdMath = !o->cov && sp && m->s.backEn;             // (the backdrop takes the sub pixel: CGADSUB bit 5)
  o->motCov = o->cov ? o->cov : bdMath ? o->subCov : 0;
  if (o->cov ? (o->cov & m->s.blendEn) && sp : bdMath) mathPixel(m, o->cov ? mp : m->s.backdrop, sp, o->rgb);
  else memcpy(o->rgb, o->cov ? mp : m->s.backdrop, 3);
}
void CtMapLayersAlone(const CtMapLayers* m, int layer, CtMapLayers* out) {
  *out = *m;
  out->s.mainT = layer & ~m->vramOff; out->s.subT = 0; out->s.blendEn = 0; out->s.backEn = 0;
}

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
void CtMapLayersCheck(const CtMapLayers* m, const CtFrameMap* map, int frameNo, int scene) {
  static int once; if (!once) { once = 1; atexit(checkTotals); }
  if (!map->rgb || m->W != map->W || m->H != map->H || map->covW != m->W || map->covH != m->H) { skipped++; return; }
  // A frame counts under every case it has; "plain" is a frame with none of them.
  const int has[CK_N] = { 0, m->rowN > 0, m->ringMask[0] || m->ringMask[1] || m->ringMask[2], m->ringLines, m->still != 0, m->glow };
  const int plain = !has[CK_ROWS] && !has[CK_CELLS] && !has[CK_STILL] && !has[CK_GLOW];
  long nb = 0, pb[PL_N] = { 0 };
  for (int y = 0; y < map->ch; y++)
    for (int x = 0; x < map->cw; x++) {
      const int cx = map->camX + x + map->lineD[y][0], cy = map->camY + y + map->lineD[y][1];
      const size_t q = ctFrameMapWrap(map, cx, cy);
      CtMapPixel p; CtMapPixelAt(m, 0, cx, cy, &p);
      const int d[PL_N] = {
        memcmp(p.rgb, map->rgb + q * 3, 3) != 0,
        map->mainPre && memcmp(p.pre, map->mainPre + q * 3, 3) != 0,
        map->subRgb && memcmp(p.sub, map->subRgb + q * 3, 3) != 0,
        map->cov && p.cov != map->cov[q], map->subCov && p.subCov != map->subCov[q],
        map->mainLvl && p.mainLvl != map->mainLvl[q], map->subLvl && p.subLvl != map->subLvl[q],
        map->fgPrio && p.fgPrio != map->fgPrio[q], map->motCov && p.motCov != map->motCov[q] };
      int any = 0;
      for (int k = 0; k < PL_N; k++) if (d[k]) { pb[k]++; any = 1; }
      nb += any;
    }
  for (int k = 0; k < PL_N; k++) plane[k] += pb[k];
  for (int c = 0; c < CK_N; c++)
    if (c == CK_PLAIN ? plain : has[c]) { frames[c]++; bad[c] += nb; }
  if (nb && told++ < 20) {
    printf("layercheck: f%d scene %03X differs: %ld px (", frameNo, scene, nb);
    for (int k = 0; k < PL_N; k++) if (pb[k]) printf(" %s %ld", kPlane[k], pb[k]);
    printf(" )\n");
  }
}
