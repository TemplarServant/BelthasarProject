// hdraster.c - a field figure drawn from other art than its tiles, on the enlarged picture. See hdraster.h.
#include "hdraster.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { PX_ART, PX_ROM, PX_MIXED, PX_COVER, PX_HOLE, PX_CLEAR, PX_KEPT };   // CtHdFrame.px: what a pixel inside a figure's box took

static CtHdFrame* s_hd;
static void hdReport(void) {
  const CtHdFrame* h = s_hd;
  printf("hdart: frames %ld, with a replaced figure %ld | figures %ld | kept the ROM's art: no sheet %ld, other pixels %ld, colour math %ld, the frame %ld\n",
         h->frames, h->framesOn, h->figures, h->refused[CT_HDR_SHEET], h->refused[CT_HDR_PIXELS], h->refused[CT_HDR_MATH], h->refused[CT_HDR_FRAME]);
  printf("hdart: pixels art %ld, ROM sprite %ld, mixed %ld, covered %ld, behind the map %ld, no sprite %ld, an overlay's %ld\n",
         h->px[PX_ART], h->px[PX_ROM], h->px[PX_MIXED], h->px[PX_COVER], h->px[PX_HOLE], h->px[PX_CLEAR], h->px[PX_KEPT]);
}
// CT_HDART=<source> draws it on the enlarged picture, CT_HDART_REF=<source> in the vanilla pass; CT_HDART_ONLY=<lo>-<hi>
// replaces those sheets alone.
CtHdFrame* CtHdGet(void) {
  static int asked;
  if (asked) return s_hd;
  asked = 1;
  static const char* NAME[4] = { "", "same", "inverted", "clear" };
  const char* draw = getenv("CT_HDART"), * ref = getenv("CT_HDART_REF"), * only = getenv("CT_HDART_ONLY");
  const char* v = draw && *draw ? draw : ref;
  if (!v || !*v) return NULL;
  int s = 1;
  while (s < 4 && strcmp(v, NAME[s])) s++;
  if (s == 4) { fprintf(stderr, "hdart: no source '%s' (same, inverted, clear)\n", v); return NULL; }
  if (!(s_hd = (CtHdFrame*)calloc(1, sizeof *s_hd))) return NULL;
  s_hd->source = (CtHdSource)s; s_hd->ref = v == ref;
  s_hd->lo = 0; s_hd->hi = 0x7FFF;
  if (only) sscanf(only, "%d-%d", &s_hd->lo, &s_hd->hi);
  atexit(hdReport);
  return s_hd;
}

// (inverted: a colour that differs from pixel to pixel and from entry to entry, so that a swapped row, column or unit shows)
void CtHdArt(CtHdSource s, int e, uint8_t px[256]) {
  if (s == CT_HD_CLEAR) memset(px, 0, 256);
  if (s == CT_HD_INVERTED)
    for (int i = 0; i < 256; i++) px[i] = px[i] ? 0 : (uint8_t)(1 + ((i >> 4) * 5 + (i & 15) * 3 + e) % 15);
}

// The entry's live pixel (r, c) as it stands on the screen.
static int hdTile(const CtFrameObjs* fo, const CtFrameObj* q, int r, int c) {
  const int rr = q->vflip ? q->size - 1 - r : r, cc = q->hflip ? q->size - 1 - c : c;
  const int tile = (q->tile & 0x100) | ((((q->tile >> 4) + (rr >> 3)) & 0x0F) << 4) | ((q->tile + (cc >> 3)) & 0x0F);
  return fo->tilePx[tile][(rr & 7) * 8 + (cc & 7)];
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
  for (int z = 0; z < 3; z++) {                            // main5 +/- sub5, halved, clamped (field_sprite.c spritePixels)
    const int m = h->mix.rgb[p * 3 + z] >> 3, s = rgb[z] >> 3;
    int v = h->mix.sub ? m - s : m + s;
    if (h->mix.half) v >>= 1;
    v = v < 0 ? 0 : v > 31 ? 31 : v;
    mixed[z] = (uint8_t)((v << 3) | (v >> 2));
  }
  *kind = PX_MIXED;
  return mixed;
}
static void hdBlock(uint8_t* out, int k, int p, const uint8_t* rgb, int bright) {
  uint8_t c[3];
  for (int z = 0; z < 3; z++) c[z] = bright >= 15 ? rgb[z] : bright <= 0 ? 0 : (uint8_t)(rgb[z] * bright / 15);
  for (int j = 0; j < k; j++) {
    uint8_t* d = out + ((size_t)((p >> 8) * k + j) * 256 * k + (p & 255) * k) * 3;
    for (int i = 0; i < k; i++, d += 3) { d[0] = c[0]; d[1] = c[1]; d[2] = c[2]; }
  }
}
// The entry's cell i on the picture, or -1.
static int hdPixel(const CtHdFrame* h, const CtFrameObj* q, int i) {
  const int x = q->x + (i & 15), y = h->viewY + (q->y >= 224 ? q->y - 256 : q->y) + 1 + (i >> 4);
  return (unsigned)x < 256u && (unsigned)y < 224u ? y * 256 + x : -1;
}
void CtHdDraw(CtHdFrame* h, const CtMotFrame* m, int k, uint8_t* out) {
  static uint8_t kind[256 * 224];                          // 0xFF: outside the figures' boxes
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
      const int v = h->hd[e] ? h->art[e][i] : hdTile(h->fo, q, i >> 4, i & 15);
      if (!v) continue;
      uint8_t mixed[3]; int what = h->hd[e] ? PX_ART : PX_ROM;
      const uint8_t* c = hdShown(h, e, vis, p, h->fo->pal[q->pal] + v * 3, mixed, &what);
      kind[p] = (uint8_t)what;
      hdBlock(out, k, p, c, m->bright);
    }
  }
  for (int p = 0; p < 256 * 224; p++) if (kind[p] != 0xFF) h->px[kind[p]]++;
}
