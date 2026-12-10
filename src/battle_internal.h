// battle_internal.h - state and helpers of battle.c that the battle module's other files use. Private to the module.
#ifndef CT_BATTLE_INTERNAL_H
#define CT_BATTLE_INTERNAL_H
#include <stdio.h>
#include <stdint.h>
#include "battle.h"
#include "battle_rom.h"

extern uint8_t* gRom;
extern long gRomLen;

int battleBlock(int idx);
int battleRngBase(uint8_t* s, const uint8_t* rom, int maxv, int base);
int battleRng(uint8_t* s, const uint8_t* rom, int maxv);
int battleLeadPc(const uint8_t* s);
int battleAlive(const uint8_t* s, int idx);
long aiFlat(int ptr16);
void battleTechParticipants(uint8_t* s, const uint8_t* rom, int id);
void battleAiActionHeader(uint8_t* s);
int battleMul16(uint8_t* s, int c);
int battleAtan2(int D3, int D4, int D5, int D6);
int battleTrigMul(int angle, int scale);
void battleMoveArm(CtBattleHost* h, int slot, int mode, int tgtCmb);
int battleDeadFlagOne(uint8_t* s, int i, int lifeline);

#endif
