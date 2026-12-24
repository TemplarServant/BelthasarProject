// maphd.c - the scenery of an art pack on the enlarged picture. See maphd.h.
#include "maphd.h"
#include "artmap.h"
#include "hdraster.h"
#include "motion.h"
#include <stdlib.h>

int CtMapHdRoom(CtMapHdPic* p, int w, int rows, int n) {
  const size_t px = (size_t)w * rows, need = px * 3 * n * n + px * 4;
  if (p->cap < need) { free(p->hi); p->hi = (uint8_t*)malloc(need); p->cap = p->hi ? need : 0; }
  p->w = p->cap ? w : 0; p->rows = rows; p->n = n;
  if (!p->w) return 0;
  p->lo = p->hi + px * 3 * n * n; p->has = p->lo + px * 3;
  memset(p->has, 0, px);
  return 1;
}
static uint8_t dim(uint8_t c, int bright) { return bright >= 15 ? c : bright <= 0 ? 0 : (uint8_t)(c * bright / 15); }
int CtMapHdShows(const CtMapHdPic* p, size_t q, const uint8_t* shown, int bright) {
  if (!p->has[q]) return 0;
  const uint8_t* c = p->lo + q * 3;
  return dim(c[0], bright) == shown[0] && dim(c[1], bright) == shown[1] && dim(c[2], bright) == shown[2];
}
void CtMapHdDraw(const CtMapHdPic* p, const uint8_t* fb, const uint8_t* own, const uint8_t* spr, int bright, int k, uint8_t* out) {
  const int n = p->n; int y;
  #pragma omp parallel for schedule(static)
  for (y = 0; y < p->rows; y++)
    for (int x = 0; x < p->w; x++) {
      const size_t q = (size_t)y * p->w + x;
      if ((spr && spr[q] != 0xFF) || (own && !CtMapHdOurs(p, q, CtMotIsMap(own[q]))) || !CtMapHdShows(p, q, fb + q * 3, bright)) continue;
      const uint8_t* const art = p->hi + (q / p->w * n * p->w + x) * n * 3;
      for (int j = 0; j < k; j++) {
        uint8_t* d = out + (((size_t)y * k + j) * p->w + x) * k * 3;
        const uint8_t* const row = art + (size_t)CtMapHdPoint(j, n, k) * p->w * n * 3;
        if (k == n && bright >= 15) { memcpy(d, row, (size_t)n * 3); continue; }
        for (int i = 0; i < k; i++, d += 3) {
          const uint8_t* const c = row + CtMapHdPoint(i, n, k) * 3;
          for (int z = 0; z < 3; z++) d[z] = dim(c[z], bright);
        }
      }
    }
}

void CtMapHdLayerRow(const CtMapHd* h, int i, int ly, int sy, const int* col, const uint8_t* sub, int k, int W, uint8_t* rgb, uint8_t* cov) {
  static const uint8_t layOf[6] = { 2, 1, 0, 1, 0, 2 };
  const CtMapLayers* m = &h->m; const int L = layOf[i];
  memset(cov, 0, (size_t)W);
  if (!m->grid[L]) return;
  const uint32_t* row = m->grid[L] + (size_t)(ly >> 3) * m->gw[L];
  const int j = CtMapHdPoint(sy, h->n, k), py = ly & 7;
  int at = -1, art = 0; uint32_t c = 0; CtMapTile t = { NULL, 0, NULL, NULL, NULL, NULL };
  for (int X = 0; X < W; X++) {
    if (col[X] >> 3 != at) {
      at = col[X] >> 3; c = row[at]; art = 0;
      if (!(c & CT_CELL_ON) || ((c & CT_CELL_PRIO) != 0) != (i >= 3)) c = 0;
      else art = CtMapArtTile(CtMapCellId(m, L, c), CT_CELL_BASE(c), m->meta[L][(size_t)(ly >> 3) * m->gw[L] + at], ((ly >> 3) & 1) * 2 + (at & 1), &t);
    }
    if (!c) continue;
    const CtMapSub s = { h->n, CtMapHdPoint(sub[X], h->n, k), j, CtMapArtTile };
    uint8_t of[3];
    if (!CtMapCellColour(m, art ? &s : NULL, &t, L, c, col[X] & 7, py, of)) continue;
    cov[X] = 1; if (rgb) memcpy(rgb + (size_t)X * 3, of, 3);
  }
}

void CtMapHdRef(void* scene, CtSceneLayers* layers) {
  static int on = -1; static CtMapSub s; CtMapLayers m;
  if (on < 0) on = getenv("CT_HDART_REF") && CtHdGet() && CtHdGet()->source == CT_HD_PACK;
  if (!on || !CtFieldSceneMapLayers(scene, &m)) return;
  const CtHdFrame* h = CtHdGet(); const int n = CtMapArtFor(&m);
  if (n) s = (CtMapSub){ n, h->phaseX % n, h->phaseY % n, CtMapArtTile };
  if (layers) CtMapArtLayers(&m, layers); else CtMapArtWhole(n ? &s : NULL);
}
