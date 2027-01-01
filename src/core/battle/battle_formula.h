// battle_formula.h - what battle.c uses from battle_formula.c. Private to the battle module.
#ifndef CT_BATTLE_FORMULA_H
#define CT_BATTLE_FORMULA_H
#include "battle_internal.h"

extern int gDissolveOwe;

void battleDiv32(uint8_t* s, int c);
int battleComputeDamage(CtBattleHost* h, int atk, int* tgt);
int battleTechParticipantSeat(const uint8_t* s, const uint8_t* rom, int techId, int k);
void battleTechCoActors(CtBattleHost* h, int techId);
void battleTechSpendMp(CtBattleHost* h, int techId);
void battleCommitDemoTech(CtBattleHost* h, int seat, int techId, int tgt);
void battleShowRecordsHits(CtBattleHost* h);
int battleComputeItemEffect(CtBattleHost* h, int tgt, int itemId);
void battleCounterArmROM(CtBattleHost* h, int n, const int* list);
void battleApplyHpED1A(CtBattleHost* h, int tgt, int dmg);
int battleCharmRoll(CtBattleHost* h, int atk, int tgt, int chance);
void battleItemFxTrace(CtBattleHost* h, int tgt, int itemId);
void battleTechCoReloadBDB3(CtBattleHost* h, int techId);
int battleTechFeasibleD74F(CtBattleHost* h, int techId);
void battleTechExecute(CtBattleHost* h, int techId);
int battleDissolvePackets(const CtBattleHost* h, int slot);
void battleAdvanceDissolves(CtBattleHost* h);
void battleEarlyDeathB762(CtBattleHost* h);
int battleCounterPhase(const CtBattleHost* h);
extern int gTailPend;
void battleEnemyExecute(CtBattleHost* h, int atk, int n, const int* list);
void battleShowRecordsClear(uint8_t* s);
void battleRolesAtOpen(uint8_t* s);

#endif
