// battle_timing.h - what battle.c uses from battle_timing.c. Private to the battle module.
#ifndef CT_BATTLE_TIMING_H
#define CT_BATTLE_TIMING_H
#include "battle_internal.h"
int battleActionSpan(CtBattleHost* h, int atk, int isTech);
int battleAnimOpHandler(const uint8_t* rom, long romLen, int op);
int battleAnimOpLenAt(const uint8_t* rom, long romLen, long ip);
// Opcode class by handler address (opcodes sharing a handler share a class).
enum { ANIM_PASS = 0, ANIM_PAUSE, ANIM_WAIT, ANIM_PLAY, ANIM_SUPER, ANIM_SHOWDMG, ANIM_SYNC,
       ANIM_TRACKEND, ANIM_ENDACT };
int battleAnimOpClass(const uint8_t* rom, long romLen, int op);

#endif
