// battle_pieces.h - the backend that draws a fight's sprite pieces (frame.h CtFramePieces) through the compositor's
// plot path (field_canvas.h). It reads the piece list and nothing of the engine. disasm/notes/battle_oam_build.md sec. 6.
#ifndef CT_BATTLE_PIECES_H
#define CT_BATTLE_PIECES_H
#include <stdint.h>
#include "frame.h"

void CtFramePiecesClear(CtFramePieces* fp);
// The PPU's per-line OBJ limits over the whole list (the entries in paint order: the last is OAM's first): leaves the
// cell walk in its drawing mode, so the draws below drop the slivers the lines lose.
void CtFramePiecesLimits(const CtFramePieces* fp);
// Draws pieces [from, to) into the 256-wide picture `fb`, in the list's order.
void CtFramePiecesDraw(const CtFramePieces* fp, int from, int to, uint8_t* fb);
#endif
