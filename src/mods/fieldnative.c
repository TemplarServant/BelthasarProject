// fieldnative.c -- the field's frames between, drawn natively (a mod: settings.h interpolate; see CLAUDE.md "Mods are
// outside the mandate"). Where the reprojection (motion.c CtMotRaster) shifts the composed frame's pixels, this redraws
// the frame at the moment t between two logic frames from its parts:
//   - the map's layers (scene.c CtFieldSceneLayers: BG1/BG2/BG3 x priority 0/1, one period each), sampled at the
//     camera's and each layer's scroll at t (CtMotFit's continuous offsets), with the bake's layer order, sub screen
//     and colour math, per output pixel;
//   - every pixel each sprite put down this frame (CtMotFrame.spx, in paint order; an occluder's hole clears what is
//     under it), at its object's place at t, hidden by the priority-1 foreground unless the pixel is in front of it;
//   - a figure that takes other art (hdraster.h, a mod): that art in the place of its sprites' pixels;
//   - screen-fixed pixels (the box, the curtain, blank lines: CtMotSettle's FIXED) from the composed frame;
//   - the iris, the colour window and the caption plane when cur->nativeFx carries them (fieldnative.h).
#include "fieldnative.h"
#include "motion.h"
#include "hdraster.h"
#include "maphd.h"
#include "scene.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define BL1 1
#define BL2 2
#define BL3 4

static long fdiv(long a, long b) { long q = a / b; if ((a % b) && ((a < 0) != (b < 0))) q--; return q; }
static int wrapi(long v, int n) { long r = v % n; if (r < 0) r += n; return (int)r; }
static uint8_t dimc(uint8_t c, int bright) { return bright >= 15 ? c : bright <= 0 ? 0 : (uint8_t)(c * bright / 15); }

// The sprites' own plane: a pixel's colour, 0 none / 1 a sprite's / 2 one in front of the foreground, its OBJ palette, and how
// much of it shows (all of it but for other art).
typedef struct { uint8_t* rgb, * what, * pal, * alpha; int W, H, palNow; const int* sx, * sy; } SprPlane;
static void planePut(void* to, const CtHdDot* d) {
  const SprPlane* s = (const SprPlane*)to;
  const int X = d->X + s->sx[d->own & 0x7F], Y = d->Y + s->sy[d->own & 0x7F];
  if ((unsigned)X >= (unsigned)s->W || (unsigned)Y >= (unsigned)s->H) return;
  const size_t q = (size_t)Y * s->W + X;
  const int behind = (s->what[q] ? s->alpha[q] : 0) * (255 - d->alpha) / 255;   // (what still shows of the sprite there)
  if (d->low && !behind) {                                 // (seen inside the iris alone, wherever its edge is then)
    memcpy(s->rgb + q * 3, d->art, 3); s->what[q] = 3; s->alpha[q] = (uint8_t)d->alpha; s->pal[q] = (uint8_t)s->palNow; return; }
  if (d->hole) { s->alpha[q] = (uint8_t)behind; if (!behind) s->what[q] = 0; return; }
  const int all = d->alpha + behind;
  for (int z = 0; z < 3; z++) s->rgb[q * 3 + z] = (uint8_t)((d->rgb[z] * d->alpha + s->rgb[q * 3 + z] * behind + all / 2) / all);
  s->what[q] = (d->own & CT_MOT_FRONT) ? 2 : 1; s->alpha[q] = (uint8_t)all; s->pal[q] = (uint8_t)s->palNow;
}
// The other art of the sprites painted from the one at `at` (h->s, back to front) up to the owner `upTo`. Returns the next.
static int planeArt(SprPlane* s, CtHdFrame* h, int at, int upTo, int k) {
  for (; at >= 0; at--) {
    const CtHdSprite* q = &h->s[at];
    if (!q->hd || !q->tag) continue;
    if (q->tag > upTo) break;
    s->palNow = q->palOf; CtHdEach(h, q, k, planePut, s);
  }
  return at;
}

static int marginsUnder(const uint8_t* world, int n) { for (int i = 0; i < n; i++) if (world[i] & CT_MOT_UNDER) return 1; return 0; }

// The margins' pixel of plane `place` (CtMotFrame.world) the last frame showed at its column x, row y, under this frame's
// brightness, into `out`. Returns its world byte, 0: none there.
static int lastMargin(const CtMotFrame* prev, long x, long y, int place, int bright, uint8_t* out) {
  if (x < 0 || x >= prev->w || y < 0 || y >= CT_MOT_H) return 0;
  const size_t q = (size_t)y * prev->w + x;
  const int mw = prev->world[q];
  if ((mw & CT_MOT_PLACE) != place) return 0;
  if (mw & CT_MOT_UNDER) { for (int z = 0; z < 3; z++) out[z] = dimc(prev->under[q * 3 + z], bright); return mw; }
  for (int z = 0; z < 3; z++) {
    const int c = prev->shown[q * 3 + z], v = prev->bright == bright ? c : prev->bright <= 0 ? 0 : c * bright / prev->bright;
    out[z] = (uint8_t)(v > 255 ? 255 : v);
  }
  return mw;
}

// ---- The field's picture at a time between two frames ----
static const uint8_t bitOf[6] = { BL3, BL2, BL1, BL2, BL1, BL3 };
// What every row of it is drawn from, worked out once a picture (the steps below, in their order).
typedef struct {
  const CtMotFrame* cur, * prev; const CtSceneLayers* L; CtHdFrame* hd;
  const uint8_t* fb, * owners, * world;       // the frame as composed, who owns each pixel, the widescreen's margins
  uint8_t* out;
  int w, t, k, W, H;                          // the 1x width, the time (of 256), the scale; the picture
  double tt, back;
  double cdx, cdy;                            // the camera's shift at t
  long camXk, camYk, offXk[6], offYk[6];      // it and each layer's place, in 1/k pixels
  int sx[128], sy[128];                       // each object's shift, in 1/k pixels
  uint8_t* sp, * spf, * spp, * spa;           // the sprites' plane: colours, kind, palette, the other art's share
  int act[6];                                 // the layer shows on either screen
  const uint8_t* margins;                     // the margins with no sprite over them
  long stillK[6], stillA[6]; int still[6];
  int* tab, * x1T, * inT, * fxT, * fcT, * fx2T, * fc2T;   // the columns
  const CtFieldNativeFx* fx, * was;           // the windows and the caption plane, and the last frame's circle
  long capXk, capYk;
  const CtMapHd* art; int* same, * cellE; uint8_t* ptT;   // the scenery's other art
} FieldBetween;
// Every place at t follows one rule: the whole 1/k pixel under it on the map, floor(p * k). The screen shows map pixel
// camXk / k + X / k, a layer its pixel at the camera plus its offset, an object its map place less the camera -- each
// the floor of its own sum, so whatever moves together at t lands together (a layer held to the camera or to the
// screen, an object standing on the map or walking with the camera). Rounding the parts apart would leave a layer
// held to the screen a fraction off. At t = 256 and 1x this is the frame as composed.
static long betweenFloor(double p, int k) { return (long)floor(p * k + 1e-9); }
// The camera and the layers' places at t.
static void betweenPlace(FieldBetween* b, int dcx, int dcy) {
  const CtMotFrame* const cur = b->cur; const CtMotFrame* const prev = b->prev; const int k = b->k; const double tt = b->tt;
  const double back = b->back;
  // the camera and the layers' own offsets at t, in 1/k pixels
  double cdx, cdy; CtMotCamShift(cur, prev, tt, dcx, dcy, &cdx, &cdy);   // (its continuous place: CtMotFit)
  double camXt = cur->camX + cdx, camYt = cur->camY + cdy;
  double o2x = cur->o2x - back * (cur->o2x - prev->o2x), o2y = cur->o2y - back * (cur->o2y - prev->o2y);
  double o3x = cur->o3x - back * (cur->o3x - prev->o3x), o3y = cur->o3y - back * (cur->o3y - prev->o3y);
  if (cur->qFrac && prev->qFrac && !g_ctMotNoFrac) {
    o2x = prev->q2x + (cur->q2x - prev->q2x) * tt; o2y = prev->q2y + (cur->q2y - prev->q2y) * tt;
    o3x = prev->q3x + (cur->q3x - prev->q3x) * tt; o3y = prev->q3y + (cur->q3y - prev->q3y) * tt;
  }
  if (fabs(o2x - cur->o2x) > 32 || fabs(o2y - cur->o2y) > 32) { o2x = cur->o2x; o2y = cur->o2y; }
  if (fabs(o3x - cur->o3x) > 32 || fabs(o3y - cur->o3y) > 32) { o3x = cur->o3x; o3y = cur->o3y; }
  b->camXk = betweenFloor(camXt, k); b->camYk = betweenFloor(camYt, k);
  { const double ox[6] = { o3x, o2x, 0, o2x, 0, o3x }, oy[6] = { o3y, o2y, 0, o2y, 0, o3y };
    for (int i = 0; i < 6; i++) { b->offXk[i] = betweenFloor(camXt + ox[i], k); b->offYk[i] = betweenFloor(camYt + oy[i], k); } }
  b->cdx = cdx; b->cdy = cdy;
}
// Each object's shift at t (its place at t against where this frame drew it), in 1/k pixels.
static void betweenShifts(FieldBetween* b) {
  const CtMotFrame* const cur = b->cur; const CtMotFrame* const prev = b->prev; const int k = b->k; const double tt = b->tt;
  const double cdx = b->cdx; const double cdy = b->cdy;
  int* const sx = b->sx, * const sy = b->sy;
  memset(b->sx, 0, sizeof b->sx); memset(b->sy, 0, sizeof b->sy);
  for (int i = 0; i < cur->nspr && i < 120; i++) {
    int j = 0; while (j < prev->nspr && prev->sprKey[j] != cur->sprKey[i]) j++;
    // (new, or a jump: at its map place, where the map is at t)
    sx[CT_MOT_SPR + i] = (int)-betweenFloor(cdx, k); sy[CT_MOT_SPR + i] = (int)-betweenFloor(cdy, k);
    if (j < prev->nspr) {
      int wx = cur->sprX[i] - prev->sprX[j], wy = cur->sprY[i] - prev->sprY[j];
      if (abs(wx) <= 32 && abs(wy) <= 32) {
        // (its map place at t, floor(sprX - back * wx), less the screen's at t, camXk, against where this frame drew it:
        // the whole pixels cancel)
        double sdx, sdy; CtMotSprShift(cur, i, prev, j, tt, wx, wy, &sdx, &sdy);
        sx[CT_MOT_SPR + i] = (int)(betweenFloor(sdx, k) - betweenFloor(cdx, k)); sy[CT_MOT_SPR + i] = (int)(betweenFloor(sdy, k) - betweenFloor(cdy, k));
      }
    }
  }
}
// the sprites, in paint order, into their own plane: 0 none, 1 a sprite pixel, 2 one in front of the foreground, 3 one
// seen inside the iris alone (motion.h, `low`)
static int betweenSprites(FieldBetween* b) {
  const CtMotFrame* const cur = b->cur; CtHdFrame* const hd = b->hd; const int k = b->k; const int W = b->W;
  const int H = b->H; const int* const sx = b->sx; const int* const sy = b->sy;
  static uint8_t* sp; static uint8_t* spf; static uint8_t* spp; static uint8_t* spa; static size_t spN;
  if (spN < (size_t)W * H) {
    free(sp); free(spf); free(spp); free(spa);
    sp = (uint8_t*)malloc((size_t)W * H * 3); spf = (uint8_t*)malloc((size_t)W * H); spp = (uint8_t*)malloc((size_t)W * H);
    spa = (uint8_t*)malloc((size_t)W * H);
    spN = (sp && spf && spp && spa) ? (size_t)W * H : 0;
  }
  if (!spN) return 0;
  memset(spf, 0, (size_t)W * H);
  if (hd) memset(spa, 255, (size_t)W * H);
  SprPlane plane = { sp, spf, spp, spa, W, H, 0, b->sx, b->sy };
  int artAt = hd ? hd->n - 1 : -1;                         // (the next sprite whose other art is to be drawn)
  for (int n = 0; n < cur->nspx; n++) {
    int own = cur->spx[n].own, o = own & 0x7F;
    if (hd) { artAt = planeArt(&plane, hd, artAt, o, k); if (CtHdTakes(hd, own)) continue; }
    int X0 = cur->spx[n].x * k + sx[o], Y0 = cur->spx[n].y * k + sy[o];
    uint8_t f = cur->spx[n].low ? 3 : cur->spx[n].hole ? 0 : (own & CT_MOT_FRONT) ? 2 : 1;
    for (int j = 0; j < k; j++) {
      int Y = Y0 + j; if ((unsigned)Y >= (unsigned)H) continue;
      for (int i = 0; i < k; i++) {
        int X = X0 + i; if ((unsigned)X >= (unsigned)W) continue;
        size_t q = (size_t)Y * W + X;
        // (in front of the foreground is per pixel, as the compositor's front mask: the sprite that wins it carries its
        // own priority, so a later priority-2 unit over a priority-3 one goes behind the foreground again; drawSprite)
        spf[q] = f;
        if (f) { sp[q * 3] = cur->spx[n].r; sp[q * 3 + 1] = cur->spx[n].g; sp[q * 3 + 2] = cur->spx[n].b; spp[q] = cur->spx[n].pal; }
        if (hd) spa[q] = 255;
      }
    }
  }
  if (hd) planeArt(&plane, hd, artAt, CT_MOT_SPR + CT_MOT_MAXSPR, k);
  b->sp = sp; b->spf = spf; b->spp = spp; b->spa = spa;
  return 1;
}
// the widescreen margins of this frame with no sprite over them (CtMotFrame.world): their colours as shown
static int betweenMargins(FieldBetween* b) {
  const CtMotFrame* const cur = b->cur; CtHdFrame* const hd = b->hd; const uint8_t* const fb = b->fb;
  const uint8_t* const world = b->world; const int w = b->w;
  static uint8_t* mar; static size_t marN;
  const uint8_t* margins = fb;
  if (w > 256 && marginsUnder(world, w * CT_MOT_H)) {
    const uint8_t* under = hd ? hd->under : cur->under;
    if (marN < (size_t)w * CT_MOT_H * 3) { free(mar); marN = (size_t)w * CT_MOT_H * 3; mar = (uint8_t*)malloc(marN); if (!mar) marN = 0; }
    if (!marN) return 0;
    memcpy(mar, fb, (size_t)w * CT_MOT_H * 3); margins = mar;
    for (int i = 0; i < w * CT_MOT_H; i++)
      if (world[i] & CT_MOT_UNDER) for (int z = 0; z < 3; z++) mar[i * 3 + z] = dimc(under[i * 3 + z], cur->bright);
  }
  b->margins = margins;
  return 1;
}
// The columns, once for every row: each layer's x, the 1x column, the scroll mask (the widescreen's sides).
static int betweenColumns(FieldBetween* b) {
  const CtMotFrame* const cur = b->cur; const CtSceneLayers* const L = b->L; const int w = b->w; const int k = b->k;
  const int W = b->W; const long camXk = b->camXk; const long* const offXk = b->offXk; const int* const act = b->act;
  const int* const still = b->still; const long* const stillK = b->stillK; const long* const stillA = b->stillA;
  const int wide = w > 256;
  // a still backdrop (the host fieldWideStill): held to the picture -- its layer column at the view's column 0 (stillK) shown
  // at the picture's middle 256 (from stillA), in 1/k pixels -- and mirrored past them
  for (int i = 0; i < 6; i++) {
    b->still[i] = bitOf[i] != BL1 && (L->still & bitOf[i]);
    long o = b->still[i] ? cur->camX + (bitOf[i] == BL2 ? cur->o2x : cur->o3x) : 0;
    b->stillK[i] = (o + L->viewX) * k; b->stillA[i] = (o + (w - 256) / 2) * k;
  }
  static int* tab; static size_t tabN;
  if (tabN < (size_t)W * 12) { free(tab); tab = (int*)malloc((size_t)W * 12 * sizeof(int)); tabN = tab ? (size_t)W * 12 : 0; }
  if (!tab) return 0;
  int* x1T = tab + 6 * W; int* inT = tab + 7 * W; int* fxT = tab + 8 * W; int* fcT = tab + 9 * W;
  int* fx2T = tab + 10 * W; int* fc2T = tab + 11 * W;
  for (int X = 0; X < W; X++) {
    x1T[X] = X / k;
    long cx = fdiv(camXk + X, k);
    inT[X] = !wide || (cx >= cur->mx0 && cx < cur->mx1);
    // (the frame's own column showing map column cx: a world pixel the frame drew screen-fixed -- the widescreen
    //  margins, CtMotFrame.world -- is taken from there, so it moves with the camera at t)
    long xs = cx - cur->camX;
    fxT[X] = xs >= 0 && xs < w ? (int)xs : -1;
    fcT[X] = xs < 0 ? 0 : xs >= w ? w - 1 : (int)xs;   // (a side column the frame never drew -- the picture's edge at
                                                        //  t -- takes the frame's nearest)
    // (the margins' BG2 plane -- world 2 -- at BG2's place at t, not the camera's: the frame's column showing BG2's
    //  column there)
    long xs2 = fdiv(offXk[1] + X, k) - (cur->camX + cur->o2x);
    fx2T[X] = xs2 >= 0 && xs2 < w ? (int)xs2 : -1;
    fc2T[X] = xs2 < 0 ? 0 : xs2 >= w ? w - 1 : (int)xs2;
    for (int i = 0; i < 6; i++) {
      long u = offXk[i] + X;
      if (still[i]) { long p = 512L * k, s = ((u - stillA[i]) % p + p) % p; u = stillK[i] + (s < 256L * k ? s : p - 1 - s); }
      tab[i * W + X] = act[i] ? wrapi(fdiv(u, k), L->w[i]) : 0;
    }
  }
  b->tab = tab; b->x1T = x1T; b->inT = inT; b->fxT = fxT; b->fcT = fcT; b->fx2T = fx2T; b->fc2T = fc2T;
  return 1;
}
// the iris, the colour window, the caption plane (the frame's own; the caption plane at its scroll at t)
static void betweenWindows(FieldBetween* b) {
  const CtMotFrame* const cur = b->cur; const CtMotFrame* const prev = b->prev; const int k = b->k; const double tt = b->tt;
  const double back = b->back;
  const CtFieldNativeFx* fx = (const CtFieldNativeFx*)cur->nativeFx;
  // C0/21E1's circle opens or closes a pixel or two of radius a frame: at t each of its rows ends between where the two frames
  // have it, as the figures inside it stand (a row one of them does not have opens from the centre). Another circle, a radius
  // that starts again or a text box moving over the rows: the frame's own.
  const CtFieldNativeFx* was = (const CtFieldNativeFx*)prev->nativeFx;
  if (!(fx && was && fx->irisOn && was->irisOn && fx->circOn && was->circOn && fx->circX == was->circX && fx->circY == was->circY &&
        abs(fx->circR - was->circR) <= 2 && fx->circBox == was->circBox && fx->viewX == was->viewX)) was = NULL;
  long capXk = 0, capYk = 0;
  if (fx && fx->capOn) {
    double bx = cur->bg3X - back * (cur->bg3X - prev->bg3X), by = cur->bg3Y - back * (cur->bg3Y - prev->bg3Y);
    if (cur->qFrac && prev->qFrac && !g_ctMotNoFrac) { bx = prev->qbx + (cur->qbx - prev->qbx) * tt; by = prev->qby + (cur->qby - prev->qby) * tt; }
    if (fabs(bx - cur->bg3X) > 32 || fabs(by - cur->bg3Y) > 32) { bx = cur->bg3X; by = cur->bg3Y; }
    capXk = (long)floor(bx * k + 1e-9); capYk = (long)floor(by * k + 1e-9);
  }
  b->fx = fx; b->was = was; b->capXk = capXk; b->capYk = capYk;
}
// The scenery's other art (maphd.h, a mod): each layer's row is then drawn at this scale first, and read by the picture's own
// columns. ptT: the point of the k its column's pixel is enlarged to; cellE:
// where the columns of its cell end.
static int betweenArt(FieldBetween* b) {
  const CtMotFrame* const cur = b->cur; const int w = b->w; const int k = b->k; const int W = b->W;
  const long* const offXk = b->offXk; const int* const still = b->still; const long* const stillK = b->stillK;
  const long* const stillA = b->stillA; const int* const tab = b->tab;
  const CtMapHd* const art = cur->map && cur->map->part[0].w ? cur->map : NULL;
  static int* same, * cellE; static uint8_t* ptT; static size_t subN;
  if (art) {
    if (subN < (size_t)W) { free(same); free(ptT); same = (int*)malloc((size_t)W * 12 * sizeof(int)); ptT = (uint8_t*)malloc((size_t)W * 6); subN = same && ptT ? (size_t)W : 0; }
    if (!subN) return 0;
    cellE = same + (size_t)W * 6;
    for (int X = 0; X < W; X++) {
      for (int i = 0; i < 6; i++) {
        long u = offXk[i] + X;
        if (still[i]) { long p = 512L * k, s = ((u - stillA[i]) % p + p) % p; u = stillK[i] + (s < 256L * k ? s : p - 1 - s); }
        same[i * W + X] = X; ptT[i * W + X] = (uint8_t)wrapi(u, k);
      }
    }
    for (int i = 0; i < 6; i++)
      for (int X = W - 1; X >= 0; X--) { const int* c = tab + i * W + X; cellE[i * W + X] = X + 1 < W && c[1] >> 3 == c[0] >> 3 ? cellE[i * W + X + 1] : X + 1; }
  }
  b->art = art; b->same = same; b->cellE = cellE; b->ptT = ptT;
  return 1;
}
// One row of the picture.
static void betweenRow(const FieldBetween* b, int Y) {
  const CtMotFrame* const cur = b->cur; const CtMotFrame* const prev = b->prev; const CtSceneLayers* const L = b->L;
  CtHdFrame* const hd = b->hd; const uint8_t* const fb = b->fb; const uint8_t* const world = b->world; const int w = b->w;
  const int t = b->t; const int k = b->k; const int W = b->W; const uint8_t* const owners = b->owners;
  const uint8_t* const margins = b->margins; const int* const x1T = b->x1T; const int* const inT = b->inT;
  const int* const fxT = b->fxT; const int* const fcT = b->fcT; const int* const fx2T = b->fx2T;
  const int* const fc2T = b->fc2T; const int* const same = b->same; const int* const cellE = b->cellE;
  const uint8_t* const ptT = b->ptT; const uint8_t* const sp = b->sp; const uint8_t* const spf = b->spf;
  const uint8_t* const spp = b->spp; const uint8_t* const spa = b->spa; const long* const offXk = b->offXk;
  const long* const offYk = b->offYk; const int* const act = b->act; const long camXk = b->camXk;
  const long camYk = b->camYk; const long capXk = b->capXk; const long capYk = b->capYk;
  const CtFieldNativeFx* const fx = b->fx; const CtFieldNativeFx* const was = b->was; const CtMapHd* const art = b->art;
  const int* const cols = b->tab;
  const int mainT = L->mainT, subT = L->subT, blend = L->blendEn, fgT = mainT | subT;
  const int bright = cur->bright, wide = w > 256, gone = wide && prev->shownOk;
  int y1 = Y / k;
  uint8_t* o = b->out + (size_t)Y * W * 3;
  const uint8_t* ownRow = owners + (size_t)y1 * w; const uint8_t* fbRow = fb + (size_t)y1 * w * 3;
  const uint8_t* lrow[6]; const uint8_t* crow[6]; const uint8_t* below[6] = { 0 };   // (below: BG1's next row, for cur->glow)
  for (int i = 0; i < 6; i++) {
    int ly = wrapi(fdiv(offYk[i] + Y, k), L->h[i]);
    lrow[i] = L->rgb[i] + (size_t)ly * L->w[i] * 3; crow[i] = L->cov[i] + (size_t)ly * L->w[i];
    if (cur->glow && bitOf[i] == BL1 && ly + 1 < L->h[i]) below[i] = crow[i] + L->w[i];
  }
  uint8_t* const own1 = art ? (uint8_t*)malloc((size_t)W * 26) : NULL;   // (a layer's row: its colours, what it covers, the next one's)
  for (int i = 0; own1 && i < 6; i++) {
    if (!act[i]) continue;
    uint8_t* const rgb = own1 + (size_t)i * W * 4, * const cov = rgb + (size_t)W * 3;
    const int ly = wrapi(fdiv(offYk[i] + Y, k), L->h[i]), sy = wrapi(offYk[i] + Y, k);
    CtMapHdLayerRow(art, i, ly, sy, cols + i * W, cellE + i * W, ptT + i * W, k, W, rgb, cov);
    if (below[i]) {
      uint8_t* const next = own1 + (size_t)(24 + i / 4) * W;   // (BG1's two, 2 and 4)
      CtMapHdLayerRow(art, i, ly + 1, sy, cols + i * W, cellE + i * W, ptT + i * W, k, W, NULL, next); below[i] = next;
    }
    lrow[i] = rgb; crow[i] = cov;
  }
  const int* const tab = own1 ? same : cols;
  const uint8_t* spRow = sp + (size_t)Y * W * 3; const uint8_t* spfRow = spf + (size_t)Y * W; const uint8_t* sppRow = spp + (size_t)Y * W;
  const uint8_t* spaRow = hd ? spa + (size_t)Y * W : NULL;
  long irisA = 0, irisB = 0;                         // (the iris's row: from irisA to before irisB, in 1/k view pixels)
  if (fx && fx->irisOn && y1 < 224) {
    irisA = (long)fx->irisL[y1] * k; irisB = (fx->irisR[y1] + 1L) * k;
    if (was) {
      const long mid = (2L * fx->circX + 1) * k / 2;
      long a = (long)was->irisL[y1] * k, b = (was->irisR[y1] + 1L) * k;
      if (b <= a) a = b = mid;
      if (irisB <= irisA) irisA = irisB = mid;
      irisA = a + fdiv((irisA - a) * t + 128, 256); irisB = b + fdiv((irisB - b) * t + 128, 256);
    }
  }
  const int capY = fx && fx->capOn ? wrapi(fdiv(capYk + Y, k), fx->capH) : 0;
  const long ys = fdiv(camYk + Y, k) - cur->camY;    // (the frame's row showing this one's map row at t: the world pixels)
  const uint8_t* worldRow = ys >= 0 && ys < CT_MOT_H ? world + (size_t)ys * w : NULL;
  const uint8_t* fbWorld = worldRow ? margins + (size_t)ys * w * 3 : NULL;
  const uint8_t* worldHere = world + (size_t)y1 * w; const uint8_t* marRow = margins + (size_t)y1 * w * 3;
  const long ys2 = fdiv(offYk[1] + Y, k) - (cur->camY + cur->o2y);   // (...and BG2's row there: the margins' BG2 plane)
  const uint8_t* world2Row = ys2 >= 0 && ys2 < CT_MOT_H ? world + (size_t)ys2 * w : NULL;
  const uint8_t* fbWorld2 = world2Row ? margins + (size_t)ys2 * w * 3 : NULL;
  for (int X = 0; X < W; X++, o += 3) {
    int x1 = x1T[X];
    // the iris: window 1 takes BG1 and BG2 off the screen inside its row, or one of them (C0/264F's circle: BG1)
    const long xk = fx ? X - (long)fx->viewX * k : 0;
    const int iris = xk >= irisA && xk < irisB;
    const int spf1 = spfRow[X] == 3 ? iris : spfRow[X];
    // the widescreen's margins: their pixel here, and what of them (CtMotFrame.world) decides against a sprite
    const uint8_t* mp = NULL; int mw = 0; uint8_t last[3];
    #define PLACE(row, x) ((row)[x] & CT_MOT_PLACE)
    if (worldRow && fxT[X] >= 0 && PLACE(worldRow, fxT[X]) == 1) { mp = fbWorld + fxT[X] * 3; mw = worldRow[fxT[X]]; }
    else if (world2Row && fx2T[X] >= 0 && PLACE(world2Row, fx2T[X]) == 2) { mp = fbWorld2 + fx2T[X] * 3; mw = world2Row[fx2T[X]]; }
    else if (ownRow[x1] == CT_MOT_FIXED && !worldHere[x1]) { memcpy(o, fbRow + x1 * 3, 3); continue; }
    else if (inT[X]) ;
    // (a place the camera has carried out of this frame: the last one showed it. Its nearest column here may be the room's)
    else if (gone && (!worldRow || fxT[X] < 0) &&
             (mw = lastMargin(prev, fdiv(camXk + X, k) - prev->camX, ys + cur->camY - prev->camY, 1, bright, last)) != 0) mp = last;
    else if (gone && (!world2Row || fx2T[X] < 0) &&
             (mw = lastMargin(prev, fdiv(offXk[1] + X, k) - prev->camX - prev->o2x, ys2 + cur->camY + cur->o2y - prev->camY - prev->o2y,
                              2, bright, last)) != 0) mp = last;
    else if (worldRow && fxT[X] < 0 && PLACE(worldRow, fcT[X]) == 1) { mp = fbWorld + fcT[X] * 3; mw = worldRow[fcT[X]]; }
    else if (world2Row && (fx2T[X] < 0 || PLACE(world2Row, fx2T[X]) != 2) && PLACE(world2Row, fc2T[X]) == 2) { mp = fbWorld2 + fc2T[X] * 3; mw = world2Row[fc2T[X]]; }
    else if (worldHere[x1]) { mp = marRow + x1 * 3; mw = worldHere[x1]; }   // (where the two planes meet: the frame's own)
    #undef PLACE
    if (mp && (!spf1 || (mw & CT_MOT_TOP) || ((mw & CT_MOT_HIGH) && spf1 != 2))) { memcpy(o, mp, 3); continue; }
    if (!mp && !inT[X]) {                              // the widescreen's sides end at the scroll mask -- but for the layers
      uint8_t c[3] = { 0, 0, 0 };                      //   scrolling on their own, composed as field_wide.c fieldPastEdge
      const long mx = fdiv(camXk + X, k);           // (left side's, right's -- none past the margins it ends at: L->cut)
      const int bey = mx < cur->mx0 ? ((L->cut & 1) && mx < L->cutL ? 0 : L->beyond & 0xFF)
                                    : ((L->cut & 2) && mx >= L->cutR ? 0 : (L->beyond >> 8) & 0xFF);
      if (bey) {
        int i = 5;
        for (; i >= 0; i--) if ((bey & bitOf[i]) && (mainT & bitOf[i]) && act[i] && crow[i][tab[i * W + X]]) break;
        if (i >= 0) memcpy(c, lrow[i] + tab[i * W + X] * 3, 3); else memcpy(c, cur->past[mx >= cur->mx0], 3);
        int st = 5;                                    // (the sub screen's: the room's void is over BG3's low tiles there)
        for (; st >= 0; st--) if ((bey & bitOf[st]) && (subT & bitOf[st]) && act[st] && crow[st][tab[st * W + X]]) break;
        const int voidSub = (subT & 3) && st <= 0, lay = i >= 0 ? bitOf[i] : 0x20;
        const int colOn = fx && fx->colOn && y1 < 224, xv = colOn ? x1 - fx->viewX : 0, colIn = colOn && xv >= 0 && xv < 256 && xv >= fx->colL[y1] && xv <= fx->colR[y1];
        if (!(fx && fx->colOn && !colIn)) {
          if (voidSub ? i >= 0 : st >= 0) { if (i >= 0 ? blend & lay : L->backEn) CtLayerMix(c, voidSub ? L->past : lrow[st] + tab[st * W + X] * 3, L->subOp, L->half); }
          else if (colIn && !voidSub && (fx->colMath & lay)) {
            const uint8_t fix[3] = { (uint8_t)(fx->colFix[0] << 3), (uint8_t)(fx->colFix[1] << 3), (uint8_t)(fx->colFix[2] << 3) };
            CtLayerMix(c, fix, fx->colMath & 0x80, fx->colHalf);
          }
        }
      }
      o[0] = dimc(c[0], bright); o[1] = dimc(c[1], bright); o[2] = dimc(c[2], bright);
      continue;
    }
    int cv[6];
    for (int i = 0; i < 6; i++) cv[i] = act[i] ? crow[i][tab[i * W + X]] : 0;
    const int xv = fx ? x1 - fx->viewX : 0, inView = xv >= 0 && xv < 256;
    // window 1 on BG3 (the fixed circles, C0/2514 and C0/2589)
    const int noBg3 = fx && fx->bg3M && y1 < 224 && fx->bg3M[(size_t)y1 * w + x1];
    const int off = iris ? fx->irisOff : noBg3 ? BL3 : 0, mT = mainT & ~off, sT = subT & ~off;
    // the colour window: the math, the sum with the sub screen included, inside its row alone (field_window.c)
    const int colIn = fx && fx->colOn && y1 < 224 && xv >= (fx->colL[y1] < 0 ? 0 : fx->colL[y1]) && xv <= (fx->colR[y1] > 255 ? 255 : fx->colR[y1]);
    const int colOut = fx && fx->colOn && !colIn;
    int subMixed = 0;                                  // (the sub pixel was the operand: the fixed colour is not)
    int mt = -1, st = -1, mtFull = -1;
    for (int i = 5; i >= 0; i--) if ((mainT & bitOf[i]) && cv[i]) { mtFull = i; break; }
    for (int i = 5; i >= 0; i--) if ((mT & bitOf[i]) && cv[i]) { mt = i; break; }
    if (sT) for (int i = 5; i >= 0; i--) if ((sT & bitOf[i]) && cv[i]) { st = i; break; }
    int mc = mt >= 0 ? bitOf[mt] : 0, sc = st >= 0 ? bitOf[st] : 0, glow = 0;
    if (mc == BL1 && sc == BL3 && below[2] && below[4] && !below[2][tab[2 * W + X]] && !below[4][tab[4 * W + X]]) {
      glow = 1;                                        // (the glow's lowest row: what the main screen holds under it, as the bake)
      for (mt = 5; mt >= 0; mt--) if ((mT & ~BL1 & bitOf[mt]) && cv[mt]) break;
      mc = mt >= 0 ? bitOf[mt] : 0;
    }
    uint8_t c[3];
    if (mt >= 0) memcpy(c, lrow[mt] + tab[mt * W + X] * 3, 3);
    if (sT && !colOut) {
      if ((mc & blend) && sc) {
        subMixed = 1;
        const uint8_t* s = lrow[st] + tab[st * W + X] * 3;
        for (int ch = 0; ch < 3; ch++) {
          int d = c[ch] >> 3, v = s[ch] >> 3, r = L->subOp ? d - v : d + v;
          if (L->half) r >>= 1;
          if (r < 0) r = 0; if (r > 31) r = 31;
          c[ch] = (uint8_t)((r << 3) | (r >> 2));
        }
      } else if (!mc && sc && L->backEn) {             // the backdrop in the math takes the sub pixel (scene.c)
        subMixed = 1;
        const uint8_t* s = lrow[st] + tab[st * W + X] * 3;
        for (int ch = 0; ch < 3; ch++) {
          int d = L->backdrop[ch] >> 3, v = s[ch] >> 3, r = L->subOp ? d - v : d + v;
          if (L->half) r >>= 1;
          if (r < 0) r = 0; if (r > 31) r = 31;
          c[ch] = (uint8_t)((r << 3) | (r >> 2));
        }
      }
    }
    if (!mc && !subMixed) memcpy(c, L->backdrop, 3);
    // the caption plane's back cells, where the map shows its backdrop (not inside the iris, nor where BG3's window is
    // off: the window's picture there is the map without its layers)
    int capX = 0;
    if (fx && fx->capOn && inView) {
      capX = wrapi(fdiv(capXk + X, k), fx->capW);
      size_t ci = (size_t)capY * fx->capW + capX;
      if (!iris && !noBg3 && mtFull < 0 && fx->capOpq[0][ci]) memcpy(c, fx->capRgb[0] + ci * 3, 3);
    }
    // a sprite, unless the priority-1 foreground (BG1 / BG2) is here and the pixel is not in front of it -- and, with
    // OBJ on the main screen, never over BG3's priority-1 pixel there, which is above every OBJ (BGMODE 09; the host's
    // foreground pass). With OBJ on the sub screen alone the recorded pixel is already the mix the frame drew.
    // Outside a colour window a sprite of the sub screen does not show at all, nor where BG3's window left the main screen
    // its backdrop alone and that takes no math (the host, C0/2589's disc).
    const int bare = noBg3 && !L->objMain && !mc && !(fx->colMath & 0x20);
    int sprPal = 0xFF, capFront = 0, part = 0, spr = 0;   // (part: a pixel of other art that lets some of the map show)
    if (spf1 && !bare && !(L->objMain && (mT & BL3) && cv[5]) && !(colOut && !L->objMain)) {
      const int fgN = fgT & ~off, fg = !glow && (((fgN & BL1) && cv[4]) || ((fgN & BL2) && cv[3]));
      if (spf1 == 2 || !fg) {
        spr = 1;
        if (spaRow && spaRow[X] < 255) part = spaRow[X];
        else { memcpy(c, spRow + X * 3, 3); sprPal = sppRow[X]; }
      }
    }
    if (mp && !spr) { memcpy(o, mp, 3); continue; }     // (the map past the room's edge hides it there, as in the frame)
    if (fx && fx->capOn && inView) {                   // ...its front cells over everything
      size_t ci = (size_t)capY * fx->capW + capX;
      const uint8_t under[3] = { c[0], c[1], c[2] }; const int obj = spr && !part && fx->colObjSub;   // (the sprite it covers: its sub pixel)
      if (!bare && fx->capOpq[1][ci]) { memcpy(c, fx->capRgb[1] + ci * 3, 3); capFront = 1; sprPal = 0xFF; subMixed = part = 0;
        if (colIn && (fx->colMath & BL3) && (obj || (sT && sc))) {   // (a letter is BG3 on the main screen: plus the sub pixel)
          const uint8_t* s = obj ? under : lrow[st] + tab[st * W + X] * 3; subMixed = 1;
          for (int ch = 0; ch < 3; ch++) {
            int d = c[ch] >> 3, v = s[ch] >> 3, r = L->subOp ? d - v : d + v;
            if (L->half) r >>= 1;
            if (r < 0) r = 0; if (r > 31) r = 31;
            c[ch] = (uint8_t)((r << 3) | (r >> 2));
          }
        }
      }
    }
    // the sprites' math, as fieldColWindowApply: palettes 4-7, window or not, with the sub screen's pixel where there is one;
    // the map's, inside the window: where no sub pixel was the operand, the fixed colour if the layer has its math bit
    if (sprPal != 0xFF) {
      if (fx && fx->objMath && sprPal >= 4 && !(fx->objPrevent == 3 || (fx->objPrevent == 1 && !colIn) || (fx->objPrevent == 2 && colIn))) {
        int su = -1;
        if (fx->objSub) for (int i = 5; i >= 0; i--) if ((subT & bitOf[i]) && cv[i]) { su = i; break; }
        const uint8_t* s = su >= 0 ? lrow[su] + tab[su * W + X] * 3 : NULL;
        for (int ch = 0; ch < 3; ch++) {
          int c5 = c[ch] >> 3, v = fx->objSelf ? c5 : s ? s[ch] >> 3 : fx->colFix[ch], r = (fx->colMath & 0x80) ? c5 - v : c5 + v;
          if (fx->objSelf || s ? fx->colMath & 0x40 : fx->colHalf) r >>= 1;
          if (r > 31) r = 31;
          if (r < 0) r = 0;
          c[ch] = (uint8_t)((r << 3) | (r >> 2));
        }
      }
    } else if (colIn && !subMixed) {
      const int lay = capFront ? BL3 : noBg3 ? mc : mtFull >= 0 ? bitOf[mtFull] : 0;
      if (lay ? (fx->colMath & lay) != 0 : (fx->colMath & 0x20) != 0)
        for (int ch = 0; ch < 3; ch++) {
          int c5 = c[ch] >> 3, r = (fx->colMath & 0x80) ? c5 - fx->colFix[ch] : c5 + fx->colFix[ch];
          if (fx->colHalf) r >>= 1;
          if (r > 31) r = 31;
          if (r < 0) r = 0;
          c[ch] = (uint8_t)((r << 3) | (r >> 2));
        }
    }
    if (mp && part) { for (int z = 0; z < 3; z++) o[z] = (uint8_t)((dimc(spRow[X * 3 + z], bright) * part + mp[z] * (255 - part) + 127) / 255); continue; }
    if (part) for (int z = 0; z < 3; z++) c[z] = (uint8_t)((spRow[X * 3 + z] * part + c[z] * (255 - part) + 127) / 255);
    o[0] = dimc(c[0], bright); o[1] = dimc(c[1], bright); o[2] = dimc(c[2], bright);
  }
  free(own1);
}
int CtFieldRasterNative(const CtMotFrame* cur, const CtMotFrame* prev, const uint8_t* fb, int w, int t, int k, uint8_t* out) {
  const CtSceneLayers* L = (const CtSceneLayers*)cur->native;
  if (!L || !cur->valid || !prev || !prev->valid || cur->scene != prev->scene || cur->w != w || prev->w != w || k < 1) return 0;
  const uint8_t* owners = cur->own, * world = cur->world;
  CtHdFrame* const hd = cur->hd;
  if (hd && hd->mixed) return 0;
  if (hd) { CtHdWithout(hd, cur, fb, k); fb = hd->plain; owners = hd->plainOwn; world = hd->plainWorld; }
  int dcx = cur->camX - prev->camX, dcy = cur->camY - prev->camY;
  if (abs(dcx) > 32 || abs(dcy) > 32) return 0;
  static FieldBetween between; FieldBetween* const b = &between;
  *b = (FieldBetween){ .cur = cur, .prev = prev, .L = L, .hd = hd, .fb = fb, .owners = owners, .world = world, .out = out,
                       .w = w, .t = t, .k = k, .W = w * k, .H = 224 * k, .tt = t / 256.0, .back = 1.0 - t / 256.0 };
  betweenPlace(b, dcx, dcy);
  betweenShifts(b);
  if (!betweenSprites(b)) return 0;
  for (int i = 0; i < 6; i++) b->act[i] = ((L->mainT | L->subT) & bitOf[i]) != 0;
  if (!betweenMargins(b) || !betweenColumns(b)) return 0;
  betweenWindows(b);
  if (!betweenArt(b)) return 0;
  int Y;
  #pragma omp parallel for schedule(dynamic, 16)
  for (Y = 0; Y < b->H; Y++) betweenRow(b, Y);
  return 1;
}
