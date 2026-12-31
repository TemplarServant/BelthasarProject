// battle_fxpic.h - a picture of the screen on BG3, past the screen (mods: the widescreen, the taller picture; the game reads
// none of this).
// Such a picture stands on 256 columns of a map of 512 whose other half is blank: nothing says what is beside it. Where most of
// its lines are covered from side to side (the Flare's fire, a flood) or tile one cell (the hearts of a kiss) they go on as their
// own mirror. Any other line is made of figures (Antipode 3's discs, bolts, blasts). One that stands clear of the map's edge is
// whole and stands once. One the edge cuts goes on alone, and its cells say how: where its right half is its left half's cells
// flipped (map word bit 14) it is finished about that axis; with no axis it goes on as its own mirror at the edge.
// battle_effect_orbit.md sec. 13.
#ifndef CT_BATTLE_FXPIC_H
#define CT_BATTLE_FXPIC_H
#include "battle.h"
enum { CT_FXPIC_NOTHING = -4096 };
// Once a frame, before its lines: the picture on half `page` of h's map, or h NULL: BG3 holds none.
void CtBattleFxPicMake(const CtBattleHost* h, int page);
// The picture's part of a line of the arena under BG3's scroll (16-pixel tiles). `past`: a line above or below the screen, which
// may take another line's place (*ly). 0: BG3 holds no picture.
int CtBattleFxPicLine(CtBattleFxLine* c, int line, int hs3, int vs3, int past, int* ly);
// The column BG3 is read at for the view's column xs on the line `c`, or CT_FXPIC_NOTHING.
int CtBattleFxPicColumn(const CtBattleFxLine* c, int xs);
#endif
