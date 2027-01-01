// battle_walk.h - what battle.c uses from battle_walk.c. Private to the battle module.
#ifndef CT_BATTLE_WALK_H
#define CT_BATTLE_WALK_H
#include "battle_internal.h"

void battleWalkDispatch(CtBattleHost* h);
void CtBattleCellGather(uint8_t* s, int cmb, int pose, int typeGate);   // C1/1C4A (typeGate 1) / C1/1C55 (0)

#endif
