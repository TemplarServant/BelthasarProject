// battle_fxpic.h - a picture of the screen on BG3, past the screen (mods: the widescreen, the taller picture; the game reads
// none of this).
// Such a picture stands on 256 columns of a map of 512 whose other half is blank: nothing says what is beside it. Where most of
// its lines are covered from side to side (the Flare's fire, a flood) or tile one cell (the hearts of a kiss) they go on as their
// own mirror. Figures the effect scatters over the screen are scattered past it too (battle_fxscatter.h). Any other line is made
// of figures drawn once (a bolt, a tail): one that stands clear of the map's edge, or closes at it (a ring as wide as the screen), is
// whole, one the edge cuts goes on alone, as its own mirror from the edge.
// battle_effect_orbit.md sec. 13.
#ifndef CT_BATTLE_FXPIC_H
#define CT_BATTLE_FXPIC_H
#include "battle.h"
enum { CT_FXPIC_NOTHING = -4096, CT_FXPIC_COLOUR = 0x10000 };
// Once a frame, before its lines, h NULL when BG3 has none. The effect's program has the layer at (x, y), the shake not counted: x
// says the half of the map the picture is on. `placed`: the program moves it, so it is one figure's, unless it is a scatter.
void CtBattleFxPicMake(const CtBattleHost* h, int placed, int x, int y);
// The picture's part of a line of the arena under BG3's scroll (16-pixel tiles). `past`: a line above or below the screen, which
// may take another line's place (*ly). 0: BG3 holds no picture.
int CtBattleFxPicLine(CtBattleFxLine* c, int line, int hs3, int vs3, int past, int* ly);
// The column BG3 is read at for the view's column xs on the line `c`, or CT_FXPIC_NOTHING, or
// CT_FXPIC_COLOUR + the pixel itself (battle_fxscatter.h).
int CtBattleFxPicColumn(const CtBattleFxLine* c, int xs);
#endif
