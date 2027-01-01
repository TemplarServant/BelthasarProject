// battle_pieces.c - the fight's sprite pieces drawn (docs/DECOUPLING_PLAN.md seam 2, P3; disasm/notes/battle_oam_build.md
// sec. 6, 8). The recorder (fight_figures.c) records one piece per OAM entry; a piece's pixels are its entry's in the
// fight's CtFrameObjs (tilePx, pal, the entry's palette, priority and flips) or, for the classes the OAM path does not
// draw, its own. This draws them as the blitters did: the same plot() calls in the same order, inside the same
// battleObjCellBegin / End, with the same priority, palette and owner set around them -- so the picture and plot's
// per-pixel records come out the same.
#include <string.h>
#include "battle_pieces.h"
#include "field_canvas.h"

void CtFramePiecesClear(CtFramePieces* fp) { if (fp) fp->n = 0; }

void CtFramePiecesLimits(const CtFramePieces* fp) {
  g_bCellN = 0; g_bCellMode = 1;                 // the listing walk: every entry's (x, y, size), paint order
  for (int i = 0; fp && i < fp->n; i++)
    if (fp->e[i].kind == CT_PIECE_OBJ) battleObjCellBegin(fp->e[i].x, fp->e[i].y, fp->e[i].size);
  battleObjCellLimits();
  g_bCellMode = 2; g_bCellSeq = 0;
}

// The colour index of the piece's screen pixel (dx, dy), and its colours' row.
static int pieceIdx(const CtFramePiece* p, const CtFrameObjs* fo, int dx, int dy, const uint8_t** rgb) {
  if (p->src != CT_PIECE_SRC_OBJS) { *rgb = p->rgb[0]; return p->px[dy][dx]; }
  const CtFrameObj* e = &fo->e[p->obj];
  const int sx = e->hflip ? e->size - 1 - dx : dx, sy = e->vflip ? e->size - 1 - dy : dy, t = e->tile;
  const int n = (t & 0x100) | ((((t >> 4) + (sy >> 3)) & 15) << 4) | ((t + (sx >> 3)) & 15);   // (a 16x16: its 2x2 names)
  *rgb = fo->pal[e->pal];
  return fo->tilePx[n][(sy & 7) * 8 + (sx & 7)];
}
const uint8_t* CtFramePieceColour(const CtFramePiece* p, const CtFrameObjs* fo, int dx, int dy) {
  const uint8_t* rgb;
  if (p->src == CT_PIECE_SRC_OBJS && !fo) return NULL;
  const int v = pieceIdx(p, fo, dx, dy, &rgb);
  return v ? rgb + v * 3 : NULL;
}
static void piecePlot(uint8_t* fb, const CtFramePiece* p, const CtFrameObjs* fo, int dx, int dy) {
  const uint8_t* rgb;
  const int v = pieceIdx(p, fo, dx, dy, &rgb);
  if (v) plot(fb, p->x + dx, p->y + dy, rgb[v * 3], rgb[v * 3 + 1], rgb[v * 3 + 2]);
}

void CtFramePieceResolve(CtFramePiece* out, const CtFramePiece* p, const CtFrameObjs* fo) {
  *out = *p;
  if (p->kind != CT_PIECE_OBJ || p->src != CT_PIECE_SRC_OBJS || !fo) return;
  const CtFrameObj* e = &fo->e[p->obj];
  for (int dy = 0; dy < 16; dy++)
    for (int dx = 0; dx < 16; dx++) {
      const uint8_t* rgb;
      out->px[dy][dx] = (uint8_t)(dx < p->size && dy < p->size ? pieceIdx(p, fo, dx, dy, &rgb) : 0);
    }
  memcpy(out->rgb, fo->pal[e->pal], sizeof out->rgb);
  out->pal = (int8_t)e->pal; out->hflip = e->hflip; out->vflip = e->vflip;
  if (p->prio >= 0) out->prio = (int8_t)e->prio;
  out->src = CT_PIECE_SRC_OWN;
}

void CtFramePiecesDraw(const CtFramePieces* fp, const CtFrameObjs* fo, int from, int to, uint8_t* fb) {
  static uint8_t prevFb[CAMW * CAMH * 3];        // the priority pass's picture before (CT_PIECE_SNAP)
  int snapPx = 0;                                // ...and the frames between's pixels recorded by then
  if (!fp || !fb) return;
  if (to > fp->n) to = fp->n;
  for (int i = from < 0 ? 0 : from; i < to; i++) {
    const CtFramePiece* p = &fp->e[i];
    if (p->kind == CT_PIECE_SNAP) { if (g_bObjPrioMask) memcpy(prevFb, fb, sizeof prevFb); snapPx = g_mot ? g_mot->nspx : 0; continue; }
    if (p->kind == CT_PIECE_STAMP) {
      if (g_bObjPrioMask)
        for (int q = 0; q < CAMW * CAMH; q++)
          if (memcmp(prevFb + q * 3, fb + q * 3, 3)) g_bObjPrioMask[q] = (uint8_t)p->prio;
      for (int n = snapPx; g_mot && n < g_mot->nspx; n++) g_mot->spx[n].prio = (uint8_t)p->prio;
      continue; }
    if (p->kind == CT_PIECE_PAST) continue;
    const CtFrameObj* en = (p->src == CT_PIECE_SRC_OBJS && fo) ? &fo->e[p->obj] : NULL;
    if (p->src == CT_PIECE_SRC_OBJS && !en) continue;
    g_bObjSubPrio = (en && p->prio >= 0) ? en->prio : p->prio; g_bObjPalCur = en ? en->pal : p->pal; g_motOwn = p->owner;
    const int hf = en ? en->hflip : p->hflip, vf = en ? en->vflip : p->vflip;
    if (!battleObjCellBegin(p->x, p->y, p->size)) continue;
    if (p->order == CT_PIECE_QUADS) {
      for (int cy = 0; cy < p->size / 8; cy++)
        for (int cx = 0; cx < p->size / 8; cx++)
          for (int yy = 0; yy < 8; yy++)
            for (int xx = 0; xx < 8; xx++) {
              int sx = cx * 8 + xx, sy = cy * 8 + yy;
              if (hf) sx = p->size - 1 - sx;
              if (vf) sy = p->size - 1 - sy;
              piecePlot(fb, p, fo, sx, sy);
            }
    } else {
      for (int r = 0; r < p->size; r++)
        for (int c = 0; c < p->size; c++) piecePlot(fb, p, fo, c, r);
    }
    battleObjCellEnd();
  }
  g_bObjPalCur = -1; g_bObjSubPrio = -1; g_motOwn = CT_MOT_FIXED;
}
