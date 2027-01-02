// battle_hd.c - which of a fight's figures take other art on the enlarged picture, and where they show. See hdraster.h.
//
// A combatant's cells are the field's: its sheet, its frames, its units (frame.h CtFramePiece.sheet), so a pack drawn for the
// field serves here. The figure is replaced whole, or keeps the ROM's art: every cell has to show the unit its ids name (a corpse
// that dissolves does not), and the math it stands under has to be one step (CtBattleFxSpriteMix).
//
// Under an effect whose background the pack has (arttech.h) a pixel has several points, and each sprite on it its math at each of them
// (hdraster.h CtHdPoints).
//
// An effect's sprites have no figure: what a pack replaces there is the sheets their tiles come from (arttech.h), tile by tile.
#include "battle_hd.h"
#include "battle_pieces.h"
#include "arttech.h"
#include "fight_figures.h"
#include "fight_list.h"
#include "audio.h"
#include "field_canvas.h"
#include "ct_vm.h"
#include "field_window.h"
#include "sheet.h"
#include <stdlib.h>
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
// The effect's points in the pack's art on each pixel the sprites touch (used 0: the game's art there), and then each sprite's.
static CtBattleFxPoint* s_pt; static CtHdPoints (*s_points)[256];
static int pointsMake(const BattleHdArena* ar, const CtFramePiece* res, int n) {
  static uint8_t touched[CAMW * CAMH]; int y;
  if (!ar->art) return 0;
  if (!s_pt) s_pt = (CtBattleFxPoint*)malloc(CAMW * CAMH * sizeof *s_pt);
  if (!s_points) s_points = (CtHdPoints (*)[256])malloc(CT_HD_SPRITES * sizeof *s_points);
  if (!s_pt || !s_points) return 0;
  memset(touched, 0, sizeof touched);
  for (int j = 0; j < n; j++) {
    const CtFramePiece* const q = &res[j];
    for (int r = 0; r < q->size; r++) for (int c = 0; c < q->size; c++)
      if ((unsigned)(q->x + c) < CAMW && (unsigned)(q->y + r) < CAMH) touched[(q->y + r) * CAMW + q->x + c] = 1;
  }
  #pragma omp parallel for schedule(dynamic, 8)
  for (y = 0; y < CAMH; y++) {
    CtBattleFxLine c; const int on = memchr(touched + y * CAMW, 1, CAMW) && CtBattleFxViewLine(&c, ar->lines, ar->host, y);
    c.art = ar->art;
    for (int x = 0; x < CAMW; x++) {
      const int p = y * CAMW + x;
      if (!on || !touched[p] || !CtBattleFxPointOf(&c, x, ar->cov[p], &s_pt[p])) s_pt[p].used = 0;
    }
  }
  return 1;
}
// The effect's math on a sprite's pixel at (x, y) of the view: at a point of number v of `pt`, or (NULL) in the game's art. -1: it stands in front.
static int fxMix(const BattleHdArena* ar, const CtBattleFxPoint* pt, int v, int x, int y, int prio, int pal, CtFrameMix* m) {
  if (pt) return CtBattleFxPointMix(pt, v, x, y, prio, pal, ar->cov, ar->host, m);
  return s_front[y * CAMW + x] ? -1 : CtBattleFxSpriteMix(x, y, prio, pal, ar->cov, ar->host, m);
}
// The sprite's colour math there into `m`: 0 none, 1, or 2: two steps, which one cannot say; -1: the effect stands in front of it.
static int pieceMix(const BattleHdArena* ar, const CtHdSprite* s, int prio, int x, int y, const CtBattleFxPoint* pt, int v, CtFrameMix* m) {
  const int p = y * CAMW + x, over = s->prio >= ar->level[p];
  if (prio >= 0 && g_objSubOn && prio < g_objSubMask[p] && prio >= g_objSubTop[p]) {   // the sub screen's (picture_shared.c plot)
    CtFrameMix again; const int fx = ar->fx ? fxMix(ar, pt, v, x, y, prio, 0, &again) : 0;
    if (!g_objSubBoth && (!over || fx < 0)) return fx < 0 ? -1 : 0;
    const uint8_t* c = g_objSubRgb + p * 3;
    *m = (CtFrameMix){ (int8_t)(g_objSubSub ? -1 : 1), { (int8_t)(c[0] >> 3), (int8_t)(c[1] >> 3), (int8_t)(c[2] >> 3) }, (uint8_t)(g_objSubHalf != 0) };
    return fx < 0 ? -1 : 1 + (fx > 0);
  }
  if (!ar->fx) return 0;
  const int fx = fxMix(ar, pt, v, x, y, prio < 0 ? 3 : prio, s->palOf, m);
  return fx < 0 ? -1 : over && s->palOf != 0xFF ? fx : 0;
}
// Where the sprite's pixels show were each of them opaque, and their math. 0: one of them has two steps.
static int pieceMask(const BattleHdArena* ar, CtHdSprite* s, CtFrameMix math[256], CtHdPoints* points, int prio, int size) {
  int one = 1;
  for (int i = 0; i < 256; i++) {
    const int c = i & 15, r = i >> 4, x = s->x + c, y = s->y + r;
    s->vis[i] = CT_HDV_NONE;
    if (r >= size || c >= size || (unsigned)x >= CAMW || (unsigned)y >= CAMH) continue;
    if (g_bCellKeep && !((g_bCellKeep[r] >> (c >> 3)) & 1)) continue;   // a sliver the line's limit dropped
    const CtBattleFxPoint* const pt = points ? &s_pt[y * CAMW + x] : NULL;
    if (!pt || !pt->used) {
      const int k = pieceMix(ar, s, prio, x, y, NULL, 0, &math[i]);
      s->vis[i] = k > 0 ? CT_HDV_MIXED : CT_HDV_SHOWS;     // (in front of it: CtHdFrame.cover)
      one &= k < 2;
      continue;
    }
    CtHdPoints* const q = &points[i];
    s->vis[i] = CT_HDV_POINTS; q->num = pt->num;
    for (int v = 0; v < 4; v++) {
      const int k = pt->used >> v & 1 ? pieceMix(ar, s, prio, x, y, pt, v, &q->mix[v]) : -1;
      q->vis[v] = k < 0 ? CT_HDV_NONE : k ? CT_HDV_MIXED : CT_HDV_SHOWS;
      one &= k < 2;
    }
  }
  return one;
}

// The arena with no sprite, as the picture shows it, with what stands in front and what each pixel moves with.
static void hdArena(CtHdFrame* h, const BattleHdArena* ar, const uint8_t* bare, int lowest, int points) {
  const size_t row = (size_t)h->w * 3;
  if (ar->wide) memcpy(h->under, ar->wide, row * CAMH);
  memset(h->cover, 0, (size_t)h->w * CAMH); memset(h->own, CT_MOT_BG1, (size_t)h->w * CAMH); memset(h->world, 0, (size_t)h->w * CAMH);
  for (int y = 0; y < CAMH; y++) {
    const int from = y - ar->raise, at = y * h->w + ar->x;
    if (ar->wide && ar->holds && ar->band[y]) continue;
    memcpy(h->under + (size_t)at * 3, from < 0 ? ar->top + y * CAMW * 3 : bare + from * CAMW * 3, CAMW * 3);
    for (int x = 0; from >= 0 && x < CAMW; x++) {
      const int p = from * CAMW + x, level = s_front[p] ? CT_HDC_TOP : ar->level[p];
      h->cover[at + x] = (uint8_t)(points && s_pt[p].used ? ar->level[p] : level);   // (each point says whether the effect is in front)
      if (level == CT_HDC_TOP) h->own[at + x] = CT_MOT_CAPF; else if (level > lowest) h->own[at + x] = CT_MOT_BG1F;
    }
  }
}

// ---- The effects' sprites ----
// The sheet of the 8x8 quarter (cx, cy), as it stands on the screen, of an entry, and its tile's place there (CtBattleObjSheetOf).
static int quarterSheet(const CtFrameObj* e, int cx, int cy, int* place) {
  const int last = e->size / 8 - 1, col = e->hflip ? last - cx : cx, row = e->vflip ? last - cy : cy, t = e->tile;
  return CtBattleObjSheetOf((t & 0x100) | (((t >> 4) + row) & 15) << 4 | ((t + col) & 15), place);   // (battle_pieces.c pieceIdx)
}
// Has the pack art for some of the piece's tiles? A figure's piece is the figure's, whatever its tiles.
static int effectHas(CtHdFrame* h, const CtFramePiece* p, const CtFrameObjs* fo) {
  int has = 0, place;
  if (p->sheet >= 0 || p->src != CT_PIECE_SRC_OBJS) return 0;
  const CtFrameObj* e = &fo->e[p->obj];
  for (int q = 0; q < (e->size == 16 ? 4 : 1); q++) {
    const int sheet = quarterSheet(e, q & 1, q >> 1, &place);
    if (sheet == CT_OBJ_NO_EFFECT) continue;
    h->tiles[sheet < 0]++;
    has |= sheet >= 0 && CtTechArt(0, sheet) != NULL;
  }
  return has;
}
// The sprite's art: the pack's tiles as the entry turns them, and the game's pixels, enlarged, where it has none. A piece has
// its place in the scratch by its entry.
static int effectArt(CtHdSprite* s, const CtFramePiece* p, const CtFrameObjs* fo) {
  enum { MOST = 16 * 4 };                                  // (a piece at 4x)
  static uint8_t* scratch, all[256];                       // (`all`: a piece draws every pixel of its art)
  const CtFrameObj* e = &fo->e[p->obj]; const int n = CtArtPackScale(), S = 8 * n, W = 2 * S;
  if (!scratch && !(scratch = (uint8_t*)malloc(128 * MOST * MOST))) return 0;
  uint8_t* const to = scratch + p->obj * MOST * MOST;
  memset(all, 1, sizeof all); memset(to, 0, (size_t)W * W);
  for (int q = 0; q < (e->size == 16 ? 4 : 1); q++) {
    int place = 0; const int cx = q & 1, cy = q >> 1, sheet = quarterSheet(e, cx, cy, &place);
    const uint8_t* const art = sheet < 0 ? NULL : CtTechArt(0, sheet);
    for (int y = 0; y < S; y++)
      for (int x = 0; x < S; x++) {
        const int ax = place % 16 * S + (e->hflip ? S - 1 - x : x), ay = place / 16 * S + (e->vflip ? S - 1 - y : y);
        to[(cy * S + y) * W + cx * S + x] = art ? art[ay * 16 * S + ax] : s->px[(cy * 8 + y / n) * 16 + cx * 8 + x / n];
      }
  }
  s->piece = (CtHdPiece){ to, W, n, all, NULL, NULL, { 0 } };
  return 1;
}
// The sprite j takes its art; in a reference run its piece of the list does.
static void hdTake(CtHdFrame* h, int j, CtFramePiece* p, const CtFramePiece* res) {
  CtHdSprite* const s = &h->s[j];
  h->on = 1;
  CtHdTake(h, s, j);
  if (s->tag >= CT_MOT_SPR) h->of[s->tag - CT_MOT_SPR] = 1;
  if (!h->ref) return;
  *p = *res;
  for (int i = 0; i < 256; i++) p->px[i >> 4][i & 15] = s->px[i];
}
// The effects' sprites the pack has art for (`has`), in runs: an effect object's pieces, laid one after the other. One with a
// pixel under two steps of math leaves its whole run to the game's art, as a figure's does. `one`: those with none.
static void effectsTake(CtHdFrame* h, CtFramePieces* fp, const CtFrameObjs* fo, const CtFramePiece* res, const int16_t* at, const uint8_t* has, const uint8_t* one) {
  const CtFightKey* const key = CtBattlePieceKeys();
  for (int j0 = h->n - 1, j1; j0 >= 0; j0 = j1) {
    const CtFightKey k = key[at[j0]]; int ok = 1;
    for (j1 = j0; j1 >= 0 && res[j1].sheet < 0 && key[at[j1]].cmb == k.cmb && key[at[j1]].slot == k.slot; j1--)
      ok &= !has[j1] || (one[j1] && h->s[j1].tag >= CT_MOT_SPR);
    if (j1 == j0) { j1--; continue; }
    for (int j = j0; j > j1; j--) {
      if (!has[j]) continue;
      if (!ok || !effectArt(&h->s[j], &fp->e[at[j]], fo)) { h->effectsPlain++; continue; }
      h->effects++;
      hdTake(h, j, &fp->e[at[j]], &res[j]);
    }
  }
}

void battleHdFrame(CtHdFrame* h, CtFramePieces* fp, int under, const CtFrameObjs* fo, CtAssets* a, const BattleHdArena* ar) {
  static CtFramePiece res[CT_HD_SPRITES];
  static uint8_t bare[CAMW * CAMH * 3];
  static int16_t at[CT_HD_SPRITES];        // sprite j's piece
  static uint8_t one[CT_HD_SPRITES], fx[CT_HD_SPRITES];   // (fx: an effect's sprite, with art in the pack)
  const int effects = h->source == CT_HD_PACK && fo && CtTechArtHas(0);
  int n = 0, any = 0, lowest = 3;
  h->mixed = h->plainK = 0; h->w = ar->wide ? ar->w : CAMW; h->frames++; h->on = h->live = 0;
  h->mix = (CtHdMix){ NULL, 1, 0, 0 }; h->math = s_math;
  memset(h->of, 0, sizeof h->of);
  for (int b = 0; b < 2; b++) if (h->extra[b]) h->extra[b]->on = h->extra[b]->live = 0;
  for (int i = fp->n - 1; i >= 0; i--) {                   // (the front one first: the last drawn)
    if (fp->e[i].kind != CT_PIECE_OBJ) continue;
    if (n == CT_HD_SPRITES) return;
    any |= fp->e[i].sheet >= 0 && CtHdHasSheet(h, fp->e[i].sheet);
    any |= fx[n] = (uint8_t)(effects && effectHas(h, &fp->e[i], fo));
    at[n++] = (int16_t)i;
  }
  h->n = n;
  if (!any) return;
  memcpy(bare, ar->rgb, sizeof bare); memset(s_front, 0, sizeof s_front);
  if (ar->fx) CtBattleFxNoSprites(bare, ar->cov, s_front);
  g_bCellSeq = 0;                                          // (the drawing's own walk, CtFramePiecesDraw: the slivers it drops)
  for (int j = n - 1; j >= 0; j--) CtFramePieceResolve(&res[j], &fp->e[at[j]], fo);
  const int points = pointsMake(ar, res, n);
  h->points = points ? s_points : NULL; h->pointsN = points ? ar->art->n : 0;
  for (int j = n - 1; j >= 0; j--) {
    CtHdSprite* s = &h->s[j]; CtFramePiece* q = &res[j]; const CtFramePiece* p = &fp->e[at[j]];
    s->x = q->x; s->y = q->y; s->hd = 0; s->tag = (uint8_t)q->owner; s->palOf = q->pal < 0 ? 0xFF : (uint8_t)q->pal;
    s->pal = p->src == CT_PIECE_SRC_OBJS && fo ? fo->pal[q->pal] : p->rgb[0];
    s->prio = (uint8_t)pieceShowsAt(fp, at[j], under); if (s->prio < lowest) lowest = s->prio;
    for (int i = 0; i < 256; i++) s->px[i] = (i >> 4) < q->size && (i & 15) < q->size ? q->px[i >> 4][i & 15] : 0;
    battleObjCellBegin(p->x, p->y, p->size);
    one[j] = (uint8_t)pieceMask(ar, s, s_math[j], points ? s_points[j] : NULL, q->prio, q->size);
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
    h->figures++;
    for (int j = j0; j > j1; j--) hdTake(h, j, &fp->e[at[j]], &res[j]);
  }
  if (effects) effectsTake(h, fp, fo, res, at, fx, one);
  h->framesOn += h->on;
  if (!h->on || h->ref) return;
  h->live = 1;
  hdArena(h, ar, bare, lowest, points);
  for (int j = 0; j < n; j++) { h->s[j].x = (int16_t)(h->s[j].x + ar->x); h->s[j].y = (int16_t)(h->s[j].y + ar->raise); }
}
