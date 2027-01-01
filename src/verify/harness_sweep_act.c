// harness_sweep_act.c -- --sweepact and --sweepops, the activate invoke's guards and the field VM's opcodes against the micro-executed ROM, out of harness_sweep_field.c (D8).
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include "field_ops.h"
#include "ct_cpu_infra.h"
#include "dma.h"
#include "ct_shadow.h"
#include "harness_drive.h"
#include "lz.h"
#include "romview.h"
#include "scene.h"
#include "assets.h"
#include "ct_vm.h"
#include "move.h"
#include "audio.h"
#include "statehandler.h"
#include "harness_sweep_field.h"
#include "field_ram.h"
#include "battle_ram.h"
#include "menu_ram.h"
#include "field_vm.h"
#include "world_ram.h"

// --sweepact: the activate invoke's four guards against the micro-executed ROM. C0/5AC5 is what the A-button
// handler reaches once the object probe has latched a target ($01EB). It opens with four tests that all leave
// through the same 5B1E RTS:
//   5AC7  LDA $1C01,X / BNE ->5B1E      ; a pending cross-object wait
//   5ACC  LDA $1100,X / BMI ->5B1E      ; deactivated  (op 0x0A, C0/6254: $1100,X := $80)
//   5AD1  LDA $1000,X / BMI ->5B1E      ; paused       (op 0x0B, C0/6269: $1000,X |= $80)
//   5AD6  LDA $1C00,X / CMP #02 / BCC   ; busy at priority 0 or 1
// and only then commits: push $1180,X into $7F0580[prio*0x80 + obj*2], load fn1 from $7F2001[obj*32 + 2],
// set $1C00,X = 1 and zero $1A80,X / $1A01,X / $1001,X.
// The verdict is read from the whole 128 KB image before and after: a declined invoke writes nothing, so
// "the image changed" means "accepted" (the seed poisons $1A80/$1A01/$1001 and $1180 so an accept is always
// visible). The port side is CtVmInvokeGate, the predicate the live VM calls.
// Stand-in: the port does not maintain $1C00,X, so the gate takes the live script priority as its value;
// the sweep hands the ROM the same number it hands the port.
int runSweepAct(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t before[0x20000];
  static const int OBJX[3] = { 0x04, 0x12, 0x16 };                     // objects 2, 9, 11 (X = obj*2)
  static const int CUR[6]  = { 0x00, 0x01, 0x02, 0x03, 0x07, 0x0F };   // both sides of CMP #02
  // ($1C01, $1100, $1000) -- each guard on its own, plus the low-bit controls that must not gate.
  static const int G1C01[9] = { 0x00, 0x01, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
  static const int G1100[9] = { 0x04, 0x04, 0x04, 0x80, 0x84, 0x7F, 0x04, 0x04, 0x04 };
  static const int G1000[9] = { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x80, 0x91, 0x7F };
  static const int ENTRY[2]   = { 0x5AC5, 0x3154 };   // activate / touch -- the same prologue
  static const int MINPRIO[2] = { 2, 3 };             // ...with the ROM's two immediates
  int ok = 0, bad = 0, calls = 0, lost = 0, shown = 0;
  int nAcc = 0, nDec = 0, armAcc[9] = { 0, 0, 0, 0, 0, 0, 0, 0, 0 }, entAcc[2] = { 0, 0 };
  for (int en = 0; en < 2; en++)
  for (int t = 0; t < 3; t++)
   for (int c = 0; c < 6; c++)
    for (int g = 0; g < 9; g++) {
      uint8_t* r = s->ram;
      int tx = OBJX[t];
      r[FV_TOUCH_LATCH] = (uint8_t)tx; r[0x01EC] = 0x00;              // the latched target
      r[FV_OBJ_LEVEL + tx] = (uint8_t)CUR[c];
      r[FV_OBJ_CALL_BUSY + tx] = (uint8_t)G1C01[g];
      r[FV_OBJ_STATE + tx] = (uint8_t)G1100[g];
      r[FV_OBJ_SCHED_PERIOD + tx] = (uint8_t)G1000[g];
      r[FV_OBJ_IP + tx] = 0x37; r[FV_OBJ_IP + 1 + tx] = 0x13;           // a distinct current IP
      r[FV_OBJ_LEG_ARMED + tx] = 0x5A; r[FV_OBJ_STEP_TICKET + tx] = 0x5A; r[FV_OBJ_SCHED_COUNTDOWN + tx] = 0x5A;   // poison: the three STZs
      for (int k = 0; k < 16; k++) {                          // the object's 16-entry fn table
        int e = 0x12001 + tx * 16 + k * 2;                    // $7F2001 + obj*32 + k*2
        r[e] = (uint8_t)(0x40 + k); r[e + 1] = (uint8_t)(0x0A + t);
      }
      for (int k = 0; k < 0x800; k++) r[FV_CALL_SAVE + k] = (uint8_t)(k * 7 + 3);  // the return-stack page
      r[FR_SCRIPT_REQUEST_FLAGS] |= 0x02;                                     // C0/31B1 inert by its own gate -- seeded
                                                             // before the snapshot, or iteration 0 reads
                                                             // its own store as a ROM write
      memcpy(before, r, 0x20000);
      int mine = CtVmInvokeGate(r, tx / 2, CUR[c], MINPRIO[en]);   // the port: the live predicate
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
      s->cpu->waiting = false; s->cpu->stopped = false; s->cpu->c = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xC0; s->cpu->pc = (uint16_t)ENTRY[en];
      if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 200000) < 0) { lost++; continue; }
      calls++;
      int romAcc = 0;                                          // a decline writes nothing at all
      for (int q = 0; q < 0x20000 && !romAcc; q++)
        if ((q < 0x01F4 || q >= 0x0200) && before[q] != r[q]) romAcc = 1;   // minus the stack headroom
      if (romAcc) { nAcc++; armAcc[g]++; entAcc[en]++; } else nDec++;
      if ((mine != 0) == (romAcc != 0)) ok++;
      else { bad++;
        if (shown < 10) { shown++;
          printf("  sweepact MISMATCH: entry %04X obj%d cur=%02X 1C01=%02X 1100=%02X 1000=%02X -> ours=%d rom=%d\n",
                 ENTRY[en], tx / 2, CUR[c], G1C01[g], G1100[g], G1000[g], mine, romAcc); } }
    }
  printf("sweepact: CtVmInvokeGate vs micro-executed C0/5AC5 + C0/3154 -> %d/%d verdicts exact over the whole "
         "128KB accept/decline image (%d mismatch, %d lost)\n", ok, calls, bad, lost);
  printf("  accepted %d (activate %d, touch %d), declined %d | accepts per arm: clean %d, $1C01 %d/%d, $1100 %d/%d/%d, $1000 %d/%d/%d\n",
         nAcc, entAcc[0], entAcc[1], nDec, armAcc[0], armAcc[1], armAcc[2], armAcc[3], armAcc[4], armAcc[5],
         armAcc[6], armAcc[7], armAcc[8]);
  if (!nAcc || !nDec) printf("  sweepact WARNING: an arm was never exercised\n");
  CtOracleDestroy(s); free(rom);
  return (bad || lost || !nAcc || !nDec) ? 1 : 0;
}

// --sweepops: one case's seeds -- the script and the WRAM every opcode's arms select on, off the (ii, ov, sv) grid.
// Moved out of runSweepOps unchanged (D8).
static void sweepOpsSeedCase(Snes* s, const uint8_t* rom, uint8_t* r, const CtVmOpInfo* OPS, int oi, int ii, int ov, int sv,
                             int idx, int oper, int st, const int IP) {
  (void)s; (void)ii;
  // ---- the script: the opcode plus four operand bytes, so even 0x4A's five-byte form is fed
  r[FV_SCRIPT_IMAGE + 1 + IP] = (uint8_t)OPS[oi].op;
  r[FV_SCRIPT_IMAGE + 1 + IP + 1] = (uint8_t)oper;
  r[FV_SCRIPT_IMAGE + 1 + IP + 2] = 0x7E;                 // op 0x4A pointer MID -> bank $7E when used
  r[FV_SCRIPT_IMAGE + 1 + IP + 3] = 0x7E;                 // op 0x4A pointer bank
  r[FV_SCRIPT_IMAGE + 1 + IP + 4] = (uint8_t)(0xA0 + sv); // op 0x4A value
  // ---- per-object state the arms select on
  r[FR_CURRENT_OBJECT] = (uint8_t)idx; r[FR_CURRENT_OBJECT + 1] = 0x00;
  // $7F2000 is the object count: C0/5B95 scans candidates from (it * 2) downwards, so every opcode
  // that reaches the actor collision depends on it. Seeded here for every case, so a value set in one
  // opcode's block cannot leak into the next.
  r[FV_SCRIPT_IMAGE] = 0x08;
  r[FV_OBJ_ANIM_OP_STATE + idx] = (uint8_t)st;             // op 0xAB's arm selector
  // ops 0xBA/0xBC/0xBD compare this counter against $08/$10/$20, so it must reach values below,
  // equal to and above those limits, or two of their three arms never run.
  r[FV_OBJ_WAIT_COUNT + idx] = (uint8_t)(sv == 0 ? 0x00 : sv == 1 ? 0x08 : sv == 2 ? 0x10 :
                               sv == 3 ? 0x20 : 0x40);   // op 0xAD's counter
  r[FV_OBJ_LEVEL + idx] = (uint8_t)st;              // op 0x00's priority
  r[FV_OBJ_ANIM_ONCE_ID + idx] = 0x02;                     // op 0xAB's "same id?" comparand
  r[FV_OBJ_ANIM_PLAY + idx] = (uint8_t)(sv & 1);        // op 0xAB's conditional-$1680 gate
  r[FV_OBJ_ANIM_MODE + idx] = (uint8_t)(sv == 2 ? 0xFF : 0x30);
  r[FV_OBJ_ANIM_PHASE + idx] = 0x5A; r[FV_OBJ_ANIM_TIMER + idx] = 0x5A;          // poison
  r[FV_OBJ_SCHED_PERIOD + idx] = (uint8_t)(0x80 | sv);     // op 0x87's bit-7 carry-over
  // ops 0x0B/0x0C read-modify-write $1000 at the operand's object, and 0x0B's carry turns on whether
  // that target is self, which the grid reaches because OPER carries 0x02 and IDX is 0x02. Seed the
  // operand's slot on both sides of bit 7 so the OR and the AND are each observable.
  r[FV_OBJ_SCHED_PERIOD + oper] = (uint8_t)((sv & 1) ? 0x80 : 0x00);
  r[FV_OBJ_CALL_BUSY + idx] = 0x5A;                     // ops 0x08/0x09 write it
  r[FV_OBJ_SCHED_COUNTDOWN + idx] = 0x5A; r[FV_OBJ_SPEED + idx] = 0x5A;
  r[FV_POKE_PTR] = 0x5A; r[FV_POKE_PTR + 1] = 0x5A; r[FV_POKE_PTR + 2] = 0x5A; r[0x01D9] = 0x5A;
  r[FR_PLAYER_CONTROL] = 0x5A; r[0x10000] = 0x5A;
  // op 0x00's $7F0580 ladder: one non-zero slot above the seeded priority, so both its paths run
  for (int k = 0; k < 0x400; k++) r[FV_CALL_SAVE + k] = 0x00;
  r[FV_CALL_SAVE + ((6 * 0x80 + idx) & 0xFFFF)]     = 0x3F;
  r[FV_CALL_SAVE + ((6 * 0x80 + idx + 1) & 0xFFFF)] = 0x07;      // slot[6] = $073F
  // ---- state the handlers below branch on, driven off the ov/sv grid so that every arm is
  // reached rather than merely compiled.
  r[FV_OBJ_PRIO_MODE + idx] = (uint8_t)((sv & 1) ? 0x80 : 0x00);      // op 0x8B's priority-block gate (bit 7)
  // op 0x8B indexes the collision planes by the word $01D9|$01DA<<8, and its two operands are the
  // script bytes at IP+1 and IP+2, so seed the cell it will land on, with bit 6 set in one plane and
  // clear in the other, swapped by sv, so both 0x20 and 0x30 come out.
  { int t8b = (oper | (0x7E << 8)) & 0xFFFF;
    r[FR_TILE_PROP1 + t8b] = (uint8_t)((sv & 1) ? 0x40 : 0x00);
    r[FR_TILE_PROP2 + t8b] = (uint8_t)((sv & 2) ? 0x40 : 0x00); }
  // op 0x8E writes $0F80 unconditionally and $0F01/$1601 on both arms; all three are poisoned so the
  // writes are graded. Its bit-7 arm indexes the tile planes by the object's current tile
  // ($1801|$1881<<8), a different cell from the one op 0x8B computes from its operands, so that one is
  // seeded too, with bit 6 set in one plane and clear in the other so both $30 and $20 come out.
  r[0x0F01 + idx] = 0x5A;
  r[FV_OBJ_COLLISION_FLAGS + idx] = 0x5A; r[FV_OBJ_STATIC_FRAME + idx] = 0x5A; r[FV_OBJ_VISIBLE + idx] = 0x5A;
  // ---- the two conditional branches need a usable mode byte. The shared operand at IP+3 is $7E (op
  // 0x4A's pointer bank), and C0/6467 is a 16-entry table, so $7E would send every case off the end.
  // Modes 0..15 are driven off the grid. Bit 7 is set on half of them for op 0x16 only, where it is
  // not part of the mode but selects the $7F0100 page and is masked away; op 0x12 uses the byte raw,
  // so bit 7 there would only make the mode off-table.
  if (OPS[oi].op == FOP_IF_LOCAL_BYTE) r[FV_SCRIPT_IMAGE + 1 + IP + 3] = (uint8_t)((sv * 3 + ov) & 0x0F);
  if (OPS[oi].op == FOP_IF_GLOBAL_BYTE)
    r[FV_SCRIPT_IMAGE + 1 + IP + 3] = (uint8_t)(((sv * 3 + ov) & 0x0F) | ((ov & 1) ? 0x80 : 0x00));
  // the compared operands: the local array C0/62ED reads at $7F0200 + var*2 and the global byte
  // C0/6410/6427 reads at $7F0000 + index (+$100 on the bit-7 arm).
  // Note: one seed is $FF on purpose. Op 0x72 is a 16-bit `INC`, whose high byte changes only when
  // the low byte carries, so $FF is the only input that tells a 16-bit increment from an 8-bit one.
  r[FV_LOCAL_VARS + ((oper * 2) & 0xFFFF)] = (uint8_t)(sv == 4 ? 0xFF : 0xA0 + sv);
  // ops 0x72 and 0x76 are 16-bit writers of this array, so the byte above the variable is an output
  // too. It is poisoned, or a port that made them 8-bit would compare equal here.
  r[FV_LOCAL_VARS + ((oper * 2 + 1) & 0xFFFF)] = 0x5A;
  r[0x10000 + oper] = (uint8_t)(0xA0 + sv);
  r[0x10000 + oper + 0x100] = (uint8_t)(0x5A + sv);
  // Note: $01DA and $01DC must differ. They are the high bytes the 16-bit predicate modes 8-15 read and
  // neither opcode writes them, so equal seeds would collapse every wide compare onto its 8-bit twin
  // and leave the upper half of C0/6467 ungraded.
  r[0x01DD] = 0x5A;
  r[0x01C3] = 0x5A; r[0x01C4] = 0x5A;
  // ---- the shared output poison, taken from this mode's own poison-audit line. Every address below
  // is written by some handler here and read by none, so a value no handler produces makes a missing
  // write visible. It is placed before the $8E tile cell is derived below, so that derivation sees
  // the poisoned tile rather than a value the previous case's oracle run left behind.
  { static const int OUT1[] = { 0x0C00, 0x0C01, 0x1600, 0x1800, 0x1801, 0x1880, 0x1881,
                                0x1900, 0x1980 };
    for (int k = 0; k < (int)(sizeof(OUT1)/sizeof(OUT1[0])); k++) r[OUT1[k] + idx] = 0x5A;
    r[FV_OBJ_STEP_FREE + idx] = 0x5A;                             // $7F0B00,X, the anim drain's phase
    // C0/ACFD's and C0/ABA2's direct-page staging. $01DA and $01DC are left out on purpose: the
    // 16-bit predicate modes read them (see the note above).
    static const int DPO[] = { 0x01DB, 0x01DE, 0x01DF, 0x01E0, 0x01E1, 0x01E2, 0x01E3, 0x01E4,
                               0x01E5, 0x01E9, 0x01EA, 0x01EF, 0x01F0, 0x01F1, 0x01F2, 0x01F3 };
    for (int k = 0; k < (int)(sizeof(DPO)/sizeof(DPO[0])); k++) r[DPO[k]] = 0x5A; }
  { int c8e = (r[MR_FIELD_OBJ_X + 1 + idx] | (r[MR_FIELD_OBJ_Y + 1 + idx] << 8)) & 0xFFFF;
    r[FR_TILE_PROP1 + c8e] = (uint8_t)((sv & 1) ? 0x40 : 0x00);
    r[FR_TILE_PROP2 + c8e] = (uint8_t)((sv & 2) ? 0x40 : 0x00); }
  // Note: $1A80 and $1780 must not share a driver: the move opcodes' done arm needs $1A80 != 0 and
  // moveArriveAnim (C0/5690) returns at once when $1780 != 0, so correlated seeds would never run the
  // arrival animation.
  // ---- op 0xFF's portable half (subcmd $90..$9F minus $96).
  if (OPS[oi].op == FOP_SCREEN_MODE) {
    // Note: never seed a subcmd below $90, nor $96. Below $90 the ROM resets the stack pointer (`3FD6 LDX #06FF /
    // TXS`) and leaves through `JSL $FD:FFF7` or a `JML`, so the oracle runs away and corrupts its RAM for every later
    // case; $96 leaves via `JML $FD:C000`. $A0-$A3 are the ROM's invalid-opcode panic. All of those trap in the port.
    // $9F runs the C2 gate's leaf 8 (`JSL $C2:8004`) and returns: its SRAM store is outside the compared image.
    // The subcmd and the state must not share an axis: the subcmd comes from the remainder of ov*5+sv
    // over the 15 portable values, the state from the quotient plus ii (which op 0xFF never reads;
    // $016D is untouched here), so every subcmd meets all four phases.
    { static const uint8_t SUBS[15] =
    { FOP_SCREEN_MODE_IRIS_OPEN, FOP_SCREEN_MODE_IRIS_CLOSE, FOP_SCREEN_MODE_WIPE_OPEN_1, FOP_SCREEN_MODE_WIPE_OPEN_2, FOP_SCREEN_MODE_WIPE_CLOSE_1, FOP_SCREEN_MODE_WIPE_CLOSE_2, FOP_SCREEN_MODE_CIRCLE_OPEN, FOP_SCREEN_MODE_CIRCLE_CLOSE,
                                        FOP_SCREEN_MODE_CIRCLE_FIXED_1, FOP_SCREEN_MODE_CIRCLE_FIXED_2, FOP_SCREEN_MODE_VORTEX, FOP_SCREEN_MODE_WINDOW_OFF, FOP_SCREEN_MODE_PUSH_DONE, FOP_SCREEN_MODE_WARP_CIRCLE, FOP_SCREEN_MODE_TITLE_FLAG };
      int k = ov * 5 + sv, ph = ((k / 15) * 2 + ii) % 4;
      int sc = SUBS[k % 15];
      r[FV_SCRIPT_IMAGE + 1 + IP + 1] = (uint8_t)sc;
      // phase 0 = start, 1 = the finish state, 2 = start-but-busy, 3 = somebody else's mode.
      // op 0x9E finishes on $0D where 0x92..0x95 finish on $03.
      r[FR_WINDOW_FX_STATE] = (uint8_t)(ph == 0 ? 0x00
                          : ph == 1 ? (sc == FOP_SCREEN_MODE_WARP_CIRCLE ? 0x0D : 0x03)
                          : ph == 2 ? 0x00 : 0x07);
      r[FV_WIPE_MODE] = (uint8_t)(ph == 2 ? 0x01 : 0x00); }
    r[FV_SCRIPT_IMAGE + 1 + IP + 2] = (uint8_t)(0x21 + ov * 7);   // the three operands $90/$97 consume
    r[FV_SCRIPT_IMAGE + 1 + IP + 3] = (uint8_t)(0x54 - ov * 3);
    r[FV_SCRIPT_IMAGE + 1 + IP + 4] = (uint8_t)(0x8A + ov * 5);
    // Note: the low bits must be non-zero on every row. TRB clears bit 7 and leaves the rest, a store
    // of 0 clears everything, and with $0128 = $80 exactly the two agree. Keyed to sv, never zero.
    r[FR_HDMAEN_SHADOW] = (uint8_t)(0x80 | (0x15 + sv * 3));    // TRB $28 clears bit 7 -- seed it set
    r[FR_SCRIPT_REQUEST_FLAGS] = (uint8_t)(0x02 | (ov * 9));           // ...and TRB $54 clears bit 1
    r[FR_INIDISP_SHADOW] = (uint8_t)(0x40 + ov);                 // the brightness the short finish zeroes
    r[FR_IRIS_CENTER_X] = 0x5A; r[FR_IRIS_CENTER_Y] = 0x5A; r[0x013C] = 0x5A; r[FR_IRIS_TARGET_RADIUS] = 0x5A;
    r[0x01DF] = 0x5A; r[FV_WIPE_STEP] = 0x5A; r[FV_WIPE_TABLE_PTR] = 0x5A; r[FV_WIPE_TABLE_PTR + 1] = 0x5A; r[FV_WIPE_TABLE_PTR + 2] = 0x5A;
    r[FR_W12SEL_SHADOW] = 0x5A; r[FR_W34SEL_SHADOW] = 0x5A; r[FR_WOBJSEL_SHADOW] = 0x5A;
    r[FR_WH2_SHADOW] = 0x5A;   // poisoned and never written: the ROM skips it between
    r[FR_WH3_SHADOW] = 0x5A;   //   $0BDB and $0BDD, so a port that clears the whole run is caught
    r[FV_TMW_SHADOW] = 0x5A; r[FV_TSW_SHADOW] = 0x5A;
  }
  // ---- op 0xE4 copies a tile rectangle, up to eight planes per call.
  if (OPS[oi].op == FOP_COPY_TILES) {
    // Note: the mask must reach all eight bits and combinations of them. C0/AF4E's tests are
    // cumulative, not exclusive (one opcode can block-move six planes and then merge two single bits),
    // so single-bit masks would miss an arm running in the wrong order or a base applied to the wrong
    // plane. These are shapes the scripts use plus the all-bits and empty cases. $3F runs all six block
    // moves and neither merge, so C0/B096's own spills to $01DF-$01E2 are not overwritten by the
    // bit-6/bit-7 blocks before the compare.
    { static const uint8_t MASK[6] = { 0x00, 0x3F, 0x41, 0x79, 0x82, 0xFF };
      r[FV_SCRIPT_IMAGE + 1 + IP + 7] = MASK[ov]; }
    // A small rect near the plane origin: width/height are (x2-x1) and (y2-y1) as separate 8-bit
    // subtractions, so the two halves of each pair are independent coordinates.
    // Note: one row must overflow 256 columns. C0/B096 advances a row by arithmetic (back up width+1,
    // add $100) while the merge blocks mask ($FF00, then OR the saved column); they differ only when
    // x1 + width + 1 crosses $100. sv 4 is that row.
    { static const uint8_t X1[5] = { 0x02, 0x00, 0x05, 0x01, 0xF0 };
      static const uint8_t Y1[5] = { 0x01, 0x00, 0x02, 0x04, 0x01 };
      static const uint8_t W[5]  = { 0x03, 0x00, 0x02, 0x05, 0x20 };   // x2 = x1 + W
      static const uint8_t H[5]  = { 0x02, 0x00, 0x04, 0x01, 0x03 };   // y2 = y1 + H
      r[FV_SCRIPT_IMAGE + 1 + IP + 1] = X1[sv];
      r[FV_SCRIPT_IMAGE + 1 + IP + 2] = Y1[sv];
      r[FV_SCRIPT_IMAGE + 1 + IP + 3] = (uint8_t)(X1[sv] + W[sv]);
      r[FV_SCRIPT_IMAGE + 1 + IP + 4] = (uint8_t)(Y1[sv] + H[sv]);
      // The destination is offset from the source in both axes, so a row-advance error that lands
      // one row off does not still copy the right bytes.
      r[FV_SCRIPT_IMAGE + 1 + IP + 5] = (uint8_t)(X1[sv] + 0x10);
      r[FV_SCRIPT_IMAGE + 1 + IP + 6] = (uint8_t)(Y1[sv] + 0x08); }
    // The six plane windows the bases name ($3000/$3040/$3080/$30C0/$7000/$7040), filled with a
    // pattern that varies per byte so a wrong base or a wrong row stride shows up, and whose bit 0 and
    // bit 1 vary independently for the two merge arms.
    for (int k = 0; k < 0x1400; k++)
      r[FR_MAP_BG1_CELLS + k] = (uint8_t)((k * 7 + (k >> 5) + ov * 13) & 0xFF);
    for (int k = 0; k < 0x0800; k++)
      r[FR_TILE_PROP1 + k] = (uint8_t)((k * 5 + (k >> 4) + sv * 11) & 0xFF);
    r[FV_TILE_COPY_SRC] = 0x5A; r[FV_TILE_COPY_SRC + 1] = 0x5A; r[FV_TILE_COPY_SRC_END] = 0x5A; r[FV_TILE_COPY_SRC_END + 1] = 0x5A;
    r[FV_TILE_COPY_DST] = 0x5A; r[FV_TILE_COPY_DST + 1] = 0x5A; r[FV_TILE_COPY_PLANE_MASK] = 0x5A; r[FV_TILE_COPY_STYLE] = 0x5A;
    r[0x01DB] = 0x5A; r[0x01DC] = 0x5A; r[0x01DD] = 0x5A; r[0x01DE] = 0x5A;
    r[0x01DF] = 0x5A; r[0x01E0] = 0x5A; r[0x01E1] = 0x5A; r[0x01E2] = 0x5A;
    r[0x01E3] = 0x5A; r[0x01E4] = 0x5A; r[0x01F0] = 0x5A; r[0x01F1] = 0x5A;
    r[FV_SCRIPT_IP_SPILL] = 0x5A; r[FV_SCRIPT_IP_SPILL + 1] = 0x5A; r[0x01D9] = 0x5A;
    r[FR_TRANSFER_REQ] = (uint8_t)(0x05 + ov);   // 0xE4 must not touch it; 0xE5 sets bit 5
  }
  // ---- the mover neighbourhood. All eight park on their own opcode and only one arm of each
  // consumes the bytes, so the grid has to reach every arm through per-object state.
  if (OPS[oi].op == FOP_WALK_TO_TILE_LOCAL || OPS[oi].op == FOP_MOVE_TO_TILE_LOCAL || OPS[oi].op == FOP_MOVE_HEADING_LOCAL ||
      OPS[oi].op == FOP_WALK_TO_TILE_TIMED || OPS[oi].op == FOP_MOVE_TO_TILE || OPS[oi].op == FOP_MOVE_TO_OBJ ||
          OPS[oi].op == FOP_MOVE_TO_PARTY || OPS[oi].op == FOP_WALK_TO_OBJ_TIMED ||
      OPS[oi].op == FOP_WALK_TO_PARTY_TIMED || OPS[oi].op == FOP_WALK_TO_PARTY_OR_VIEW ||
      OPS[oi].op == FOP_WALK_TO_OBJ || OPS[oi].op == FOP_WALK_TO_PARTY ||
      OPS[oi].op == FOP_FOLLOW_OBJ || OPS[oi].op == FOP_FOLLOW_PARTY) {
    // Note: $1A01 and $1A80 must not share a driver: the legged members split on both, and the three
    // exits (busy-park / leg-drain / start) need all three combinations.
    r[FV_OBJ_STEP_TICKET + idx] = (uint8_t)((sv == 0) ? 0x07 : 0x00);
    r[FV_OBJ_LEG_ARMED + idx] = (uint8_t)((sv == 0 || sv == 1) ? 0x03 : 0x00);
    // $1C81 bit 0 gates C0/305D (0x97/0xA1) and bit 1 gates C0/30B3 (0x9E/0x9F/0x98/0x99);
    // op 0x8F tests neither.
    r[FV_OBJ_SNAP_FLAGS + idx] = (uint8_t)((ov & 1) ? 0x03 : 0x00);
    r[FV_OBJ_SCHED_PERIOD + idx] = (uint8_t)(0x04 + ov);
    r[FV_SCRIPT_IMAGE + 1 + IP + 1] = (uint8_t)((OPS[oi].op == FOP_MOVE_TO_PARTY || OPS[oi].op == FOP_WALK_TO_PARTY_TIMED ||
                                     OPS[oi].op == FOP_WALK_TO_PARTY_OR_VIEW || OPS[oi].op == FOP_WALK_TO_PARTY ||
                                     OPS[oi].op == FOP_FOLLOW_PARTY) ? ((ov % 3) * 2) : (0x06 + (ov % 3) * 2));
    r[FV_SCRIPT_IMAGE + 1 + IP + 2] = (uint8_t)(0x03 + ov);            // the legged pair's duration
    // Only the objects this family can name are touched: the sweep carries one RAM image from case to
    // case, so wider writes would leak into the next opcode. The three slots resolve to objects 6, $0A
    // and $0E and the raw form names 6, 8 and $0A, so this set covers every target either mode produces.
    { r[FV_PARTY_LEAD] = 0x06; r[FV_PARTY_MEMBER2] = 0x0A; r[FV_PARTY_MEMBER3] = 0x0E;
      static const int OBJ[4] = { 0x06, 0x08, 0x0A, 0x0E };
      // Adjacency is a three-way test (equal / +1 / -1) and each branch needs a row where it alone
      // decides: self sits at ($14,$1A), so $13 and $19 exercise the -1 branch. Most targets are far, so
      // the step arm (C0/5B95) runs; C0/30B3 runs only when the object is already adjacent and $1C81
      // bit 1 is set, and object $0A, force-aligned below, carries that coverage on its own.
      static const uint8_t TX[6] = { 0x14, 0x2A, 0x13, 0x35, 0x22, 0x08 };
      static const uint8_t TY[6] = { 0x30, 0x19, 0x40, 0x19, 0x1A, 0x27 };
      for (int q = 0; q < 4; q++) {
        int k = OBJ[q];
        // Bit 7 flags the target inactive -- the arm where the three siblings diverge
        // (nothing / self+$1A80 / self). Unreachable without it.
        r[FV_OBJ_STATE + k] = (uint8_t)(((q + sv) % 4 == 0) ? 0x80 : 0x02);
        r[MR_FIELD_OBJ_X + k] = (uint8_t)(k * 3);  r[MR_FIELD_OBJ_X + 1 + k] = TX[(q + ov) % 6];
        r[MR_FIELD_OBJ_Y + k] = (uint8_t)(k * 5);  r[MR_FIELD_OBJ_Y + 1 + k] = TY[(q + sv) % 6];
        r[FV_OBJ_ANIM_MODE + k] = 0x30; r[FV_OBJ_ANIM_PHASE + k] = 0x5A; r[FV_OBJ_ANIM_TIMER + k] = 0x5A;
        r[FV_OBJ_ANIM_PLAY + k] = (uint8_t)(((q + ov) & 3) ? 0x00 : 0x01);
      } }
    // Note: C0/5B95's own inputs must be seeded, not inherited. Every step arm calls it, and it scans
    // candidates from $7F2000*2 downwards testing $0F00 / $1100 bit 7 / not-self / $1B01 bit 0,
    // spilling the winner to $01E9; left to leftovers, the arm it reaches would depend on the previous
    // opcode.
    r[FV_OBJ_COLLISION_FLAGS + idx] = (uint8_t)((sv & 1) ? 0x02 : 0x00);   // 5BA3 gate: bit 1 arms the scan
    for (int k = 0; k <= 0x10; k += 2) {
      r[0x0F00 + k] = (uint8_t)(((k >> 1) + ov) % 3 ? 0x01 : 0x00);   // active
      r[FV_OBJ_SOLID + k] = (uint8_t)(((k >> 1) + sv) % 3 ? 0x01 : 0x00);   // solid
      // ...with positions near self: C0/5B95 reports blocked only when a candidate's box overlaps, so
      // candidates parked wherever the previous case left them make the +$30 heading nudge unreachable.
      if (k != 0x06 && k != 0x08 && k != 0x0A && k != 0x0E) {
        r[MR_FIELD_OBJ_X + k] = (uint8_t)(0x08 + ((k * 3 + ov) & 0x1F));
        r[MR_FIELD_OBJ_X + 1 + k] = (uint8_t)(0x14 + ((k >> 2) & 1));
        r[MR_FIELD_OBJ_Y + k] = (uint8_t)(0x08 + ((k * 5 + sv) & 0x1F));
        r[MR_FIELD_OBJ_Y + 1 + k] = 0x1A;
      }
      if (k != 0x06 && k != 0x08 && k != 0x0A && k != 0x0E)
        r[FV_OBJ_STATE + k] = (uint8_t)(((k >> 1) + sv) % 5 == 0 ? 0x80 : 0x02);
    }
    r[0x0F00 + idx] = 0x01;                                // 5B99: an inactive mover exits early
    r[FV_OBJ_ANIM_PLAY + idx] = (uint8_t)((ov & 2) ? 0x01 : 0x00);   // moveArriveAnim's own gate, on self
    r[FV_OBJ_ANIM_MODE + idx] = 0x30; r[FV_OBJ_ANIM_PHASE + idx] = 0x5A; r[FV_OBJ_ANIM_TIMER + idx] = 0x5A;
    // Self's tile, with a varying sub-tile half so C0/30B3's $FFF0 masking is exercised: it compares
    // the 16-bit positions masked to $FFF0, so with multiples of $10 in the low byte the mask would be
    // a no-op. The $08 offset makes it bite.
    r[MR_FIELD_OBJ_X + idx] = (uint8_t)(0x08 + ov * 0x20); r[MR_FIELD_OBJ_X + 1 + idx] = 0x14;
    r[MR_FIELD_OBJ_Y + idx] = (uint8_t)(0x08 + sv * 0x30); r[MR_FIELD_OBJ_Y + 1 + idx] = 0x1A;
    // One target is aligned with self: C0/30B3 compares the positions masked to $FFF0, and its CLC exit
    // (aligned, caller completes) needs both axes equal; that row grades its $1900/$1980 pre-clear, its
    // return value and its mask. Object $0A is a target of both the raw form (0x9E/0x98) and the slot
    // form (0x9F/0x99). Y matches on half the rows only, so the Y-adjust path stays reachable too.
    r[MR_FIELD_OBJ_X + 0x0A] = r[MR_FIELD_OBJ_X + idx]; r[MR_FIELD_OBJ_X + 1 + 0x0A] = r[MR_FIELD_OBJ_X + 1 + idx];
    r[MR_FIELD_OBJ_Y + 0x0A] = (uint8_t)((sv & 1) ? r[MR_FIELD_OBJ_Y + idx] : (r[MR_FIELD_OBJ_Y + idx] + 0x20));
    r[MR_FIELD_OBJ_Y + 1 + 0x0A] = r[MR_FIELD_OBJ_Y + 1 + idx];
    r[FV_OBJ_STATE + 0x0A] = 0x02;                               // and it must be active to be used
    // ...and one target with X misaligned but Y already equal: C0/30B3's third exit (tx != sx, then
    // ty == sy) sets $1900 and returns 1 without touching $1980, which keeps its pre-cleared value.
    // Object $06 is a target of both addressing forms (raw ov%3==0, and slot 0 -> $0197 = $06).
    r[MR_FIELD_OBJ_X + 0x06] = (uint8_t)(r[MR_FIELD_OBJ_X + idx] + 0x20);   // masked X differs
    r[MR_FIELD_OBJ_X + 1 + 0x06] = r[MR_FIELD_OBJ_X + 1 + idx];                     // ...but the tile is adjacent
    r[MR_FIELD_OBJ_Y + 0x06] = r[MR_FIELD_OBJ_Y + idx];                     // masked Y equal
    r[MR_FIELD_OBJ_Y + 1 + 0x06] = r[MR_FIELD_OBJ_Y + 1 + idx];
    r[FV_OBJ_STATE + 0x06] = 0x02;
    // op 0x8F's camera box, on the same halved bytes op 0x28 uses.
    { static const uint8_t CX[5] = { 0x20, 0x22, 0x24, 0x0C, 0x3C };
      r[FR_CAM_LEFT] = CX[sv]; r[FR_CAM_LEFT + 1] = 0x5B;
      r[FR_CAM_TOP] = CX[(sv + 2) % 5]; r[FR_CAM_TOP + 1] = 0x5B; }
    r[FV_OBJ_VEL_X + idx] = 0x5A; r[FV_OBJ_VEL_Y + idx] = 0x5A;
    // Note: $1600 must hold a legal facing (0..3), not poison. C0/5B95 reads it at 5BA9 and does "ASL
    // A / STA $D9" with no mask, then 5BE4 "LDX $D9" / 5BE6 "JSR ($5BF2,X)" dispatches through it; a $5A
    // would index past the four-entry table and the oracle would run away, corrupting its RAM for every
    // later case. Ops 0xA1/0x9E/0x9F never write $1600, so they run 5B95 against whatever is here.
    r[FV_OBJ_FACING + idx] = (uint8_t)(ov & 3);
    r[0x01E3] = 0x5A; r[0x01E4] = 0x5A;   // ops 0xB5/0xB6's `STY $E3`, 16-bit
    r[0x01E9] = 0x5A; r[0x01EA] = 0x5A; r[0x01DB] = 0x5A; r[0x01DD] = 0x5A;
    r[FV_HEADING_TARGET_X] = 0x5A; r[FV_HEADING_TARGET_Y] = 0x5A;
  }
  if (OPS[oi].op == FOP_WALK_TO_TILE_LOCAL || OPS[oi].op == FOP_MOVE_TO_TILE_LOCAL || OPS[oi].op == FOP_MOVE_HEADING_LOCAL) {
    // op 0x97 reads both targets through the scene-var array, so the array must hold tile values that
    // straddle the object's own tile; otherwise every case is "arrived" or none is, and the four-way
    // arm split collapses.
    for (int k = 0; k < 0x200; k++)
      r[FV_LOCAL_VARS + k] = (uint8_t)((k & 1) ? 0x5A : (0x1C + ((k + ov) & 0x0F)));
    r[FV_SCRIPT_IMAGE + 1 + IP + 1] = (uint8_t)(0x02 + ov * 2);
    r[FV_SCRIPT_IMAGE + 1 + IP + 2] = (uint8_t)(0x03 + ov * 2);
  }
  if (OPS[oi].op == FOP_WALK_TO_TILE_TIMED || OPS[oi].op == FOP_MOVE_TO_TILE) {
    // The literal target tile: self's own (arrived) on one column, else far on X, on Y or on both. The ticket, the leg
    // latch and the snap gate are set after the generic lines below.
    static const uint8_t DX[4] = { 0, 5, 0, 0xF9 }, DY[4] = { 0, 0, 0xFC, 6 };
    r[FV_SCRIPT_IMAGE + 1 + IP + 1] = (uint8_t)(0x14 + DX[ov & 3]);
    r[FV_SCRIPT_IMAGE + 1 + IP + 2] = (uint8_t)(0x1A + DY[ov & 3]);
    r[FV_SCRIPT_IMAGE + 1 + IP + 3] = (uint8_t)(0x0B + ov);   // op 0x9A's duration
  }
  if (OPS[oi].op == FOP_WALK_HEADING || OPS[oi].op == FOP_WALK_TO_TILE || OPS[oi].op == FOP_WALK_TO_TILE_LOCAL ||
      OPS[oi].op == FOP_MOVE_HEADING)
    r[FV_OBJ_ANIM_PLAY + idx] = (uint8_t)(ov & 1);
  r[FV_OBJ_LEG_ARMED + idx] = (uint8_t)(sv & 1);                      // op 0x92's in-progress flag
  r[FV_OBJ_STEP_TICKET + idx] = (uint8_t)(ov & 1);                      // ...and the mover ticket it tests
  r[FV_OBJ_SNAP_FLAGS + idx] = (uint8_t)(sv & 1);                      // op 0x96's snap-to-centre opt-in
  // ...and bit 1 back on for the mover family, after the generic line above (which runs later in this
  // function than their own block and clears it). Bit 0 gates C0/305D and bit 1 gates C0/30B3; without
  // bit 1 C0/30B3 is never called.
  if (OPS[oi].op == FOP_MOVE_TO_OBJ || OPS[oi].op == FOP_MOVE_TO_PARTY || OPS[oi].op == FOP_WALK_TO_OBJ_TIMED ||
      OPS[oi].op == FOP_WALK_TO_PARTY_TIMED ||
      OPS[oi].op == FOP_WALK_TO_OBJ || OPS[oi].op == FOP_WALK_TO_PARTY || OPS[oi].op == FOP_FOLLOW_OBJ ||
          OPS[oi].op == FOP_FOLLOW_PARTY) {
    r[FV_OBJ_SNAP_FLAGS + idx] = (uint8_t)((ov & 1) ? 0x02 : 0x00);
    // ...and restore the two head flags the generic lines above also clobber. `$1A01 = ov & 1` would
    // make the ticket busy exactly when the $1C81 bit-1 gate (also `ov & 1`) is set, and a busy ticket
    // parks at the head before the gate is reached, so C0/30B3 would be unreachable for the six
    // non-legged callers. The ticket is driven from sv so the two are independent.
    r[FV_OBJ_STEP_TICKET + idx] = (uint8_t)((sv == 0) ? 0x07 : 0x00);
    r[FV_OBJ_LEG_ARMED + idx] = (uint8_t)((sv == 0 || sv == 1) ? 0x03 : 0x00);
  }
  if (OPS[oi].op == FOP_WALK_TO_TILE_TIMED || OPS[oi].op == FOP_MOVE_TO_TILE) {  // busy ticket / leg drain / start, and the snap on the arrived rows
    r[FV_OBJ_STEP_TICKET + idx] = (uint8_t)((sv == 0) ? 0x07 : 0x00);
    r[FV_OBJ_LEG_ARMED + idx] = (uint8_t)((sv == 0 || sv == 1) ? 0x03 : 0x00);
    r[FV_OBJ_SNAP_FLAGS + idx] = (uint8_t)((sv & 1) ? 0x01 : 0x00);
  }
  r[FV_SCRIPT_IP_SPILL] = 0x5A; r[FV_SCRIPT_IP_SPILL + 1] = 0x5A;                       // poison the STY $C7 IP spill
  r[0x01EE] = 0x5A; r[0x01DA] = 0x5A;                       // ...and the heading / tile-Y scratch
  // ...and only then the two high bytes the 16-bit predicate modes read. This must come after the
  // $01DA poison above, which would otherwise reset it (see the $01DA / $01DC note above).
  r[0x01DA] = 0x01; r[0x01DC] = 0x02;
  // ---- op 0xBB's four arms. $012D is a required precondition, not a selector: C0/3572's BNE
  // continues when it is non-zero, and falling through (== 0) runs the ROM's panic handler, which
  // never returns (`3570 3572 3574 3577 2E1E ...`). $0129 (a request already in flight) and
  // $7F0A00+idx (ours completed) pick between park / issue / consume.
  r[FV_STRING_TABLE_PTR + 2] = 0x01;
  // op 0xB8 writes $012B/$012C/$012D, so they must be poisoned for it even though op 0xBB needs $012D
  // non-zero as an input. Both hold: 0xB8 runs before anything reads them.
  if (OPS[oi].op == FOP_SET_STRING_TABLE) { r[FV_STRING_TABLE_PTR] = 0x5A; r[FV_STRING_TABLE_PTR + 1] = 0x5A; r[FV_STRING_TABLE_PTR + 2] = 0x5A; }
  // ops 0x48/0x49 read through a script-supplied 24-bit pointer; the shared operands make
  // it $7E7E?? which is real WRAM in the flat image, so seed a recognisable pair there.
  if (OPS[oi].op == FOP_LOCAL_PEEK_BYTE || OPS[oi].op == FOP_LOCAL_PEEK_WORD) {
    r[FV_PEEK_PTR] = 0x5A; r[FV_PEEK_PTR + 1] = 0x5A; r[FV_PEEK_PTR + 2] = 0x5A;
    r[0x7E00 + (sv & 7)] = (uint8_t)(0xC3 + sv); r[0x7E01 + (sv & 7)] = (uint8_t)(0xD4 + sv);
  }
  r[MR_FIELD_TEXTBOX_STATE] = (uint8_t)((sv == 1) ? 0x01 : 0x00);
  r[FV_OBJ_TEXTBOX_LATCH + idx] = (uint8_t)((sv == 2) ? 0x01 : 0x00);
  r[FR_TEXTBOX_STRING_ID] = 0x5A; r[FR_TEXTBOX_SPEAKER_OBJ] = 0x5A; r[0x0132] = 0x5A; r[FR_TEXTBOX_POS_REQ] = 0x5A;   // $0130 poisoned: the 3 variants differ only in what they store there
  r[FR_SCRIPT_REQUEST_FLAGS] = (uint8_t)(0x20 | (sv & 1));   // TRB must clear bit 5 and leave the rest alone
  r[FV_OBJ_STATE + oper] = 0x5A; r[FV_OBJ_VISIBLE + oper] = 0x5A;         // ops 0x0A/0x7C/0x7D write the operand's object
  // op 0xEE reads $2143, which is not WRAM: it is the SPC700's output mailbox, served to the CPU from
  // apu->outPorts[3]. Seed it on both sides of the `AND #0F` test (sv*3 gives low nibbles 0,3,6,C,5, so
  // the advance arm and the park arm both run) and hand the port the same byte via g_ctApuPort3.
  { uint8_t a3 = (uint8_t)(sv * 3); s->apu->outPorts[3] = a3; g_ctApuPort3 = a3; }
  // op 0xED reads $2141 whole, where its sibling 0xEE masks $2143 with `AND #0F`. $30 (non-zero byte,
  // zero low nibble) is the value that tells the two apart; $00 and $37 exercise both arms.
  { uint8_t a1 = (uint8_t)(sv == 0 ? 0x00 : sv == 1 ? 0x30 : 0x37);
    s->apu->outPorts[1] = a1; g_ctApuPort1 = a1; }
  // 0x18 branches on the storyline byte $7F0000; drive it both sides of the operand.
  r[0x10000] = (uint8_t)(sv < 2 ? 0x00 : 0xF0);
  r[FR_ACK_FADE_FLAGS] = (uint8_t)((sv & 1) ? 0x02 : 0x00);   // 0xF2 parks on bit 1, 0xF3 on bit 3
  r[FR_INIDISP_SHADOW] = 0x5A; r[FV_BRIGHT_FADE_TARGET] = 0x5A; r[FV_BRIGHT_FADE_RATE] = 0x5A; r[FV_BRIGHT_FADE_COUNTDOWN] = 0x5A;
  // ---- op 0x8D's outputs are poisoned (OUT1 above): this sweep reuses one RAM image across all
  // cases, so the previous case's oracle run leaves $7E in $1801, and a port that dropped the high
  // half of the 16-bit `4C31 STA $1800,X` would compare equal to it.
  // ---- op 0x80's world. Its arm is chosen by party membership ($7E2980-2982) and, for the two
  // follower slots, by whether a leader exists, state nothing else here touches; unseeded, every
  // case would take the not-in-party arm.
  if (OPS[oi].op == FOP_LOAD_PC || OPS[oi].op == FOP_LOAD_CRONO || OPS[oi].op == FOP_LOAD_MARLE || OPS[oi].op == FOP_LOAD_LUCCA ||
      OPS[oi].op == FOP_LOAD_FROG || OPS[oi].op == FOP_LOAD_ROBO || OPS[oi].op == FOP_LOAD_AYLA || OPS[oi].op == FOP_LOAD_MAGUS) {
    // The seven immediates carry their PC id in the opcode, so the party array has to be keyed on
    // that id rather than on the script operand op 0x80 reads.
    int pcid = OPS[oi].op == FOP_LOAD_PC ? oper :
               OPS[oi].op == FOP_LOAD_CRONO ? 0 : OPS[oi].op == FOP_LOAD_MARLE ? 1 : OPS[oi].op == FOP_LOAD_LUCCA ? 2 :
               OPS[oi].op == FOP_LOAD_ROBO ? 3 : OPS[oi].op == FOP_LOAD_FROG ? 4 : OPS[oi].op == FOP_LOAD_AYLA ? 5 : 6;
    r[BR_PARTY_CHAR_ID] = 0xE0; r[BR_PARTY_CHAR_ID + 1] = 0xE1; r[BR_PARTY_CHAR_ID + 2] = 0xE2;   // ids no OPER value can equal
    if (sv == 1) r[BR_PARTY_CHAR_ID] = (uint8_t)pcid;                 // -> slot 0, the leader
    if (sv == 2 || sv == 4) r[BR_PARTY_CHAR_ID + 1] = (uint8_t)pcid;      // -> slot 1
    if (sv == 3) r[BR_PARTY_CHAR_ID + 2] = (uint8_t)pcid;                 // -> slot 2
    // $0197 bit 7 = no leader (435E BMI). Driven so that both the follow arm and the default fallback
    // run for each follower slot: sv 4 kills the leader for slot 1, and ii does it for slot 2.
    int noLead = (sv == 4) || (ii == 1 && sv == 3);
    r[FV_PARTY_LEAD] = (uint8_t)(noLead ? 0x80 : 0x04);   // an input for slots 1/2, an output for 0
    r[FV_JOINER_ANIMATES_FIRST] = (uint8_t)(sv & 1);                          // the $78 block, taken both ways
    // The arrival staging the default placement reads. These are inputs (written by the
    // ChangeLocation handler C0/3B1B, not by this opcode), so they are seeded, not poisoned.
    r[MR_FIELD_LEAD_TILE_X] = 0x11; r[MR_FIELD_LEAD_TILE_Y] = 0x22; r[MR_FIELD_LEAD_FACING] = (uint8_t)(sv * 3);
    // The leader object the follow arm copies from ($0197 = 4 above).
    r[MR_FIELD_OBJ_X + 4] = 0x34; r[MR_FIELD_OBJ_X + 1 + 4] = 0x12;
    r[MR_FIELD_OBJ_Y + 4] = 0x78; r[MR_FIELD_OBJ_Y + 1 + 4] = 0x56; r[FV_OBJ_FACING + 4] = 0x03;
    // Note: $0198/$019A/$019C are not poisoned. They are the high halves of the three 16-bit `STX
    // $97/$99/$9B` spills, so the ROM writes 0 into them and a port that skipped the write compares
    // equal (the poison audit names all three). But they are also inputs: `436E LDX $97` and `437D LDX
    // $97` are 16-bit loads, so a $5A there makes the ROM read bank-0 addresses above $2000 (MMIO/ROM)
    // that a flat 128 KB WRAM image cannot represent. They are seeded to 0, the only value the engine
    // produces, and left in the audit's residue. $0197 is absent too: slots 1 and 2 read it.
    r[FV_PARTY_LEAD + 1] = 0x00; r[0x019A] = 0x00; r[0x019C] = 0x00;
    static const int O80[] = { 0x0B89, 0x0B8A, 0x0B8B, 0x0B8C, 0x018D, 0x018E, 0x018F, 0x0190,
                               0x0191, 0x0192, 0x0193, 0x01AB, 0x01AC, 0x01AD,
                               0x0199, 0x019B, 0x01BF, 0x01C0 };
    for (int k = 0; k < (int)(sizeof(O80)/sizeof(O80[0])); k++) r[O80[k]] = 0x5A;
    static const int P80[] = { 0x0D00, 0x0D01, 0x1700, 0x1701, 0x1000, 0x1100, 0x1101, 0x1C80,
                               0x1A81, 0x1B01, 0x1601, 0x1280, 0x1281, 0x1200, 0x1380, 0x1381,
                               0x1300, 0x1400, 0x1401, 0x1480, 0x1481, 0x1500, 0x1501, 0x1580,
                               0x1581, 0x1201, 0x1901 };
    for (int k = 0; k < (int)(sizeof(P80)/sizeof(P80[0])); k++) r[P80[k] + idx] = 0x5A;
    r[FV_SCRIPT_IP_SPILL] = 0x5A; r[FV_SCRIPT_IP_SPILL + 1] = 0x5A;                     // 4496's STY $C7 spill
  }
  // ---- the call family (0x02/0x03/0x05/0x06/0x07). The target's live IP must be non-zero, or the
  // `STA $7F0580,X` that saves it writes 0 over the cleared ladder and grades nothing; its priority
  // must vary so the call, defer and same-level arms are reachable; and one sv must leave the defer
  // slot occupied, because `6057 BNE ->6078` skips both the $E3 staging and the park on that path.
  if (OPS[oi].op == FOP_CALL || OPS[oi].op == FOP_CALL_WAIT_START || OPS[oi].op == FOP_CALL_PARTY ||
      OPS[oi].op == FOP_CALL_PARTY_WAIT_START || OPS[oi].op == FOP_CALL_PARTY_WAIT_END) {
    int tg[2] = { oper, 0x04 };                  // 0x02/0x03 name it directly, the rest via $97
    for (int k = 0; k < 2; k++) {
      int t = tg[k];
      r[FV_OBJ_IP + t] = (uint8_t)(0x40 + sv); r[FV_OBJ_IP + 1 + t] = 0x0E;   // a live IP worth saving
      r[FV_OBJ_LEVEL + t] = (uint8_t)(sv < 2 ? 0x0F : sv == 2 ? 0x07 : 0x02);
      r[FV_OBJ_LEG_ARMED + t] = 0x5A; r[FV_OBJ_STEP_TICKET + t] = 0x5A;
    }
    // operand 2 is $7E by default -> priority 7, slot $E. Occupy $7F0580 + 7*128 + tgt on one
    // sv so the defer arm meets a taken slot as well as a free one.
    for (int k = 0; k < 2; k++)
      if (sv == 3) { int e = 0x10580 + ((7 * 128 + tg[k]) & 0xFFFF);
                     r[e] = 0x11; r[e + 1] = 0x22; }
  }
  // ---- the party-slot calls 0x05/0x06/0x07 resolve their target from $0197 + slot. sv decides
  // whether that slot is empty (bit 7) or names a live object, so both the skip arm and the call are
  // reached; the object it names is idx itself on half the rows (the self-call case).
  if (OPS[oi].op == FOP_CALL_PARTY || OPS[oi].op == FOP_CALL_PARTY_WAIT_START || OPS[oi].op == FOP_CALL_PARTY_WAIT_END) {
    for (int k = 0; k < 8; k++) r[FV_PARTY_LEAD + k] = 0x80;          // every slot empty by default
    if (sv != 0) r[FV_PARTY_LEAD + (oper & 7)] = (uint8_t)((sv & 1) ? idx : 0x04);
    r[FV_OBJ_CALL_BUSY + 0x04] = (uint8_t)((sv == 2) ? 0x01 : 0x00);
    r[FV_OBJ_STATE + 0x04] = (uint8_t)((sv == 3) ? 0x80 : 0x04);
    r[FV_OBJ_LEVEL + 0x04] = 0x05; r[FV_OBJ_IP + 0x04] = 0xC7; r[FV_OBJ_IP + 1 + 0x04] = 0x0E;
    r[FV_OBJ_LEG_ARMED + 0x04] = 0x5A; r[FV_OBJ_STEP_TICKET + 0x04] = 0x5A;
  }
  // ---- the C0/3D7A neighbourhood. 0xF3 gates on $0118 bit 3; 0xE7 is a three-state counter at
  // $1D00 whose arms are 0 / 1 / anything-else. Drive both off sv so all three of 0xE7's arms and both
  // of 0xF3's run, and poison everything the five of them write.
  if (OPS[oi].op == FOP_WAIT_COLOR_MATH_FADE || OPS[oi].op == FOP_SET_AUTO_SCROLL || OPS[oi].op == FOP_COPY_TILES_REDRAW ||
      OPS[oi].op == FOP_SET_SCROLL_DRIFT || OPS[oi].op == FOP_SCROLL_TO) {
    // Note: the shared script seeds reach only IP+4, and these opcodes are five and eight bytes long.
    // Op 0xE6's mask byte must vary: a fixed $7E has bit 0 clear ($1D24 never written) and bits 1 and 2
    // both set, writing the same value; op 0xE5's $45 mask needs bit 3 of its flag byte to vary to
    // tell `& 7` from `& 0x0F`.
    r[FV_SCRIPT_IMAGE + 1 + IP + 3] = (uint8_t)(sv + 1);          // 0xE6's select mask: 1,2,3,4,5
    r[FV_SCRIPT_IMAGE + 1 + IP + 5] = (uint8_t)(0xB0 + sv);
    r[FV_SCRIPT_IMAGE + 1 + IP + 6] = (uint8_t)(0xC0 + sv);
    r[FV_SCRIPT_IMAGE + 1 + IP + 7] = (uint8_t)(sv * 5);          // 0xE5's flag byte, bit 3 both ways
    r[FR_ACK_FADE_FLAGS] = (uint8_t)((sv & 1) ? 0x08 : 0x00);
    r[FV_CAM_SEEK_STATE] = (uint8_t)(sv < 2 ? 0 : sv == 2 ? 1 : 3);
    static const int O3D[] = { 0x013E, 0x013F, 0x0140, 0x0141, 0x0142, 0x0143, 0x0144,
                               0x0145, 0x01BC, 0x1D4E, 0x1D4F, 0x1D4D, 0x1D24, 0x1D25,
                               0x1D26, 0x1D27, 0x1D28, 0x1D29, 0x1D02, 0x1D03 };
    for (int k = 0; k < (int)(sizeof(O3D)/sizeof(O3D[0])); k++) r[O3D[k]] = 0x5A;
    r[FR_TRANSFER_REQ] = (uint8_t)(0x40 | (sv & 1));   // TSB must OR bit 5 in, not overwrite
  }
  // ---- ops 0x19/0x1A/0x1C write the result word $7F0A80,X; 0x65/0x66 read-modify-write a global
  // flag byte whose page is bit 7 of operand 1, so both pages must be seeded and poisoned or the page
  // bit is untestable.
  if (OPS[oi].op == FOP_RESULT_FROM_LOCAL || OPS[oi].op == FOP_IF_RESULT_EQUALS || OPS[oi].op == FOP_RESULT_FROM_GLOBAL ||
      OPS[oi].op == FOP_GLOBAL_SET_BIT || OPS[oi].op == FOP_GLOBAL_CLEAR_BIT || OPS[oi].op == FOP_LOCAL_SET_BYTE) {
    r[FV_OBJ_RESULT + idx] = (uint8_t)(sv == 1 ? oper : 0x5A);   // 0x1A compares against operand 1
    r[FV_OBJ_RESULT + 1 + idx] = 0x5A;
    // operand 1 doubles as 0x65/0x66's bit selector: bit 7 picks the page, low nibble the
    // mask, and OPER carries 0x21 and 0xFF so both pages and both halves of the table run.
    r[0x10000 + r[FV_SCRIPT_IMAGE + 1 + IP + 2]] = (uint8_t)(0xA0 + sv);
    r[0x10100 + r[FV_SCRIPT_IMAGE + 1 + IP + 2]] = (uint8_t)(0x50 + sv);
  }
  // ---- ops 0xA8/0xA9 turn to face a target. Their same-tile fallback runs only when the two objects
  // share a tile, so the target matches this object on some rows; and 0xA9 resolves through
  // $0197+slot, which the op-0x80 block also uses, so it is seeded here for the rows that block skips.
  if (OPS[oi].op == FOP_FACE_OBJ || OPS[oi].op == FOP_FACE_PARTY) {
    int t = (OPS[oi].op == FOP_FACE_OBJ) ? oper : 0x04;
    // One row leaves the slot empty ($80): op 0xA9 does not test bit 7 the way the party-slot calls
    // do, and only an empty slot can grade that absence.
    for (int k = 0; k < 8; k++) r[FV_PARTY_LEAD + k] = (uint8_t)((sv == 4) ? 0x80 : 0x04);
    r[FV_OBJ_STATE + t] = (uint8_t)((sv == 3) ? 0x80 : 0x04);        // 55AC BMI -- the skip arm
    r[MR_FIELD_OBJ_X + 1 + t] = (uint8_t)((sv & 1) ? r[MR_FIELD_OBJ_X + 1 + idx] : 0x40);
    r[MR_FIELD_OBJ_Y + 1 + t] = (uint8_t)((sv & 1) ? r[MR_FIELD_OBJ_Y + 1 + idx] : 0x60);
    r[MR_FIELD_OBJ_X + t] = (uint8_t)(0x30 + sv); r[MR_FIELD_OBJ_Y + t] = (uint8_t)(0x90 + sv);
    r[FV_OBJ_FACING + idx] = 0x5A; r[FV_OBJ_ANIM_TIMER + idx] = 0x5A;
    r[0x01F0] = 0x5A; r[0x01F1] = 0x5A; r[FV_HEADING_TARGET_X] = 0x5A; r[FV_HEADING_TARGET_Y] = 0x5A;
  }
  // ---- the C0/68C6 assignment grid reads and writes both arrays with different index rules
  // (local = byte, doubled; global = word, raw). Seed a spread of both, and poison the destinations,
  // or an 8-bit/16-bit pair cannot be told apart.
  if (OPS[oi].op >= FOP_LOCAL_SET_WORD && OPS[oi].op <= FOP_LOCAL_SHIFT_RIGHT) {
    // The whole reachable span is seeded, not just the first $20 bytes: ops 0x53/0x54 build a 16-bit
    // global index from two operands, which lands well past $20, where a correct and a swapped index
    // would both read unseeded zeroes. The pattern is address-derived so a wrong index reads a
    // different byte. ($7F0200 is both local[0] and global[$200]: the two arrays overlap in the ROM's
    // own layout, so one fill serves both.)
    for (int k = 0; k < 0x600; k++) r[0x10000 + k] = (uint8_t)(k ^ (k >> 8) ^ 0x5A);
    // Note: this operand must reach 0 and exceed $0F. It is a local index for some members, a literal
    // for others, a mask-table index for 0x63/0x64 (masked with $0F) and a shift count for 0x6F, whose
    // do-while differs from a while only when the count is zero (the ROM then shifts 256 times).
    { static const uint8_t O1[5] = { 0x00, 0x03, 0x11, 0x07, 0x2A };
      r[FV_SCRIPT_IMAGE + 1 + IP + 1] = O1[sv]; }
    r[FV_SCRIPT_IMAGE + 1 + IP + 2] = (uint8_t)(sv + 4);
    r[FV_SCRIPT_IMAGE + 1 + IP + 3] = (uint8_t)(sv + 9);
    r[0x01D9] = 0x5A; r[0x01DA] = 0x5A;
  }
  // ---- op 0xD8 branches on $0117 bit 0 then $0118 bit 0; sv must reach all three arms, and its two
  // staged bytes at $7E2989/$7E2A1F need poisoning.
  if (OPS[oi].op == FOP_START_BATTLE) {
    r[FR_TRANSFER_REQ] = (uint8_t)((sv == 1) ? 0x01 : 0x40);
    r[FR_ACK_FADE_FLAGS] = (uint8_t)((sv == 2 || sv == 3) ? 0x01 : 0x80);
    r[BR_BATTLE_FLAGS] = 0x5A; r[BR_BATTLE_FLAGS_2] = 0x5A; r[FR_PLAYER_CONTROL] = 0x5A;
  }
  // ---- op 0x88 has five arms selected by its operand, each with its own length and one of them
  // variable, so the selector is driven directly rather than left to OPER. sv picks: 0 = restore,
  // 1 = the $20 exact arm, 2 = a $4x arm, 3 = an $8x upload, 4 = a value matching nothing (the default
  // ip+2 arm).
  if (OPS[oi].op == FOP_OBJ_COLOR_EFFECT) {
    // The last selector is $25: $20 and $30 are compared whole at 489E/48A2, before the `48A6 AND
    // #F0`, so only a $2x that is not $20 tells an exact test from a masked one.
    static const uint8_t SEL[5] = { 0x00, 0x20, 0x43, 0x85, 0x25 };
    r[FV_SCRIPT_IMAGE + 1 + IP + 1] = SEL[sv];
    r[FV_SCRIPT_IMAGE + 1 + IP + 2] = (uint8_t)((sv == 3) ? 0x06 : 0x39);  // the $8x count word, low
    r[FV_SCRIPT_IMAGE + 1 + IP + 3] = (uint8_t)((sv == 3) ? 0x00 : 0xC4);  // ...and high
    r[FV_SCRIPT_IMAGE + 1 + IP + 4] = 0x5C;
    // The effect table: half the rows leave a free slot, half fill it completely so the allocator
    // fails and the two allocating arms take their CLC exits. It is also partially full: with every
    // slot free the allocator returns offset 0 whatever its stride; slot 0 occupied makes it return 12.
    for (int k = 0; k < 0x60; k++)
      r[BR_OBJSLOT_REC + k] = (uint8_t)((ov & 1) ? 0x77 : (k == 0 ? 0x77 : 0x00));
    r[FV_OBJ_PAL_ROTATE_REF + idx] = (uint8_t)((ov & 2) ? 0x0C : 0xFF);      // active slot vs "none"
    r[FV_OBJ_PAL_ROTATE_REF + 1 + idx] = (uint8_t)((ov & 2) ? 0x00 : 0xFF);
    r[FV_OBJ_PALETTE + idx] = (uint8_t)(sv + 1);
    r[FV_OBJ_PAL_OFFSET + idx] = 0x40; r[FV_OBJ_PAL_OFFSET + 1 + idx] = 0xF0;            // the $E4 palette source
    r[0x01DB] = 0x5A; r[0x01DC] = 0x5A; r[0x01DD] = 0x5A; r[0x01DE] = 0x5A;
    r[0x01C1] = 0x5A; r[0x01C2] = 0x5A;
    for (int k = 0; k < 0x40; k++) r[0x2100 + k] = 0x5A;       // the MVN destinations
    for (int k = 0; k < 0x40; k++) r[0x2300 + k] = 0x5A;
    for (int k = 0; k < 0x40; k++) r[BR_CGRAM_BASE + k] = 0x5A;
    for (int k = 0; k < 0x20; k++) r[FV_SCRIPT_IMAGE + 1 + IP + 4 + k] = (uint8_t)(0xE0 + k);
  }
  // ---- op 0x7A divides distance by velocity, so both axes must be driven zero and non-zero or its
  // three ticket sources (X divide / Y divide / the literal) do not all run. Its speed feeds C0/AC69,
  // so that must vary too.
  if (OPS[oi].op == FOP_LEAP_TO_TILE) {
    // The armed exit (4D0B-4D21) hides the rest of the arm: two cases of six in every row take it, no whole row does.
    r[FV_OBJ_LEG_ARMED + idx] = (uint8_t)((ov >> 1) & 1);
    // Rows 0 and 2 divide on X, row 1 on Y (no X distance), row 3 has no distance and row 4 no speed (both the literal).
    // The borrow decides the `EOR #FF / INC A` magnitude step (4D55 / 4DA8 BCS), not bit 7 of the difference: row 0
    // ($20 -> $B0) and row 1's first cases ($30 -> $C8) have bit 7 set and no borrow, row 2 ($F8 -> $10) and row 1's
    // last ($F8 -> $10) a borrow and bit 7 clear.
    // Row 2's target sits above the object: C0/AC69's velocity sign comes from the heading, which C0/ABA2 recomputes
    // from these tiles at 4D46 (seeding $01EE directly is pointless), and only a negative Y velocity grades AC69's
    // sign extension of $1981.
    { static const uint8_t OX[5] = { 0x20, 0x20, 0xF8, 0x20, 0x20 }, TX[5] = { 0xB0, 0x20, 0x10, 0x20, 0x35 };
      static const uint8_t TY[5] = { 0x48, 0xC8, 0x18, 0x30, 0x48 };
      int up = sv == 1 && ov >= 3;
      r[MR_FIELD_OBJ_X + 1 + idx] = OX[sv]; r[MR_FIELD_OBJ_Y + 1 + idx] = (uint8_t)(up ? 0xF8 : 0x30);   // its own tile
      r[FV_SCRIPT_IMAGE + 1 + IP + 1] = TX[sv];                                       // target X
      r[FV_SCRIPT_IMAGE + 1 + IP + 2] = (uint8_t)(up ? 0x10 : TY[sv]); }               // target Y
    r[FV_SCRIPT_IMAGE + 1 + IP + 3] = (uint8_t)(0x03 + sv);                           // operand 3
    // The speed feeds C0/AC69. These are speeds whose tickets (one byte of the quotient) differ under a wrong sign.
    r[FV_OBJ_SPEED + idx] = (uint8_t)(sv == 4 ? 0x00 : 0x2C + sv * 8);
    r[0x01EE] = 0x5A;   // an output here: C0/ABA2 at 4D46 recomputes it before AC69 reads it
    r[FV_OBJ_VEL_X + idx] = 0x5A; r[FV_OBJ_VEL_X + 1 + idx] = 0x5A;
    r[FV_OBJ_VEL_Y + idx] = 0x5A; r[FV_OBJ_VEL_Y + 1 + idx] = 0x5A;
    r[FV_OBJ_ARC_ARMED + idx] = 0x5A; r[FV_OBJ_ARC_GRAVITY + idx] = 0x5A; r[0x01C1] = 0x5A;
    r[0x01F0] = 0x5A; r[0x01F1] = 0x5A; r[FV_HEADING_TARGET_X] = 0x5A; r[FV_HEADING_TARGET_Y] = 0x5A;
  }
  // ---- the read-object-state block C0/658F..66A5 and its three skip-branch relatives.
  if (OPS[oi].op == FOP_GET_LEAD_CHARACTER || OPS[oi].op == FOP_GET_OBJECT_TILE || OPS[oi].op == FOP_GET_PARTY_TILE ||
      OPS[oi].op == FOP_GET_OBJECT_FACING ||
      OPS[oi].op == FOP_GET_PARTY_FACING || OPS[oi].op == FOP_IF_OBJECT_ACTIVE || OPS[oi].op == FOP_IF_OBJECT_IN_VIEW ||
          OPS[oi].op == FOP_IF_ANY_INPUT_HELD) {
    // Operand 1 is an object index for 0x21/0x23/0x27/0x28, a party slot for 0x22/0x24, and op 0x2D's
    // displacement. One value serves all three roles; do not write it twice.
    int o28 = 0x04 + ov * 6;
    r[FV_SCRIPT_IMAGE + 1 + IP + 1] = (uint8_t)((OPS[oi].op == FOP_GET_PARTY_TILE ||
        OPS[oi].op == FOP_GET_PARTY_FACING) ? (ov + 1) : o28);
    // IP+2 is vx for 0x21, vf for 0x23 and the displacement for 0x27/0x28; written once, so the vx ==
    // vy row below survives.
    r[FV_SCRIPT_IMAGE + 1 + IP + 2] = (uint8_t)(0x11 + ov * 5);
    // One row makes vy equal vx. Op 0x21 loads both bytes before storing either, X first, so with
    // vx == vy the Y byte is the survivor; a port that stores as it loads differs only here.
    r[FV_SCRIPT_IMAGE + 1 + IP + 3] = (uint8_t)((ov == 2) ? (0x11 + ov * 5) : (0x40 + ov * 3));
    // The party-slot table holds distinct values at consecutive addresses: `B5 97 LDA $97,X` indexes
    // by the raw slot, and with a flat table slot and slot*2 would read the same byte.
    for (int k = 0; k < 0x10; k++) r[FV_PARTY_LEAD + k] = (uint8_t)(0x05 + k * 7);
    for (int k = 0; k < 0x100; k++) {
      r[MR_FIELD_OBJ_X + 1 + k] = (uint8_t)(0x03 + ((k * 7 + ov) & 0x1F));
      r[MR_FIELD_OBJ_Y + 1 + k] = (uint8_t)(0x42 + ((k * 5 + sv) & 0x1F));   // disjoint from the X range
      r[FV_OBJ_FACING + k] = (uint8_t)((k + ov) & 0x03);
      r[0x0F00 + k] = (uint8_t)(((k + sv) & 1) ? 0x00 : 0x81);
    }
    // The camera high bytes must be odd. The read and the LSR are 8-bit, so with an even high byte a
    // 16-bit read-then-shift produces the same low byte and the width is ungraded.
    r[FR_CAM_LEFT] = 0x20; r[FR_CAM_LEFT + 1] = 0x5B;
    r[FR_CAM_TOP] = 0x30; r[FR_CAM_TOP + 1] = 0x5B;
    // ...so the box test sees dx = $1801[o] - $10 and dy = $1881[o] - $18. The two objects' tiles land
    // on the boundaries, dx from sv and dy from ov independently, so 0/1/2 and $0C/$0D/$0E all occur
    // and the asymmetry (dx <= $0D but dy <= $0C) is graded.
    { static const uint8_t DXV[5] = { 0x10, 0x11, 0x12, 0x1D, 0x1E };   // dx = 0,1,2,$0D,$0E
      static const uint8_t DYV[6] = { 0x18, 0x19, 0x1A, 0x23, 0x24, 0x25 };  // dy = 0,1,2,$0B,$0C,$0D
      r[MR_FIELD_OBJ_X + 1 + o28] = DXV[sv]; r[MR_FIELD_OBJ_Y + 1 + o28] = DYV[ov]; }
    r[BR_JOYPAD_HELD_WORD] = (uint8_t)((sv == 0 || sv == 1) ? 0x00 : 0x20);
    r[BR_JOYPAD_HELD_WORD + 1] = (uint8_t)((sv == 1) ? 0x80 : 0x00);
    r[BR_PARTY_CHAR_ID] = (uint8_t)(0x62 + ov);
    for (int k = 0; k < 0x200; k++) r[FV_LOCAL_VARS + k] = 0x5A;
    r[0x01D9] = 0x5A; r[0x01DA] = 0x5A; r[0x01DB] = 0x5A; r[0x01DC] = 0x5A;
    r[0x01DD] = 0x5A; r[0x01DE] = 0x5A;
  }
  // ---- ops 0xC0/0xC3/0xC4, the decision-box request+wait.
  if (OPS[oi].op == FOP_CHOICE_AUTO || OPS[oi].op == FOP_CHOICE_TOP || OPS[oi].op == FOP_CHOICE_BOTTOM) {
    // $012D stays non-zero: zero is the ROM's panic arm, which ends in `BRA -2` and never returns
    // (the same reason as for the 0xBB family).
    r[FV_STRING_TABLE_PTR + 2] = 0x01;
    // sv picks the arm: in-flight park / completed / issue.
    { static const uint8_t Q129[5] = { 0x01, 0x00, 0x00, 0x00, 0x00 };
      r[MR_FIELD_TEXTBOX_STATE] = Q129[sv]; }
    // $016E must sometimes be non-zero. The completion index comes from a 16-bit `LDX $6D` while $012E
    // is written from an 8-bit `LDA $6D` of the same DP word; with the high byte zero they agree.
    r[FR_CURRENT_OBJECT + 1] = (uint8_t)((ov & 1) ? 0x01 : 0x00);
    { int x6 = idx | (r[FR_CURRENT_OBJECT + 1] << 8);
      for (int k = 0; k < 0x200; k++) { r[FV_OBJ_TEXTBOX_LATCH + k] = 0x5A; r[FV_OBJ_RESULT + k] = 0x5A; }
      r[FV_OBJ_TEXTBOX_LATCH + x6] = (uint8_t)((sv == 1 || sv == 3) ? (0x40 + ov) : 0x00); }
    r[FV_DECISION_RESULT_LINE] = (uint8_t)(0x71 + ov * 3);                 // copied to $7F0A80 on completion
    r[FV_SCRIPT_IMAGE + 1 + IP + 1] = (uint8_t)(0x30 + ov * 7);
    // Operand 2 feeds three places: verbatim to $01D9, its low two bits to $0165 and bits 2-3 to
    // $0164. Values must differ in both nibbles or the two shifts cannot be told apart.
    r[FV_SCRIPT_IMAGE + 1 + IP + 2] = (uint8_t)(0x1B + ov * 0x25);
    // $0154 carries bit 5 on some rows: the tail's `TRB $54` clears it, and with the bit already clear
    // everywhere a TSB (which sets) or a plain store would compare equal.
    { static const uint8_t P54C[6] = { 0x20, 0x21, 0x00, 0xA5, 0x60, 0x1F };
      r[FR_SCRIPT_REQUEST_FLAGS] = P54C[ov]; }
    r[FR_TEXTBOX_POS_REQ] = 0x5A; r[FR_TEXTBOX_STRING_ID] = 0x5A; r[FR_TEXTBOX_SPEAKER_OBJ] = 0x5A; r[0x0132] = 0x5A;
    r[FR_DECISION_STATE] = 0x5A; r[FR_DECISION_FIRST_LINE] = 0x5A; r[FV_DECISION_LAST_LINE] = 0x5A; r[0x01D9] = 0x5A;
  }
  // ---- ops 0x13/0x14/0x15, the rest of the compare-and-branch family.
  if (OPS[oi].op == FOP_IF_LOCAL_WORD || OPS[oi].op == FOP_IF_LOCALS_BYTE || OPS[oi].op == FOP_IF_LOCALS_WORD) {
    // The off-table mode is not seeded, as for ops 0x12/0x16: past the table the ROM dispatches into
    // whatever bytes follow (code, not a vector), so the oracle runs somewhere underivable and the port
    // can only trap. The bound still differs within the family (0x14 goes through the table base, 16
    // entries; 0x13 and 0x15 enter at entry 8, so only 8 remain) and each grid stays inside its own.
    { static const uint8_t M8[5]  = { 0x00, 0x02, 0x04, 0x06, 0x07 };   // 0x13 / 0x15: wide half
      static const uint8_t M16[5] = { 0x00, 0x03, 0x07, 0x0A, 0x0F };   // 0x14: narrow AND wide
      r[FV_SCRIPT_IMAGE + 1 + IP + (OPS[oi].op == FOP_IF_LOCAL_WORD ? 4 : 3)] =
        (OPS[oi].op == FOP_IF_LOCALS_BYTE) ? M16[sv] : M8[sv]; }
    // Variable indices, and for 0x13 a 16-bit immediate whose high byte is sometimes non-zero, so the
    // wide comparand can be told from an 8-bit one.
    r[FV_SCRIPT_IMAGE + 1 + IP + 1] = (uint8_t)(0x02 + ov * 3);
    if (OPS[oi].op == FOP_IF_LOCAL_WORD) {
      r[FV_SCRIPT_IMAGE + 1 + IP + 2] = (uint8_t)(0x40 + ov * 9);
      r[FV_SCRIPT_IMAGE + 1 + IP + 3] = (uint8_t)((ov & 1) ? 0x01 : 0x00);
      r[FV_SCRIPT_IMAGE + 1 + IP + 5] = (uint8_t)(0x06 + ov * 7);      // the displacement
    } else {
      r[FV_SCRIPT_IMAGE + 1 + IP + 2] = (uint8_t)(0x05 + ov * 4);      // the second variable index
      r[FV_SCRIPT_IMAGE + 1 + IP + 4] = (uint8_t)(0x06 + ov * 7);      // the displacement
    }
    // The array's odd bytes vary too: they are the high halves of the 16-bit words 0x13 and 0x15
    // compare, and a constant would collapse a wide compare onto its 8-bit twin (the SEP #20 question).
    for (int k = 0; k < 0x200; k++)
      r[FV_LOCAL_VARS + k] = (uint8_t)((k & 1) ? (0x81 + (((k >> 1) + ov) & 0x07))
                                         : (0x10 + ((k * 5 + sv) & 0x3F)));
    r[0x01D9] = 0x5A; r[0x01DB] = 0x5A;
    // $01DA and $01DC are not poisoned to the same value: op 0x14 never writes them and its modes 8..15
    // compare through them as high halves (the same measure as for ops 0x12/0x16). They are also kept
    // clear of the $81..$88 the array's odd bytes hold, so 0x13/0x15 failing to write them shows up.
    r[0x01DA] = 0x01; r[0x01DC] = 0x02;
    r[0x01C3] = 0x5A; r[0x01C4] = 0x5A;
  }
  // ---- op 0x8C: op 0x8B's indirect twin.
  if (OPS[oi].op == FOP_PLACE_AT_TILE_LOCAL) {
    // The array is filled to $200, not $40: the `ASL A` that turns the operand into an offset is
    // 16-bit, so an index of $80 reaches offset $100 instead of wrapping. The pattern does not repeat
    // with period $100 (the `k >> 5` term), or offsets $000 and $100 would hold the same byte and the
    // 16-bit-vs-8-bit ASL could not be told apart. Values stay under $40 so a tile cell is a real
    // (row, col) in the 64-wide plane.
    for (int k = 0; k < 0x200; k++)
      r[FV_LOCAL_VARS + k] = (uint8_t)((k & 1) ? 0x5A : ((k + (k >> 5) + ov * 11) & 0x3F));
    // Indices spanning both halves of the array, so the wide shift is exercised.
    { static const uint8_t VXI[6] = { 0x03, 0x41, 0x80, 0xB7, 0xFE, 0x1C };
      static const uint8_t VYI[6] = { 0x55, 0x0A, 0xC3, 0x2E, 0x91, 0xE8 };
      r[FV_SCRIPT_IMAGE + 1 + IP + 1] = VXI[ov]; r[FV_SCRIPT_IMAGE + 1 + IP + 2] = VYI[ov]; }
    // The bit-7 gate on $0F80 picks whether the tile-attribute block runs at all.
    r[FV_OBJ_PRIO_MODE + idx] = (uint8_t)((sv & 1) ? 0x80 | sv : sv);
    // $1800 stays poisoned: op 0x8B writes it and op 0x8C does not, so a spurious `= 0x80` copied from
    // the sibling would otherwise compare equal on quiet WRAM.
    r[MR_FIELD_OBJ_X + idx] = 0x5A; r[MR_FIELD_OBJ_X + 1 + idx] = 0x5A;
    r[MR_FIELD_OBJ_Y + idx] = 0x5A; r[MR_FIELD_OBJ_Y + 1 + idx] = 0x5A;
    r[FV_OBJ_PRIO + idx] = 0x5A; r[FV_OBJ_PRIO + 1 + idx] = 0x5A;
    // The planes are seeded over the whole range a 16-bit cell reaches: the cell is tx | (ty << 8), so
    // with both under $40 it spans $0000-$3F3F, and a $200-byte seed would leave every row but the
    // first reading leftovers. The pattern depends on bit 8 (ty): with tx < $40 the cell's bit 6 comes
    // from ty << 2, whose low bit is always zero, so a `(k >> 6) & 1` term alone would not separate t
    // from (t & $FF). One fill covers both planes: $7040 is the same array $40 further on, and a
    // 64-wide row on a 256-byte pitch keeps them from overlapping.
    for (int k = 0; k < 0x4080; k++)
      // The (k >> 6) term makes the two planes independent: plane 2 sits $40 later, and with tx < $40
      // that offset touches bit 6 alone. Without it the planes agree and swapping them is invisible.
      r[FR_TILE_PROP1 + k] = (uint8_t)(((k ^ (k >> 3) ^ (k >> 6) ^ (k >> 8)) & 1) ? 0x40 : 0x00);
  }
  // ---- ops 0x2C / 0x7F.
  if (OPS[oi].op == FOP_SET_BG3_SCROLL) {
    // Operand 2 exceeds $1F on some rows: it is shifted left by three into a 16-bit store whose high
    // half lands on $1D92, which an earlier STZ has just cleared; below $20 the high half is 0 and the
    // STZ and the store agree.
    r[FV_SCRIPT_IMAGE + 1 + IP + 1] = (uint8_t)(0x07 + ov * 0x29);
    r[FV_SCRIPT_IMAGE + 1 + IP + 2] = (uint8_t)(0x11 + ov * 0x2B);
    r[FR_SCROLL_FRAC + 4] = 0x5A; r[FR_SCROLL_FRAC + 5] = 0x5A; r[BR_FIELD_SCROLL_COUNTERS + 8] = 0x5A; r[BR_FIELD_SCROLL_COUNTERS + 9] = 0x5A;
    r[BR_FIELD_SCROLL_COUNTERS + 0xA] = 0x5A; r[BR_FIELD_SCROLL_COUNTERS + 0xB] = 0x5A;
  }
  if (OPS[oi].op == FOP_LOCAL_RANDOM) {
    // The cursor is read, incremented and written back, so it starts at values that make the +1
    // observable, including $FF, where it wraps to 0 rather than reaching $100.
    { static const uint8_t F8[5] = { 0x00, 0x01, 0x7F, 0xFE, 0xFF };
      r[FR_RANDOM_CURSOR] = F8[sv]; }
    r[FV_SCRIPT_IMAGE + 1 + IP + 1] = (uint8_t)(0x04 + ov * 5);
    r[0x01D9] = 0x5A;
    for (int k = 0; k < 0x40; k++) r[FV_LOCAL_VARS + k] = 0x5A;
  }
  // ---- op 0x81 falls through into the same descriptor walk op 0x80 calls, so the grid has to
  // separate four descriptor bytes that all index different tables.
  if (OPS[oi].op == FOP_LOAD_PC_AS_NPC) {
    // Ids 0x00-0x06 are identity descriptors (`0n 0n 0n 0n 00`, the seven PCs): d0 = d1 = d2 = d3 = id,
    // so nothing would separate the gfx, assembly, palette and anim indices, nor id*5 from id*1. These
    // six all have four distinct descriptor bytes and cover d4 != 0 twice (0x0F -> 1, 0xD5 -> 5, and 5
    // cannot be confused with the constant 1 this opcode writes to $1B01/$1600), d2*24 > 255 (the
    // 16-bit $1400 store), 3*d0 > 255 (0x17, 0xD5) and id*5 > 255 (0x3A, 0x7C, 0xD5, which grades $01C0).
    static const uint8_t ID81[6] = { 0x09, 0x0F, 0x17, 0xD5, 0x3A, 0x7C };
    r[FV_SCRIPT_IMAGE + 1 + IP + 1] = ID81[ov];
    // Every store here is unconditional, so on quiet WRAM a missing one compares equal. Poison the
    // whole per-object row, both halves of each 16-bit pair.
    { static const int PO[] = { 0x1100, 0x1101, 0x1200, 0x1201, 0x1280, 0x1281, 0x1300,
                                0x1380, 0x1381, 0x1400, 0x1401, 0x1480, 0x1481, 0x1500,
                                0x1501, 0x1580, 0x1581, 0x1600, 0x1680, 0x1681, 0x1B01,
                                0x0C00, 0x0C01 };
      for (int k = 0; k < (int)(sizeof(PO)/sizeof(PO[0])); k++) r[PO[k] + idx] = 0x5A; }
    r[FV_SCRIPT_IP_SPILL] = 0x5A; r[FV_SCRIPT_IP_SPILL + 1] = 0x5A; r[FV_LOADER_REC_OFFSET] = 0x5A; r[FV_LOADER_REC_OFFSET + 1] = 0x5A;
    r[0x01D9] = 0x5A; r[0x01DA] = 0x5A;   // written twice -- d1 then d0; the final value is d0
  }
  // ---- op 0xFE builds eight interpolation channels through the SNES divider.
  if (OPS[oi].op == FOP_QUAD_WINDOW) {
    // A zero duration is seeded on purpose: the handler has no zero guard, so the divide-by-zero result
    // is not derivable from the ROM; the port asserts the documented $FFFF and this row makes the oracle
    // adjudicate it. sv 1 sits at 1, the divisor that makes quotient == dividend.
    { static const uint8_t DUR[5] = { 0x00, 0x01, 0x08, 0x40, 0xFF };
      r[FV_SCRIPT_IMAGE + 1 + IP + 1] = DUR[sv]; }
    // Eight (start, target) pairs. All three arms (equal, ascending, descending) must occur within one
    // call, because one call runs all eight channels and the arm is chosen per channel. Pair i spans
    // equal / b>a / b<a and both extremes of the byte range.
    for (int i = 0; i < 8; i++) {
      int a = (0x11 + i * 0x1D + ov * 7) & 0xFF;
      int b;
      if (i == 0) b = a;                              // ARM-EQ: the divider is skipped
      else if (i == 7) b = 0x00;                      // a large descending span
      else if (i & 1) b = (a + 0x30 + ov * 5) & 0xFF; // ascending
      else b = (a - 0x20 - ov * 3) & 0xFF;            // descending -> the negate/divide/negate
      r[FV_SCRIPT_IMAGE + 1 + IP + 2 + i * 2] = (uint8_t)a;
      r[FV_SCRIPT_IMAGE + 1 + IP + 3 + i * 2] = (uint8_t)b;
    }
    r[0x01F0] = 0x5A; r[0x01F1] = 0x5A; r[0x01F4] = 0x5A; r[0x01F5] = 0x5A;
    r[0x01F6] = 0x5A; r[0x01F7] = 0x5A; r[0x01EE] = 0x5A; r[FR_WINDOW_FX_STATE] = 0x5A;
    r[FV_SCRIPT_IP_SPILL] = 0x5A; r[FV_SCRIPT_IP_SPILL + 1] = 0x5A;
    for (int k = 0; k < 0x40; k++) r[FV_QUAD_COUNTDOWN + k] = 0x5A;   // $7F1CE8/E9.. and $7F1CF9..
  }
  // ---- ops 0x2F / 0x8A: small, but their outputs must be poisoned to be graded at all.
  if (OPS[oi].op == FOP_CAPTION_SET_POSITION) { r[FV_CAPTION_COLUMN] = 0x5A; r[FV_CAPTION_ROW] = 0x5A; }
  if (OPS[oi].op == FOP_SET_SPEED_LOCAL) {
    r[FV_SCRIPT_IMAGE + 1 + IP + 1] = (uint8_t)(0x02 + ov * 3);
    for (int k = 0; k < 0x40; k++)
      r[FV_LOCAL_VARS + k] = (uint8_t)((k & 1) ? 0x5A : (0x60 + k + ov));   // odd bytes stay poison so
    r[FV_OBJ_SPEED + idx] = 0x5A;                                          // a stride of 1 shows up
  }
  // ---- ops 0x2A/0x2B/0x32 OR a bit into $0154. TSB is test-and-set, so the seed carries other bits
  // (never the op's own), or an OR could not be told from an assignment.
  if (OPS[oi].op == FOP_CAPTION_CLEAR_PAGE_0 || OPS[oi].op == FOP_CAPTION_CLEAR_PAGE_1 || OPS[oi].op == FOP_CAPTION_WRITE) {
    static const uint8_t P54[6] = { 0x00, 0x01, 0x20, 0x83, 0x40, 0xA1 };
    r[FR_SCRIPT_REQUEST_FLAGS] = (uint8_t)(P54[ov] & (uint8_t)~0x1C);   // clear all three of 04/08/10
  }
  // ---- the $C1 item + gold family (0xC7/0xC9/0xCA/0xCB/0xCC/0xCD/0xCE).
  if (OPS[oi].op == FOP_ADD_ITEM_LOCAL || OPS[oi].op == FOP_IF_HAS_ITEM || OPS[oi].op == FOP_ADD_ITEM ||
      OPS[oi].op == FOP_REMOVE_ITEM || OPS[oi].op == FOP_IF_HAS_GOLD || OPS[oi].op == FOP_ADD_GOLD ||
          OPS[oi].op == FOP_REMOVE_GOLD) {
    // The argument includes zero: every leaf's first branch is `CPY #0000 / BEQ`, and that arm returns
    // a different constant for the gold leaves ($FF) than for the item ones (0).
    // Item ids and gold amounts share the operand, so this doubles as the gold value: $0000 exercises
    // the zero arm, $0064 and $2710 are plain values, and $9680/$9FFF straddle the second stage of
    // AddGold's two-stage clamp (`CMP #9680`).
    static const uint16_t ARG[6] = { 0x0000, 0x0007, 0x0064, 0x2710, 0x9680, 0x9FFF };
    r[FV_SCRIPT_IMAGE + 1 + IP + 1] = (uint8_t)ARG[ov];
    r[FV_SCRIPT_IMAGE + 1 + IP + 2] = (uint8_t)(ARG[ov] >> 8);      // the 16-bit half for 0xCC/0xCD/0xCE
    r[FV_SCRIPT_IMAGE + 1 + IP + 3] = (uint8_t)(0x04 + sv * 7);     // 0xCC's branch displacement
    // For the 8-bit ops the branch byte is at IP+2, which the line above owns: 0xC9 reads its
    // displacement from the spill (ip+2), the same byte as the high half of the wide operand. Keying it
    // to sv keeps it varying for both readings.
    // the inventory: a partially populated table. All-empty makes "first free slot" and "slot 0"
    // identical, and all-full hides the free-slot capture entirely.
    for (int k = 0; k < 0x100; k++) { r[BR_INVENTORY_ID + k] = 0x00; r[BR_INVENTORY_COUNT + k] = 0x00; }
    r[BR_INVENTORY_ID + 0] = 0x11; r[BR_INVENTORY_COUNT + 0] = 0x05;
    r[BR_INVENTORY_ID + 1] = 0x07; r[BR_INVENTORY_COUNT + 1] = (uint8_t)(sv == 2 ? 0x63 : sv == 3 ? 0x01 : 0x20);
    r[BR_INVENTORY_ID + 2] = 0x22; r[BR_INVENTORY_COUNT + 2] = 0x63;         // a full stack -- the CMP #63 arm
    if (sv == 4) for (int k = 0; k < 0x100; k++) r[BR_INVENTORY_ID + k] = (uint8_t)(0x30 + k);
    // the 24-bit gold, straddling the clamp and the borrow:
    //   sv 1 puts the gold at $0064 with $2C55 = 0, which is ARG[2]: the only row where HasGold's
    //        `CPX $AEF7 / BCS` sees equality (the other equal pair has a non-zero $2C55, which returns
    //        "affordable" before the comparison matters).
    //   sv 2 puts it at $98:9600, so adding a small argument lands $2C53 inside [$9600,$9680) with $2C55
    //        already at the clamp, which separates AddGold's second-stage `CMP #9680` from a wrong bound.
    //   sv 4 keeps $2C55 = $99, already past the clamp, which grades the unconditional `STA $2C55`.
    { static const uint8_t G53[5] = { 0x00, 0x64, 0x00, 0xFF, 0x7F };
      static const uint8_t G54[5] = { 0x00, 0x00, 0x96, 0xFF, 0x96 };
      static const uint8_t G55[5] = { 0x00, 0x00, 0x98, 0x00, 0x99 };
      r[BR_GOLD] = G53[sv]; r[BR_GOLD + 1] = G54[sv]; r[BR_GOLD + 2] = G55[sv]; }
    r[FV_C1_GATE_ARG] = 0x5A; r[FV_C1_GATE_ARG + 1] = 0x5A; r[0xAEF9] = 0x5A;    // poison the scratch triple
    r[0xAEFA] = 0x5A; r[FV_ADD_ITEM_FREE_FOUND] = 0x5A;
    r[0x01D9] = 0x5A; r[0x01DA] = 0x5A; r[FV_SCRIPT_IP_SPILL] = 0x5A; r[FV_SCRIPT_IP_SPILL + 1] = 0x5A;
    for (int k = 0; k < 0x40; k++) r[FV_LOCAL_VARS + k] = (uint8_t)(0x40 + k);   // 0xC7's $7F0200
  }
  // ---- the $C2 party gate (0xCF/0xD0/0xD1/0xD2/0xD3/0xD4/0xD6/0xD7/0xF8/0xF9/0xFA).
  if (OPS[oi].op == FOP_IF_PC_IN_ROSTER || OPS[oi].op == FOP_ADD_PC_TO_RESERVE || OPS[oi].op == FOP_REMOVE_PC_FROM_ROSTER ||
      OPS[oi].op == FOP_IF_PC_IN_PARTY ||
      OPS[oi].op == FOP_ADD_PC_TO_PARTY || OPS[oi].op == FOP_MOVE_PC_TO_RESERVE || OPS[oi].op == FOP_DROP_PC_FROM_PARTY ||
          OPS[oi].op == FOP_COUNT_ITEM ||
      OPS[oi].op == FOP_HEAL_ALL_PCS || OPS[oi].op == FOP_HEAL_ALL_PCS_HP || OPS[oi].op == FOP_HEAL_ALL_PCS_MP) {
    // The operand is a PC char-id (or, for 0xD7, an item id). Real ids are 0-6, but one exceeds 7:
    // C2/8C93 does `LDX $C0 / LDA $FFF9BB,X` with an 8-bit X and no mask, so an id past the table's
    // eight entries reads the code behind it ($09 reads $DA where a masked read would give $40).
    static const uint8_t PC[6] = { 0x00, 0x01, 0x03, 0x09, 0x02, 0x05 };
    r[FV_SCRIPT_IMAGE + 1 + IP + 1] = PC[ov];
    r[FV_SCRIPT_IMAGE + 1 + IP + 2] = (uint8_t)(0x03 + sv * 5);    // 0xCF/0xD2 displacement; 0xD7 slot
    // The roster is keyed to sv and the id to ov: the membership answer and every placement arm are
    // decided by (id vs roster), and one axis for both would collapse found/not-found to a diagonal.
    // Row 2 is the only one with no bit-7 slot: it reaches leaf 1's eviction of slot 2 and leaf 4's
    // fall-out, and makes C2/8CBE run off the end. Row 1 has one active member, which grades the
    // epilogue's "an empty slot is skipped without advancing the destination" (it paints $21BA and
    // leaves $21DA/$21FA).
    static const uint8_t ROSTER[5][9] = {
      { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x80, 0x80, 0x80 },
      { 0x00, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80 },
      { 0x06, 0x05, 0x04, 0x03, 0x02, 0x01, 0x00, 0x07, 0x08 },
      { 0x80, 0x01, 0x80, 0x80, 0x03, 0x80, 0x05, 0x80, 0x80 },
      { 0x03, 0x04, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80 },
    };
    // Rows 1/3/4 make leaf 1's first empty active slot land on 1, 0 and 2, and rows 0/2 are full so the
    // eviction arm runs; the first-empty-at-slot-2 row separates the scan bound `y < 3` from `y < 2`.
    for (int k = 0; k < 9; k++) r[BR_PARTY_CHAR_ID + k] = ROSTER[sv][k];
    r[BR_RECRUITED_CHARS_MASK] = 0x5A;                                  // poison the TSB target
    // op 0xD3/0xD4's object slots and the char-id array they index. Row 2 puts the hole at slot 1, the
    // only way to reach `3998 BMI ->39B1`, the branch that jumps into the compaction instead of falling
    // through to slot 2. The three slots' chars are ids PC[] holds, so a leaver goes out of each of them.
    static const uint8_t OBJ97[5] = { 0x02, 0x80, 0x02, 0x02, 0x80 };
    static const uint8_t OBJ99[5] = { 0x05, 0x05, 0x80, 0x05, 0x80 };
    static const uint8_t OBJ9B[5] = { 0x08, 0x08, 0x08, 0x80, 0x80 };
    r[FV_PARTY_LEAD] = OBJ97[sv]; r[FV_PARTY_MEMBER2] = OBJ99[sv]; r[FV_PARTY_MEMBER3] = OBJ9B[sv];
    for (int k = 0; k < 0x100; k++) { r[FV_OBJ_STATE + k] = 0x5A; r[FV_OBJ_LOAD_ID + k] = 0x5A; }
    r[FV_OBJ_LOAD_ID + 0x02] = 0x01; r[FV_OBJ_LOAD_ID + 0x05] = 0x03; r[FV_OBJ_LOAD_ID + 0x08] = 0x02;
    for (int k = 0; k < 10; k++) r[FV_PC_OBJECT + k] = (uint8_t)(k == 2 ? 0x80 : 0x10 + k); // 0xD3
    r[FV_JOINER_ANIMATES_FIRST] = 0x5A; r[0x01DB] = 0x5A;
    // the seven PC records. The accessory picks both the max-HP bonus arm ($A0 = +25%, $A1 = +50%,
    // anything else = +0) and C2/82E1's triple-tech relic window [$AE,$B3); $B3 is the first id outside.
    static const uint8_t ACC[7] = { 0xA0, 0xA1, 0x00, 0xAE, 0xB0, 0xB2, 0xB3 };
    for (int n = 0; n < 7; n++) {
      int rec = 0x2600 + n * 0x50;
      for (int k = 0; k < 0x50; k++) r[rec + k] = 0x5A;
      r[rec + 0x29] = (uint8_t)(0x01 + n * 3 + sv);    // the weapon -> $CD6CEC -> the $D1 block
      r[rec + 0x2A] = ACC[(n + sv) % 7];
      int hp = 0x0100 + n * 0x80 + sv * 0x40;          // straddles the 999 clamp under +50%
      r[rec + 5] = (uint8_t)hp; r[rec + 6] = (uint8_t)(hp >> 8);
      r[rec + 9] = (uint8_t)(0x20 + n * 7 + sv);       // max MP -> leaf 7 copies it to +7
    }
    for (int k = 0; k < 0x60; k++) r[BR_CGRAM_BASE + 0x1A0 + k] = (uint8_t)(0xC0 + k);   // the 3 palette rows
    // the tech bitmap $FF:F958 walks. All-set and all-clear are both needed (they decide whether a
    // combination's three techs are all learned), and the two alternating patterns separate the `t & 7`
    // bit from the `t >> 3` byte index. It also varies byte by byte: a uniform fill pins the value but
    // leaves the index free, so `$2837 + (t >> 3)` and `$2837 + (t >> 4)` would read the same byte. Row
    // 0 stays all-set: it is the only row that reaches `F9AE INC $A4,X`, the all-three-learned arm.
    { static const uint8_t TECH[5] = { 0xFF, 0x00, 0xAA, 0x55, 0xF0 };
      for (int k = 0; k < 0x20; k++)
        r[BR_TECH_LEARNED_BITS + k] = (uint8_t)(sv == 0 ? 0xFF : (TECH[sv] ^ (uint8_t)(k * 0x5B))); }
    for (int k = 0; k < 5; k++) r[BR_TECH_LEARNED_BITS + 0x20 + k] = 0x5A;  // C2/82E1's output window
    r[FV_C2_WEAPON_ID_SPILL] = 0x5A; r[FV_C2_WEAPON_ID_SPILL + 1] = 0x5A;                // C2/F5ED's weapon spill
    for (int k = 0; k < 0x0A; k++) r[FV_ROCK_SCAN_COMBO + k] = 0x5A;
    for (int k = 0; k < 0x0A; k++) r[FV_C2_GATE_ARG_Y + k] = 0x5A;
    r[0x01D9] = 0x5A; r[0x01DA] = 0x5A; r[FV_SCRIPT_IP_SPILL] = 0x5A; r[FV_SCRIPT_IP_SPILL + 1] = 0x5A;
    // op 0xD7 reads the item count out of the same $2400/$2500 pair the $C1 side owns. A slot whose id
    // matches but whose count is zero is present, because C2/87FA skips it rather than accepting it;
    // without it `BNE` and `BRA` would score the same.
    for (int k = 0; k < 0x100; k++) { r[BR_INVENTORY_ID + k] = 0x00; r[BR_INVENTORY_COUNT + k] = 0x00; }
    r[BR_INVENTORY_ID + 0] = 0x00; r[BR_INVENTORY_COUNT + 0] = 0x00;
    r[BR_INVENTORY_ID + 1] = 0x01; r[BR_INVENTORY_COUNT + 1] = 0x00;        // matches PC[1] with a zero count
    r[BR_INVENTORY_ID + 2] = 0x03; r[BR_INVENTORY_COUNT + 2] = 0x11;
    r[BR_INVENTORY_ID + 3] = 0x06; r[BR_INVENTORY_COUNT + 3] = (uint8_t)(0x01 + sv);
    r[BR_INVENTORY_ID + 9] = 0x01; r[BR_INVENTORY_COUNT + 9] = 0x27;        // the second slot holding id 1 -- the
    for (int k = 0; k < 0x40; k++) r[FV_LOCAL_VARS + k] = (uint8_t)(0x40 + k);   //  one 87FA accepts
  }
  // ---- op 0x4E (C0/6846) copies an inline blob out of the script into WRAM.
  if (OPS[oi].op == FOP_COPY_BYTES) {
    // The arm and the length sit on different axes: the bank byte picks which of the two MVNs runs
    // and the length how much it moves, so one axis for both would let a swapped destination hide
    // inside a short copy. Bank rides ov, length rides sv.
    r[FV_SCRIPT_IMAGE + 1 + IP + 3] = (uint8_t)((ov & 1) ? 0x7E : 0x7F);
    // One length exceeds $FF: `685E LDA $7F2001,X` is a 16-bit read, and with every length under $100
    // the high byte would always be zero. $0103 moves 257 bytes; $0014 keeps an odd count in the grid.
    static const uint16_t L4E[5] = { 0x000B, 0x0103, 0x0014, 0x0005, 0x0023 };
    r[FV_SCRIPT_IMAGE + 1 + IP + 4] = (uint8_t)L4E[sv];
    r[FV_SCRIPT_IMAGE + 1 + IP + 5] = (uint8_t)(L4E[sv] >> 8);
    // The destination varies too: a fixed address makes the 16-bit `LDA $7F2001,X` that reads it
    // indistinguishable from an 8-bit one, and hides an off-by-one in the base.
    int d4E = 0x4000 + ov * 0x111;
    r[FV_SCRIPT_IMAGE + 1 + IP + 1] = (uint8_t)d4E;
    r[FV_SCRIPT_IMAGE + 1 + IP + 2] = (uint8_t)(d4E >> 8);
    // Poison both destinations past the longest copy (33 bytes), in both banks: otherwise an over-long
    // or short copy compares equal past its end, and a write to the wrong bank would only be caught if
    // that bank happened to differ.
    for (int k = 0; k < 0x140; k++) {
      r[(d4E + k) & 0xFFFF] = (uint8_t)(0x5A);
      r[0x10000 + ((d4E + k) & 0xFFFF)] = (uint8_t)(0xA5);
    }
    // the inline payload at ip+6: a varying pattern, so a wrong source offset shows up
    for (int k = 0; k < 0x140; k++) r[FV_SCRIPT_IMAGE + 1 + IP + 6 + k] = (uint8_t)(0x11 + k * 7 + sv);
    r[0x01C1] = 0x5A; r[0x01C2] = 0x5A;
  }
  // ---- op 0xC8's request/ack/park, ops 0xDD/0xDE's location staging, and the
  // C0/66B2..6790 button-branch family.
  { int o = OPS[oi].op;
    int isBtn = (o == FOP_IF_DASH_HELD || o == FOP_IF_CONFIRM_HELD || (o >= FOP_IF_A_HELD && o <= FOP_IF_R_HELD) ||
        o == FOP_IF_DASH_PRESSED ||
                 o == FOP_IF_CONFIRM_PRESSED || (o >= FOP_IF_A_PRESSED && o <= FOP_IF_R_PRESSED) || o == FOP_SET_ANIM_DEADLINE);
    if (o == FOP_OPEN_MENU || o == FOP_SET_LOCATION || o == FOP_SET_LOCATION_NO_RAMP || isBtn) {
      // The two gate bits are independent: op 0xC8 tests $0117 bit 6 first and only then $0118 bit 6,
      // so one axis for both would make the ack arm unreachable. $0117 is keyed to sv and $0118 to ov,
      // so all four combinations occur.
      r[FR_TRANSFER_REQ] = (uint8_t)((sv & 1) ? 0x40 : 0x00);
      r[FR_ACK_FADE_FLAGS] = (uint8_t)((ov & 1) ? 0x40 : 0x00);
      r[FV_MENU_OP_OPERAND] = 0x5A; r[MR_FIELD_LOAD_RAMP_SKIP] = 0x5A;
      for (int k = 0; k < 6; k++) r[MR_FIELD_LOCATION + k] = 0x5A;   // 0xDD's staging window
      // The four operand bytes. The first one's high byte does triple duty in 0xDD/0xDE: it is masked
      // to nine bits for the destination, shifted for the middle nibble and tested for bit 7, so it
      // carries a set bit 7, a non-zero middle nibble and a ninth bit.
      static const uint8_t W1L[6] = { 0x00, 0x34, 0xFF, 0x07, 0x91, 0xC3 };
      static const uint8_t W1H[6] = { 0x00, 0x01, 0x8B, 0x1E, 0x40, 0xF7 };
      r[FV_SCRIPT_IMAGE + 1 + IP + 1] = W1L[ov]; r[FV_SCRIPT_IMAGE + 1 + IP + 2] = W1H[ov];
      r[FV_SCRIPT_IMAGE + 1 + IP + 3] = (uint8_t)(0x20 + sv * 9);
      r[FV_SCRIPT_IMAGE + 1 + IP + 4] = (uint8_t)(0x70 - sv * 5);
      // The branch displacement lives at IP+1, which the line above owns for 0xDD/0xDE; for the
      // branch family that byte is the displacement, so W1L doubles as it and spans $00..$FF.
      // The four source bytes differ from each other: $00F2 and $00F8 are read absolute (bank $00)
      // and $0150/$0151 through DP $0100, and one shared pattern would hide a confusion of the two.
      static const uint8_t BTN[5] = { 0x00, 0xFF, 0xAA, 0x55, 0x9C };
      r[0x00F2] = BTN[sv];
      r[BR_JOYPAD_HELD_WORD] = (uint8_t)(BTN[sv] ^ 0x6D);
      r[FV_PAD_DECODED_EDGE_LATCH] = (uint8_t)(BTN[sv] ^ 0x3B);
      r[FV_PAD_RAW_EDGE_LATCH] = (uint8_t)(BTN[(sv + 2) % 5]);
      r[FV_DRAIN_RASTER_DEADLINE] = 0x5A;
      r[0x01D9] = 0x5A; r[0x01DA] = 0x5A;
    } }
  // ---- op 0x83 (C0/46DF) loads a field enemy. It shares C0/4557 and the descriptor walk with
  // op 0x82, so it needs op 0x82's seeds plus its own three-way graphics arm.
  if (OPS[oi].op == FOP_LOAD_ENEMY) {
    // The id is the first operand and it picks the arm: >= $F8 is ROM-direct, below that goes
    // through the dedup (real sites use ids $F8/$F9/$FA and a long tail below). It is keyed to ov
    // and the dedup table below to sv, so "which arm" and "is the table populated" are independent.
    static const uint8_t ID83[6] = { 0x00, 0x2E, 0x3D, 0xF5, 0xF8, 0xFA };
    r[FV_SCRIPT_IMAGE + 1 + IP + 1] = ID83[ov];
    // The second operand is n = (op2 & $7F) + 1 and the state-6 gate (bit 7); real sites use
    // {3..10} and {$83..$8A}. Both halves vary, or $0B88+n, $0D00,X and $1700,X are pinned and the
    // state-6 override never fires. n must also reach an odd value and one >= $10: `(n & 1) << 3`
    // is 0 for even n, and only n >= $10 makes `(n & $FE) << 4` carry into the high byte, which
    // separates the 8-bit `47C2 STX $D9` from a 16-bit one. $04 and $88 make n odd, $1F makes n = $20.
    static const uint8_t OP283[5] = { 0x04, 0x05, 0x1F, 0x88, 0x8B };
    r[FV_SCRIPT_IMAGE + 1 + IP + 2] = OP283[sv];
    // the dedup table: half the rows leave $E3 already resident (a hit), half leave it absent with
    // free slots (a miss -> decompress), and one row fills it so the full halt is reached.
    for (int k = 0; k < 16; k++) { r[0x0920 + k] = 0xFF; r[FR_GFX_SLOT_OWNER + k] = 0x5A; }
    if (sv == 1 || sv == 3) { r[0x0920 + 2] = (uint8_t)rom[0x24F600 + ID83[ov] * 10];
                              r[FR_GFX_SLOT_OWNER + 2] = 0x12; }        // a hit owned by the other idx
    // the owner's staging address must DIFFER from the cursor the prologue just stamped, or
    // "copy the owner's $1280" and "keep my own" are the same bytes and the hit arm is blind
    r[FV_OBJ_GFX_ADDR + 0x12] = 0x33; r[FV_OBJ_GFX_ADDR + 1 + 0x12] = 0x77;
    r[FV_OBJ_GFX_ADDR + 0x02] = 0x44; r[FV_OBJ_GFX_ADDR + 1 + 0x02] = 0x88;
    r[FV_SPRITE_HEAP_CURSOR] = 0x00; r[FV_SPRITE_HEAP_CURSOR + 1] = (uint8_t)(0x90 + ov);       // the $71 staging cursor
    r[FV_OBJ_SLOT_OWNER + 0] = 0x5A;                                     // poison the $0B88 claim window
    for (int k = 0; k < 0x20; k++) r[FV_OBJ_SLOT_OWNER + k] = 0x5A;
    r[0x0D00 + idx] = 0x5A; r[0x0D01 + idx] = 0x5A;
    r[FV_OBJ_TEMPLATE_OFFSET + idx] = 0x5A; r[FV_OBJ_TEMPLATE_OFFSET + 1 + idx] = 0x5A;
    r[0x01E1] = 0x5A; r[0x01E3] = 0x5A; r[FV_LOADER_REC_OFFSET] = 0x5A; r[FV_LOADER_REC_OFFSET + 1] = 0x5A;
    r[FV_OBJ_SOLID + idx] = 0x5A; r[FV_OBJ_CLASS + idx] = 0x5A;
    for (int k = 0; k < 8; k++) r[WR_LZ_SRC_PTR + k] = 0x5A;
    // The four base pointers are required: the walk and all three graphics arms read the ROM through
    // [$AF]/[$B2]/[$B5]/[$B8], boot constants pointing into bank $E4. Unseeded, they read outside the
    // ROM, the port's source bank comes back 0 and its `sBk >= 0xC0` guard skips the decompress,
    // while the oracle still runs C3/0002.
    r[0x01AF] = 0x00; r[0x01B0] = 0x20; r[FV_GFX_PACKET_TABLE_BANK] = 0xE4;
    r[0x01B2] = 0x00; r[0x01B3] = 0x23; r[FV_FRAME_RECORD_TABLE_BANK] = 0xE4;
    r[0x01B5] = 0x00; r[0x01B6] = 0x26; r[FV_SEQ_BASE_TABLE_BANK] = 0xE4;
    r[0x01B8] = 0x00; r[0x01B9] = 0x28; r[FV_SPEED_TABLE_BANK] = 0xE4;
  }
  // ---- the sound-mailbox family (0xE8/0xEA/0xEB/0xEC). C0/3C11 / 3C2F / 3C4C / 3C98.
  if (OPS[oi].op == FOP_PLAY_SOUND || OPS[oi].op == FOP_PLAY_SONG ||
      OPS[oi].op == FOP_FADE_MUSIC || OPS[oi].op == FOP_SOUND_COMMAND) {
    // Note: $1E05 bit 7 stays clear on every row. It is the driver's ready latch: with it set the
    // oracle enters $C7:061C, writes the four APU ports and spins on `CMP $2140` for an SPC700 echo
    // ($400 tries, then it re-sends and retries without bound). The 2-frame sweep state has no driver
    // image, so the oracle would never come back. The driver half is therefore not graded here.
    // The low bits still vary so `& 0x80` cannot be confused with `& 0x40` or a plain test.
    static const uint8_t GATE[6] = { 0x00, 0x40, 0x7F, 0x20, 0x53, 0x60 };
    r[FR_SOUND_DRIVER_READY] = GATE[ov];
    // Poison the whole mailbox. $1E03 matters most: only 0xEB writes it, so this separates "leave
    // the sticky byte alone" from "write 0".
    for (int k = 0; k < 5; k++) r[BR_SOUND_CMD + k] = 0x5A;
    r[MR_FIELD_SONG_ID] = 0x5A;                          // op 0xEA's shadow copy
    r[FV_SCRIPT_IP_SPILL] = 0x5A; r[FV_SCRIPT_IP_SPILL + 1] = 0x5A;        // the 16-bit spill, four different values
    // 0xEB needs op1 != op2, and 0xEC needs three distinct operands, or a swapped pair or a wrong
    // index reads the same byte; the generic script fill puts $7E at both IP+2 and IP+3.
    r[FV_SCRIPT_IMAGE + 1 + IP + 2] = (uint8_t)(0x11 + ov * 0x13);
    r[FV_SCRIPT_IMAGE + 1 + IP + 3] = (uint8_t)(0xC4 - ov * 0x07);
  }
  // ---- op 0x29 (C0/3E84) arms the BG3 caption plane and walks the $FD:A000 record table.
  if (OPS[oi].op == FOP_CAPTION_BEGIN) {
    // The operand is overridden so bit 7 and the record number sit on different axes: bit 7 comes
    // from sv, the record from ov, and record 0 is kept because for it the walk loop never runs.
    // Record 49 matters: records 0-46 of the $FD:A000 table all terminate with exactly $80, and only
    // from record 47 up are the terminators $F0, $AD and $AF, so a `== 0x80` test instead of `& 0x80`
    // is invisible on every low record.
    static const uint8_t REC29[6] = { 0x00, 0x01, 0x02, 0x05, 0x31, 0x7F };
    r[FV_SCRIPT_IMAGE + 1 + IP + 1] = (uint8_t)(((sv & 1) ? 0x80 : 0x00) | REC29[ov]);
    // `TSB $1D36` / `TSB $1D35` are test-and-set: the seed carries other bits and never bit 2, or an
    // OR could not be told from an assignment.
    static const uint8_t P1D[6] = { 0x00, 0x01, 0x20, 0x83, 0x40, 0xA1 };
    r[FR_LAYER_MAP_BUILT] = (uint8_t)(P1D[ov] & (uint8_t)~0x04);
    r[FR_LAYER_DETACHED] = (uint8_t)(P1D[(ov + 3) % 6] & (uint8_t)~0x04);
    // the two STZs need distinct non-zero starting values, or dropping either one is invisible
    r[0x1D39] = (uint8_t)(0x11 + ov); r[0x1D3A] = (uint8_t)(0x91 + ov);
    r[FV_CAPTION_CURSOR] = 0x5A; r[FV_CAPTION_CURSOR + 1] = 0x5A; r[FR_BG3_SIZE_REQUEST] = 0x5A;      // poison the three outputs
    r[0x01DD] = 0x5A; r[FV_SCRIPT_IP_SPILL] = 0x5A; r[FV_SCRIPT_IP_SPILL + 1] = 0x5A;
    for (int k = 0; k < 8; k++) r[WR_LZ_SRC_PTR + k] = 0x5A;          // the LZ request + size report
    for (int k = 0; k < 0x480; k++) r[FV_BG3_CHARS_STAGE + k] = 0x5A;     // the caption font destination
    for (int k = 0; k < 0x800; k++) r[0xC800 + k] = 0x5A;      // the staging buffer C0/75A0
    for (int k = 0; k < 8; k++) r[FV_DMA_VRAM_ADDR + k] = 0x5A;          // clears -- $5A so a zero fill
  }                                                           // shows, and the $48/$4A/$4B/
  // ---- op 0x33 (C0/3711) assigns a palette slot from the operand and uploads 24 ROM bytes
  // twice. Its `TSB $54` needs the same treatment as 0x2A/0x2B/0x32 (other bits set, its own bit 7
  // never), or the OR could not be told from an assignment.
  if (OPS[oi].op == FOP_SET_SELF_PALETTE) {
    static const uint8_t P54_33[6] = { 0x00, 0x01, 0x22, 0x43, 0x14, 0x69 };
    r[FR_SCRIPT_REQUEST_FLAGS] = P54_33[ov];
    // OPER carries the pal spread on its own: {00,01,02,03,21,FF} -> pal {0,2,4,6,2,14}, which grades
    // `ASL A / AND #0E`: $03 separates the ASL (6 vs 2) and $FF the mask ($0E vs $1E). `AND #0E` and
    // `AND #0F` are equivalent here (the ASL clears bit 0), so no seed can part them.
    // The source is keyed to sv and ii, never to ov: ov picks the palette slot, and driving the ROM
    // offset from it too would make a wrong pal and a wrong source move together.
    for (int k = 0; k < 0x80; k++) r[FV_OBJ_PAL_OFFSET + k] = 0x5A;      // poison the neighbouring slots,
    int s33 = 0xF000 + sv * 0x18 + ii * 0xF0;                 // so a wrong index reads $5A5A
    r[FV_OBJ_PAL_OFFSET + idx] = (uint8_t)s33; r[FV_OBJ_PAL_OFFSET + 1 + idx] = (uint8_t)(s33 >> 8);
    for (int k = 0; k < 0x80; k++) r[FV_OBJ_PRIO_MODE + k] = 0x5A;      // ...and the same for $0F81,X
    for (int k = 0; k < 0x400; k++) r[BR_CGRAM_BASE + k] = 0x5A;     // the two MVN destinations:
  }                                                          // $2102 + pal*16, and again +$200
  // ---- ops 0x1E/0x1F/0x25/0x26 write the object the operand names; 0xA7 writes the current one
  // through the $7F0200 array. Both need targets that are not the current object, or the two entry
  // points into the C0/554B tail cannot be told apart.
  if (OPS[oi].op == FOP_OBJECT_FACE_UP || OPS[oi].op == FOP_OBJECT_FACE_DOWN || OPS[oi].op == FOP_OBJECT_FACE_LEFT ||
      OPS[oi].op == FOP_OBJECT_FACE_RIGHT || OPS[oi].op == FOP_SET_FACING_LOCAL) {
    // ov == 1 aims at the current object and every other row aims elsewhere: with the operand always
    // equal to idx, entering the tail at 554B (LDX $6D) and at 554D (operand kept) write the same byte.
    static const uint8_t TG[6] = { 0x10, 0x02, 0x1C, 0x06, 0x28, 0x0A };
    r[FV_SCRIPT_IMAGE + 1 + IP + 1] = (uint8_t)((OPS[oi].op == FOP_SET_FACING_LOCAL) ? (0x03 + ov) : TG[ov]);
    for (int k = 0; k < 0x40; k++) { r[FV_OBJ_FACING + k] = 0x5A; r[FV_OBJ_ANIM_TIMER + k] = 0x5A; }
    // op 0xA7's indirect source. Values 0..3 are the real facings, but out-of-range values are seeded
    // too: the tail stores A verbatim and does not mask it.
    for (int k = 0; k < 0x40; k++)
      r[FV_LOCAL_VARS + k] = (uint8_t)((k & 1) ? 0x5A : ((k / 2 + ov) & 0x07));
  }
  // ---- op 0xE0 is a one-shot guarded by $0117 bit 7, and everything it derives comes from its
  // first operand's high byte, so ov drives that byte and not just the word.
  if (OPS[oi].op == FOP_CHANGE_LOCATION) {
    r[FR_TRANSFER_REQ] = (uint8_t)(sv == 0 ? (0x80 | ov) : (ov * 0x11) & 0x7F);   // bit 7 = the guard
    // The high byte feeds three derivations: bit 8 of the `AND #01FF` location, the shifted middle
    // nibble in $0116, and bit 7 OR'd over it. These six give both values of bit 0 and bit 7 and six
    // different middle nibbles, so no two of the three can be confused.
    { static const uint8_t HB[6] = { 0x00, 0x83, 0x1E, 0xA5, 0x71, 0xFF };
      r[FV_SCRIPT_IMAGE + 1 + IP + 1] = (uint8_t)(0x30 + ov);
      r[FV_SCRIPT_IMAGE + 1 + IP + 2] = HB[ov]; }
    r[FV_SCRIPT_IMAGE + 1 + IP + 3] = (uint8_t)(0x5C - ov * 3);
    r[FV_SCRIPT_IMAGE + 1 + IP + 4] = (uint8_t)(0x90 + ov * 5);
    // $0116 is an output, but TSB is an OR: seed it non-zero so the store-then-OR pair can be told
    // from a single combined store.
    r[FR_DEST_FACING] = (uint8_t)(0x24 + sv);
    r[FR_DEST_LOCATION] = 0x5A; r[FR_DEST_LOCATION + 1] = 0x5A; r[FR_DEST_TILE_X] = 0x5A; r[FR_DEST_TILE_Y] = 0x5A;
    r[FR_INIDISP_SHADOW] = 0x5A; r[0x01D9] = 0x5A; r[0x01DA] = 0x5A;
  }
  // ---- op 0xE2 is op 0xE0's guard with four local indices for operands. Every operand names a
  // different local, the array differs byte by byte (the location word's high byte included, so a cut
  // to its bit 0 shows) and the guard takes both values (so a facing read from the wrong local shows).
  if (OPS[oi].op == FOP_CHANGE_LOCATION_LOCAL) {
    r[FR_TRANSFER_REQ] = (uint8_t)(sv == 0 ? (0x80 | ov) : (ov * 0x11) & 0x7F);   // 3B9E bit 7 = the guard
    { static const uint8_t O1[6] = { 0x00, 0x07, 0x21, 0x80, 0xC3, 0xFF };   // $7F0200 .. $7F03FE (and 03FF)
      r[FV_SCRIPT_IMAGE + 1 + IP + 1] = O1[ov];
      r[FV_SCRIPT_IMAGE + 1 + IP + 2] = (uint8_t)(0x10 + ov * 3);
      r[FV_SCRIPT_IMAGE + 1 + IP + 3] = (uint8_t)(0x41 + ov * 5);
      r[FV_SCRIPT_IMAGE + 1 + IP + 4] = (uint8_t)(0xE8 + ov); }
    for (int k = 0; k < 0x200; k++) r[FV_LOCAL_VARS + k] = (uint8_t)((k * 13 + (k >> 3) + ov * 7 + sv * 29 + 0x31) & 0xFF);
    r[FR_DEST_LOCATION] = 0x5A; r[FR_DEST_LOCATION + 1] = 0x5A; r[FR_DEST_TILE_X] = 0x5A; r[FR_DEST_TILE_Y] = 0x5A; r[FR_DEST_FACING] = 0x5A;
    r[FR_INIDISP_SHADOW] = 0x5A; r[FV_SCRIPT_IP_SPILL] = 0x5A; r[FV_SCRIPT_IP_SPILL + 1] = 0x5A;
  }
  // ---- the poke family (0x4A/0x4B/0x4C/0x4D) all share C0/67E3's 24-bit pointer, so sv drives where
  // the store lands and ov drives what goes through it.
  if (OPS[oi].op == FOP_POKE_BYTE || OPS[oi].op == FOP_POKE_WORD ||
      OPS[oi].op == FOP_POKE_LOCAL_BYTE || OPS[oi].op == FOP_POKE_LOCAL_WORD) {
    // The destination classes ctFlatAddr24 distinguishes, plus one that leaves WRAM. The last row is
    // the WRAM mirror's final byte and the only row that grades the bank carry on a 16-bit `STA [$D0]`:
    // $7E:FFFF carries to $7F:0000, which the flat image places at fa+1, so it grades nothing; from
    // $00:1FFF the carry reaches $00:2000, a hardware register, so the correct code writes one byte and
    // an fa+1 shortcut corrupts $2000.
    static const int DST[5][2] = { { 0x7E, 0x7E00 }, { 0x7F, 0x7E00 }, { 0x00, 0x1F00 },
                                   { 0xC0, 0x8000 }, { 0x00, 0x1FFF } };
    r[FV_SCRIPT_IMAGE + 1 + IP + 1] = (uint8_t)(DST[sv][1] & 0xFF);
    r[FV_SCRIPT_IMAGE + 1 + IP + 2] = (uint8_t)(DST[sv][1] >> 8);
    r[FV_SCRIPT_IMAGE + 1 + IP + 3] = (uint8_t)DST[sv][0];
    r[FV_SCRIPT_IMAGE + 1 + IP + 4] = (uint8_t)(0x11 + ov * 0x25);   // literal value / local-var selector
    r[FV_SCRIPT_IMAGE + 1 + IP + 5] = (uint8_t)(0x93 - ov * 7);      // op 0x4B's high half
    // The $7F0200 word array ops 0x4C/0x4D index. $C0..$FF keeps it clear of the $5A sentinel.
    for (int k = 0; k < 0x200; k++) r[FV_LOCAL_VARS + k] = (uint8_t)(0xC0 + ((k * 5 + ov) & 0x3F));
    { static const int PD[] = { 0x7E00, 0x7E01, 0x17E00, 0x17E01, 0x1F00, 0x1F01,
                                0x1FFF, 0x2000, 0xFFFF, 0x10000 };
      for (int k = 0; k < (int)(sizeof(PD)/sizeof(PD[0])); k++) r[PD[k]] = 0x5A; }
    r[FV_POKE_PTR] = 0x5A; r[FV_POKE_PTR + 1] = 0x5A; r[FV_POKE_PTR + 2] = 0x5A;
    r[0x01D9] = 0x5A; r[0x01DA] = 0x5A;
  }
  // ---- op 0x2E dispatches on its operand's high nibble, so sv picks the arm and ov drives what
  // that arm then measures.
  if (OPS[oi].op == FOP_PALETTE_COLOR_EFFECT) {
    // The default arm is sometimes $90: the selector is `AND #F0`, and with only $40/$50/$80/$20 an
    // `AND #E0` would agree. $90 defaults under #F0 but becomes the blob arm under #E0.
    static const uint8_t HI[5] = { 0x40, 0x50, 0x80, 0x80, 0x20 };
    r[FV_SCRIPT_IMAGE + 1 + IP + 1] = (uint8_t)((sv == 4 && (ov & 1) ? 0x90 : HI[sv]) | ov);
    // The slot table is sometimes full, and the free slot is not always the first: the allocator walks
    // $0520 in steps of 12 up to $60, and the full-table arm differs from success in the carry alone.
    // TAKEN[ov] is how many leading slots are occupied (8 = full).
    { static const uint8_t TAKEN[6] = { 0, 3, 7, 8, 1, 5 };
      for (int k = 0; k < 8; k++) {
        r[BR_OBJSLOT_REC + k * 12] = (uint8_t)(k < TAKEN[ov] ? (0x60 + k) : 0x00);
        for (int f = 1; f < 12; f++) r[BR_OBJSLOT_REC + k * 12 + f] = 0x5A;   // poison the fields
      } }
    // The $80 arm's index and 16-bit length. Length >= 3 keeps `DEC A` x3 out of the 16-bit underflow
    // that would turn one opcode into a 64 KB block move.
    r[FV_SCRIPT_IMAGE + 1 + IP + 2] = (uint8_t)(0x02 + sv * 2 + ov);             // table index
    // ip+4 is two different operands: the alloc arm reads it as the byte whose nibbles are splatted
    // into $0527/$0528, the blob arm reads ip+3/ip+4 as one 16-bit length. It is seeded per arm.
    if (sv <= 1) {
      r[FV_SCRIPT_IMAGE + 1 + IP + 4] = (uint8_t)(0x19 + ov * 0x27);             // the nibble-splat source
    } else {
      // sv 3 carries a non-zero high byte, the only thing that grades the 16-bit read.
      int wlen = (sv == 3) ? (0x0103 + ov) : (5 + ov);
      r[FV_SCRIPT_IMAGE + 1 + IP + 3] = (uint8_t)wlen; r[FV_SCRIPT_IMAGE + 1 + IP + 4] = (uint8_t)(wlen >> 8);
    }
    if (sv <= 1) r[FV_SCRIPT_IMAGE + 1 + IP + 3] = (uint8_t)(0x31 + ov);         // just an operand here
    for (int k = 0; k < 0x140; k++)                                  // payload, past the longest
      r[FV_SCRIPT_IMAGE + 1 + IP + 5 + k] = (uint8_t)(0xC0 + ((k * 3 + ov + sv * 5) & 0x3F));
    for (int k = 0; k < 0x800; k++) r[BR_CGRAM_BASE + k] = 0x5A;           // poison both destinations
    r[0x01C1] = 0x5A; r[0x01C2] = 0x5A; r[0x01D9] = 0x5A;
    r[0x01DB] = 0x5A; r[0x01DC] = 0x5A; r[0x01DD] = 0x5A; r[0x01DE] = 0x5A;
    r[FV_SCRIPT_IP_SPILL] = 0x5A; r[FV_SCRIPT_IP_SPILL + 1] = 0x5A;
  }
  // ---- ops 0xB0 / 0xAF, the PC controller C0/3002 (0xAF through C0/2FFD). sv picks the arm by $1100,X -- the lead
  // (0), the two followers' C0/A26B / A2CE (1, 2), nothing (3) -- and sv 4 is a follower behind a non-zero $0138 on odd
  // ov (3004's early-out). ov sets the two gaps the followers measure (the cursors $AC against $AB, $AD against $AC)
  // on both sides of both thresholds, with a wrap; ii is the lead's velocity $1D32/$1D33, which picks the threshold
  // ($18 moving, $10 standing). The ring rows hold every shape the arms branch on: a zero and a non-zero velocity,
  // shape bit 2 set and clear, a zero, positive and negative pre-adjust.
  if (OPS[oi].op == FOP_PC_CONTROLLER || OPS[oi].op == FOP_PC_CONTROLLER_ONCE) {
    static const uint8_t ST[5] = { 0, 1, 2, 3, 1 };
    static const uint8_t GAP[6][2] = { {0x0F, 0x18}, {0x10, 0x17}, {0x17, 0x10}, {0x18, 0x0F}, {0x7F, 0x00}, {0x00, 0x7F} };
    r[FV_OBJ_STATE + idx] = ST[sv];
    r[FV_CAMERA_ALIGN_BUSY] = (uint8_t)((sv == 4 && (ov & 1)) ? 0x22 : 0x00);
    r[FV_PARTY_MEMBER2] = 0x06; r[FV_PARTY_MEMBER3] = 0x0A; r[FV_PARTY_LEAD] = (uint8_t)idx;
    int ab = (0x05 + ov * 0x17 + sv * 0x0B) & 0x7F;
    r[FV_RING_HEAD] = (uint8_t)ab;
    r[MR_FIELD_FOLLOW_RING_CURSOR] = (uint8_t)((ab - GAP[ov][0]) & 0x7F);
    r[MR_FIELD_FOLLOW_RING_CURSOR + 1] = (uint8_t)((ab - GAP[ov][0] - GAP[ov][1]) & 0x7F);
    r[FV_LEAD_VEL_X] = (uint8_t)(ii ? 0x10 : 0x00); r[FV_LEAD_VEL_X + 1] = (uint8_t)(ii ? 0xF0 : 0x00);
    for (int k = 0; k < 0x80; k++) {
      int h = (k * 37 + ov * 11 + sv * 5 + ii * 3) & 0xFF;
      r[FV_RING_VEL_X + k] = (uint8_t)((h & 3) == 0 ? 0x00 : (h & 0x40) ? (0xF0 | (h & 0x0F)) : (h & 0x1F));
      r[FV_RING_VEL_Y + k] = (uint8_t)((h & 6) == 2 ? 0x00 : (h & 0x20) ? (0xE8 | (h & 0x07)) : ((h >> 2) & 0x1F));
      r[FV_RING_PREADJ_X + k] = (uint8_t)((h & 0x0C) == 0 ? 0x00 : (h & 0x80) ? (0xC0 | (h & 0x3F)) : (h & 0x3F));
      r[FV_RING_PREADJ_Y + k] = (uint8_t)((h & 0x30) == 0 ? 0x00 : (h & 0x08) ? (0xC8 | (h & 0x37)) : ((h * 3) & 0x3F));
      r[FV_RING_PRIO + k] = (uint8_t)(0x20 + (h & 0x1F)); r[FV_RING_PRIO2 + k] = (uint8_t)(0x40 + (h & 0x1F));
      r[FV_RING_SHAPE + k] = (uint8_t)((h & 0x18) == 0 ? 0x00 : (h & 0x04) | ((h >> 5) & 0x03));
    }
    for (int k = 0; k < 0x10; k += 2) {                   // the members' outputs: poison
      r[FV_OBJ_VEL_X + k] = 0x5A; r[FV_OBJ_VEL_Y + k] = 0x5A; r[FV_OBJ_PRIO + k] = 0x5A; r[FV_OBJ_PRIO + 1 + k] = 0x5A;
      r[FV_OBJ_STEP_TICKET + k] = 0x5A;
    }
    r[0x01DB] = 0x5A; r[0x01E5] = 0x5A; r[FV_SCRIPT_IP_SPILL] = 0x5A; r[FV_SCRIPT_IP_SPILL + 1] = 0x5A;
    r[FV_TOUCH_LATCH] = (uint8_t)((ov & 2) ? 0x80 : 0x00);         // the lead's touch latch: miss / hit
  }
  // ---- ops 0xD9 / 0xDA release party slots. They ignore $016D entirely, which frees the ii axis
  // to drive something real (see the priority zeroing below).
  if (OPS[oi].op == FOP_WALK_PARTY_TO_TILES || OPS[oi].op == FOP_REGROUP_PARTY) {
    static const uint8_t OBJ[3] = { 0x04, 0x08, 0x0C };
    static const uint8_t B7[6][3] = { {0,0,0}, {0,0,1}, {0,1,0},
                                      {1,0,0}, {1,0,1}, {1,1,1} };   // which slots read empty
    // Priorities and $1180 entries across a span wide enough for a 16-bit index, which the write path
    // uses. All non-zero: zero is the completion path's park condition and is applied just below.
    for (int k = 0; k < 0x200; k++) {
      r[FV_OBJ_LEVEL + k] = (uint8_t)(((k * 7 + sv * 3 + ov) & 0x1F) + 1);
      // $80..$BF, clear of the $5A poison: these bytes are copied verbatim onto the $7F0580 slot
      // stack, which is poisoned with $5A, so a copy at $40..$7F could store $5A onto $5A.
      r[FV_OBJ_IP + k] = (uint8_t)(0x80 + ((k * 5 + ov) & 0x3F));
      r[FV_OBJ_LEG_ARMED + (k & 0xFF)] = 0x5A; r[FV_OBJ_STEP_TICKET + (k & 0xFF)] = 0x5A;
      r[FV_OBJ_SCHED_COUNTDOWN + (k & 0xFF)] = 0x5A;
    }
    for (int s = 0; s < 3; s++) {
      r[FV_PARTY_LEAD + s * 2] = (uint8_t)(OBJ[s] | (B7[ov][s] ? 0x80 : 0x00));
      // The high bytes are not all zero: slot 0's read index is a 16-bit `A6 LDX $97` while the other
      // four copies zero-extend an 8-bit `AA TAX`, and every $1180 write index is 16-bit; with
      // $0198/$019A/$019C at zero the two forms coincide. Driven by ov, not sv: the only arm that reads
      // slot 0 is phase 0, which sv also selects.
      r[FV_PARTY_LEAD + 1 + s * 2] = (uint8_t)((ov + s) % 3);
    }
    // ii picks whether one slot's object sits at priority zero. On the completion path that is the
    // park condition, and pairing it with the bit-7 pattern grades the skip: a flagged slot is not
    // tested at all, so a zeroed priority behind a set bit 7 still completes.
    if (ii) r[FV_OBJ_LEVEL + OBJ[ov % 3]] = 0x00;
    r[FV_RING_HEAD] = (uint8_t)(0x10 + ov * 4);                  // the clear block's index
    r[FR_PLAYER_CONTROL] = 0x5A;                                      // op 0xD9 zeroes this -- poison
    { static const uint8_t P54[6] = { 0x00, 0x20, 0x40, 0x82, 0x14, 0x68 };
      r[FR_SCRIPT_REQUEST_FLAGS] = P54[ov]; }                               // ...none of them carrying bit 0
    // The six coordinate bytes. Each pair's two sign bits pick one of four quadrant codes, so the signs
    // are driven from independent bit sources and all four codes occur for each of the three pairs.
    { int src[6] = { ov & 1, (ov >> 1) & 1, (ov >> 2) & 1,
                     sv & 1, (sv >> 1) & 1, ((sv >> 2) ^ (ov & 1)) & 1 };
      for (int k = 0; k < 6; k++)
        r[FV_SCRIPT_IMAGE + 1 + IP + 1 + k] = (uint8_t)((src[k] ? 0x80 : 0x00) | (0x11 + k * 7 + sv * 3)); }
    if (OPS[oi].op == FOP_WALK_PARTY_TO_TILES) {
      // CMP #04 / BCS -- 3 and 4 straddle it, so both are in the grid rather than near it.
      static const uint8_t PH[5] = { 0x00, 0x00, 0x03, 0x04, 0x07 };
      r[FV_LOCAL_VARS + 0x1FC] = PH[sv];
    } else {
      // 0xDA's own latch and counter. CMP #03 / BCS -- 2 and 3 straddle it.
      static const uint8_t L54[5] = { 0, 0, 1, 1, 1 };
      static const uint8_t PH[5]  = { 0x00, 0x00, 0x00, 0x02, 0x03 };
      r[FR_SCRIPT_REQUEST_FLAGS] = (uint8_t)(r[FR_SCRIPT_REQUEST_FLAGS] | L54[sv]);
      r[FV_LOCAL_VARS + 0x1FE] = PH[sv];
    }
    r[MR_FIELD_FOLLOW_RING_CURSOR] = 0x5A; r[MR_FIELD_FOLLOW_RING_CURSOR + 1] = 0x5A;                    // poison -- outputs
    r[0x01D9] = 0x5A; r[0x01DA] = 0x5A; r[0x01DB] = 0x5A; r[0x01DD] = 0x5A;
    r[0x01C3] = 0x5A; r[0x01C4] = 0x5A; r[FV_SCRIPT_IP_SPILL] = 0x5A; r[FV_SCRIPT_IP_SPILL + 1] = 0x5A;
    // $7F0580's slot stack overlaps $7F0C00/$7F0D00/$7F0F00 for large offsets (in the ROM too), so
    // the whole window is poisoned rather than the three rows. It is wide enough that every reachable
    // `prod + dpv` lands inside it; a store past the poison would compare against leftover state.
    for (int k = 0x0500; k < 0x2000; k++) r[0x10000 + k] = 0x5A;
    for (int k = 0; k < 0x60; k++) r[FV_SCRIPT_IMAGE + 0x1728 + k] = 0x5A;  // the three dest rows, stride $20
  }
  // ---- op 0xF1 has five arms and two lengths, and the arm is picked entirely by the two operands,
  // so sv drives the arm and ov drives everything the arm then measures.
  if (OPS[oi].op == FOP_FADE_COLOR_MATH) {
    // operand 1 == 0 is arm E, the only two-byte form -- give it exactly one sv row.
    static const uint8_t O1[6] = { 0x37, 0xA5, 0xE0, 0x1F, 0x62, 0xC3 };
    r[FV_SCRIPT_IMAGE + 1 + IP + 1] = (uint8_t)(sv == 0 ? 0x00 : O1[ov]);
    // operand 2 selects among the other four: 0 / 0x01..0x7F / 0x80 exactly / 0x80|n. 0x80 exactly
    // needs its own row: it is the only value where `AND #7F` yields zero, and it separates the two
    // negative arms (the `BEQ ->3D5F` at 3D52).
    r[FV_SCRIPT_IMAGE + 1 + IP + 2] = (uint8_t)(sv == 1 ? 0x00 :
                                    sv == 2 ? (0x01 + ov * 0x13) :        // 01..60, all < 80
                                    sv == 3 ? 0x80 :
                                    sv == 4 ? (0x81 + ov * 0x13) : 0x44); // 81..E0, none == 80
    // $0121's low five bits differ from the operand's: arms B and D copy $0122 whole while every other
    // write masks it, so agreeing low bits would land the masked and unmasked stores on the same byte.
    // Indexed by ov+sv so it shares a driver with neither the arm nor the operand.
    static const uint8_t P21[6] = { 0x5C, 0xB3, 0x0E, 0xF1, 0x27, 0xAA };
    r[FR_COLDATA_SHADOW] = P21[(ov + sv) % 6];
    // $0BDF is an input on arm E alone (it restores the CGADSUB shadow). It varies, so copying it can be
    // told from storing a constant.
    r[FR_MAP_CGADSUB] = (uint8_t)(0x21 + ov);
    // $0118 must not already hold 0x18: TSB is an OR, so a seed containing both bits makes it look like
    // a plain store. These six give neither bit, bit 3 alone, bit 4 alone and three unrelated patterns,
    // which separates |=18 from |=08 and |=10.
    { static const uint8_t P18[6] = { 0x00, 0x05, 0x08, 0x10, 0x22, 0x41 };
      r[FR_ACK_FADE_FLAGS] = P18[ov]; }
    r[FV_COLDATA_TARGET] = 0x5A; r[FV_COLDATA_FADE_RATE] = 0x5A; r[FV_COLDATA_FADE_COUNTDOWN] = 0x5A;   // poison -- outputs
    r[FR_CGADSUB_SHADOW] = 0x5A; r[0x01D9] = 0x5A;
  }
}

// --sweepops: the script opcodes in OPS[], each handler micro-executed. It compares the whole 128 KB WRAM
// image, not a hand-listed write set, so any byte the ROM writes and the port does not (or vice versa) is a
// mismatch; the only exclusion is [$01F4,$0200), the stack headroom below the fake return address.
// The returned IP and the carry are compared too: they are the handler's contract with the runner (C0/5AB4
// BCC yields the visit; C0/5ABF commits X as the new IP), and several opcodes park by returning the entry
// IP so the same opcode re-dispatches.
int runSweepOps(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  const int IP = 0x0500;                          // operands at $7F2501.. , clear of every seeded table
  // Note: ops 0x96 and 0x92 both do `STY $C7`, a 16-bit spill of the IP to $01C7/$01C8, which only a
  // whole-image compare sees. Even that is not enough: a write that leaves memory as it found it cannot
  // tell a port that performs it from one that does not. So the poison audit logs every address the
  // oracle writes and flags the ones whose value did not change.
  CtOracleInstallWriteHook(s);
  static uint8_t pre[0x20000];
  static uint8_t auditWrote[0x20000 / 8], auditChanged[0x20000 / 8];   // per-opcode, see the resolve
  static uint8_t auditTrans[0x20000 / 8];   // the transient audit -- see the resolve below
  enum { NOPS = CT_VM_NOPS };
  const CtVmOpInfo* OPS = g_ctVmOps;   // move.c: the routine-level shadow (ct_shadow.c) registers the same handlers
  static const int IDX[2] = { 0x02, 0x12 };
  // Operand values chosen per-opcode below; this outer list drives the shared per-object state so
  // that every arm of the multi-path opcodes (0x00, 0xAB, 0xAD) is reached.
  static const int OPER[6] = { 0x00, 0x01, 0x02, 0x03, 0x21, 0xFF };
  static const int ST[5]   = { 0x00, 0x01, 0x02, 0x04, 0x07 };   // $7F0B01 / $7F0A01 / $1C00 seed
  int ok = 0, bad = 0, calls = 0, lost = 0, shown = 0;
  static uint8_t diffAddr[0x20000 / 8];
  memset(diffAddr, 0, sizeof diffAddr);
  int scratchOnly = 0, outsideScratch = 0, lzOnly = 0, stkFloor = 0x0200;
  // Op 0x04's seven arms, tallied from the oracle's own post-state rather than from the seeds meant to
  // select them: a clean score alone does not show that every arm was reached.
  int arm04[7]; for (int i = 0; i < 7; i++) arm04[i] = 0;
  int arm80[6]; for (int i = 0; i < 6; i++) arm80[i] = 0;
  int noStore80 = 0;
  static const char* ARM80[6] = { "not-in-party", "slot0:leader", "slot1:follow", "slot1:default",
                                  "slot2:follow", "slot2:default" };
  static const char* ARM04[7] = { "fresh:$1C01 busy->park", "fresh:state bit7->skip",
                                  "fresh:prio refused->park", "fresh:ISSUE->park",
                                  "poll:target gone->done", "poll:still running->park",
                                  "poll:COMPLETE->done" };
  int perOp[NOPS]; for (int i = 0; i < NOPS; i++) perOp[i] = 0;
  int transient[NOPS]; for (int i = 0; i < NOPS; i++) transient[i] = 0;
  int ungraded[NOPS]; for (int i = 0; i < NOPS; i++) ungraded[i] = 0;
  for (int oi = 0; oi < NOPS; oi++) {
   memset(auditWrote, 0, sizeof auditWrote); memset(auditChanged, 0, sizeof auditChanged);
   memset(auditTrans, 0, sizeof auditTrans);
   for (int ii = 0; ii < 2; ii++)
    for (int ov = 0; ov < 6; ov++)
     for (int sv = 0; sv < 5; sv++) {
       uint8_t* r = s->ram;
       int idx = IDX[ii], oper = OPER[ov], st = ST[sv];
       sweepOpsSeedCase(s, rom, r, OPS, oi, ii, ov, sv, idx, oper, st, IP);
       // ---- op 0x04's world, gated like op 0x82's. It has six reachable arms across two entry paths, and
       // what selects the path ($7F0980 indexed by the caller) is state no other opcode here touches. All
       // six are driven off the ov/sv grid: ov picks which reject gate is armed and the latch, sv the
       // requested priority, and the target's current priority is set against it so that both sides of
       // the `requested < current` test occur on every arm.
       int latch04 = 0;
       if (OPS[oi].op == FOP_CALL_WAIT_END) {
         int tgt = oper;
         latch04 = (ov & 1);
         r[FV_CALL_LATCH + idx] = (uint8_t)((ov & 1) ? 0x01 : 0x00);   // 0 -> fresh arm, 1 -> poll arm
         r[FV_SCRIPT_IMAGE + 1 + IP + 2] = (uint8_t)((sv << 4) | 0x03);      // operand2 = requested<<4 | fn slot 3
         // The target's current priority, chosen so that `requested == current` (the boundary that
         // separates `>=` from `>` in 614C/614E and 61D4/61D6) occurs: at sv == 2 on the cur == 2 rows and
         // sv == 3 on the cur == 3 rows.
         r[FV_OBJ_LEVEL + tgt] = (uint8_t)((ov < 3) ? 0x02 : 0x03);
         // The $1C01 gate sits on ov == 0, not ov == 2: ov selects the target index from OPER[], and
         // OPER[0] is $00. With the gate elsewhere the issue arm (the only arm that reads the function
         // pointer table) would be reached only with target index 0, where tgt*8, tgt*16 and tgt*32 are the
         // same address; with it on ov == 0 the issue arm gets target $02 and the table stride is graded.
         r[FV_OBJ_CALL_BUSY + tgt] = (uint8_t)((ov == 0) ? 0x01 : 0x00);   // 6127's gate -- parks, not skips
         r[FV_OBJ_STATE + tgt] = (uint8_t)((ov == 4) ? 0x80 : 0x04);   // 612C / 61B4
         r[FV_OBJ_SCHED_PERIOD + tgt] = (uint8_t)((ov == 5) ? 0x80 : 0x00);   // 6131 / 61B9
         r[FV_OBJ_IP + tgt] = 0xC7; r[FV_OBJ_IP + 1 + tgt] = 0x0E;         // a live IP worth saving to $7F0580
         r[FV_OBJ_LEG_ARMED + tgt] = 0x5A; r[FV_OBJ_STEP_TICKET + tgt] = 0x5A;         // poison the two mover STZs
         r[0x01DB] = 0x5A; r[0x01DC] = 0x5A; r[0x01DD] = 0x5A;   // ...and every DP byte it stages
         r[0x01DF] = 0x5A; r[0x01E1] = 0x5A; r[0x01E2] = 0x5A;
         r[0x01E3] = 0x5A; r[0x01E4] = 0x5A;
         // The fn-pointer table the issue arm reads, at $7F2001 + operand1*16 + slot*2, seeded injectively
         // (word k holds $1000+k, so every distinct index yields a distinct value): an address-derived fill
         // tests that the port reads the right entry, which catches a stride error. $400 bytes is the whole
         // table (32 objects x 16 words) and stops well short of the script at IP $0500.
         for (int k = 0; k < 0x400; k += 2) {
           r[FV_SCRIPT_IMAGE + 1 + k]     = (uint8_t)(0x1000 + k);
           r[FV_SCRIPT_IMAGE + 1 + k + 1] = (uint8_t)((0x1000 + k) >> 8);
         }
       }
       // ---- the loaders' world (ops 0x80/0x81/0x82), gated like op 0x12's and 0x16's mode byte because
       // it is not neutral: it re-points four RAM pointers and poisons sixteen per-object bytes, which must
       // not change the inputs of the other opcodes. The loaders read the ROM through RAM pointers, so
       // without these four bases (as C0/0BB0-0C0E leaves them, all bank $E4) both sides would walk the
       // same wrong table at whatever address the previous case left behind and agree. The table lookups
       // reached through [$AF]/[$B2]/[$B5]/[$B8] (e.g. ctLoaderWalk's `(next - this) >> 2` anim length)
       // need them for all three opcodes: unset, the reads fall outside the ROM and return 0.
       if (OPS[oi].op == FOP_LOAD_PC || OPS[oi].op == FOP_LOAD_PC_AS_NPC || OPS[oi].op == FOP_LOAD_NPC) {
         r[0x01AF] = 0x00; r[0x01B0] = 0x20; r[FV_GFX_PACKET_TABLE_BANK] = 0xE4;
         r[0x01B2] = 0x00; r[0x01B3] = 0x23; r[FV_FRAME_RECORD_TABLE_BANK] = 0xE4;
         r[0x01B5] = 0x00; r[0x01B6] = 0x26; r[FV_SEQ_BASE_TABLE_BANK] = 0xE4;
         r[0x01B8] = 0x00; r[0x01B9] = 0x28; r[FV_SPEED_TABLE_BANK] = 0xE4;
       }
       if (OPS[oi].op == FOP_LOAD_NPC) {
         // $71 is re-seeded every case: the miss arm advances it by the decompressed size, so left to drift
         // it crosses $FFFF within a few cases and C0/46CA `BRL C0/2E1E` halts the oracle.
         r[FV_SPRITE_HEAP_CURSOR] = 0x00; r[FV_SPRITE_HEAP_CURSOR + 1] = 0x90;                     // inside the $7F:8000-$FFFF heap
         r[FV_OP82_LOAD_COUNT] = (uint8_t)st;                                // the party counter, 4686's arms
         // The dedup cache. sv == 1 plants our id on slot 3 owned by object 8, the hit arm (4629 falls
         // through to the $1280 copy at 4631); every other sv leaves it empty, the miss arm, which runs the
         // real JSL C3/0002. The full arm is not reached: C0/5CB3 BRLs to the halt and never returns, so it
         // is not micro-executable from here; --sweeploader grades it by stopping the oracle short of the call.
         // The staging heap is wiped: the miss arm decompresses a sheet into $7F:8000-$FFFF, and the previous
         // case decompressed the same sheet to the same place, so without the $5A fill a port that
         // decompressed nothing would compare equal on most of it.
         memset(r + 0x18000, 0x5A, 0x8000);
         for (int k = 0; k < 16; k++) { r[0x0920 + k] = 0xFF; r[FR_GFX_SLOT_OWNER + k] = 0xFF; }
         if (sv == 1) { int rec = 0x24F023 + oper * 5;
                        r[0x0920 + 3] = (uint8_t)(rec < len ? rom[rec] : 0); r[FR_GFX_SLOT_OWNER + 3] = 0x08;
                        r[FV_OBJ_GFX_ADDR + 8] = 0xAA; r[FV_OBJ_GFX_ADDR + 1 + 8] = 0xBB; }
         r[0x01E3] = 0x5A; r[WR_LZ_SRC_PTR] = 0x5A; r[WR_LZ_SRC_PTR + 1] = 0x5A; r[WR_LZ_SRC_PTR + 2] = 0x5A;  // poison the
         r[WR_LZ_DEST_PTR] = 0x5A; r[WR_LZ_DEST_PTR + 1] = 0x5A; r[WR_LZ_DEST_PTR + 2] = 0x5A;                    // 6-byte request
         r[BR_LZ_OUTPUT_LENGTH] = 0x5A; r[BR_LZ_OUTPUT_LENGTH + 1] = 0x5A;                                      // + C3/0002's size
         r[FV_OBJ_SOLID + idx] = 0x5A; r[FV_OBJ_CLASS + idx] = 0x5A; r[FV_OBJ_ASM_BANK + idx] = 0x5A;
         r[FV_OBJ_ASM_ADDR + idx] = 0x5A; r[FV_OBJ_ASM_ADDR + 1 + idx] = 0x5A;
         r[FV_OBJ_PAL_OFFSET + idx] = 0x5A; r[FV_OBJ_PAL_OFFSET + 1 + idx] = 0x5A;
         r[FV_OBJ_ANIM_FACING_STRIDE + idx] = 0x5A; r[FV_OBJ_ANIM_FACING_STRIDE + 1 + idx] = 0x5A;
         r[FV_OBJ_ANIM_SEQ_BASE + idx] = 0x5A; r[FV_OBJ_ANIM_SEQ_BASE + 1 + idx] = 0x5A;
         r[0x1580 + idx] = 0x5A; r[0x1581 + idx] = 0x5A; r[FV_OBJ_LOAD_ID + idx] = 0x5A;
         r[FV_OBJ_PRIO + idx] = 0x5A; r[FV_OBJ_PRIO + 1 + idx] = 0x5A; r[FV_OBJ_GFX_BANK + idx] = 0x5A;
       }
       memcpy(work, r, 0x20000);
       memcpy(pre, r, 0x20000);            // the pre-state the poison audit compares against
       int myCarry = 0, myIp = IP;
       {
         CtHRet hh; int t = CtFieldRunnerOne(work, rom, len, idx, IP, &hh);
         // "lost" means the case was not graded: the port trapped, or the oracle never came back.
         if (t >= 0) { lost++; continue; }
         myIp = hh.ip; myCarry = hh.carry;
       }
       // micro-execute the real handler: Y = the IP of the opcode byte, $6D already latched
       s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
       // Note: X is opcode*2, not zero. The runner reaches a handler through `5AAA AND #00FF / 5AAD ASL A
       // / 5AAE TAX / 5AB1 JSR ($5D6E,X)`, and JSR (abs,X) does not disturb X, so every handler is entered
       // with the doubled opcode in it. Most handlers open with `TYX`; ops 0xF8/0xF9/0xFA read no operand,
       // so the stale X is what their `JSL $C2:8004` hands to `STX $C9`.
       s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->y = IP;
       s->cpu->x = OPS[oi].op * 2;
       s->cpu->waiting = false; s->cpu->stopped = false; s->cpu->c = false;
       s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
       s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
       s->cpu->k = 0xC0; s->cpu->pc = OPS[oi].addr;
       s->apu->outPorts[3] = g_ctApuPort3;                       // re-assert: the port already read it
       s->apu->outPorts[1] = g_ctApuPort1;
       // The stack floor is measured, not asserted: a handler that nests deep (op 0x82's `JSL C3/0002`)
       // pushes below $01F4, so the routine is stepped while SP is watched. The floor only moves down from
       // $01F4.
       int minSp = s->cpu->sp, ranAway = 1;
       CtWriteLogStart();
       for (int q = 0; q < 200000; q++) {
         if (s->cpu->k == 0xC0 && s->cpu->pc == 0xFFFE) { ranAway = 0; break; }
         CtOracleStep(s);
         if ((s->cpu->sp & 0xFFFF) < minSp) minSp = s->cpu->sp & 0xFFFF;
       }
       CtWriteLogStop();
       if (minSp < stkFloor) stkFloor = minSp;
       // A push writes to $01,SP and then decrements, so the lowest byte the stack touched is minSp + 1.
       // The window is purely measured and clamped only at $01FE, the fake return address
       // CtOracleRunToPC pushes before the handler starts, which minSp cannot account for. ($01F8, for one,
       // is a real engine variable: the C0/FE00 bounce cursor that C0/ACFD steps and op 0x7F writes.)
       int stkLo = (minSp + 1 < 0x01FE) ? (minSp + 1) : 0x01FE;
       if (ranAway) { lost++; continue; }
       calls++;
       // ---- the poison audit. Every address the oracle wrote whose value did not change is a write this
       // case cannot grade: a port that skipped it would compare equal. Counted per opcode and per address,
       // deduped within the case so a repeatedly-written byte counts once.
       { const CtWrite* wl = CtWriteLogData(); int wn = CtWriteLogCount();
         for (int q = 0; q < wn; q++) {
           uint32_t a = wl[q].adr; int f = -1;
           if (a >= 0x7E0000 && a <= 0x7FFFFF) f = (int)(a - 0x7E0000);          // $7E/$7F direct
           else { int bk = (a >> 16) & 0xFF, of = a & 0xFFFF;                    // the low-RAM mirror
                  if ((bk <= 0x3F || (bk >= 0x80 && bk <= 0xBF)) && of < 0x2000) f = of; }
           if (f < 0) continue;                                                  // MMIO, not WRAM
           if (f >= stkLo && f < 0x0200) continue;                               // the CPU stack
           if (f >= 0x0308 && f <= 0x0316) continue;                             // C3/0002's workspace
           auditWrote[f >> 3] |= (uint8_t)(1 << (f & 7));
           if (pre[f] != r[f]) auditChanged[f >> 3] |= (uint8_t)(1 << (f & 7));   // graded here
           // ---- the transient audit. The poison audit asks "did this write change anything"; this one
           // asks whether a written value failed to survive to the end, since a final-state compare cannot
           // see that and the port could have written anything there (e.g. $C7:0192's `STZ $00` wipes the
           // command byte of the sound-mailbox ops).
           if (wl[q].val != r[f]) auditTrans[f >> 3] |= (uint8_t)(1 << (f & 7));
         } }
       int roIp = s->cpu->x & 0xFFFF, roC = s->cpu->c ? 1 : 0;
       // Classify op 0x04's arm from what the oracle did, not from what the seeds intended. $01D9 is the
       // discriminator the two early-exit arms cannot fake: 6127's $1C01 park and 61B4's target-gone exit
       // both return before `STA $D9`, so the poison survives on exactly those two.
       // Op 0x80's arm, read from the oracle's result: $1100,X carries the verdict ($80 = not in party,
       // else the slot number), and $1801,X says which placement ran ($12 is the leader's high byte, $22
       // the arrival staging's). Op 0x80 and its seven immediate siblings all run C0/426A, so they are
       // tallied together: the arms belong to the shared body, not to the entry that reached it.
       if (OPS[oi].op == FOP_LOAD_PC || OPS[oi].op == FOP_LOAD_CRONO || OPS[oi].op == FOP_LOAD_MARLE ||
           OPS[oi].op == FOP_LOAD_LUCCA ||
           OPS[oi].op == FOP_LOAD_FROG || OPS[oi].op == FOP_LOAD_ROBO || OPS[oi].op == FOP_LOAD_AYLA ||
               OPS[oi].op == FOP_LOAD_MAGUS) {
         int st80 = r[FV_OBJ_STATE + idx], fol = (r[MR_FIELD_OBJ_X + 1 + idx] == 0x12);
         arm80[st80 == 0x80 ? 0 : st80 == 0 ? 1 : st80 == 1 ? (fol ? 2 : 3) : (fol ? 4 : 5)]++;
         if (oper > 6) noStore80++;
       }
       if (OPS[oi].op == FOP_CALL_WAIT_END) {
         int adv = ((roIp - IP) & 0xFFFF) != 0, d9 = (r[0x01D9] != 0x5A);
         int a;
         if (!latch04) a = adv ? 1 : (!d9 ? 0 : (r[FV_CALL_LATCH + idx] ? 3 : 2));
         else          a = !adv ? 5 : (d9 ? 6 : 4);
         arm04[a]++;
       }
       int diff = 0, at = -1, lzScratch = 0; const char* what = NULL;
       if (myIp != roIp)        { diff = 1; what = "retIP"; }
       else if (myCarry != roC) { diff = 1; what = "carry"; }
       // Collect every differing address, not just the first: the shape of the address set is what tells
       // a handler defect from a shared-helper defect.
       int outside = 0;
       for (int k = 0; k < 0x20000; k++) {
         if (k >= stkLo && k < 0x0200) continue;                  // CPU stack, floor measured above
         // C3/0002's own workspace. The port's ct_lz_decompress is a rewrite: it produces the same output
         // (the whole $7F:8000-$FFFF heap is compared and the $0306/$0307 size report matches) but keeps
         // none of C3/0002's internal scratch. `--callrom C0/4590 --writes` attributes $0300-$0305 to C0
         // (ported, graded) and everything from $0308 up to C3. Classified, not excluded: it is counted and
         // named on the breakdown line.
         if (k >= 0x0308 && k <= 0x0316) { if (work[k] != r[k]) lzScratch = 1; continue; }
         if (work[k] != r[k]) { if (at < 0) { at = k; what = "wram"; } diff = 1; diffAddr[k >> 3] |= (uint8_t)(1 << (k & 7));
           // Classified, not excluded: C0/ACFD stages its hardware-multiply results and their sign extensions
           // through the direct page ($D9, $DB-$E1, $E5 -> $01D9..$01E5 under DP = $0100), and the port
           // computes the same arithmetic directly, so it writes none of them (a named gap). A mismatch at
           // any other address is an output the port got wrong, and the two are never pooled into one number.
           if (!(k >= 0x01D9 && k <= 0x01E5)) outside = 1; }
       }
       if (lzScratch) lzOnly++;
       if (diff && !outside) scratchOnly++;
       else if (diff)        outsideScratch++;
       if (!diff) { ok++; perOp[oi]++; }
       else { bad++;
         if (shown < 12) { shown++;
           printf("  sweepops MISMATCH op %02X (%s) %s", OPS[oi].op, OPS[oi].name, what);
           if (at >= 0) printf(" at $%05X: C=%02X RO=%02X", at, work[at], r[at]);
           else printf(": C=%04X/%d RO=%04X/%d", myIp, myCarry, roIp, roC);
           // $01EE is the heading, written before C0/ACFD is entered. Printing both sides separates "the
           // velocity builder is wrong" from "it was handed a different angle".
           printf("   idx=%02X oper=%02X st=%02X  $01EE C=%02X RO=%02X  pos=(%02X,%02X)\n",
                  idx, oper, st, work[0x01EE], r[0x01EE], work[MR_FIELD_OBJ_X + 1 + idx], work[MR_FIELD_OBJ_Y + 1 + idx]); } }
     }
   // ---- resolve this opcode's audit. An address counts as ungraded only if the ROM wrote it and no case
   // ever changed its value (op 0x72's 16-bit INC, for one, leaves the high byte alone unless the low byte
   // carries, so one carrying seed among five grades it).
   for (int k = 0; k < 0x20000; k++)
     if ((auditWrote[k >> 3] & (1 << (k & 7))) && !(auditChanged[k >> 3] & (1 << (k & 7))))
       ungraded[oi]++;
   for (int k = 0; k < 0x20000; k++)
     if (auditTrans[k >> 3] & (1 << (k & 7))) transient[oi]++;
  }
  printf("sweepops: %d field-script opcodes vs micro-execution -> %d/%d byte-exact over the WHOLE "
         "128KB image plus the returned IP and carry (%d mismatch, %d lost)\n", NOPS, ok, calls, bad, lost);
  printf("   ");
  for (int i = 0; i < NOPS; i++) printf(" %02X:%d", OPS[i].op, perOp[i]);
  printf("\n");
  printf("   mismatch breakdown: %d differ ONLY inside C0/ACFD's DP staging $01D9-$01E5, %d reach OUTSIDE it\n",
         scratchOnly, outsideScratch);
  // Both lines below are printed whether or not anything failed: they name the two regions the compare
  // does not own.
  printf("   not compared: stack $%04X-$01FF (deepest SP measured, not assumed) | C3/0002 workspace "
         "$0308-$0316, differed in %d case(s) -- ct_lz_decompress is a rewrite, graded on its OUTPUT "
         "(the whole $7F:8000-$FFFF heap + the $0306/$0307 size report), not on the ROM's scratch\n",
         (stkFloor + 1) & 0xFFFF, lzOnly);
  // The poison audit verdict: for each opcode, how many distinct addresses its ROM handler wrote without
  // changing the value, writes this grid cannot grade. It is not a pass/fail (some are unavoidable, e.g. a
  // store of 0 over a byte an earlier arm already zeroed); it is printed and pinned so it cannot grow
  // silently.
  { int tot = 0; for (int i = 0; i < NOPS; i++) tot += ungraded[i];
    printf("   poison audit: %d ungraded oracle writes (an address written WITHOUT changing value, so "
           "a port that skipped it would pass) --", tot);
    for (int i = 0; i < NOPS; i++) if (ungraded[i]) printf(" %02X:%d", OPS[i].op, ungraded[i]);
    if (!tot) printf(" none");
    printf("\n");
    // The transient audit verdict: for each opcode, how many distinct addresses its ROM handler wrote
    // with a value that did not survive to the end of the handler. The final-state compare cannot see
    // those, so a port that wrote something else there would pass. Like the poison audit this is
    // informational (a loop counter's intermediates are transient by nature); it shows which constants a
    // clean score does not cover.
    { int tot = 0; for (int i = 0; i < NOPS; i++) tot += transient[i];
      printf("   transient audit: %d addresses whose value did NOT survive the handler (written, then "
             "overwritten -- invisible to a final-state compare, so the port could write anything) --", tot);
      for (int i = 0; i < NOPS; i++) if (transient[i]) printf(" %02X:%d", OPS[i].op, transient[i]);
      if (!tot) printf(" none");
      printf("\n"); } }
  // An arm that was never exercised is not covered by this score. The counts are printed, and a zero
  // fails outright, as in --sweepacfd and --sweepaba2.
  {
    int gap = !noStore80;
    printf("   op 0x80 family arms reached:");
    for (int i = 0; i < 6; i++) { printf(" %s=%d", ARM80[i], arm80[i]); if (!arm80[i]) gap = 1; }
    printf(" | id>6 no-store=%d\n", noStore80);
    if (gap) { printf("   WARNING: an op 0x80 arm was NEVER exercised -- this score does not cover it\n");
               CtOracleDestroy(s); free(rom); return 1; }
  }
  {
    int gap = 0;
    printf("   op 0x04 arms reached:");
    for (int i = 0; i < 7; i++) { printf(" %s=%d", ARM04[i], arm04[i]); if (!arm04[i]) gap = 1; }
    printf("\n");
    if (gap) { printf("   WARNING: an op 0x04 arm was NEVER exercised -- this score does not cover it\n");
               CtOracleDestroy(s); free(rom); return 1; }
  }
  { int n = 0; printf("   differing addresses:");
    for (int k = 0; k < 0x20000; k++) if (diffAddr[k >> 3] & (1 << (k & 7))) { if (n++ < 24) printf(" $%05X", k); }
    printf("%s  (%d distinct)\n", n > 24 ? " ..." : "", n); }
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --sweepbits: ops 63-66, the bit ops whose masks the ROM reads from C0:FF20 / C0:FF28, run as a player runs them: with no
// dump, from ct_assets.dat alone. Every index over three values of the byte, the ROM's handler against the port twice -- with
// the dump, and with an empty image and the container's tables. The whole 128 KB, the IP and the carry are compared. Past
// index 7 (15 for the setting ops) the ROM reads on beyond the masks; no script does, and only the dump run is graded there.
// CT_SWEEPSCRIPTS=<directory>: every instruction of the scripts instead of these four ops (harness_sweep_scripts.c).
int runSweepBits(const char* romPath, const char* datPath) {
  const char* scripts = getenv("CT_SWEEPSCRIPTS");
  if (scripts && *scripts) return runSweepScripts(romPath, datPath, scripts);
  static const int OPB[4] = { FOP_LOCAL_SET_BIT, FOP_LOCAL_CLEAR_BIT, FOP_GLOBAL_SET_BIT, FOP_GLOBAL_CLEAR_BIT };
  static const uint8_t VAL[3] = { 0xFF, 0x00, 0x5A };
  static uint8_t pre[0x20000], work[0x20000];
  int len = 0; uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  CtAssets as;
  if (!CtAssetsOpen(&as, datPath ? datPath : "ct_assets.dat")) { printf("FAIL: cannot open the container\n"); free(rom); return 2; }
  uint8_t* none = (uint8_t*)calloc((size_t)len, 1);
  Snes* s = none ? CtOracleCreate(rom, len, NULL) : NULL;
  if (!s) { printf("FAIL: oracle load failed\n"); CtAssetsClose(&as); free(none); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  CtRomViewUse(&as);
  uint8_t* r = s->ram; const int IP = 0x0500, idx = 0x02;
  int calls = 0, lost = 0, bad = 0, noneCalls = 0, noneBad = 0, shown = 0;
  for (int oi = 0; oi < 4; oi++) {
    uint16_t addr = 0; int past = (OPB[oi] & 1) ? 16 : 8;            // the masks left from this op's table on
    for (int k = 0; k < CT_VM_NOPS; k++) if (g_ctVmOps[k].op == OPB[oi]) addr = (uint16_t)g_ctVmOps[k].addr;
    if (!addr) { lost++; continue; }
    int top = OPB[oi] == FOP_LOCAL_SET_BIT ? 0xE0 : OPB[oi] == FOP_LOCAL_CLEAR_BIT ? 0xD8 : 256;  // from there the ROM's index leaves the bank, into WRAM
    for (int o1 = 0; o1 < top; o1++) for (int v = 0; v < 3; v++) {
      int cell = OPB[oi] >= FOP_GLOBAL_SET_BIT ? 0x10000 + ((o1 >> 7) << 8) + 0xAF : FV_LOCAL_VARS + 0xAF * 2;
      r[FR_CURRENT_OBJECT] = idx; r[FR_CURRENT_OBJECT + 1] = 0;
      r[FV_SCRIPT_IMAGE + 1 + IP] = (uint8_t)OPB[oi]; r[FV_SCRIPT_IMAGE + 1 + IP + 1] = (uint8_t)o1; r[FV_SCRIPT_IMAGE + 1 + IP + 2] = 0xAF;
      r[0x01D9] = 0x33; r[0x01DB] = 0x33; r[cell] = VAL[v];
      memcpy(pre, r, 0x20000);
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->y = (uint16_t)IP; s->cpu->x = (uint16_t)(OPB[oi] * 2);
      s->cpu->waiting = s->cpu->stopped = s->cpu->c = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF; s->cpu->k = 0xC0; s->cpu->pc = addr;
      int back = 0;
      for (int q = 0; q < 2000 && !back; q++) { CtOracleStep(s); back = s->cpu->k == 0xC0 && s->cpu->pc == 0xFFFE; }
      if (!back) { lost++; continue; }
      for (int nodump = 0; nodump < 2; nodump++) {
        if (nodump && (OPB[oi] >= FOP_GLOBAL_SET_BIT ? o1 & 0x0F : o1) >= past) continue;
        CtHRet h; memcpy(work, pre, 0x20000);
        int trap = CtFieldRunnerOne(work, nodump ? none : rom, len, idx, IP, &h), at = -1;
        for (int k = 0; k < 0x20000 && at < 0; k++) if (!(k >= 0x01E0 && k < 0x0200) && work[k] != r[k]) at = k;   // (the CPU stack)
        int diff = trap >= 0 || at >= 0 || h.ip != s->cpu->x || h.carry != (s->cpu->c ? 1 : 0);
        if (nodump) { noneCalls++; noneBad += diff; } else { calls++; bad += diff; }
        if (diff && shown++ < 8)
          printf("  sweepbits MISMATCH op %02X operand %02X over %02X, %s: $%05X cartridge %02X port %02X\n", OPB[oi], o1, VAL[v],
                 nodump ? "no dump" : "with the dump", cell, r[cell], work[cell]);
      }
    }
  }
  printf("sweepbits: ops 63-66 vs the ROM's handlers -> with the dump %d/%d, with ct_assets.dat alone %d/%d (%d lost)\n",
         calls - bad, calls, noneCalls - noneBad, noneCalls, lost);
  CtRomViewUse(NULL); CtAssetsClose(&as); free(none); free(rom);
  return (bad || noneBad || lost || !noneCalls) ? 1 : 0;
}
