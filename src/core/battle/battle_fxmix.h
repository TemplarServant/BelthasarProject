// battle_fxmix.h - the fight's effect layer asked about a sprite that is not on the picture (fight_fx.c). For the figures
// that take other art (battle_hd.c) and for what the frames between uncover (field_bcompose.c). Both answer for the last
// compose's 256-wide picture, before CtBattleFxFrontApply finishes it.
#ifndef CT_BATTLE_FXMIX_H
#define CT_BATTLE_FXMIX_H
#include "battle.h"
#include "frame.h"
// The math a sprite's pixel takes at (x, y), by CtBattleFxFrontApply and CtBattleFxObjMath: `prio` and `pal` are the sprite's,
// `cov` the arena's layers. `pal` 0xFF: a pixel with no palette of its own (its colours are the sheet's, or already mixed).
// 0: none (its own colour shows, or BG3 stands in front of every sprite there). 1: CtBattleFxFrontApply's (with `out->a` 0
// nothing of the sprite is left: the layer hides it). 2: CtBattleFxObjMath's.
int CtBattleFxSpriteMix(int x, int y, int prio, int pal, const uint8_t* cov, const CtBattleHost* h, CtFrameMix* out);
// In a pack's art (a mod: battle.h CtBattleFxArt) the layer has several points in a pixel, each a number of its own, 0-3. The pixel at column x of
// the view's line `c` (c->art set), over an arena pixel of layers `cov`: the number of each point (two bits, row k and column i at 2 * (k * 4 + i)),
// which of them it has (a bit each), and what the line does where each stands. 0: the pack has not the tile there.
typedef struct CtBattleFxPoint { uint32_t num; uint8_t used, row; CtBattleFxAct act[4]; } CtBattleFxPoint;   // (row: of its palette)
int CtBattleFxPointOf(CtBattleFxLine* c, int x, int cov, CtBattleFxPoint* out);
// ...CtBattleFxSpriteMix at a point of number v, or -1: BG3 stands there in front of every sprite.
int CtBattleFxPointMix(const CtBattleFxPoint* q, int v, int x, int y, int prio, int pal, const uint8_t* cov, const CtBattleHost* h, CtFrameMix* out);
// ...a sprite's pixel there, of the colour `sprite` as it was drawn, on the n x n points at `rgb` (`stride` bytes a row), which have the
// arena as the line leaves it.
void CtBattleFxSpritePoints(const CtBattleFxPoint* q, int n, int x, int y, const uint8_t* cov, const CtBattleHost* h, const uint8_t sprite[3], int prio, int pal, uint8_t* rgb, size_t stride);
// The 256x224 picture `fb` with no sprite on it, finished as CtBattleFxFrontApply does (which still runs later, unchanged).
// `front`: 1 where BG3 stands in front of every sprite.
void CtBattleFxNoSprites(uint8_t* fb, const uint8_t* cov, uint8_t* front);
// The widescreen's sides (a mod): line `line` (W columns, the view's first at x0) as a sprite past the view asks it. 0: the
// line has no effect. Then what the line does to the sprite's pixel at column x (`kind` = what the call above gave, `cov` the
// arena's layers there): as CtBattleFxSpriteMix, or -1 where BG3 stands in front of every sprite. `off`: the line's windows
// take the arena away there, its priority tiles with it.
int CtBattleFxSideLine(CtBattleFxLine* c, int W, const CtFrameFight* F, const CtBattleHost* h, int x0, int line);
int CtBattleFxSideSpriteMix(const CtBattleFxLine* c, int kind, int x, int prio, int pal, int cov, CtFrameMix* out, int* off);
#endif
