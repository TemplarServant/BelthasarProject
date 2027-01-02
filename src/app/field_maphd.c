// field_maphd.c - the frame's map drawn again with an art pack's scenery (a mod). See field_maphd.h, maphd.h.
//
// Each line is composed at every point the pack's scale has in a pixel, by the steps the frame itself took: the room's layers
// (map_layers.h CtMapRowAt), window 1 on them, the colour window's math -- a line of its own handed to the frame's own pass
// (field_window.c), as the extra lines do --, past the room's edge what goes on there, and in a fight its effect layer. Then
// once more with the game's art, which is what the finished frame is compared with (maphd.h `lo`).
//
// A fight's effect may itself be in the pack's art (arttech.h, the backgrounds): its tiles then have their points too, and a
// line with them is composed this way whether the scenery under it has art or not.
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
#include "field_fight.h"
#include "artmap.h"
#include "arttech.h"
#include "fx_sheets.h"
#include "hdraster.h"
#include "battle_fxmix.h"
#include "game_frame.h"

static CtMapHd s_hd[2];                       // (this frame's and the last one's, as g_motBuf)
static long s_frames, s_art, s_same, s_other, s_over;   // the census: pixels with art; shown; another colour there; a sprite's
static long s_fxFrames, s_fxPts;                 // ...a fight's effects over it: the frames, the points of the art they changed
static long s_onSpr;                             // ...the sprites' pixels drawn again under such art
static long s_tiles[2];                          // ...of the effects' own tiles with something in them, as they came: of a known sheet, of none
static void report(void) {
  printf("artmap: frames %ld | pixels with art %ld: the map as drawn %ld, another picture's %ld, not the map's %ld\n",
         s_frames, s_art, s_same, s_other, s_over);
  if (s_fxFrames) printf("fightfx: frames %ld with an effect over a pack's scenery | its points the effect changed %ld\n", s_fxFrames, s_fxPts);
  if (s_tiles[0] + s_tiles[1]) printf("fightfx: the backgrounds' tiles: of a known sheet %ld, of none %ld | pixels of sprites under them %ld\n", s_tiles[0], s_tiles[1], s_onSpr);
}
static int counting(void) { static int on = -1; if (on < 0) on = getenv("CT_ART_PACK") != NULL; return on; }

// The pack's sheets on the tiles of the effect in the fight, read before a picture's first line (its lines go to every core).
static CtBattleFxArt s_bg; static int s_bgOn;
static void fxArtMake(const CtBattleHost* h) {
  static int tiles = -1, pack = -1; int16_t sheet[256]; const int now = CtFxBgTiles(h, sheet), turn = CtArtPackSync(), fresh = now != tiles;
  if (!fresh && turn == pack) return;
  tiles = now; pack = turn; s_bgOn = 0;
  const int S = 8 * (s_bg.n = CtArtPackScale());
  for (int t = 0; t < 256; t++) {
    const uint8_t* const px = sheet[t] < 0 ? NULL : CtTechArt(1, sheet[t]); int any = 0;
    for (int b = 0; b < 16; b++) any |= h->fxBg3Chr[t * 16 + b];
    if (fresh && any && counting()) s_tiles[sheet[t] < 0]++;
    const uint8_t* const at = px ? px + (size_t)(t >> 4 & 1) * S * CT_FXART_ROW * s_bg.n + (t & 15) * S : NULL;
    for (int y = 0; at && !any && y < S; y++) for (int x = 0; x < S; x++) any |= at[(size_t)y * CT_FXART_ROW * s_bg.n + x];
    s_bg.tile[t] = any ? at : NULL;                       // (clear in both: nothing to draw)
    s_bgOn |= s_bg.tile[t] != NULL;
  }
}
static const CtBattleFxArt* s_fxArt;                       // this picture's, or NULL
void fieldMapHdEffect(const CtBattleHost* h, int fx) {
  const CtHdFrame* const hd = fx ? CtHdGet() : NULL;
  s_fxArt = NULL;
  if (hd && hd->source == CT_HD_PACK && CtTechArtHas(1)) { fxArtMake(h); if (s_bgOn) s_fxArt = &s_bg; }
  const int probe = s_fxArt && hd->ref;
  CtBattleFxArtRef(probe ? s_fxArt : NULL, probe ? hd->phaseX % s_bg.n : 0, probe ? hd->phaseY % s_bg.n : 0);
}
const CtBattleFxArt* fieldMapHdEffectArt(const FieldMain* fm) { return fm->mot->map || (fm->figs.hd && fm->figs.hd->ref) ? s_fxArt : NULL; }
// The effect on a line of the picture, at row k of the pack's points from the i-th on (k < 0: the game's own art). `has`: takes the columns with art.
static void fxDo(CtBattleFxLine* fx, uint8_t* rgb, const uint8_t* cov, int n, int i, int k, uint8_t* has) {
  fx->art = s_fxArt; fx->artOn = s_fxArt && k >= 0; fx->artI = i; fx->artRow = k; fx->artAt = s_fxArt ? has : NULL;
  CtBattleFxLineDo(fx, rgb, cov, n);
}

typedef struct Job {
  const CtFrameMap* map; const CtMapLayers* m; const CtFrameWindows* fw;   // (fw NULL: a fight, no window of the field's)
  const FieldMain* fm; const CtMapHdLine* line;
  const CtMapHdInks* inks;                // (NULL: point by point)
  int w, extra, fx;                       // (extra: 1 the lines above, 2 below; fx: a fight's effects on them)
  int scenery;                            // (0: the pack has none for this map, and only the effect may have art)
} Job;
typedef struct RowBuf { uint8_t rgb[CT_MOT_W * 3], pre[CT_MOT_W * 3], sub[CT_MOT_W * 3], cov[CT_MOT_W], subCov[CT_MOT_W], a[CT_MOT_W], b[CT_MOT_W],
                        prio[CT_MOT_W], mot[CT_MOT_W]; } RowBuf;
static CtMapRow planes(RowBuf* b, uint8_t* art) {
  return (CtMapRow){ b->rgb, b->pre, b->sub, b->cov, b->subCov, b->a, b->b, b->prio, b->mot, art };
}

// Past the room's edge the backgrounds `det` go on by themselves (field_wide.c fieldPastEdge): on `screen` (TM or TS), at canvas (x, y), `count`
// points of the art from sub->i on. `cov` (or NULL): each one's layer.
static void beyond(const CtMapLayers* m, const CtMapSub* sub, int count, int det, int screen, int x, int y, uint8_t* rgb, uint8_t* cov, uint8_t* art) {
  static const uint8_t layOf[6] = { 2, 1, 0, 1, 0, 2 };
  int left = (1 << count) - 1;
  if (cov) memset(cov, 0, (size_t)count);
  for (int i = 5; i >= 0 && left; i--) {
    const int L = layOf[i], bit = 1 << L;
    if (!(det & screen & bit)) continue;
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
enum { EDGE_BLACK = 8, POINTS_MAX = 31 };   // (POINTS_MAX: what beyond counts in an int)
typedef struct Edge { uint8_t what[CT_MOT_W]; FieldPastPx px[CT_MOT_W]; int any, first, end; } Edge;
static void edgeOf(const Job* j, const CtMapHdLine* l, Edge* o) {
  const CtFrameEdge* e = &j->map->edge; const CtMotFrame* mot = j->fm->mot;
  const int inY = !j->extra || e->wrapY || (l->y >= e->y0 && l->y < e->y1);
  const int asked = !j->fm->fight.phase && (j->extra || j->fw);   // (do its sides ask what Steam covers? A fight's do not)
  o->any = 0; o->first = 0; o->end = j->w;
  if (!j->map->layers || (inY && e->wrapX && (!e->ext || e->ext->fill || j->extra))) return;
  const int detV = CtSettingsGet()->tallEdgeBlack ? 0 : e->bg;
  memset(o->what, 0, (size_t)j->w);
  const int off[4] = { mot->o2x, mot->o2y, mot->o3x, mot->o3y };
  for (int x = 0; x < j->w; x++) {
    const int ux = l->x + x;
    if (inY && ((ux >= e->x0 && ux < e->x1) || (j->extra && e->wrapX))) { if (e->x1 - ux > 0 && !e->wrapX) x += (e->x1 - ux < j->w - x ? e->x1 - ux : j->w - x) - 1; continue; }
    int det = !inY ? detV : asked ? ux < e->x0 ? e->bgL : e->bgR : e->bgX;
    if (inY && asked && (ux < e->x0 ? ux < e->cutL : ux >= e->cutR)) det = 0;
    const int from = fieldPastEdge(j->map, off, ux, l->y, det, inY, &o->px[x]);
    if (from < PAST_LOW && e->wrapX && inY) continue;          // (the map wrapping)
    o->what[x] = from == PAST_LIVE ? (uint8_t)det : EDGE_BLACK; o->any = 1;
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
    else {
      const CtSceneLayers* const st = &j->m->s; FieldPastPx q = e->px[x]; uint8_t lay[POINTS_MAX], under[POINTS_MAX * 3];
      art[x] = 0; beyond(j->m, sub, count, e->what[x], st->mainT, l->x + x, l->y, d, lay, art + x);
      if (q.subLay) beyond(j->m, sub, count, q.subLay, st->subT, l->x + x, l->y, under, NULL, art + x);
      for (int p = 0; p < count; p++) {                        // (each point through the edge pixel's own math)
        memcpy(q.rgb, d + p * 3, 3); if (q.subLay) memcpy(q.sub, under + p * 3, 3);
        q.lay = q.fixLay = lay[p] ? lay[p] : 0x20;
        fieldPastEdgeMath(j->map, j->fw, x, l->win, &q); memcpy(d + p * 3, q.rgb, 3);
      }
      if (c) memcpy(c, lay, (size_t)count);
    }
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
    const int after = fw && !windows && fieldColMapSpan(fw, j->map, &g_frame.palette, l->win, x, e->end, &n, &math);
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
    fieldColWindowApply(&lw, b.rgb, w, 1, none, &lm, 0, 0, &g_frame.palette);
  }
  edges(j, sub, 1, l, e, b.rgb, b.cov, art);
  memcpy(rgb, b.rgb, (size_t)w * 3); if (cov) memcpy(cov, b.cov, (size_t)w);
}

static void put(const CtMapHdPic* p, int r, int i, int k, const uint8_t* rgb) {   // point (i, k) of line r
  uint8_t* d = p->hi + ((size_t)(r * p->n + k) * p->w * p->n + i) * 3;
  for (int x = 0; x < p->w; x++, d += p->n * 3) memcpy(d, rgb + x * 3, 3);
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
    CtBattleFxLine fx;                                         // (field_tall.c fieldTallRows)
    const int lit = j->fx && CtBattleFxBandLine(&fx, p->w, &g_frame.fight, &g_fightPic.host, g_bwX, (j->extra == 2 ? CAMH + r : r - p->rows) - j->fm->view.raise);
    if (!j->scenery && !(lit && s_fxArt)) continue;            // (nothing of the pack's can be on it)
    if (fast) {
      const CtMapSub game = { 1, 0, 0, gameArt };
      for (int k = 0; k < n && (!k || any); k++) {
        const CtMapSub s = { n, 0, k, CtMapArtTile };
        uint8_t* const hi = p->hi + (size_t)(r * n + k) * p->w * n * 3, hiCov[CT_MOT_W * 4];
        drawLineHd(j, &s, r, &e, hi, lit ? hiCov : NULL, art);
        if (!k) for (int x = 0; x < p->w; x++) has[x] = art[x] == 1;
        if (lit) fxDo(&fx, hi, hiCov, n, 0, k, k ? NULL : has);
        any = any || memchr(has, 1, (size_t)p->w);
      }
      if (any) { drawLineHd(j, &game, r, &e, lo, cov, art); if (lit) fxDo(&fx, lo, cov, 1, 0, -1, NULL); }
      continue;
    }
    for (int k = 0; k < n; k++)
      for (int i = 0; i < n; i++) {
        const CtMapSub s = { n, i, k, CtMapArtTile };
        drawLine(j, &s, r, &e, rgb, cov, art);
        if (!i && !k) for (int x = 0; x < p->w; x++) has[x] = art[x] == 1;
        if (lit) fxDo(&fx, rgb, cov, 1, i, k, i || k ? NULL : has);
        if (!i && !k && !(any = memchr(has, 1, (size_t)p->w) != NULL)) { k = n; break; }
        put(p, r, i, k, rgb);
      }
    if (any) { memset(art, 0, sizeof art); drawLine(j, NULL, r, &e, rgb, cov, art); if (lit) fxDo(&fx, rgb, cov, 1, 0, -1, NULL); memcpy(lo, rgb, (size_t)p->w * 3); }
  }
}

static int s_scenery;                                      // the scale the frame's own map has art at (0: none)
static CtMapHd* begin(const CtFrameMap* map, CtMapHd* h, int fx) {   // (fx: the effect over it may have art)
  static int init; if (!init) { init = 1; if (getenv("CT_ART_PACK")) atexit(report); }
  for (int i = 0; i < 3; i++) h->part[i].w = 0;
  if (!map->cells) return NULL;
  h->m = *map->cells;
  const int ref = CtHdGet() && CtHdGet()->ref;
  s_scenery = ref ? 0 : CtMapArtFor(&h->m);
  h->n = s_scenery ? s_scenery : fx && s_fxArt && !ref ? s_fxArt->n : 0;
  return h->n ? h : NULL;
}
static void census(const CtMapHdPic* p, const uint8_t* fb, const uint8_t* own) {
  if (!counting()) return;
  s_frames++;
  for (size_t q = 0; q < (size_t)p->w * p->rows; q++) {
    if (!p->has[q]) continue;
    s_art++;
    if (own && !CtMotIsMap(own[q])) s_over++; else if (memcmp(p->lo + q * 3, fb + q * 3, 3)) s_other++; else s_same++;
  }
}

void fieldMapHdFrame(FieldMain* fm, const CtFrameMap* map, const CtFrameWindows* fw) {
  CtMapHd* const h = begin(map, &s_hd[g_motIdx], 0);
  const int w = fm->mot->w;
  if (!h || fm->view.arenaShift || w != map->cw || !CtMapHdRoom(&h->part[0], w, map->ch, h->n)) return;
  CtMapHdLine line[CAMH];
  for (int y = 0; y < map->ch; y++) line[y] = (CtMapHdLine){ map->camX + map->lineD[y][0], map->camY + y + map->lineD[y][1], y };
  CtMapHdInks inks;
  const Job j = { map, &h->m, fw, fm, line, CtMapHdInksMake(&h->m, &inks) ? &inks : NULL, w, 0, 0, 1 };
  const int lay = g_bgWinLayOn; g_bgWinLayOn = 0;              // (each line's layers are its own already)
  drawField(&j, &h->part[0]);
  g_bgWinLayOn = lay;
  census(&h->part[0], fm->view.w > CAMW ? g_wfb : fm->fb, fm->mot->own);
  fm->mot->map = h;
}

void fieldMapHdFight(FieldMain* fm, const CtFrameMap* map, int w, int x0, const int16_t* rowD, int step, int mosaic) {
  CtMapHd* const h = begin(map, &s_hd[g_motIdx], 1);
  if (!h || mosaic || w > CT_MOT_W || !CtMapHdRoom(&h->part[0], w, CAMH, h->n)) return;
  CtMapHdPic* const p = &h->part[0]; const int up = fm->view.raise, n = h->n;   // (the effects stand on the SNES's lines, `up` higher)
  CtMapHdLine line[CAMH]; CtMapHdInks inks; int y, art = 0;
  for (y = 0; y < CAMH; y++) line[y] = (CtMapHdLine){ fm->view.camX - x0 + rowD[y * step], fm->view.camY + y + rowD[y * step + 1], y };
  const Job j = { map, &h->m, NULL, fm, line, CtMapHdInksMake(&h->m, &inks) ? &inks : NULL, w, 0, 0, s_scenery };
  const int fx = map->cov && g_frame.fight.fx;
  const int count = fx && counting(); int points = 0;
  #pragma omp parallel for schedule(dynamic, 8) reduction(|: art) reduction(+: points)
  for (y = 0; y < CAMH; y++) {
    uint8_t* const has = p->has + (size_t)y * w; Edge e; int any = 0;
    edgeOf(&j, &line[y], &e);
    CtBattleFxLine fxl[2];                                     // (the view's own columns, and the sides')
    const int lit = fx ? CtBattleFxBothLine(&fxl[0], &fxl[1], w, &g_frame.fight, &g_fightPic.host, x0, y - up) : 0;
    if (!j.scenery && !(lit && s_fxArt)) continue;
    for (int k = 0; k <= n && (!k || any); k++) {              // (the last: the game's art, one point)
      const int own = k < n, m = own ? n : 1; const CtMapSub s = { m, 0, own ? k : 0, own ? CtMapArtTile : gameArt };
      uint8_t* const to = own ? p->hi + (size_t)(y * n + k) * w * n * 3 : p->lo + (size_t)y * w * 3;
      uint8_t to4[CT_MOT_W * 4], a[CT_MOT_W];
      memset(a, 0, sizeof a);
      if (whole(&j)) drawLineHd(&j, &s, y, &e, to, lit ? to4 : NULL, a);
      else for (int i = 0; i < m; i++) {                       // (a glow: point by point)
        uint8_t rgb[CT_MOT_W * 3], c[CT_MOT_W]; const CtMapSub one = { m, i, s.j, s.tile };
        drawLine(&j, &one, y, &e, rgb, c, a); for (int x = 0; x < w; x++) { memcpy(to + (x * m + i) * 3, rgb + x * 3, 3); to4[x * m + i] = c[x]; }
      }
      if (!k) { for (int x = 0; x < w; x++) any |= has[x] = a[x] == 1; if (!any && !(lit && s_fxArt)) break; }
      uint8_t was[CT_MOT_W * 4 * 3]; const int look = count && lit && own; const size_t row = (size_t)w * m;
      if (look) memcpy(was, to, row * 3);
      for (int i = 0; i < 2; i++) if (lit >> i & 1) fxDo(&fxl[i], to, to4, m, 0, own ? k : -1, k ? NULL : has);
      if (!k && !any && !(any = memchr(has, 1, (size_t)w) != NULL)) break;
      if (look) for (size_t x = 0; x < row; x++) points += memcmp(was + x * 3, to + x * 3, 3) != 0;
    }
    art |= any;
  }
  if (!art && !(s_fxArt && CtBattleFxOnSprites(&g_frame.fight))) return;
  if (points) { s_fxFrames++; s_fxPts += points; }
  census(p, w > CAMW ? g_bwFb : fm->fb, w > CAMW ? NULL : fm->mot->own);
  fm->mot->map = h;
}

void fieldMapHdFront(FieldMain* fm, const uint8_t* before, const uint8_t* fb, const uint8_t* objPal) {
  CtMapHd* const h = fm->mot->map;
  if (!h || !h->part[0].w) return;
  CtMapHdPic* const p = &h->part[0]; const int x0 = p->w > CAMW ? g_bwX : 0;
  for (int y = 0; y + fm->view.raise < CAMH; y++)
    for (int x = 0; x < CAMW; x++) {
      const size_t i = (size_t)y * CAMW + x, q = (size_t)(y + fm->view.raise) * p->w + x0 + x;
      if (p->has[q] && objPal[i] == 0xFF && (memcmp(before + i * 3, fb + i * 3, 3) || (s_fxArt && CtBattleFxInFront(x, y)))) p->has[q] = 2;
    }
}
void fieldMapHdSprites(FieldMain* fm, const uint8_t* bare, const uint8_t* before, const uint8_t* fb, const uint8_t* objPal, const uint8_t* objPrio, const uint8_t* cov) {
  CtMapHd* const h = fm->mot->map; int y; long on = 0;
  if (!h || !h->part[0].w || !s_fxArt) return;
  CtMapHdPic* const p = &h->part[0]; const int n = p->n, x0 = p->w > CAMW ? g_bwX : 0, up = fm->view.raise;
  static uint8_t again[CAMW * CAMH];               // (CtHdDraw's: what it leaves is the screen's, the hand on a figure)
  const int boxes = fm->figs.hd && CtHdBoxes(fm->figs.hd, again, CAMW, CAMH, x0, up);
  #pragma omp parallel for schedule(dynamic, 8) reduction(+: on)
  for (y = 0; y < CAMH - up; y++) {
    const uint8_t* const pal = objPal + (size_t)y * CAMW; const size_t row = (size_t)y * CAMW * 3; CtBattleFxLine c;
    if (!memcmp(bare + row, before + row, (size_t)CAMW * 3) || !CtBattleFxViewLine(&c, &g_frame.fight, &g_fightPic.host, y)) continue;
    c.art = s_fxArt;
    for (int x = 0; x < CAMW; x++) {
      const size_t i = (size_t)y * CAMW + x, at = (size_t)(y + up) * p->w, q = at + x0 + x;
      if (pal[x] == 0xFF && !memcmp(bare + i * 3, before + i * 3, 3)) continue;   // (one with no palette of its own is told by its colour)
      if (boxes && again[i] && !(fm->mot->own[i] == CT_MOT_FIXED && !fm->mot->world[i])) continue;
      CtBattleFxPoint pt;
      if (!CtBattleFxPointOf(&c, x, cov[i], &pt)) continue;
      CtBattleFxSpritePoints(&pt, n, x, y, cov, &g_fightPic.host, before + i * 3, objPrio[i] & 3, pal[x], p->hi + (at * n + x0 + x) * n * 3, (size_t)p->w * n * 3);
      p->has[q] = 2; memcpy(p->lo + q * 3, fb + i * 3, 3); on++;
    }
  }
  s_onSpr += on;
}

void fieldMapHdBlank(FieldMain* fm, int from) {
  CtMapHd* const h = fm->mot->map;
  if (h && h->part[0].w) memset(h->part[0].has + (size_t)from * h->part[0].w, 0, (size_t)(CAMH - from) * h->part[0].w);
}

void fieldMapHdExtra(FieldMain* fm, const CtFrameMap* map, const CtFrameWindows* fw, int side, int w, int rows, int x, int y) {
  CtMapHd* const h = fm->mot->map;
  if (!h || (fm->fight.phase && g_bMosOn) || rows <= 0 || rows > CAMH || w > CT_MOT_W || !CtMapHdRoom(&h->part[1 + side], w, rows, h->n)) return;
  CtMapHdLine line[CAMH];
  for (int r = 0; r < rows; r++) line[r] = (CtMapHdLine){ x, y + r, side ? CAMH - 1 : 0 };
  CtMapHdInks inks;
  const Job j = { map, &h->m, fm->fight.phase ? NULL : fw, fm, line, CtMapHdInksMake(&h->m, &inks) ? &inks : NULL, w, 1 + side, fm->fight.phase && map->cov && w == g_bwW, s_scenery };
  const int lay = g_bgWinLayOn; g_bgWinLayOn = 0;
  drawField(&j, &h->part[1 + side]);
  g_bgWinLayOn = lay;
}
void fieldMapHdExtraOver(const FieldMain* fm, int side, int x, int y) {
  const CtMapHd* h = fm->mot->map;
  if (h && h->part[1 + side].w && y < h->part[1 + side].rows) h->part[1 + side].has[(size_t)y * h->part[1 + side].w + x] = 0;
}
