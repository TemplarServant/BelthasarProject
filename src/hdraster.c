// hdraster.c - a field figure drawn from other art than its tiles, on the enlarged picture. See hdraster.h.
#include "hdraster.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { PX_ART, PX_ROM, PX_MIXED, PX_COVER, PX_HOLE, PX_CLEAR, PX_KEPT };   // CtHdFrame.px: what a pixel inside a figure's box took

static CtHdFrame* s_hd;
static void hdReport(void) {
  const CtHdFrame* h = s_hd;
  printf("hdart: frames %ld, with a replaced figure %ld | figures %ld | kept the ROM's art: no sheet %ld, other pixels %ld, colour math %ld, no art %ld, the frame %ld\n",
         h->frames, h->framesOn, h->figures, h->refused[CT_HDR_SHEET], h->refused[CT_HDR_PIXELS], h->refused[CT_HDR_MATH],
         h->refused[CT_HDR_ART], h->refused[CT_HDR_FRAME]);
  printf("hdart: pixels art %ld, ROM sprite %ld, mixed %ld, covered %ld, behind the map %ld, no sprite %ld, an overlay's %ld\n",
         h->px[PX_ART], h->px[PX_ROM], h->px[PX_MIXED], h->px[PX_COVER], h->px[PX_HOLE], h->px[PX_CLEAR], h->px[PX_KEPT]);
}
static CtHdFrame* hdNew(CtHdSource s, int ref) {
  if (!(s_hd = (CtHdFrame*)calloc(1, sizeof *s_hd))) return NULL;
  s_hd->source = s; s_hd->ref = ref; s_hd->hi = 0x7FFF;
  return s_hd;
}
// The probe: CT_HDART=<source> draws it on the enlarged picture, CT_HDART_REF=<source> in the vanilla pass (`pack`: with the
// pixel CT_HDART_PHASE=<x>,<y> of the art's for each of the game's); CT_HDART_ONLY=<lo>-<hi> replaces those sheets alone.
static void hdProbe(void) {
  static const char* const NAME[5] = { "", "same", "inverted", "clear", "pack" };
  const char* draw = getenv("CT_HDART"), * ref = getenv("CT_HDART_REF"), * only = getenv("CT_HDART_ONLY"), * at = getenv("CT_HDART_PHASE");
  const char* v = draw && *draw ? draw : ref;
  if (!v || !*v) return;
  int s = 1;
  while (s < 5 && strcmp(v, NAME[s])) s++;
  if (s == 5) { fprintf(stderr, "hdart: no source '%s' (same, inverted, clear, pack)\n", v); return; }
  if (!hdNew((CtHdSource)s, v == ref)) return;
  if (only) sscanf(only, "%d-%d", &s_hd->lo, &s_hd->hi);
  if (at) sscanf(at, "%d,%d", &s_hd->phaseX, &s_hd->phaseY);
  atexit(hdReport);
}
CtHdFrame* CtHdGet(void) {
  static int asked, pack;
  if (!asked) { asked = 1; hdProbe(); }
  if (s_hd && s_hd->source != CT_HD_PACK) return s_hd;
  const int now = CtArtPackSync();
  if (now != pack) { pack = now; if (s_hd) s_hd->live = 0; }   // (the pictures its pieces point to are gone)
  if (!CtArtPackScale()) return NULL;
  if (!s_hd && hdNew(CT_HD_PACK, 0) && getenv("CT_ART_PACK")) atexit(hdReport);
  return s_hd;
}
int CtHdScale(void) {
  const CtHdFrame* h = CtHdGet();
  return h && h->source == CT_HD_PACK && !h->ref ? CtArtPackScale() : 1;
}

int CtHdHasSheet(const CtHdFrame* h, int sheet) {
  return sheet >= h->lo && sheet <= h->hi && (h->source != CT_HD_PACK || CtArtPackHas(sheet));
}
int CtHdArt(CtHdFrame* h, int e, const uint8_t* blob, uint32_t len) {
  uint8_t* px = h->art[e]; CtHdPiece* p = &h->piece[e];
  *p = (CtHdPiece){ px, 16, 1, NULL, NULL, NULL };
  if (h->source == CT_HD_PACK) {
    const CtFrameObj* q = &h->fo->e[e];
    const CtArt* a = CtArtFrame(q->sheet, q->frame, blob, len);
    if (!a || q->unit < 0 || q->unit >= a->units) return 0;
    const int s = CtArtPackScale(), at = (a->at[q->unit][1] * a->stride + a->at[q->unit][0]) * s;
    *p = (CtHdPiece){ a->px + at, a->stride, s, a->cell[q->unit], a->rgba ? a->rgba + at * 4 : NULL, a->pal };
    if (h->ref)
      for (int i = 0; i < 256; i++)
        px[i] = p->cell[i] ? p->px[((i >> 4) * s + h->phaseY % s) * p->stride + (i & 15) * s + h->phaseX % s] : 0;
  }
  if (h->source == CT_HD_CLEAR) memset(px, 0, 256);
  // (a colour that differs from pixel to pixel and from entry to entry, so that a swapped row, column or unit shows)
  if (h->source == CT_HD_INVERTED)
    for (int i = 0; i < 256; i++) px[i] = px[i] ? 0 : (uint8_t)(1 + ((i >> 4) * 5 + (i & 15) * 3 + e) % 15);
  return 1;
}

// The entry's live pixel (r, c) as it stands on the screen.
static int hdTile(const CtFrameObjs* fo, const CtFrameObj* q, int r, int c) {
  const int rr = q->vflip ? q->size - 1 - r : r, cc = q->hflip ? q->size - 1 - c : c;
  const int tile = (q->tile & 0x100) | ((((q->tile >> 4) + (rr >> 3)) & 0x0F) << 4) | ((q->tile + (cc >> 3)) & 0x0F);
  return fo->tilePx[tile][(rr & 7) * 8 + (cc & 7)];
}
// The colour `rgb` mixed into the screen at picture pixel p: main5 +/- sub5, halved, clamped (field_sprite.c spritePixels).
static void hdMix(const CtHdFrame* h, int p, const uint8_t* rgb, uint8_t mixed[3]) {
  for (int z = 0; z < 3; z++) {
    const int m = h->mix.rgb[p * 3 + z] >> 3, s = rgb[z] >> 3;
    int v = h->mix.sub ? m - s : m + s;
    if (h->mix.half) v >>= 1;
    v = v < 0 ? 0 : v > 31 ? 31 : v;
    mixed[z] = (uint8_t)((v << 3) | (v >> 2));
  }
}
// What shows at picture pixel p where entry e's colour `rgb` is the top sprite pixel.
static const uint8_t* hdShown(const CtHdFrame* h, int e, int vis, int p, const uint8_t* rgb, uint8_t mixed[3], int* kind) {
  const int prio = h->fo->e[e].prio, cover = h->cover[p], level = cover & CT_HDC_LEVEL;
  const uint8_t* under = h->under + p * 3;
  if (vis == CT_HDV_HOLE) { *kind = PX_HOLE; return under; }
  if (vis == CT_HDV_SHOWS) {
    if (prio >= level) return rgb;
    *kind = PX_COVER; return under;
  }
  // The sprite is the sub pixel of the map's one, BG3's priority tiles included. With OBJ on the sub screen alone BG1 / BG2's
  // are still drawn over it.
  if (level == CT_HDC_TOP || (!h->mix.both && prio != 3 && (level == CT_HDC_FG || (cover & CT_HDC_FG_UNDER)))) { *kind = PX_COVER; return under; }
  hdMix(h, p, rgb, mixed);
  *kind = PX_MIXED;
  return mixed;
}
// Picture pixel p's k x k block, at row j and column i of it, `alpha` (0-255) of the colour over what is there; and all of it.
static void hdDot(uint8_t* out, int k, int p, int j, int i, const uint8_t* rgb, int alpha, int bright) {
  uint8_t* d = out + ((size_t)((p >> 8) * k + j) * 256 * k + (p & 255) * k + i) * 3;
  for (int z = 0; z < 3; z++) {
    const int v = bright >= 15 ? rgb[z] : bright <= 0 ? 0 : rgb[z] * bright / 15;
    d[z] = (uint8_t)(alpha == 255 ? v : (v * alpha + d[z] * (255 - alpha) + 127) / 255);
  }
}
static void hdBlock(uint8_t* out, int k, int p, const uint8_t* rgb, int bright) {
  for (int j = 0; j < k; j++) for (int i = 0; i < k; i++) hdDot(out, k, p, j, i, rgb, 255, bright);
}
// A colour `c` of a picture's own, which follows the palette's colour `was`, now `is`: as much darker or lighter as that one
// went. c = was gives `is`; `was` unchanged gives c; black gives black and white white.
static int hdTone(int c, int was, int is) {
  if (is == was) return c;
  if (is < was) return (c * is + was / 2) / was;
  return 255 - ((255 - c) * (255 - is) + (255 - was) / 2) / (255 - was);
}
// The colour of entry e's art in the pixel (y, x) of the block that stands for its pixel i, the art's nearest one. Returns how
// much of it shows (0: clear).
static int hdSample(const CtHdFrame* h, int e, int i, int k, int y, int x, uint8_t rgb[3]) {
  const CtHdPiece* a = &h->piece[e];
  if (a->cell && !a->cell[i]) return 0;
  const int ay = (2 * y + 1) * a->scale / (2 * k), ax = (2 * x + 1) * a->scale / (2 * k);
  const int at = ((i >> 4) * a->scale + ay) * a->stride + (i & 15) * a->scale + ax, v = a->px[at];
  if (!v) return 0;
  const uint8_t* c = h->fo->pal[h->fo->e[e].pal] + v * 3;
  for (int z = 0; z < 3; z++) rgb[z] = a->rgba ? (uint8_t)hdTone(a->rgba[at * 4 + z], a->pal[v * 3 + z], c[z]) : c[z];
  return a->rgba ? a->rgba[at * 4 + 3] : 255;
}
// Entry e's art on its pixel i, at picture pixel p. -1: all clear.
static int hdArtBlock(const CtHdFrame* h, uint8_t* out, int k, int e, int i, int vis, int p, int bright) {
  int what = -1;
  for (int y = 0; y < k; y++)
    for (int x = 0; x < k; x++) {
      uint8_t rgb[3], mixed[3];
      const int alpha = hdSample(h, e, i, k, y, x, rgb);
      if (!alpha) continue;
      what = PX_ART;
      hdDot(out, k, p, y, x, hdShown(h, e, vis, p, rgb, mixed, &what), alpha, bright);
    }
  return what;
}
// The entry's cell i on the picture, or -1.
static int hdPixel(const CtHdFrame* h, const CtFrameObj* q, int i) {
  const int x = q->x + (i & 15), y = h->viewY + (q->y >= 224 ? q->y - 256 : q->y) + 1 + (i >> 4);
  return (unsigned)x < 256u && (unsigned)y < 224u ? y * 256 + x : -1;
}
void CtHdDraw(CtHdFrame* h, const CtMotFrame* m, int k, uint8_t* out) {
  static uint8_t kind[256 * 224];                          // 0xFF: outside the figures' boxes
  if (!h->live) return;
  memset(kind, 0xFF, sizeof kind);
  for (int e = 0; e < 128; e++) {                          // the boxes first: what is behind the sprites
    if (!h->hd[e]) continue;
    for (int i = 0; i < 256; i++) {
      const int p = h->vis[e][i] ? hdPixel(h, &h->fo->e[e], i) : -1;
      if (p < 0 || kind[p] != 0xFF) continue;
      if (m->own[p] == CT_MOT_FIXED) { h->px[PX_KEPT]++; continue; }
      kind[p] = PX_CLEAR;
      hdBlock(out, k, p, h->under + p * 3, m->bright);
    }
  }
  for (int e = 127; e >= 0; e--) {                         // ...then every sprite on them, the front one last
    const CtFrameObj* q = &h->fo->e[e];
    for (int i = 0; i < 256; i++) {
      const int vis = h->vis[e][i], p = vis ? hdPixel(h, q, i) : -1;
      if (p < 0 || kind[p] == 0xFF) continue;
      if (h->hd[e]) {
        const int what = hdArtBlock(h, out, k, e, i, vis, p, m->bright);
        if (what >= 0) kind[p] = (uint8_t)what;
        continue;
      }
      const int v = hdTile(h->fo, q, i >> 4, i & 15);
      if (!v) continue;
      uint8_t mixed[3]; int what = PX_ROM;
      const uint8_t* c = hdShown(h, e, vis, p, h->fo->pal[q->pal] + v * 3, mixed, &what);
      kind[p] = (uint8_t)what;
      hdBlock(out, k, p, c, m->bright);
    }
  }
  for (int p = 0; p < 256 * 224; p++) if (kind[p] != 0xFF) h->px[kind[p]]++;
}

// ---- the frames between ----------------------------------------------------------------------------------------------------
// How much of the block on entry e's pixel i its art covers: 0 none, 1 a part, 2 all of it.
static int hdCovers(const CtHdFrame* h, int e, int i, int k) {
  int any = 0, all = 1; uint8_t rgb[3];
  for (int y = 0; y < k; y++)
    for (int x = 0; x < k; x++) { const int a = hdSample(h, e, i, k, y, x, rgb); any |= a; all &= a == 255; }
  return any ? all ? 2 : 1 : 0;
}
int CtHdOpaque(const CtHdFrame* h, int e, int i) { return hdCovers(h, e, i, h->piece[e].scale) != 0; }
static void hdPlain(CtHdFrame* h, int p, const uint8_t* rgb, int own, int bright) {
  h->plainOwn[p] = (uint8_t)own;
  for (int z = 0; z < 3; z++) h->plain[p * 3 + z] = (uint8_t)(bright >= 15 ? rgb[z] : bright <= 0 ? 0 : rgb[z] * bright / 15);
}
void CtHdWithout(CtHdFrame* h, const CtMotFrame* m, const uint8_t* fb, int k) {
  static uint8_t box[256 * 224];
  if (h->plainK == k) return;                              // (once a frame: fieldHdDecide clears it)
  h->plainK = k;
  memcpy(h->plain, fb, sizeof h->plain); memcpy(h->plainOwn, m->own, sizeof h->plainOwn); memset(box, 0, sizeof box);
  for (int e = 0; e < 128; e++) {
    if (!h->hd[e]) continue;
    for (int i = 0; i < 256; i++) {
      const int p = h->vis[e][i] ? hdPixel(h, &h->fo->e[e], i) : -1;
      if (p < 0 || m->own[p] == CT_MOT_FIXED) continue;
      box[p] = 1; hdPlain(h, p, h->under + p * 3, h->own[p], m->bright);
    }
  }
  for (int e = 127; e >= 0; e--) {
    const CtFrameObj* q = &h->fo->e[e];
    for (int i = 0; i < 256; i++) {
      const int vis = h->vis[e][i], p = vis ? hdPixel(h, q, i) : -1;
      if (p < 0 || !box[p]) continue;
      const uint8_t* under = h->under + p * 3; uint8_t mixed[3]; int what = PX_ART;
      const int v = h->hd[e] ? 0 : hdTile(h->fo, q, i >> 4, i & 15), full = h->hd[e] ? hdCovers(h, e, i, k) : v ? 2 : 0;
      if (!full) continue;
      const uint8_t* c = hdShown(h, e, vis, p, h->fo->pal[q->pal] + v * 3, mixed, &what);
      if (what == PX_COVER || (what == PX_HOLE && (h->cover[p] & CT_HDC_LEVEL))) hdPlain(h, p, under, h->own[p], m->bright);
      else if (!h->hd[e]) hdPlain(h, p, c, h->tag[e] | (what != PX_HOLE && q->prio == 3 ? CT_MOT_FRONT : 0), m->bright);
      else if (full == 2) h->plainOwn[p] = CT_HD_AWAY;
    }
  }
}
void CtHdEach(const CtHdFrame* h, int e, int k, void (*put)(void* to, const CtHdDot* d), void* to) {
  const CtFrameObj* q = &h->fo->e[e];
  for (int i = 0; i < 256; i++) {
    const int vis = h->vis[e][i], p = vis ? hdPixel(h, q, i) : -1;
    if (p < 0 || (vis == CT_HDV_HOLE && (h->cover[p] & CT_HDC_LEVEL))) continue;
    for (int y = 0; y < k; y++)
      for (int x = 0; x < k; x++) {
        uint8_t rgb[3], mixed[3];
        CtHdDot d = { (p & 255) * k + x, (p >> 8) * k + y, hdSample(h, e, i, k, y, x, rgb), h->tag[e], vis == CT_HDV_HOLE, rgb };
        if (!d.alpha) continue;
        if (d.hole) d.rgb = h->under + p * 3;
        else if (q->prio == 3) d.own |= CT_MOT_FRONT;
        if (vis == CT_HDV_MIXED) { hdMix(h, p, rgb, mixed); d.rgb = mixed; }
        put(to, &d);
      }
  }
}
