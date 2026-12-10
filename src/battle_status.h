// battle_status.h - what battle.c uses from battle_status.c. Private to the battle module.
#ifndef CT_BATTLE_STATUS_H
#define CT_BATTLE_STATUS_H
#include "battle_internal.h"

void battleBootB555(uint8_t* s);
void battleBootFD27(uint8_t* s);
void battleMaxHpRestore(uint8_t* s);
void battleStatusTimerStage(uint8_t* s);
void battleStatusFlagsPass(CtBattleHost* h);
void battleTimerPass(uint8_t* s);
void battleCursorPass(uint8_t* s);
void battleLifelineStage(CtBattleHost* h, int y, int cont);
int battleLifelineMsgTick(CtBattleHost* h, int aHeld);
void battleStatusActClose(CtBattleHost* h);
void battleStatusDispatch(CtBattleHost* h, int from);
void battleStatusResume(CtBattleHost* h);
int battleDisabledA8B0(const uint8_t* s, int seat);
void battleCloseRecordsBCF8(CtBattleHost* h, int seat);
void battleTurnCancelEx(CtBattleHost* h, int k, int dequeue, int poppedItem);
int battleCantActAB30(CtBattleHost* h, int y);
void battleForcedPhysicalOpen(CtBattleHost* h);
void battleDisabledSweep883D(CtBattleHost* h);

#endif
