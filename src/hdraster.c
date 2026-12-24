// hdraster.c - a field figure drawn from other art than its tiles, on the enlarged picture. See hdraster.h.
#include "hdraster.h"
#include "maphd.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { PX_ART, PX_ROM, PX_MIXED, PX_COVER, PX_HOLE, PX_CLEAR, PX_KEPT };   // CtHdFrame.px: what a pixel inside a figure's box took

static CtHdFrame* s_hd;
static void hdReport(void) {
  CtHdFrame* const h = s_hd;
  for (int b = 0; b < 2; b++) for (int i = 0; h->extra[b] && i < 7; i++) h->px[i] += h->extra[b]->px[i];
  if (h->lines) printf("hdart: figures in the extra lines %ld\n", h->lines);
  printf("hdart: frames %ld, with a replaced figure %ld | figures %ld, the sides' %ld | kept the ROM's art: no sheet %ld, other pixels %ld, colour math %ld, no art %ld, the frame %ld\n",
         h->frames, h->framesOn, h->figures, h->sides, h->refused[CT_HDR_SHEET], h->refused[CT_HDR_PIXELS], h->refused[CT_HDR_MATH],
         h->refused[CT_HDR_ART], h->refused[CT_HDR_FRAME]);
  printf("hdart: pixels art %ld, ROM sprite %ld, mixed %ld, covered %ld, behind the map %ld, no sprite %ld, an overlay's %ld, between frames %ld\n",
         h->px[PX_ART], h->px[PX_ROM], h->px[PX_MIXED], h->px[PX_COVER], h->px[PX_HOLE], h->px[PX_CLEAR], h->px[PX_KEPT], h->dots);
}
static CtHdFrame* hdNew(CtHdSource s, int ref) {
  if (!(s_hd = (CtHdFrame*)calloc(1, sizeof *s_hd))) return NULL;
  s_hd->source = s; s_hd->ref = ref; s_hd->hi = 0x7FFF; s_hd->rows = CT_MOT_H;
  return s_hd;
}
CtHdFrame* CtHdExtra(CtHdFrame* h, int below) {
  CtHdFrame* const e = h->extra[below] ? h->extra[below] : (h->extra[below] = (CtHdFrame*)calloc(1, sizeof *e));
  if (e) { e->source = h->source; e->ref = h->ref; e->lo = h->lo; e->hi = h->hi; e->phaseX = h->phaseX; e->phaseY = h->phaseY; }
  return e;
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
// A palette's change, for a picture in colours of its own. A pixel follows one of the palette's colours and stays as far from
// it as the artist put it, times what the change left of that colour: s of it after a fade to s of the light, 1 - w after
// one of w to white. So a change of the whole palette alike comes out as if the picture were in it, black gives black and white
// white, whatever the pixel's colour; the followed colour itself comes out exact.
enum { KEEP_ONE = 4096, KEEP_DARK = 128, WHITE = 3 * 255 };
// `is` / `was`, a colour's light now and then. The game's colours go in steps of 8, so a dark one tells little of a fade: the
// whole palette's share fills it up.
static int hdLeft(int is, int was, int isAll, int wasAll) {
  if (was >= KEEP_DARK) return is * KEEP_ONE / was;
  const int all = isAll < wasAll ? isAll * KEEP_ONE / wasAll : KEEP_ONE;
  return (is * KEEP_ONE + (KEEP_DARK - was) * all) / KEEP_DARK;
}
static void hdKeeps(uint16_t keep[16], const uint8_t* was, const uint8_t* is) {
  int w[13] = { 0 }, n[13] = { 0 };                        // each colour's light, and [0] all of them
  for (int v = 1; v <= 12; v++) {
    for (int z = 0; z < 3; z++) { w[v] += was[v * 3 + z]; n[v] += is[v * 3 + z]; }
    w[0] += w[v]; n[0] += n[v];
  }
  for (int v = 0; v < 16; v++) {
    const int all = 12 * WHITE, a = v > 12 || !v ? KEEP_ONE : hdLeft(n[v], w[v], n[0], w[0]);
    const int b = v > 12 || !v ? KEEP_ONE : hdLeft(WHITE - n[v], WHITE - w[v], all - n[0], all - w[0]);
    keep[v] = (uint16_t)(a < b ? a < KEEP_ONE ? a : KEEP_ONE : b < KEEP_ONE ? b : KEEP_ONE);
  }
}
static int hdTone(int c, int was, int is, int keep) {
  const int d = (c - was) * keep, v = is + (d < 0 ? d - KEEP_ONE / 2 : d + KEEP_ONE / 2) / KEEP_ONE;
  return v < 0 ? 0 : v > 255 ? 255 : v;
}
int CtHdArt(const CtHdFrame* h, CtHdSprite* s, int sheet, int frame, int unit, const uint8_t* blob, uint32_t len) {
  s->piece = (CtHdPiece){ s->px, 16, 1, NULL, NULL, NULL, { 0 } };
  if (h->source != CT_HD_PACK) return 1;
  const CtArt* a = CtArtFrame(sheet, frame, blob, len);
  if (!a || unit < 0 || unit >= a->units) return 0;
  const int n = CtArtPackScale(), at = (a->at[unit][1] * a->stride + a->at[unit][0]) * n;
  s->piece = (CtHdPiece){ a->px + at, a->stride, n, a->cell[unit], a->rgba ? a->rgba + at * 4 : NULL, a->pal, { 0 } };
  if (a->rgba) hdKeeps(s->piece.keep, a->pal, s->pal);
  return 1;
}
void CtHdTake(const CtHdFrame* h, CtHdSprite* s, int salt) {
  const CtHdPiece* p = &s->piece; const int n = p->scale;
  s->hd = 1;
  if (h->source == CT_HD_PACK && h->ref)
    for (int i = 0; i < 256; i++)
      s->px[i] = p->cell[i] ? p->px[((i >> 4) * n + h->phaseY % n) * p->stride + (i & 15) * n + h->phaseX % n] : 0;
  if (h->source == CT_HD_CLEAR) memset(s->px, 0, 256);
  // (a colour that differs from pixel to pixel and from sprite to sprite, so that a swapped row, column or unit shows)
  if (h->source == CT_HD_INVERTED)
    for (int i = 0; i < 256; i++) s->px[i] = s->px[i] ? 0 : (uint8_t)(1 + ((i >> 4) * 5 + (i & 15) * 3 + salt) % 15);
}

// The colour `rgb` of the sprite's pixel i mixed into the screen at picture pixel p: main5 +/- sub5, halved, clamped
// (field_sprite.c spritePixels).
static void hdMix(const CtHdFrame* h, const CtHdSprite* s, int i, int p, const uint8_t* rgb, uint8_t mixed[3]) {
  if (h->math) { ctFrameMixApply(&h->math[s - h->s][i], rgb, mixed); return; }
  const uint8_t* m = h->mix.rgb + p * 3;
  const CtFrameMix x = { (int8_t)(h->mix.sub ? -1 : 1), { (int8_t)(m[0] >> 3), (int8_t)(m[1] >> 3), (int8_t)(m[2] >> 3) }, (uint8_t)(h->mix.half != 0) };
  ctFrameMixApply(&x, rgb, mixed);
}
// What shows at picture pixel p where the colour `rgb` of the sprite's pixel i is the top sprite pixel.
static const uint8_t* hdShown(const CtHdFrame* h, const CtHdSprite* s, int i, int p, const uint8_t* rgb, uint8_t mixed[3], int* kind) {
  const int vis = s->vis[i], prio = s->prio, cover = h->cover[p], level = cover & CT_HDC_LEVEL;
  const uint8_t* under = h->under + p * 3;
  if (vis == CT_HDV_HOLE) { *kind = PX_HOLE; return under; }
  if (vis == CT_HDV_SHOWS) {
    if (prio >= level) return rgb;
    *kind = PX_COVER; return under;
  }
  // The sprite is the sub pixel of the map's one, BG3's priority tiles included. With OBJ on the sub screen alone BG1 / BG2's
  // are still drawn over it.
  if (level == CT_HDC_TOP || (!h->mix.both && prio != 3 && (level == CT_HDC_FG || (cover & CT_HDC_FG_UNDER)))) { *kind = PX_COVER; return under; }
  hdMix(h, s, i, p, rgb, mixed);
  *kind = PX_MIXED;
  return mixed;
}
// Picture pixel p's k x k block, at row j and column i of it, `alpha` (0-255) of the colour over what is there; and all of it.
static void hdDot(uint8_t* out, int w, int k, int p, int j, int i, const uint8_t* rgb, int alpha, int bright) {
  uint8_t* d = out + ((size_t)((p / w) * k + j) * w * k + (p % w) * k + i) * 3;
  for (int z = 0; z < 3; z++) {
    const int v = bright >= 15 ? rgb[z] : bright <= 0 ? 0 : rgb[z] * bright / 15;
    d[z] = (uint8_t)(alpha == 255 ? v : (v * alpha + d[z] * (255 - alpha) + 127) / 255);
  }
}
static void hdBlock(uint8_t* out, int w, int k, int p, const uint8_t* rgb, int bright) {
  for (int j = 0; j < k; j++) for (int i = 0; i < k; i++) hdDot(out, w, k, p, j, i, rgb, 255, bright);
}
// What lies behind the sprites, or in front of them, at row j and column i of pixel p's block: the scenery's other art where it
// has some; and the whole block of it.
static const uint8_t* hdUnder(const CtHdFrame* h, int k, int p, int j, int i) {
  const uint8_t* const u = h->under + p * 3, * const q = h->map ? CtMapHdDot(h->map, (size_t)p, u, k, i, j) : NULL;
  return q ? q : u;
}
static void hdUnderBlock(const CtHdFrame* h, uint8_t* out, int k, int p, int bright) {
  for (int j = 0; j < k; j++) for (int i = 0; i < k; i++) hdDot(out, h->w, k, p, j, i, hdUnder(h, k, p, j, i), 255, bright);
}
// The colour of the sprite's art in the pixel (y, x) of the block that stands for its pixel i, the art's nearest one. Returns
// how much of it shows (0: clear).
static int hdSample(const CtHdSprite* s, int i, int k, int y, int x, uint8_t rgb[3]) {
  const CtHdPiece* a = &s->piece;
  if (a->cell && !a->cell[i]) return 0;
  const int ay = (2 * y + 1) * a->scale / (2 * k), ax = (2 * x + 1) * a->scale / (2 * k);
  const int at = ((i >> 4) * a->scale + ay) * a->stride + (i & 15) * a->scale + ax, v = a->px[at];
  if (!v) return 0;
  const uint8_t* c = s->pal + v * 3;
  for (int z = 0; z < 3; z++) rgb[z] = a->rgba ? (uint8_t)hdTone(a->rgba[at * 4 + z], a->pal[v * 3 + z], c[z], a->keep[v]) : c[z];
  return a->rgba ? a->rgba[at * 4 + 3] : 255;
}
// The sprite's art on its pixel i, at picture pixel p. -1: all clear.
static int hdArtBlock(const CtHdFrame* h, uint8_t* out, int k, const CtHdSprite* s, int i, int p, int bright) {
  int what = -1;
  for (int y = 0; y < k; y++)
    for (int x = 0; x < k; x++) {
      uint8_t rgb[3], mixed[3];
      const int alpha = hdSample(s, i, k, y, x, rgb);
      if (!alpha) continue;
      what = PX_ART;
      const uint8_t* c = hdShown(h, s, i, p, rgb, mixed, &what);
      hdDot(out, h->w, k, p, y, x, what == PX_HOLE || what == PX_COVER ? hdUnder(h, k, p, y, x) : c, alpha, bright);
    }
  return what;
}
// The sprite's pixel i on the picture where something of it may show, or -1.
static int hdPixel(const CtHdFrame* h, const CtHdSprite* s, int i) {
  const int x = s->x + (i & 15), y = s->y + (i >> 4);
  return s->vis[i] && (unsigned)x < (unsigned)h->w && (unsigned)y < (unsigned)h->rows ? y * h->w + x : -1;
}
void CtHdDraw(CtHdFrame* h, const uint8_t* own, const uint8_t* world, int bright, int k, uint8_t* out) {
  static uint8_t kind[CT_HD_PIXELS];                       // 0xFF: outside the figures' boxes
  if (!h->live) return;
  memset(kind, 0xFF, sizeof kind);
  for (int e = 0; e < h->n; e++) {                         // the boxes first: what is behind the sprites
    const CtHdSprite* s = &h->s[e];
    for (int i = 0; s->hd && i < 256; i++) {
      const int p = hdPixel(h, s, i);
      if (p < 0 || kind[p] != 0xFF) continue;
      if (own[p] == CT_MOT_FIXED && !world[p]) { h->px[PX_KEPT]++; continue; }
      kind[p] = PX_CLEAR;
      hdUnderBlock(h, out, k, p, bright);
    }
  }
  for (int e = h->n - 1; e >= 0; e--) {                    // ...then every sprite on them, the front one last
    const CtHdSprite* s = &h->s[e];
    for (int i = 0; i < 256; i++) {
      const int p = hdPixel(h, s, i);
      if (p < 0 || kind[p] == 0xFF) continue;
      if (s->hd) {
        const int what = hdArtBlock(h, out, k, s, i, p, bright);
        if (what >= 0) kind[p] = (uint8_t)what;
        continue;
      }
      if (!s->px[i]) continue;
      uint8_t mixed[3]; int what = PX_ROM;
      const uint8_t* c = hdShown(h, s, i, p, s->pal + s->px[i] * 3, mixed, &what);
      kind[p] = (uint8_t)what;
      if (what == PX_HOLE || what == PX_COVER) hdUnderBlock(h, out, k, p, bright); else hdBlock(out, h->w, k, p, c, bright);
    }
  }
  for (int p = 0; p < h->w * h->rows; p++) if (kind[p] != 0xFF) h->px[kind[p]]++;
}

// ---- the frames between ----------------------------------------------------------------------------------------------------
// How much of the block on the sprite's pixel i its art covers: 0 none, 1 a part, 2 all of it.
static int hdCovers(const CtHdSprite* s, int i, int k) {
  int any = 0, all = 1; uint8_t rgb[3];
  for (int y = 0; y < k; y++)
    for (int x = 0; x < k; x++) { const int a = hdSample(s, i, k, y, x, rgb); any |= a; all &= a == 255; }
  return any ? all ? 2 : 1 : 0;
}
int CtHdOpaque(const CtHdSprite* s, int i) { return hdCovers(s, i, s->piece.scale) != 0; }
static void hdPlain(CtHdFrame* h, int p, const uint8_t* rgb, int own, int world, int bright) {
  h->plainOwn[p] = (uint8_t)own; h->plainWorld[p] = (uint8_t)world;
  for (int z = 0; z < 3; z++) h->plain[p * 3 + z] = (uint8_t)(bright >= 15 ? rgb[z] : bright <= 0 ? 0 : rgb[z] * bright / 15);
}
static int hdMargin(const CtHdFrame* h, int p) { return h->world[p] & CT_MOT_PLACE ? h->world[p] | CT_MOT_UNDER : 0; }
void CtHdWithout(CtHdFrame* h, const CtMotFrame* m, const uint8_t* fb, int k) {
  static uint8_t box[CT_HD_PIXELS];
  const size_t n = (size_t)h->w * CT_MOT_H;
  if (h->plainK == k) return;                              // (once a frame: fieldHdDecide clears it)
  h->plainK = k;
  memcpy(h->plain, fb, n * 3); memcpy(h->plainOwn, m->own, n); memcpy(h->plainWorld, m->world, n); memset(box, 0, n);
  for (int e = 0; e < h->n; e++)
    for (int i = 0; h->s[e].hd && i < 256; i++) {
      const int p = hdPixel(h, &h->s[e], i);
      if (p < 0 || (m->own[p] == CT_MOT_FIXED && !m->world[p])) continue;
      box[p] = 1; hdPlain(h, p, h->under + p * 3, h->own[p], h->world[p], m->bright);
    }
  for (int e = h->n - 1; e >= 0; e--) {
    const CtHdSprite* s = &h->s[e];
    for (int i = 0; i < 256; i++) {
      const int p = hdPixel(h, s, i);
      if (p < 0 || !box[p]) continue;
      uint8_t mixed[3]; int what = PX_ART;
      const int full = s->hd ? hdCovers(s, i, k) : s->px[i] ? 2 : 0;
      if (!full) continue;
      const uint8_t* c = hdShown(h, s, i, p, s->pal + s->px[i] * 3, mixed, &what);
      if (what == PX_COVER || (what == PX_HOLE && (h->cover[p] & CT_HDC_LEVEL)))
        hdPlain(h, p, h->under + p * 3, h->own[p], h->world[p], m->bright);
      // (the margin under a sprite: CtMotFrame.world, its colour in h->under)
      else if (!s->hd) hdPlain(h, p, c, s->tag | (what != PX_HOLE && s->prio == 3 ? CT_MOT_FRONT : 0), hdMargin(h, p), m->bright);
      else if (full == 2) { h->plainOwn[p] = CT_HD_AWAY; h->plainWorld[p] = (uint8_t)hdMargin(h, p); }
    }
  }
}
void CtHdEach(CtHdFrame* h, const CtHdSprite* s, int k, void (*put)(void* to, const CtHdDot* d), void* to) {
  for (int i = 0; i < 256; i++) {
    const int vis = s->vis[i], p = hdPixel(h, s, i);
    if (p < 0) continue;
    const int hole = vis != CT_HDV_HOLE ? 0 : h->cover[p] & CT_HDC_LEVEL ? 2 : 1;
    for (int y = 0; y < k; y++)
      for (int x = 0; x < k; x++) {
        uint8_t rgb[3], mixed[3];
        CtHdDot d = { (p % h->w) * k + x, (p / h->w) * k + y, 0, s->tag, hole, rgb };
        if (s->hd) d.alpha = hdSample(s, i, k, y, x, rgb); else if (s->px[i]) { d.alpha = 255; memcpy(rgb, s->pal + s->px[i] * 3, 3); }
        if (!d.alpha) continue;
        if (d.hole) d.rgb = hdUnder(h, k, p, y, x);
        else if (s->prio == 3) d.own |= CT_MOT_FRONT;
        if (vis == CT_HDV_MIXED) { hdMix(h, s, i, p, rgb, mixed); d.rgb = mixed; }
        put(to, &d); h->dots++;
      }
  }
}
