// fight_entry.h - a room's side of a fight's start (fight_entry.c): which of its objects are the enemies.
#ifndef CT_FIGHT_ENTRY_H
#define CT_FIGHT_ENTRY_H
#include <stdint.h>
#include "ct_vm.h"   // CtScene

int fieldEnemyList0617(CtScene* vm, uint8_t list[13]);

#endif
