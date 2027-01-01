// field_battle.h - the field's side of a fight (field_battle.c): fieldBattleConsumer (the field host takes a battle
// request and runs the fight), the battle tail (C0/18B9 ack, C0/0283 outcome, fieldBattleFinish), the resume tail
// C0/0304-038C (fieldBattleResume), C0/024C's enemy list at $0617, and the CT_BATTLESHOT_AT / CT_BATTLESHOT_ON shot taken
// inside a --battletest fight. Private to the Belthasar program.
#ifndef CT_FIELD_BATTLE_H
#define CT_FIELD_BATTLE_H
#include <stdint.h>
#include "scene.h"
#include "battle.h"
#include "ct_vm.h"   // CtScene
#include "room_map.h"
#include "fight_return.h"
#include "fight_entry.h"

extern uint8_t g_stagedRecs[0x70];
extern int g_resumeRebuildLoc;

void fieldResumeRebuild(uint8_t* s, int loc, int part);
void fieldResumeRebuildRun(CtScene* vm);
int fieldBattleResume(CtScene* vm, CtBattleHost* h, int stage);
void fieldBattleConsumer(CtScene* vm, int interactive, CtBattleHost* h,
                         int* battleRan, int* gameOver, int* entered);

// field.c's, used here
extern int g_ringForeign;              // the BG ring image was left by another program (a fight's boot, the world, a stage)
#endif
