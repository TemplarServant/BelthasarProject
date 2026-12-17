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
  // The party (C0/42B3 and siblings store the three slots' object indices, X = object * 2; bit 7 = empty).
  FV_PARTY_LEAD         = 0x0197,   // $97: the lead's object index
  FV_PARTY_MEMBER2      = 0x0199,   // $99: the second member's (C0/A26B's LDY $99)
  FV_PARTY_MEMBER3      = 0x019B,   // $9B: the third member's (C0/A2CE's LDY $9B)
  // The party's velocity ring (party_follower_ring.md sec. 2): 128 entries, the head pushed by C0/9E3F, a cursor per member.
  FV_RING_HEAD          = 0x01AB,   // $AB: the lead's last entry; $AC / $AD (+1 / +2) the members' cursors
  FV_LEAD_VEL_X         = 0x1D32,   // the lead's velocity this frame (C0/881E), X then Y at +1
  FV_LEAD_PREADJ_X      = 0x1D2C,   // the lead's pre-adjust pair (C0/881E), X then Y at +1
  FV_LEAD_SHAPE         = 0x1D34,   // the lead's step shape (bit 2: the stair walk)
  // ...its rows in the $7F plane, as offsets into the field's 128 KB image ($7F:xxxx = 0x10000 + xxxx), indexed by entry.
  FV_RING_VEL_X         = 0x10C00,  // $7F0C00: the velocity, X (Y at FV_RING_VEL_Y)
  FV_RING_VEL_Y         = 0x10C80,
  FV_RING_PREADJ_X      = 0x10D00,  // $7F0D00 / 0D80: the pre-adjust pair
  FV_RING_PREADJ_Y      = 0x10D80,
  FV_RING_PRIO          = 0x10E00,  // $7F0E00 / 0E80: the priority pair ($0C00 / $0C01)
  FV_RING_PRIO2         = 0x10E80,
  FV_RING_SHAPE         = 0x10F00,  // $7F0F00: the step shape
  // Per-object arrays, indexed by the object * 2.
  FV_OBJ_PRIO           = 0x0C00,   // the priority pair, +1 the second byte
  FV_OBJ_IP             = 0x1180,   // $1180,X: the object's script IP (16-bit, counted from $7F:2001)
  FV_OBJ_LEVEL          = 0x1C00,   // $1C00,X: the running function's level, 0 most urgent, 7 idle (C0/5F74)
  FV_CALL_SAVE          = 0x10580,  // $7F:0580: the saved IPs, a $80-byte row per level, indexed by X (C0/6005)
  FV_CALL_LATCH         = 0x10980,  // $7F:0980,X: op 04/07's wait latch, 1 while its call runs (C0/6109 / 61A0 / 61D8)
  FV_OBJ_STATE          = 0x1100,   // the move state: 0 lead, 1 / 2 followers, 3+ scripted, bit 7 not in the party
  FV_OBJ_FACING         = 0x1600,
  FV_OBJ_ANIM_TIMER     = 0x1601,
  FV_OBJ_ANIM_MODE      = 0x1680,
  FV_OBJ_ANIM_PHASE     = 0x1681,
  FV_OBJ_VEL_X          = 0x1900,   // the velocity C0/A810's integrate adds (12.4); Y at FV_OBJ_VEL_Y
  FV_OBJ_VEL_Y          = 0x1980,
  FV_OBJ_STEP_TICKET    = 0x1A01,   // C0/3040 / 3030 / 3020 arm it; C0/AB06 tests it
  FV_CAMERA_ALIGN_BUSY  = 0x0138,   // $38: non-zero while the camera aligns for a tile copy (C0/3002's early-out)
  FV_SCRIPT_IP_SPILL    = 0x01C7,   // $C7: an op's own IP, 16-bit (C0/3009 STY $C7)
  FV_SCREEN_MODE_SUB    = 0x01DF,   // $DF: op 0xFF's sub-command (C0/3FB5 STA $DF), read back by its < $90 exit (3FDC)
  FV_TOUCH_LATCH        = 0x01EB,   // $EB: C0/881E's touch verdict, bit 7 = no hit
  FV_ANIM_RUN           = 0x01E5,   // $E5: the run flag the anim arms clear (9E84 / 9ED1 / 9F20 / 9F6F STZ $E5)
  FV_ANIM_SHIFT         = 0x01DB,   // $DB: the anim index's X half (9F0A / 9FA3 STA $DB)
};

#endif
