// field_battle.h - the host's side of a fight (field_battle.c): fieldBattleConsumer (the field host takes a battle request
// and runs the fight) and the CT_BATTLESHOT_AT / CT_BATTLESHOT_ON shot taken inside a --battletest fight. A fight's entry
// and return are src/core/battle/fight_entry.c and fight_return.c. Private to the Belthasar program.
#ifndef CT_FIELD_BATTLE_H
#define CT_FIELD_BATTLE_H
#include <stdint.h>
#include "scene.h"
#include "battle.h"
#include "ct_vm.h"   // CtScene
#include "room_map.h"
#include "fight_return.h"
#include "fight_entry.h"
#include "vram_image.h"

void fieldBattleConsumer(CtScene* vm, int interactive, CtBattleHost* h,
                         int* battleRan, int* gameOver, int* entered);

// the host's, used here
#endif
