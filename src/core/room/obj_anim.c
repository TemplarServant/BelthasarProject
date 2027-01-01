// obj_anim.c - an object's animation: which one shows, its clock, the queue and the tiles' arena.
#include "rom_tables.h"
#include "romview.h"     // the ROM's small tables from ct_assets.dat (CT_ASSET_TABLE)
#include "draw_list.h"   // whose each OAM entry is, recorded at the copy
#include "bank7f_ram.h"
#include "field_vm.h"   // the field's work-RAM bytes by name (P1)
#include "battle_ram.h"
#include "field_ram.h"
#include "menu_ram.h"
#include "ct_vbeam.h"    // the anim drain's virtual beam (CtAnimDrainPass, scanline < 0)
#include "move_priv.h"

// C0/568B: on arrival, reset the walk anim (only when $1780,X == 0 and $1680,X != 0): 569C STA $1680,X = 0 /
// 569F STZ $1681,X / 56A2 STZ $1601,X.
void moveArriveAnim(uint8_t* r, int idx) {
  if (r[FV_OBJ_ANIM_PLAY + idx] != 0) return;                      // 5690
  if (r[FV_OBJ_ANIM_MODE + idx] == 0) return;                      // 5698
  r[FV_OBJ_ANIM_MODE + idx] = 0;                                   // 569C
  r[FV_OBJ_ANIM_PHASE + idx] = 0;                                   // 569F
  r[FV_OBJ_ANIM_TIMER + idx] = 0;                                   // 56A2
}

// C0/C98A: the enqueue (C98A-CA06) and the reload (CA09-CA75). $76/$77 = the head and tail of the FIFO C0/CA76 drains,
// the next pointer $1081,X (>= $80 = null); $1100,X picks the end. `ct.exe --sweepc98a` covers it.
// anim_rate_c98a_5614.md.
void CtAnimTimerTick(uint8_t* r, const uint8_t* rom, int romLen, int idx) {
  int t = r[FV_OBJ_ANIM_TIMER + idx];
  if (t != 0) { t = (t - 1) & 0xFF; r[FV_OBJ_ANIM_TIMER + idx] = (uint8_t)t; if (t != 0) return; }  // DEC; still counting -> done
  int st = r[FV_OBJ_STATE + idx];                                 // C997 dispatch
  int front;                                                // which end of the FIFO this object joins
  if (st == 0) front = 1;                                   // C99A BEQ -> C9D0
  else if (st & 0x80) return;                               // C99C BMI -> RTS (never enqueues)
  else if (st == 1 || st == 2) {                            // C99E/C9A2 BEQ -> C9E2
    if (r[FV_JOINER_ANIMATES_FIRST] == 2) { r[FV_JOINER_ANIMATES_FIRST] = 0; front = 1; }   // C9E4-C9EA: the one-shot jumps the queue
    else front = 0;                                         // C9EC.. == C9A6.. byte for byte
  } else front = 0;                                         // C9A6: the tail
  if (front) {                                              // C9D0-C9E0
    int h = r[FV_ANIM_QUEUE_HEAD];                                      // DP = $0100, so $76 is at $7E0176
    if (idx == h) return;                                   // C9D0 CPX $76 / BEQ: already the head
    if (h & 0x80) { r[FV_ANIM_QUEUE_TAIL] = (uint8_t)idx; r[FV_ANIM_QUEUE_HEAD] = (uint8_t)idx; }  // C9D6 BMI -> C9C5/C9C6: empty
    else { r[FV_OBJ_ANIM_QUEUE_NEXT + idx] = (uint8_t)h; r[FV_ANIM_QUEUE_HEAD] = (uint8_t)idx; }       // C9D8/C9DB: our next = old head
  } else {                                                  // C9A6-CA06
    int tl = r[FV_ANIM_QUEUE_TAIL];
    if (idx == tl) return;                                  // C9A6 CPX $77 / BEQ: already the tail
    if (!(tl & 0x80) && !(r[FV_OBJ_ANIM_QUEUE_NEXT + idx] & 0x80)) return;  // C9AE LDA $1081,X / BPL: already linked in
    if (tl & 0x80) { r[FV_ANIM_QUEUE_TAIL] = (uint8_t)idx; r[FV_ANIM_QUEUE_HEAD] = (uint8_t)idx; } // C9B6 CPX #80 / BPL -> C9C6
    else { r[FV_OBJ_ANIM_QUEUE_NEXT + tl] = (uint8_t)idx; r[FV_ANIM_QUEUE_TAIL] = (uint8_t)idx; }      // C9BA/C9BD: old tail's next = us
  }
  r[FV_OBJ_ANIM_PHASE + idx] = (uint8_t)((r[FV_OBJ_ANIM_PHASE + idx] + 1) & 0xFF); // INC phase (C9C0/C9CB/C9DD/CA06)
  int mode = r[FV_OBJ_ANIM_PLAY + idx];                               // reload (CA09): pick the modifier table
  int mod = (mode <= 1) ? r[FV_OBJ_ANIM_MODE + idx] : r[FV_OBJ_ANIM_ONCE_ID + idx];
  // CA22 CLC / ADC $1580,X / STA $C1, then CA2E ADC $C1 with no CLC, so the first add's 16-bit carry-out lands
  // in the index (mod*4 + $1580 can pass $FFFF).
  int sum = ((mod & 0xFF) << 2) + (r[FV_OBJ_ANIM_DUR_BASE + idx] | (r[FV_OBJ_ANIM_DUR_BASE + 1 + idx] << 8));
  int c1 = sum & 0xFFFF;
  // CA26 STA $C1 is a 16-bit store to $01C1/$01C2 (DP = $0100); op 0x88's blob arm (C0/4A23) writes the same
  // scratch.
  PUT16(r, TMP_ANIM_DURATIONS, c1);
  int ix = ((r[FV_OBJ_ANIM_PHASE + idx] & 0xFF) + c1 + (sum > 0xFFFF)) & 0xFFFF;  // phase-indexed offset into $E4
  int a = (ROM_BANK_E4 + ix < romLen) ? MR(ROM_BANK_E4 + ix) : 0;
  if (a != 0) { r[FV_OBJ_ANIM_TIMER + idx] = (uint8_t)a; return; }     // CA72: store, phase persists
  a = (0x240000 + c1 < romLen) ? MR(0x240000 + c1) : 0;    // CA45: re-look-up at the phaseless base
  r[FV_OBJ_ANIM_TIMER + idx] = (uint8_t)a;
  if (mode != 2) { r[FV_OBJ_ANIM_PHASE + idx] = 0; return; }           // CA48-CA4D / CA6A: phase := 0
  // CA4F-CA69, the mode-2 ping-pong on $7F0B01,X (two chained DECs): the sequence plays forward to its $FF sentinel,
  // then reverses instead of restarting. anim_rate_c98a_5614.md.
  { int v = r[FV_OBJ_ANIM_OP_STATE + idx];                               // $7F0B01,X ($7F is at +0x10000)
    if (((v - 1) & 0xFF) == 0)      r[FV_OBJ_ANIM_PHASE + idx] = (uint8_t)(r[FV_OBJ_ANIM_PHASE + idx] - 1);
    else if (((v - 2) & 0xFF) == 0) { r[FV_OBJ_ANIM_OP_STATE + idx] = 1;
                                      r[FV_OBJ_ANIM_PHASE + idx] = (uint8_t)(r[FV_OBJ_ANIM_PHASE + idx] - 1); }
    else { r[FV_OBJ_ANIM_OP_STATE + idx] = (uint8_t)((v - 2) & 0xFF); r[FV_OBJ_ANIM_PHASE + idx] = 0; } }
}

int CtFieldFrameLookup(uint8_t* r, const uint8_t* rom, int romLen, int idx) {
  int cfg = r[FV_OBJ_ANIM_PLAY + idx];
  if (cfg == 3) return r[FV_OBJ_STATIC_FRAME + idx];                     // CBF9: static-frame short-circuit
  int facing = r[FV_OBJ_FACING + idx];
  int b1480 = r[FV_OBJ_ANIM_FACING_STRIDE + idx] | (r[FV_OBJ_ANIM_FACING_STRIDE + 1 + idx] << 8);     // 16-bit walk-offset
  int b1500 = r[FV_OBJ_ANIM_SEQ_BASE + idx] | (r[FV_OBJ_ANIM_SEQ_BASE + 1 + idx] << 8);     // 16-bit sequence base
  int d6;
  // C0/CB3D-CB43: BEQ (facing 0) / CMP #02 / BEQ (facing 2) / BPL. The BPL tests the sign of A - 2, so facing 1
  // (1 - 2 = $FF) falls through to CB45, the x1 row; only facing 3 and above reach CB5B, the x3 row.
  if (facing == 0)                  d6 = b1500;             // CB52  -> base only
  else if (facing == 2)             d6 = b1480 * 2 + b1500; // CB6E  -> x2
  else if ((facing - 2) & 0x80)     d6 = b1480 + b1500;     // CB45  -> x1  (facing 1)
  else                              d6 = b1480 * 3 + b1500; // CB5B  -> x3  (facing 3 and above)
  int ph = r[FV_OBJ_ANIM_PHASE + idx] & 0xFF;                          // phase
  int mod = (cfg == 2) ? r[FV_OBJ_ANIM_ONCE_ID + idx] : r[FV_OBJ_ANIM_MODE + idx]; // CB8D ($1781) vs CBB1 ($1680)
  d6 = (d6 + ((mod & 0xFF) << 2) + ph) & 0xFFFF;
  int fb = (ROM_BANK_E4 + d6 < romLen) ? MR(ROM_BANK_E4 + d6) : 0xFF;  // CB9E/CBC2: [$D6] in bank $E4
  if (fb == 0xFF && cfg == 2) {
    // C0/CBA4-CBB0, the mode-2 arm of the sentinel: decrement the repeat state (unless v == 1, CBA9 BEQ) and
    // return CLC, "do not commit this frame". The wrap below is the cfg != 2 path only (CB8B BNE ->CBB1).
    int v = r[FV_OBJ_ANIM_OP_STATE + idx];
    if (((v - 1) & 0xFF) != 0) r[FV_OBJ_ANIM_OP_STATE + idx] = (uint8_t)((v - 1) & 0xFF);
    return -1;                                              // CBAF: CLC = do not commit
  }
  if (fb == 0xFF) {
    // The wrap, C0/CBC8-CBDA: the ROM rewinds $D6 by $D9 (the phase, C0/CB7A-CB80), marks the phase $FF and
    // re-fetches, returning that byte with carry set like the normal path (the shared SEC / RTS at CBDA).
    d6 = (d6 - ph) & 0xFFFF;                                // CBCA-CBCF
    r[FV_OBJ_ANIM_PHASE + idx] = 0xFF;                                 // CBD3-CBD5
    fb = (0x240000 + d6 < romLen) ? MR(0x240000 + d6) : 0xFF;   // CBD8: the re-fetch
  }
  return fb;
}

// ---- C0/9E84: the PC's facing selector (disasm/notes/player_anim_9e84.md) ----
// Called from the head of C0/9E29 before it copies the velocity. Indexes a 64-entry word table at $C0:9FF7 from
// the two velocity deltas and dispatches to 16 handlers plus an idle default. It owns $1600 (the facing), not
// $0F01. `ct.exe --sweepanim` checks it against the ROM.

// The shared 15-byte tail every arm ends in (A171/A1A4/A1BB/A1D2/A211/A23D/A254 differ only in k). The CMP guard
// matters: an unchanged mode resets neither phase nor timer, so the walk phase does not stutter while a direction
// is held.
static void ctAnimMode(uint8_t* r, int y, int k) {
  if (r[FV_OBJ_ANIM_MODE + y] == (uint8_t)k) return;               // A175 LDA $1680,Y / CMP #k / BEQ rts
  r[FV_OBJ_ANIM_MODE + y] = (uint8_t)k;
  r[FV_OBJ_ANIM_PHASE + y] = 0;                                     // phase
  r[FV_OBJ_ANIM_TIMER + y] = 0;                                     // timer
}

// C0/A18C, the run tail. A live velocity, a non-lead object, or $E5 set all mean run; all of them clear means
// the player asked to run and did not move: the run-into-wall head-shake.
static void ctAnimRunTail(uint8_t* r, int y) {
  r[BR_FIELD_IDLE_COUNTER] = 0; r[BR_FIELD_IDLE_COUNTER + 1] = 0;                          // A18C STZ $58 / A18E STZ $59
  if (r[FV_LEAD_VEL_X] || r[FV_LEAD_VEL_X + 1] || y != r[FV_PARTY_LEAD] || r[FV_ANIM_RUN])
    ctAnimMode(r, y, 0x06);                              // A1A4, k = $06 run
  else
    ctAnimMode(r, y, 0x17);                              // A1BB, k = $17 head-shake
}

// C0/A171, the walk tail. It opens with the same STZ $58 / STZ $59 as the run tail.
static void ctAnimWalkTail(uint8_t* r, int y) {
  r[BR_FIELD_IDLE_COUNTER] = 0; r[BR_FIELD_IDLE_COUNTER + 1] = 0;                          // A171 STZ $58 / A173 STZ $59
  ctAnimMode(r, y, 0x01);                                // A175, k = $01 walk
}

// C0/A1E9, the idle chain, reached through the table's $9FF2 default (`LDX $6D / BRL ->A1E9`).
// Standing still puts both deltas at 0, so the index is 0 and every zero slot lands here.
static void ctAnimIdleChain(uint8_t* r, const uint8_t* rom, int romLen, int y) {
  // A1E9 LDA $62 / BEQ ->A1F7 / CMP #02 / BNE ->A1F7 / CPY $97 / BNE ->A1F7 / A1F5 BRA ->A1D2
  if (r[FR_DECISION_STATE] == 0x02 && y == r[FV_PARTY_LEAD]) { ctAnimMode(r, y, 0x19); return; }
  if (r[FR_PLAYER_CONTROL] == 0) { ctAnimMode(r, y, 0x00); return; }         // A1F7/A1F9 -> A211
  // A1FB REP #20: $58 is read as a word from here to A20E, and the compare is 16-bit.
  int c = r[BR_FIELD_IDLE_COUNTER] | (r[BR_FIELD_IDLE_COUNTER + 1] << 8);                           // A1FD LDA $58
  if (c != 0x02FF) {                                              // A1FF CMP #02FF / A202 BEQ ->A22A
    if (c < 0x02FF) { ctAnimMode(r, y, 0x00); return; }           // A204 BCC ->A211
    if ((c & 0x007F) != 0x007F) return;                           // A206-A20C; A20E SEP #20 / A210 RTS
  }                                                               //   -- that arm writes nothing
  // A22A LDA #8000 / A22D TSB $58, 16-bit (`A9 00 80`; a linear disassembler that has seen A20E's SEP misreads it
  // as LDA #00 / BRA). It ORs into the original counter: A206's AND #007F changed A, not memory.
  int v = (c | 0x8000) & 0xFFFF;
  r[BR_FIELD_IDLE_COUNTER] = (uint8_t)v; r[BR_FIELD_IDLE_COUNTER + 1] = (uint8_t)(v >> 8);
  int t = (r[FR_RANDOM_CURSOR] + 1) & 0xFF;                                 // A22F SEP #20 / A231 INC $F8
  r[FR_RANDOM_CURSOR] = (uint8_t)t;
  int a = CtRomByte(rom, romLen, 0xFE00 + t);                     // A233 LDA $F8 / TAX / A236 LDA $FE00,X
                                                                  //   DB = $00 and bank $00:$FE00 mirrors
                                                                  //   $C0:$FE00 = file offset $FE00.
  if (a >= 0x08) { ctAnimMode(r, y, 0x00); return; }              // A239 CMP #08 / A23B BCS ->A211
  ctAnimMode(r, y, 0x21);                                         // A23D, k = $21 idle blink
}

void CtPlayerAnimSelect(uint8_t* r, const uint8_t* rom, int romLen, int idx) {
  r[FV_ANIM_RUN] = 0;                                    // 9E84 STZ $E5
  int y = idx;                                           // 9E86 LDY $6D
  if (r[FV_LEAD_SHAPE] != 0) {                                  // 9E88 LDA $1D34 / 9E8B BEQ ->9EAF
    if (r[FV_LEAD_SHAPE] & 0x04) {                              // 9E8D BIT #04 / 9E8F BNE ->9E95
      // 9E95 LDA $1D2D / 9E98 BEQ ->9EA4
      if (r[FV_LEAD_PREADJ_X + 1] == 0) { r[FV_OBJ_ANIM_PHASE + y] = 0; r[FV_OBJ_ANIM_TIMER + y] = 0; return; }      // 9EA4-9EAE
      // 9E9A BPL / EOR #FF / INC A / 9E9F CMP #18 / 9EA1 BRL ->A254. BRL is unconditional, so the CMP and the
      // fold above it are dead.
      ctAnimMode(r, y, 0x1B);                            // A254, k = $1B
      return;
    }
    r[FV_ANIM_RUN] = 1;                                  // 9E91 INC $E5 (from the STZ above) / BRA ->9EAF
  }
  // The index. The negative fold is EOR #FF / CLC / ADC #21 = (0x20 - a) & 0xFF, not a negate, and only the X
  // axis is shifted, so the axes occupy different bits. AND #7E keeps bits 1..6: an even index into 64 words.
  int bx = r[FV_LEAD_PREADJ_X];                                    // 9EAF
  if (bx & 0x80) bx = ((bx ^ 0xFF) + 0x21) & 0xFF;       // 9EB2 BPL ->9EB9 / 9EB4-9EB8
  int sh = (bx >> 3) & 0xFF;                             // 9EB9 LSR A x3
  r[FV_ANIM_SHIFT] = (uint8_t)sh;                        // 9EBC STA $DB
  int by = r[FV_LEAD_PREADJ_X + 1];                                    // 9EBE
  if (by & 0x80) by = ((by ^ 0xFF) + 0x21) & 0xFF;       // 9EC1 BPL ->9EC8 / 9EC3-9EC7
  // 9ECA AND #7E. CtAnimDispatch9FF7 masks again for the follower entries (C0/9F1C, 9F6B, 9FCF) that compute
  // their own index.
  int ix = (by | sh) & 0x7E;                             // 9EC8 ORA $DB / 9ECA AND #7E / TAX
  CtAnimDispatch9FF7(r, rom, romLen, y, ix);             // 9ECD JSR ($9FF7,X)
}

// JSR ($9FF7,X): the facing/anim handler table (C0/A079-A0C8 the cardinal arms, C0/A0C9-A170 the diagonal ones), shared by the lead's selector (C0/9ECD) and the follower entries
// C0/9F1C, C0/9F6B (after a ring advance) and C0/9FCF (the hold arm). Every handler begins LDX $6D, so it runs on
// the current object whichever entry reached it.
// x = $6D (every facing handler's own `LDX $6D`), y = the caller's Y, which the tails (C0/A171, A18C, A1E9's chain: `,Y`)
// store through. The lead and a follower's advance have Y = $6D; a follower's hold keeps its slot ($99 / $9B) in Y.
void ctAnimDispatchXY(uint8_t* r, const uint8_t* rom, int romLen, int x, int y, int ix) {
  ix &= 0x7E;
  int t = MR(0x9FF7 + ix) | (MR(0x9FF8 + ix) << 8);    // 9ECD JSR ($9FF7,X)
  // The handlers' operands are read from the ROM, not copied into a table. Each handler reloads X = idx (LDX $6D)
  // over the TAX above, so it stores through the object index.
  if (t == 0x9FF2) { ctAnimIdleChain(r, rom, romLen, y); return; }               // the default arm
  int tail, d;
  if (t >= 0xA079 && t < 0xA0C9) {                       // cardinal, stride $0A: unconditional facing
    r[FV_OBJ_FACING + x] = MR(t + 3);                          // +2 LDA #f  -> the operand at +3
    d = MR(t + 8) | (MR(t + 9) << 8);                  // +7 BRL, operand at +8, next instr at +10
    tail = (t + 10 + ((d >= 0x8000) ? d - 0x10000 : d)) & 0xFFFF;
  } else if (t >= 0xA0C9 && t < 0xA171) {                // diagonal, stride $15: keep-else-force
    int cur = r[FV_OBJ_FACING + x];                             // +2 LDA $1600,X
    if (cur != MR(t + 6) && cur != MR(t + 10))         // +5 CMP #a / +9 CMP #b
      r[FV_OBJ_FACING + x] = MR(t + 14);                       // +13 LDA #a / +15 STA $1600,X
    d = MR(t + 19) | (MR(t + 20) << 8);                // +18 BRL, operand at +19, next instr at +21
    tail = (t + 21 + ((d >= 0x8000) ? d - 0x10000 : d)) & 0xFFFF;
  } else return;                                         // not a shape this port knows
  if (tail == 0xA171)      ctAnimWalkTail(r, y);
  else if (tail == 0xA18C) ctAnimRunTail(r, y);
}
void CtAnimDispatch9FF7(uint8_t* r, const uint8_t* rom, int romLen, int y, int ix) { ctAnimDispatchXY(r, rom, romLen, y, y, ix); }
// C0/A254 and its siblings, reached by name from the follower entries (9EEE / 9F3D BRL ->A254 = mode $1B, the
// stair walk), through the same CMP-guarded store.
void CtAnimModeSet(uint8_t* r, int y, int k) { ctAnimMode(r, y, k); }

// C0/9E29: the PC controller's apply, reached from C0/3040: the velocity $1D32/$1D33 (from C0/881E) into $1900,Y /
// $1980,Y, and on the non-zero arm the party path-history ring (seven arrays $7F0C00-$7F0F00, cursor $AB).
// C0/9E84 (CtPlayerAnimSelect) is not called here. party_follower_ring.md.
void ct9E29Apply(uint8_t* r, int idx) {
  int vx = r[FV_LEAD_VEL_X], vy = r[FV_LEAD_VEL_X + 1];
  if (vx == 0 && vy == 0) {                                // 9E2C/9E31 both zero -> 9E36
    r[FV_OBJ_VEL_X + idx] = 0; r[FV_OBJ_VEL_Y + idx] = 0;              // 9E38 / 9E3B STZ
    return;
  }
  int ab = (r[FV_RING_HEAD] + 1) & 0x7F;                         // 9E42 LDA $AB / INC A / AND #7F / STA $AB
  r[FV_RING_HEAD] = (uint8_t)ab;                                 //   ($AB is DP-relative, DP = $0100)
  r[FV_OBJ_VEL_X + idx] = (uint8_t)vx; r[FV_RING_VEL_X + ab] = (uint8_t)vx;   // 9E4F / 9E53
  r[FV_OBJ_VEL_Y + idx] = (uint8_t)vy; r[FV_RING_VEL_Y + ab] = (uint8_t)vy;   // 9E59 / 9E5D
  r[FV_RING_PREADJ_X + ab] = r[FV_LEAD_PREADJ_X];                             // 9E63
  r[FV_RING_PREADJ_Y + ab] = r[FV_LEAD_PREADJ_X + 1];                             // 9E6A
  r[FV_RING_PRIO + ab] = r[FV_OBJ_PRIO + idx];                       // 9E6E LDA $0C00,Y (Y = $6D)
  r[FV_RING_PRIO2 + ab] = r[FV_OBJ_PRIO + 1 + idx];                       // 9E75
  r[FV_RING_SHAPE + ab] = r[FV_LEAD_SHAPE];                             // 9E7C
}

// ---- C0/E952 - C0/EA62: the four-slot sprite-assembly arena; C0/CAD9: the drain's per-object visit ----
// $0BC0..$0BC3 = the owner table (bit 7 set = free, else the owner's $6D); a grant writes $3800 + slot*$200 into
// $0D80,X. The pool is not frame-scoped (C0/CA76's $09A0 gate and raster budget). disasm/notes/anim_drain_cad9.md.

int CtArenaAlloc(uint8_t* r, int idx, int n) {
  // C0/E952 (n=1) / C0/E97A (n=2) / C0/E9AA (n=3). The scan bound is 4/3/2 (4-(n-1)), and a multi-slot claim needs
  // consecutive slots (E984 / E9B4 / E9B9 each BPL back to the INX on the first occupied follower).
  for (int k = 0; k + n <= 4; k++) {                      // E974 CPX #04 / E9A4 #03 / E9DC #02
    int free = 1;
    for (int j = 0; j < n; j++) if (!(r[FV_ARENA_OWNER + k + j] & 0x80)) { free = 0; break; }  // BPL = occupied
    if (!free) continue;
    for (int j = 0; j < n; j++) r[FV_ARENA_OWNER + k + j] = (uint8_t)idx;   // owner := $6D
    int a = 0x3800 + k * 0x200;                           // E95E-E967 TXA/XBA/AND #FF00/ASL/ADC #3800
    r[FV_OBJ_ARENA_BASE + idx] = (uint8_t)a;                         // E96A LDX $6D / E96C STA $0D80,X (16-bit)
    r[FV_OBJ_ARENA_BASE + 1 + idx] = (uint8_t)(a >> 8);
    return 1;                                             // E971 / E9A1 / E9D9 SEC = granted
  }
  return 0;                                               // E978 / E9A8 / E9E0 CLC = pool full
}

void CtArenaFree(uint8_t* r, int idx, int n) {
  // C0/E9E2 (n=1) / C0/E9FF (n=2) / C0/EA1F (n=3), called from C0/B701 once the object's staged-pass
  // count $1B00,X reaches the class arity. Note: once it finds k the ROM frees slots k..k+n-1 without checking that
  // the followers are owned by $6D.
  int bound = 4 - (n - 1);                                // E9F0 #04 / EA0D #03 / EA2D #02
  for (int k = 0; k < bound; k++) {
    if (r[FV_ARENA_OWNER + k] != (uint8_t)idx) continue;          // E9EB / EA08 / EA28 CMP $6D
    for (int j = 0; j < n; j++) r[FV_ARENA_OWNER + k + j] = 0x80; // E9F9 / EA16-EA19 / EA36-EA3C
    return;
  }
  // not found -> silent no-op (E9F4 / EA11 / EA31)
}

void CtArenaFreeRun(uint8_t* r, int idx) {
  // C0/EA42: the class-agnostic release: free every consecutive slot owned by $6D (1 to 4). Used by the camera-window
  // falling edge (C0/A918) and the scene-entry sweep (C0/B117); not the same as CtArenaFree(r, idx, 1), which would
  // leak a class-2 object's other two slots. EA42 has no SEP/REP; X is 8-bit on entry.
  int k = 0;
  for (; k < 4; k++) if (r[FV_ARENA_OWNER + k] == (uint8_t)idx) break;   // EA44-EA4E
  if (k == 4) return;                                            // EA50 RTS
  for (;;) {
    r[FV_ARENA_OWNER + k] = 0x80;                                        // EA51-EA53
    if (++k == 4) return;                                        // EA56-EA59
    if (r[FV_ARENA_OWNER + k] != (uint8_t)idx) return;                   // EA5B-EA60
  }
}

// A 24-bit read as the handlers' `LDA [$D3],Y` sees it. HiROM: banks $C0-$FF are ROM at file offset (bank-$C0)<<16;
// $7E/$7F are WRAM; banks $00-$3F (and $80-$BF) expose $7E:0000-1FFF below $2000. Anything else is not modelled and
// returns 0 (the live sprite tables use banks $D2/$D3/$D4).
int romRead24(const uint8_t* r, const uint8_t* rom, int romLen, int bank, int addr) {
  bank &= 0xFF; addr &= 0xFFFF;
  if (bank >= 0xC0) { int off = ((bank - 0xC0) << 16) | addr; return off < romLen ? MR(off) : 0; }
  if (bank == 0x7E || bank == 0x7F) return r[((bank - 0x7E) << 16) | addr];
  if ((bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF)) && addr < 0x2000) return r[addr];
  return 0;
}

// The same read as a flat 24-bit address, for the two copiers' `[$CD],Y` / `$D20000,X` forms, both
// of which can carry out of their base bank.
int romRead24Flat(const uint8_t* r, const uint8_t* rom, int romLen, int a24) {
  return romRead24(r, rom, romLen, (a24 >> 16) & 0xFF, a24 & 0xFFFF);
}

void ctAnimBlit(uint8_t* r, const uint8_t* rom, int romLen, int idx,
                       int rec, int recBank, const CtBlitSeg* seg) {
  int gfxBank = r[FV_OBJ_GFX_BANK + idx];                            // $CF
  int gfxAddr = r[FV_OBJ_GFX_ADDR + idx] | (r[FV_OBJ_GFX_ADDR + 1 + idx] << 8);   // $CD/$CE
  int bi = seg->wIdx ? (r[FR_CURRENT_OBJECT] | (r[FR_CURRENT_OBJECT + 1] << 8)) : idx;                    // see CtBlitSeg
  int dst = ((r[FV_OBJ_ARENA_BASE + bi] | (r[FV_OBJ_ARENA_BASE + 1 + bi] << 8)) + seg->dOff) & 0xFFFF;    // $D0 (CC1B / D5C4..)
  for (int t = 0; t < seg->n; t++) {
    int wo = seg->wOff + t * 2;
    int w = romRead24(r, rom, romLen, recBank, rec + wo)
          | (romRead24(r, rom, romLen, recBank, rec + wo + 1) << 8);      // CC5D LDA [$D3],Y
    int off = (w & 0x07FF) << 5;
    int d = (dst + t * 0x20) & 0xFFFF;
    if (w & 0x4000) {                                       // CC5F BIT #4000 -> C0/E534
      // `LDA [$CD],Y` is a 24-bit add, so it can carry out of $CF into the next bank.
      int base = ((gfxBank & 0xFF) << 16) | gfxAddr;
      for (int i = 0; i < 32; i++)
        r[B7_IMAGE((d + i) & 0xFFFF)] =
            MR(0xFD00 + romRead24Flat(r, rom, romLen, base + off + i));   // E546 LDA $FD00,X
    } else {                                                // C0/E687
      int sb = (gfxBank == 0x7F || gfxBank == 0xD2 || gfxBank == 0xD3 || gfxBank == 0xD4)
             ? gfxBank : 0xD5;                              // E699-E6B3, else E6B6's hardcoded $D5
      int x = (gfxAddr + off) & 0xFFFF;                     // E691 CLC / ADC $CD -- a 16-bit add
      for (int i = 0; i < 32; i++)
        r[B7_IMAGE((d + i) & 0xFFFF)] =
            (uint8_t)romRead24Flat(r, rom, romLen, ((sb & 0xFF) << 16) + x + i);
    }
  }
}

// C0/CC17-CDBE, the tile half, shared by the three classes: CC17-CC3B the frame record pointer (ctAnimRec),
// CC3F-CC76 the pixel copy (ctAnimBlit), CC78-CCB4 the upload queue append (ctAnimAppend), CCB6-CDBE the OBJ template
// (ctAnimTemplate). ctAnimRec: $1380,X + frame * stride ($28 / $50 / $78 by class), bank $1300,X. anim_drain_cad9.md.
int ctAnimRec(const uint8_t* r, int idx, int stride) {
  return ((r[FV_OBJ_ASM_ADDR + idx] | (r[FV_OBJ_ASM_ADDR + 1 + idx] << 8)) + r[FV_OBJ_FRAME + idx] * stride) & 0xFFFF;
}

// CC78-CCB4: the upload-queue append, once per sprite by the pass that returns CLC (CCA8, CFA8, D380, D858, DB17):
// seven 16-bit tables $0940-$09A0, cursor $79 by 2. The B offsets and lengths differ per class. anim_drain_cad9.md.
static void ctAnimAppend(uint8_t* r, int idx, int dstBOff, int srcBOff, int lenA, int lenB) {
  int dstA = ((r[FV_OBJ_TILE_BASE + idx] | (r[FV_OBJ_TILE_BASE + 1 + idx] << 8)) & 0x01FF) << 4;   // CC7C-CC85
  int srcA = r[FV_OBJ_ARENA_BASE + idx] | (r[FV_OBJ_ARENA_BASE + 1 + idx] << 8);                     // CC94, the arena base
  int q = r[FV_ANIM_UPLOAD_CURSOR] & 0xFF;                                               // $79, the 2-byte cursor
  #define CT_QW(tbl, v) do { r[(tbl) + q] = (uint8_t)(v); r[(tbl) + q + 1] = (uint8_t)((v) >> 8); } while (0)
  CT_QW(FR_OBJ_UPLOAD_DST_A, dstA);                                                    // CC88
  CT_QW(FR_OBJ_UPLOAD_DST_A + 0x20, (dstA + dstBOff) & 0xFFFF);                               // CC8C-CC8F
  CT_QW(FR_OBJ_UPLOAD_SRC_A, srcA);                                                    // CC99
  CT_QW(FR_OBJ_UPLOAD_SRC_A + 0x20, (srcA + srcBOff) & 0xFFFF);                               // CC9D-CCA0
  CT_QW(FR_OBJ_UPLOAD_LEN_A, lenA);                                                    // CCA3-CCA6
  CT_QW(FR_OBJ_UPLOAD_LEN_B, lenB);                                                    // CCA9
  int used = ((r[FR_OBJ_UPLOAD_USED + q] | (r[FR_OBJ_UPLOAD_USED + 1 + q] << 8)) + 1) & 0xFFFF;        // CCAC INC, 16-bit
  r[FR_OBJ_UPLOAD_USED + q] = (uint8_t)used; r[FR_OBJ_UPLOAD_USED + 1 + q] = (uint8_t)(used >> 8);
  q = (q + 2) & 0xFF;                                                     // CCAF/CCB0 INX INX
  r[FR_OBJ_UPLOAD_USED + q] = 0; r[FR_OBJ_UPLOAD_USED + 1 + q] = 0;                                   // CCB1 STZ, also 16-bit
  r[FV_ANIM_UPLOAD_CURSOR] = (uint8_t)q;                                                 // CCB4 STX $79
  #undef CT_QW
}

// CCB6-CDBE: the OBJ template at $7F4802 + $1700,X, once per sprite: `pieces` 8-byte entries, +2/+3, +4, +6 and +7
// written; `recOff` = past the tile words ($20 / $40 / $60 by class). Class 0 picks the priority by each piece's +4
// against #E8, classes 1 and 2 by piece index. g_ctAnimShown: `$0F01,X` as it stood when the template was last
// written (FF = none since the scene's init), what CtAnimShownFrame returns. anim_drain_cad9.md.
uint8_t g_ctAnimShown[64];
CtRecordOf g_ctRecord[128];
CtRecordOf* ctRecord(const uint8_t* r, int idx, int e) {
  return &g_ctRecord[(((r[FV_OBJ_TEMPLATE_OFFSET + idx] | (r[FV_OBJ_TEMPLATE_OFFSET + 1 + idx] << 8)) >> 3) + e) & 0x7F];
}
void ctRecordsForget(void) { for (int k = 0; k < 128; k++) g_ctRecord[k] = (CtRecordOf){ -1, 0xFF, 0 }; }
// The records of a WRAM that came from elsewhere (a snapshot, a seed): each drawn object's hold the frame it committed,
// but one between its commit and its last staging visit (`$1B00,X`), whose template is still the frame before.
void CtObjRecordsFromImage(const uint8_t* r) {
  ctRecordsForget(); CtDrawListClear();
  for (int o = 0; o < 64; o++) {
    const int idx = o * 2, cls = r[FV_OBJ_CLASS + idx] & 3, staged = r[MR_FIELD_OBJ_STAGED_PASSES + idx] & 0x7F;
    if ((r[FV_OBJ_DRAW_UNLINKED + idx] & 0x80) || cls == 3 || r[FV_OBJ_FRAME + idx] == 0xFF || (staged && staged <= cls)) continue;
    for (int e = 0; e < 4 * (cls + 1); e++) *ctRecord(r, idx, e) = (CtRecordOf){ (int16_t)o, r[FV_OBJ_FRAME + idx], (uint8_t)e };
  }
}
uint8_t CtAnimShownFrame(int obj) { return (obj >= 0 && obj < 64) ? g_ctAnimShown[obj] : 0xFF; }
// ...and the priority pair its pieces took: each record's attribute (+7) is written by the template alone -- `$0F81,Y |
// $0D01,Y` and one of `$0C00,Y` / `$0C01,Y` (CD47.. / D4C6..) -- and the emitters store only the position (+0 / +1). So a
// change of `$0C00,X` / `$0C01,X` (the mover's C0/AD90, op 0x8E) reaches the screen at the object's NEXT template.
uint8_t g_ctAnimShownPrio[64][2], g_ctAnimShownOk[64];
int CtAnimShownPrio(int obj, uint8_t* p0, uint8_t* p1) {
  if (obj < 0 || obj >= 64 || !g_ctAnimShownOk[obj]) return 0;
  *p0 = g_ctAnimShownPrio[obj][0]; *p1 = g_ctAnimShownPrio[obj][1];
  return 1;
}
static void ctAnimTemplate(uint8_t* r, const uint8_t* rom, int romLen, int idx,
                           int rec, int recBank, int pieces, int recOff, int e8Test, int jumpAt) {
  ctAnimTemplateTo(r, rom, romLen, idx, rec, recBank, pieces, recOff, e8Test, jumpAt, B7_OBJ_PIECES_STAGED, 1);
}
void ctAnimTemplateTo(uint8_t* r, const uint8_t* rom, int romLen, int idx, int rec, int recBank, int pieces,
                             int recOff, int e8Test, int jumpAt, int dst, int track) {
  if (track && idx >= 0 && idx < 0x80 && !(idx & 1)) g_ctAnimShown[idx >> 1] = r[FV_OBJ_FRAME + idx];   // (THE TEMPLATE'S FRAME)
  int base = r[FV_OBJ_TEMPLATE_OFFSET + idx] | (r[FV_OBJ_TEMPLATE_OFFSET + 1 + idx] << 8);   // CCB8 8-bit LDX / CCBA 16-bit LDA / CCBF TAX
  int y16 = r[FR_CURRENT_OBJECT] | (r[FR_CURRENT_OBJECT + 1] << 8);                // CD2C LDY $6D, Y 16-bit (REP #10 at CCBD)
  if (track && idx >= 0 && idx < 0x80 && !(idx & 1)) {   // (THE TEMPLATE'S PRIORITY)
    g_ctAnimShownPrio[idx >> 1][0] = r[FV_OBJ_PRIO + y16]; g_ctAnimShownPrio[idx >> 1][1] = r[FV_OBJ_PRIO + 1 + y16]; g_ctAnimShownOk[idx >> 1] = 1; }
  int tile = r[FV_OBJ_TILE_BASE + y16] & 0xFF;                     // CD2E, an 8-bit load
  int attr = (r[FV_OBJ_PALETTE + y16] | r[FV_OBJ_TILE_BASE + 1 + y16]) & 0xFF; // CD47-CD4D -> $D9
  for (int e = 0; e < pieces; e++) {
    *ctRecord(r, idx, e) = (CtRecordOf){ (int16_t)(idx >> 1), r[FV_OBJ_FRAME + idx], (uint8_t)e };        // (THE RECORD'S WRITER)
    int p = (dst + base + e * 8) & 0xFFFF;
    int xd = romRead24(r, rom, romLen, recBank, rec + recOff + e * 2);     // CCC5 LDA [$D3],Y
    int yd = romRead24(r, rom, romLen, recBank, rec + recOff + 1 + e * 2); // CCD8
    r[B7_IMAGE(p)]     = (uint8_t)xd;                                     // +2
    r[B7_IMAGE(p) + 1] = (uint8_t)((xd & 0x80) ? 0xFF : 0x00);            // +3, CCCB BPL sign-extend
    r[B7_IMAGE(p) + 2] = (uint8_t)yd;                                     // +4
    // +6: the tile advances by 2 per piece, plus one extra $10 in class 2 only, at a point that differs between its
    // geometries (DA02, non-$68: before piece 8; DCA9, $68: before piece 4). `jumpAt` < 0 means none.
    int tn = tile + e * 2 + ((jumpAt >= 0 && e >= jumpAt) ? 0x10 : 0);
    r[B7_IMAGE(p) + 4] = (uint8_t)(tn & 0xFF);                            // CD35 / DA00-DA03
    int pr = e8Test ? ((r[B7_IMAGE(p) + 2] >= 0xE8) ? r[FV_OBJ_PRIO + 1 + y16] : r[FV_OBJ_PRIO + y16])
                    : ((e < 4) ? r[FV_OBJ_PRIO + y16] : r[FV_OBJ_PRIO + 1 + y16]);
    r[B7_IMAGE(p) + 5] = (uint8_t)(attr | pr);                            // +7
  }
}

// C0/CBDC: class 0 (4 OBJ pieces): resolve, guard, allocate, commit, then the tile half (CC17-CDBE). Class 0 never
// returns SEC (its three RTS, CC03/CC09/CDC7, are all carry-clear), so the drain pops it after one visit; the
// resumable SEC protocol is classes 1 and 2's. `ct.exe --sweepcad9` checks it against the ROM.
static int ctAnimClass0(uint8_t* r, const uint8_t* rom, int romLen, int idx) {
  // CBF2-CBFE. CtFieldFrameLookup already folds in the $1780,X == 3 -> $1301,X short-circuit, so it is not
  // repeated here.
  int fb = CtFieldFrameLookup(r, rom, romLen, idx);
  if (fb < 0) return 0;                                   // CC01 BCS not taken -> CC03 RTS, C clear
  if (fb == r[FV_OBJ_FRAME + idx]) return 0;                    // CC04 CMP / CC07 BNE -> CC09 CLC/RTS
  r[TMP_ANIM_NEW_FRAME] = (uint8_t)fb;                    // CC0B STA $EE (DP = $0100)
  if (!CtArenaAlloc(r, idx, 1)) return 0;                 // CC0D JSR E952 / CC10 BCC -> CC09:
                                                          //   pool full -> the frame is dropped and
                                                          //   $0F01 keeps its old value
  r[FV_OBJ_FRAME + idx] = (uint8_t)fb;                          // CC12-CC14: the commit
  { static const CtBlitSeg SEG = { 0x000, 0x00, 16, 0 };  // CC17-CDBE, the whole tile half
    int rec = ctAnimRec(r, idx, 0x28), bk = r[FV_OBJ_ASM_BANK + idx];
    ctAnimBlit(r, rom, romLen, idx, rec, bk, &SEG);
    ctAnimAppend(r, idx, 0x100, 0x100, 0x0100, 0x0100);
    ctAnimTemplate(r, rom, romLen, idx, rec, bk, 4, 0x20, 1, -1); }
  // CDBF LDX $6D runs with X 16-bit (REP #10 at CCBD; SEP #10 only at CDC4), so the INC uses the word $6D/$6E.
  int x16 = r[FR_CURRENT_OBJECT] | (r[FR_CURRENT_OBJECT + 1] << 8);                 // DP = $0100
  r[MR_FIELD_OBJ_STAGED_PASSES + x16] = (uint8_t)(r[MR_FIELD_OBJ_STAGED_PASSES + x16] + 1);       // CDC1 INC $1B00,X (staged-pass count)
  return 0;                                               // CDC6 CLC / CDC7 RTS
}

// C0/CEF5: class 1 (8 OBJ pieces, a $50-byte record, two consecutive arena slots). CF0B-CF1E: $1780,X == 3 -> CF21
// (one visit, 32 tiles, CLC); ($1B00,X & $7F) == 0 -> D28A, pass 1 (SEC); otherwise D30D, pass 2 (CLC).
// anim_drain_cad9.md sec. 8.
static int ctAnimClass1(uint8_t* r, const uint8_t* rom, int romLen, int idx) {
  int mode3 = (r[FV_OBJ_ANIM_PLAY + idx] == 3);                     // CF0B-CF12 CMP #03
  int x16 = r[FR_CURRENT_OBJECT] | (r[FR_CURRENT_OBJECT + 1] << 8);                 // DP = $0100
  int rec = ctAnimRec(r, idx, 0x50), bk = r[FV_OBJ_ASM_BANK + idx];   // class-1 record stride $50
  if (!mode3 && (r[MR_FIELD_OBJ_STAGED_PASSES + idx] & 0x7F) != 0) {          // CF14-CF1B -> D30D, pass 2
    static const CtBlitSeg S2 = { 0x200, 0x20, 16, 0 };   // D30F: base + $200, tile words 16..31
    ctAnimBlit(r, rom, romLen, idx, rec, bk, &S2);
    ctAnimAppend(r, idx, 0x100, 0x200, 0x0200, 0x0200);   // D380: dstB +$100 but srcB +$200
    ctAnimTemplate(r, rom, romLen, idx, rec, bk, 8, 0x40, 0, -1);   // D3B9 LDY #0040, 8 pieces
    r[MR_FIELD_OBJ_STAGED_PASSES + x16] = (uint8_t)(r[MR_FIELD_OBJ_STAGED_PASSES + x16] + 1);     // D4F0, word-indexed
    return 0;                                             // D4F5 CLC / D4F6 RTS
  }
  // CF21 (mode 3) and D28A (pass 1) share the resolve/guard/allocate/commit. CtFieldFrameLookup
  // already folds the `$1780 == 3 -> $1301,X` case, which is exactly what CF21 reads directly.
  int fb = CtFieldFrameLookup(r, rom, romLen, idx);       // CF21 / D28A JSR C0/CB3A
  if (fb < 0) return 0;                                   // D28D BCS not taken -> D28F RTS
  if (fb == r[FV_OBJ_FRAME + idx]) return 0;                    // CF24-CF2A / D290-D296
  r[TMP_ANIM_NEW_FRAME] = (uint8_t)fb;                    // CF2B / D297 STA $EE
  if (!CtArenaAlloc(r, idx, 2)) return 0;                 // CF2D / D299 JSR C0/E97A -- two slots;
                                                          //   CF30 / D29C BCC -> drop the frame
  r[FV_OBJ_FRAME + idx] = (uint8_t)fb;                          // CF32-CF34 / D29E-D2A0
  rec = ctAnimRec(r, idx, 0x50);   // CC22/D2A3: the multiplier reads $0F01 after the commit, so
                                   // the record must be re-resolved here. Pass 2 has no commit
                                   // and correctly keeps the value resolved at entry.
  if (mode3) {
    static const CtBlitSeg S = { 0x000, 0x00, 32, 0 };    // CF6B #0020: both slots in one visit
    ctAnimBlit(r, rom, romLen, idx, rec, bk, &S);
    ctAnimAppend(r, idx, 0x100, 0x200, 0x0200, 0x0200);   // CFA8
    ctAnimTemplate(r, rom, romLen, idx, rec, bk, 8, 0x40, 0, -1);   // CFE3 LDY #0040
    r[MR_FIELD_OBJ_STAGED_PASSES + x16] = (uint8_t)(r[MR_FIELD_OBJ_STAGED_PASSES + x16] + 1);     // D11A  -- two increments in one visit,
    r[MR_FIELD_OBJ_STAGED_PASSES + x16] = (uint8_t)(r[MR_FIELD_OBJ_STAGED_PASSES + x16] + 1);     // D11D     so B701 sees the arity at once
    return 0;                                             // D122 CLC / D123 RTS
  }
  { static const CtBlitSeg S1 = { 0x000, 0x00, 16, 0 };   // D2A7: base, tile words 0..15.
    ctAnimBlit(r, rom, romLen, idx, rec, bk, &S1); }      //   Pass 1 does not append or build.
  r[MR_FIELD_OBJ_STAGED_PASSES + idx] = (uint8_t)(r[MR_FIELD_OBJ_STAGED_PASSES + idx] + 1);       // D308, byte-indexed (D304 SEP #30)
  return 1;                                               // D30B SEC -- "call me again"
}

// C0/D4F7: class 2 (12 OBJ pieces, a $78-byte record, three consecutive arena slots). Anim mode 3 returns SEC having
// done nothing (D50D-D514); $1B00,X & $7F picks the pass (D515-D51E) and $0D00,X == $68 one of two staging
// geometries. Phase 0 holds the lookup, guard, allocation and commit. anim_drain_cad9.md sec. 9.
static int ctAnimClass2(uint8_t* r, const uint8_t* rom, int romLen, int idx) {
  if (r[FV_OBJ_ANIM_PLAY + idx] == 3) return 1;                     // D510-D514: SEC, and NO work done
  int n = r[MR_FIELD_OBJ_STAGED_PASSES + idx] & 0x7F;                         // D515-D518
  int x16 = r[FR_CURRENT_OBJECT] | (r[FR_CURRENT_OBJECT + 1] << 8);
  // D520/D52D/D539: the low byte of $0D00,X picks one of two staging geometries (where each run lands and which tile
  // words it takes).
  int v68 = ((r[FV_OBJ_TILE_BASE + idx] & 0xFF) == 0x68);
  int rec = ctAnimRec(r, idx, 0x78), bk = r[FV_OBJ_ASM_BANK + idx];   // class-2 record stride $78
  //                                     dOff  wOff  n
  static const CtBlitSeg P0A[2] = { { 0x000, 0x00, 8, 0 }, { 0x200, 0x10, 8, 1 } };  // D546 / D5C4 (word)
  static const CtBlitSeg P0B[1] = { { 0x000, 0x00, 16, 0 } };                        // D608
  static const CtBlitSeg P1A[2] = { { 0x100, 0x20, 8, 0 }, { 0x300, 0x30, 8, 1 } };  // D68F / D6F4 (word)
  static const CtBlitSeg P1B[2] = { { 0x200, 0x20, 8, 0 }, { 0x400, 0x30, 8, 1 } };  // D73C / D7A1 (word)
  static const CtBlitSeg P2A[1] = { { 0x400, 0x40, 16, 0 } };                        // D7E7
  static const CtBlitSeg P2B[2] = { { 0x300, 0x40, 8, 0 }, { 0x500, 0x50, 8, 1 } };  // DA6B / DACE (word)
  if (n == 0) {                                           // D51A BEQ -> D52D -> D546 / D608
    int fb = CtFieldFrameLookup(r, rom, romLen, idx);     // D546 / D608 JSR C0/CB3A
    if (fb < 0) return 0;                                 // D549 BCS not taken -> D54B RTS
    if (fb == r[FV_OBJ_FRAME + idx]) return 0;                  // D54C-D552 the equality guard
    r[TMP_ANIM_NEW_FRAME] = (uint8_t)fb;                  // D553 / D615 STA $EE
    if (!CtArenaAlloc(r, idx, 3)) return 0;               // D555 / D617 JSR C0/E9AA -- three slots
    r[FV_OBJ_FRAME + idx] = (uint8_t)fb;                        // D55A-D55C / D61C-D61E
    rec = ctAnimRec(r, idx, 0x78);                        // the commit moved $0F01, so re-resolve
    if (v68) ctAnimBlit(r, rom, romLen, idx, rec, bk, &P0B[0]);
    else { ctAnimBlit(r, rom, romLen, idx, rec, bk, &P0A[0]);
           ctAnimBlit(r, rom, romLen, idx, rec, bk, &P0A[1]); }
    r[MR_FIELD_OBJ_STAGED_PASSES + idx] = (uint8_t)(r[MR_FIELD_OBJ_STAGED_PASSES + idx] + 1);     // D603 / D686, byte-indexed
    return 1;                                             // SEC
  }
  if (n == 1) {                                           // D51C CMP #01 / D51E BEQ -> D539
    const CtBlitSeg* p1 = v68 ? P1B : P1A;
    ctAnimBlit(r, rom, romLen, idx, rec, bk, &p1[0]);
    ctAnimBlit(r, rom, romLen, idx, rec, bk, &p1[1]);
    r[MR_FIELD_OBJ_STAGED_PASSES + idx] = (uint8_t)(r[MR_FIELD_OBJ_STAGED_PASSES + idx] + 1);     // D733 / D7E0, byte-indexed
    return 1;                                             // SEC
  }
  if (v68) { ctAnimBlit(r, rom, romLen, idx, rec, bk, &P2B[0]);
             ctAnimBlit(r, rom, romLen, idx, rec, bk, &P2B[1]);
             ctAnimAppend(r, idx, 0x100, 0x100, 0x0100, 0x0500); }   // DB07
  else     { ctAnimBlit(r, rom, romLen, idx, rec, bk, &P2A[0]);
             ctAnimAppend(r, idx, 0x300, 0x500, 0x0500, 0x0100); }   // D848 -- note the swap
  ctAnimTemplate(r, rom, romLen, idx, rec, bk, 12, 0x60, 0, v68 ? 4 : 8);  // D893/DB52 LDY #0060;
                                                          // DCA9 jumps at piece 4, DA02 at 8
  r[MR_FIELD_OBJ_STAGED_PASSES + x16] = (uint8_t)(r[MR_FIELD_OBJ_STAGED_PASSES + x16] + 1);       // DA62 / DD21, word-indexed
  return 0;                                               // CLC -- the object is finally popped
}

int CtAnimDrainVisit(uint8_t* r, const uint8_t* rom, int romLen, int idx) {
  // C0/CAD9. Four gate tests, all returning CLC (CLC makes C0/CA76 pop the object; SEC would keep it at the head).
  if (r[FV_OBJ_STATE + idx] & 0x80) return 0;                   // CADE BPL: bit 7 set = destroyed/inactive
  int a = r[FV_OBJ_VISIBLE + idx];
  if (a == 0 || (a & 0x80)) return 0;                     // CAE5 BEQ / CAE7 BMI (any $01-$7F passes)
  if (r[FV_OBJ_ACTIVE + idx] == 0) return 0;                     // CAEC: outside the camera window
  switch (r[FV_OBJ_CLASS + idx] & 3) {                          // CAEE-CAFD: the sprite's piece count
    case 0:  return ctAnimClass0(r, rom, romLen, idx);    // CAF3 BEQ / CB01 BRL C0/CBDC -- 4 pieces
    case 1:  return ctAnimClass1(r, rom, romLen, idx);    // CAF9 BRA / CB04 BRL C0/CEF5 -- 8 pieces
    case 2:  return ctAnimClass2(r, rom, romLen, idx);    // CAFD BEQ / CB07 BRL C0/D4F7 -- 12 pieces
    default: return 0;                                    // CAFF CLC/RTS -- class 3 is never drawn
                                                          // by this pass (C0/E12A handles it).
  }
}

int CtAnimRelease(uint8_t* r, int idx) {
  // C0/B701, called only by C0/B309 (B30C BCC = the draw gate: SEC = no OAM this frame). T = (class & 3) + 1 slots;
  // ($1B00,X & $7F) < T: bit 7 set -> the reposition emitter, CLC, else SEC; otherwise the instantiate emitter, free T
  // slots, $1B00,X = $80, CLC. anim_drain_cad9.md.
  int T = (r[FV_OBJ_CLASS + idx] & 3) + 1;                       // B703-B714 (class 3 falls out below)
  // Class 3: B712 BNE ->B785 / B785 BRL C0/C73A, a tail call (see ctOamEmitClass3); its carry is data-dependent.
  if ((r[FV_OBJ_CLASS + idx] & 3) == 3) return ctOamEmitClass3(r);
  int n = r[MR_FIELD_OBJ_STAGED_PASSES + idx];                                 // B716 / B737 / B75E
  int cls = r[FV_OBJ_CLASS + idx] & 3;
  if ((n & 0x7F) < T) {
    if (n & 0x80) {                                        // B732/B759/B780 emit, then CLC
      ctOamEmit(r, cls, (cls + 1) * 4, 0);                 // B788 / BA65 / BFF2 -- reposition
      return 0;
    }
    return 1;                                              // B71B/B73C/B763 SEC -- not fully staged
  }
  ctOamEmit(r, cls, (cls + 1) * 4, 1);                     // B8CA / BCDC / C2BF -- instantiate
  CtArenaFree(r, idx, T);                                  // B722 E9E2 / B747 E9FF / B76E EA1F
  r[MR_FIELD_OBJ_STAGED_PASSES + idx] = 0x80;                                  // B727-B729 / B74C-B74E / B773-B775
  return 0;                                                // B72C / B751 / B778 CLC
}

// ---- C0/B271: the draw pass, ported for the arena lifecycle ----
// Ported: the per-group cursor init (B271-B2A3), the bucket walk (B2A5-B2C2), the B701 gate (C0/B309), stage 2's
// cursor bookkeeping (B341 / B397 / B3BB) and the hide-the-stale-tail loops (B2C4-B306). `unresolved` (may be NULL)
// counts objects whose B701 gate could not be decided. oam.md.
int gCtDrawSkipped;   // objects the B701 gate refused (SEC) on the last pass -- see --sweepdraw
// Cumulative trips of the draw walk's non-convergence guard, reported by Belthasar's worldtest so the guard cannot
// hide a corrupted list.
int gCtDrawRunaway;
int gCtDrawClsMask;   // bitmask of the sprite classes that reached the draw list, i.e. the classes whose OAM bytes

int CtAnimDrainPass(uint8_t* r, const uint8_t* rom, int romLen, int scanline) {
  // C0/CA76. Pops the FIFO head into $6D and calls C0/CAD9 until the queue empties or the raster
  // deadline expires. SEC keeps the object at the head (a resumable multi-pass stage), CLC pops it.
  if (r[FR_OBJ_UPLOAD_USED] != 0) return 0;                            // CA76 LDA $09A0 / BEQ / RTS -- the whole
                                                           //   pass is skipped while the VRAM upload
                                                           //   queue holds work. An 8-bit read: $09A1
                                                           //   collects stale values because B201's
                                                           //   clear is STZ $A0, also 8-bit.
  r[FV_ANIM_UPLOAD_CURSOR] = 0;                                           // CA80 STZ $79 (the upload cursor; DP=$0100)
  int visits = 0;
  for (;;) {
    // CA85-CA9B, the raster deadline: the 9-bit V from two $213D reads (CA88-CA91); CA94 CMP #00F0 / BPL (vblank: no
    // limit), CA99 CMP $6B / BCS against the word $6B/$6C. The clock is the virtual beam (scanline < 0): V =
    // CT_DRAIN_VBEAM_ENTRY + visits * CT_DRAIN_VBEAM_STEP (src/core/room/ct_vbeam.h); a fixed `scanline` (0xF0) drains the
    // queue fully. anim_drain_cad9.md sec. 16.
    int v = scanline < 0 ? CT_DRAIN_VBEAM_ENTRY + visits * CT_DRAIN_VBEAM_STEP : (scanline & 0x1FF);
    int budget = r[FV_DRAIN_RASTER_DEADLINE] | (r[FV_DRAIN_RASTER_DEADLINE + 1] << 8);
    if (v < 0xF0 && v >= budget) return visits;            // CA9B BCS -> CAD6 SEP #20 / RTS
    int h = r[FV_ANIM_QUEUE_HEAD];                                     // CAA2 LDA $76
    if (h & 0x80) return visits;                           // CAA4 BMI -> CAD5 RTS: queue empty
    r[FR_CURRENT_OBJECT] = (uint8_t)h;                                // CAA6 STA $6D
    int last = (h == r[FV_ANIM_QUEUE_TAIL]);                           // CAA8-CAAC: head == tail = last element
    int c = CtAnimDrainVisit(r, rom, romLen, h);
    visits++;
    if (c < 0) return -1;                                  // an unported class: refuse, do not guess
    // Note: this SEC branch is derived, not checked: --sweepdrain cannot queue a class-1 object (on a fresh-boot
    // state C0/E687 falls through to the C0/E6B6 copier and writes bank 0), so only --sweepcad9 checks the SEC
    // return itself.
    if (c) {                                               // CAB1 / CAC5 BCS -> CA85: SEC, do not pop
      if (visits > 64) return -2;                          // port-side guard: C0/D50D-D514 returns SEC
      continue;                                            //   doing nothing for a class-2 object in
    }                                                      //   anim mode 3, so only the raster
                                                           //   deadline ends the ROM's spin
    if (last) {                                            // CAC7-CAD3: empty the list
      r[FV_OBJ_ANIM_QUEUE_NEXT + h] = 0x80; r[FV_ANIM_QUEUE_HEAD] = 0x80; r[FV_ANIM_QUEUE_TAIL] = 0x80;
    } else {                                               // CAB3-CAC0: pop the head
      r[FV_ANIM_QUEUE_HEAD] = r[FV_OBJ_ANIM_QUEUE_NEXT + h];
      r[FV_OBJ_ANIM_QUEUE_NEXT + h] = 0x80;
    }
    if (visits > 64) return -2;                            // same guard on the pop path
  }
}
