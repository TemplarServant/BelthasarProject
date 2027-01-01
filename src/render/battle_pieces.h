// battle_pieces.h - the backend that draws a fight's sprite pieces (frame.h CtFramePieces, CtFrameObjs) through the
// compositor's plot path (field_canvas.h). It reads the piece list and the sprite part and nothing of the engine. disasm/notes/battle_oam_build.md sec. 6.
#ifndef CT_BATTLE_PIECES_H
#define CT_BATTLE_PIECES_H
#include <stdint.h>
#include "frame.h"

void CtFramePiecesClear(CtFramePieces* fp);
// The PPU's per-line OBJ limits over the whole list (the entries in paint order: the last is OAM's first): leaves the
// cell walk in its drawing mode, so the draws below drop the slivers the lines lose.
void CtFramePiecesLimits(const CtFramePieces* fp);
// Draws pieces [from, to) into the 256-wide picture `fb`, in the list's order: a CT_PIECE_SRC_OBJS piece from its entry
// of `fo` (the fight's sprite part; NULL: such pieces are skipped), the others from their own pixels.
void CtFramePiecesDraw(const CtFramePieces* fp, const CtFrameObjs* fo, int from, int to, uint8_t* fb);
// `p` with its pixels in hand: a CT_PIECE_SRC_OBJS piece takes its entry's pixels, colours, palette, flips and priority
// into px / rgb and becomes CT_PIECE_SRC_OWN (the pieces check reads pieces that way).
void CtFramePieceResolve(CtFramePiece* out, const CtFramePiece* p, const CtFrameObjs* fo);
// The colour of the piece's pixel (dx, dy) on the screen, or NULL: none there.
const uint8_t* CtFramePieceColour(const CtFramePiece* p, const CtFrameObjs* fo, int dx, int dy);
#endif
