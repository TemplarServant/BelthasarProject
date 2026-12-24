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
  const CtMapHdInks* inks;                // (NULL: point by point)
  int w, extra, fx;                       // (extra: 1 the lines above, 2 below; fx: a fight's effects on them)
} Job;
typedef struct RowBuf { uint8_t rgb[CT_MOT_W * 3], pre[CT_MOT_W * 3], sub[CT_MOT_W * 3], cov[CT_MOT_W], subCov[CT_MOT_W], a[CT_MOT_W], b[CT_MOT_W],
                        prio[CT_MOT_W], mot[CT_MOT_W]; } RowBuf;
static CtMapRow planes(RowBuf* b, uint8_t* art) {
  return (CtMapRow){ b->rgb, b->pre, b->sub, b->cov, b->subCov, b->a, b->b, b->prio, b->mot, art };
}

// Past the room's edge the backgrounds `det` go on by themselves (field_wide.c fieldBeyondPixel): at canvas (x, y), `count`
// points of the art from sub->i on. `cov` (or NULL): each one's layer.
static void beyond(const CtMapLayers* m, const CtMapSub* sub, int count, int det, int x, int y, uint8_t* rgb, uint8_t* cov, uint8_t* art) {
  static const uint8_t layOf[6] = { 2, 1, 0, 1, 0, 2 };
  int left = (1 << count) - 1;
  if (cov) memset(cov, 0, (size_t)count);
  for (int i = 5; i >= 0 && left; i--) {
    const int L = layOf[i], bit = 1 << L;
    if (!(det & bit) || !(m->s.mainT & bit)) continue;
    int px, py, meta, corner; CtMapTile t;
    const uint32_t c = CtMapCellBeyond(m, L, x, y, &px, &py, &meta, &corner);
    if (!(c & CT_CELL_ON) || ((c & CT_CELL_PRIO) != 0) != (i >= 3)) continue;
    const int other = sub && sub->tile(CtMapCellId(m, L, c), CT_CELL_BASE(c), meta, corner, &t);
    const int mirrored = (m->still & bit) && ((x - m->stillVw) & 511) >= 256;
    if (other) *art = 1;
    for (int p = 0; p < count; p++) {
      if (!(left >> p & 1)) continue;
      CtMapSub s; if (other) { s = *sub; s.i += p; if (mirrored) s.i = s.n - 1 - s.i; }
      if (CtMapCellColour(m, other ? &s : NULL, &t, L, c, px, py, rgb + p * 3)) { left &= ~(1 << p); if (cov) cov[p] = (uint8_t)bit; }
    }
  }
  for (int p = 0; p < count; p++) if (left >> p & 1) memcpy(rgb + p * 3, m->s.backdrop, 3);
}
// The pixels of a line past the room's edge: which backgrounds go on there (`det`), or EDGE_BLACK where the map does not
// (the Steam margins, black); 0 = the room's own. first..end: the columns between the first of the room's own and the last.
enum { EDGE_BLACK = 8 };
typedef struct Edge { uint8_t what[CT_MOT_W]; int any, first, end; } Edge;
static void edgeOf(const Job* j, const CtMapHdLine* l, Edge* o) {
  const CtFrameEdge* e = &j->map->edge; const CtMotFrame* mot = j->fm->mot;
  const int inY = !j->extra || e->wrapY || (l->y >= e->y0 && l->y < e->y1);
  o->any = 0; o->first = 0; o->end = j->w;
  if (!j->map->layers || (inY && e->wrapX && (!e->ext || e->ext->fill || j->extra))) return;
  const int detV = CtSettingsGet()->tallEdgeBlack ? 0 : e->bg;
  memset(o->what, 0, (size_t)j->w);
  for (int x = 0; x < j->w; x++) {
    const int ux = l->x + x;
    if (inY && ((ux >= e->x0 && ux < e->x1) || (j->extra && e->wrapX))) { if (e->x1 - ux > 0 && !e->wrapX) x += (e->x1 - ux < j->w - x ? e->x1 - ux : j->w - x) - 1; continue; }
    int det = !inY ? detV : j->extra || j->fw ? ux < e->x0 ? e->bgL : e->bgR : e->bgX;
    if (inY && !j->extra && j->fw && (ux < e->x0 ? ux < e->cutL : ux >= e->cutR)) det = 0;
    uint8_t ext[3];
    const int margin = e->ext && inY && !(e->ext->fill && det) &&
                       fieldWideExtPixel(e->ext, ux, l->y, mot->o2x, mot->o2y, !(e->bgX & 2), mot->o3x, mot->o3y, !(e->bgX & 4), ext);
    if (!margin && e->wrapX && inY) continue;                  // (the map wrapping)
    o->what[x] = margin || !det ? EDGE_BLACK : (uint8_t)det; o->any = 1;
  }
  if (!o->any) return;
  while (o->first < o->end && o->what[o->first]) o->first++;
  while (o->end > o->first && o->what[o->end - 1]) o->end--;
}
// ...drawn, `count` points of each from sub->i on; `art` 2 where it is black. `cov` may be NULL.
static void edges(const Job* j, const CtMapSub* sub, int count, const CtMapHdLine* l, const Edge* e, uint8_t* rgb, uint8_t* cov, uint8_t* art) {
  for (int x = 0; e->any && x < j->w; x++) {
    if (!e->what[x]) continue;
    uint8_t* const d = rgb + (size_t)x * count * 3, * const c = cov ? cov + (size_t)x * count : NULL;
    if (e->what[x] == EDGE_BLACK) { art[x] = 2; memset(d, 0, (size_t)count * 3); if (c) memset(c, 0, (size_t)count); }
    else { art[x] = 0; beyond(j->m, sub, count, e->what[x], l->x + x, l->y, d, c, art + x); }
  }
}
// The layers window 1 takes off at column x of the line, and how many columns on from it that is so.
static int offAt(const CtFrameWindows* fw, const CtMapHdLine* l, int x, int w, int* n) {
  int off = 0;
  for (int c = x; c < w; c++) {
    const int o = fw->bg3On && g_bg3WinM[(size_t)l->win * g_fw + c] ? 4 : fw->bgOn && c - g_fx >= fw->bgL[l->win] && c - g_fx <= fw->bgR[l->win] ? fw->bgMask : 0;
    if (c == x) off = o; else if (o != off) { *n = c - x; return off; }
  }
  *n = w - x;
  return off;
}
// Line sub->j of the art's in line r of the picture, whole: `rgb` has w * n points.
static int whole(const Job* j) {                               // 0: the job's lines take a pass that goes point by point
  const CtFrameWindows* fw = j->fw;                            // (window 1 and the colour math at once: the math's sub screen has every layer there)
  return j->inks && !(fw && fw->map && (fw->bgOn || fw->bg3On) && fieldColPassOn(fw) && j->map->cov);
}
static void drawLineHd(const Job* j, const CtMapSub* sub, int r, const Edge* e, uint8_t* rgb, uint8_t* cov, uint8_t* art) {
  const CtMapHdLine* l = &j->line[r]; const CtFrameWindows* fw = j->fw;
  const int windows = fw && fw->map && (fw->bgOn || fw->bg3On);
  for (int x = e->first, n; x < e->end; x += n) {
    n = e->end - x; const int off = windows ? offAt(fw, l, x, e->end, &n) : 0; CtMapHdMath math;
    const int after = fw && !windows && fieldColMapSpan(fw, j->map, &g_framePalette, l->win, x, e->end, &n, &math);
    CtMapRowHd(j->m, j->inks, sub, off, after ? &math : NULL, l->x + x, l->y, n, rgb + (size_t)x * sub->n * 3, cov ? cov + (size_t)x * sub->n : NULL, art + x);
  }
  edges(j, sub, sub->n, l, e, rgb, cov, art);
}
// Line r of the picture at one point of its pixels (`sub`; NULL: the game's art): its colours, its layers, where it has art.
static void drawLine(const Job* j, const CtMapSub* sub, int r, const Edge* e, uint8_t* rgb, uint8_t* cov, uint8_t* art) {
  const CtMapHdLine* l = &j->line[r]; const CtFrameWindows* fw = j->fw; const int w = j->w;
  RowBuf b; CtMapRow p = planes(&b, art);
  CtMapRowAt(j->m, sub, 0, l->x, l->y, w, &p);
  if (fw && fw->map && (fw->bgOn || fw->bg3On)) {              // window 1 takes layers off (field_frames.c fieldBgWindowFrame)
    RowBuf o; int n;
    for (int x = 0; x < w; x += n) {
      const int off = offAt(fw, l, x, w, &n);
      if (off) { const CtMapRow q = planes(&o, art + x); CtMapRowAt(j->m, sub, off, l->x + x, l->y, n, &q);
                 memcpy(b.rgb + x * 3, o.rgb, (size_t)n * 3); memcpy(b.cov + x, o.cov, (size_t)n); }
    }
  }
  if (fw && fieldColPassOn(fw) && j->map->cov) {               // the colour math, on a map of this line alone
    uint8_t none[CT_MOT_W]; memset(none, 0xFF, sizeof none);
    CtFrameWindows lw = *fw; CtFrameMap lm = *j->map;
    lw.colL[0] = fw->colL[l->win]; lw.colR[0] = fw->colR[l->win];
    lm.W = lm.covW = w; lm.H = lm.covH = 1; lm.rgb = b.rgb; lm.cov = b.cov;
    if (lm.subRgb) { lm.subRgb = b.sub; lm.subCov = b.subCov; lm.mainPre = b.pre; }
    fieldColWindowApply(&lw, b.rgb, w, 1, none, &lm, 0, 0, &g_framePalette);
  }
  edges(j, sub, 1, l, e, b.rgb, b.cov, art);
  memcpy(rgb, b.rgb, (size_t)w * 3); if (cov) memcpy(cov, b.cov, (size_t)w);
}

// A line of w * n points as n lines of w pixels, a point of each pixel's in each (`rgb` and `cov`: the first, the others `next`
// pixels on), and back.
static void takeApart(const uint8_t* hi, const uint8_t* hiCov, int w, int n, uint8_t* rgb, uint8_t* cov, size_t next) {
  for (int i = 0; i < n; i++) {
    uint8_t* const to = rgb + i * next * 3, * const c = cov + i * next; const uint8_t* const from = hi + i * 3;
    for (int x = 0; x < w - 1; x++) memcpy(to + x * 3, from + x * n * 3, 4);   // (a byte more, the next one's: faster)
    memcpy(to + (w - 1) * 3, from + (w - 1) * n * 3, 3);
    for (int x = 0; x < w; x++) c[x] = hiCov[x * n + i];
  }
}
static void putTogether(uint8_t* hi, int w, int n, const uint8_t* rgb, size_t next) {
  for (int x = 0; x < w; x++)
    for (int i = 0; i < n; i++) memcpy(hi + (x * n + i) * 3, rgb + (i * next + x) * 3, 3);
}
static void put(const CtMapHdPic* p, int r, int i, int k, const uint8_t* rgb) {   // point (i, k) of line r
  uint8_t* d = p->hi + ((size_t)(r * p->n + k) * p->w * p->n + i) * 3;
  for (int x = 0; x < p->w; x++, d += p->n * 3) memcpy(d, rgb + x * 3, 3);
}
static void effects(const Job* j, int r, int rows, uint8_t* rgb, const uint8_t* cov) {   // (field_tall.c fieldTallRows)
  if (j->fx) CtBattleFxBandRow(rgb, j->w, cov, &j->fm->liveHost, g_bwX, j->extra == 2 ? CAMH + r : r - rows, j->extra == 2);
}
static int gameArt(int32_t id, int base, int meta, int corner, CtMapTile* out) { (void)id; (void)base; (void)meta; (void)corner; (void)out; return 0; }
// The picture `p` of the job's lines, a line at a time. A line with no art of the pack's is left as it was: `has` says so.
static void drawField(const Job* j, CtMapHdPic* p) {
  const int fast = whole(j), n = p->n; int r;
  #pragma omp parallel for schedule(dynamic, 8)
  for (r = 0; r < p->rows; r++) {
    uint8_t rgb[CT_MOT_W * 3], cov[CT_MOT_W], art[CT_MOT_W], *has = p->has + (size_t)r * p->w; int any = 0;
    uint8_t* const lo = p->lo + (size_t)r * p->w * 3; Edge e;
    memset(art, 0, sizeof art);
    edgeOf(j, &j->line[r], &e);
    if (fast) {
      const CtMapSub game = { 1, 0, 0, gameArt };
      for (int k = 0; k < n && (!k || any); k++) {
        const CtMapSub s = { n, 0, k, CtMapArtTile };
        uint8_t* const hi = p->hi + (size_t)(r * n + k) * p->w * n * 3, hiCov[CT_MOT_W * 4];
        drawLineHd(j, &s, r, &e, hi, j->fx ? hiCov : NULL, art);
        if (j->fx) {
          uint8_t of[4][CT_MOT_W * 3], covs[4][CT_MOT_W];
          takeApart(hi, hiCov, p->w, n, of[0], covs[0], CT_MOT_W);
          for (int i = 0; i < n; i++) effects(j, r, p->rows, of[i], covs[i]);
          putTogether(hi, p->w, n, of[0], CT_MOT_W);
        }
        if (!k) for (int x = 0; x < p->w; x++) any |= has[x] = art[x] == 1;
      }
      if (any) { drawLineHd(j, &game, r, &e, lo, cov, art); effects(j, r, p->rows, lo, cov); }
      continue;
    }
    for (int k = 0; k < n; k++)
      for (int i = 0; i < n; i++) {
        const CtMapSub s = { n, i, k, CtMapArtTile };
        drawLine(j, &s, r, &e, rgb, cov, art); effects(j, r, p->rows, rgb, cov);
        if (!i && !k) { for (int x = 0; x < p->w; x++) any |= has[x] = art[x] == 1; if (!any) { k = n; break; } }
        put(p, r, i, k, rgb);
      }
    if (any) { memset(art, 0, sizeof art); drawLine(j, NULL, r, &e, rgb, cov, art); effects(j, r, p->rows, rgb, cov); memcpy(lo, rgb, (size_t)p->w * 3); }
  }
}

static CtMapHd* begin(FieldMain* fm, CtMapHd* h) {
  static int init; if (!init) { init = 1; if (getenv("CT_ART_PACK")) atexit(report); }
  for (int i = 0; i < 3; i++) h->part[i].w = 0;
  if (!fm->f.sd || !CtFieldSceneMapLayers(fm->f.sd, &h->m)) return NULL;
  h->n = CtHdGet() && CtHdGet()->ref ? 0 : CtMapArtFor(&h->m);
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
  CtMapHdInks inks;
  const Job j = { map, &h->m, fw, fm, line, CtMapHdInksMake(&h->m, &inks) ? &inks : NULL, w, 0, 0 };
  const int lay = g_bgWinLayOn; g_bgWinLayOn = 0;              // (each line's layers are its own already)
  drawField(&j, &h->part[0]);
  g_bgWinLayOn = lay;
  census(&h->part[0], fm->wideW > CAMW ? g_wfb : fm->fb, fm->mot->own);
  fm->mot->map = h;
}

void fieldMapHdFight(FieldMain* fm, const CtFrameMap* map, int w, int x0, const int16_t* rowD, int step, int mosaic) {
  CtMapHd* const h = begin(fm, &s_hd[g_motIdx]);
  if (!h || mosaic || w > CT_MOT_W || !CtMapHdRoom(&h->part[0], w, CAMH, h->n)) return;
  static uint8_t pic[4][CT_MOT_W * CAMH * 3], cov[4][CT_MOT_W * CAMH], art[CT_MOT_W * CAMH];   // (a point of a pixel's row, each)
  static Edge edge[CAMH];
  CtMapHdPic* const p = &h->part[0]; const int up = fm->bRaise, n = h->n;   // (the effects stand on the SNES's lines, `up` higher;
                                                               //  the lines above theirs take none)
  CtMapHdLine line[CAMH]; CtMapHdInks inks;
  for (int y = 0; y < CAMH; y++) line[y] = (CtMapHdLine){ fm->camx - x0 + rowD[y * step], fm->camy + y + rowD[y * step + 1], y };
  const Job j = { map, &h->m, NULL, fm, line, CtMapHdInksMake(&h->m, &inks) ? &inks : NULL, w, 0, 0 };
  const int fx = map->cov && CtBattleFxWideRead(CAMH, CtSceneMem7E(fm->f.vm), &fm->liveHost);   // (one reading for the n * n + 1 pictures)
  memset(art, 0, sizeof art);
  for (int k = 0; k <= n; k++) {                               // (the last: the game's art, one point)
    const int own = k < n, m = own ? n : 1; const CtMapSub s = { m, 0, own ? k : 0, own ? CtMapArtTile : gameArt }; int y;
    #pragma omp parallel for schedule(dynamic, 8)
    for (y = 0; y < CAMH; y++) {
      uint8_t* const to = own ? p->hi + (size_t)(y * n + k) * w * n * 3 : p->lo + (size_t)y * w * 3;
      uint8_t to4[CT_MOT_W * 4], skip[CT_MOT_W], * const a = k ? memset(skip, 0, sizeof skip) : art + (size_t)y * w;
      const Edge* const e = &edge[y];
      if (!k) edgeOf(&j, &line[y], &edge[y]);
      if (whole(&j)) drawLineHd(&j, &s, y, e, to, fx ? to4 : NULL, a);
      else for (int i = 0; i < m; i++) {                      // (a glow: point by point)
        uint8_t rgb[CT_MOT_W * 3], c[CT_MOT_W]; const CtMapSub one = { m, i, s.j, s.tile };
        drawLine(&j, &one, y, e, rgb, c, a); for (int x = 0; x < w; x++) { memcpy(to + (x * m + i) * 3, rgb + x * 3, 3); to4[x * m + i] = c[x]; }
      }
      if (fx && y >= up) takeApart(to, to4, w, m, pic[0] + (size_t)(y - up) * w * 3, cov[0] + (size_t)(y - up) * w, CT_MOT_W * CAMH);
    }
    if (!k) { int any = 0; for (int q = 0; q < w * CAMH; q++) any |= p->has[q] = art[q] == 1; if (!any) return; }
    if (!fx) continue;
    for (int i = 0; i < m; i++) CtBattleFxWideDraw(pic[i], w, CAMH, cov[i], &fm->liveHost, x0);
    #pragma omp parallel for schedule(static)
    for (y = up; y < CAMH; y++)
      putTogether(own ? p->hi + (size_t)(y * n + k) * w * n * 3 : p->lo + (size_t)y * w * 3, w, m, pic[0] + (size_t)(y - up) * w * 3, CT_MOT_W * CAMH);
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
  CtMapHdInks inks;
  const Job j = { map, &h->m, fm->battlePhase ? NULL : fw, fm, line, CtMapHdInksMake(&h->m, &inks) ? &inks : NULL, w, 1 + side, fm->battlePhase && map->cov && w == g_bwW };
  const int lay = g_bgWinLayOn; g_bgWinLayOn = 0;
  drawField(&j, &h->part[1 + side]);
  g_bgWinLayOn = lay;
}
void fieldMapHdExtraOver(const FieldMain* fm, int side, int x, int y) {
  const CtMapHd* h = fm->mot->map;
  if (h && h->part[1 + side].w && y < h->part[1 + side].rows) h->part[1 + side].has[(size_t)y * h->part[1 + side].w + x] = 0;
}
