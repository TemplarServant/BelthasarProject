// fight_return.h - the end of a fight for the room it was in (fight_return.c): the acknowledge, who stays on the map and where
// (C0/0715, C0/07C3, C0/0871), and the outcome (C0/0283).
#ifndef CT_FIGHT_RETURN_H
#define CT_FIGHT_RETURN_H
#include <stdint.h>
#include "ct_vm.h"    // CtScene
#include "battle.h"   // CtBattleHost

extern int g_battleObjSaved;           // C0/0918 copied $0920..$1DFF to $7F:2000 at the entry
extern uint8_t g_battleEndFeet[0x1D2E - 0x1D0C];
extern int g_battleEndFeetOn;
void fieldEpilogueFrame(uint8_t* s, int X, const uint8_t* r);
void fieldEpilogueWords(uint8_t* s, int X, int px, int py);
void fieldBattleFinish(CtScene* vm, CtBattleHost* h, int* gameOver);

extern int g_resumeRebuildLoc;
void fieldResumeRebuild(CtWram* wram, int loc, int part, int frameNo);
void fieldResumeRebuildRun(CtWram* wram, CtScene* vm, int frameNo);
int fieldBattleResume(CtWram* wram, CtScene* vm, int outcome, int stage, int frameNo);
#endif
