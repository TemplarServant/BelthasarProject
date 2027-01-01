// vm_ops_anim.c - the script's animation ops.
#include "field_ops.h"
#include "field_vm.h"   // the field's work-RAM bytes by name (P1)
#include "battle_ram.h"
#include "move_priv.h"

// ---- The animation family: C0/2E67 (0xAA), 2E8F (0xAE), 2E87 (0xB3), 2E8B (0xB4), 2E9A (0xAB), 2F01 (0xB7),
// 2F71 (0xAC) ----
// Shared with the live VM (ct_vm.c step()). The blocking ops complete on $7F0B01,X (C0/2E9C), which the frame legs
// drive 2 -> 1. Returns 1 if `script[ip]` is in the family (and fills *out). anim_family_delegation.md.
int CtVmAnimFamily(uint8_t* r, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  if (op != FOP_ANIM_LOOP && op != FOP_ANIM_ONCE && op != FOP_ANIM_FRAME && op != FOP_ANIM_AUTO && op != FOP_ANIM_LOOP_0 &&
      op != FOP_ANIM_LOOP_1 && op != FOP_ANIM_REPEAT)
    return 0;
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 0;
  switch (op) {
      case FOP_ANIM_LOOP:                                 // C0/2E67 -- looping animeset (operand id)
        // Five unconditional writes; op 0xB3 below is the same tail entered with A = 0 and without the leading INY,
        // so its IP delta is one less.
        r[FV_OBJ_ANIM_MODE + idx] = script[(ip + 1) & 0xFFFF];   // 2E6F
        r[FV_OBJ_ANIM_PLAY + idx] = 0x01;                               // 2E74
        r[FV_OBJ_ANIM_TIMER + idx] = 0x00;                               // 2E77
        r[FV_OBJ_ANIM_OP_STATE + idx] = 0x00;                              // 2E7C
        r[FV_OBJ_ANIM_PHASE + idx] = 0x00;                               // 2E80
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      case FOP_ANIM_AUTO:
        // C0/2E8F: a fourth entry into the same tail: it stores $1680,X = 0 itself (2E93) and branches to 2E74 past 2E72
        // LDA #01, so $1780,X receives 0 (0xB3: $1680=0, $1780=1; 0xB4: 1, 1; 0xAE: 0, 0). $1780 is the anim mode.
        // anim_family_delegation.md.
        r[FV_OBJ_ANIM_MODE + idx] = 0x00;                               // 2E93
        r[FV_OBJ_ANIM_PLAY + idx] = 0x00;                               // 2E74, with A = 0 and not 1
        r[FV_OBJ_ANIM_TIMER + idx] = 0x00;                               // 2E77
        r[FV_OBJ_ANIM_OP_STATE + idx] = 0x00;                              // 2E7C
        r[FV_OBJ_ANIM_PHASE + idx] = 0x00;                               // 2E80
        h.ip = (ip + 1) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // one byte: no INY anywhere
      case FOP_ANIM_LOOP_0:                               // C0/2E87 -- animeset 0. `LDA #00 / BRA ->2E6D`
        r[FV_OBJ_ANIM_MODE + idx] = 0x00;                               // the shared 2E6D tail, A = 0
        r[FV_OBJ_ANIM_PLAY + idx] = 0x01;
        r[FV_OBJ_ANIM_TIMER + idx] = 0x00;
        r[FV_OBJ_ANIM_OP_STATE + idx] = 0x00;
        r[FV_OBJ_ANIM_PHASE + idx] = 0x00;
        h.ip = (ip + 1) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // one byte: no operand
      case FOP_ANIM_LOOP_1:                               // C0/2E8B -- animeset 1. `LDA #01 / BRA ->2E6D`
        // The third entry into the shared tail 2E6D-2E83 (STA $1680,X, the only difference; $1780,X = 1; STZ $1601,X;
        // $7F0B01,X = 0; STZ $1681,X; TYX / INX / SEC). 0xAA (2E67) opens with INY (ip+2); 0xB3 (2E87) and 0xB4 (2E8B)
        // leave Y alone (ip+1). No operand. anim_family_delegation.md.
        r[FV_OBJ_ANIM_MODE + idx] = 0x01;                               // 2E6F with A = 1
        r[FV_OBJ_ANIM_PLAY + idx] = 0x01;                               // 2E74
        r[FV_OBJ_ANIM_TIMER + idx] = 0x00;                               // 2E77
        r[FV_OBJ_ANIM_OP_STATE + idx] = 0x00;                              // 2E7C
        r[FV_OBJ_ANIM_PHASE + idx] = 0x00;                               // 2E80
        h.ip = (ip + 1) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      case FOP_ANIM_REPEAT:
      case FOP_ANIM_ONCE: {
        // C0/2E9A: anime once. Four arms on $7F0B01,X; the handler never executes INY, so only the completion arm
        // (TYX/INX at its exit) consumes the op's bytes. The others re-park on the op, so a one-shot animation
        // blocks the script until the drain reports it finished.
        int st = r[FV_OBJ_ANIM_OP_STATE + idx];                        // 2E9C -- the only arm selector
        int oper = script[(ip + 1) & 0xFFFF];
        if (st == 1) {                                    // 2EA2 DEC A / 2EA3 BEQ ->2EB4: complete
          r[FV_OBJ_ANIM_OP_STATE + idx] = 0x00;                        // 2EB6
          r[FV_OBJ_ANIM_TIMER + idx] = 0x00;                         // 2EBA
          r[FV_OBJ_ANIM_PHASE + idx] = 0x00;                         // 2EBD
          int was = r[FV_OBJ_ANIM_MODE + idx];
          if (was == 0xFF) r[FV_OBJ_ANIM_MODE + idx] = 0x00;        // 2ECB, only when the $FF marker is there
          r[FV_OBJ_ANIM_PLAY + idx] = (uint8_t)((was == 0xFF) ? 0 : 1);   // 2ED0
          // Op 0xB7 (C0/2F01) has one extra INX (2F3D) before its SEC, so it advances three bytes (the third is
          // consumed and ignored here).
          h.ip = (ip + (op == FOP_ANIM_REPEAT ? 3 : 2)) & 0xFFFF; h.carry = 1; h.ok = 1; break;  // 2ED3 / 2F3D
        }
        if (st >= 2 && oper == r[FV_OBJ_ANIM_ONCE_ID + idx]) {         // park: the same anim is already running
          h.ip = ip; h.carry = 0; h.ok = 1; break;        // no writes
        }
        // Arm (st == 0) and re-arm (st >= 2 with a different id) are the same code at 2EE0-2F00.
        r[FV_OBJ_ANIM_ONCE_ID + idx] = (uint8_t)oper;                  // 2EE0
        r[FV_OBJ_ANIM_PHASE + idx] = 0x00;                           // 2EE3
        r[FV_OBJ_ANIM_TIMER + idx] = 0x00;                           // 2EE6
        if (r[FV_OBJ_ANIM_PLAY + idx] == 0) r[FV_OBJ_ANIM_MODE + idx] = 0xFF; // 2EF0, conditional
        r[FV_OBJ_ANIM_PLAY + idx] = 0x02;                           // 2EF5 / 2F5D -- the same in both
        // Here 0xB7 differs: 0xAB stores the literal 2 (2EF8 LDA #02 / 2EFA STA $7F0B01,X); 0xB7 does 2F60 TYX / INX
        // / INX / 2F63 LDA $7F2001,X / 2F67 INC A / 2F6A STA $7F0B01,X, storing its third operand + 1 (the repeat
        // count).
        r[FV_OBJ_ANIM_OP_STATE + idx] = (op == FOP_ANIM_REPEAT)
                           ? (uint8_t)(script[(ip + 2) & 0xFFFF] + 1)   // 2F63-2F6A
                           : 0x02;                                             // 2EF8-2EFA
        h.ip = ip; h.carry = 0; h.ok = 1; break;          // 2EFE / 2F6E TYX / CLC
      }
      case FOP_ANIM_FRAME: {
        // C0/2F71: animeset from a sprite-assembly id, the $1780 = 3 member (0xAA/0xB3/0xB4 use mode 1, 0xAB 2). Two
        // bytes, ip+2, carry clear (it yields, unlike the mode-1 ops). It never executes INY: 2F71 TYX / 2F72 INX
        // reads the operand, and the exit 2F91 TYX / INX / INX gives ip+2.
        r[FV_OBJ_STATIC_FRAME + idx] = script[(ip + 1) & 0xFFFF];   // 2F73/2F79 STA $1301,X
        r[FV_OBJ_ANIM_PHASE + idx] = 0x00;                               // 2F7C STZ $1681,X
        r[FV_OBJ_ANIM_TIMER + idx] = 0x00;                               // 2F7F STZ $1601,X
        if (r[FV_OBJ_ANIM_PLAY + idx] == 0) r[FV_OBJ_ANIM_MODE + idx] = 0xFF;     // 2F82/2F85 BNE ->2F8C / 2F87/2F89
        r[FV_OBJ_ANIM_PLAY + idx] = 0x03;                               // 2F8C/2F8E
        h.ip = (ip + 2) & 0xFFFF; h.carry = 0; h.ok = 1; break;   // 2F91 TYX/INX/INX + 2F94 CLC
      }
    default: break;
  }
  *out = h;
  return 1;
}
