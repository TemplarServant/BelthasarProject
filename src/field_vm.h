// Port-side declarations the field host (field.c) calls in ct_vm.c and scene.c, kept out of ct_vm.h / scene.h: main.c
// (the oracle, ct_oracle.exe) includes those two, and a change to them relinks the oracle and invalidates every state
// and cache keyed on it (tools/playthrough.py key_of, tools/ctlib/oracle_cache.py).
#ifndef CT_FIELD_VM_H
#define CT_FIELD_VM_H
#include <stdint.h>
#include "ct_vm.h"

int  CtSceneEntry0CHold(const CtScene* sc);      // before the tick: the main loop is inside C0/264F (C0/21E1's entry 0C) this frame
// An indirect HDMA byte ($7F:`off7f`: TMW / TSW $7F:1522 / 1523, BG2SC $7F:14F1) as the picture drawn from the pass just
// run reads it. The one modelled case is C0/26F6-271B; the general mechanism is OPEN (docs/ROADMAP.md F19).
int  CtVmHdmaAhead(const uint8_t* w128, int off7f);
uint8_t* CtFieldSceneBakeLayersOffPrio(void* h, int layersOff, int* outW, int* outH, uint8_t** outCov, uint8_t** outPrio);   // the bake without BL bits, with that compose's own priority mask
int   CtFieldSceneSetBg2Lines(void* h, const int16_t* hofs, const int16_t* vofs, int narrow);   // BG2's scroll, a pair a line (HDMA channel 2); NULL = one scroll

// battle.c: the boot's timeline, for the field's picture of a fight's first frames.
struct CtBattleHost;
int  CtBattleFightNmiOn(const struct CtBattleHost* h);       // the fight's NMI installed (D1/F1B0, the third tick)
int  CtBattleBootSheetFrame(const struct CtBattleHost* h);   // the frame CC/E1B0 ships the fight's OBJ sheet to word $1800

#endif
