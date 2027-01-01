// field_hd.c - which of the field's figures take other art on the enlarged picture, and where they show. See hdraster.h.
#include "field_hd.h"
#include "audio.h"
#include "field_host.h"
#include "field_window.h"
#include "sheet.h"
#include <stdlib.h>
#include <string.h>

extern uint8_t* g_bObjPalMask;                             // (picture_shared.c: plot() stamps the OBJ palette of its pixel there)

static int hdOnPicture(const CtHdFrame* h, const CtHdSprite* s) { return s->x > -16 && s->x < h->w && s->y > -16 && s->y < h->rows; }
static int hdOverlap(const CtHdSprite* a, const CtHdSprite* b) { return abs(a->x - b->x) < 16 && abs(a->y - b->y) < 16; }
static void hdPlace(CtHdSprite* s, int x, int y, int prio, int palOf, const uint8_t* pal) {
  s->x = (int16_t)x; s->y = (int16_t)y; s->prio = (uint8_t)prio; s->palOf = (uint8_t)palOf; s->pal = pal;
  s->hd = s->tag = 0; memset(s->vis, 0, sizeof s->vis);
}
// An OAM entry's pixels as they stand on the screen.
static void hdOamPixels(const CtFrameObjs* fo, const CtFrameObj* q, uint8_t px[256]) {
  memset(px, 0, 256);
  for (int r = 0; r < q->size; r++)
    for (int c = 0; c < q->size; c++) {
      const int rr = q->vflip ? q->size - 1 - r : r, cc = q->hflip ? q->size - 1 - c : c;
      const int tile = (q->tile & 0x100) | ((((q->tile >> 4) + (rr >> 3)) & 0x0F) << 4) | ((q->tile + (cc >> 3)) & 0x0F);
      px[r * 16 + c] = fo->tilePx[tile][(rr & 7) * 8 + (cc & 7)];
    }
}
// Does the entry show the sheet's unit its ids name?
static int hdIsUnit(const CtFrameObj* q, const uint8_t* sheet, uint32_t len, const uint8_t px[256]) {
  uint8_t want[256];
  return q->size == 16 && ctSheetUnitPixels(sheet, len, q->frame, q->unit, want) && !memcmp(want, px, 256);
}
// Figures drawn from their sheets (the sides', the extra lines'), unit by unit: h->s from h->n on, the last one drawn first.
// `row0`: the map row of the picture's first; `fo`: the frame's palettes; `kept`: by object, the colours kept for it past the
// view (a CGRAM row; NULL: its sheet's). Returns 0 where they do not fit.
static int hdUnits(CtHdFrame* h, const CtFrameSheetObjs* objs, CtAssets* a, const CtFrameObjs* fo, const uint8_t* const kept[64], int camX, int row0) {
  for (int k = objs->n - 1; k >= 0; k--) {
    const CtFrameSheetObj* q = &objs->e[k];
    uint32_t len = 0; const uint8_t* blob = q->spr < 0 ? NULL : CtAssetGet(a, CT_ASSET_SPRITE, (uint32_t)q->spr, &len);
    int box[4]; uint8_t at[CT_SHEET_UNITS][2];
    const int units = ctSheetFrameBox(blob, len, q->af, box, at);
    const uint8_t* const row = q->pal < 0 && q->obj >= 0 && q->obj < 64 ? kept[q->obj] : NULL;
    for (int c = 0; row && c < 16; c++) {
      const int v = row[c * 2] | (row[c * 2 + 1] << 8);
      for (int z = 0; z < 3; z++) { const int l = (v >> (z * 5)) & 31; h->row[k][c * 3 + z] = (uint8_t)((l << 3) | (l >> 2)); }
    }
    if (h->n + units > CT_HD_SPRITES) return 0;
    h->sideAt[k] = (int16_t)h->n; h->sideN[k] = (uint8_t)units;
    for (int u = 0; u < units; u++) {
      const int y = box[1] + at[u][1], half = ctSheetUnitHalf(blob, u, y);
      CtHdSprite* s = &h->s[h->n++];
      hdPlace(s, q->x - camX + box[0] + at[u][0], q->y - row0 + y + 1, half == 0 ? q->topPrio : half == 1 ? q->botPrio : 2,
              q->pal < 0 ? 0xFF : q->pal, q->pal >= 0 ? fo->pal[q->pal] : row ? h->row[k] : blob + 4);
      ctSheetUnitPixels(blob, len, q->af, u, s->px);
    }
  }
  return 1;
}

// What the frame's parts say of each object's figure: where it is drawn (HD_IN_*), and why it keeps the ROM's art.
enum { HD_IN_VIEW = 1, HD_IN_SIDES = 2, HD_IN_LINES = 4 };
typedef struct HdFigures { uint8_t in[64], why[64]; } HdFigures;
static void hdSay(HdFigures* f, int o, int in, int why) { f->in[o] |= (uint8_t)in; if (!f->why[o]) f->why[o] = (uint8_t)why; }
static void hdSheetFigures(CtHdFrame* h, HdFigures* f, const CtFrameSheetObjs* objs, CtAssets* a, int in, int why0) {
  for (int k = 0; k < objs->n; k++) {
    const CtFrameSheetObj* q = &objs->e[k]; CtHdSprite* const s = &h->s[h->sideAt[k]]; const int units = h->sideN[k];
    int seen = in == HD_IN_SIDES, why = why0;
    if (!units || !CtHdHasSheet(h, q->spr)) continue;
    for (int u = 0; u < units; u++) seen |= hdOnPicture(h, &s[u]);
    uint32_t len = 0; const uint8_t* blob = CtAssetGet(a, CT_ASSET_SPRITE, (uint32_t)q->spr, &len);
    for (int u = 0; u < units && !why; u++) if (!CtHdArt(h, &s[u], q->spr, q->af, u, blob, len)) why = CT_HDR_ART;
    if (seen) hdSay(f, q->obj, in, why);
  }
}
static void hdTakeFigures(CtHdFrame* h, const HdFigures* f, const CtFrameSheetObjs* objs, int in) {
  for (int k = 0; k < objs->n; k++) {
    const int o = objs->e[k].obj;
    if (!(f->in[o] & in) || f->why[o]) continue;
    h->on = 1;
    for (int u = 0; u < h->sideN[k]; u++) CtHdTake(h, &h->s[h->sideAt[k] + u], u);
  }
}

// The figures replaced this frame, from the frame's parts alone, before a sprite is drawn. A figure -- all the entries of
// one object, in the view, the sides and the extra lines -- is replaced whole or keeps the ROM's art: every entry has to show
// what its ids name, and the frame has to be one CtHdDraw can follow. `plain`: a field picture. `drawn`: the objects of the
// frame's draw list. `lines`: the extra lines above and below, with none where their `rows` is 0. `kept`: hdUnits'.
void fieldHdDecide(CtHdFrame* h, const CtFrameObjs* fo, const CtFrameSheetObjs* side, const CtHdLines lines[2], const uint8_t* const kept[64], CtAssets* a,
                   const CtFrameMap* map, const CtFrameWindows* fw, int viewX, int viewY, int drawn, int plain) {
  static HdFigures f;
  int shown = drawn + side->n;
  memset(&f, 0, sizeof f);
  h->mixed = h->plainK = 0; h->w = g_fw; h->math = NULL; h->frames++;
  h->mix = (CtHdMix){ g_objSubRgb, g_objSubBoth, g_objSubSub, g_objSubHalf };
  memset(h->of, 0, sizeof h->of);
  for (int e = 0; e < CT_HD_OAM; e++) {
    const CtFrameObj* q = &fo->e[e];
    hdPlace(&h->s[e], viewX + fieldOamX(q, viewX), viewY + (q->y >= 224 ? q->y - 256 : q->y) + 1, q->prio, q->pal, fo->pal[q->pal]);
    hdOamPixels(fo, q, h->s[e].px);
    shown += hdOnPicture(h, &h->s[e]);
  }
  h->n = CT_HD_OAM;
  int fit = hdUnits(h, side, a, fo, kept, map->camX, map->camY);
  CtHdFrame* ex[2] = { NULL, NULL };
  for (int b = 0; b < 2; b++) {
    if (h->extra[b]) h->extra[b]->on = h->extra[b]->live = 0;
    if (!lines[b].rows || !lines[b].objs->n) continue;
    if (!(ex[b] = CtHdExtra(h, b))) { fit = 0; continue; }
    ex[b]->w = h->w; ex[b]->rows = lines[b].rows; ex[b]->n = 0;
    fit &= hdUnits(ex[b], lines[b].objs, a, fo, kept, map->camX, lines[b].camY);
  }
  // (past CT_MOT_MAXSPR of them a sprite's pixels carry no owner; a window that takes BG3 off was never met with a figure;
  //  under a colour window a sprite of the sub screen shows inside it alone, which CtHdDraw does not know)
  const int frameOk = plain && fit && shown <= CT_MOT_MAXSPR && !fw->bg3On && !(fw->colOn && (!fw->colObjMain || g_objSubOn));
  // The colour math of a sprite's pixel (field_window.c fieldColWindowApply): the palettes 4-7.
  const int math = fw->colObjMath && (fw->colAddSub || fw->colHalf || fw->colObjOnSub || fw->colFix[0] || fw->colFix[1] || fw->colFix[2]);
  for (int i = 0; i < fo->nfig; i++) {
    const CtFrameFigure* const g = &fo->fig[i]; const int sheet = g->sheet;
    if (sheet >= 0 && !CtHdHasSheet(h, sheet)) continue;
    int seen = 0, why = !frameOk ? CT_HDR_FRAME : sheet < 0 ? CT_HDR_SHEET : CT_HDR_NONE;
    uint32_t len = 0;
    const uint8_t* blob = why ? NULL : CtAssetGet(a, CT_ASSET_SPRITE, (uint32_t)sheet, &len);
    if (!why && !blob) why = CT_HDR_SHEET;
    for (int e = g->first; e < g->first + g->count; e++) {
      const CtFrameObj* q = &fo->e[e]; CtHdSprite* s = &h->s[e];
      seen |= hdOnPicture(h, s);
      if (!why && !hdIsUnit(q, blob, len, s->px)) why = CT_HDR_PIXELS;
      if (!why && math)
        for (int o = 0; o < h->n && !why; o++)               // (itself too; a figure of the sides, whose light
                                                             //  the drawer does not know, whatever its palette)
          if (h->s[o].palOf >= 4 && hdOnPicture(h, &h->s[o]) && hdOverlap(s, &h->s[o])) why = CT_HDR_MATH;
      if (!why && !CtHdArt(h, s, sheet, q->frame, q->unit, blob, len)) why = CT_HDR_ART;
    }
    if (seen) hdSay(&f, g->obj, HD_IN_VIEW, why);
  }
  // (the sides and the extra lines: the colour pass goes over their sprites as it does the view's, and is not followed there)
  const int why0 = !frameOk ? CT_HDR_FRAME : fieldColPassOn(fw) ? CT_HDR_MATH : CT_HDR_NONE;
  if (fit) {
    hdSheetFigures(h, &f, side, a, HD_IN_SIDES, why0);
    for (int b = 0; b < 2; b++) if (ex[b]) hdSheetFigures(ex[b], &f, lines[b].objs, a, HD_IN_LINES, why0);
  }
  for (int o = 0; o < 64; o++) {
    if (!f.in[o]) continue;
    if (f.why[o]) { h->refused[f.why[o]]++; continue; }
    h->figures++; h->sides += (f.in[o] & HD_IN_SIDES) != 0; h->lines += (f.in[o] & HD_IN_LINES) != 0; h->on = 1;
  }
  for (int i = 0; i < fo->nfig; i++) {
    const CtFrameFigure* const g = &fo->fig[i];
    if ((f.in[g->obj] & HD_IN_VIEW) && !f.why[g->obj]) for (int e = g->first; e < g->first + g->count; e++) CtHdTake(h, &h->s[e], e);
  }
  hdTakeFigures(h, &f, side, HD_IN_SIDES);
  for (int b = 0; b < 2; b++) if (ex[b]) hdTakeFigures(ex[b], &f, lines[b].objs, HD_IN_LINES);
  h->framesOn += h->on; h->live = h->on;
}

// Whose pixels the sprite's are in the picture's record (motion.h): g_motOwn's.
void fieldHdOwner(CtHdFrame* h, CtHdSprite* s) {
  s->tag = (uint8_t)g_motOwn;
  if (s->hd && g_motOwn >= CT_MOT_SPR) h->of[g_motOwn - CT_MOT_SPR] = 1;
}

// Where the sprite's pixels show were each of them opaque: the compositor's own rules (spritePixels), asked with a full piece
// on a scratch picture. `lit` (stride CT_SPR_W): the pixels it may put down at all.
void fieldHdMask(CtHdFrame* h, CtHdSprite* s, const uint8_t* lit, int winClip, const CtStencilSrc* sten, const CtFrameWindows* fw) {
  int box[4] = { 0, 0, 15, 15 }, at[256];
  const int mixed = g_objSubMixed;
  uint8_t done[256];
  for (int i = 0; i < 256; i++) {
    const int r = i >> 4, c = i & 15, x = s->x + c, y = s->y + r;
    at[i] = lit[r * CT_SPR_W + c] && (unsigned)x < (unsigned)h->w && (unsigned)y < (unsigned)h->rows ? y * h->w + x : -1;
    if (at[i] < 0) continue;
    h->tryFront[at[i]] = 0x55; h->tryAll[at[i]] = 0; done[i] = g_objSubDone[at[i]];
  }
  CtMotFrame* const mot = g_mot; uint8_t* const palMask = g_bObjPalMask;
  g_mot = NULL; g_bObjPalMask = NULL;
  spritePixels(h->tryFb, lit, box, s->pal, NULL, s->prio, s->prio, s->x, s->y, h->tryFront, winClip, h->tryAll, sten, fw);
  g_mot = mot; g_bObjPalMask = palMask; g_objSubMixed = mixed;
  for (int i = 0; i < 256; i++) {
    s->low[i] = at[i] >= 0 && fieldSpriteLow(fw, sten, s->x + (i & 15), s->y + (i >> 4), s->prio);
    if (at[i] < 0) continue;
    s->vis[i] = h->tryAll[at[i]] ? (g_objSubOn && g_objSubDone[at[i]] ? CT_HDV_MIXED : CT_HDV_SHOWS)
                                 : h->tryFront[at[i]] == 0 ? CT_HDV_HOLE : CT_HDV_NONE;
    if (s->vis[i] == CT_HDV_MIXED && h->mix.both && s->hd && CtHdOpaque(s, i)) h->mixed = 1;
    g_objSubDone[at[i]] = done[i];
  }
}

// Figure k of the sides (of the extra lines), as they draw it: its places, and in the reference its art, by the vanilla pass
// (returns 1: drawn). `all`: the pixels it drew, or NULL.
int fieldHdSide(CtHdFrame* h, int k, uint8_t* fb, uint8_t* front, uint8_t* all, const CtStencilSrc* sten, const CtFrameWindows* fw) {
  static uint8_t lit[CT_SPR_W * 16], idx[CT_SPR_W * 16];
  int box[4] = { 0, 0, 15, 15 }, drawn = 0;
  if (!h || !h->on) return 0;
  memset(lit, 1, sizeof lit);
  for (int e = h->sideAt[k] + h->sideN[k] - 1; e >= h->sideAt[k]; e--) {
    CtHdSprite* s = &h->s[e];
    fieldHdOwner(h, s);
    if (!h->ref) { fieldHdMask(h, s, lit, 0, sten, fw); continue; }
    if (!s->hd) continue;
    for (int i = 0; i < 256; i++) idx[(i >> 4) * CT_SPR_W + (i & 15)] = s->px[i];
    spritePixels(fb, idx, box, s->pal, NULL, s->prio, s->prio, s->x, s->y, front, 0, all, sten, fw);
    drawn = 1;
  }
  return drawn;
}
