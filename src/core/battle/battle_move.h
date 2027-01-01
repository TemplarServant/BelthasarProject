// battle_move.h - what battle.c uses from battle_move.c. Private to the battle module.
#ifndef CT_BATTLE_MOVE_H
#define CT_BATTLE_MOVE_H
#include "battle_internal.h"

int battleAtan2Dp(uint8_t* s, int D3, int D4, int D5, int D6);
int battleS8(int v);
int battleMoveExtent(int cmb, int id);
int battleMoveExtentY(int cmb, int id);
void battleArriveDecode(CtBattleHost* h, int atk);
void battleArrive(CtBattleHost* h, int atk);
int battleMirrorPresent(const uint8_t* s, int c);
void battleMirrorRefresh(CtBattleHost* h);
int battleBodyBlocked(CtBattleHost* h, int cmb, int px, int py);
int battleNmiFootX(const CtBattleHost* h, int c);
int battleNmiFootY(const CtBattleHost* h, int c);
void battleLinkParts(CtBattleHost* h);
void battleMoveStepper(CtBattleHost* h);
void battleMoveTick(CtBattleHost* h, int handlers);
int battleCountersPending(const CtBattleHost* h);
void battleTail881C(CtBattleHost* h);
void battleSpanEndArm(CtBattleHost* h, int slot);
int battlePcAimFacing(const uint8_t* mem, int sx, int sy, const int* liveX, const int* liveY);
int battlePcScanFace(CtBattleHost* h, int seat, const int* lx, const int* ly);
int battleAtan2(int D3, int D4, int D5, int D6);
int battleTrigMul(int angle, int scale);
void battleMoveArm(CtBattleHost* h, int slot, int mode, int tgtCmb);

#endif
