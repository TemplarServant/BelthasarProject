// field_hd.c - which of the field's figures take other art on the enlarged picture, and where they show. See hdraster.h.
#include "field_hd.h"
#include "audio.h"
#include "field_host.h"
#include "field_window.h"
#include "sheet.h"
#include <stdlib.h>
#include <string.h>

extern uint8_t* g_bObjPalMask;                             // (field.c: plot() stamps the OBJ palette of its pixel there)

static int hdOnPicture(const CtHdFrame* h, const CtHdSprite* s) { return s->x > -16 && s->x < h->w && s->y > -16 && s->y < 224; }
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
// The figures the widescreen's sides draw, unit by unit: h->s from CT_HD_OAM on, the last one drawn first. Returns 0 where they
// do not fit.
static int hdSides(CtHdFrame* h, const CtFrameSheetObjs* side, CtAssets* a, int camX, int camY) {
  h->n = CT_HD_OAM;
  for (int k = side->n - 1; k >= 0; k--) {
    const CtFrameSheetObj* q = &side->e[k];
    uint32_t len = 0; const uint8_t* blob = q->spr < 0 ? NULL : CtAssetGet(a, CT_ASSET_SPRITE, (uint32_t)q->spr, &len);
    int box[4]; uint8_t at[CT_SHEET_UNITS][2];
    const int units = ctSheetFrameBox(blob, len, q->af, box, at);
    if (h->n + units > CT_HD_SPRITES) return 0;
    h->sideAt[k] = (int16_t)h->n; h->sideN[k] = (uint8_t)units;
    for (int u = 0; u < units; u++) {
      const int y = box[1] + at[u][1], half = ctSheetUnitHalf(blob, u, y);
      CtHdSprite* s = &h->s[h->n++];
      hdPlace(s, q->x - camX + box[0] + at[u][0], q->y - camY + y + 1, half == 0 ? q->topPrio : half == 1 ? q->botPrio : 2, 0xFF, blob + 4);
      ctSheetUnitPixels(blob, len, q->af, u, s->px);
    }
  }
  return 1;
}

// The figures replaced this frame, from the frame's parts alone, before a sprite is drawn. A figure -- all the entries of
// one object -- is replaced whole or keeps the ROM's art: every entry has to show what its ids name, and the frame has to
// be one CtHdDraw can follow. `plain`: a field picture without extra lines. `drawn`: the objects of the frame's draw list.
void fieldHdDecide(CtHdFrame* h, const CtFrameObjs* fo, const CtFrameSheetObjs* side, CtAssets* a, const CtFrameMap* map,
                   const CtFrameWindows* fw, int viewX, int viewY, int drawn, int plain) {
  uint8_t done[64] = { 0 };
  int shown = drawn + side->n;
  h->mixed = h->plainK = 0; h->w = g_fw; h->frames++;
  h->mix = (CtHdMix){ g_objSubRgb, g_objSubBoth, g_objSubSub, g_objSubHalf };
  memset(h->of, 0, sizeof h->of);
  for (int e = 0; e < CT_HD_OAM; e++) {
    const CtFrameObj* q = &fo->e[e];
    hdPlace(&h->s[e], viewX + fieldOamX(q, viewX), viewY + (q->y >= 224 ? q->y - 256 : q->y) + 1, q->prio, q->pal, fo->pal[q->pal]);
    hdOamPixels(fo, q, h->s[e].px);
    shown += hdOnPicture(h, &h->s[e]);
  }
  const int fit = hdSides(h, side, a, map->camX, map->camY);
  // (past CT_MOT_MAXSPR of them a sprite's pixels carry no owner; a window that takes BG3 off was never met with a figure)
  const int frameOk = plain && fit && shown <= CT_MOT_MAXSPR && !fw->bg3On;
  // The colour math of a sprite's pixel (field_window.c fieldColWindowApply): the palettes 4-7.
  const int math = fw->colObjMath && (fw->colAddSub || fw->colHalf || fw->colObjOnSub || fw->colFix[0] || fw->colFix[1] || fw->colFix[2]);
  for (int e0 = 0; e0 < CT_HD_OAM; e0++) {
    const int owner = fo->e[e0].owner, sheet = fo->e[e0].sheet;
    if (owner < 0 || owner >= 64 || done[owner]) continue;
    done[owner] = 1;
    if (sheet >= 0 && !CtHdHasSheet(h, sheet)) continue;
    int seen = 0, why = !frameOk ? CT_HDR_FRAME : sheet < 0 ? CT_HDR_SHEET : CT_HDR_NONE;
    uint32_t len = 0;
    const uint8_t* blob = why ? NULL : CtAssetGet(a, CT_ASSET_SPRITE, (uint32_t)sheet, &len);
    if (!why && !blob) why = CT_HDR_SHEET;
    for (int e = e0; e < CT_HD_OAM; e++) {
      const CtFrameObj* q = &fo->e[e]; CtHdSprite* s = &h->s[e];
      if (q->owner != owner) continue;
      seen |= hdOnPicture(h, s);
      if (!why && (q->sheet != sheet || !hdIsUnit(q, blob, len, s->px))) why = CT_HDR_PIXELS;
      if (!why && math)
        for (int o = 0; o < CT_HD_OAM && !why; o++)
          if (fo->e[o].pal >= 4 && hdOnPicture(h, &h->s[o]) && hdOverlap(s, &h->s[o])) why = CT_HDR_MATH;   // (itself too)
      if (!why && !CtHdArt(h, s, sheet, q->frame, q->unit, blob, len)) why = CT_HDR_ART;
    }
    if (!seen) continue;
    if (why) { h->refused[why]++; continue; }
    h->figures++; h->on = 1;
    for (int e = e0; e < CT_HD_OAM; e++)
      if (fo->e[e].owner == owner) CtHdTake(h, &h->s[e], e);
  }
  // (the sides': a pixel of theirs has no OBJ palette, and a colour window takes it for the map's)
  for (int k = 0; fit && k < side->n; k++) {
    const CtFrameSheetObj* q = &side->e[k]; CtHdSprite* const s = &h->s[h->sideAt[k]]; const int units = h->sideN[k];
    if (!units || !CtHdHasSheet(h, q->spr)) continue;
    int why = !frameOk ? CT_HDR_FRAME : fieldColPassOn(fw) ? CT_HDR_MATH : CT_HDR_NONE;
    uint32_t len = 0; const uint8_t* blob = CtAssetGet(a, CT_ASSET_SPRITE, (uint32_t)q->spr, &len);
    for (int u = 0; u < units && !why; u++) if (!CtHdArt(h, &s[u], q->spr, q->af, u, blob, len)) why = CT_HDR_ART;
    if (why) { h->refused[why]++; continue; }
    h->figures++; h->sides++; h->on = 1;
    for (int u = 0; u < units; u++) CtHdTake(h, &s[u], u);
  }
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
    at[i] = lit[r * CT_SPR_W + c] && (unsigned)x < (unsigned)h->w && (unsigned)y < 224u ? y * h->w + x : -1;
    if (at[i] < 0) continue;
    h->tryFront[at[i]] = 0x55; h->tryAll[at[i]] = 0; done[i] = g_objSubDone[at[i]];
  }
  CtMotFrame* const mot = g_mot; uint8_t* const palMask = g_bObjPalMask;
  g_mot = NULL; g_bObjPalMask = NULL;
  spritePixels(h->tryFb, lit, box, s->pal, NULL, s->prio, s->prio, s->x, s->y, h->tryFront, winClip, h->tryAll, sten, fw);
  g_mot = mot; g_bObjPalMask = palMask; g_objSubMixed = mixed;
  for (int i = 0; i < 256; i++) {
    if (at[i] < 0) continue;
    s->vis[i] = h->tryAll[at[i]] ? (g_objSubOn && g_objSubDone[at[i]] ? CT_HDV_MIXED : CT_HDV_SHOWS)
                                 : h->tryFront[at[i]] == 0 ? CT_HDV_HOLE : CT_HDV_NONE;
    if (s->vis[i] == CT_HDV_MIXED && h->mix.both && s->hd && CtHdOpaque(s, i)) h->mixed = 1;
    g_objSubDone[at[i]] = done[i];
  }
}

// The sides' figure k, as they draw it: its places, and in the reference its art, by the vanilla pass (returns 1: drawn).
int fieldHdSide(CtHdFrame* h, int k, uint8_t* fb, uint8_t* front, const CtStencilSrc* sten, const CtFrameWindows* fw) {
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
    spritePixels(fb, idx, box, s->pal, NULL, s->prio, s->prio, s->x, s->y, front, 0, NULL, sten, fw);
    drawn = 1;
  }
  return drawn;
}
