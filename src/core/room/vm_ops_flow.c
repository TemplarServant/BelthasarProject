// vm_ops_flow.c - the script's ops that decide what runs next: calls, jumps, tests, waits, the scheduler.
#include "field_ops.h"
#include "bank7f_ram.h"
#include "field_vm.h"   // the field's work-RAM bytes by name (P1)
#include "battle_ram.h"
#include "field_ram.h"
#include "menu_ram.h"
#include "lz.h"          // ct_lz_decompress = the ported JSL C3/0002 the object loader calls
#include "move_priv.h"

// ---- C0/3154: the player's touch redirect ----
// Op 0xB0's state-0 arm (304A-3054): C0/5B8D sets carry iff $01EB bit 7 is clear (the touch latch holds an object);
// C0/3154 is op 0x02's call arm on that object with priority and function slot fixed at 2. The tail C0/31B1 ($0154
// bit 1) is not ported. field_touch_preempt.md.
void CtVmTouchRedirect(uint8_t* r) {
  int t = r[FV_TOUCH_LATCH];                                   // 3154 LDX $EB -- the touched object
  // 3156 / 315B / 3160 -- the same three rejects op 0x02 uses, all `-> 31B0 RTS` doing nothing.
  if (r[FV_OBJ_CALL_BUSY + t] != 0) return;
  if (r[FV_OBJ_STATE + t] & 0x80) return;
  if (r[FV_OBJ_SCHED_PERIOD + t] & 0x80) return;
  int cur = r[FV_OBJ_LEVEL + t];                             // 3165
  if (cur < 3) return;                                 // 3168 CMP #03 / 316A BCC ->31AD: too urgent
                                                       //   already to be preempted to level 2
  // 316C-317E: the hardware multiply is a x128, so $7F0580 is indexed by (priority * 128 + object) --
  // the same per-level save array op 0x02 writes.
  int sav = FV_CALL_SAVE + ((cur * 128 + t) & 0xFFFF);
  r[sav]     = r[FV_OBJ_IP + t];                          // 3180 LDA $1180,X / 3185 STA $7F0580,X
  r[sav + 1] = r[FV_OBJ_IP + 1 + t];
  int ent = FV_SCRIPT_IMAGE + 1 + ((t * 16 + 4) & 0xFFFF);         // 3189 ASL A x4 / 3190 ADC #0004 = slot 2
  int fn  = r[ent] | (r[ent + 1] << 8);                // 3194 LDA $7F2001,X
  r[FV_OBJ_IP + t] = (uint8_t)fn;                         // 319A STA $1180,X -- the redirect
  r[FV_OBJ_IP + 1 + t] = (uint8_t)(fn >> 8);
  r[FV_OBJ_LEVEL + t] = 0x02;                                // 319F LDA #02 / 31A1 STA $1C00,X
  r[FV_OBJ_LEG_ARMED + t] = 0;                                   // 31A4
  r[FV_OBJ_STEP_TICKET + t] = 0;                                   // 31A7
  r[FV_OBJ_SCHED_COUNTDOWN + t] = 0;                                   // 31AA STZ $1001,X -- the scheduler delay, so
                                                       //   the preempted object runs on the very next
                                                       //   pass instead of waiting out its cadence
}

// The scratch of the calls to another object, ops 0x02-0x07.
enum {
  TMP_CALL_TARGET       = 0x01DB,   // word: the called object's index, the high byte cleared (C0/5FBE, 6086, 6122, 61AF `STA $DB`, then `STZ $DC`)
  TMP_CALL_TARGET_LEVEL = 0x01D9,   // the level the target runs at now (C0/5FD5, 609D, 6139, 61C1)
  TMP_CALL_OPERAND      = 0x01DD,   // the op's second operand: the level asked for in the high nibble, the function's number in the low one (C0/5FDD, 60A6, 6142, 61CA)
  TMP_CALL_LEVEL        = 0x01DF,   // the level asked for, compared with the target's (C0/5FE3, 60AC, 6148, 61D0)
  TMP_CALL_SAVE_OFFSET  = 0x01E1,   // word: level * 128 + target, the place in FV_CALL_SAVE (C0/5FFF, 6050, 60C8, 6164)
  TMP_CALL_FUNCS_OFFSET = 0x01E3,   // word: target * 16, the target's row in the script's function table (C0/6015, 6062, 60DE, 617A)
};

// C0/5FB6 op 0x02, the priority call, and C0/5FBE its body (the target index in A; op 0x05 joins there). Three bytes:
// the target, then priority (high nibble) | function slot (low nibble); every arm exits ip+3, SEC. $7F0580 holds a
// 128-byte row per priority level. `ct.exe --sweepop02` checks it. call_wait_latch_preempt.md.
static int ctVmCall02(uint8_t* r, const uint8_t* script, int ip, int tgt, int* carry) {
  *carry = 1;                                          // 603C SEC on every path
  // The DP staging ($01D9-$01E4) is shared scratch, written as the ROM writes it.
  r[TMP_CALL_TARGET] = (uint8_t)tgt; r[TMP_CALL_TARGET + 1] = 0x00;   // 5FBE STA $DB / 5FC1 STZ $DC
  // 5FC3 / 5FC8 / 5FCD -- three reject gates, each `-> 6039`, before any further staging.
  if (r[FV_OBJ_CALL_BUSY + tgt] != 0 || (r[FV_OBJ_STATE + tgt] & 0x80) || (r[FV_OBJ_SCHED_PERIOD + tgt] & 0x80))
    return (ip + 3) & 0xFFFF;
  int cur  = r[FV_OBJ_LEVEL + tgt];                          // 5FD2 the target's current priority
  r[TMP_CALL_TARGET_LEVEL] = (uint8_t)cur;             // 5FD5 STA $D9
  int op2  = script[(ip + 2) & 0xFFFF];         // 5FD9 operand 2
  r[TMP_CALL_OPERAND] = (uint8_t)op2;                  // 5FDD STA $DD
  int newp = (op2 >> 4) & 0x0F;                        // 5FDF-5FE2 LSR A x4: operand 2 is newPrio:slot,
                                                       //   high nibble and low nibble
  r[TMP_CALL_LEVEL] = (uint8_t)newp;                   // 5FE3 STA $DF
  int slot = op2 & 0x0F;                               // 6019 / 6064 AND #000F
  // The object's script-function pointer table, $7F2001 + idx*16 + slot*2, read 16-bit. The call arm
  // (6014-6021) and the defer arm (605E-606E) compute it identically.
  int ent = (tgt * 16 + slot * 2) & 0xFFFF;
  int fn  = script[ent] | (script[(ent + 1) & 0xFFFF] << 8);
  if (newp < cur) {                                    // 5FE9 BCS not taken -> the CALL
    int e1 = (cur * 128 + tgt) & 0xFFFF;
    PUT16(r, TMP_CALL_SAVE_OFFSET, e1);                             // 5FFF STA $E1 (16-bit)
    int e3 = (tgt * 16) & 0xFFFF;
    PUT16(r, TMP_CALL_FUNCS_OFFSET, e3);                            // 6015 STA $E3 (16-bit)
    int sav = FV_CALL_SAVE + e1;
    r[sav]     = r[FV_OBJ_IP + tgt];                      // 6003/6008: save the target's live IP at its
    r[sav + 1] = r[FV_OBJ_IP + 1 + tgt];                      //   current level, for op 0x00 to resume
    r[FV_OBJ_IP + tgt] = (uint8_t)fn;                     // 6027
    r[FV_OBJ_IP + 1 + tgt] = (uint8_t)(fn >> 8);
    r[FV_OBJ_LEVEL + tgt] = (uint8_t)newp;                   // 602E
    r[FV_OBJ_LEG_ARMED + tgt] = 0; r[FV_OBJ_STEP_TICKET + tgt] = 0;          // 6031/6034: drop any in-flight move
  } else if (newp > cur) {                             // 603E -- the defer arm
    // A call to a less urgent level interrupts nothing: it parks the function entry (not a saved IP) at that
    // level for op 0x00 to pick up on its way back down, only when the slot is empty (6053 LDA $7F0580,X / 6057
    // BNE ->6078 drops it otherwise). $1180, $1C00 and the mover are untouched.
    int e1 = (newp * 128 + tgt) & 0xFFFF;
    PUT16(r, TMP_CALL_SAVE_OFFSET, e1);                             // 6050 STA $E1 (16-bit)
    int park = FV_CALL_SAVE + e1;
    if ((r[park] | (r[park + 1] << 8)) == 0) {
      // $E3 is staged only here, past 6057 BNE ->6078; the call arm always stages it.
      int e3 = (tgt * 16) & 0xFFFF;
      PUT16(r, TMP_CALL_FUNCS_OFFSET, e3);                          // 6062 STA $E3 (16-bit)
      r[park] = (uint8_t)fn; r[park + 1] = (uint8_t)(fn >> 8);      // 6074
    }
  }
  // newp == cur (5FE7 BEQ ->603A) lands here having done nothing: same level, no call.
  return (ip + 3) & 0xFFFF;
}

int CtVmOp02(uint8_t* r, int ip, int* carry) {         // 5FB6 INY / 5FBA LDA $7F2001,X
  return ctVmCall02(r, r + FV_SCRIPT_IMAGE + 1, ip, r[FV_SCRIPT_IMAGE + 1 + ((ip + 1) & 0xFFFF)], carry);
}

// C0/6109: op 0x04, the blocking priority call: it issues the call, then parks on its own opcode byte until the
// target finishes; the caller's $7F0980 latch splits the fresh (611A) and poll (61A7) visits. C0/6122 and C0/61AF are
// the joins op 0x07 enters with the target resolved (Y = ip). call_wait_latch_preempt.md.
static int ctVmCall04(uint8_t* r, const uint8_t* script, int idx, int ip, int tgt, int* carry) {
  // 6109 LDX $6D reads $016D/$016E (X is 16-bit after the runner's REP #10 at 5A9E); the runner's 5A9C STX $6D
  // is an 8-bit store and $016E measures 0, so X is the object index.
  if (r[FV_CALL_LATCH + idx] == 0) {
    // Fresh request, C0/611A.
    // 611B INX (X = ip+1) with no INY: the operand is read without moving the IP.
    // 611C TDC / 611D XBA zeroes the accumulator's high half so the 8-bit LDA + 16-bit TAX at 6126
    // yields a clean index; $01DC is then STZ'd so the $DB pair reads as a 16-bit value at 6162.
    r[TMP_CALL_TARGET] = (uint8_t)tgt; r[TMP_CALL_TARGET + 1] = 0x00;   // 6122 STA $DB (8-bit) / 6124 STZ $DC
    if (r[FV_OBJ_CALL_BUSY + tgt] != 0) {                        // 6127 -> 61A4: park, not skip
      *carry = 0; return ip; }
    if ((r[FV_OBJ_STATE + tgt] & 0x80) || (r[FV_OBJ_SCHED_PERIOD + tgt] & 0x80)) {   // 612C / 6131 -> 6114
      *carry = 1; return (ip + 3) & 0xFFFF; }
    int cur = r[FV_OBJ_LEVEL + tgt];                         // 6136 the target's current priority
    r[TMP_CALL_TARGET_LEVEL] = (uint8_t)cur;           // 6139
    int op2 = script[(ip + 2) & 0xFFFF];        // 613E (X = ip+2, again without INY)
    r[TMP_CALL_OPERAND] = (uint8_t)op2;                // 6142
    int newp = (op2 >> 4) & 0x0F;                      // 6144-6147 LSR A x4
    r[TMP_CALL_LEVEL] = (uint8_t)newp;                 // 6148
    // 614A CMP $D9: requested vs current priority. 614C BEQ and 614E BCS park, so the call is issued only when
    // requested < current (a lower number is more urgent).
    if (newp >= cur) { *carry = 0; return ip; }        // -> 61A4
    int e1 = (cur * 0x80 + tgt) & 0xFFFF;              // 6152-6162: $4202*$4203 then + $DB
    PUT16(r, TMP_CALL_SAVE_OFFSET, e1);                        // 6164 STA $E1 -- 16-bit
    int sav = FV_CALL_SAVE + e1;                       // 616D STA $7F0580,X -- also 16-bit
    r[sav]     = r[FV_OBJ_IP + tgt];                      // 6168: save the target's live IP at its
    r[sav + 1] = r[FV_OBJ_IP + 1 + tgt];                      //   current level, for op 0x00 to resume
    int e3 = (tgt * 16) & 0xFFFF;                      // 6171-6179 AND #00FF / ASL A x4
    PUT16(r, TMP_CALL_FUNCS_OFFSET, e3);                       // 617A STA $E3 -- 16-bit
    int ent = (e3 + (op2 & 0x0F) * 2) & 0xFFFF;               // 617C-6185: + slot*2
    int fn  = script[ent] | (script[(ent + 1) & 0xFFFF] << 8);              // 6186 -- a 16-bit read
    r[FV_OBJ_IP + tgt] = (uint8_t)fn;                     // 618C STA $1180,X -- 16-bit
    r[FV_OBJ_IP + 1 + tgt] = (uint8_t)(fn >> 8);
    r[FV_OBJ_LEVEL + tgt] = (uint8_t)newp;                   // 6193
    r[FV_OBJ_LEG_ARMED + tgt] = 0x00;                            // 6196 STZ $1A80,X -- drop any in-flight move
    r[FV_OBJ_STEP_TICKET + tgt] = 0x00;                            // 6199 STZ $1A01,X
    r[FV_CALL_LATCH + idx] = 0x01;                           // 61A0 -- arm the caller's wait latch
    *carry = 0; return ip;                             // 61A4 TYX / CLC / RTS -- park on our own byte
  }
  // Poll, C0/61A7.
  r[TMP_CALL_TARGET] = (uint8_t)tgt; r[TMP_CALL_TARGET + 1] = 0x00;   // 61AF / 61B1
  // 61B4 / 61B9: the target went away. This exit (61D8) clears the latch without writing $01D9/$01DD/$01DF,
  // which the completion arm does write.
  if ((r[FV_OBJ_STATE + tgt] & 0x80) || (r[FV_OBJ_SCHED_PERIOD + tgt] & 0x80)) {
    r[FV_CALL_LATCH + idx] = 0x00;                           // 61D8-61DC
    *carry = 1; return (ip + 3) & 0xFFFF;              // 61E0 -> ip+3, continue
  }
  int cur = r[FV_OBJ_LEVEL + tgt];                           // 61BE
  r[TMP_CALL_TARGET_LEVEL] = (uint8_t)cur;             // 61C1
  int op2 = script[(ip + 2) & 0xFFFF];          // 61C6
  r[TMP_CALL_OPERAND] = (uint8_t)op2;                  // 61CA
  int newp = (op2 >> 4) & 0x0F;                        // 61CC-61CF
  r[TMP_CALL_LEVEL] = (uint8_t)newp;                   // 61D0
  // 61D2 CMP $D9 again: while the target is at or above the requested urgency it is still running our call, so
  // 61D4/61D6 park. Once op 0x00 has lowered its urgency (a higher number), the call is complete.
  if (newp >= cur) { *carry = 0; return ip; }          // -> 61E6 TYX / CLC / RTS
  r[FV_CALL_LATCH + idx] = 0x00;                             // 61D8: release the latch
  *carry = 1; return (ip + 3) & 0xFFFF;                // 61E0
}

// C0/6086: op 0x03's body: it parks while the target is unavailable (60B0/60B2 -> 6106) and continues once it has
// issued; no defer arm, no $7F0980 latch. Y is ip at the join; exits 6100 -> ip+3 SEC, 6106 -> ip CLC.
// call_wait_latch_preempt.md.
static void ctVmCall03(uint8_t* r, const uint8_t* script, int ip, int tgt, CtHRet* hp) {
  hp->ok = 1;
  r[TMP_CALL_TARGET] = (uint8_t)tgt; r[TMP_CALL_TARGET + 1] = 0x00;   // 6086 STA $DB / 6089 STZ $DC
  if (r[FV_OBJ_CALL_BUSY + tgt] != 0) {                          // 608B -> 6106 park
    hp->ip = ip; hp->carry = 0; return; }
  if ((r[FV_OBJ_STATE + tgt] & 0x80) || (r[FV_OBJ_SCHED_PERIOD + tgt] & 0x80)) {   // 6090 / 6095 -> 6100 skip
    hp->ip = (ip + 3) & 0xFFFF; hp->carry = 1; return; }
  int cur = r[FV_OBJ_LEVEL + tgt];  r[TMP_CALL_TARGET_LEVEL] = (uint8_t)cur;   // 609A / 609D
  int op2 = script[(ip + 2) & 0xFFFF];                   // 60A2 (609F TYX/INX/INX)
  r[TMP_CALL_OPERAND] = (uint8_t)op2;                           // 60A6
  int newp = (op2 >> 4) & 0x0F;  r[TMP_CALL_LEVEL] = (uint8_t)newp;   // 60A8-60AC
  if (newp >= cur) { hp->ip = ip; hp->carry = 0; return; }      // 60B0 BEQ / 60B2 BCS -> 6106
  int e1 = (cur * 0x80 + tgt) & 0xFFFF;                         // 60B4-60C6
  PUT16(r, TMP_CALL_SAVE_OFFSET, e1);                           // 60C8 STA $E1 (16-bit)
  int sav = FV_CALL_SAVE + e1;
  r[sav] = r[FV_OBJ_IP + tgt]; r[sav + 1] = r[FV_OBJ_IP + 1 + tgt];       // 60CC / 60D1
  int e3 = (tgt * 16) & 0xFFFF;                                 // 60D5-60DD
  PUT16(r, TMP_CALL_FUNCS_OFFSET, e3);                          // 60DE STA $E3 (16-bit)
  int ent = (e3 + (op2 & 0x0F) * 2) & 0xFFFF;                    // 60E0-60E9
  int fn = script[ent] | (script[(ent + 1) & 0xFFFF] << 8);                          // 60EA (16-bit)
  r[FV_OBJ_IP + tgt] = (uint8_t)fn; r[FV_OBJ_IP + 1 + tgt] = (uint8_t)(fn >> 8);   // 60F0
  r[FV_OBJ_LEVEL + tgt] = (uint8_t)newp;                              // 60F7
  r[FV_OBJ_LEG_ARMED + tgt] = 0x00; r[FV_OBJ_STEP_TICKET + tgt] = 0x00;               // 60FA / 60FD
  hp->ip = (ip + 3) & 0xFFFF; hp->carry = 1;                    // falls into 6100
}

// C0/5F74: op 0x00, the return that partners op 0x02's call. prio == 7 parks on the op (5FB3 TYX / CLC, no writes);
// prio < 7 clears our own $7F0580 slot and walks down in urgency (INC $1C00,X per step) to the first non-zero slot,
// whose word is the new IP. vm_return_visit.md.
static int ctVmOp00(uint8_t* r, int idx, int ip, int* carry) {
  int cur = r[FV_OBJ_LEVEL + idx];                             // 5F76
  if (cur == 7) { *carry = 0; return ip; }               // 5F79 CMP #07 / 5F7B BEQ ->5FB3
  int sl = FV_CALL_SAVE + (((cur * 0x80) + idx) & 0xFFFF);    // 5F7D-5F8F: the x128 hardware multiply
  r[sl] = 0; r[sl + 1] = 0;                              // 5F90 LDA #0000 / 5F93 STA $7F0580,X (16-bit)
  int p = cur;
  for (int guard = 0; guard < 8; guard++) {              // port-side guard: the ROM has no bound here and
                                                         // trusts a non-zero slot to exist.
    sl += 0x80;                                          // 5F97 TXA / CLC / ADC #0080
    p++;
    r[FV_OBJ_LEVEL + idx] = (uint8_t)p;                        // 5FA0 INC $1C00,X -- once per step
    int v = r[sl] | (r[sl + 1] << 8);                    // 5FA6 LDA $7F0580,X
    if (v) { *carry = 1; return v; }                     // 5FAA BNE -> 5FAC/5FAE TAX = the new IP
  }
  *carry = 1; return ip;                                 // unreachable in a well-formed scene
}

// Ops 0x00 and 0x02-0x07, the scheduler's own: the return C0/5F74 and the call family C0/5FB6 (02), 607E (03), 6109
// (04) and their party-slot forms C0/61E9 / 61FE / 6214 (05 / 06 / 07: the target from $0197 + slot, an empty slot
// skips with ip + 3, SEC). They live in WRAM: the IP $1180,X, the level $1C00,X, the saved IPs $7F0580 (a 128-byte row
// per level), the busy byte $1C01,X and the caller's wait latch $7F0980,X. One body for the graded runner and ct_vm.c's
// step(), which publishes its scheduler there around it. call_wait_latch_preempt.md, vm_return_visit.md.
int CtVmSchedFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  (void)rom; (void)romLen;
  int op = script[ip & 0xFFFF];
  if (op != FOP_RETURN && (op < FOP_CALL || op > FOP_CALL_PARTY_WAIT_END)) return 0;
  out->ok = 1;
  if (op == FOP_RETURN) { out->ip = ctVmOp00(r, idx, ip, &out->carry); return 1; }
  int arg = script[(ip + 1) & 0xFFFF];                  // 5FBA / 6082 / 611E LDA $7F2001,X
  int tgt = arg;
  if (op >= FOP_CALL_PARTY) {
    tgt = ctVmPartySlotTarget(r, arg);                  // 61F2 / 6207 / 6225 LDA $97,X
    if (tgt & 0x80) {                                   // 61F4 / 6209 / 6227 BMI -- the slot is empty
      out->ip = (ip + 3) & 0xFFFF; out->carry = 1; return 1;   // 61F9 / 620E / 622C INY.. / TYX / SEC: ip + 3
    }
  }
  if (op == FOP_CALL || op == FOP_CALL_PARTY) out->ip = ctVmCall02(r, script, ip, tgt, &out->carry);
  else if (op == FOP_CALL_WAIT_START || op == FOP_CALL_PARTY_WAIT_START) ctVmCall03(r, script, ip, tgt, out);
  else out->ip = ctVmCall04(r, script, idx, ip, tgt, &out->carry);
  return 1;
}

// The scratch of the compare-and-branch ops, 0x12-0x16 (op 0x28 takes the movers' TMP_VIEW_LEFT and TMP_VIEW_TOP).
enum {
  TMP_CMP_LEFT         = 0x01D9,   // a byte, or a word in modes 8-15: the variable's value (C0/62F1, 6324, 6374, 63B5, 642B), which C0/6467's handlers compare
  TMP_CMP_RIGHT        = 0x01DB,   // the same size: what it is compared with, a script operand or a second variable (C0/62F9, 632C, 6389, 63C6, 63F3)
  TMP_CMP_MODE         = 0x01DD,   // op 0x16's mode without its page bit (C0/6401, 641B)
  TMP_JUMP_IP          = 0x01C3,   // word: where the jump's distance is in the script, kept while X indexes the handlers (C0/6301, 6337, 6392, 63D1, 63FD `STX $C3`)
  TMP_STORY_BYTE_INDEX = 0x01D9,   // op 0x16's operand, the story byte's number, until the byte itself takes its place (C0/63EC, C0/642B)
};

// C0/6467: the comparison predicate table (6307 / 6433 JSR ($6467,X), X = mode*2). A handler exits CLC when the
// predicate holds, so the branch ops jump on SEC. Modes 0-7 compare the 8-bit $01D9 with $01DB, 8-15 the 16-bit pairs.
// Note: src/core/room/ct_vm.c's cmp_ masks the mode with & 7. events.md.
static int ctVmCompare(const uint8_t* r, int mode) {
  int wide = (mode & 8) != 0;
  int l  = wide ? (r[TMP_CMP_LEFT] | (r[TMP_CMP_LEFT + 1] << 8)) : r[TMP_CMP_LEFT];
  int rr = wide ? (r[TMP_CMP_RIGHT] | (r[TMP_CMP_RIGHT + 1] << 8)) : r[TMP_CMP_RIGHT];
  switch (mode & 7) {
    case 0:  return l == rr;               // 6487 / 64CF  CMP / BEQ -> CLC
    case 1:  return l != rr;               // 648F / 64DB  CMP / BNE -> CLC
    case 2:  return l >  rr;               // 6497 / 64E7  BEQ -> SEC, then BCS -> CLC
    case 3:  return l <  rr;               // 64A1 / 64F5  BCC -> CLC
    case 4:  return l >= rr;               // 64A9 / 6503  BEQ or BCS -> CLC
    case 5:  return l <= rr;               // 64B5 / 6511  BEQ or BCC -> CLC
    case 6:  return (l & rr) != 0;         // 64BF / 6523  AND / BNE -> CLC
    default: return (l | rr) != 0;         // 64C7 / 652F  ORA / BNE -> CLC
  }
}

// C0/6349: the taken-branch tail of ops 0x12 (630A) and 0x16 (6436 / 6438): the target = the base spilled to $01C3
// (the displacement's own address: ip+4, or ip+5 for op 0x13) + the displacement at $7F2001,X; 6351-6356 STA $D9 is
// 16-bit. events.md.
static void ctVmBranchTakenAt(uint8_t* r, int base, CtHRet* h) {
  base &= 0xFFFF;
  int disp = r[FV_SCRIPT_IMAGE + 1 + base];
  PUT16(r, TMP_JUMP_DISTANCE, disp);
  h->ip = (base + disp) & 0xFFFF; h->carry = 1; h->ok = 1;
}

// 0xB1 / 0xB2 (C0/353F `TYX / INX / CLC / RTS`, C0/3543 `TYX / CLC / RTS`) -- the two plain yields: 0xB1 steps over
// itself and ends the visit, 0xB2 parks on itself for good. One body for the graded runner and the live VM (F11).
int CtVmYieldFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  (void)r; (void)rom; (void)romLen; (void)idx;
  if (op == FOP_YIELD) out->ip = (ip + 1) & 0xFFFF;                    // 3540 INX
  else if (op == FOP_HALT) out->ip = ip;                              // 3543 TYX
  else return 0;
  out->carry = 0; out->ok = 1;                                        // CLC: the visit ends
  return 1;
}

// 0xAD / 0xB9 / 0xBA / 0xBC / 0xBD (C0/2F96, 2FC6-2FD2 -> the tail 2FD4) -- the visit-count waits on the object's own
// counter $7F0A01,X (only these handlers write it). One body for the graded runner and the live VM (F11).
// field_wait_ops.md.
int CtVmWaitFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen;
  switch (op) {
      case FOP_WAIT: {
        // C0/2F96: wait N visits, counting in $7F0A01,X (used only by this handler and ops 0xB9/0xBA/0xBC/0xBD).
        int n = script[((ip + 1) & 0xFFFF)];
        int c = r[FV_OBJ_WAIT_COUNT + idx];                         // 2F9E
        if (n > c) { r[FV_OBJ_WAIT_COUNT + idx] = (uint8_t)(c + 1); // 2FBF -- cannot wrap: c+1 <= n <= 0xFF
                     h.ip = ip; h.carry = 0; }            // 2FC3 TYX / 2FC4 CLC: park and yield
        else if (n == c) { r[FV_OBJ_WAIT_COUNT + idx] = 0x00;       // 2FB1
                     h.ip = (ip + 2) & 0xFFFF; h.carry = 1; }   // 2FB5 TYX/INX/INX + 2FB8 SEC
        else { r[FV_OBJ_WAIT_COUNT + idx] = 0x00;                   // 2FA8 -- a stale counter above N resets
                     h.ip = ip; h.carry = 1; }            // 2FAC TYX / 2FAD SEC: the same op re-runs
                                                          //   this visit, now against counter 0
        h.ok = 1; break;
      }
      case FOP_WAIT_4: case FOP_WAIT_8: case FOP_WAIT_16: case FOP_WAIT_32: {
        // C0/2FC6 (0xB9, #04), 2FCA (0xBA, #08), 2FD2 (0xBC, #10), 2FCE (0xBD, #20): wait a fixed number of visits, the
        // limit against op 0xAD's counter $7F0A01,X in the tail C0/2FD4: equal -> 2FE7 (clear, ip+1, SEC), greater ->
        // 2FF1 (INC, ip, CLC), less -> 2FDE (clear, ip, SEC). field_wait_ops.md.
        int lim = (op == FOP_WAIT_4) ? 0x04 : (op == FOP_WAIT_8) ? 0x08 : (op == FOP_WAIT_16) ? 0x10 : 0x20;
        int cnt = r[FV_OBJ_WAIT_COUNT + idx];                       // 2FD6 CMP $7F0A01,X
        if (lim == cnt) {                                 // 2FDA BEQ ->2FE7
          r[FV_OBJ_WAIT_COUNT + idx] = 0x00;                        // 2FE9
          h.ip = (ip + 1) & 0xFFFF; h.carry = 1; h.ok = 1; break;    // 2FED TYX / INX / SEC
        }
        if (lim > cnt) {                                  // 2FDC BCS ->2FF1
          r[FV_OBJ_WAIT_COUNT + idx] = (uint8_t)(cnt + 1);          // 2FF5 INC A / 2FF6
          h.ip = ip; h.carry = 0; h.ok = 1; break;        // 2FFA TYX / CLC
        }
        r[FV_OBJ_WAIT_COUNT + idx] = 0x00;                          // 2FE0
        h.ip = ip; h.carry = 1; h.ok = 1; break;          // 2FE4 TYX / SEC -- no INX
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0x10/0x11 (C0/62B5 / 62CB) -- the relative jumps; 0x12-0x16 (C0/62DE / 6313 / 6361 / 63A4 / 63E6) -- the compare and
// branch ops on locals and globals; 0x18 (C0/6442) -- the storyline branch. One body for the graded runner and the live
// VM's two runners (step and the init pass): disasm/notes/live_vm_op_gaps.md "The jump and compare family".
int CtVmJumpCmpFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_JUMP_FORWARD: {
        // C0/62B5: jump forward: 62C2 TXA takes X = ip+1 (the operand's own address) and 62C4 ADC $D9 adds the operand,
        // so the target is ip + 1 + operand; SEC. events.md.
        int d = script[(ip + 1) & 0xFFFF];
        // 62C0 STA $D9 is 16-bit (62BB REP #20): $01D9 and $01DA, the high byte already cleared by 62BD AND #00FF.
        PUT16(r, TMP_JUMP_DISTANCE, d);
        h.ip = (ip + 1 + d) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_JUMP_BACK: {
        // C0/62CB: jump backward: op 0x10 with SBC for ADC; 62DC BRA ->62C6 reuses op 0x10's tail.
        //   62D8 8A TXA / 62D9 38 SEC / 62DA E5 D9 SBC $D9   -> target = ip + 1 - operand
        int d = script[(ip + 1) & 0xFFFF];
        PUT16(r, TMP_JUMP_DISTANCE, d);   // 62D6, 16-bit as above
        h.ip = (ip + 1 - d) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_IF_LOCAL_BYTE: {
        // C0/62DE: branch on a scene-local variable. Five bytes: var, comparand, mode, disp. 62E9 ASL A / 62ED LDA
        // $7F0200,X: stride 2.
        int v = script[(ip + 1) & 0xFFFF];
        r[TMP_CMP_LEFT] = r[FV_LOCAL_VARS + ((v * 2) & 0xFFFF)];   // 62F1 STA $D9 (8-bit)
        r[TMP_CMP_RIGHT] = script[(ip + 2) & 0xFFFF];   // 62F5 / 62F9 STA $DB
        int mode = script[(ip + 3) & 0xFFFF];      // 62FC
        // 6301 STX $C3 (X = ip+4) is 16-bit (SEP #10 comes at 6304): $01C3 and $01C4.
        PUT16(r, TMP_JUMP_IP, ip + 4);
        // 6303 ASL A is 8-bit and 6307 JSR ($6467,X) has sixteen entries, so a mode >= $10 dispatches past the
        // table. That target is not derived, so the port traps.
        if (mode >= 0x10) { h.ip = ip; h.carry = 0; h.ok = 0; break; }
        if (ctVmCompare(r, mode)) { h.ip = (ip + 5) & 0xFFFF; h.carry = 1; h.ok = 1; break; }  // 630C-6312
        { int base = (ip + 4) & 0xFFFF, disp = script[base];                 // C0/6349: the branch taken
          PUT16(r, TMP_JUMP_DISTANCE, disp); h.ip = (base + disp) & 0xFFFF; h.carry = 1; h.ok = 1; }   // 630A BCS ->6349
        break;
      }
      case FOP_IF_LOCAL_WORD: {
        // C0/6313: op 0x12 with wider operands. Six bytes: [var][immLo][immHi][mode][disp]. It lacks op 0x12's SEP #20
        // at 62EB (its only one is at 6330), so the local read, its $D9 spill, the script fetch and its $DB spill are
        // all 16-bit, which makes operand 2 a two-byte immediate.
        int v = script[(ip + 1) & 0xFFFF];         // 6315 (8-bit) / 631E ASL / 631F TAX
        { int a = FV_LOCAL_VARS + ((v * 2) & 0xFFFF);
          r[TMP_CMP_LEFT] = r[a]; r[TMP_CMP_LEFT + 1] = r[a + 1]; }   // 6320 / 6324 STA $D9 (16-bit)
        r[TMP_CMP_RIGHT] = script[(ip + 2) & 0xFFFF];   // 6328 / 632C STA $DB (16-bit): two
        r[TMP_CMP_RIGHT + 1] = script[(ip + 3) & 0xFFFF];   //   script bytes
        int mode = script[(ip + 4) & 0xFFFF];      // 6332, after 6330 SEP #20
        // 6337 STX $C3 with X = ip+5, still 16-bit (SEP #10 at 633A): the displacement is one byte further out than
        // in the siblings.
        PUT16(r, TMP_JUMP_IP, ip + 5);
        // The off-table bound is 8: 633D JSR ($6477,X) starts at entry 8 of the C0/6467 table, and what follows its
        // last entry is handler code ($6487: A5 D9).
        if (mode >= 0x08) { h.ip = ip; h.carry = 0; h.ok = 0; break; }
        if (ctVmCompare(r, 8 | mode)) { h.ip = (ip + 6) & 0xFFFF; h.carry = 1; h.ok = 1; break; }
        { int base = (ip + 5) & 0xFFFF, disp = script[base];                 // C0/6349: the branch taken
          PUT16(r, TMP_JUMP_DISTANCE, disp); h.ip = (base + disp) & 0xFFFF; h.carry = 1; h.ok = 1; }   // 6340 BCS ->6349
        break;
      }
      case FOP_IF_LOCALS_BYTE: {
        // C0/6361: op 0x12 with the right operand a second local. Five bytes: [var1][var2][mode][disp]. Both SEP #20
        // are present (636E, 6383), so the reads and spills are 8-bit and $01DA/$01DC are untouched.
        int v1 = script[(ip + 1) & 0xFFFF];        // 6363 / 636C ASL / 636D TAX
        r[TMP_CMP_LEFT] = r[FV_LOCAL_VARS + ((v1 * 2) & 0xFFFF)];   // 6370 / 6374 STA $D9 (8-bit)
        int v2 = script[(ip + 2) & 0xFFFF];        // 6378 / 6381 ASL / 6382 TAX
        r[TMP_CMP_RIGHT] = r[FV_LOCAL_VARS + ((v2 * 2) & 0xFFFF)];   // 6385 / 6389 STA $DB (8-bit)
        int mode = script[(ip + 3) & 0xFFFF];      // 638D
        PUT16(r, TMP_JUMP_IP, ip + 4);   // 6392 STX $C3
        // Dispatched from the table base C0/6467, so the bound is $10 (as 0x12/0x16; 0x13/0x15 use 8).
        if (mode >= 0x10) { h.ip = ip; h.carry = 0; h.ok = 0; break; }
        if (ctVmCompare(r, mode)) { h.ip = (ip + 5) & 0xFFFF; h.carry = 1; h.ok = 1; break; }
        { int base = (ip + 4) & 0xFFFF, disp = script[base];                 // C0/6349: the branch taken
          PUT16(r, TMP_JUMP_DISTANCE, disp); h.ip = (base + disp) & 0xFFFF; h.carry = 1; h.ok = 1; }   // 639B BCS ->6349
        break;
      }
      case FOP_IF_LOCALS_WORD: {
        // C0/63A4: both operands are local words. Five bytes: [var1][var2][mode][disp]. Its only SEP #20 is at 63CA,
        // after both reads, so all four accesses are 16-bit.
        int v1 = script[(ip + 1) & 0xFFFF];        // 63A6 -- 8-bit, the REP #20 is at 63AA
        { int a = FV_LOCAL_VARS + ((v1 * 2) & 0xFFFF);
          r[TMP_CMP_LEFT] = r[a]; r[TMP_CMP_LEFT + 1] = r[a + 1]; }   // 63B1 / 63B5 STA $D9 (16-bit)
        // 63B9's 16-bit LDA reads script[ip+2] and [ip+3], but 63BD AND #00FF drops the upper one: the index is one
        // byte.
        int v2 = script[(ip + 2) & 0xFFFF];
        { int a = FV_LOCAL_VARS + ((v2 * 2) & 0xFFFF);
          r[TMP_CMP_RIGHT] = r[a]; r[TMP_CMP_RIGHT + 1] = r[a + 1]; }   // 63C2 / 63C6 STA $DB (16-bit)
        int mode = script[(ip + 3) & 0xFFFF];      // 63CC, after 63CA SEP #20
        PUT16(r, TMP_JUMP_IP, ip + 4);   // 63D1 STX $C3
        if (mode >= 0x08) { h.ip = ip; h.carry = 0; h.ok = 0; break; }         // the 16-bit half again
        if (ctVmCompare(r, 8 | mode)) { h.ip = (ip + 5) & 0xFFFF; h.carry = 1; h.ok = 1; break; }
        { int base = (ip + 4) & 0xFFFF, disp = script[base];                 // C0/6349: the branch taken
          PUT16(r, TMP_JUMP_DISTANCE, disp); h.ip = (base + disp) & 0xFFFF; h.carry = 1; h.ok = 1; }   // 63DA BCC ->63DF / 63DC BRL ->6349
        break;
      }
      case FOP_IF_GLOBAL_BYTE: {
        // C0/63E6: branch on a global (storyline) byte. Five bytes: index, comparand, mode byte, disp. The mode byte's
        // bit 7 selects the high page and is masked off before dispatch (63FC arm only).
        int li = script[(ip + 1) & 0xFFFF];
        r[TMP_STORY_BYTE_INDEX] = (uint8_t)li;            // 63EC STA $D9 -- overwritten at 6410/6427
        r[TMP_CMP_RIGHT] = script[(ip + 2) & 0xFFFF];   // 63EF / 63F3 STA $DB
        int mb = script[(ip + 3) & 0xFFFF];        // 63F6 / 63FA BPL ->6418
        PUT16(r, TMP_JUMP_IP, ip + 4);   // 63FD / 6419 STX $C3
        int mode = (mb & 0x80) ? (mb & 0x7F) : mb;        // 63FF AND #7F, on the bit-7 arm only
        r[TMP_CMP_MODE] = (uint8_t)mode;                  // 6401 / 641B STA $DD
        int g = (mb & 0x80) ? ((li | 0x0100) & 0xFFFF) : li;   // 640A ORA #0100
        r[TMP_CMP_LEFT] = r[B7_IMAGE(g)];                 // 6410 / 6427 LDA $7F0000,X / 642B STA $D9
        if (mode >= 0x10) { h.ip = ip; h.carry = 0; h.ok = 0; break; }   // same off-table case
        if (ctVmCompare(r, mode)) { h.ip = (ip + 5) & 0xFFFF; h.carry = 1; h.ok = 1; break; }  // 643B-6441
        { int base = (ip + 4) & 0xFFFF, disp = script[base];                 // C0/6349: the branch taken
          PUT16(r, TMP_JUMP_DISTANCE, disp); h.ip = (base + disp) & 0xFFFF; h.carry = 1; h.ok = 1; }   // 6436 BCC ->643B / 6438 BRL ->6349
        break;
      }
      case FOP_IF_STORY_BELOW: {
        // C0/6442: branch on the storyline byte ($7F0000). Three bytes, SEC on both exits; op 0x1A's twin: 6448 CMP
        // $7F2001,X / 644C BCS ->6452 takes the displacement when storyline >= operand and falls through to ip+3 when
        // it is less. The branch base is ip+2.
        if (r[B7_IMAGE(B7_STORYLINE)] < script[(ip + 1) & 0xFFFF]) {   // 644C BCS not taken
          h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;      // 644E INX / INX / SEC
        }
        int d = script[(ip + 2) & 0xFFFF];                      // 6453
        PUT16(r, TMP_JUMP_DISTANCE, d);   // 645C STA $D9 -- 16-bit
        h.ip = (ip + 2 + d) & 0xFFFF; h.carry = 1; h.ok = 1; break;    // 645E-6462
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0x27/0x28 (C0/662C / 6655) -- branch on an object's activation latch / on its screen box.
int CtVmObjBranchFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_IF_OBJECT_ACTIVE: {
        // C0/662C -- skip if the object is inactive. The active arm writes nothing at all.
        int o = script[ip + 1];             // 6630
        if (r[FV_OBJ_ACTIVE + o] != 0) {                             // 6635 / 6638 BEQ
          h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;    // 663A TYX / INX / INX
        }
        // The branch base is ip+2, the displacement's own offset (663F/6640 TYX / INX with Y = ip+1); op 0x2D has
        // no INX and bases at ip+1.
        int d = script[ip + 2];             // 6641
        PUT16(r, TMP_JUMP_DISTANCE, d);   // 664A STA $D9 -- 16-bit
        h.ip = (ip + 2 + d) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_IF_OBJECT_IN_VIEW: {
        // C0/6655: skip unless the object is inside a box around the camera. The camera halves are read 8-bit and
        // shifted right once, so the box is in half-tiles.
        int o = script[ip + 1];             // 6659
        r[TMP_VIEW_LEFT] = (uint8_t)(r[FR_CAM_LEFT] >> 1);         // 665E / 6661 LSR (8-bit) / 6662
        r[TMP_VIEW_TOP] = (uint8_t)(r[FR_CAM_TOP] >> 1);          // 6664 / 6667 / 6668
        int dx = (r[MR_FIELD_OBJ_X + 1 + o] - r[TMP_VIEW_LEFT]) & 0xFF;   // 666A / 666D SEC / 666E SBC
        int dy = (r[MR_FIELD_OBJ_Y + 1 + o] - r[TMP_VIEW_TOP]) & 0xFF;    // 667A / 667D SEC / 667E SBC
        // Six separate branches, all landing on 668F: dx==0, dx==1, dx>=$0E, dy==0, dy==1, dy>=$0D.
        // So the box is dx in [2,$0D] and dy in [2,$0C], one smaller on the Y axis.
        if (dx >= 0x02 && dx <= 0x0D && dy >= 0x02 && dy <= 0x0C) {
          h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;    // 668A TYX / INX / INX
        }
        int d = script[ip + 2];             // 6691
        PUT16(r, TMP_JUMP_DISTANCE, d);   // 669A (16-bit)
        h.ip = (ip + 2 + d) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0x30/0x31/0x34-0x39/0x3B/0x3C/0x3F-0x44/0x47 (C0/66B2..6788) -- the pad branches and the drain deadline.
int CtVmPadBranchFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_IF_ANY_INPUT_HELD: {
        // C0/66A5 -- skip if nothing is held. $00F8 is the button latch and $00F9 the direction
        // latch; either one non-zero falls through, and only both-zero branches.
        if (r[BR_JOYPAD_HELD_WORD] != 0 || r[BR_JOYPAD_HELD_WORD + 1] != 0) {               // 66A6/66A9 BNE, 66AB/66AE BEQ
          h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;    // 6701 INY / TYX
        }
        // The base is ip+1: C0/66D0 is a bare TYX with no INX (ops 0x27/0x28 do TYX / INX), which also makes this
        // op two bytes where they are three.
        int d = script[((ip + 1) & 0xFFFF)];             // 66D1
        PUT16(r, TMP_JUMP_DISTANCE, d);   // 66DA (16-bit)
        h.ip = (ip + 1 + d) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_IF_DASH_HELD: case FOP_IF_CONFIRM_HELD: case FOP_IF_A_HELD: case FOP_IF_B_HELD: case FOP_IF_X_HELD:
      case FOP_IF_Y_HELD: case FOP_IF_L_HELD: case FOP_IF_R_HELD:
      case FOP_IF_DASH_PRESSED: case FOP_IF_CONFIRM_PRESSED: case FOP_IF_A_PRESSED: case FOP_IF_B_PRESSED: case FOP_IF_X_PRESSED:
      case FOP_IF_Y_PRESSED: case FOP_IF_L_PRESSED: case FOP_IF_R_PRESSED:
      case FOP_SET_ANIM_DEADLINE: {
        // C0/66B2..6790: the button-branch family, each testing one bit of one byte: bit clear -> 66D0 jumps to
        // ip+1+disp (SEC), bit set -> 6701 / 6784 fall through to ip+2. Ops 0x30-0x39 read the live pad ($7E:00F2 /
        // $00F8), ops 0x3B-0x44 the latched edge ($0150 / $0151) and consume their bit (TRB). 0x47 (C0/6788) stores the
        // operand to $016B. events.md.
        if (op == FOP_SET_ANIM_DEADLINE) {
          r[FV_DRAIN_RASTER_DEADLINE] = script[ip + 1];               // 678A / 678E STA $6B
          h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;     // 6790 BRA ->6784
        }
        int src, bit, latched = (op >= FOP_IF_DASH_PRESSED);
        if (op == FOP_IF_DASH_HELD)      { src = 0x00F8; bit = 0x02; }  // 66B3 LDA $00F8 / BIT #02
        else if (op == FOP_IF_CONFIRM_HELD) { src = 0x00F8; bit = 0x80; }  // 66BD
        else if (op == FOP_IF_A_HELD) { src = 0x00F2; bit = 0x80; }   // 66C7
        else if (op == FOP_IF_B_HELD) { src = 0x00F2; bit = 0x08; }   // 66E6
        else if (op == FOP_IF_X_HELD) { src = 0x00F2; bit = 0x40; }   // 66F0
        else if (op == FOP_IF_Y_HELD) { src = 0x00F2; bit = 0x04; }   // 66FA
        else if (op == FOP_IF_L_HELD) { src = 0x00F2; bit = 0x20; }   // 6706
        else if (op == FOP_IF_R_HELD) { src = 0x00F2; bit = 0x10; }   // 6710
        else if (op == FOP_IF_DASH_PRESSED) { src = 0x0150; bit = 0x02; }  // 671A LDA $50 / AND #02
        else if (op == FOP_IF_CONFIRM_PRESSED) { src = 0x0150; bit = 0x80; }  // 6725
        else if (op == FOP_IF_A_PRESSED) { src = 0x0151; bit = 0x80; }  // 6733 LDA $51 / AND #80
        else if (op == FOP_IF_B_PRESSED) { src = 0x0151; bit = 0x08; }  // 6741
        else if (op == FOP_IF_X_PRESSED) { src = 0x0151; bit = 0x40; }  // 674F
        else if (op == FOP_IF_Y_PRESSED) { src = 0x0151; bit = 0x04; }  // 675D
        else if (op == FOP_IF_L_PRESSED) { src = 0x0151; bit = 0x20; }  // 676B
        else                 { src = 0x0151; bit = 0x10; }            // 6779 (0x44)
        if (r[src] & bit) {
          if (latched) r[src] = (uint8_t)(r[src] & ~bit);             // 6720/672E/673C/... TRB
          h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;     // 6701 INY / TYX / SEC
        }
        int disp = script[ip + 1];                  // 66D1 (X = ip+1 after TYX)
        PUT16(r, TMP_JUMP_DISTANCE, disp);   // 66DA STA $D9, 16-bit after
        h.ip = (ip + 1 + disp) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // AND #00FF; 66DE ADC $D9
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// ---- The caption plane's consumers (disasm/notes/field_caption_plane.md) ----
// The host's VRAM, if it keeps one: a DMA the ROM fires into VRAM (word address, source bytes, byte count). NULL in
// hosts without one (the sweeps, --vm); the WRAM side of every routine below is the same either way.
CtVramSinkFn g_ctVramSink = NULL;
CtSramSinkFn g_ctSramSink = NULL;
