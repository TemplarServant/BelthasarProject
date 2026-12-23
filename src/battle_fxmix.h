// battle_fxmix.h - the fight's effect layer asked about a sprite that is not drawn yet (battle_effects.c). For the figures that take
// other art (battle_hd.c). Both answer for the last compose's 256-wide picture, before CtBattleFxFrontApply finishes it.
#ifndef CT_BATTLE_FXMIX_H
#define CT_BATTLE_FXMIX_H
#include "battle.h"
#include "frame.h"
// The math a sprite's pixel takes at (x, y), by CtBattleFxFrontApply and CtBattleFxObjMath: `prio` and `pal` are the sprite's,
// `cov` the arena's layers. 0: none (its own colour shows, or BG3 stands in front of every sprite there).
int CtBattleFxSpriteMix(int x, int y, int prio, int pal, const uint8_t* cov, const CtBattleHost* h, CtFrameMix* out);
// The 256x224 picture `fb` with no sprite on it, finished as CtBattleFxFrontApply does (which still runs later, unchanged).
// `front`: 1 where BG3 stands in front of every sprite.
void CtBattleFxNoSprites(uint8_t* fb, const uint8_t* cov, uint8_t* front);
#endif
