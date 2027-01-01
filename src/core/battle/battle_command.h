// battle_command.h - what battle.c uses from battle_command.c. Private to the battle module.
#ifndef CT_BATTLE_COMMAND_H
#define CT_BATTLE_COMMAND_H
#include "battle_internal.h"

int battleTechC82D(int group);
int battlePcRetarget(CtBattleHost* h, int tgt);
void battleDemoTurn(CtBattleHost* h);
int battleGroupPcSide(int grp);
int battleTechGroup(int techId);
int battleBuildHitSet(CtBattleHost* h, int group, int primary, int* out, int cap);
void battleTechBootRecords(CtBattleHost* h);
void battleItemBuildList(CtBattleHost* h);
uint16_t battlePadWord(CtBattleHost* h, int script, int absMode);
void battlePadLatch(CtBattleHost* h, uint16_t f8);
void battleTechParticipants(uint8_t* s, const uint8_t* rom, int id);
void battleAiActionHeader(uint8_t* s);
int battleMul16(uint8_t* s, int c);
int battleTechCostScale(int acc, int c);
int battleTechCostK(const uint8_t* rom, int id, int k);
void battleMenuPass(CtBattleHost* h, int masha, const char* pass);
void battleTechGreyPass(CtBattleHost* h, int seat, int* rowGrey, int strip);
void battleTechResolve(CtBattleHost* h, int seat);

#endif
