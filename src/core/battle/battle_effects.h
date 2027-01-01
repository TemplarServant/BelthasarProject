// battle_effects.h - what battle.c uses from battle_effects.c and the battle_fx_*.c files. Private to the battle module.
#ifndef CT_BATTLE_EFFECTS_H
#define CT_BATTLE_EFFECTS_H
#include "battle_internal.h"

// ---- Program ops DE, B7, 8F, 97, C9, E1 (disasm/notes/battle_fx_program_census.md sec. 3; handlers romdis.py 0D1918,
// 0D1F4D, 0D253B, 0D30BE + 0EEA7E/0EE885, 0D1B78, 0D1B9A + 11E70A). `p` is the first operand's address, as in
// battleFleeProgOp; each returns the value the runner's post-INY steps from.
#define FXPB(i) CtRomByte(rom, 0x400000L, (long)(ROM_BANK_D1 + ((p + (uint32_t)(i)) & 0xFFFFu)))

extern int g_fxTeardownPreNmi, g_fxPalArmedPreNmi;
extern int g_fxShadowStageDue;
extern int g_fxTdTailDue;
struct BattleBgSwap { int on, step, nstep, palStep; struct { int vw, n, pkt, off; } st[24]; };
extern struct BattleBgSwap gBgSwap;
extern int gBgSwapGate;
struct BattleLastEnd { int on, which, ph, t, sw, tdw; };
extern struct BattleLastEnd gLastEnd;
extern int gBattleLineCutOn, gBattleLineAt;
extern int gBattleFxCutN;
extern uint8_t gArenaFillWords[12];        // the fill's words (battleScrollFill), also staged by the boot
extern const uint8_t* gArenaFillMem;
extern int gBattleTailHdma;

void battleFxStageCfg(CtBattleHost* h);
void battleFxActionLoad(CtBattleHost* h, int fx);
void battleScrollFill(CtBattleHost* h);
void battleFxObjTrace(CtBattleHost* h);
void battleShakeTrace(CtBattleHost* h);
void battleFxPalStage(CtBattleHost* h, const uint8_t* arg, int n);
void battleFxPalCommit(CtBattleHost* h);
void battleWindowSideFrame(CtBattleHost* h);
void battleFxPalClamp(CtBattleHost* h);
int battleFxHasGraphics(int fx);
int battleFxLoadRemap(const uint8_t* s, int fx);
void battleFxLoadBegin(CtBattleHost* h, int fx);
void battleFxLoadRegs(CtBattleHost* h);
void battleFxLoadRegs2(CtBattleHost* h);
void battleFxLoadHead(CtBattleHost* h, int fx);
void battleFxLoadSheet(CtBattleHost* h, int i);
void battleFxLoadFill(CtBattleHost* h);
void battleFxLoadMap2(CtBattleHost* h);
void battleFxLoadEnd(CtBattleHost* h);
void battleFxProgramArm(CtBattleHost* h, int fx);
void battleFxArmSlots(CtBattleHost* h, int fx);
void battleFxActionLoadFrame(CtBattleHost* h, int rel);
void battlePresetKeepOld(CtBattleHost* h);
void battleBgSwapReset(void);
void battleBgSwapFrame(CtBattleHost* h);
void battleLastFormNmi(uint8_t* s);
void battleLineCut(const CtBattleHost* h, int b);
int battleFleeProgOp(CtBattleHost* h, int X, int op, int* pp);

#endif
