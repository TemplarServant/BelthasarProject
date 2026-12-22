// field_hd.c - which of the field's figures take other art on the enlarged picture, and where they show. See hdraster.h.
#include "field_hd.h"
#include "audio.h"
#include "field_host.h"
#include "field_window.h"
#include "sheet.h"
#include <stdlib.h>
#include <string.h>

extern uint8_t* g_bObjPalMask;                             // (field.c: plot() stamps the OBJ palette of its pixel there)

static int hdOnPicture(const CtFrameObj* q) { return q->x > -16 && q->x < 256 && (q->y < 224 || q->y > 256 - 16); }
static int hdOverlap(const CtFrameObj* a, const CtFrameObj* b) {
  return abs(a->x - b->x) < 16 && abs((int8_t)(a->y - b->y)) < 16;   // (the Y wraps at 256)
}
// Does the entry show the sheet's unit its ids name? Its pixels go to `px` as they stand on the screen.
static int hdIsUnit(const CtFrameObjs* fo, const CtFrameObj* q, const uint8_t* sheet, uint32_t len, uint8_t px[256]) {
  if (q->size != 16 || !ctSheetUnitPixels(sheet, len, q->frame, q->unit, px)) return 0;
  for (int p = 0; p < 256; p++) {
    const int rr = q->vflip ? 15 - (p >> 4) : p >> 4, cc = q->hflip ? 15 - (p & 15) : p & 15;
    const int tile = (q->tile & 0x100) | ((((q->tile >> 4) + (rr >> 3)) & 0x0F) << 4) | ((q->tile + (cc >> 3)) & 0x0F);
    if (fo->tilePx[tile][(rr & 7) * 8 + (cc & 7)] != px[p]) return 0;
  }
  return 1;
}

// The figures replaced this frame, from the frame's parts alone, before a sprite is drawn. A figure -- all the entries of
// one object -- is replaced whole or keeps the ROM's art: every entry has to show what its ids name, and the frame has to
// be one CtHdDraw can follow. `plain`: a field picture of 256x224 (no extra lines or sides).
void fieldHdDecide(CtHdFrame* h, const CtFrameObjs* fo, CtAssets* a, const CtFrameWindows* fw, int viewY, int plain) {
  uint8_t done[64] = { 0 };
  int shown = 0;
  memset(h->hd, 0, sizeof h->hd); memset(h->tag, 0, sizeof h->tag); memset(h->of, -1, sizeof h->of);
  h->mixed = h->plainK = 0;
  h->fo = fo; h->viewY = viewY; h->frames++;
  h->mix = (CtHdMix){ g_objSubRgb, g_objSubBoth, g_objSubSub, g_objSubHalf };
  for (int e = 0; e < 128; e++) shown += hdOnPicture(&fo->e[e]);
  // (past CT_MOT_MAXSPR entries a sprite's pixels carry no owner; a window that takes BG3 off was never met with a figure)
  const int frameOk = plain && shown <= CT_MOT_MAXSPR && !fw->bg3On;
  // The colour math of a sprite's pixel (field_window.c fieldColWindowApply): the palettes 4-7.
  const int math = fw->colObjMath && (fw->colAddSub || fw->colHalf || fw->colObjOnSub || fw->colFix[0] || fw->colFix[1] || fw->colFix[2]);
  for (int first = 0; first < 128; first++) {
    const int owner = fo->e[first].owner, sheet = fo->e[first].sheet;
    if (owner < 0 || owner >= 64 || done[owner]) continue;
    done[owner] = 1;
    if (sheet >= 0 && !CtHdHasSheet(h, sheet)) continue;
    int seen = 0, why = !frameOk ? CT_HDR_FRAME : sheet < 0 ? CT_HDR_SHEET : CT_HDR_NONE;
    uint32_t len = 0;
    const uint8_t* blob = why ? NULL : CtAssetGet(a, CT_ASSET_SPRITE, (uint32_t)sheet, &len);
    if (!why && !blob) why = CT_HDR_SHEET;
    for (int e = first; e < 128; e++) {
      const CtFrameObj* q = &fo->e[e];
      if (q->owner != owner) continue;
      seen |= hdOnPicture(q);
      if (!why && (q->sheet != sheet || !hdIsUnit(fo, q, blob, len, h->art[e]))) why = CT_HDR_PIXELS;
      if (!why && math)
        for (int o = 0; o < 128 && !why; o++)
          if (fo->e[o].pal >= 4 && hdOnPicture(&fo->e[o]) && hdOverlap(q, &fo->e[o])) why = CT_HDR_MATH;   // (itself too)
      if (!why && !CtHdArt(h, e, blob, len)) why = CT_HDR_ART;
    }
    if (!seen) continue;
    if (why) { h->refused[why]++; continue; }
    h->figures++; h->on = 1;
    for (int e = first; e < 128; e++)
      if (fo->e[e].owner == owner) h->hd[e] = 1;
  }
  h->framesOn += h->on; h->live = h->on;
  if (h->on && !h->ref) memset(h->vis, 0, sizeof h->vis);
}

// Where entry e's pixels show were each of them opaque: the compositor's own rules (spritePixels), asked with a full piece on
// a scratch picture. `lit` (stride CT_SPR_W): the pixels the PPU's line limits leave the entry.
void fieldHdMask(CtHdFrame* h, int e, const uint8_t* lit, int winClip, const CtStencilSrc* sten, const CtFrameWindows* fw) {
  const CtFrameObj* q = &h->fo->e[e];
  const int y0 = h->viewY + (q->y >= 224 ? q->y - 256 : q->y) + 1, mixed = g_objSubMixed;
  int box[4] = { 0, 0, q->size - 1, q->size - 1 }, at[256];
  uint8_t done[256];
  for (int i = 0; i < 256; i++) {
    const int r = i >> 4, c = i & 15, x = q->x + c, y = y0 + r;
    at[i] = r < q->size && c < q->size && lit[r * CT_SPR_W + c] && (unsigned)x < 256u && (unsigned)y < 224u ? y * 256 + x : -1;
    if (at[i] < 0) continue;
    h->tryFront[at[i]] = 0x55; h->tryAll[at[i]] = 0; done[i] = g_objSubDone[at[i]];
  }
  CtMotFrame* const mot = g_mot; uint8_t* const palMask = g_bObjPalMask;
  g_mot = NULL; g_bObjPalMask = NULL;
  spritePixels(h->tryFb, lit, box, h->fo->pal[0], NULL, q->prio, q->prio, q->x, y0, h->tryFront, winClip, h->tryAll, sten, fw);
  g_mot = mot; g_bObjPalMask = palMask; g_objSubMixed = mixed;
  for (int i = 0; i < 256; i++) {
    if (at[i] < 0) continue;
    h->vis[e][i] = h->tryAll[at[i]] ? (g_objSubOn && g_objSubDone[at[i]] ? CT_HDV_MIXED : CT_HDV_SHOWS)
                                    : h->tryFront[at[i]] == 0 ? CT_HDV_HOLE : CT_HDV_NONE;
    if (h->vis[e][i] == CT_HDV_MIXED && h->mix.both && h->hd[e] && CtHdOpaque(h, e, i)) h->mixed = 1;
    g_objSubDone[at[i]] = done[i];
  }
}
