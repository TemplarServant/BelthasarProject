// battle_victory.h - what battle.c uses from battle_victory.c. Private to the battle module.
#ifndef CT_BATTLE_VICTORY_H
#define CT_BATTLE_VICTORY_H
#include "battle_internal.h"

void battleBuildResults(CtBattleHost* h);
void battleFbe5Begin(CtBattleHost* h);
void battleFbe5HpFloor(CtBattleHost* h);
int battleFbe5Step(CtBattleHost* h);
void battleResultsTick(CtBattleHost* h, int aHeld);
void battleRollDrop(CtBattleHost* h, int id);

#endif
