// vm_ops_move.c - the script's ops that place, turn and move an object.
#include "field_ops.h"
#include "romview.h"     // the ROM's small tables from ct_assets.dat (CT_ASSET_TABLE)
#include "field_vm.h"   // the field's work-RAM bytes by name (P1)
#include "battle_ram.h"
#include "field_ram.h"
#include "menu_ram.h"
#include "collision.h"   // CtCollisionActorMovable (the 5B95 actor-collision)
#include "move_priv.h"

// C0/61F2 / 6207 / 6225 / 623B: `LDA $97,X` with X = the script's operand. $0197/$0199/$019B hold the three
// party slots' object indices (spilled by op 0x80's arms), so these ops name their target by party slot. Bit 7
// set = the slot is empty, and each op then skips its call with a three-byte advance.
int ctVmPartySlotTarget(const uint8_t* r, int slot) { return r[(FV_PARTY_LEAD + slot) & 0x1FFFF]; }   // declared in move.h

// C0/5228, C0/52D3 and C0/536B: one move-toward-an-actor body in three variants. `anim` = writes the facing $1600 and
// calls C0/5614 / C0/568B (ops 0x94/0x95, 0x98/0x99; not 0x9E/0x9F); `legged` = keeps the $1A80 leg counter, ticket
// from the script byte at ip+2 (ops 0x98/0x99). field_moveto_reaim_and_snap.md.
static void ctVmMoveActorOp(uint8_t* r, const uint8_t* rom, const uint8_t* script, int idx, int ip,
                            int viaSlot, int anim, int legged, int adv, CtHRet* h) {
  if (legged) {                                       // 534C -- op 0x92's $1A80 head
    if (r[FV_OBJ_LEG_ARMED + idx] != 0) {
      if (r[FV_OBJ_STEP_TICKET + idx] != 0) { h->ip = ip; h->carry = 0; h->ok = 1; return; }   // 5354 / 5356
      r[FV_OBJ_LEG_ARMED + idx] = 0x00;                         // 5359 STZ $1A80,X
      h->ip = (ip + adv) & 0xFFFF; h->carry = 1; h->ok = 1; return;   // 535C -- no 568B on this arm
    }
  } else if (r[FV_OBJ_STEP_TICKET + idx] != 0) {                  // 5217 / 52C2
    h->ip = ip; h->carry = 0; h->ok = 1; return;      // 521C / 52C7 TYX / CLC
  }
  int tgt = script[(ip + 1) & 0xFFFF];         // 5223 / 52CE / 5366
  if (viaSlot) tgt = ctVmPartySlotTarget(r, tgt);     // 5423 / 5508 / 552F LDA $97,X
  // The target-inactive branch lands on a different instruction in each variant: 0x9E/0x9F's 52D6 -> 531E is a
  // bare TYX; 0x94/0x95's 522B -> 5273 is JSR C0/568B; 0x98/0x99's 536E -> 53B6 is LDX $6D first, which also
  // clears self's $1A80.
  if (r[FV_OBJ_STATE + tgt] & 0x80) {                       // 5228/522B, 52D3/52D6, 536B/536E
    if (legged) r[FV_OBJ_LEG_ARMED + idx] = 0x00;               // 53B8
    if (anim) moveArriveAnim(r, idx);                 // 5273 / 53BB
    h->ip = (ip + adv) & 0xFFFF; h->carry = 1; h->ok = 1; return;   // 5276 / 531E / 53BE
  }
  r[FV_HEADING_TARGET_X] = r[MR_FIELD_OBJ_X + 1 + tgt];                        // 522D / 52D8 / 5370
  r[FV_HEADING_TARGET_Y] = r[MR_FIELD_OBJ_Y + 1 + tgt];                        // 5232 / 52DD / 5375
  r[FV_MOVE_TARGET_OBJ] = (uint8_t)tgt; r[FV_MOVE_TARGET_OBJ + 1] = (uint8_t)(tgt >> 8);   // 5237 STX $E9 -- 16-bit
  r[FV_HEADING_FROM_X] = r[MR_FIELD_OBJ_X + 1 + idx];                        // 523B / 52E6 / 537E
  r[FV_HEADING_FROM_Y] = r[MR_FIELD_OBJ_Y + 1 + idx];                        // 5240 / 52EB / 5383
  // Adjacency is wrap-exact on each axis (CMP / INC A / CMP / DEC A DEC A / CMP, 8-bit), not a signed |d| <= 1.
  int sy = r[MR_FIELD_OBJ_Y + 1 + idx], sx = r[MR_FIELD_OBJ_X + 1 + idx];
  int yAdj = (sy == r[FV_HEADING_TARGET_Y]) || (((sy + 1) & 0xFF) == r[FV_HEADING_TARGET_Y]) ||
             (((sy - 1) & 0xFF) == r[FV_HEADING_TARGET_Y]);        // 5245-5252 / 52F0-52FD / 5388-5395
  int xAdj = (sx == r[FV_HEADING_TARGET_X]) || (((sx + 1) & 0xFF) == r[FV_HEADING_TARGET_X]) ||
             (((sx - 1) & 0xFF) == r[FV_HEADING_TARGET_X]);        // 5254-5263 / 5301-530E / 5399-53A6
  if (yAdj && xAdj) {
    // BIT #02: bit 1 of $1C81 selects C0/30B3 (ops 0x97/0xA1 test bit 0 and select C0/305D).
    if ((r[FV_OBJ_SNAP_FLAGS + idx] & 2) && CtVmMoveSnap30B3(r, idx)) {   // 526A/526E, 5316/5319, 53AE/53B1
      if (anim) ctMoveStepAnim5614(r, idx);           // 527B / 53C4 -- $1A80 is not cleared
      h->ip = ip; h->carry = 0; h->ok = 1; return;    // 527E / 5323 / 53C7
    }
    if (legged) r[FV_OBJ_LEG_ARMED + idx] = 0x00;               // 53B8
    if (anim) moveArriveAnim(r, idx);                 // 5273 / 53BB
    h->ip = (ip + adv) & 0xFFFF; h->carry = 1; h->ok = 1; return;   // 5276 / 531E / 53BE
  }
  int ee = CtMoveDirAngle(r, rom);                    // 5281 / 5326 / 53CA JSR C0/ABA2
  r[FV_HEADING] = (uint8_t)ee;
  if (anim) r[FV_OBJ_FACING + idx] = MR(0xF700 + (ee & 0xFF));          // 528B/5290 / 53D4/53D9
  if (CtCollisionActorMovable(r, idx)) {              // 5293 / 5329 / 53DC JSR C0/5B95
    ee = (ee + 0x30) & 0xFF; r[FV_HEADING] = (uint8_t)ee;             // 5298-529D / 532E / 53E1
    if (anim) r[FV_OBJ_FACING + idx] = MR(0xF700 + (ee & 0xFF));        // 52A0/52A5 -- the second write
  }
  // The ticket: the legged pair takes the script byte at ip+2, the others $1000; $7F0B00 always gets the same
  // byte as $1A01.
  int tk = legged ? script[(ip + 2) & 0xFFFF] : r[FV_OBJ_SCHED_PERIOD + idx];   // 52AA / 5337 / 53F4
  r[FV_OBJ_STEP_TICKET + idx] = (uint8_t)tk;                      // 52AD / 533A / 53FA
  r[FV_OBJ_STEP_FREE + idx] = (uint8_t)tk;                     // 52B0 / 533D / 53FD
  if (legged) r[FV_OBJ_LEG_ARMED + idx] = (uint8_t)(r[FV_OBJ_LEG_ARMED + idx] + 1);   // 5401 INC $1A80,X
  r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);        // 52B4 / 5341 / 5404 STY $C7
  CtBuildVelocityPriority(r, rom, idx);               // 52B6 / 5343 / 5406 JSR C0/ACFD
  if (anim) ctMoveStepAnim5614(r, idx);               // 52B9 / 5409 JSR C0/5614
  h->ip = ip; h->carry = 0; h->ok = 1;                // 52BC / 5346 / 540C LDX $C7 / CLC
}

// The mover family, C0/4E73-5534 and the chase wrappers C0/3546 / 354F: 0x92 / 0x9C / 0x9D along a heading, 0x94 / 0x95 /
// 0x98 / 0x99 / 0x9E / 0x9F / 0x8F / 0xB5 / 0xB6 toward an object, 0x96 / 0x97 / 0x9A / 0xA0 / 0xA1 toward a tile. One body
// for the graded runner and the live VM (F11; ct_vm_mover.c moveOp). They park on their own byte: the position is C0/A810's,
// later in the frame. Returns 0 if the op is not one of them. field_moveto_reaim_and_snap.md, live_vm_op_gaps.md.
int CtVmMoverFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 0; h.ok = 1;
  (void)romLen;
  switch (op) {
      case FOP_WALK_HEADING: {
        // C0/4E73: move along a fixed heading for a duration. Three bytes (heading, duration). It aims once (op 0x96
        // re-aims each visit) and runs the clock down, with $1A80,X as its progress flag. It parks on the op; only
        // the arrival visit consumes the bytes.
        if (r[FV_OBJ_LEG_ARMED + idx] != 0) {                       // 4E75 LDA $1A80,X / 4E78 BEQ ->4E8E
          if (r[FV_OBJ_STEP_TICKET + idx] != 0) {                     // 4E7A LDA $1A01,X / 4E7D BEQ ->4E82
            h.ip = ip; h.carry = 0; h.ok = 1; break;      // 4E7F TYX / 4E80 CLC -- ticket still running
          }
          r[FV_OBJ_LEG_ARMED + idx] = 0x00;                         // 4E82 STZ $1A80,X -- the leg is over
          moveArriveAnim(r, idx);                         // 4E85 JSR C0/568B
          h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // 4E88 TYX/INX x3 / 4E8C SEC
        }
        // 4E8E: start. The heading comes from the operand as is (no C0/ABA2).
        int ee = script[(ip + 1) & 0xFFFF];        // 4E8E TYX/INX / 4E90 LDA $7F2001,X
        // 4E94 REP #20 makes 4E99 STA $EE 16-bit ($01EE and $01EF), the high byte cleared by 4E96 AND #00FF.
        r[FV_HEADING] = (uint8_t)ee; r[FV_HEADING + 1] = 0x00;  // 4E99 STA $EE -- DP = $0100, so $01EE
        r[FV_OBJ_FACING + idx] = MR(0xF700 + (ee & 0xFF));      // 4E9E LDA $F700,X / 4EA3 STA $1600,X
        r[FV_OBJ_STEP_FREE + idx] = 0x80;                          // 4EA6 LDA #80 / 4EA8 STA $7F0B00,X --
                                                          //   a literal here; op 0x96 mirrors $1000
        r[FV_OBJ_STEP_TICKET + idx] = script[(ip + 2) & 0xFFFF];   // 4EAF operand 2 = duration -> ticket
        r[FV_OBJ_LEG_ARMED + idx] = (uint8_t)(r[FV_OBJ_LEG_ARMED + idx] + 1);     // 4EB8 INC $1A80,X -- an increment,
                                                          //   8-bit (M still set from 4E9C SEP #20)
        // 4EBB STY $C7 spills the IP (C0/ACFD clobbers Y) and 4EC3 LDX $C7 reloads it; 16-bit: $01C7 and $01C8.
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);
        CtBuildVelocityPriority(r, rom, idx);               // 4EBD JSR C0/ACFD (reads $01EE itself)
        ctMoveStepAnim5614(r, idx);                       // 4EC0 JSR C0/5614
        h.ip = ip; h.carry = 0; h.ok = 1; break;          // 4EC3 LDX $C7 / 4EC5 CLC -- park and yield
      }
      case FOP_MOVE_HEADING: {
        // C0/4EC7: move along a heading without turning. Three bytes; op 0x92's twin ($1A80 progress flag, $1A01
        // ticket, park on the op, three arms) minus three things: no LDA $F700,X / STA $1600,X (the facing is kept),
        // no JSR C0/5614 after the velocity build (the animation is kept), and no JSR C0/568B on arrival (4ED6 only
        // clears the flag). A pure translation; the script owns the animation.
        if (r[FV_OBJ_LEG_ARMED + idx] != 0) {                        // 4EC9 / 4ECC BEQ ->4EDF
          if (r[FV_OBJ_STEP_TICKET + idx] != 0) {                      // 4ECE / 4ED1 BEQ ->4ED6
            h.ip = ip; h.carry = 0; h.ok = 1; break;       // 4ED3 TYX / CLC -- ticket still running
          }
          r[FV_OBJ_LEG_ARMED + idx] = 0x00;                          // 4ED6 STZ $1A80,X -- and nothing else
          h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // 4ED9 TYX/INX x3 / SEC
        }
        int ee = script[(ip + 1) & 0xFFFF];         // 4EE1
        r[FV_HEADING] = (uint8_t)ee; r[FV_HEADING + 1] = 0x00;  // 4EEA STA $EE -- 16-bit, so $01EF zeroed
        r[FV_OBJ_STEP_TICKET + idx] = script[(ip + 2) & 0xFFFF];// 4EEF / 4EF5 the ticket
        r[FV_OBJ_STEP_FREE + idx] = 0x80;                           // 4EFA STA $7F0B00,X -- a literal, as 0x92
        r[FV_OBJ_LEG_ARMED + idx] = (uint8_t)(r[FV_OBJ_LEG_ARMED + idx] + 1);  // 4EFE INC $1A80,X -- increment, not set
        // 4F01 STY $C7 with Y = the op's own IP (the handler walks operands with TYX/INX), so 4F06 LDX $C7 parks here.
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);
        CtBuildVelocityPriority(r, rom, idx);              // 4F03 JSR C0/ACFD (reads $01EE itself)
        h.ip = ip; h.carry = 0; h.ok = 1; break;           // 4F08 CLC -- the arm visit parks too
      }
      case FOP_MOVE_HEADING_LOCAL: {
        // C0/4F0A -- op 0x92 with both operands read through the scene-var array and the anim layer
        // removed: no `JSR C0/568B` on the drain arm (4F19 is `9E 80 1A BB ...` where 0x92 has
        // `9E 80 1A 20 8B 56`), no $1600 write, and no `JSR C0/5614`.
        if (r[FV_OBJ_LEG_ARMED + idx] != 0) {                       // 4F0C / 4F0F BEQ ->4F22
          if (r[FV_OBJ_STEP_TICKET + idx] != 0) { h.ip = ip; h.carry = 0; h.ok = 1; break; }   // 4F14 / 4F16
          r[FV_OBJ_LEG_ARMED + idx] = 0x00;                         // 4F19 STZ $1A80,X -- and no 568B
          h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // 4F1C TYX / INX x3
        }
        // The heading load is 16-bit (4F2F) and the duration load 8-bit (4F46; SEP #20 at 4F44 between them). The
        // heading's AND #00FF drops the high half, so STA $EE zeroes $01EF.
        int ee = r[FV_LOCAL_VARS + ((script[(ip + 1) & 0xFFFF] * 2) & 0xFFFF)];   // 4F2D / 4F2F
        r[FV_HEADING] = (uint8_t)ee; r[FV_HEADING + 1] = 0x00;  // 4F36 STA $EE (16-bit)
        r[FV_OBJ_STEP_TICKET + idx] = r[FV_LOCAL_VARS + ((script[(ip + 2) & 0xFFFF] * 2) & 0xFFFF)];  // 4F46/4F4C
        r[FV_OBJ_STEP_FREE + idx] = 0x80;                          // 4F4F/4F51 -- a literal, like 0x92's
        r[FV_OBJ_LEG_ARMED + idx] = (uint8_t)(r[FV_OBJ_LEG_ARMED + idx] + 1); // 4F55 INC $1A80,X (8-bit)
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);   // 4F58 STY $C7
        CtBuildVelocityPriority(r, rom, idx);             // 4F5A JSR C0/ACFD -- reads $01EE itself
        h.ip = ip; h.carry = 0; h.ok = 1; break;          // 4F5D LDX $C7 -- no 5614, no $1600
      }
      case FOP_WALK_TO_OBJ: case FOP_WALK_TO_PARTY: case FOP_MOVE_TO_OBJ: case FOP_MOVE_TO_PARTY: case FOP_WALK_TO_OBJ_TIMED:
      case FOP_WALK_TO_PARTY_TIMED: {
        // C0/5215 / 5410 (0x94/0x95), C0/52C0 / 54F5 (0x9E/0x9F) and C0/534A / 550E (0x98/0x99).
        // The odd member of each pair resolves its operand through the party-slot table -- three
        // inserted bytes, `B5 97 AA` (LDA $97,X / TAX) -- and everything downstream is shared.
        int legged = (op == FOP_WALK_TO_OBJ_TIMED || op == FOP_WALK_TO_PARTY_TIMED);
        int anim   = (op == FOP_WALK_TO_OBJ || op == FOP_WALK_TO_PARTY || op == FOP_WALK_TO_OBJ_TIMED ||
            op == FOP_WALK_TO_PARTY_TIMED);
        int viaSlot = (op == FOP_WALK_TO_PARTY || op == FOP_MOVE_TO_PARTY || op == FOP_WALK_TO_PARTY_TIMED);
        ctVmMoveActorOp(r, rom, script, idx, ip, viaSlot, anim, legged, legged ? 3 : 2, &h);
        break;
      }
      case FOP_WALK_TO_PARTY_OR_VIEW: {
        // C0/5429: move toward a party member until adjacent or well inside the camera window. Two bytes. No $1C81
        // test and no snap call (neither 89 01 / C0/305D nor 89 02 / C0/30B3 occurs in 5429-54F4); instead it runs
        // op 0x28's box test on the same halved camera bytes.
        if (r[FV_OBJ_STEP_TICKET + idx] != 0) { h.ip = ip; h.carry = 0; h.ok = 1; break; }   // 542B / 5430
        int tgt = ctVmPartySlotTarget(r, script[(ip + 1) & 0xFFFF]);      // 543C LDA $97,X
        if (r[FV_OBJ_STATE + tgt] & 0x80) {                     // 543F / 5442 BMI ->54A8
          // 5442 BMI ->54A8 skips 54A6 LDX $6D, leaving X = the target, but C0/568B starts with LDX $6D and acts on
          // self anyway.
          moveArriveAnim(r, idx);                         // 54A8 JSR C0/568B -- self, via its own LDX
          h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // 54AB TYX / INX INX
        }
        r[FV_HEADING_TARGET_X] = r[MR_FIELD_OBJ_X + 1 + tgt];                      // 5444 / 5447
        r[FV_HEADING_TARGET_Y] = r[MR_FIELD_OBJ_Y + 1 + tgt];                      // 5449 / 544C
        // 544E STX $E9 is written although this op never calls C0/30B3.
        r[FV_MOVE_TARGET_OBJ] = (uint8_t)tgt; r[FV_MOVE_TARGET_OBJ + 1] = (uint8_t)(tgt >> 8);
        r[FV_HEADING_FROM_X] = r[MR_FIELD_OBJ_X + 1 + idx];                      // 5452 / 5455
        r[FV_HEADING_FROM_Y] = r[MR_FIELD_OBJ_Y + 1 + idx];                      // 5457 / 545A
        int sy = r[MR_FIELD_OBJ_Y + 1 + idx], sx2 = r[MR_FIELD_OBJ_X + 1 + idx];
        int yAdj = (sy == r[FV_HEADING_TARGET_Y]) || (((sy + 1) & 0xFF) == r[FV_HEADING_TARGET_Y]) ||
                   (((sy - 1) & 0xFF) == r[FV_HEADING_TARGET_Y]);      // 545C-546F
        int xAdj = (sx2 == r[FV_HEADING_TARGET_X]) || (((sx2 + 1) & 0xFF) == r[FV_HEADING_TARGET_X]) ||
                   (((sx2 - 1) & 0xFF) == r[FV_HEADING_TARGET_X]);     // 5471-547A
        if (yAdj && xAdj) {
          moveArriveAnim(r, idx);                         // 54A6 LDX $6D / 54A8 -- self
          h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
        }
        // Not adjacent: the camera-window test. These two writes happen on both remaining arms; on the step arm
        // C0/ACFD overwrites them.
        r[TMP_VIEW_LEFT] = (uint8_t)(r[FR_CAM_LEFT] >> 1);     // 547C LDA $1D0A (8-bit) / 547F LSR / 5480
        r[TMP_VIEW_TOP] = (uint8_t)(r[FR_CAM_TOP] >> 1);      // 5482 / 5485 / 5486
        int dx = (r[FV_HEADING_FROM_X] - r[TMP_VIEW_LEFT]) & 0xFF;
        int dy = (r[FV_HEADING_FROM_Y] - r[TMP_VIEW_TOP]) & 0xFF;
        if (dx >= 0x02 && dx <= 0x0D && dy >= 0x02 && dy <= 0x0C) {   // the same asymmetric box op
          moveArriveAnim(r, idx);                         // 0x28 uses -- 548D..54A4 all -> 54B6
          h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
        }
        int ee = CtMoveDirAngle(r, rom);                  // 54B6 JSR C0/ABA2
        r[FV_HEADING] = (uint8_t)ee;
        r[FV_OBJ_FACING + idx] = MR(0xF700 + (ee & 0xFF));      // 54C0 / 54C5
        if (CtCollisionActorMovable(r, idx)) {            // 54C8 JSR C0/5B95
          ee = (ee + 0x30) & 0xFF; r[FV_HEADING] = (uint8_t)ee;          // 54CD-54D2
          r[FV_OBJ_FACING + idx] = MR(0xF700 + (ee & 0xFF));               // 54D5 / 54DA
        }
        r[FV_OBJ_STEP_TICKET + idx] = r[FV_OBJ_SCHED_PERIOD + idx];                // 54DF / 54E2
        r[FV_OBJ_STEP_FREE + idx] = r[FV_OBJ_SCHED_PERIOD + idx];               // 54E5
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);     // 54E9 STY $C7
        CtBuildVelocityPriority(r, rom, idx);             // 54EB JSR C0/ACFD
        ctMoveStepAnim5614(r, idx);                       // 54EE JSR C0/5614
        h.ip = ip; h.carry = 0; h.ok = 1; break;          // 54F1 LDX $C7
      }
      case FOP_WALK_TO_TILE: case FOP_WALK_TO_TILE_LOCAL: {
        // C0/4F61: move to an absolute tile. Park-on-op: it consumes its three bytes only on the visit that declares
        // arrival. C0/5084 (op 0x97) is the same routine with each operand read from the scene-var array $7F0200 (stride
        // 2); from 50B9 on its bytes equal op 0x96's from 4F7A. field_moveto_reaim_and_snap.md.
        if (r[FV_OBJ_STEP_TICKET + idx] != 0) {                       // 4F63 LDA $1A01,X / 4F66 BEQ ->4F6B
          h.ip = ip; h.carry = 0; h.ok = 1; break;        // 4F68 TYX / CLC: mid-step, yield
        }
        int t1 = script[(ip + 1) & 0xFFFF];        // 4F6D operand 1 = target tile X
        int t2 = script[(ip + 2) & 0xFFFF];        // 4F74 operand 2 = target tile Y
        if (op == FOP_WALK_TO_TILE_LOCAL) {               // 5099/509D and 50AF/50B3
          t1 = r[FV_LOCAL_VARS + ((t1 * 2) & 0xFFFF)];
          t2 = r[FV_LOCAL_VARS + ((t2 * 2) & 0xFFFF)];
        }
        // 4F71/4F78/4F7F/4F84 stage the four bytes C0/ABA2 reads ($01F0-$01F3).
        r[FV_HEADING_TARGET_X] = (uint8_t)t1; r[FV_HEADING_TARGET_Y] = (uint8_t)t2;
        r[FV_HEADING_FROM_X] = r[MR_FIELD_OBJ_X + 1 + idx]; r[FV_HEADING_FROM_Y] = r[MR_FIELD_OBJ_Y + 1 + idx];
        if (r[MR_FIELD_OBJ_Y + 1 + idx] == t2 && r[MR_FIELD_OBJ_X + 1 + idx] == t1) {          // 4F86/4F88 then 4F8A/4F8C
          // Arrived. $1C81,X bit 0 is the snap-to-centre opt-in (set by op 0x0E, default 0); C0/305D returns SEC only
          // when it had to move.
          if ((r[FV_OBJ_SNAP_FLAGS + idx] & 1) && ctArriveSnap305D(r, idx)) {     // 4F90/4F93 BIT #01 / 4F97 JSR
            ctMoveStepAnim5614(r, idx);                   // 4FA5 -- the snap is a step, so re-select
            h.ip = ip; h.carry = 0; h.ok = 1; break;      // 4FA8 TYX / CLC: still parked
          }
          moveArriveAnim(r, idx);                         // 4F9C JSR C0/568B
          h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;      // 4F9F TYX/INX x3 / 4FA3 SEC
        }
        // 4FAB: not arrived: issue a fresh step (C0/ABA2 subtracts the staged bytes itself, unsigned).
        int ee = CtMoveDirAngle(r, rom);                  // 4FAB JSR C0/ABA2 -- writes $01EE
        r[FV_HEADING] = (uint8_t)ee;                          // ABB6/ABC7/... -- $EE is DP, so $01EE
        r[FV_OBJ_FACING + idx] = MR(0xF700 + (ee & 0xFF));      // 4FB5 LDA $F700,X / 4FBA STA $1600,X
        if (CtCollisionActorMovable(r, idx)) {            // 4FBD JSR C0/5B95 / 4FC0 BCC ->4FD2
          ee = (ee + 0x30) & 0xFF;                        // 4FC2-4FC5: the +$30 sidestep
          r[FV_HEADING] = (uint8_t)ee;                        // 4FC7
          r[FV_OBJ_FACING + idx] = MR(0xF700 + (ee & 0xFF));    // 4FCA/4FCF -- the facing is rewritten too
        }
        r[FV_OBJ_STEP_TICKET + idx] = r[FV_OBJ_SCHED_PERIOD + idx];                // 4FD4/4FD7 arm the ticket
        r[FV_OBJ_STEP_FREE + idx] = r[FV_OBJ_SCHED_PERIOD + idx];               // 4FDA mirror to $7F0B00
        // 4FDE STY $C7 spills the IP (C0/ACFD clobbers Y) for 4FE6 LDX $C7; 16-bit: $01C7 and $01C8.
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);
        CtBuildVelocityPriority(r, rom, idx);               // 4FE0 JSR C0/ACFD (reads $01EE itself)
        ctMoveStepAnim5614(r, idx);                       // 4FE3 JSR C0/5614
        h.ip = ip; h.carry = 0; h.ok = 1; break;          // 4FE6 LDX $C7 / 4FE8 CLC
      }
      case FOP_WALK_TO_TILE_TIMED: {
        // C0/4FEA: one aimed step toward an absolute tile, of the script's own length: op 0x96's body under op 0x92's
        // $1A80 head. Four bytes (tile X, tile Y, duration); no re-aim, the arrival is the leg's end or the tile itself.
        int there = 0;
        if (r[FV_OBJ_LEG_ARMED + idx] != 0) {             // 4FEC LDA $1A80,X / 4FEF BEQ ->4FF9
          if (r[FV_OBJ_STEP_TICKET + idx] != 0) { h.ip = ip; h.carry = 0; h.ok = 1; break; }   // 4FF1 / 4FF4 BEQ ->502A
          there = 1;
        } else {
          r[FV_HEADING_TARGET_X] = script[(ip + 1) & 0xFFFF];   // 4FFB / 4FFF
          r[FV_HEADING_TARGET_Y] = script[(ip + 2) & 0xFFFF];   // 5002 / 5006
          r[FV_HEADING_FROM_X] = r[MR_FIELD_OBJ_X + 1 + idx]; r[FV_HEADING_FROM_Y] = r[MR_FIELD_OBJ_Y + 1 + idx];   // 500A-5012
          there = r[FV_HEADING_FROM_Y] == r[FV_HEADING_TARGET_Y] && r[FV_HEADING_FROM_X] == r[FV_HEADING_TARGET_X];   // 5014 / 501A
          if (there && (r[FV_OBJ_SNAP_FLAGS + idx] & 1) && ctArriveSnap305D(r, idx)) {   // 501E BIT #01 / 5025
            ctMoveStepAnim5614(r, idx);                   // 5028 BCS ->5037: $1A80 stays 0, so the next visit tests again
            h.ip = ip; h.carry = 0; h.ok = 1; break;      // 503A TYX / CLC
          }
        }
        if (there) {
          r[FV_OBJ_LEG_ARMED + idx] = 0x00;               // 502A STZ $1A80,X
          moveArriveAnim(r, idx);                         // 502D JSR C0/568B
          h.ip = (ip + 4) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // 5030 TYX / INX x4 / SEC
        }
        int ee = CtMoveDirAngle(r, rom);                  // 503D JSR C0/ABA2
        r[FV_HEADING] = (uint8_t)ee;
        r[FV_OBJ_FACING + idx] = MR(0xF700 + (ee & 0xFF));      // 5047 / 504C
        if (CtCollisionActorMovable(r, idx)) {            // 504F JSR C0/5B95
          ee = (ee + 0x30) & 0xFF; r[FV_HEADING] = (uint8_t)ee;     // 5054-5059
          r[FV_OBJ_FACING + idx] = MR(0xF700 + (ee & 0xFF));    // 505C / 5061
        }
        r[FV_OBJ_STEP_TICKET + idx] = script[(ip + 3) & 0xFFFF];   // 5068 / 506E the duration
        r[FV_OBJ_STEP_FREE + idx] = script[(ip + 3) & 0xFFFF];     // 5071
        r[FV_OBJ_LEG_ARMED + idx] = (uint8_t)(r[FV_OBJ_LEG_ARMED + idx] + 1);   // 5075 INC $1A80,X
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);   // 5078 STY $C7
        CtBuildVelocityPriority(r, rom, idx);             // 507A JSR C0/ACFD
        ctMoveStepAnim5614(r, idx);                       // 507D JSR C0/5614
        h.ip = ip; h.carry = 0; h.ok = 1; break;          // 5080 LDX $C7 / CLC
      }
      case FOP_MOVE_TO_TILE:                              // MOVE_TO_TILE (C0/5129) -- ctMoveStepA0
        h.ip = ctMoveStepA0(r, rom, script, idx, ip) ? ((ip + 3) & 0xFFFF) : ip;   // arrived -> IP+3 + continue
        h.carry = (h.ip != ip); h.ok = 1; break;          // arrived -> carry set; yield/issue -> clear
      case FOP_MOVE_TO_TILE_LOCAL: {
        // C0/5191: op 0x97 without the anim/facing layer. 51F1 JSR C0/ABA2 is followed directly by 51F4 JSR C0/5B95
        // (no F700 lookup, no STA $1600,X), so the collision test uses the old facing, the +$30 nudge writes only
        // $01EE, the arrival has no JSR C0/568B, and nothing calls C0/5614. Otherwise op 0x97's three-byte
        // park-on-op shape.
        if (r[FV_OBJ_STEP_TICKET + idx] != 0) { h.ip = ip; h.carry = 0; h.ok = 1; break; }   // 5193/5196/5198
        int t1 = r[FV_LOCAL_VARS + ((script[(ip + 1) & 0xFFFF] * 2) & 0xFFFF)]; // 51AA / 51AE
        int t2 = r[FV_LOCAL_VARS + ((script[(ip + 2) & 0xFFFF] * 2) & 0xFFFF)]; // 51C0 / 51C4
        r[FV_HEADING_TARGET_X] = (uint8_t)t1; r[FV_HEADING_TARGET_Y] = (uint8_t)t2;
        r[FV_HEADING_FROM_X] = r[MR_FIELD_OBJ_X + 1 + idx]; r[FV_HEADING_FROM_Y] = r[MR_FIELD_OBJ_Y + 1 + idx];                // 51C8 / 51CD
        if (r[MR_FIELD_OBJ_Y + 1 + idx] == t2 && r[MR_FIELD_OBJ_X + 1 + idx] == t1) {                    // 51D4 / 51DA
          if ((r[FV_OBJ_SNAP_FLAGS + idx] & 1) && ctArriveSnap305D(r, idx)) {               // 51DF BIT #01 / 51E3
            h.ip = ip; h.carry = 0; h.ok = 1; break;                             // 51EE -- no 5614
          }
          h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;                // 51E8 -- no 568B
        }
        int ee = CtMoveDirAngle(r, rom);                  // 51F1 JSR C0/ABA2
        r[FV_HEADING] = (uint8_t)ee;
        if (CtCollisionActorMovable(r, idx)) {            // 51F4 -- against the old facing
          ee = (ee + 0x30) & 0xFF; r[FV_HEADING] = (uint8_t)ee;   // 51F9-51FE -- and no F700 write
        }
        r[FV_OBJ_STEP_TICKET + idx] = r[FV_OBJ_SCHED_PERIOD + idx];                // 5202 / 5205
        r[FV_OBJ_STEP_FREE + idx] = r[FV_OBJ_SCHED_PERIOD + idx];               // 5208
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);   // 520C STY $C7 (16-bit)
        CtBuildVelocityPriority(r, rom, idx);             // 520E JSR C0/ACFD
        h.ip = ip; h.carry = 0; h.ok = 1; break;          // 5211 LDX $C7 -- no 5614
      }
      case FOP_FOLLOW_OBJ: case FOP_FOLLOW_PARTY: {
        // C0/3546 (0xB5) and C0/354F (0xB6): perpetual wrappers around op 0x94 / op 0x95 (JSR C0/5215 / C0/5410): STY
        // $E3 (16-bit) / LDX $E3 discards the inner handler's IP, but its writes stand. 0xB5 always yields (CLC); 0xB6
        // passes the inner carry through. field_moveto_reaim_and_snap.md.
        PUT16(r, TMP_WRAPPER_IP, ip);                                 // 3546 / 354F STY $E3
        ctVmMoveActorOp(r, rom, script, idx, ip, op == FOP_FOLLOW_PARTY, 1, 0, 2, &h);  // 3548 / 3551 JSR
        h.ip = ip;                                                    // 354B / 3554 LDX $E3
        if (op == FOP_FOLLOW_OBJ) h.carry = 0;                        // 354D CLC -- 0xB6 has none
        h.ok = 1; break;
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// The facing family: ten ops sharing the tail C0/554B-5556 (LDX $6D / STA $1600,X / STZ $1601,X / TYX / INX / CLC):
// 0x0F/0x17/0x1B/0x1D (C0/5535-5541), 0xA6 (5545), 0xA7 (5557), 0x1E/0x1F/0x25/0x26 (556C-5593, another object).
// The tail zeroes the walk-anim timer $1601,X. `*outTgt` = the X index written; returns 1 if `script[ip]` is in it.
// Shared with the live VM. field_tick.md.
int CtVmFacingFamily(uint8_t* r, const uint8_t* script, int ip, int idx, int* outIp, int* outTgt) {
  int op = script[ip & 0xFFFF], tgt = idx, f, len;
  switch (op) {
    case FOP_FACE_UP: case FOP_FACE_DOWN: case FOP_FACE_LEFT: case FOP_FACE_RIGHT:  // 5535 A9 00 80 14 | 5539 A9 01 80 10 | ...
      f = (op == FOP_FACE_UP) ? 0 : (op == FOP_FACE_DOWN) ? 1 : (op == FOP_FACE_LEFT) ? 2 : 3; len = 1; break;  // Y never moves: one byte
    case FOP_SET_FACING:                                           // 5545 INY / TYX / 5547 LDA $7F2001,X
      f = script[(ip + 1) & 0xFFFF]; len = 2; break;
    case FOP_SET_FACING_LOCAL: {                                   // 5557 INY / TYX / LDA $7F2001,X
      int v = script[(ip + 1) & 0xFFFF];                           // 555D REP #20 / AND #00FF / ASL A / TAX
      f = r[FV_LOCAL_VARS + ((v * 2) & 0xFFFF)]; len = 2; break; }       // 5566 LDA $7F0200,X (8-bit again at 554B)
    case FOP_OBJECT_FACE_UP: case FOP_OBJECT_FACE_DOWN: case FOP_OBJECT_FACE_LEFT: case FOP_OBJECT_FACE_RIGHT:  // 5570 LDA $7F2001,X / TAX -- then 554D, not 554B:
      tgt = script[(ip + 1) & 0xFFFF];                             //   `LDX $6D` is skipped, X stays the operand
      f = (op == FOP_OBJECT_FACE_UP) ? 0 : (op == FOP_OBJECT_FACE_DOWN) ? 1 : (op == FOP_OBJECT_FACE_LEFT) ? 2 : 3; len = 2; break;
    default: return 0;
  }
  r[FV_OBJ_FACING + tgt] = (uint8_t)f;                                    // 554D STA $1600,X
  r[FV_OBJ_ANIM_TIMER + tgt] = 0x00;                                          // 5550 STZ $1601,X
  *outIp = (ip + len) & 0xFFFF; *outTgt = tgt;                     // 5553 TYX / INX / CLC / RTS
  return 1;
}

// Op 0x7A, C0/4D06: the jump toward a tile (the arc in $1B80/$1B81, integrated by C0/AAC7). Shared with the live VM
// (ct_vm.c step()). `script` + `ip` as CtVmPokeFamily; `idx` = the object's X. Returns 1 (the IP and carry in *out).
int CtVmOp7A(uint8_t* r, const uint8_t* rom, const uint8_t* script, int ip, int idx, CtHRet* out) {
  CtHRet h = { ip, 1, 0 };
  switch (script[ip]) {
    case FOP_LEAP_TO_TILE: {
      // Four bytes: target tile X, tile Y, and a fallback ticket / scale. Three arms on $1A80,X: armed with the ticket
      // running (ip, CLC), armed and drained (clear $1A80 / $1B80, ip+4, SEC), not armed (arm: C0/ABA2, C0/AC69, the
      // leg's ticks by $4204/$4206; park). All arms adjust $1980 (4D97, 4DEA, 4E11). field_tick.md.
      if (r[FV_OBJ_LEG_ARMED + idx] != 0) {                        // 4D08
        if (r[FV_OBJ_STEP_TICKET + idx] != 0) { h.ip = ip; h.carry = 0; h.ok = 1; break; }   // 4D10 -> 4D12
        r[FV_OBJ_LEG_ARMED + idx] = 0x00;                          // 4D15 STZ $1A80,X
        r[FV_OBJ_ARC_ARMED + idx] = 0x00;                          // 4D18 STZ $1B80,X
        h.ip = (ip + 4) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // 4D1B TYX/INX x4/SEC
      }
      r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);    // 4D22 STY $C7 (Y = the opcode IP)
      r[FV_HEADING_TARGET_X] = script[((ip + 1) & 0xFFFF)];      // 4D26 / 4D2A -- target tile X
      r[FV_HEADING_TARGET_Y] = script[((ip + 2) & 0xFFFF)];      // 4D2D / 4D31 -- target tile Y
      int o3 = script[((ip + 3) & 0xFFFF)];
      r[TMP_ARC_GRAVITY] = (uint8_t)o3;                  // 4D34 / 4D38 STA $C1
      r[FV_HEADING_FROM_X] = r[MR_FIELD_OBJ_X + 1 + idx];                       // 4D3C / 4D3F -- this object's tile X
      r[FV_HEADING_FROM_Y] = r[MR_FIELD_OBJ_Y + 1 + idx];                       // 4D41 / 4D44 -- ...and tile Y
      CtMoveDirAngle(r, rom);                            // 4D46 JSR C0/ABA2 -- writes $01EE itself
      ctMoveVelAC69(r, rom, idx);                        // 4D4B JSR C0/AC69
      int tick;
      int dx = (r[FV_HEADING_TARGET_X] - r[FV_HEADING_FROM_X]) & 0xFF, vx = r[FV_OBJ_VEL_X + idx];   // 4D4E-4D51 / 4D64
      int dy = (r[FV_HEADING_TARGET_Y] - r[FV_HEADING_FROM_Y]) & 0xFF, vy = r[FV_OBJ_VEL_Y + idx];   // 4DA1-4DA4 / 4DB7
      if (dx != 0 && vx != 0) {
        int a = (r[FV_HEADING_TARGET_X] < r[FV_HEADING_FROM_X]) ? ((-dx) & 0xFF) : dx;   // 4D55 BCS -- the borrow, not bit 7
        int b = (vx & 0x80) ? ((-vx) & 0xFF) : vx;       // 4D69-4D6D
        tick = ((a << 8) / b) & 0xFF;                    // 4D5F $4204 / 4D6E $4206 / 4D79 $4214
      } else if (dy != 0 && vy != 0) {
        int a = (r[FV_HEADING_TARGET_Y] < r[FV_HEADING_FROM_Y]) ? ((-dy) & 0xFF) : dy;   // 4DA8 BCS
        int b = (vy & 0x80) ? ((-vy) & 0xFF) : vy;       // 4DBC-4DC0
        tick = ((a << 8) / b) & 0xFF;                    // 4DB2 / 4DC1 / 4DCC
      } else {
        tick = o3;                                       // 4DF4 LDA $C1 -- the literal fallback
      }
      r[FV_OBJ_STEP_TICKET + idx] = (uint8_t)tick;                   // 4D7C / 4DCF / 4DF6
      r[FV_OBJ_ARC_GRAVITY + idx] = (uint8_t)o3;                     // 4D87 / 4DDA / 4E01
      // The multiplier and the divider share $4216: after STA $4202 / STA $4203 it holds the 16-bit product. LSR A /
      // EOR #FFFF / INC A negates the halved product, and the 16-bit ADC folds it into $1980/$1981.
      int prod = (tick * o3) & 0xFFFF;                   // 4D7F/4D84 -> $4216
      int adj = (-(prod >> 1)) & 0xFFFF;                 // 4D91-4D95
      int v16 = ((r[FV_OBJ_VEL_Y + idx] | (r[FV_OBJ_VEL_Y + 1 + idx] << 8)) + adj) & 0xFFFF;   // 4D97 ADC $1980,X
      r[FV_OBJ_VEL_Y + idx] = (uint8_t)v16; r[FV_OBJ_VEL_Y + 1 + idx] = (uint8_t)(v16 >> 8);
      r[FV_OBJ_LEG_ARMED + idx] = 0x01;                            // 4E1B
      r[FV_OBJ_ARC_ARMED + idx] = 0x01;                            // 4E1E
      h.ip = ip; h.carry = 0; h.ok = 1; break;           // 4E21 LDX $C7 / CLC -- park on the arm
    }
    default: return 0;
  }
  *out = h;
  return 1;
}

// 0xA8 / 0xA9 (C0/55A0 / C0/5605) -- turn to face another object (by offset / by party slot). One body for the graded
// runner and the live VM (F11); ct_vm.c mirrors the C facing from $1600,X (vmFaceToOp). field_party_slot_table.md.
int CtVmFaceToFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)romLen;
  switch (op) {
      case FOP_FACE_OBJ: case FOP_FACE_PARTY: {
        // C0/55A0 (0xA8, an object index) and C0/5605 (0xA9, a party slot by 560E LDA $97,X, then BRL ->55A9): turn to
        // face another object. Two bytes each. 0xA9 does not test the slot for empty ($80 is used as an index). An
        // inactive target exits SEC at 5603, the turn CLC at 55FE. field_party_slot_table.md.
        int tgt;
        if (op == FOP_FACE_OBJ) tgt = script[((ip + 1) & 0xFFFF)];  // 55A4 / 55A8 TAX
        else            tgt = r[(FV_PARTY_LEAD + script[((ip + 1) & 0xFFFF)]) & 0x1FFFF];   // 560E
        if (r[FV_OBJ_STATE + tgt] & 0x80) {                                  // 55A9 / 55AC BMI ->5600
          h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;      // 5600 TYX / INX / INX / SEC
        }
        r[FV_HEADING_TARGET_X] = r[MR_FIELD_OBJ_X + 1 + tgt];                                   // 55AE the target's tile X
        r[FV_HEADING_TARGET_Y] = r[MR_FIELD_OBJ_Y + 1 + tgt];                                   // 55B3 ...and tile Y
        PUT16(r, TMP_FACE_TARGET, tgt);                                // 55B8 STX $D9 -- X is 16-bit
        r[FV_HEADING_FROM_X] = r[MR_FIELD_OBJ_X + 1 + idx];                                   // 55BC this object's tile X
        r[FV_HEADING_FROM_Y] = r[MR_FIELD_OBJ_Y + 1 + idx];                                   // 55C1 ...and tile Y
        // 55C6-55CE: when both tiles match, the routine re-stages the sub-tile positions and aims with those (self
        // into $F0/$F1 from $1800/$1880, target into $F2/$F3).
        if (r[FV_HEADING_FROM_Y] == r[FV_HEADING_TARGET_Y] && r[FV_HEADING_FROM_X] == r[FV_HEADING_TARGET_X]) {
          r[FV_HEADING_FROM_X] = r[MR_FIELD_OBJ_X + idx]; r[FV_HEADING_FROM_Y] = r[MR_FIELD_OBJ_Y + idx];    // 55D0 / 55D5
          r[FV_HEADING_TARGET_X] = r[MR_FIELD_OBJ_X + tgt]; r[FV_HEADING_TARGET_Y] = r[MR_FIELD_OBJ_Y + tgt];    // 55DC / 55E1
        }
        int ee = CtMoveDirAngle(r, rom);                               // 55E6 JSR C0/ABA2
        r[FV_OBJ_FACING + idx] = MR(0xF700 + (ee & 0xFF));                   // 55F0 / 55F5
        r[FV_OBJ_ANIM_TIMER + idx] = 0x00;                                        // 55F8 STZ $1601,X
        h.ip = (ip + 2) & 0xFFFF; h.carry = 0; h.ok = 1; break;        // 55FB TYX / INX / INX / CLC
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0x8B / 0x8C / 0x8D / 0x8E (C0/4B74, 4BC3, 4C27, 4C74) -- placement at a tile, at two locals' tile, at a raw pixel
// word, and the OAM priority byte. One body for the graded runner and the live VM (F11); ct_vm.c mirrors the C position
// and priority (vmPlaceOp).
int CtVmPlaceFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen;
  switch (op) {
      case FOP_PLACE_AT_TILE: {
        // C0/4B74: place at an absolute tile. Three bytes, always SEC. The sub-position literals are the engine's
        // placement convention: 4B81 LDA #80 / STA $1800,X (X = tile centre) and 4B93 LDA #FF / STA $1880,X (Y =
        // tile foot).
        int tx = script[((ip + 1) & 0xFFFF)];        // 4B74 INY / 4B76 LDA $7F2001,X
        r[MR_FIELD_OBJ_X + 1 + idx] = (uint8_t)tx;                    // 4B7C
        r[TMP_PLACE_TILE] = (uint8_t)tx;                  // 4B7F STA $D9  -- DP = $0100
        r[MR_FIELD_OBJ_X + idx] = 0x80;                           // 4B83
        int ty = script[((ip + 2) & 0xFFFF)];        // 4B86 INY / 4B88 LDA $7F2001,X
        r[MR_FIELD_OBJ_Y + 1 + idx] = (uint8_t)ty;                    // 4B8E
        r[TMP_PLACE_TILE + 1] = (uint8_t)ty;              // 4B91 STA $DA
        r[MR_FIELD_OBJ_Y + idx] = 0xFF;                           // 4B95
        // 4B98 LDA $0F80,X / 4B9B BPL ->4BBF: bit 7 gates the priority block; clear = $0C00/$0C01 are left alone.
        if (r[FV_OBJ_PRIO_MODE + idx] & 0x80) {
          // 4B9D LDX $D9 is 16-bit (the runner's REP #10 at C0/5A9E stays in force), so it loads tileY*256 + tileX.
          ctVmTileAttr(r, idx, (tx | (ty << 8)) & 0xFFFF);   // 4B9F-4BBD, shared with op 0x8D
        }
        // 4BBF `TYX` with Y = ip+2 (both INYs ran) / 4BC0 INX / 4BC1 SEC.
        h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_PLACE_AT_TILE_LOCAL: {
        // C0/4BC3: op 0x8B's indirect twin: both operands index the scene-local array $7F0200 (stride 2; 4BCE ASL A is
        // 16-bit), with its own copy of the tile-attribute block (4C03-4C22: ctVmTileAttr). Three bytes, SEC. It does
        // not write $1800,X; $1880,X still gets $FF. field_op8c_place_from_vars.md.
        int vxi = script[((ip + 1) & 0xFFFF)];       // 4BC3 INY / 4BC5
        int tx = r[FV_LOCAL_VARS + ((vxi * 2) & 0xFFFF)];       // 4BCE ASL (16-bit) / 4BD2
        r[MR_FIELD_OBJ_X + 1 + idx] = (uint8_t)tx;                    // 4BD8
        r[TMP_PLACE_TILE] = (uint8_t)tx;                  // 4BDB STA $D9
        int vyi = script[((ip + 2) & 0xFFFF)];       // 4BDD INY / 4BDF
        int ty = r[FV_LOCAL_VARS + ((vyi * 2) & 0xFFFF)];       // 4BE8 ASL (16-bit) / 4BEC
        r[MR_FIELD_OBJ_Y + 1 + idx] = (uint8_t)ty;                    // 4BF2
        r[TMP_PLACE_TILE + 1] = (uint8_t)ty;              // 4BF5 STA $DA
        r[MR_FIELD_OBJ_Y + idx] = 0xFF;                           // 4BF7/4BF9 -- Y sub-position only
        if (r[FV_OBJ_PRIO_MODE + idx] & 0x80) {                     // 4BFC / 4BFF BPL ->4C23
          ctVmTileAttr(r, idx, (tx | (ty << 8)) & 0xFFFF);   // 4C01 LDX $D9 (16-bit) / 4C03-4C22
        }
        h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // 4C23 TYX / INX / SEC
      }
      case FOP_SET_SPRITE_PRIORITY: {
        // C0/4C74: set the priority / OAM-group byte $0F80,X. Two bytes; both arms end TYX / INX / SEC (4CB3, 4CD1):
        // ip+2, SEC. This writes the bit 7 that op 0x8B and C0/ACFD gate their tile-property blocks on. The operand is
        // stored as is, before the test.
        int v = script[((ip + 1) & 0xFFFF)];        // 4C74 INY / 4C75 TYX / 4C76 LDA $7F2001,X
        r[FV_OBJ_PRIO_MODE + idx] = (uint8_t)v;                    // 4C7C STA $0F80,X
        if (v & 0x80) {                                  // 4C7F `89 80` BIT #80 (immediate) / 4C81 BEQ ->4CB7
          // 4C83-4C8A builds the cell in the accumulator: LDA $1881,X (tile Y), XBA, then an 8-bit LDA $1801,X fills
          // the low byte and TAX moves all 16 bits: tileY*256 + tileX, unmasked.
          int cell = (r[MR_FIELD_OBJ_X + 1 + idx] | (r[MR_FIELD_OBJ_Y + 1 + idx] << 8)) & 0xFFFF;
          // Both reads are long,X, which crosses the bank boundary; r[] is one flat image.
          int a1 = ((r[FR_TILE_PROP1 + cell] & 0x40) >> 2) | 0x20;   // 4C8B/4C8F/4C91/4C92/4C93
          r[TMP_PLACE_PRIO_HIGH] = (uint8_t)a1;               // 4C95 STA $D9 -- DP = $0100
          int a2 = ((r[FR_TILE_PROP2 + cell] & 0x40) >> 2) | 0x20;   // 4C97..4C9F
          // Crossed, as in op 0x8B: the $7E7040 plane feeds $0C00 and $7E7000 feeds $0C01 (C0/ACFD assigns them the
          // other way).
          r[FV_OBJ_PRIO + idx] = (uint8_t)a2;                      // 4CA1 LDX $6D / 4CA3 STA $0C00,X
          r[FV_OBJ_PRIO + 1 + idx] = (uint8_t)a1;                      // 4CA6 LDA $D9 / 4CA8 STA $0C01,X
        } else {
          // 4CB7: fixed priority packed into the operand's nibbles, the law of C0/ADD7 (CtBuildVelocityPriority's
          // bit-7-clear arm).
          r[TMP_PRIO_MODE] = (uint8_t)v;                 // 4CB7 STA $D9 (A still holds the operand)
          r[FV_OBJ_PRIO + 1 + idx] = (uint8_t)(v & 0x30);         // 4CB9 AND #30 / 4CBB STA $0C01,X
          // 4CC0-4CC3: four 8-bit ASL A put bits 0-1 of the operand into bits 4-5.
          r[FV_OBJ_PRIO + idx] = (uint8_t)((v << 4) & 0x30);  // 4CC4 AND #30 / 4CC6 STA $0C00,X
        }
        // Both arms then clear the cached anim frame ($0F01 = $FF, the "no frame" marker C0/A8F5 also writes) and its
        // timer: 4CAB/4CAD + 4CB0, or 4CC9/4CCB + 4CCE.
        r[FV_OBJ_FRAME + idx] = 0xFF;
        r[FV_OBJ_ANIM_TIMER + idx] = 0x00;
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_PLACE_AT_POS: {
        // C0/4C27: place at an absolute pixel position. Five bytes; both coordinates are 16-bit reads (4C2B from ip+1 ->
        // 4C31 STA $1800,X; 4C37 from ip+3 -> 4C3D STA $1880,X): the low byte the sub-tile offset, the high byte the
        // tile. events.md.
        int px = script[((ip + 1) & 0xFFFF)] | (script[((ip + 2) & 0xFFFF)] << 8);
        r[MR_FIELD_OBJ_X + idx] = (uint8_t)px; r[MR_FIELD_OBJ_X + 1 + idx] = (uint8_t)(px >> 8);      // 4C31
        int py = script[((ip + 3) & 0xFFFF)] | (script[((ip + 4) & 0xFFFF)] << 8);
        r[MR_FIELD_OBJ_Y + idx] = (uint8_t)py; r[MR_FIELD_OBJ_Y + 1 + idx] = (uint8_t)(py >> 8);      // 4C3D
        // 4C42 LDA $0F80,X / BPL ->4C6F: the same bit-7 gate as op 0x8B, on the object's current tile (4C47-4C4E
        // LDA $1881,X / XBA / LDA $1801,X / TAX), the one just written.
        if (r[FV_OBJ_PRIO_MODE + idx] & 0x80)
          ctVmTileAttr(r, idx, (r[MR_FIELD_OBJ_X + 1 + idx] | (r[MR_FIELD_OBJ_Y + 1 + idx] << 8)) & 0xFFFF);
        // 4C6F `TYX` with Y = ip+3 (three INYs ran) / INX / INX / SEC.
        h.ip = (ip + 5) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      default: return 0;
  }
  *out = h;
  return 1;
}
