// field_maphd.c - the frame's map drawn again with an art pack's scenery (a mod). See field_maphd.h, maphd.h.
//
// Each line is composed at every point the pack's scale has in a pixel, by the steps the frame itself took: the room's layers
// (map_layers.h CtMapRowAt), window 1 on them, the colour window's math -- a line of its own handed to the frame's own pass
// (field_window.c), as the extra lines do --, past the room's edge what goes on there, and in a fight its effect layer. Then
// once more with the game's art, which is what the finished frame is compared with (maphd.h `lo`).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "field_vm.h"
#include "present.h"
#include "menu.h"
#include "field_cost.h"
#include "title_intro.h"
#include "audio.h"
#include "seq_gwarp.h"
#include "host_text.h"
#include "host_world.h"
#include "battle_draw.h"
#include "field_window.h"
#include "field_sprite.h"
#include "field_load.h"
#include "field_pad.h"
#include "field_lock.h"
#include "field_main.h"
#include "field_wide.h"
#include "field_bcompose.h"
#include "field_worldloop.h"
#include "field_maphd.h"
#include "artmap.h"
#include "hdraster.h"

static CtMapHd s_hd[2];                       // (this frame's and the last one's, as g_motBuf)
static long s_frames, s_art, s_same, s_other, s_over;   // the census: pixels with art; shown; another colour there; a sprite's
static void report(void) {
  printf("artmap: frames %ld | pixels with art %ld: the map as drawn %ld, another picture's %ld, not the map's %ld\n",
         s_frames, s_art, s_same, s_other, s_over);
}

typedef struct Job {
  const CtFrameMap* map; const CtMapLayers* m; const CtFrameWindows* fw;   // (fw NULL: a fight, no window of the field's)
  const FieldMain* fm; const CtMapHdLine* line;
  int w, extra, fx;                       // (extra: 1 the lines above, 2 below; fx: a fight's effects on them)
} Job;
typedef struct RowBuf { uint8_t rgb[CT_MOT_W * 3], pre[CT_MOT_W * 3], sub[CT_MOT_W * 3], cov[CT_MOT_W], subCov[CT_MOT_W], a[CT_MOT_W], b[CT_MOT_W],
                        prio[CT_MOT_W], mot[CT_MOT_W]; } RowBuf;
static CtMapRow planes(RowBuf* b, uint8_t* art) {
  return (CtMapRow){ b->rgb, b->pre, b->sub, b->cov, b->subCov, b->a, b->b, b->prio, b->mot, art };
}

// Past the room's edge the backgrounds `det` go on by themselves (field_wide.c fieldBeyondPixel), at canvas (x, y).
static int beyond(const CtMapLayers* m, const CtMapSub* sub, int det, int x, int y, uint8_t* rgb, uint8_t* art) {
  static const uint8_t layOf[6] = { 2, 1, 0, 1, 0, 2 };
  for (int i = 5; i >= 0; i--) {
    const int L = layOf[i], bit = 1 << L;
    if (!(det & bit) || !(m->s.mainT & bit)) continue;
    int px, py, meta, corner; CtMapTile t;
    const uint32_t c = CtMapCellBeyond(m, L, x, y, &px, &py, &meta, &corner);
    if (!(c & CT_CELL_ON) || ((c & CT_CELL_PRIO) != 0) != (i >= 3)) continue;
    const int other = sub && sub->tile(CtMapCellId(m, L, c), CT_CELL_BASE(c), meta, corner, &t);
    if (other) *art = 1;
    CtMapSub s; if (other) { s = *sub; if ((m->still & bit) && ((x - m->stillVw) & 511) >= 256) s.i = s.n - 1 - s.i; }   // (mirrored there)
    const int v = CtMapCellColour(m, other ? &s : NULL, &t, L, c, px, py);
    if (v) { memcpy(rgb, m->pal[CT_CELL_BASE(c) + v], 3); return bit; }
  }
  memcpy(rgb, m->s.backdrop, 3);
  return 0;
}
// The pixels of the line past the room's edge; `art` 2 where the map does not go on (the Steam margins, black).
static void edges(const Job* j, const CtMapSub* sub, const CtMapHdLine* l, uint8_t* rgb, uint8_t* cov, uint8_t* art) {
  const CtFrameEdge* e = &j->map->edge; const CtMotFrame* mot = j->fm->mot;
  const int inY = !j->extra || e->wrapY || (l->y >= e->y0 && l->y < e->y1);
  if (!j->map->layers || (inY && e->wrapX && (!e->ext || e->ext->fill || j->extra))) return;
  const int detV = CtSettingsGet()->tallEdgeBlack ? 0 : e->bg;
  for (int x = 0; x < j->w; x++) {
    const int ux = l->x + x;
    if (inY && ((ux >= e->x0 && ux < e->x1) || (j->extra && e->wrapX))) { if (e->x1 - ux > 0 && !e->wrapX) x += (e->x1 - ux < j->w - x ? e->x1 - ux : j->w - x) - 1; continue; }
    int det = !inY ? detV : j->extra || j->fw ? ux < e->x0 ? e->bgL : e->bgR : e->bgX;
    if (inY && !j->extra && j->fw && (ux < e->x0 ? ux < e->cutL : ux >= e->cutR)) det = 0;
    uint8_t ext[3];
    const int margin = e->ext && inY && !(e->ext->fill && det) &&
                       fieldWideExtPixel(e->ext, ux, l->y, mot->o2x, mot->o2y, !(e->bgX & 2), mot->o3x, mot->o3y, !(e->bgX & 4), ext);
    if (!margin && e->wrapX && inY) continue;                  // (the map wrapping)
    art[x] = 0;
    if (margin || !det) { art[x] = 2; memset(rgb + x * 3, 0, 3); cov[x] = 0; continue; }
    cov[x] = (uint8_t)beyond(j->m, sub, det, ux, l->y, rgb + x * 3, art + x);
  }
}
// Line r of the picture at one point of its pixels (`sub`; NULL: the game's art): its colours, its layers, where it has art.
static void drawLine(const Job* j, const CtMapSub* sub, int r, uint8_t* rgb, uint8_t* cov, uint8_t* art) {
  const CtMapHdLine* l = &j->line[r]; const CtFrameWindows* fw = j->fw; const int w = j->w;
  RowBuf b; CtMapRow p = planes(&b, art);
  CtMapRowAt(j->m, sub, 0, l->x, l->y, w, &p);
  if (fw && fw->map && (fw->bgOn || fw->bg3On)) {              // window 1 takes layers off (field_frames.c fieldBgWindowFrame)
    RowBuf o;
    #define OFF_AT(x) (fw->bg3On && g_bg3WinM[(size_t)l->win * g_fw + (x)] ? 4 : \
                       fw->bgOn && (x) - g_fx >= fw->bgL[l->win] && (x) - g_fx <= fw->bgR[l->win] ? fw->bgMask : 0)
    for (int x = 0; x < w; ) {
      const int off = OFF_AT(x); int n = 1; while (x + n < w && OFF_AT(x + n) == off) n++;
      if (off) { const CtMapRow q = planes(&o, art + x); CtMapRowAt(j->m, sub, off, l->x + x, l->y, n, &q);
                 memcpy(b.rgb + x * 3, o.rgb, (size_t)n * 3); memcpy(b.cov + x, o.cov, (size_t)n); }
      x += n;
    }
    #undef OFF_AT
  }
  if (fw && fieldColPassOn(fw) && j->map->cov) {               // the colour math, on a map of this line alone
    uint8_t none[CT_MOT_W]; memset(none, 0xFF, sizeof none);
    CtFrameWindows lw = *fw; CtFrameMap lm = *j->map;
    lw.colL[0] = fw->colL[l->win]; lw.colR[0] = fw->colR[l->win];
    lm.W = lm.covW = w; lm.H = lm.covH = 1; lm.rgb = b.rgb; lm.cov = b.cov;
    if (lm.subRgb) { lm.subRgb = b.sub; lm.subCov = b.subCov; lm.mainPre = b.pre; }
    fieldColWindowApply(&lw, b.rgb, w, 1, none, &lm, 0, 0, &g_framePalette);
  }
  edges(j, sub, l, b.rgb, b.cov, art);
  memcpy(rgb, b.rgb, (size_t)w * 3); if (cov) memcpy(cov, b.cov, (size_t)w);
}

static void put(const CtMapHdPic* p, int r, int i, int k, const uint8_t* rgb) {   // point (i, k) of line r
  uint8_t* d = p->hi + ((size_t)(r * p->n + k) * p->w * p->n + i) * 3;
  for (int x = 0; x < p->w; x++, d += p->n * 3) memcpy(d, rgb + x * 3, 3);
}
static void effects(const Job* j, int r, int rows, uint8_t* rgb, const uint8_t* cov) {   // (field_tall.c fieldTallRows)
  if (j->fx) CtBattleFxBandRow(rgb, j->w, cov, &j->fm->liveHost, g_bwX, j->extra == 2 ? CAMH + r : r - rows, j->extra == 2);
}
// The picture `p` of the job's lines, a line at a time.
static void drawField(const Job* j, CtMapHdPic* p) {
  int r;
  #pragma omp parallel for schedule(dynamic, 8)
  for (r = 0; r < p->rows; r++) {
    uint8_t rgb[CT_MOT_W * 3], cov[CT_MOT_W], art[CT_MOT_W], *has = p->has + (size_t)r * p->w; int any = 0;
    memset(art, 0, sizeof art);
    for (int k = 0; k < p->n; k++)
      for (int i = 0; i < p->n; i++) {
        const CtMapSub s = { p->n, i, k, CtMapArtTile };
        drawLine(j, &s, r, rgb, cov, art); effects(j, r, p->rows, rgb, cov);
        if (!i && !k) { for (int x = 0; x < p->w; x++) any |= has[x] = art[x] == 1; if (!any) { k = p->n; break; } }
        put(p, r, i, k, rgb);
      }
    if (any) { memset(art, 0, sizeof art); drawLine(j, NULL, r, rgb, cov, art); effects(j, r, p->rows, rgb, cov);
               memcpy(p->lo + (size_t)r * p->w * 3, rgb, (size_t)p->w * 3); }
  }
}

static CtMapHd* begin(FieldMain* fm, CtMapHd* h) {
  static int init; if (!init) { init = 1; if (getenv("CT_ART_PACK")) atexit(report); }
  for (int i = 0; i < 3; i++) h->part[i].w = 0;
  if (!fm->f.sd || !CtFieldSceneMapLayers(fm->f.sd, &h->m)) return NULL;
  h->n = CtHdGet() && CtHdGet()->ref ? 0 : CtMapArtFor(h->m.ids);
  return h->n ? h : NULL;
}
static void census(const CtMapHdPic* p, const uint8_t* fb, const uint8_t* own) {
  static int on = -1; if (on < 0) on = getenv("CT_ART_PACK") != NULL;
  if (!on) return;
  s_frames++;
  for (size_t q = 0; q < (size_t)p->w * p->rows; q++) {
    if (!p->has[q]) continue;
    s_art++;
    if (own && !CtMotIsMap(own[q])) s_over++; else if (memcmp(p->lo + q * 3, fb + q * 3, 3)) s_other++; else s_same++;
  }
}

void fieldMapHdFrame(FieldMain* fm, const CtFrameMap* map, const CtFrameWindows* fw) {
  CtMapHd* const h = begin(fm, &s_hd[g_motIdx]);
  const int w = fm->mot->w;
  if (!h || fm->arenaShift || w != map->cw || !CtMapHdRoom(&h->part[0], w, map->ch, h->n)) return;
  CtMapHdLine line[CAMH];
  for (int y = 0; y < map->ch; y++) line[y] = (CtMapHdLine){ map->camX + map->lineD[y][0], map->camY + y + map->lineD[y][1], y };
  const Job j = { map, &h->m, fw, fm, line, w, 0, 0 };
  const int lay = g_bgWinLayOn; g_bgWinLayOn = 0;              // (each line's layers are its own already)
  drawField(&j, &h->part[0]);
  g_bgWinLayOn = lay;
  census(&h->part[0], fm->wideW > CAMW ? g_wfb : fm->fb, fm->mot->own);
  fm->mot->map = h;
}

void fieldMapHdFight(FieldMain* fm, const CtFrameMap* map, int w, int x0, const int16_t* rowD, int step, int mosaic) {
  CtMapHd* const h = begin(fm, &s_hd[g_motIdx]);
  if (!h || mosaic || w > CT_MOT_W || !CtMapHdRoom(&h->part[0], w, CAMH, h->n)) return;
  static uint8_t pic[CT_MOT_W * CAMH * 3], cov[CT_MOT_W * CAMH], art[CT_MOT_W * CAMH], top[CT_MOT_W * 16 * 3];
  CtMapHdPic* const p = &h->part[0]; const int up = fm->bRaise, n = h->n;   // (the effects stand on the SNES's lines, `up` higher;
                                                               //  the lines above theirs take none: `top`)
  CtMapHdLine line[CAMH];
  for (int y = 0; y < CAMH; y++) line[y] = (CtMapHdLine){ fm->camx - x0 + rowD[y * step], fm->camy + y + rowD[y * step + 1], y };
  const Job j = { map, &h->m, NULL, fm, line, w, 0, 0 };
  memset(art, 0, sizeof art);
  for (int at = 0; at <= n * n; at++) {                        // (the last: the game's art)
    const CtMapSub s = { n, at % n, at / n, CtMapArtTile }; int y;
    #pragma omp parallel for schedule(dynamic, 8)
    for (y = 0; y < CAMH; y++) {
      uint8_t skip[CT_MOT_W];
      drawLine(&j, at < n * n ? &s : NULL, y, y < up ? top + (size_t)y * w * 3 : pic + (size_t)(y - up) * w * 3, y < up ? NULL : cov + (size_t)(y - up) * w,
               at ? memset(skip, 0, sizeof skip) : art + (size_t)y * w);
    }
    if (!at) { int any = 0; for (int q = 0; q < w * CAMH; q++) any |= p->has[q] = art[q] == 1; if (!any) return; }
    if (map->cov) CtBattleFxLayerComposeWide(pic, w, CAMH, cov, CtSceneMem7E(fm->f.vm), &fm->liveHost, x0);
    for (y = 0; y < CAMH; y++) {
      const uint8_t* q = y < up ? top + (size_t)y * w * 3 : pic + (size_t)(y - up) * w * 3;
      if (at < n * n) put(p, y, at % n, at / n, q); else memcpy(p->lo + (size_t)y * w * 3, q, (size_t)w * 3);
    }
  }
  census(p, w > CAMW ? g_bwFb : fm->fb, w > CAMW ? NULL : fm->mot->own);
  fm->mot->map = h;
}

void fieldMapHdFront(FieldMain* fm, const uint8_t* before, const uint8_t* fb, const uint8_t* objPal) {
  CtMapHd* const h = fm->mot->map;
  if (!h || !h->part[0].w) return;
  CtMapHdPic* const p = &h->part[0]; const int x0 = p->w > CAMW ? g_bwX : 0;
  for (int y = 0; y + fm->bRaise < CAMH; y++)
    for (int x = 0; x < CAMW; x++) {
      const size_t i = (size_t)y * CAMW + x, q = (size_t)(y + fm->bRaise) * p->w + x0 + x;
      if (p->has[q] && objPal[i] == 0xFF && memcmp(before + i * 3, fb + i * 3, 3)) p->has[q] = 2;
    }
}

void fieldMapHdExtra(FieldMain* fm, const CtFrameMap* map, const CtFrameWindows* fw, int side, int w, int rows, int x, int y) {
  CtMapHd* const h = fm->mot->map;
  if (!h || (fm->battlePhase && g_bMosOn) || rows <= 0 || rows > CAMH || w > CT_MOT_W || !CtMapHdRoom(&h->part[1 + side], w, rows, h->n)) return;
  CtMapHdLine line[CAMH];
  for (int r = 0; r < rows; r++) line[r] = (CtMapHdLine){ x, y + r, side ? CAMH - 1 : 0 };
  const Job j = { map, &h->m, fm->battlePhase ? NULL : fw, fm, line, w, 1 + side, fm->battlePhase && map->cov && w == g_bwW };
  const int lay = g_bgWinLayOn; g_bgWinLayOn = 0;
  drawField(&j, &h->part[1 + side]);
  g_bgWinLayOn = lay;
}
void fieldMapHdExtraOver(const FieldMain* fm, int side, int x, int y) {
  const CtMapHd* h = fm->mot->map;
  if (h && h->part[1 + side].w && y < h->part[1 + side].rows) h->part[1 + side].has[(size_t)y * h->part[1 + side].w + x] = 0;
}
