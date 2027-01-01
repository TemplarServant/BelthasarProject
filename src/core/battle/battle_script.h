// battle_script.h - what battle.c uses from battle_script.c. Private to the battle module.
#ifndef CT_BATTLE_SCRIPT_H
#define CT_BATTLE_SCRIPT_H
#include "battle_internal.h"

extern uint16_t gOamHopScript;
extern int gOamPreHop[11];
extern uint8_t gOamPreHopX[11];
extern uint8_t gPassFeet[22];
extern const CtBattleHost* gPassFeetHost;
extern int gPassFeetFrame;

void battleAscPmBlockService(CtBattleHost* h);
void battleAscArm(CtBattleHost* h, int sel, int isTech, int isPcSide);
void battleAscTick(CtBattleHost* h, int rel);
void battleFxAnimTableLoad(CtBattleHost* h);
extern uint16_t gOamPosScript;
extern uint8_t gOamFxPosScript; extern int gOamFxPreX[8], gOamFxPreY[8];
void battleRoleVictims(uint8_t* s);

#endif
