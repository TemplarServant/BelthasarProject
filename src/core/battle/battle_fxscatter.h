// battle_fxscatter.h - a battle effect that scatters figures over the screen, past the screen (mods: the widescreen, the
// taller picture; the game reads none of this).
// Such an effect is a table, not a routine: CD/107D builds D1:A575's pages of 16 x 16 cells at $7E:D000 and the program puts one
// up at a time (ops 00-7E, CD/1674). Every page moves each figure one stage on in one same life (Antipode's disc shrinks through
// seven, Fire 2's blast burns through eight), and the table says where and on which page each is born. So the life and the
// births are read back from the pages, the births past the screen are more of the same (the game's own moments, sizes, turns,
// density and spacing, the place from a generator of the mod's own seeded by the effect), and the picture past the screen is
// drawn from both: a figure of the game's own that its page cuts is whole. The pages must hold nothing else, or it is no scatter.
// battle_effect_orbit.md sec. 14.
#ifndef CT_BATTLE_FXSCATTER_H
#define CT_BATTLE_FXSCATTER_H
#include "battle.h"
#include <stdio.h>
// Once a frame, the page's scroll (x, y) without the shake: 1 when the page on the screen is a scatter's, and its picture is ready.
int CtBattleFxScatterMake(const CtBattleHost* h, int x, int y);
// The picture at (x, y) from the page's corner: BG3's colour (4 * palette + 1-3) with CT_FXSCATTER_FRONT for a cell in front, 0 = clear.
enum { CT_FXSCATTER_FRONT = 0x40 };
int CtBattleFxScatterAt(int x, int y);
// What was read of the loaded effect, one line (ct --sweepfxscatter; CT_BATTLE_FXSCATTER=1 on stderr). 0: no scatter.
int CtBattleFxScatterTell(const CtBattleHost* h, FILE* to);
#endif
