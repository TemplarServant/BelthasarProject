// vm_ops_object.c - the script's ops on an object itself: loaded, shown, enabled, its speed and its bytes.
#include <stdio.h>
#include "rom_tables.h"
#include "field_ops.h"
#include "romview.h"     // the ROM's small tables from ct_assets.dat (CT_ASSET_TABLE)
#include <stdlib.h>
#include "bank7f_ram.h"
#include "field_vm.h"   // the field's work-RAM bytes by name (P1)
#include "battle_ram.h"
#include "field_ram.h"
#include "menu_ram.h"
#include "world_ram.h"
#include "lz.h"          // ct_lz_decompress = the ported JSL C3/0002 the object loader calls
#include "move_priv.h"

// ---- Families shared with the live VM (ct_vm.c step() and its init pass runFunc; live_vm_op_gaps.md) ----
// Both runners call the body --sweepops checks. One signature: `script` = the $7F:2001 image the IP indexes, `idx` =
// the object's X; returns 1 if `script[ip]` is in the family (IP + carry in *out).
//
// 0x0A/0x0B/0x0C (C0/6254 / 6269 / 6282) -- an object's kill and its cadence pause.
int CtVmObjEnableFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_REMOVE_OBJECT: {
        // C0/6254: despawn another object: $1100,X = $80 (625D-625F; C0/A88D then deactivates it on bit 7) and
        // $1A81,X = 0 (6262-6264), X = operand 1 (6258). Two bytes, ip+2, carry set (6267 BRA ->6247). events.md.
        if (getenv("PORTRUN_CLAIMS")) printf("  OP0A  self=%02X tgt=%02X\n", idx, script[ip + 1]);
        int tgt = script[ip + 1];       // 6258
        r[FV_OBJ_STATE + tgt] = 0x80;                           // 625F
        r[FV_OBJ_VISIBLE + tgt] = 0x00;                           // 6264
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_PAUSE_OBJECT: {
        // C0/6269: disable an object: set bit 7 of $1000,X for the target the operand names (6272-6277). Disabling
        // another object continues (627C BNE ->6247: ip+2, SEC); disabling self yields the visit (627E: ip+2, CLC).
        // events.md.
        int tgt = script[ip + 1];        // 626D
        r[FV_OBJ_SCHED_PERIOD + tgt] = (uint8_t)(r[FV_OBJ_SCHED_PERIOD + tgt] | 0x80);            // 6272-6277
        h.ip = (ip + 2) & 0xFFFF; h.carry = (tgt != idx);  // 627A CPX $6D
        h.ok = 1; break;
      }
      case FOP_RESUME_OBJECT: {
        // C0/6282: the inverse of 0x0B (clears bit 7), with no CPX $6D: it goes straight to 62B1 TYX / INX / SEC /
        // RTS, carry set.
        int tgt = script[ip + 1];        // 6286
        r[FV_OBJ_SCHED_PERIOD + tgt] = (uint8_t)(r[FV_OBJ_SCHED_PERIOD + tgt] & 0x7F);            // 628B-6290
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0x89/0x8A (C0/4B49 / 4B58) -- the move speed $1A00,X, literal and from a local.
int CtVmSpeedFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_SET_SPEED:                                 // C0/4B49 -- set move speed
        // `4B51 STA $1A00,X`. It does not touch $1A01, the mover ticket sharing the slot.
        r[FV_OBJ_SPEED + idx] = script[ip + 1];
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      case FOP_SET_SPEED_LOCAL: {
        // C0/4B58: op 0x89's indirect twin: the speed comes from the scene-local array at $7F0200 (stride 2).
        int v = script[ip + 1];           // 4B5A
        r[FV_OBJ_SPEED + idx] = r[FV_LOCAL_VARS + ((v * 2) & 0xFFFF)];  // 4B63 ASL A / 4B67 / 4B6D
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;      // 4B70 TYX / INX / SEC
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0x90 / 0x91 / 0x7E / 0x7C / 0x7D (C0/4CD5, 4CE0, 4CE6, 4CEC, 4CF9) -- show / hide / remove, on the object itself or
// (7C / 7D) on the operand's: one tail, C0/4CD9 STA $1A81,X. One body for the graded runner and the live VM (F11); the
// live VM mirrors the result into its `draw` (vmShowOp).
int CtVmShowFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen;
  switch (op) {
      case FOP_SHOW:
        // C0/4CD5: show. The head of the family sharing the tail 4CD9 STA $1A81,X / TYX / INX / CLC / RTS: 0x90
        // enters with #$01, 0x91 (C0/4CE0) with #$00, 0x7E (C0/4CE6) with #$80. One byte, ip+1, carry clear. $1A81 is
        // the visibility latch C0/A88D rejects on (0 or bit 7 set).
        r[FV_OBJ_VISIBLE + idx] = 0x01;                               // 4CD7 LDA #01 / 4CD9 STA $1A81,X
        h.ip = (ip + 1) & 0xFFFF; h.carry = 0; h.ok = 1; break;
      case FOP_SHOW_OBJECT: case FOP_HIDE_OBJECT:
        // C0/4CEC (#01) and C0/4CF9 (#00): the other-object entries into the 4CD9 tail: they TAX an operand (4CF4), so
        // the store lands on that object's $1A81. Two bytes each; the tail's CLC yields the visit. events.md.
        r[FV_OBJ_VISIBLE + script[(ip + 1) & 0xFFFF]] = (uint8_t)(op == FOP_SHOW_OBJECT ? 0x01 : 0x00);
        h.ip = (ip + 2) & 0xFFFF; h.carry = 0; h.ok = 1; break;
      case FOP_HIDE_SELF_FOR_BATTLE:
        // C0/4CE6: the third entry, with #$80. A88D also rejects on $1A81 bit 7 (A899 BMI ->A910).
        r[FV_OBJ_VISIBLE + idx] = 0x80;                               // 4CE8 LDA #80 / 4CEA BRA ->4CD9
        h.ip = (ip + 1) & 0xFFFF; h.carry = 0; h.ok = 1; break;
      case FOP_HIDE:
        // C0/4CE0: LDX $6D / LDA #00 / BRA ->4CD9, op 0x90's tail with 0 (hide). One byte, ip+1, carry clear (yield).
        r[FV_OBJ_VISIBLE + idx] = 0;                              // 4CD9 with A = #00
        h.ip = (ip + 1) & 0xFFFF; h.carry = 0; h.ok = 1; break;
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0x08 / 0x09 / 0x84 / 0x87 / 0xE3 / 0x0D / 0x0E (C0/6240, 624B, 4867, 4876, 3C05, 6295, 62A4) -- one-byte state stores: the
// busy flag $1C01,X, the solidity byte $1B01,X, the collision gate $1C80,X and the snap byte $1C81,X, the scheduler period $1000/$1001,X and the control lock $011F. One body for the graded runner
// and the live VM (F11); ct_vm.c mirrors its C fields from the stored bytes (vmObjByteOp).
int CtVmObjByteFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen;
  switch (op) {
      case FOP_REFUSE_CALLS:
        // C0/6240: arm this object's busy flag: LDX $6D / LDA #01 / STA $1C01,X / TYX / INX / SEC / RTS. One byte.
        // $1C01,X is what op 0x02 rejects on (5FC3) and op 0x04 parks on (6127).
        r[FV_OBJ_CALL_BUSY + idx] = 0x01;                            // 6244
        h.ip = (ip + 1) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      case FOP_ACCEPT_CALLS:
        // C0/624B -- its partner: `LDA #00 / STA $1C01,X / BRA ->6247`, joining 0x08's own tail.
        r[FV_OBJ_CALL_BUSY + idx] = 0x00;                            // 624F
        h.ip = (ip + 1) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      case FOP_SET_SOLID:
        // C0/4867: set the solidity byte $1B01,X from the operand (4869 / 486F). Two INYs (4867, 4872) and a bare TYX /
        // SEC exit: ip+2. $1B01 is what C0/5B95's actor-collision scan tests at 5BDB; the object loaders set it to 1.
        // collision.md.
        r[FV_OBJ_SOLID + idx] = script[((ip + 1) & 0xFFFF)];   // 4869 / 486F
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      case FOP_SET_SCRIPT_PERIOD: {
        // C0/4876: set the scheduler period. Branchless, ip+2, SEC. 487E INC A is 8-bit, so operand $FF wraps to $00;
        // $01D9 gets the value before the bit-7 merge; $1000 (the period) and $1001 (the live countdown) both take
        // (old & 0x80) | v, keeping the halted flag in bit 7 and restarting the countdown at once.
        int v = (script[((ip + 1) & 0xFFFF)] + 1) & 0xFF;
        r[TMP_SCHED_PERIOD] = (uint8_t)v;                 // 487F, pre-merge
        int old = r[FV_OBJ_SCHED_PERIOD + idx];                        // 4881
        r[FV_OBJ_SCHED_PERIOD + idx] = (uint8_t)((old & 0x80) | v);    // 4888
        r[FV_OBJ_SCHED_COUNTDOWN + idx] = (uint8_t)((old & 0x80) | v);    // 488B
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_SET_COLLISION_FLAGS:
        // C0/6295: set the per-object collision gate $1C80,X from the operand (6299-629F). Two bytes, ip+2, carry set
        // (62A2 BRA ->62B1). $1C80 bit 0 is what C0/ACFD tests (ADA1-ADA6) to decide whether the bounce arm exists.
        // collision.md.
        r[FV_OBJ_COLLISION_FLAGS + idx] = script[((ip + 1) & 0xFFFF)];
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      case FOP_SET_SNAP_FLAGS:
        // C0/62A4: op 0x0D with STA $1C81,X, and its own tail (`BB E8 38 60`). $1C81 bit 0 is op 0x96's
        // snap-to-tile-centre opt-in (C0/4F90 BIT #01).
        r[FV_OBJ_SNAP_FLAGS + idx] = script[((ip + 1) & 0xFFFF)];
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      case FOP_SET_PLAYER_CONTROL:                        // C0/3C05 -- the control-lock flag $011F
        // 3C0B STA $1F with A 8-bit: one byte (a 16-bit store would spill into $0120, which C0/8840 tests to gate
        // the player collision). The operand is stored as is (values 2/3/4 occur).
        r[FR_PLAYER_CONTROL] = script[((ip + 1) & 0xFFFF)];
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0x20/0x21/0x22/0x23/0x24 (C0/658F / 65AA / 65EB / 65F8 / 661F) -- the lead's char id, an object's tile pair and an
// object's facing into locals.
int CtVmObjQueryFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_GET_OBJECT_TILE: case FOP_GET_PARTY_TILE: {
        // C0/65AA and C0/65EB: read an object's tile pair into two scene variables. 0x22 names the object by party
        // slot and BRAs into 0x21's body at 65B2; both are four bytes. LDA $97,X indexes by the operand as is (no
        // ASL), unlike the stride-2 $7F0200 accesses here.
        int o = (op == FOP_GET_OBJECT_TILE) ? script[((ip + 1) & 0xFFFF)]
                             : ctVmPartySlotTarget(r, script[((ip + 1) & 0xFFFF)]);   // 65F4
        r[TMP_VAR_VALUE] = r[MR_FIELD_OBJ_X + 1 + o];                     // 65B3 / 65B6 (8-bit; $01DA untouched)
        r[TMP_VAR_VALUE_Y] = r[MR_FIELD_OBJ_Y + 1 + o];                   // 65B8 / 65BB (8-bit; $01DC untouched)
        int vx = script[((ip + 2) & 0xFFFF)];            // 65BF
        int vy = script[((ip + 3) & 0xFFFF)];            // 65D4
        // Both bytes are loaded before either is stored, X first, so if vx == vy the Y byte survives.
        r[FV_LOCAL_VARS + ((vx * 2) & 0xFFFF)] = r[TMP_VAR_VALUE];   // 65C8 ASL (16-bit) / 65CE
        r[FV_LOCAL_VARS + ((vy * 2) & 0xFFFF)] = r[TMP_VAR_VALUE_Y];   // 65DD ASL (16-bit) / 65E3
        h.ip = (ip + 4) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_GET_LEAD_CHARACTER: {
        // C0/658F -- copy the party byte $7E2980 into a scene variable. The family's only reader of
        // $2980, and its only member with no per-object indexing at all.
        int v = script[ip + 1];             // 6591
        r[FV_LOCAL_VARS + ((v * 2) & 0xFFFF)] = r[BR_PARTY_CHAR_ID];          // 659A ASL (16-bit) / 659E / 65A2
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_GET_OBJECT_FACING: case FOP_GET_PARTY_FACING: {
        // C0/65F8 and C0/661F -- read an object's facing into a scene variable. Same split as
        // 0x21/0x22: 0x24 names the object by party slot and BRAs into 0x23's body at 6600.
        int o = (op == FOP_GET_OBJECT_FACING) ? script[ip + 1]
                             : ctVmPartySlotTarget(r, script[ip + 1]);   // 6628
        r[TMP_VAR_VALUE] = r[FV_OBJ_FACING + o];                     // 6601 / 6604
        int vf = script[ip + 2];            // 6608
        r[FV_LOCAL_VARS + ((vf * 2) & 0xFFFF)] = r[TMP_VAR_VALUE];   // 6611 ASL (16-bit) / 6617
        h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// The object loaders -- the PC loaders 0x80 (C0/421E, party-aware) and 0x57 / 0x5C / 0x62 / 0x68 / 0x6A / 0x6C / 0x6D (C0/41E4..
// 4214, the char id hardwired), the NPC loaders 0x81 (C0/4476, ROM-direct) and 0x82 (C0/4590, allocated), and the field
// enemy 0x83 (C0/46DF). One body for the graded runner (`ct.exe --sweepops` / `--sweeploader`) and ct_vm.c's step() and
// init pass (F11); the live VM mirrors its C fields from the bytes this body stores. pc_loader_op80.md, object_loader.md.
int CtVmLoaderFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 0; h.ok = 0;
  switch (op) {
      case FOP_LOAD_PC: {
        // C0/421E: load a PC, party-aware. Two bytes, SEC on every path (disasm/notes/pc_loader_op80.md). Not the
        // same as op 0x81 (C0/4476), the always-NPC loader.
        int id = script[(ip + 1) & 0xFFFF];           // 4220 LDA $7F2001,X
        r[TMP_CHAR_ID] = (uint8_t)id;                        // 4224 STA $D9 (8-bit)
        // 4226-4268: a seven-way CMP #n / BNE chain storing this object's index into $018D + id (which object holds
        // PC id); there is no default arm, so an id > 6 stores nothing.
        if (id <= 6) r[FV_PC_OBJECT + id] = (uint8_t)idx;          // 422A LDA $6D / STA $8D (8-bit)
        ctVmPcLoad(r, rom, romLen, idx, id, (ip + 1) & 0xFFFF, &h);   // 421E INY, then join 426A
        break;
      }
      case FOP_LOAD_CRONO: case FOP_LOAD_MARLE: case FOP_LOAD_LUCCA: case FOP_LOAD_FROG: case FOP_LOAD_ROBO: case FOP_LOAD_AYLA:
      case FOP_LOAD_MAGUS: {
        // C0/41E4 / 41EC / 41F4 / 41FC / 4204 / 420C / 4214: seven one-byte siblings of op 0x80 with the PC id
        // hardwired: LDA $6D / STA $8D+id / LDA #id / BRA ->421A (STA $D9 / BRA ->426A, op 0x80's party test). Y stays
        // the op's own IP, so C0/448D's INY gives ip+1. The op -> id mapping is not in address order: op 0x68
        // (C0/41FC) is id 4 and op 0x6A (C0/4204) id 3.
        static const struct { int op, id; } PCIMM[7] = {
          { FOP_LOAD_CRONO, 0 }, { FOP_LOAD_MARLE, 1 }, { FOP_LOAD_LUCCA, 2 }, { FOP_LOAD_ROBO, 3 },  // 41E4 / 41EC / 41F4 / 4204
          { FOP_LOAD_FROG, 4 }, { FOP_LOAD_AYLA, 5 }, { FOP_LOAD_MAGUS, 6 },  // 41FC / 420C / 4214
        };
        int id = 0;
        for (int k = 0; k < 7; k++) if (PCIMM[k].op == op) { id = PCIMM[k].id; break; }
        r[FV_PC_OBJECT + id] = (uint8_t)idx;                     // 41E4/41E6 LDA $6D / STA $8D+id
        r[TMP_CHAR_ID] = (uint8_t)id;                      // 421A STA $D9
        ctVmPcLoad(r, rom, romLen, idx, id, ip, &h);       // 421C BRA ->426A, with Y unmoved
        break;
      }
      case FOP_LOAD_PC_AS_NPC: {
        // C0/4476: the always-NPC object loader: straight-line, ip+2, carry set; a four-store prologue ($1100,X = 3, the
        // always-NPC marker) that falls into the descriptor walk at C0/448D (ctPcLoad, record base $E4:F000). Nothing
        // overwrites $1600,X afterwards. pc_loader_op80.md.
        r[FV_OBJ_STATE + idx] = 0x03;                             // 4476 LDA #03 / 4478 LDX $6D / 447A
        r[FV_OBJ_SOLID + idx] = 0x01;                             // 447D LDA #01 / 447F -- before the id
        int id = script[(ip + 1) & 0xFFFF];          // 4482 INY / 4483 TYX / 4484
        r[FV_OBJ_LOAD_ID + idx] = (uint8_t)id;                      // 4488 LDX $6D / 448A -- the raw operand
        // Y is ip+1 at the fall-through; ctPcLoad does 4490's own INY, so the exit is ip+2.
        h.ip = ctPcLoad(r, rom, romLen, idx, id, (ip + 1) & 0xFFFF);
        h.carry = 1; h.ok = 1; break;                       // 4555 SEC
      }
      case FOP_LOAD_NPC: {
        // C0/4590: load an NPC: LDA #04 / JSR C0/4557 (the $1100,X state, 4559), then the object loader CtObjLoad
        // (`ct.exe --sweeploader`). Two bytes (459A STY $C7; 4667 / 46DB LDX $C7), carry always set. Op 0x83 (C0/46DF) is
        // a separate handler. object_loader.md.
        h.ip = ctObjLoadS(r, rom, romLen, script, idx, ip, 4) & 0xFFFF;
        h.carry = 1; h.ok = 1; break;
      }
      case FOP_LOAD_ENEMY: {
        // C0/46DF: load a field enemy / big sprite. Body C0/46DF..4866, three bytes, one RTS (47FD), carry always set.
        // Its first half is the object loader: C0/4557 is shared (JSR at 46E1 with A = 5), and C0/46E4-476A is
        // C0/4595-461B with the stride and five table offsets changed. The tail differs: no ctLoaderPartySlot and no
        // INC $73. The only out-of-bank transfer is 4825 JSL $C3:0002, the shared LZ.
        r[FV_OBJ_STATE + idx] = 0x05;                                  // 4559 -- state 5 = enemy
        int ip831 = (ip + 1) & 0xFFFF, ip832 = (ip + 2) & 0xFFFF;
        int id83 = script[ip831];                           // 455E
        r[FV_OBJ_LOAD_ID + idx] = (uint8_t)id83;                         // 4564
        r[FV_OBJ_GFX_ADDR + idx] = r[FV_SPRITE_HEAP_CURSOR]; r[FV_OBJ_GFX_ADDR + 1 + idx] = r[FV_SPRITE_HEAP_CURSOR + 1]; // 456C (16-bit) -- staging address
        r[FV_OBJ_PRIO + idx] = 0x20; r[FV_OBJ_PRIO + 1 + idx] = 0x20;          // 4571
        r[FV_OBJ_GFX_BANK + idx] = 0x7F;                                  // 4579 -- the graphics bank
        r[FV_OBJ_FACING + idx] = 0x01;                                  // 457E
        r[FV_OBJ_ANIM_MODE + idx] = 0x00; r[FV_OBJ_ANIM_PHASE + idx] = 0x00;          // 4583 / 4588
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip832; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip832 >> 8);  // 46E9 STY $C7, 16-bit --
        r[FV_OBJ_SOLID + idx] = 0x01;                                  // 46EF    the only surviving IP
        int rec83 = ctLoaderWalk(r, rom, romLen, idx, id83, ROM_FIELD_RECS, 10);   // 46E4-476A
        int e383 = (romLen > rec83) ? MR(rec83) : 0;            // 476F $E4F600,X
        r[TMP_SPRITE_ID] = (uint8_t)e383;                        // 4773 STA $E3
        // The three graphics arms. 4777 LDA $1101,X / CMP #F8 / BCC; the walk above has already run for every id.
        if (id83 >= 0xF8) {
          // 4845 ROM-direct: the sheet is read straight out of a ROM bank, not staged in $7F, so 4861 overwrites the
          // prologue's $1200,X = $7F. 8 of 1471 sites.
          PUT16(r, TMP_TABLE_ENTRY, e383);                       // 484C (16-bit, high byte zeroed)
          int a83 = ctLoaderTbl(r, rom, romLen, 0xAF, e383 * 3, 1);          // 4858
          r[FV_OBJ_GFX_ADDR + idx] = (uint8_t)a83; r[FV_OBJ_GFX_ADDR + 1 + idx] = (uint8_t)(a83 >> 8);
          r[FV_OBJ_GFX_BANK + idx] = (uint8_t)ctLoaderTbl(r, rom, romLen, 0xAF, e383 * 3 + 2, 0);  // 4861
        } else {
          int k83; for (k83 = 0; k83 < 16; k83++) if (r[FV_GFX_SLOT_SPRITE_ID + k83] == (uint8_t)e383) break;
          if (k83 < 16) {
            // 4781 dedup hit: share the owner's staging address. C0/5C90 writes nothing on a hit, and unlike op
            // 0x82's hit arm (4639-4663) there is no party-slot store.
            int own83 = r[FR_GFX_SLOT_OWNER + k83];                         // 5CC2 LDA $0930,X
            r[FV_OBJ_GFX_ADDR + idx] = r[FV_OBJ_GFX_ADDR + own83];                 // 4794 (16-bit)
            r[FV_OBJ_GFX_ADDR + 1 + idx] = r[FV_OBJ_GFX_ADDR + 1 + own83];
          } else {
            // 47FE dedup miss: claim a slot, decompress, advance the cursor.
            for (k83 = 0; k83 < 16; k83++) if (r[FV_GFX_SLOT_SPRITE_ID + k83] == 0xFF) break;   // 5CA5 CMP #FF
            if (k83 >= 16) { h.ip = ip; h.carry = 0; h.ok = 0; break; }  // 5CB0 LDX #4010 / BRL
            r[FV_GFX_SLOT_SPRITE_ID + k83] = (uint8_t)e383;                     // 5CB6-5CBD    C0/2E1E: SEI, force
            r[FR_GFX_SLOT_OWNER + k83] = (uint8_t)idx;                      //   blank, then `2E65 BRA ->2E65`
            PUT16(r, TMP_TABLE_ENTRY, e383);                     // 4805 -- the second $D9 spill
            int sLo83 = ctLoaderTbl(r, rom, romLen, 0xAF, e383 * 3, 1);       // 480F
            int sBk83 = ctLoaderTbl(r, rom, romLen, 0xAF, e383 * 3 + 2, 0);   // 481D
            int cur83 = r[FV_SPRITE_HEAP_CURSOR] | (r[FV_SPRITE_HEAP_CURSOR + 1] << 8);
            r[WR_LZ_SRC_PTR] = (uint8_t)sLo83; r[WR_LZ_SRC_PTR + 1] = (uint8_t)(sLo83 >> 8);
            r[WR_LZ_SRC_PTR + 2] = (uint8_t)sBk83;
            r[WR_LZ_DEST_PTR] = (uint8_t)cur83; r[WR_LZ_DEST_PTR + 1] = (uint8_t)(cur83 >> 8);    // 4814
            r[WR_LZ_DEST_PTR + 2] = 0x7F;                                                 // 4822
            if (sBk83 >= 0xC0) {
              static uint8_t scr83[BANK_BYTES];
              int src83 = ((sBk83 - 0xC0) << 16) | (sLo83 & 0xFFFF);
              if (src83 + 2 <= romLen) {
                int sz83 = (int)ct_lz_decompress_bounded(rom, (size_t)romLen, scr83,
                                                         sizeof scr83, (size_t)src83);
                r[BR_LZ_OUTPUT_LENGTH] = (uint8_t)sz83; r[BR_LZ_OUTPUT_LENGTH + 1] = (uint8_t)(sz83 >> 8);  // 4825 JSL $C3:0002
                g_ctLzSpriteCycles += ct_lz_rom_cycles(rom, (size_t)romLen, (size_t)src83, 1);   // the load's black window
                for (int q = 0; q < sz83 && cur83 + q < BANK_BYTES; q++)
                  r[B7_IMAGE(cur83) + q] = scr83[q];
                cur83 = (cur83 + sz83) & 0xFFFF;                              // 4831 $71 += $0306
                r[FV_SPRITE_HEAP_CURSOR] = (uint8_t)cur83; r[FV_SPRITE_HEAP_CURSOR + 1] = (uint8_t)(cur83 >> 8);
              }
            }
            // 4833 CMP #8000 / BPL (16-bit): the halt fires when the cursor is below $8000, i.e. the staging heap
            // wrapped past $FFFF.
            if (cur83 < 0x8000) { h.ip = ip; h.carry = 0; h.ok = 0; break; }  // 4838 / BRL C0/2E1E
          }
        }
        // Common tail, C0/4799-47FD; all three arms converge here.
        int op283 = script[ip832];                          // 479B, read back via the $C7 spill
        r[TMP_OBJ_SLOT_OPERAND] = (uint8_t)op283;                // 479F
        int n83 = ((op283 & 0x7F) + 1) & 0xFF;                   // 47A1/47A3 -- INC A is 8-bit
        // No allocation here: 47A9 claims $0B88+n unconditionally (`E2 10 AA A5 6D 9D 88 0B`: no scan, no test, no
        // branch).
        r[FV_OBJ_SLOT_OWNER + n83] = (uint8_t)idx;                          // 47A9 STA $0B88,X
        int v83 = ((n83 & 0xFE) << 4) & 0xFFFF;                  // 47AF-47B5 AND #00FE / ASL x4
        PUT16(r, TMP_TILE_BASE_ROW, v83);                                     // 47B6 STA $D9, 16-bit
        int dv83 = (v83 + ((n83 & 1) << 3)) & 0xFFFF;            // 47B9-47C0 AND #0001 / ASL x3 / ADC
        // 47C2 STX $D9 runs under SEP #10, so only $01D9 is written; $01DA keeps the high half of the store above.
        r[TMP_OBJ_SLOT] = (uint8_t)n83;                                       // 47C2 STX $D9, 8-bit
        r[FV_OBJ_TILE_BASE + idx] = (uint8_t)dv83; r[FV_OBJ_TILE_BASE + 1 + idx] = (uint8_t)(dv83 >> 8);   // 47C6, 16-bit
        int tv83 = (n83 << 5) & 0xFFFF;                          // 47CF AND #00FF (clears B) / 47D2 ASL x5
        r[FV_OBJ_TEMPLATE_OFFSET + idx] = (uint8_t)tv83;
        r[FV_OBJ_TEMPLATE_OFFSET + 1 + idx] = (uint8_t)(tv83 >> 8);
        if ((r[FV_OBJ_CLASS + idx] & 0x03) == 0x03) {                  // 47DC-47E3
          // 47E5: the big-sprite arm: STX $AE (8-bit X, $01AF untouched), then JSR C0/E12A (frame 0's chips staged and
          // their DMA to VRAM word $0400, the live records: CtObjStageBig). Reached by 10 of the 1471 sites (record
          // byte+4 = $23). object_loader.md (THE BIG SPRITE'S STAGING).
          CtObjStageBig(r, rom, romLen, idx);
        }
        if (op283 & 0x80) r[FV_OBJ_STATE + idx] = 0x06;                // 47EC-47F4 -- 73 of 1471 sites
        h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;  // 47F9 LDX $C7 / INX / 47FC SEC
      }
      default:
        return 0;
  }
  *out = h; return 1;
}
