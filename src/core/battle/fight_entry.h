// fight_entry.h - a room's side of a fight's start (fight_entry.c): which of its objects are the enemies.
#ifndef CT_FIGHT_ENTRY_H
#define CT_FIGHT_ENTRY_H
#include <stdint.h>
#include "ct_vm.h"   // CtScene

int fieldEnemyList0617(CtScene* vm, uint8_t list[13]);

extern uint8_t g_stagedRecs[0x70];
int fightEntryStage(CtScene* vm);               // 1: the room asked for a fight, and all it reads of the room is in place
const char* fightEntrySoundCmd(uint8_t* s);     // the sound command of its start

#endif
