// battle_hd.c - which of a fight's figures take other art on the enlarged picture, and where they show. See hdraster.h.
//
// A combatant's cells are the field's: its sheet, its frames, its units (frame.h CtFramePiece.sheet), so a pack drawn for the
// field serves here. The figure is replaced whole, or keeps the ROM's art: every cell has to show the unit its ids name (a corpse
// that dissolves does not), and the math it stands under has to be one step (CtBattleFxSpriteMix).
#include "battle_hd.h"
#include "battle_pieces.h"
#include "audio.h"
#include "field_canvas.h"
#include "ct_vm.h"
#include "field_host.h"
#include "field_window.h"
#include "sheet.h"
#include <string.h>

enum { PRIO_ABOVE = 4 };                   // over the arena's priority tiles, whatever its OBJ priority; under BG3's front ones
static CtFrameMix s_math[CT_HD_SPRITES][256];
static uint8_t s_front[CAMW * CAMH];       // BG3 stands there in front of every sprite

// The OBJ priority piece i shows with: its own, or the one the STAMP after it gives its pixels.
static int pieceShowsAt(const CtFramePieces* fp, int i, int under) {
  if (i >= under) return PRIO_ABOVE;
  for (int k = i; fp->e[i].prio < 0 && k < under && fp->e[k].kind != CT_PIECE_SNAP; k++)
    if (fp->e[k].kind == CT_PIECE_STAMP) return fp->e[k].prio;
  return fp->e[i].prio < 0 ? 2 : fp->e[i].prio;
}
// The sprite's colour math on its pixel i at (x, y) of the view, into `m`: 0 none, 1, or 2: two steps, which one cannot say.
static int pieceMix(const BattleHdArena* ar, const CtHdSprite* s, int prio, int x, int y, CtFrameMix* m) {
  const int p = y * CAMW + x, shows = s->prio >= ar->level[p] && !s_front[p];
  if (prio >= 0 && g_objSubOn && prio < g_objSubMask[p] && prio >= g_objSubTop[p]) {   // the sub screen's (field.c plot)
    CtFrameMix again;
    if (!shows && !g_objSubBoth) return 0;
    const uint8_t* c = g_objSubRgb + p * 3;
    *m = (CtFrameMix){ (int8_t)(g_objSubSub ? -1 : 1), { (int8_t)(c[0] >> 3), (int8_t)(c[1] >> 3), (int8_t)(c[2] >> 3) }, (uint8_t)(g_objSubHalf != 0) };
    return 1 + (ar->fx && !s_front[p] && CtBattleFxSpriteMix(x, y, prio, 0, ar->cov, ar->host, &again));
  }
  return ar->fx && shows && s->palOf != 0xFF ? CtBattleFxSpriteMix(x, y, prio < 0 ? 3 : prio, s->palOf, ar->cov, ar->host, m) : 0;
}
// Where the sprite's pixels show were each of them opaque, and their math. 0: one of them has two steps.
static int pieceMask(const BattleHdArena* ar, CtHdSprite* s, CtFrameMix math[256], int prio, int size) {
  int one = 1;
  for (int i = 0; i < 256; i++) {
    const int c = i & 15, r = i >> 4, x = s->x + c, y = s->y + r;
    s->vis[i] = CT_HDV_NONE;
    if (r >= size || c >= size || (unsigned)x >= CAMW || (unsigned)y >= CAMH) continue;
    if (g_bCellKeep && !((g_bCellKeep[r] >> (c >> 3)) & 1)) continue;   // a sliver the line's limit dropped
    const int k = pieceMix(ar, s, prio, x, y, &math[i]);
    s->vis[i] = k ? CT_HDV_MIXED : CT_HDV_SHOWS;
    one &= k < 2;
  }
  return one;
}

// The arena with no sprite, as the picture shows it, with what stands in front and what each pixel moves with.
static void hdArena(CtHdFrame* h, const BattleHdArena* ar, const uint8_t* bare, int lowest) {
  const size_t row = (size_t)h->w * 3;
  if (ar->wide) memcpy(h->under, ar->wide, row * CAMH);
  memset(h->cover, 0, (size_t)h->w * CAMH); memset(h->own, CT_MOT_BG1, (size_t)h->w * CAMH); memset(h->world, 0, (size_t)h->w * CAMH);
  for (int y = 0; y < CAMH; y++) {
    const int from = y - ar->raise, at = y * h->w + ar->x;
    if (ar->wide && ar->holds && ar->band[y]) continue;
    memcpy(h->under + (size_t)at * 3, from < 0 ? ar->top + y * CAMW * 3 : bare + from * CAMW * 3, CAMW * 3);
    for (int x = 0; from >= 0 && x < CAMW; x++) {
      const int p = from * CAMW + x, level = s_front[p] ? CT_HDC_TOP : ar->level[p];
      h->cover[at + x] = (uint8_t)level;
      if (level == CT_HDC_TOP) h->own[at + x] = CT_MOT_CAPF; else if (level > lowest) h->own[at + x] = CT_MOT_BG1F;
    }
  }
}

void battleHdFrame(CtHdFrame* h, CtFramePieces* fp, int under, const CtFrameObjs* fo, CtAssets* a, const BattleHdArena* ar) {
  static CtFramePiece res[CT_HD_SPRITES];
  static uint8_t bare[CAMW * CAMH * 3];
  static int16_t at[CT_HD_SPRITES];        // sprite j's piece
  static uint8_t one[CT_HD_SPRITES];
  int n = 0, any = 0, lowest = 3;
  h->mixed = h->plainK = 0; h->w = ar->wide ? ar->w : CAMW; h->frames++; h->on = h->live = 0;
  h->mix = (CtHdMix){ NULL, 1, 0, 0 }; h->math = s_math;
  memset(h->of, 0, sizeof h->of);
  for (int b = 0; b < 2; b++) if (h->extra[b]) h->extra[b]->on = h->extra[b]->live = 0;
  for (int i = fp->n - 1; i >= 0; i--) {                   // (the front one first: the last drawn)
    if (fp->e[i].kind != CT_PIECE_OBJ) continue;
    if (n == CT_HD_SPRITES) return;
    any |= fp->e[i].sheet >= 0 && CtHdHasSheet(h, fp->e[i].sheet);
    at[n++] = (int16_t)i;
  }
  h->n = n;
  if (!any) return;
  memcpy(bare, ar->rgb, sizeof bare); memset(s_front, 0, sizeof s_front);
  if (ar->fx) CtBattleFxNoSprites(bare, ar->cov, s_front);
  g_bCellSeq = 0;                                          // (the drawing's own walk, CtFramePiecesDraw: the slivers it drops)
  for (int j = n - 1; j >= 0; j--) {
    CtHdSprite* s = &h->s[j]; CtFramePiece* q = &res[j]; const CtFramePiece* p = &fp->e[at[j]];
    CtFramePieceResolve(q, p, fo);
    s->x = q->x; s->y = q->y; s->hd = 0; s->tag = (uint8_t)q->owner; s->palOf = q->pal < 0 ? 0xFF : (uint8_t)q->pal;
    s->pal = p->src == CT_PIECE_SRC_OBJS && fo ? fo->pal[q->pal] : p->rgb[0];
    s->prio = (uint8_t)pieceShowsAt(fp, at[j], under); if (s->prio < lowest) lowest = s->prio;
    for (int i = 0; i < 256; i++) s->px[i] = (i >> 4) < q->size && (i & 15) < q->size ? q->px[i >> 4][i & 15] : 0;
    battleObjCellBegin(p->x, p->y, p->size);
    one[j] = (uint8_t)pieceMask(ar, s, s_math[j], q->prio, q->size);
    battleObjCellEnd();
  }
  g_bCellSeq = 0;
  for (int j0 = n - 1, j1; j0 >= 0; j0 = j1) {             // a figure: the units of one frame, laid one after the other
    const CtFramePiece* f = &res[j0];
    for (j1 = j0 - 1; j1 >= 0 && res[j1].sheet == f->sheet && res[j1].frame == f->frame && res[j1].unit < res[j1 + 1].unit; j1--) {}
    if (f->sheet < 0 || !CtHdHasSheet(h, f->sheet)) continue;
    uint32_t len = 0; const uint8_t* blob = CtAssetGet(a, CT_ASSET_SPRITE, (uint32_t)f->sheet, &len);
    int seen = 0, why = blob ? CT_HDR_NONE : CT_HDR_SHEET;
    for (int j = j0; j > j1; j--) {
      const CtFramePiece* q = &res[j]; CtHdSprite* s = &h->s[j]; uint8_t want[256];
      seen |= s->x > -16 && s->x < CAMW && s->y > -16 && s->y < CAMH;
      if (why) continue;
      if (q->size != 16 || q->hflip || q->vflip || !ctSheetUnitPixels(blob, len, q->frame, q->unit, want) || memcmp(want, s->px, 256)) why = CT_HDR_PIXELS;
      else if (!one[j]) why = CT_HDR_MATH;
      else if (!CtHdArt(h, s, q->sheet, q->frame, q->unit, blob, len)) why = CT_HDR_ART;
    }
    if (!seen) continue;
    if (why) { h->refused[why]++; continue; }
    h->figures++; h->on = 1;
    for (int j = j0; j > j1; j--) {
      CtHdTake(h, &h->s[j], j);
      if (h->s[j].tag >= CT_MOT_SPR) h->of[h->s[j].tag - CT_MOT_SPR] = 1;
      if (!h->ref) continue;
      CtFramePiece* p = &fp->e[at[j]]; *p = res[j];
      for (int i = 0; i < 256; i++) p->px[i >> 4][i & 15] = h->s[j].px[i];
    }
  }
  h->framesOn += h->on;
  if (!h->on || h->ref) return;
  h->live = 1;
  hdArena(h, ar, bare, lowest);
  for (int j = 0; j < n; j++) { h->s[j].x = (int16_t)(h->s[j].x + ar->x); h->s[j].y = (int16_t)(h->s[j].y + ar->raise); }
}

void battleHdSettle(const CtHdFrame* h, const uint8_t* fb, uint8_t* pic, int x0) {
  if (!h || !h->live) return;
  for (int j = 0; j < h->n; j++)
    for (int i = 0; h->s[j].hd && i < 256; i++) {
      const int x = h->s[j].x - x0 + (i & 15), y = h->s[j].y + (i >> 4);
      if (h->s[j].vis[i] && (unsigned)x < CAMW && (unsigned)y < CAMH) memcpy(pic + (y * CAMW + x) * 3, fb + (y * CAMW + x) * 3, 3);
    }
}
