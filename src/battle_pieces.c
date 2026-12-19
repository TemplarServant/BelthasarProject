// battle_pieces.c - the fight's sprite pieces drawn (docs/DECOUPLING_PLAN.md seam 2, P3; disasm/notes/battle_oam_build.md
// sec. 6). The painter (battle_draw.c) records one piece per OAM entry with the colours it chose; this draws them as
// its blitters did: the same plot() calls in the same order, inside the same battleObjCellBegin / End, with the same
// priority, palette and owner set around them -- so the picture and plot's per-pixel records come out the same.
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

static void piecePlot(uint8_t* fb, const CtFramePiece* p, int dx, int dy) {
  const int v = p->px[dy][dx];
  if (v) plot(fb, p->x + dx, p->y + dy, p->rgb[v][0], p->rgb[v][1], p->rgb[v][2]);
}

void CtFramePiecesDraw(const CtFramePieces* fp, int from, int to, uint8_t* fb) {
  static uint8_t prevFb[CAMW * CAMH * 3];        // the priority pass's picture before (CT_PIECE_SNAP)
  if (!fp || !fb) return;
  if (to > fp->n) to = fp->n;
  for (int i = from < 0 ? 0 : from; i < to; i++) {
    const CtFramePiece* p = &fp->e[i];
    if (p->kind == CT_PIECE_SNAP) { if (g_bObjPrioMask) memcpy(prevFb, fb, sizeof prevFb); continue; }
    if (p->kind == CT_PIECE_STAMP) {
      if (g_bObjPrioMask)
        for (int q = 0; q < CAMW * CAMH; q++)
          if (memcmp(prevFb + q * 3, fb + q * 3, 3)) g_bObjPrioMask[q] = (uint8_t)p->prio;
      continue; }
    g_bObjSubPrio = p->prio; g_bObjPalCur = p->pal; g_motOwn = p->owner;
    if (!battleObjCellBegin(p->x, p->y, p->size)) continue;
    if (p->order == CT_PIECE_QUADS) {
      for (int cy = 0; cy < p->size / 8; cy++)
        for (int cx = 0; cx < p->size / 8; cx++)
          for (int yy = 0; yy < 8; yy++)
            for (int xx = 0; xx < 8; xx++) {
              int sx = cx * 8 + xx, sy = cy * 8 + yy;
              if (p->hflip) sx = p->size - 1 - sx;
              if (p->vflip) sy = p->size - 1 - sy;
              piecePlot(fb, p, sx, sy);
            }
    } else {
      for (int r = 0; r < p->size; r++)
        for (int c = 0; c < p->size; c++) piecePlot(fb, p, c, r);
    }
    battleObjCellEnd();
  }
  g_bObjPalCur = -1; g_bObjSubPrio = -1; g_motOwn = CT_MOT_FIXED;
}
