// Port-side declarations the field host (field.c) calls in ct_vm.c and scene.c, kept out of ct_vm.h / scene.h: main.c
// (the oracle, ct_oracle.exe) includes those two, and a change to them relinks the oracle and invalidates every state
// and cache keyed on it (tools/playthrough.py key_of, tools/ctlib/oracle_cache.py).
#ifndef CT_FIELD_VM_H
#define CT_FIELD_VM_H
#include <stdint.h>
#include "ct_vm.h"

int  CtSceneEntry0CHold(const CtScene* sc);      // before the tick: the main loop is inside C0/264F (C0/21E1's entry 0C) this frame
// A bank-$7F byte the PPU's HDMA reads while the picture drawn from the pass just run is shown ($7F:`off7f`: channel 4's
// TM / TS / TMW / TSW $7F:1520-1523, channel 0's BG1SC-BG4SC $7F:14F0-14F3, any table or data byte), as the next pass
// leaves it: CtSceneHdmaAheadFrame runs that pass (CtSceneTick) on a copy, once a field frame that ticked, before the
// picture; the live byte when no copy was taken or the pass does not change it.
void CtSceneHdmaAheadFrame(CtScene* sc);
int  CtVmHdmaAhead(const uint8_t* w128, int off7f);
const uint8_t* CtVmHdmaAheadBank(const uint8_t* w128);   // the whole bank $7F so (its +0 is $7F:0000)
uint8_t* CtFieldSceneBakeLayersOffPrio(void* h, int layersOff, int* outW, int* outH, uint8_t** outCov, uint8_t** outPrio);   // the bake without BL bits, with that compose's own priority mask
int   CtFieldSceneSetBg2Lines(void* h, const int16_t* hofs, const int16_t* vofs, int narrow);   // BG2's scroll, a pair a line (HDMA channel 2); NULL = one scroll

// battle.c: the boot's timeline, for the field's picture of a fight's first frames.
// scene.c: the layers' tilemap sizes for CtFieldSceneSetRing -- size[L] = the BGnSC size bits as this frame's lines read
// them, NULL / -1: 64x32 (a 32-wide tilemap wraps every 256 pixels across). Returns 1 when one changed.
int  CtFieldSceneSetRingSize(void* h, const int* size);
struct CtBattleHost;
int  CtBattleFightNmiOn(const struct CtBattleHost* h);       // the fight's NMI installed (D1/F1B0, the third tick)
int  CtBattleBootSheetFrame(const struct CtBattleHost* h);   // the frame CC/E1B0 ships the fight's OBJ sheet to word $1800

// The field's work-RAM bytes by name (offsets into the $7E plane), as the ROM addresses them -- phase P1 of
// docs/DECOUPLING_PLAN.md, one byte at a time, as src/battle_ram.h does for the battle.
enum {
  FV_SPRITE_HEAP_CURSOR = 0x0171,   // 16-bit: the $7F sprite heap's next free byte; C0/58D7 LDX #8000 / STX $71 under
                                    // D = $0100 (C0/58AA PLD), read by the loaders (C0/456C LDA $71)
};

#endif
