// battle_ai.c - the enemy AI interpreter.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include "romview.h"
#include "battle.h"
#include "rom_verify.h"
#include "rom_census.h"
#include "battle_internal.h"
#include "battle_ai.h"

void battleAiTraceUnknown(CtBattleHost* h, const char* what, uint8_t op) {
  static int on = -1; if (on < 0) { const char* t = getenv("CT_BATTLE_TRACE"); on = (t && *t) ? 1 : 0; }
  if (!on) return;
  fprintf(stderr, "battletrace f%d ai-unknown-%s op=%02X (unpinned for the four decoded scripts -- "
                  "safe skip, T1.A/mandate)\n", h->frames, what, op);
}
// =================================================================================================
// C1/B8BB's resolver family, the list form (battle_enemy_move_target.md sec. G). These fill `$AECC[0..]` and
// put the count in `$AECB` rather than return one target: value 01 is all living PCs, value 02 all living
// combatants.
// Note: X is 16 bits in this block (`CPY #0003`, `LDX #0002`), DB = $7E and DP = 0; disassemble it with
// 16-bit X (`tools/romdis.py <addr> <len> 1 0`), or it decodes as garbage.
//
// C1/AE70 -- the candidate filter that values 0A..10 are built from. `x` is the seat*2 the callers pass in X;
// the seat number is in $AF1E, and the two selectors are $0A (a block offset) and $AF1F (a bit mask).
// Returns the accumulator's low byte at the RTS, which resolver 1F's `STA $0E` (C1/A8E9) stores (see
// battleAiScanEnemies). `LDA $001D,X` / `LDA $0020,X` are DB = $7E reads that carry into $7F past $FFFF (a
// block base only gets there through 1F's X).
static int battleAiCandidate(uint8_t* s, const uint8_t* rom, int x) {
  s[0x0B] = 0;                                                    // AE71 STZ $0B (the offset's high byte)
  int y = s[0xAF1E];                                              // AE73 LDA $AF1E / TAY
  if (s[0xAEFF + y] == 0xFF) { s[0x0D] = 0; return 0xFF; }        // AE77-AE7C -> AED0: absent/dead seat (A = FF)
  int base = CtRomByte(rom, 0x400000L, (long)(ROM_CMB_BLOCK_TBL + x)) | (CtRomByte(rom, 0x400000L, (long)(ROM_CMB_BLOCK_TBL + x + 1)) << 8);   // AE80, long,X
  s[0x0C] = (uint8_t)base; s[0x0D] = (uint8_t)(base >> 8);        // AE84 STA $0C -- 16-bit
  int off = (base + s[0x0A]) & 0xFFFF;                            // AE86 CLC / ADC $0A -- 16-bit
  if (!(s[off] & s[0xAF1F])) { s[0x0D] = 0; return s[off]; }      // AE8D LDA $0000,X / AE90 BIT $AF1F
  if (s[base + 0x1D] & 0x80) { s[0x0D] = 0; return s[base + 0x1D]; }   // AE97 LDA $001D,X / AE9A BMI -- dead
  int n = s[0xAECB];                                              // AE9D LDA $AECB / TAY
  s[0xAECC + n] = s[0xAF1E];                                      // AEA4 STA $AECC,Y -- append the seat
  s[0xAECB] = (uint8_t)(n + 1);                                   // AEA7 INC $AECB -- 8-bit
  // Two flag bits off the seat's block +$20, each with its own counter; C1/ADA1 reduces on them.
  if (s[base + 0x20] & 0x20) {                                    // AEAC LDA $0020,X / AEAF BIT #20
    s[0xAECC + n] = (uint8_t)(s[0xAECC + n] | 0x40); s[0xAF20]++; // AEB3-AEBB
  }
  int a = s[base + 0x20];                                         // AEBE LDA $0020,X
  if (a & 0x10) {                                                 // AEC1 BIT #10
    s[0xAECC + n] = (uint8_t)(s[0xAECC + n] | 0x80); s[0xAF21]++; // AEC5-AECD
    a = s[0xAECC + n];                                            //   (A = the entry ORA #80)
  }
  s[0x0D] = 0;                                                    // AED0 STZ $0D -- on every exit
  return a;
}
// Counts the seeds on which the ROM itself does not return (the guard below); --sweepaitarget reports it.
int gBtAiReduceNonTerm;
// C1/ADA1 -- the reduction. With two or more candidates it looks for one whose low nibble matches the
// last-target ring $B23A[0..7], scanning the list inside the ring (`Y` the list, `X` the ring), and narrows
// to that one. Returns 0 normally, -1 when the ROM tail-calls C1/A4E0 (not ported), -2 when the ROM does not
// terminate.
static int battleAiReduce(uint8_t* s) {
  int n = s[0xAECB];
  if (n == 0) return 0;                                           // ADA5 BEQ -> AE20 RTS: nothing at all
  if (n >= 2) {
    // ADAB: $AF21 (the bit7-flagged count) picks which of two otherwise identical scans runs; the only
    // difference is ADCE's extra `LDA $AECC,Y / BPL ->ADB3`.
    int variantA = (s[0xAF21] != 0);
    int x = 0, y = 0, matched = 0;
    // Note: the ROM can loop forever here. Variant A's `BPL ->ADB3` (ADD1, `B9 CC AE 10 E0`) jumps back to
    // the compare with X and Y unchanged, so a ring match on an entry whose bit 7 is clear re-tests the same
    // entry for ever. The guard is the port's; the sweep counts the seeds that reach it.
    for (int guard = 0; guard < 4096; guard++) {
      if ((s[0xAECC + y] & 0x0F) == s[0xB23A + x]) {              // ADB3-ADBB / ADDB-ADE3
        if (!variantA || (s[0xAECC + y] & 0x80)) {                // ADCE-ADD1: variant A wants bit 7
          s[0xAECC] = s[0xAECC + y];                              // ADD3 / ADF6-ADF9
          matched = 1; break;
        }
        continue;                                                 // ADD1 BPL ->ADB3: same X, same Y
      }
      y++;                                                        // ADBD INY / ADBE TYA
      if (y < n) continue;                                        // ADBF CMP $AECB / ADC2 BCC
      y = 0; x++;                                                 // ADC4 TDC/TAY / ADC6 INX
      if (x >= 8) break;                                          // ADC8 CMP #08 / ADCA BCC, else ->AE13
    }
    if (matched) {                                                // ADFC, the shared tail
      if (s[0xAF20] != 0 && (s[0xAECC] & 0x40)) return -1;        // AE08 JSR C1/A4E0 -- not ported
    } else if (x < 8) { gBtAiReduceNonTerm++; return -2; }        // the guard tripped, not the ring's end
  }
  s[0xAECB] = 1;                                                  // AE13 LDA #01 / STA $AECB
  s[0xAECC] = (uint8_t)(s[0xAECC] & 0x0F);                        // AE18 LDA $AECC / AND #0F / STA
  return 0;                                                       // AE20 RTS
}
// C1/AD68 -- the three-seat sweep with the mask wide open, which is why values 0A..0D are four
// one-liners that differ only in the block offset they put in $0A.
static int battleAiScanSeats(uint8_t* s, const uint8_t* rom, int mask, int alsoAec9) {
  s[0xAECB] = 0; s[0xAF20] = 0; s[0xAF21] = 0;                    // AD69-AD71 / A573-A57B
  if (alsoAec9) { s[0xAEC9] = 0; s[0xAECA] = 0; }                 // AD74 STY $AEC9 -- 16-bit, AD68 only
  s[0xAF1F] = (uint8_t)mask;                                      // AD77 LDA #FF / A582 LDA #mask
  s[0xAF1E] = 0;                                                  // AD7D / A587 STZ $AF1E
  battleAiCandidate(s, rom, 0);                                   // X = 0
  s[0xAF1E] = 1; battleAiCandidate(s, rom, 2);                    // LDX #0002 / INC $AF1E
  s[0xAF1E] = 2; battleAiCandidate(s, rom, 4);                    // LDX #0004 / INC $AF1E
  return battleAiReduce(s);                                       // AD9D / A59F JSR C1/ADA1
}
// C1/A7A9 .. C1/AA25 -- resolvers 1A-25, the same sweep over the eight enemy seats 3..10, inlined twelve times:
//   STZ $AECB / STZ $AF20 / STZ $AF21
//   TDC / LDA #06 / TAX / STX $0E          X = 6 = seat 3 * 2, and $0E/$0F = 0006 (16-bit)
//   LDA #off / STA $0A                     8-bit: $0B is C1/AE70's (STZ on entry)
//   LDA #mask / STA $AF1F / LDA #03 / STA $AF1E
//   loop: [LDA $AF1E / CMP $B18B / BEQ skip]   the actor left out (`excl`) -- $B18B, not $B252 + 3
//         JSR C1/AE70                      with X as it stands: 6 on the first pass, `$0E` after
//   skip: LDX $0E / INX / INX / STX $0E / INC $AF1E / LDA $AF1E / CMP #0B / BCC loop
//   JSR C1/ADA1
// Note: resolver 1F (C1/A8C5) stores `STA $0E` where the others `STX $0E` (C1/A8E9, bytes `85 0E`): $0E takes
// C1/AE70's accumulator, so from the third seat on the X it hands C1/AE70 is that byte + 2 and the block base
// comes from wherever FD/A80B + X lands. `stxBug` keeps the ROM's behaviour. No script in bank $CC uses 1F
// (battle_ai_interp.md sec. 23).
static int battleAiScanEnemies(uint8_t* s, const uint8_t* rom, int off, int mask, int excl, int stxBug) {
  s[0xAECB] = 0; s[0xAF20] = 0; s[0xAF21] = 0;
  int x = 6;                                                      // TDC / LDA #06 / TAX
  s[0x0E] = 6; s[0x0F] = 0;                                       // STX $0E (16-bit)
  s[0x0A] = (uint8_t)off;                                         // STA $0A (8-bit)
  s[0xAF1F] = (uint8_t)mask;
  s[0xAF1E] = 3;
  do {
    int a = -1;
    if (!excl || s[0xAF1E] != s[0xB18B]) a = battleAiCandidate(s, rom, x);   // CMP $B18B / BEQ / JSR C1/AE70
    x = ((s[0x0E] | (s[0x0F] << 8)) + 2) & 0xFFFF;                 // LDX $0E / INX / INX
    if (stxBug) { if (a >= 0) s[0x0E] = (uint8_t)a; }             // 1F: STA $0E (8-bit; 1F never skips, a >= 0)
    else { s[0x0E] = (uint8_t)x; s[0x0F] = (uint8_t)(x >> 8); }   // STX $0E
    s[0xAF1E]++;                                                  // INC $AF1E
  } while (s[0xAF1E] < 0x0B);                                     // CMP #0B / BCC
  return battleAiReduce(s);                                       // JSR C1/ADA1
}
// C1/A765 (19) / C1/AA61 (26) -- the living enemy with the lowest HP (26: other than the actor $B18B). C1/A508's walk
// over seats 3..10 with every seat in the race (08 leaves seat 0 out):
//   LDY #FFFF / STY $02 / TDC / LDA #03 / STA $0E (8-bit: $0F stands)
//   loop: LDA $0E / TAX / LDA $AEFF,X / CMP #FF / BEQ next
//         [26: TXA / CMP $B18B / BEQ next]
//         LDA $0E / ASL / TAX / REP #20 / LDA $FDA80B,X / TAX / LDY $0003,X / BEQ next / CPY $02 / BCS next
//         STY $02 / SEP #20 / LDA $0E / STA $AECC        a strictly lower living HP takes the seat
//   next: SEP #20 / TDC / INC $0E / LDA $0E / CMP #0B / BCC loop
//   LDA #01 / STA $AECB / STZ $03                        the count is 1 even when no seat qualified ($AECC as found)
static void battleAiLowestHpEnemy(uint8_t* s, const uint8_t* rom, int excl) {
  int best = 0xFFFF;
  s[0x0E] = 3;
  do {
    int seat = s[0x0E];
    if (s[0xAEFF + seat] != 0xFF && !(excl && seat == s[0xB18B])) {
      int b = CtRomByte(rom, 0x400000L, (long)(ROM_CMB_BLOCK_TBL + seat * 2)) | (CtRomByte(rom, 0x400000L, (long)(ROM_CMB_BLOCK_TBL + seat * 2 + 1)) << 8);
      int hp = s[b + 3] | (s[b + 4] << 8);
      if (hp != 0 && hp < best) { best = hp; s[0xAECC] = (uint8_t)seat; }
    }
    s[0x0E]++;
  } while (s[0x0E] < 0x0B);
  s[0x02] = (uint8_t)best; s[0x03] = 0;                           // STY $02 ... STZ $03
  s[0xAECB] = 1;
}
// The dispatch itself, on the raw targeting byte. Returns 0 when the list is valid, -1 when this value's
// handler is not ported (the caller must not read the list), -2 on the ROM's own non-termination.
static int battleAiResolveList(uint8_t* s, const uint8_t* rom, int value) {
  switch (value) {
    case 0x00: return 0;                                          // C1/A3F6: a bare RTS -- sets nothing,
                                                                  //   not even $AECB
    case 0x01: case 0x02: {                                       // C1/A3F7 / C1/A411
      int x = 0;
      for (int y = 0; y < 3; y++) {                               // A3F9-A40A: the three PC seats
        if (s[0xAEFF + y] == 0xFF) continue;                      // A3FA LDA $AEFF,Y / CMP #FF
        s[0xAECC + x] = (uint8_t)y; x++;                          // A401 TYA / STA $AECC,X / INX
      }
      s[0xAECB] = (uint8_t)x;                                     // A40C TXA / STA $AECB
      if (value == 0x02) {                                        // A411 JSR A3F7, then Y = 3..$0A with
        for (int y = 3; y < 0x0B; y++) {                          //   X carried over, not reset
          if (s[0xAEFF + y] == 0xFF) continue;
          s[0xAECC + x] = (uint8_t)y; x++;
        }
        s[0xAECB] = (uint8_t)x;                                   // A429 TXA / STA $AECB
      }
      return 0;
    }
    case 0x03:                                                    // C1/A42E -- self
      s[0xAECC] = (uint8_t)(s[0xB252] + 3);                       // A42E LDA $B252 / CLC / ADC #03 (8-bit)
      s[0xAECB] = 1;                                              // A437 LDA #01 / STA $AECB
      return 0;
    case 0x04: {                                                  // C1/A43D -- a stored target, not a
      int x = (s[0xB252] * 4) & 0xFF;                             //   computed one. ASL/ASL are 8-bit;
      s[0xAECC] = (uint8_t)(s[0xB19E + x] & 0x0F);                //   the TDC is what keeps X's high half 0
      s[0xAECB] = 1;
      return 0;
    }
    case 0x08: {                                                  // C1/A508 -- the living PC with the lowest HP
      // `TDC / LDY $5E30 / CMP #00 / BNE`: A is the TDC's 0, so the BNE never branches and `LDY #7FFF` always runs --
      // seat 0's HP never enters the race; it is only the default (A515 STZ $AECC). Seats 1 and 2: `LDY $5EB0 / BEQ /
      // CPY $02 / BCS` -- a living HP below the best so far takes the seat (a tie keeps the earlier). 16-bit Y.
      int best = 0x7FFF;                                          // A510-A513
      s[0xAECC] = 0;                                              // A515
      for (int y = 1; y < 3; y++) {                               // A518-A537
        int hp = s[0x5E30 + y * 0x80] | (s[0x5E31 + y * 0x80] << 8);
        if (hp == 0 || hp >= best) continue;
        best = hp; s[0xAECC] = (uint8_t)y;
      }
      s[0x02] = (uint8_t)best; s[0x03] = 0;                       // STY $02 (16-bit) ... A53E STZ $03
      s[0xAECB] = 1;                                              // A538-A53B
      return 0;
    }
    case 0x09:                                                    // C1/A541 -- the 0A-0D family one byte down:
    case 0x0A: case 0x0B: case 0x0C: case 0x0D:                   // C1/A54B/A555/A55F/A569
      s[0x0A] = (uint8_t)(0x1D + (value - 0x09));                 // `LDA #1D..21 / TAX / STX $0A` -- a
      s[0x0B] = 0;                                                //   16-bit STX, so $0B is zeroed too
      return battleAiScanSeats(s, rom, 0xFF, 1);                  // JSR C1/AD68
    case 0x0E: case 0x0F: case 0x10: {                            // C1/A573 / A5A3 / A5D3
      static const int MASK[3] = { 0x02, 0x80, 0x04 };            //   the sweep inlined, $0A fixed at $1E
      s[0x0A] = 0x1E;                                             // `85 0A` -- 8-bit, $0B untouched here
      return battleAiScanSeats(s, rom, MASK[value - 0x0E], 0);    //   (C1/AE70 zeroes it on entry)
    }
    case 0x11: case 0x12: case 0x13: case 0x14: {                 // C1/A603 / A633 / A663 / A693: 0E-10's code with
      static const int A0A[4] = { 0x21, 0x21, 0x20, 0x01 };       //   its own `LDA #nn / STA $0A` (8-bit) and mask
      static const int MSK[4] = { 0x04, 0x40, 0x10, 0x08 };       //   `LDA #nn / STA $AF1F`
      s[0x0A] = (uint8_t)A0A[value - 0x11];
      return battleAiScanSeats(s, rom, MSK[value - 0x11], 0);
    }
    case 0x15: case 0x16: {                                       // C1/A6C3 / A6ED -- every living enemy seat 3..10,
      int x = 0, self = -1;                                       //   15 without the actor ($B252 + 3)
      if (value == 0x15) {                                        // A6C3 TDC / STZ $0B / TAX / LDA $B252 / ADC #03
        self = (s[0xB252] + 3) & 0xFF;                            //   / STA $0A
        s[0x0B] = 0; s[0x0A] = (uint8_t)self;
      }
      for (int y = 3; y < 0x0B; y++) {                            // A6CF / A6EF LDY #0003 .. CPY #000B
        if (y == self) continue;                                  // A6D2 CPY $0A / BEQ (16-bit: $0B is 0)
        if (s[0xAEFF + y] == 0xFF) continue;                      // LDA $AEFF,Y / CMP #FF / BEQ
        s[0xAECC + x] = (uint8_t)y; x++;                          // TYA / STA $AECC,X / INX
      }
      s[0xAECB] = (uint8_t)x;                                     // TXA / STA $AECB
      return 0;
    }
    // ---- 19-38 (battle_ai_interp.md sec. 23). 18 is C1/2986's (the wrapper below). ----
    case 0x19: battleAiLowestHpEnemy(s, rom, 0); return 0;        // C1/A765
    case 0x26: battleAiLowestHpEnemy(s, rom, 1); return 0;        // C1/AA61: the actor ($B18B) left out
    case 0x1A: case 0x1B: case 0x1C: case 0x1D: case 0x1E: case 0x1F:   // C1/A7A9 A7E5 A819 A855 A889 A8C5:
    case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x25: {   // C1/A8F9 A935 A971 A9AD A9E9 AA25
      static const uint8_t OFF[12]  = { 0x1D, 0x1D, 0x1E, 0x1E, 0x1F, 0x1F, 0x1E, 0x1E, 0x1E, 0x21, 0x1D, 0x19 };
      static const uint8_t MASK[12] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x02, 0x80, 0x04, 0x40, 0x02, 0x01 };
      static const uint8_t EXCL[12] = { 1, 0, 1, 0, 1, 0, 1, 1, 1, 1, 1, 1 };   // 1B/1D/1F take the actor too
      int i = value - 0x1A;
      return battleAiScanEnemies(s, rom, OFF[i], MASK[i], EXCL[i], value == 0x1F);
    }
    case 0x27: case 0x28: case 0x29: case 0x2A:                   // C1/AAAB .. AAF8: a fixed enemy seat 3..0A --
    case 0x2B: case 0x2C: case 0x2D: case 0x2E:                   //   `LDA #nn / STA $AECC / LDA #01 / STA $AECB`,
      s[0xAECC] = (uint8_t)(value - 0x24);                        //   no presence test
      s[0xAECB] = 1;
      return 0;
    case 0x30: case 0x31: case 0x32: case 0x33:                   // C1/AB4E .. AB90: a fixed seat 00..06, the same
    case 0x34: case 0x35: case 0x36:                              //   two stores
      s[0xAECC] = (uint8_t)(value - 0x30);
      s[0xAECB] = 1;
      return 0;
    case 0x2F: {                                                  // C1/AB03 -- every enemy slot (0..7, not a seat)
      int y = 0;                                                  //   whose $AF15 has bit 7
      for (int x = 0; x < 8; x++)                                 // TDC / TAX / TAY ; LDA $AF15,X / BIT #80 / BEQ
        if (s[0xAF15 + x] & 0x80) { s[0xAECC + y] = (uint8_t)x; y++; }   //   TXA / STA $AECC,Y / INY ; CPX #0008
      s[0xAECB] = (uint8_t)y;                                     // CPY #0000 / BNE ; TDC / STA $AECB (0) -- or TYA
      if (y >= 2) {                                               // CMP #02 / BCC -> RTS
        int r = battleRngBase(s, rom, y - 1, 0);                  // TDC / TAX / LDA $AECB / JSR C1/AF22: rand(0..n-1)
        s[0xAECC] = s[0xAECC + r];                                // TAX / LDA $AECC,X / STA $AECC
        for (int x = 1; x < 0x0B; x++) s[0xAECC + x] = 0xFF;      // LDX #0001 / LDA #FF / STA $AECC,X .. CPX #000B
        s[0xAECB] = 1;
      }
      return 0;
    }
    case 0x37: {                                                  // C1/AB9B -- the PC with the highest HP: no presence
      int best = s[0x5E30] | (s[0x5E31] << 8);                    //   or life test at all; seat 0 is the default and a
      s[0xAECC] = 0;                                              //   tie goes to the later seat (`CPY $02 / BCC skip`)
      for (int y = 1; y < 3; y++) {                               //   TDC / LDY $5E30 / STY $02 / STZ $AECC
        int hp = s[0x5E30 + y * 0x80] | (s[0x5E31 + y * 0x80] << 8);   // LDY $5EB0 / LDY $5F30
        if (hp < best) continue;
        best = hp; s[0xAECC] = (uint8_t)y;                        //   STY $02 / LDA #01|#02 / STA $AECC
      }
      s[0x02] = (uint8_t)best; s[0x03] = 0;                       // (STY $02 16-bit) ... STZ $03
      s[0xAECB] = 1;                                              // TDC / LDA #01 / STA $AECB
      return 0;
    }
    case 0x38: {                                                  // C1/ABC9 -- a random other living enemy:
      s[0x0B] = 0;                                                //   TDC / STZ $0B / TAX
      s[0x0A] = (uint8_t)(s[0xB252] + 3);                         //   LDA $B252 / CLC / ADC #03 / STA $0A
      int x = 0;
      for (int y = 3; y < 0x0B; y++) {                            //   LDY #0003 .. CPY #000B / BNE
        if (y == s[0x0A]) continue;                               //   CPY $0A (16-bit: $0B = 0) / BEQ
        if (s[0xAEFF + y] == 0xFF) continue;                      //   LDA $AEFF,Y / CMP #FF / BEQ
        s[0xAECC + x] = (uint8_t)y; x++;                          //   TYA / STA $AECC,X / INX
      }
      if (x >= 2) {                                               //   TXA / CMP #02 / BCC -> STA $AECB (the count)
        int r = battleRngBase(s, rom, x - 1, 0);                  //   LDX #0000 / JSR C1/AF22: rand(0..n-1)
        s[0xAECC] = s[0xAECC + r];                                //   TAX / LDA $AECC,X / STA $AECC
        s[0xAECD] = 0xFF;                                         //   LDA #FF / LDX #0001 / STA $AECC,X / INX / CPX #0000
        x = 1;                                                    //   / BCC -- the compare is with zero: carry always set,
      }                                                           //   one store. LDA #01
      s[0xAECB] = (uint8_t)x;                                     //   STA $AECB
      return 0;
    }
    default: return -1;                                           // 05/06/07/17/18 have their own wrapper below
                                                                  // (C1/2986's positions); 39+ run off the table
  }
}
int CtBattleAiResolveList(uint8_t* mem, const uint8_t* rom, int value) {
  return battleAiResolveList(mem, rom, value);                    // the sweep's entry point
}
// =================================================================================================
// C1/AC14 -- the targeting request: turns a resolver's list into what callers use.
//
//   AC14  20 46 AC               JSR C1/AC46      clear both lists to $FF (battleAiTargetClear)
//   AC17  AE D2 B1 / E8          LDX $B1D2 / INX  the bank-CC script cursor, X 16 bits
//   AC1B  8E D2 B1               STX $B1D2        consumed before the value is read
//   AC1E  BF 00 00 CC            LDA $CC0000,X    the targeting value, from the script
//   AC22  10 08                  BPL ->AC2C       bit 7 clear -> a resolver index
//   AC24  AD D8 AE / 8D CC AE    LDA $AED8 / STA $AECC     bit 7 set -> a literal target...
//   AC2A  80 13                  BRA ->AC3F                ...and the $AD8E copy is skipped
//   AC2C  0A / AA                ASL A / TAX      value*2
//   AC2D  FC BB B8               JSR ($B8BB,X)    the resolver -- table in the program bank
//   AC31  7B AA                  TDC / TAX
//   AC33  BD CC AE / 9D 8E AD / E8 / E0 0B 00 / 90 F4   copy $AECC[0..$0A] -> $AD8E[0..$0A]
//   AC3F  AD CC AE / 8D AE B2    LDA $AECC / STA $B2AE
//
// The single target $B2AE is the list's first entry; the whole list is mirrored into $AD8E, which bank $C1
// reads from 42 sites. "No target" is $FF: the clear leaves $AECC[0] = $B2AE = $FF when a resolver appends
// nothing. On the literal path $AD8E stays all $FF; $AED8's one writer is C1/AF0E (`LDA $AECC / AND #0F /
// STA $AED8`), so it replays the low nibble of a previous resolution.
// Note: the `TDC` inside C1/AC46 zeroes the accumulator's high byte, which AC2D's `ASL A / TAX` (16-bit X)
// relies on to index the handler table.
#define ROM_AI_SCRIPT_BANK 0x0C0000u                              /* bank $CC, the AI script */
// C1/AC46 -- the clear: eleven entries of each list (`CPX #000B / BCC`), filled with $FF.
void battleAiTargetClear(uint8_t* s) {
  for (int x = 0; x < 0x0B; x++) { s[0xAECC + x] = 0xFF; s[0xAD8E + x] = 0xFF; }   // AC48-AC54
}
// Returns what the resolver returned: 0 = the lists are valid, -1 = this value's handler is not ported
// (the caller must not read them), -2 = the ROM's own non-termination. The literal path is always 0.
static int battleAiTargetRequest(uint8_t* s, const uint8_t* rom) {
  battleAiTargetClear(s);                                         // AC14 JSR C1/AC46
  int x = (s[0xB1D2] | (s[0xB1D3] << 8));                         // AC17 LDX $B1D2 -- 16-bit
  x = (x + 1) & 0xFFFF;                                           // AC1A INX
  s[0xB1D2] = (uint8_t)x; s[0xB1D3] = (uint8_t)(x >> 8);          // AC1B STX $B1D2
  int value = CtRomByte(rom, 0x400000L, (long)(ROM_AI_SCRIPT_BANK + x));                        // AC1E LDA $CC0000,X
  int rc = 0;
  if (value & 0x80) {                                             // AC22 BPL -> the resolver path
    s[0xAECC] = s[0xAED8];                                        // AC24/AC27 -- and no $AD8E copy
  } else {
    rc = battleAiResolveList(s, rom, value);                      // AC2C ASL A / TAX / JSR ($B8BB,X)
    for (int k = 0; k < 0x0B; k++) s[0xAD8E + k] = s[0xAECC + k]; // AC33-AC3D, unconditional
  }
  s[0xB2AE] = s[0xAECC];                                          // AC3F -- on both paths
  return rc;
}
int CtBattleAiTargetRequest(uint8_t* mem, const uint8_t* rom) {
  return battleAiTargetRequest(mem, rom);                         // the sweep's entry point
}

// Targeting-table resolver for battleAiTarget (C1/B8BB[value*2], 24 entries; battle_enemy_move_target.md sec. C).
// Used for both an attack (01) and a tech (02); the targeting byte is the entry's byte[2] ($AEE5).
// value 05 (C1/A452) = random living PC: per-seat eligibility (C1/B279: curHP 0 -> $AEFF,Y = FF), then
// rand(0..99) on the main stream split in thirds (< 0x21 seat 0, < 0x42 seat 1, else seat 2, C1/A48D-A49D),
// re-rolled while the chosen seat is dead or absent (C1/A49F BMI), extra $26 draws included. Not ported: the
// cond-2A handler's last-target $B23A scan (C1/984C).
// value 06 (C1/A4AF) = nearest living PC (the C1/2986 walk, below).
// A value it does not resolve falls back to the lead PC. That is a port decision: the ROM leaves $B2AE = $FF
// (see battleAiTargetRequest and sec. I of the dossier).
// C1/2986 (C1/0003 entry 5) with sub-mode $986E = 0 (C1/29B2, the nearest PC -- resolver 06) or 1 (C1/29FB, the
// farthest -- resolver 07, C1/A4E0), self = $986F = $B252 + 3:
//   C1/2986  the mirror $A039/$A050 of $986F and of $9870 (as it stands) := their live feet; STZ $9872
//   loop $84 = 0..2 (the three PC seats): $9870 = $84; skip absent ($96F5,X), hidden ($9FF7,X bit 7), dead ($5E4A[..]
//            bit 7); JSR C1/2B37 = |dx|^2 + |dy|^2 over the MIRROR, summed in 16 bits (the carry is dropped: a far pair
//            wraps), `$9872 = FF` when it exceeds $9893 = 0x0400;
//            sub-mode 0: `LDA $86 / CMP $AF / BCC keep` from $86 = FFFF -- the new one wins on <= ;
//            sub-mode 1: `LDA $AF / CMP $86 / BCC keep` from $86 = 0     -- the new one wins on >= : ties take the later
//            seat both ways; the winner into $9873, which nobody resets (no candidate: its old value stands).
// The presence / hidden gates are battlePresent / battleAlive's stand-ins (see battleAiTarget), the mirror is mvMirX/Y.
// Returns $9873.
// Sub-mode 2 (C1/2A43, resolver 17) is sub-mode 0 over the enemy seats 3..10 without the actor: `LDA $84 / CMP $8A /
// BEQ skip` before `$9870` is written, the rest the same.
// Sub-mode 3 (C1/2A98, resolver 18) is sub-mode 1 over the enemy seats 3..10 -- `TDC / TAX / STX $86`, `LDA $AF / CMP $86
// / BCC keep` -- and it does not skip the actor: its own distance (0) takes the seat while nothing farther has.
// C1/2B37, the metric: $9893/$9894 = 0400; $80/$82 the two mirror X (zero-extended), |dx| into $AD (16-bit) and $AE = its low
// byte; $80/$82 the two mirror Y, |dy| into $80 (16-bit); C1/0089 ($77/$78 the operands, $AF/$B0 the product) squares
// |dx| and, after `LDX $AF / STX $82` and $AD = $AE = |dy|, |dy|; $AF = the sum in sixteen bits, $9872 = FF above $9893.
unsigned battlePosMetric(uint8_t* s, int x, int y, unsigned thr) {
  s[0x9893] = (uint8_t)thr; s[0x9894] = (uint8_t)(thr >> 8);         // 2B37-2B3E (2B1F: 0100, 2B13: 0010, 2B2B: 0900)
  int ax = s[0xA039 + x], bx = s[(0xA039 + y) & 0xFFFF];
  s[0x80] = (uint8_t)ax; s[0x81] = 0; s[0x82] = (uint8_t)bx; s[0x83] = 0;
  int dx = ax - bx; if (dx < 0) dx = -dx;                             // 2B57-2B63
  s[0xAD] = (uint8_t)dx; s[0xAE] = (uint8_t)dx;                       // 2B64 STA $AD (16) / 2B69 STA $AE
  int ay = s[0xA050 + x], by = s[(0xA050 + y) & 0xFFFF];
  s[0x82] = (uint8_t)by; s[0x83] = 0;
  int dy = ay - by; if (dy < 0) dy = -dy;                             // 2B7B-2B87
  s[0x80] = (uint8_t)dy; s[0x81] = 0;                                 // 2B88 STA $80 (16)
  unsigned dx2 = (unsigned)(dx * dx) & 0xFFFF;                        // 2B8D JSR C1/0089
  s[0x77] = (uint8_t)dx; s[0x78] = (uint8_t)dx;
  s[0x82] = (uint8_t)dx2; s[0x83] = (uint8_t)(dx2 >> 8);              // 2B90 LDX $AF / STX $82
  s[0xAD] = (uint8_t)dy; s[0xAE] = (uint8_t)dy;                       // 2B94-2B98
  s[0x77] = (uint8_t)dy; s[0x78] = (uint8_t)dy;                       // 2B9A JSR C1/0089
  unsigned sum = (dx2 + (unsigned)(dy * dy)) & 0xFFFF;                // 2B9D-2BA3
  s[0xAF] = (uint8_t)sum; s[0xB0] = (uint8_t)(sum >> 8);
  s[0x9872] = (sum > thr) ? 0xFF : 0x00;                              // 2BA5-2BB8 CMP $9893
  return sum;
}
static unsigned battlePos2B37(uint8_t* s, int x, int y) { return battlePosMetric(s, x, y, 0x0400); }
int battleAiPosScan(CtBattleHost* h, int self, int mode) {
  uint8_t* s = h->mem;
  int farthest = (mode == 1 || mode == 3);
  int c0 = s[0x9870];
  BT_MIRX(h, self) = BT_LIVEX(h, self); BT_MIRY(h, self) = BT_LIVEY(h, self);            // C1/298E-2997
  s[(0xA039 + c0) & 0xFFFF] = s[(0x1D0C + c0) & 0xFFFF];                              // C1/299A-29A3 ($9870 as it stands)
  s[(0xA050 + c0) & 0xFFFF] = s[(0x1D23 + c0) & 0xFFFF];
  s[0x9872] = 0;                                                                      // C1/29A6
  unsigned best = farthest ? 0u : 0xFFFFu;                                            // $86 (29B7 / 29FF / 2A46 / 2A9A)
  int lo = (mode >= 2) ? 3 : 0, hi = (mode >= 2) ? 11 : 3;
  s[0x86] = (uint8_t)best; s[0x87] = (uint8_t)(best >> 8);
  s[0x85] = 0;                                                                        // STX $84 (16-bit)
  if (mode == 2) s[0x8A] = s[0x986F];                                                 // C1/2A4D-2A50
  for (int seat = lo; seat < hi; seat++) {
    s[0x84] = (uint8_t)seat;
    if (mode == 2 && seat == s[0x8A]) continue;                                       // C1/2A52-2A56
    s[0x9870] = (uint8_t)seat;
    if (!s[0x96F5 + seat] || (s[0x9FF7 + seat] & 0x80)) continue;                     // $96F5,X / $9FF7,X BMI
    { int b = gRom ? (CtRomByte(gRom, 0x400000L, (long)(0x0CF8ED + seat * 2)) | (CtRomByte(gRom, 0x400000L, (long)(0x0CF8EE + seat * 2)) << 8)) : seat * 0x80;
      if (s[(0x5E4A + b) & 0xFFFF] & 0x80) continue; }                                // CC:F8ED -> $5E4A,X BMI
    unsigned d2 = battlePos2B37(s, self, seat);                                       // JSR C1/2B37
    if (farthest ? (d2 >= best) : (d2 <= best)) {
      best = d2; s[0x86] = (uint8_t)d2; s[0x87] = (uint8_t)(d2 >> 8);
      s[0x9873] = (uint8_t)seat; s[0x9874] = 0;                                       // LDA $84 / STA $9873 (16-bit)
    }
  }
  s[0x84] = (uint8_t)hi;                                                              // the INC $84 that ends the loop
  return s[0x9873];
}
static int battleAiTarget(CtBattleHost* h, int value, int atk) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  if (value == 5) {                                           // 05 random living PC (C1/A452): thirds + re-roll
    int anyAlive = 0;
    for (int seat = 0; seat < 3; seat++) if (battleAlive(s, seat)) anyAlive = 1;
    if (!anyAlive) return -1;                                 // C1/A484: none eligible -> no target
    for (int guard = 0; guard < 32; guard++) {                // C1/A49F BMI: re-roll on a dead/absent seat
      int roll = battleRng(s, rom, 98);                       // battle_ai_interp.md sec. 2: `LDA #63/JSR AF22` =
                                                              //   rand(0..98), split in exact thirds
      int seat = (roll < 0x21) ? 0 : (roll < 0x42) ? 1 : 2;   // thirds partition 0x21/0x42 (C1/A48D-A49D)
      if (battleAlive(s, seat)) return seat;                  // chosen seat living -> done
    }
    return battleLeadPc(s);                                   // guard exhausted (unreachable: anyAlive holds)
  }
  // ---- 06 nearest living PC (C1/A4AF -> C1/0003 #5 -> C1/2986 -> C1/29B2; battle_enemy_move_target.md) ----
  // C1/29B2 walks the three PC seats with C1/2B37's squared distance; `LDA $86 / CMP $AF / BCC` keeps the old
  // best only when best < dist, so a tie goes to the later seat. C1/A4C5/A4CC then reject a winner with
  // $9873 or $AEFF[$9873] bit 7 set (unresolved).
  if (h->mvInited && atk >= 3 && atk < 11) {
    // A4B9 / A4EA / A70F / A73D `STA $986F` (the actor) and the sub-mode `STA $986E` -- 0 / 1 / 2 / 3 -- then C1/0003 #5.
    int mode = value == 7 ? 1 : value == 0x17 ? 2 : value == 0x18 ? 3 : 0;
    s[0x986F] = (uint8_t)atk; s[0x986E] = (uint8_t)mode;
    int bestSeat = battleAiPosScan(h, atk, mode);             // C1/2986 sub-mode 0 / 1 / 2 / 3
    if (value == 7) return (bestSeat & 0x80) ? -1 : bestSeat; // C1/A4F7 LDA $9873 / BMI -- and no $AEFF test
    if (value == 0x17 || value == 0x18)                       // C1/A71C / C1/A74A LDA $9873 / CMP $986F / BNE
      return (bestSeat == atk) ? -1 : bestSeat;
    if (!(bestSeat & 0x80) && !(s[0xAEFF + bestSeat] & 0x80)) // C1/A4CC LDA $AEFF,X / BMI -> unresolved
      return bestSeat;
    // ...and unresolved is no target: A4C9 / A4CF `BMI ->A4DF` (RTS) with A4B0's `$AECB` = 0. MEASURED on the rule's
    // cartridge, route leg 124 (the Blackbird's deck, seats 0/1 left out, `$AEFF` = FF): after enemy 1's attack on seat 2,
    // its 06 at f27755 leaves `$AECB` = 00 and the walk home starts on f27763 (C1/374D `$9753` = FF); the port's lead-PC
    // fallback named the absent seat 0 and the enemy stood 64 frames until the player's command.
    if (value == 6) return -1;
  }
  return battleLeadPc(s);                                     // no staged position / any other value -> lead PC
}
// =================================================================================================
// C1/AC14 for the values the live engine uses, 05 and 06, whose tails store the seat battleAiTarget computes:
//   05  C1/A4A5-A4AB   TYA / STA $AECC / LDA #01 / STA $AECB
//   06  C1/A4D1-A4DC   LDA $9873 / STA $AECC / LDA #01 / STA $AECB / STA $AD8D
// Note: the port's callers enter one step in. AC17-AC1E advance the cursor $B1D2 and fetch the targeting
// value; the callers already hold that value, so only the clear, the dispatch, the $AD8E mirror and $B2AE
// run here.
// C1/A452 -- resolver 05, a random living PC, as the ROM runs it:
//   A452  STZ $AECB / LDA $0024 / BNE ->A4AE          the all-PCs-dead latch: no target
//   A45A  JSR C1/B279 x3 (X = 0/80/100, Y = 0/1/2)     each PC's dead flag re-derived, its $AEFF republished
//   A475  $AEFF / $AF00 / $AF01 all bit 7 -> A4AE       nobody to pick
//   A486  TDC / TAX / LDA #63 / JSR C1/AF22             rand(0..98), base 0
//   A48D  < 21 -> seat 0, < 42 -> seat 1, else seat 2
//   A49F  TAY / LDA $AEFF,Y / BMI ->A45A                a dead seat: all of it again, the three B279 included
//   A4A5  TYA / STA $AECC / LDA #01 / STA $AECB
// Returns 0, -1 when a C1/B279 met a fallen PC's lifeline (C1/B30F: the ROM would run the revive's action 7A inside
// this resolver; the port leaves it for the next sweep), -2 on the ROM's own endless retry (in a demo battle AF22
// answers its base, 0, with seat 0 dead).
static int battleAiResolve05(uint8_t* s, const uint8_t* rom) {
  s[0xAECB] = 0;                                                  // A452
  if (s[0x24]) return 0;                                          // A455-A458
  int rc = 0;
  for (int guard = 0; guard < 4096; guard++) {
    for (int y = 0; y < 3; y++) if (battleDeadFlagOne(s, y, 0) == 5) rc = -1;   // A45A-A472
    if ((s[0xAEFF] & 0x80) && (s[0xAF00] & 0x80) && (s[0xAF01] & 0x80)) return rc;   // A475-A484
    int r = battleRng(s, rom, 0x62);                              // A486-A48A: count $63
    int y = (r < 0x21) ? 0 : (r < 0x42) ? 1 : 2;                  // A48D-A49D
    if (!(s[0xAEFF + y] & 0x80)) { s[0xAECC] = (uint8_t)y; s[0xAECB] = 1; return rc; }   // A49F-A4AB
  }
  return -2;
}
// ------------------------------------------------------------------------------------------------
// $AE6D -- the per-seat forwarding table, $AE6D..$AE77: "who took this seat's place", so a target locked onto
// a combatant that leaves mid-battle (a transformation) follows its replacement. FD/B223 seeds the identity;
// the transformation handler C1/9B8D swaps two entries (C1/9C0A-9C17); C1/C8F7 and C1/D63F read it.
// battle_ai_interp.md "The per-seat forwarding table $AE6D"; `ct.exe --sweepredirect` checks the swap arm.
void battleRedirectInit(uint8_t* s) {
  for (int i = 0; i < 0x0B; i++) s[0xAE6D + i] = (uint8_t)i;        // FD/B223: INC A / CMP #0B / BCC
}

// C1/C8F7:
//   C8F7  CMP #FF / BEQ ->C90A      $FF propagates unchanged
//   C8FB  TAX / LDA $AEFF,X         the seat's roster byte
//   C8FF  CMP #FF / BNE ->C909      present -> keep the seat
//   C903  LDA $AE6D,X / TAX         absent -> follow the forwarding table
//   C909  TXA / C90A RTS
int battleTargetRedirect(const uint8_t* s, int seat) {
  if (seat == 0xFF) return 0xFF;                                   // C8F7 CMP #FF / C8F9 BEQ
  if (s[0xAEFF + seat] != 0xFF) return seat;                       // C8FF CMP #FF / C901 BNE
  return s[0xAE6D + seat];                                         // C903 LDA $AE6D,X
}

// C1/AD09 -- the target bitmask: $AE95 is a 16-bit word with bit (15 - seat) set. Its reader is the
// C1/CF18A-CF198 decode in battleActorPublish, which inverts `$8000 >> seat`.
//
//   AD09  TDC / TAX / STX $AE95      the word cleared (STX is 16-bit: $AE95 and $AE96)
//   AD0E  LDA $AECB / BEQ ->AD34     an empty list leaves the mask at zero
//   AD13  LDA $AECC / CMP #FF / BEQ  and so does "no target"
//   AD1A  TAX / STX $00              the seat, into the direct-page scratch (16-bit: $00 and $01)
//   AD1D  REP #20 / LDA #8000
//   AD22  LDX $00 / BEQ ->AD2B / LSR A / DEC $00 / BRA   shift right `seat` times, counting down in $00
//   AD2B  ORA $AE95 / STA $AE95
// The $00/$01 scratch writes are kept: the sweep compares the whole image.
void battleTargetMask(uint8_t* s) {
  s[0xAE95] = 0; s[0xAE96] = 0;                                    // AD0B STX $AE95, 16-bit
  if (s[0xAECB] == 0) return;                                      // AD0E / AD11
  int seat = s[0xAECC];
  if (seat == 0xFF) return;                                        // AD16 / AD18
  s[0x00] = (uint8_t)seat; s[0x01] = 0x00;                         // AD1B STX $00, 16-bit
  int w = 0x8000;                                                  // AD1F LDA #8000
  while (s[0x00] | (s[0x01] << 8)) {                               // AD22 LDX $00 / AD24 BEQ
    w >>= 1;                                                       // AD26 LSR A
    int d = ((s[0x00] | (s[0x01] << 8)) - 1) & 0xFFFF;             // AD27 DEC $00 -- 16-bit, M is wide here
    s[0x00] = (uint8_t)d; s[0x01] = (uint8_t)(d >> 8);
  }
  w |= s[0xAE95] | (s[0xAE96] << 8);                               // AD2B ORA $AE95 (zero on this path)
  s[0xAE95] = (uint8_t)w; s[0xAE96] = (uint8_t)(w >> 8);           // AD2E STA $AE95
}

// C1/D63F-D68E -- the target re-validation, the second reader of the $AE6D forwarding table: where C1/C8F7
// hops once, this one checks the landing and rerolls.
//
//   D63F  LDA $AE92 / CMP #02 / BEQ ->D691    mode 2 skips the whole thing
//   D646  LDX #0003
//   D649  LDA $AEFF,X / CMP #FF / BNE ->D65C  is any seat in 3..$0A alive?
//   D650  INX / CPX #000B / BCC ->D649
//   D656  INC $AF23 / JMP C1/D742             none -> bump the counter and bail out of the routine
//   D65C  TXY                                 (the first living seat, parked in Y)
//   D65D  LDA $AECC / CMP #FF / BEQ ->D677    no target at all -> roll one
//   D664  TAX / LDA $AEFF,X / CMP #FF / BNE ->D687      present -> keep it
//   D66C  LDA $AE6D,X / TAX                   absent -> follow the forwarding table
//   D670  LDA $AEFF,X / CMP #FF / BNE ->D687  replacement present -> keep that
//   D677  LDX #0003 / LDA #0B / JSR C1/AF22   still nothing -> a random seat in [3, $0B)
//   D67F  TAX / LDA $AEFF,X / CMP #FF / BEQ ->D677      rerolled until it lands on a living one
//   D687  TXA / STA $AECC / STA $AD8E / JSR C1/AD09
// The pre-loop at D646 guarantees a living seat in 3..$0A, the span the draw covers, so the unbounded retry
// at D685 always ends. `LDX #0003 / LDA #0B` is base 3 over a span of 8: the enemy seats.
// Returns 1 when it published a target, 0 on the mode-2 skip, -1 on the D656 bail.
int battleTargetRevalidate(uint8_t* s, const uint8_t* rom) {
  if (s[0xAE92] == 0x02) return 0;                                 // D63F / D642 / D644
  int live = -1;
  for (int x = 3; x < 0x0B; x++)                                   // D646-D654
    if (s[0xAEFF + x] != 0xFF) { live = x; break; }
  if (live < 0) { s[0xAF23] = (uint8_t)(s[0xAF23] + 1); return -1; }   // D656 INC $AF23 / D659 JMP D742
  int seat = -1;
  int t = s[0xAECC];                                               // D65D
  if (t != 0xFF) {                                                 // D660 / D662
    seat = t;                                                      // D664 TAX
    if (s[0xAEFF + seat] == 0xFF) {                                // D665-D66A
      seat = s[0xAE6D + seat];                                     // D66C LDA $AE6D,X / D66F TAX
      if (s[0xAEFF + seat] == 0xFF) seat = -1;                     // D670-D675
    }
  }
  if (seat < 0) {
    int guard = 0;
    do {
      seat = battleRngBase(s, rom, 0x0A, 3);                       // D677/D67A: A = $0B (count), X = 3
      // The ROM has no bound here and needs none (the pre-loop above); this guard is the port's, and
      // --sweeprevalidate checks against the oracle that it never fires.
      if (++guard > 4096) break;
    } while (s[0xAEFF + seat] == 0xFF);                            // D67F-D685
  }
  s[0xAECC] = (uint8_t)seat;                                       // D687 TXA / D688 STA $AECC
  s[0xAD8E] = (uint8_t)seat;                                       // D68B STA $AD8E
  battleTargetMask(s);                                             // D68E JSR C1/AD09
  return 1;
}
// battleStageAtkHeader runs battleTargetRevalidate for the PC's command at D63F's place, between D629 and D691, with
// the committed seat in $AECC (C1/BFDF); battleComputeDamage strikes the seat it leaves.

// The per-enemy action pointer -- one per enemy, not one per section (C1/8C3E, C1/8CF9, C1/8E4A;
// battle_ai_interp.md sec. 17):
//   $B1D4,Y (u16, bank $CC)  the entry this enemy's next turn executes            Y = slot * 2
//   $B1E4,Y (u16)            the entry the last eval committed (C1/8C9D, C1/8CC3)
//   $B26B,X                  the section the last eval chose (FF from the boot, FD:B7DB)
//   $B2B6,X                  1 = evaluated since this enemy's last turn (C1/8CF3); the turn clears it (C1/8E7D)
// The eval never moves $B1D4 forward (C1/9810 and C1/983A step only the scratch pointer $B1D2). The turn does,
// once, by the entry's FD/BA4A length (C1/8E5D-8E72), so every entry costs one turn and an op 00 (a move) is
// a turn with no action.
static int aiPtr(const uint8_t* s, int base, int slot) { return s[base + 2 * slot] | (s[base + 2 * slot + 1] << 8); }
static void aiPtrSet(uint8_t* s, int base, int slot, int v) {
  s[base + 2 * slot] = (uint8_t)v; s[base + 2 * slot + 1] = (uint8_t)(v >> 8);
}
// C1/8E57-8E72: `LDX $B1D4,Y / STX $B273 / LDA $CC0000,X / TAX / LDA $FDBA4A,X / ADC $B273 / STA $B1D4,Y` --
// the pointer steps over the entry it stands on, by the ROM's own length table (read raw, as the ROM reads it).
void battleAiAdvance(CtBattleHost* h, int slot) {
  uint8_t* s = h->mem; long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  if (!rom || slot < 0 || slot >= 8) return;
  int p = aiPtr(s, 0xB1D4, slot);
  long q = aiFlat(p);
  if (q >= romLen) return;
  aiPtrSet(s, 0xB1D4, slot, p + CtRomByte(rom, 0x400000L, (long)(ROM_AI_ACTION_LEN + CtRomByte(rom, 0x400000L, (long)(q)))));
}


static int aiW(const uint8_t* s, int a) { return s[a] | (s[a + 1] << 8); }
static void aiWs(uint8_t* s, int a, int v) { s[a] = (uint8_t)v; s[a + 1] = (uint8_t)(v >> 8); }
static uint8_t aiCC(const BtAi* c, int x) { return CtRomByte(c->rom, 0x400000L, (long)(ROM_AI_SCRIPT_BANK + (x & 0xFFFF))); }   // LDA $CC0000,X
static int aiBase(const BtAi* c, int x) {                        // LDA $FDA80B,X -- X = the seat*2 the caller made
  const uint8_t* t = CtRomPtr(c->rom, 0x400000L, ROM_CMB_BLOCK_TBL + (x & 0xFFFF), 2);
  return t[0] | (t[1] << 8);
}
static uint8_t aiInd(const uint8_t* s, int dp, int y) {          // LDA ($dp),Y, DB = $7E: the sum can carry into $7F
  return s[(aiW(s, dp) + y) & 0x1FFFF];
}
static void aiAdd(uint8_t* s, int a, int n) { aiWs(s, a, (aiW(s, a) + n) & 0xFFFF); }
// C1/AC2C's JSR ($B8BB,X) -- the resolver.
static void aiResolve(BtAi* c, int v) {
  uint8_t* s = c->s;
  if (v == 0x05) {                                                // C1/A452
    int rc = battleAiResolve05(s, c->rom);
    if (rc < 0) c->unported |= 1;                                 // a revive inside the resolver / the endless retry
    if (rc == -2) s[0xAECB] = 0;
    return;
  }
  if (v == 0x06 || v == 0x07) {
    if (!c->h) { c->unported |= 1; return; }
    int seat = battleAiTarget(c->h, v, s[0xB252] + 3);
    s[0xAECB] = 0;                                                // A4AF / A4E0 STZ $AECB
    if (seat < 0) return;                                         // A4FA BMI: no target
    s[0xAECC] = (uint8_t)seat; s[0xAECB] = 1; s[0xAD8D] = 1;      // A4D1-A4DC / A4FC-A504
    return;
  }
  if (v == 0x17 || v == 0x18) {                                   // C1/A709: the nearest other enemy; C1/A737: the
    if (!c->h) { c->unported |= 1; return; }                      //   farthest (the actor in the race: then none)
    int seat = battleAiTarget(c->h, v, s[0xB252] + 3);
    if (seat < 0) { s[0xAECC] = 0xFF; s[0xAECB] = 0; }            // A724-A729 / A752-A757
    else { s[0xAECC] = (uint8_t)seat; s[0xAECB] = 1; }            // A72E-A733 / A75C-A761
    return;
  }
  if (battleAiResolveList(s, c->rom, v) < 0) {                    // beyond the table / ADA1's hang
    c->unported |= 1;
    if (c->h) { battleAiTraceUnknown(c->h, "resolver", (uint8_t)v); s[0xAECB] = 0; }   // the port's: no list
  }
}
static void aiAC2C(BtAi* c, int v) {                              // C1/AC2C (condition 02 enters it directly)
  uint8_t* s = c->s;
  aiResolve(c, v);
  for (int k = 0; k < 0x0B; k++) s[0xAD8E + k] = s[0xAECC + k];   // AC31-AC3D
  s[0xB2AE] = s[0xAECC];                                          // AC3F
}
static void aiAC14(BtAi* c) {                                     // C1/AC14: the value is the script's next byte
  uint8_t* s = c->s;
  battleAiTargetClear(s);                                         // AC14 JSR C1/AC46
  aiAdd(s, 0xB1D2, 1);                                            // AC17-AC1B
  int v = aiCC(c, aiW(s, 0xB1D2));
  if (v & 0x80) { s[0xAECC] = s[0xAED8]; s[0xB2AE] = s[0xAECC]; } // AC22-AC2A -> AC3F, no $AD8E copy
  else aiAC2C(c, v);
}
// C1/AE21 -- the reduction the condition handlers run on their marked (bit 7) candidates.
static void aiAE21(uint8_t* s) {
  int n = s[0xAECB], a;
  if (n == 0) { s[0xAF24]++; return; }                            // AE24 BEQ -> AE6C INC $AF24
  if (n == 1) {                                                   // AE50: the first marked entry below the count --
    int x = 0;                                                    //   and when entry 0 is not marked, `TXA` leaves
    for (;;) {                                                    //   the count in A (AE59-AE5E falls to AE60)
      a = s[0xAECC + x];
      if (a & 0x80) break;
      x = (x + 1) & 0xFFFF; a = x & 0xFF;
      if (a == s[0xAECB]) break;
    }
  } else {                                                        // AE2A: X over $AECC[0..A], Y over $B163[0..A]
    int x = 0, y = 0, hit = 0;
    for (;;) {
      if ((s[0xAECC + x] & 0x0F) == s[0xB163 + y] && (s[0xAECC + y] & 0x80)) { hit = 1; break; }   // AE32 / AE47
      y++; if (y < 0x0B) continue;                                //   (AE47 tests entry Y, not X)
      y = 0; x++; if (x < 0x0B) continue;
      break;
    }
    if (!hit) { s[0xAF24]++; return; }                            // AE45 -> AE6C
    a = s[0xAECC + y];
  }
  s[0xAECC] = (uint8_t)(a & 0x7F); s[0xAECB] = 1;                  // AE60-AE67
}
static void aiAEFD(uint8_t* s) {                                  // C1/AEFD -- the two-condition handshake
  if (s[0xB1CF] & 0x01) { s[0xAED8] = (uint8_t)(s[0xAECC] & 0x0F); s[0xB1CF] = 0x80; }   // AF0D-AF18
  else if (s[0xB1CF] & 0x80) s[0xB1CF] = 0;                        // AF1D-AF1E
}
// C1/B4AA -- the status override: the enemy's block ($5E2D + (slot+3)*$80, C1/C90B) +$21|+$26 bit 7 -> CC/8D08,
// else (+$1E ^ +$23) & +$1E bit 2 -> CC/8D1E. `STX $B1D2` first stores the walker's own X (the section): no change.
static void aiB4AA(BtAi* c) {
  uint8_t* s = c->s;
  aiWs(s, 0x28, (uint8_t)(s[0xB252] + 3)); aiWs(s, 0x2A, 0x0080); // B4AE-B4BA (TDC: the high bytes 0)
  battleMul16(s, 0);                                              // B4BC JSR C1/C90B (carry: B4B1 CLC / ADC #03)
  int x = aiW(s, 0x2C);
  if ((s[0x5E4E + x] | s[0x5E53 + x]) & 0x80) aiWs(s, 0xB1D2, 0x8D08);                     // B4C1-B4DD
  else if (((s[0x5E4B + x] ^ s[0x5E50 + x]) & s[0x5E4B + x]) & 0x04) aiWs(s, 0xB1D2, 0x8D1E);   // B4CB-B4E5
}
// C1/0003 entry 5 = C1/2986, the position machine, for the sub-modes the conditions ask for (0C 0D 0E 10 1F). The feet are
// the live host's (mvLiveX/Y, the mirror mvMirX/Y) in a battle and the WRAM's ($1D0C/$1D23, $A039/$A050) under
// --sweepaieval, which then checks them, scratch bytes included.
//   C1/2986  the mirror of $986F (X) and $9870 (Y) := their feet; STZ $9872; JSR ($2D81 + $986E*2)
//   04 C1/2B37 / 0E C1/2B2B  $9893 = 0400 / 0900; |dx| and |dy| of the mirror (16-bit SBC of zero-extended bytes), each
//            squared by C1/0089 ($AD x $AE through $4202/$4203: $77/$78 the operands, $AF the product); the sum in sixteen
//            bits (the carry dropped) > $9893 -> $9872 = FF, else 00. Left behind: $80 = |dy| (16-bit), $82 = dx^2,
//            $AD = $AE = $77 = $78 = |dy|, $AF = the sum.
//   05 C1/2BBC  |$1D23,X - $1D23,Y| in eight bits (`BPL` on the difference's bit 7) > 20 -> DEC $9872
//   06 C1/2BDA / 07 C1/2BEE  $1D23,X (Y) / $1D0C,X (X) >= Y's -> DEC $9872
//   09 / 0A C1/2CA7 / 2CBA  $1D23,X >> 4 < 8 / >= 8 -> DEC;  0B / 0C C1/2CCD / 2CE0  $1D0C,X >> 4 < 0B / >= 5 -> DEC
//   08 C1/2C02 (a path test through C1/0222, C1/01F9, C1/2AEF and the body box C1/285A / 2926 / 28B0), 0D and the
//      table's tail are not ported: returns 0 and the caller flags the case.
static int aiFoot(const BtAi* c, int i, int y) {
  if (c->h && c->h->mvInited && i < 11) return (y ? BT_LIVEY(c->h, i) : BT_LIVEX(c->h, i)) & 0xFF;
  return c->s[(y ? 0x1D23 : 0x1D0C) + i];
}
static int aiMir(const BtAi* c, int i, int y) {
  if (c->h && c->h->mvInited && i < 11) return (y ? BT_MIRY(c->h, i) : BT_MIRX(c->h, i)) & 0xFF;
  return c->s[(y ? 0xA050 : 0xA039) + i];
}
static void aiMirSet(BtAi* c, int i) {
  int fx = aiFoot(c, i, 0), fy = aiFoot(c, i, 1);
  if (c->h && c->h->mvInited && i < 11) { BT_MIRX(c->h, i) = fx; BT_MIRY(c->h, i) = fy; }
  else { c->s[0xA039 + i] = (uint8_t)fx; c->s[0xA050 + i] = (uint8_t)fy; }
}
static int aiPos2986(BtAi* c) {
  uint8_t* s = c->s;
  int x = s[0x986F], y = s[0x9870], sub = s[0x986E];
  aiMirSet(c, x); aiMirSet(c, y);                                   // 298E-29A3
  s[0x9872] = 0;                                                    // 29A6
  switch (sub) {
    case 0x04: case 0x0E: {
      aiWs(s, 0x9893, sub == 0x0E ? 0x0900 : 0x0400);                // 2B2B-2B3E
      int dx = aiMir(c, x, 0) - aiMir(c, y, 0); if (dx < 0) dx = -dx; // 2B49-2B63
      aiWs(s, 0xAD, dx); s[0xAE] = (uint8_t)dx;                        // 2B64 STA $AD (16) / 2B69-2B6B
      int dy = aiMir(c, x, 1) - aiMir(c, y, 1); if (dy < 0) dy = -dy; // 2B6D-2B87
      aiWs(s, 0x80, dy); aiWs(s, 0x82, aiMir(c, y, 1));                // 2B70-2B79, 2B88 STA $80 (16)
      s[0x77] = (uint8_t)dx; s[0x78] = (uint8_t)dx; aiWs(s, 0xAF, dx * dx);   // 2B8D JSR C1/0089
      aiWs(s, 0x82, aiW(s, 0xAF));                                     // 2B90 LDX $AF / STX $82
      s[0xAD] = (uint8_t)dy; s[0xAE] = (uint8_t)dy;                    // 2B94-2B98
      s[0x77] = (uint8_t)dy; s[0x78] = (uint8_t)dy; aiWs(s, 0xAF, dy * dy);   // 2B9A JSR C1/0089
      int sum = (aiW(s, 0x82) + aiW(s, 0xAF)) & 0xFFFF;                // 2B9D REP #21 / ADC $AF
      aiWs(s, 0xAF, sum);
      s[0x9872] = sum > aiW(s, 0x9893) ? 0xFF : 0x00;                  // 2BA5-2BB8
      return 1;
    }
    case 0x05: {
      int d = (aiFoot(c, x, 1) - aiFoot(c, y, 1)) & 0xFF;              // 2BC4-2BC8 SEC / SBC (8-bit)
      if (d & 0x80) d = (-d) & 0xFF;                                    // 2BCB-2BCF
      if (d > 0x20) s[0x9872]--;                                        // 2BD0-2BD6
      return 1;
    }
    case 0x06: if (aiFoot(c, x, 1) >= aiFoot(c, y, 1)) s[0x9872]--; return 1;   // 2BE2-2BEA
    case 0x07: if (aiFoot(c, x, 0) >= aiFoot(c, y, 0)) s[0x9872]--; return 1;   // 2BF6-2BFE
    case 0x09: if ((aiFoot(c, x, 1) >> 4) < 0x08) s[0x9872]--; return 1;        // 2CAB-2CB6
    case 0x0A: if ((aiFoot(c, x, 1) >> 4) >= 0x08) s[0x9872]--; return 1;       // 2CBE-2CC9
    case 0x0B: if ((aiFoot(c, x, 0) >> 4) < 0x0B) s[0x9872]--; return 1;        // 2CD1-2CDC
    case 0x0C: if ((aiFoot(c, x, 0) >> 4) >= 0x05) s[0x9872]--; return 1;       // 2CE4-2CEF
    default: return 0;
  }
}

// JSR ($B80D,X) -- the condition handlers. The cursor $B1D2 stands on the condition's op byte at entry.
static void aiCond(BtAi* c, int op) {
  uint8_t* s = c->s;
  int x, k = s[0xB252], k4 = (s[0xB252] << 2) & 0xFF;             // `LDA $B252 / ASL / ASL / TAX` (8-bit)
  switch (op) {
    case 0x00: case 0x16: case 0x19:                              // C1/8EA7, 95D6, 9652: always
      AICOMMIT(); return;
    case 0x01: {                                                  // C1/8EAB: HP at or below half
      aiAC14(c);
      if (s[0xAECB] == 0) return;                                 // 8EB1 -> 8F10 RTS -- $AF24 stays 0
      aiWs(s, 0xAEC9, 0); aiWs(s, 0x0A, 0);                        // 8EB8 / 8EBB STX (sixteen bits)
      do {
        int b = aiBase(c, (s[0xAECC + aiW(s, 0xAEC9)] << 1) & 0xFF);   // 8EC4 ASL A -- eight bits here
        if (!(s[(b + 0x1E) & 0xFFFF] & 0x80)) {                   // 8ECD LDA $001D,X (16-bit) / BMI: +$1E's bit 7
          aiWs(s, 0x08, aiW(s, (b + 3) & 0xFFFF));                 // 8ED2 LDA $0003,X / STA $08
          if ((aiW(s, (b + 5) & 0xFFFF) >> 1) >= aiW(s, 0x08)) {  // 8ED7 LDA $0005,X / LSR / CMP $08 / BCC
            s[0xAECC + aiW(s, 0xAEC9)] |= 0x80; s[0x0A]++;         // 8EE2-8EED
          }
        }
        s[0xAEC9]++;                                               // 8EF2 INC $AEC9 (8-bit)
      } while (s[0xAEC9] < s[0xAECB]);                            // 8EF5-8EFB
      s[0xAECB] = s[0x0A];                                        // 8EFD-8EFF
      aiAE21(s);
      if (s[0xAF24] == 0) { aiAEFD(s); AICOMMIT(); }              // 8F05-8F0D
      return;
    }
    case 0x02: {                                                  // C1/8F11: a status mask on the side's seats
      aiWs(s, 0x04, 0); aiWs(s, 0x06, 0);                          // 8F13 / 8F15 STX (sixteen bits)
      x = aiW(s, 0xB1D2);
      s[0x08] = aiCC(c, x + 1); s[0x02] = aiCC(c, x + 3);         // 8F1A / 8F20
      aiWs(s, 0x00, aiCC(c, x + 2));                               // 8F26 LDA / TAX / STX $00 (B = 0: 8F11's TDC)
      battleAiTargetClear(s);                                     // 8F2D JSR C1/AC46
      aiAC2C(c, s[0x08] == 0 ? 0x01 : 0x16);                      // 8F30-8F39 LDA $08 / INC A / CMP #01 / LDA #16
      do {
        int e = s[0xAECC + aiW(s, 0x04)];                          // 8F3C LDX $04 / LDA $AECC,X
        int off = (((e << 8) >> 1) + aiW(s, 0x00)) & 0xFFFF;       // 8F41 REP / CLC / XBA / LSR / ADC $00
        if ((s[0x5E4A + off] & s[0x02]) == s[0x02]) {              // 8F4C LDA $5E4A,X / AND $02 / CMP $02
          s[0x06]++; s[0xAECC + aiW(s, 0x04)] |= 0x80;             // 8F55-8F5E
        }
        s[0x04]++;                                                 // 8F61 INC $04
      } while (s[0x04] < s[0xAECB]);                              // 8F63-8F68
      if (s[0x06] == 0) AIFAIL();
      s[0xAECB] = s[0x06]; aiAE21(s);                             // 8F6E-8F71
      if (s[0xAF24] != 0) AIFAIL();
      aiAEFD(s); AICOMMIT(); return;
    }
    case 0x03: {                                                  // C1/8F87: the seat's roster byte
      aiAC14(c);
      if (s[0xAECB] == 0) AIFAIL();
      aiAdd(s, 0xB1D2, 1); s[0x08] = aiCC(c, aiW(s, 0xB1D2));      // 8F8F-8F9A
      aiWs(s, 0x06, 0); x = 0;                                     // 8F9C TDC / TAX / TAY / STX $06
      do {
        if (s[0xAEFF + s[0xAECC + x]] == s[0x08]) { s[0x06]++; s[0xAECC + x] |= 0x80; }   // 8FA1-8FB3
        x++;
      } while ((x & 0xFF) != s[0xAECB]);                          // 8FB6 INX / TXA / CMP $AECB / BNE
      if (s[0x06] == 0) AIFAIL();
      s[0xAECB] = s[0x06]; aiAE21(s);
      if (s[0xAF24] != 0) AIFAIL();
      aiAEFD(s); AICOMMIT(); return;
    }
    case 0x04: {                                                  // C1/8FDA: an enemy id present (or absent)
      aiAdd(s, 0xB1D2, 2); x = aiW(s, 0xB1D2);
      s[0x08] = aiCC(c, x); s[0x0A] = aiCC(c, x + 1);
      int found = 0; x = 0;
      do { if (s[0xAF02 + x] == s[0x08]) { found = 1; break; } x++; } while ((x & 0xFF) != s[0xAEC6]);
      if (found ? s[0x0A] == 0 : s[0x0A] != 0) { AICOMMIT(); return; }   // 8FFE-9008
      AIFAIL();
    }
    case 0x05: {                                                  // C1/9013: at most N enemies standing
      s[0x08] = aiCC(c, aiW(s, 0xB1D2) + 1);
      aiWs(s, 0x0A, 0);                                            // 901E STX $0A
      for (x = 0; x < 8; x++)
        if (s[0xAF02 + x] != 0xFF && s[0xAF15 + x] == 0) s[0x0A]++;   // 9020-902C
      if (s[0x08] < s[0x0A]) AIFAIL();                            // 9034-9038 BCC
      AICOMMIT(); return;
    }
    case 0x06: {                                                  // C1/9045: the 24-bit $96F1 at least the operand
      x = aiW(s, 0xB1D2);
      s[0x08] = aiCC(c, x + 1); s[0x09] = aiCC(c, x + 2); s[0x0A] = aiCC(c, x + 3);
      long have = s[0x96F1] | (s[0x96F2] << 8) | ((long)s[0x96F3] << 16);
      long want = s[0x08] | (s[0x09] << 8) | ((long)s[0x0A] << 16);
      if (have < want) AIFAIL();                                  // 905A-9075, high byte first
      AICOMMIT(); return;
    }
    case 0x07: {                                                  // C1/9082: $B320,X against the operand
      x = aiW(s, 0xB1D2);
      s[0x08] = aiCC(c, x + 1); s[0x0A] = aiCC(c, x + 2);
      int v = s[0xB320 + k];
      if (s[0x0A] == 1 ? v <= s[0x08] : v >= s[0x08]) { AICOMMIT(); return; }   // 90A8-90AF / 909A-909F
      AIFAIL();
    }
    case 0x08: {                                                  // C1/90BE: HP at or below the operand
      aiAC14(c);
      if (s[0xAECB] == 0) AIFAIL();
      aiAdd(s, 0xB1D2, 1); x = aiW(s, 0xB1D2);
      s[0x08] = aiCC(c, x); s[0x09] = aiCC(c, x + 1);
      aiWs(s, 0x0A, 0); aiWs(s, 0x0C, 0);                          // 90DB / 90DD STX (sixteen bits)
      do {
        int b = aiBase(c, s[0xAECC + aiW(s, 0x0A)] << 1);          // 90E7 ASL A -- sixteen bits here
        if (aiW(s, (b + 3) & 0xFFFF) <= aiW(s, 0x08)) {            // 90EE LDA $0003,X / CMP $08 / BEQ / BCS
          s[0xAECC + aiW(s, 0x0A)] |= 0x80; s[0x0C]++;
        }
        s[0x0A]++;                                                 // 9108 INC $0A
      } while (s[0x0A] < s[0xAECB]);
      s[0x09] = 0;                                                 // 9111 STZ $09
      if (s[0x0C] == 0) AIFAIL();
      s[0xAECB] = s[0x0C]; aiAE21(s);
      if (s[0xAF24] != 0) AIFAIL();
      aiAEFD(s); AICOMMIT(); return;
    }
    case 0x09: case 0x0B: {                                       // C1/9130 (>=) / C1/91F9 (<=): a block byte
      if (op == 0x0B) { s[0x0A] = 0; s[0x0B] = 0; }                // 91F9 STZ $0A / STZ $0B
      aiAC14(c);
      if (s[0xAECB] == 0) AIFAIL();
      aiAdd(s, 0xB1D2, 1); s[0x0A] = aiCC(c, aiW(s, 0xB1D2)); s[0x0B] = 0;
      aiAdd(s, 0xB1D2, 1); s[0x08] = aiCC(c, aiW(s, 0xB1D2));
      aiWs(s, 0x0E, 0); x = 0;                                     // TDC / TAX / STX $0E
      for (;;) {
        int v = aiInd(s, 0x0A, aiBase(c, s[0xAECC + x] << 1));     // LDA ($0A),Y, Y = the seat's block
        if (op == 0x09 ? v >= s[0x08] : v <= s[0x08]) break;       // 9167 BCS / 9234 BEQ-BCC
        s[0x0E]++; x = aiW(s, 0x0E);                               // INC $0E / LDX $0E
        if (s[0x0E] >= s[0xAECB]) AIFAIL();
      }
      aiAE21(s);                                                   // on the unmarked list (9178 / 9247)
      if (s[0xAF24] != 0) AIFAIL();
      aiAEFD(s); AICOMMIT(); return;
    }
    case 0x0A: {                                                  // C1/918E: a block byte's bits (BIT)
      aiAC14(c);
      if (s[0xAECB] == 0) AIFAIL();
      if (s[0xAECB] != 1) {                                       // 919A: the first entry the ring $B23A names
        int rx = 0, y = 0, hit = 0;
        for (;;) {
          if (s[0xB23A + rx] == s[0xAECC + y]) { hit = 1; break; }
          y++; if (y < s[0xAECB]) continue;
          y = 0; rx++; if (rx < 8) continue;
          break;
        }
        if (!hit) AIFAIL();
        s[0xAECC] = s[0xAECC + y];                                 // 91B6-91B9
      }
      aiAdd(s, 0xB1D2, 1); s[0x0A] = aiCC(c, aiW(s, 0xB1D2)); s[0x0B] = 0;
      s[0x08] = aiInd(s, 0x0A, aiBase(c, s[0xAECC] << 1));         // 91CC-91DD
      aiAdd(s, 0xB1D2, 1);
      if (!(aiCC(c, aiW(s, 0xB1D2)) & s[0x08])) AIFAIL();          // 91E6 LDA / BIT $08 / BEQ
      AICOMMIT(); return;
    }
    case 0x11: case 0x12: {                                       // C1/942A / C1/9474: $B19E's high nibble (+$B19F)
      x = aiW(s, 0xB1D2);
      int pol;
      if (op == 0x11) { s[0x02] = aiCC(c, x + 3); pol = s[0x02]; }
      else { s[0x04] = aiCC(c, x + 3); s[0x02] = aiCC(c, x + 2); pol = s[0x04]; }
      int a = aiCC(c, x + 1);
      if (a == 0) s[0x00] = 0x40; else if (a == 1) s[0x00] = 0x50; else AIFAIL();
      int ok;
      if (!pol) ok = (s[0xB19E + k4] & 0xF0) == s[0x00] && (op == 0x11 || s[0xB19F + k4] == s[0x02]);
      else      ok = (s[0xB19E + k4] & 0xF0) != s[0x00] && (op == 0x11 || s[0xB19F + k4] != s[0x02]);
      if (ok) { AICOMMIT(); return; }
      AIFAIL();
    }
    case 0x13: {                                                  // C1/94D2: $B19E bit 4
      x = aiW(s, 0xB1D2);
      s[0x02] = aiCC(c, x + 3);
      s[0x00] = (uint8_t)((aiCC(c, x + 1) & 0x01) << 4);
      int d = (s[0xB19E + k4] & 0x10) ^ s[0x00];
      if (s[0x02] == 0 ? d == 0 : d != 0) { AICOMMIT(); return; }
      AIFAIL();
    }
    case 0x14: {                                                  // C1/9514
      x = aiW(s, 0xB1D2);
      s[0x04] = aiCC(c, x + 3); s[0x02] = aiCC(c, x + 2); s[0x00] = aiCC(c, x + 1);
      int e = s[0xB19E + k4], ok;
      if (e & 0x10) AIFAIL();                                     // 953B / 9551 / 9567: bit 4 fails every arm
      if (s[0x02] == 0) ok = (s[0x04] == 0) ? s[0xAF0A + (e & 0x0F)] == s[0x00]   // 953F AND #0F / TAX
                                            : s[0xAF0A] != s[0x00];               // 9551's AND #10 left 0: X = 0
      else ok = (s[0x04] != 0);                                   // 956B `LDA $04`: 0 -> none of 1/2/5; else the
      if (ok) { AICOMMIT(); return; }                             //   957F chain commits on every value
      AIFAIL();
    }
    case 0x15: {                                                  // C1/959A: $B1A0's bits
      x = aiW(s, 0xB1D2);
      s[0x04] = aiCC(c, x + 3); s[0x02] = aiCC(c, x + 1);
      int all = (s[0xB1A0 + k4] & s[0x02]) == s[0x02];
      if (s[0x04] == 0 ? all : !all) { AICOMMIT(); return; }
      AIFAIL();
    }
    case 0x17: {                                                  // C1/95DA: rand(0..99) below the operand
      s[0x00] = aiCC(c, aiW(s, 0xB1D2) + 1);
      int r = battleRng(s, c->rom, 0x63);                          // 95E4 TDC / TAX / LDA #64 / JSR C1/AF22
      if (r < s[0x00]) { AICOMMIT(); return; }
      AIFAIL();
    }
    case 0x18: case 0x23: case 0x24: case 0x25: case 0x26: case 0x27: case 0x28: {   // C1/95FA: a block byte equal
      aiAdd(s, 0xB1D2, 1); s[0x08] = aiCC(c, aiW(s, 0xB1D2));
      aiAC14(c);                                                   // the value is the next byte (+2)
      if (s[0xAECB] == 0) AIFAIL();
      s[0x0A] = aiCC(c, aiW(s, 0xB1D2) + 1);                       // 960F -- eight bits: $0B is whatever it held
      aiWs(s, 0x0E, 0); x = 0;                                     // 9618 TDC / TAX / STX $0E
      for (;;) {
        x = (s[0xAECC + x] << 1) & 0xFFFF;                         // 961C LDA $AECC,X / ASL / TAX -- and X keeps it:
        if (aiInd(s, 0x0A, aiBase(c, x)) == s[0x08]) break;        //   9631-9638 never reload X from $0E
        s[0x0E]++;
        if (s[0x0E] >= s[0xAECB]) AIFAIL();
      }
      aiAE21(s);
      if (s[0xAF24] != 0) AIFAIL();
      aiAEFD(s); AICOMMIT(); return;
    }
    case 0x1A: {                                                  // C1/9656: another enemy than id $08
      aiAdd(s, 0xB1D2, 1); x = aiW(s, 0xB1D2);
      s[0x08] = aiCC(c, x); s[0x0A] = aiCC(c, x + 1); s[0x0C] = aiCC(c, x + 2);
      for (x = 0;;) {
        int a = s[0xAF02 + x];
        if (a != 0xFF && a != s[0x08] && (s[0x0A] == 0 || (x & 0xFF) != s[0xB252])) {   // 9677-9694
          if (s[0x0C] == 0) AIFAIL();                              // 9696
          AICOMMIT(); return;
        }
        x++;                                                       // 967F INX / TXA / CMP $AEC6 / BNE
        if ((x & 0xFF) == s[0xAEC6]) break;
      }
      if (s[0x0A] == 0) { AICOMMIT(); return; }                    // 9686
      AIFAIL();
    }
    case 0x1B: {                                                  // C1/96A5: fewer PCs than the operand + 1
      aiAdd(s, 0xB1D2, 1);
      s[0x08] = (uint8_t)(aiCC(c, aiW(s, 0xB1D2)) + 1);
      int y = 0;
      for (x = 0; x < 3; x++) if (s[0xAEFF + x] != 0xFF) y++;
      if (y < s[0x08]) { AICOMMIT(); return; }
      AIFAIL();
    }
    case 0x1C: {                                                  // C1/96D4 -- ends $AF24 = 1 on every path
      aiAC14(c);
      if (s[0xAECB] != 0) {
        aiAdd(s, 0xB1D2, 1); x = aiW(s, 0xB1D2);
        s[0x08] = aiCC(c, x); s[0x0A] = aiCC(c, x + 1);
        int i, found = 0;
        for (i = 0; i < 3; i++) if (s[0xAECC] == s[0xAF0A + i]) { found = 1; break; }
        int com = found ? (s[0x0A] != 1 && (s[0x08] == 1 || s[0xAEFF + i] != 0xFF))   // 9702-9717
                        : (s[0x0A] != 0);                                            // 9719-971D
        if (com) AICOMMIT();
      }
      s[0xAF24] = 1; return;                                       // 9722, after the commit too
    }
    case 0x1D: {                                                  // C1/9728: the target's enemy id absent
      aiAC14(c);                                                   // (no count test)
      aiAdd(s, 0xB1D2, 2);
      s[0x0A] = aiCC(c, aiW(s, 0xB1D2));
      int gone = s[0xAF02 + s[0xAECC]] == 0xFF;
      if (gone ? s[0x0A] != 0 : s[0x0A] == 0) { AICOMMIT(); return; }
      AIFAIL();
    }
    case 0x1E:                                                    // C1/975C: commit, then $AF24 = 1
      AICOMMIT(); s[0xAF24] = 1; return;
    case 0x20:                                                    // C1/97AB
      if (s[0xAEB3 + k]) { AICOMMIT(); return; }
      AIFAIL();
    case 0x21:                                                    // C1/97C0
      if (s[0xAF15 + k]) { AICOMMIT(); return; }
      AIFAIL();
    case 0x22: {                                                  // C1/97D5: the target's $B158 against the operand
      aiAC14(c);
      x = aiW(s, 0xB1D2);
      s[0x08] = aiCC(c, x + 1); s[0x09] = aiCC(c, x + 2);
      int v = s[0xB158 + s[0xAECC]];
      if (s[0x09] == 0 ? v < s[0x08] : v >= s[0x08]) { aiCommit(c); if (c->stopped) return; }
      else s[0xAF24] = 1;
      s[0x09] = 0;                                                 // 980D STZ $09 -- both paths
      return;
    }
    case 0x0C: case 0x1F:                                         // C1/925D / C1/9765: the target at +1 within 32 / 48 px
      // `JSR C1/AC14` (the target by the script's +1 byte), none -> fail; $986F = this enemy ($B252 + 3), $9870 = $AECC,
      // $986E = 04 (C1/2B37, $9893 = 0400) or 0E (C1/2B2B, 0900): the Euclidean dist^2 between their feet; the polarity
      // the +2 byte (`LDA $CC0001,X`, the cursor on +1): 00 -> pass when within ($9872 = 0). Pass: `$AECB = 1`, C1/8C3E
      // (no C1/AEFD). The threshold: battle_counter_gating.md sec. 1. Two scripts use 0C, both counters: 66's
      // `0C 06 00 00` and 6A's `0C 17 01 00`.
      aiAC14(c);
      if (!s[0xAECB]) AIFAIL();                                    // 9260-9263 / 9768-976B
      s[0x986F] = (uint8_t)(s[0xB252] + 3);                         // 9265-926B
      s[0x986E] = op == 0x0C ? 0x04 : 0x0E;                         // 926E-9270
      s[0x9870] = s[0xAECC];                                        // 9273-9276
      aiPos2986(c);                                                 // 9279 LDA #05 / JSR C1/0003
      if (aiCC(c, aiW(s, 0xB1D2) + 1) ? !s[0x9872] : s[0x9872]) AIFAIL();   // 927E-9291
      s[0xAECB] = 1;                                                // 9293-9295
      AICOMMIT();                                                   // 9298 JSR C1/8C3E
      return;
    case 0x0D: case 0x0E: {                                       // C1/92A3 / C1/9314: mark the targets in range of self
      // 0D: $986E = 05, |dy| <= 20; 0E: $986E = the +3 byte + 6 (06: self above, 07: self left of the entry). Each list
      // entry but self goes through C1/2986; a 0 marks it (bit 7) and counts it in $0C; then $AECB = $0C, C1/AE21, and on
      // a reduced list the polarity at +1 against the last entry's $9872. Neither appears in a script (the census of
      // CC/8B08): only the condition sweep reaches them. A list that is empty leaves $AF24 as it was (92A9 -> RTS).
      aiAC14(c);
      if (!s[0xAECB]) return;                                       // 92A9 / 931A
      int sub = op == 0x0D ? 0x05 : (aiCC(c, aiW(s, 0xB1D2) + 2) + 6) & 0xFF;   // 92B8 / 931C-9326 `LDA $CC0002,X` (cursor on +1)
      if (sub == 0x08 || sub > 0x0C) {                              // C1/2C02's path test and the table's tail: not ported
        c->unported |= 2;
        if (c->h) battleAiTraceUnknown(c->h, "cond", (uint8_t)op);
        AIFAIL();
      }
      s[0x986E] = (uint8_t)sub;
      s[0x986F] = (uint8_t)(s[0xB252] + 3); s[0x0E] = s[0x986F]; s[0x0F] = 0;   // 92AB-92B6 / 9329-9334
      aiWs(s, 0x0A, 0); aiWs(s, 0x0C, 0);                           // 92BD TDC / TAX / STX $0A / STX $0C
      do {
        x = aiW(s, 0x0A);
        int e = s[0xAECC + x];
        if (e != s[0x0E]) {                                         // 92C8 CMP $0E / BEQ
          s[0x9870] = (uint8_t)e;
          aiPos2986(c);                                             // 92CF LDA #05 / JSR C1/0003
          if (!s[0x9872]) { s[0xAECC + x] |= 0x80; s[0x0C]++; }     // 92D4-92E3
        }
        s[0x0A]++;                                                  // 92E5 INC $0A (8-bit)
      } while (s[0x0A] < s[0xAECB]);                                // 92E7-92EC
      s[0xAECB] = s[0x0C];                                          // 92EE-92F0
      aiAE21(s);                                                    // 92F3
      if (s[0xAF24]) return;                                        // 92F6-92F9
      if (aiCC(c, aiW(s, 0xB1D2) + 1) ? !s[0x9872] : s[0x9872]) return;   // 92FB-930E
      AICOMMIT();                                                   // 9310 JSR C1/8C3E
      return;
    }
    case 0x10: {                                                  // C1/93E6: where this enemy stands on the screen
      // +3 / +2 pick the sub-mode: 00/00 -> 09, 00/x -> 0A, x/x -> 0B, x/00 -> 0C (pass, $9872 = 0: Y >= 80, Y < 80,
      // X >= B0, X < 50). $9870 is whatever it held (the head mirrors that seat too). Pass: C1/8C3E; else $AF24 = 1.
      // One script: F8's `10 00 01 01`.
      x = aiW(s, 0xB1D2);
      int b3 = aiCC(c, x + 3), b2 = aiCC(c, x + 2);                 // 93E9 / 93EF / 93FD
      s[0x986E] = b3 ? (b2 ? 0x0B : 0x0C) : (b2 ? 0x0A : 0x09);     // 93F5-9409
      s[0x986F] = (uint8_t)(s[0xB252] + 3);                         // 940C-9412
      aiPos2986(c);                                                 // 9415 LDA #05 / JSR C1/0003
      if (s[0x9872]) AIFAIL();                                      // 941A-941D -> 9424
      AICOMMIT();                                                   // 941F JSR C1/8C3E
      return;
    }
    default:                                                      // 0F (C1/938D: C1/2C02's path test); 29+ off the table
      c->unported |= 2;
      if (c->h) battleAiTraceUnknown(c->h, "cond", (uint8_t)op);
      AIFAIL();
  }
}

// JSR ($B85F,X) -- the entry's eval handler, run by the commit. Returns 1 for op 04 (C1/995C `PLY / JMP C1/8C90`:
// the commit restarts on the entry it picked).
// CT_BATTLE_TRACE's `aitarget` line for an eval handler's C1/AC14 (the reactive path prints it from battleAiTargetSeat):
// the value under the cursor, the list, the $AD8E mirror, $AD8D, $B2AE and the seat the port's mover is given.
static void aiTargetTrace(BtAi* c, int k) {
  static int tr = -1; if (tr < 0) { const char* e = getenv("CT_BATTLE_TRACE"); tr = (e && *e) ? 1 : 0; }
  if (!tr || !c->h) return;
  uint8_t* s = c->s;
  int raw = s[0xB2AE], t = battleTargetRedirect(s, raw);
  fprintf(stderr, "aitarget f%d val=%02X atk=%d n=%02X list=%02X %02X %02X ad8e=%02X %02X %02X ad8d=%02X B2AE=%02X "
                  "seat=%d\n", c->h->frames, aiCC(c, aiW(s, 0xB1D2)), k + 3, s[0xAECB], s[0xAECC], s[0xAECD], s[0xAECE],
          s[0xAD8E], s[0xAD8F], s[0xAD90], s[0xAD8D], raw, t == 0xFF ? battleLeadPc(s) : t);
}
static void aiArmMove(BtAi* c, int k) {
  uint8_t* s = c->s;
  int t = battleTargetRedirect(s, s[0xAECC]);
  if (t == 0xFF) t = battleLeadPc(s);                             // the port's mover needs a seat; $5E15 keeps the FF
  battleMoveArm(c->h, k, s[0xAEE5], t);
  s[0x5E15 + k] = s[0xAECC];                                      // 9836 / 9894 STA $5E15,X -- the list's first entry
}
static int aiEvalOp(BtAi* c, int op) {
  uint8_t* s = c->s;
  int k = s[0xB252], x;
  switch (op) {
    case 0x00:                                                    // C1/9810: a move
      aiAdd(s, 0xB1D2, 1); aiAC14(c); aiTargetTrace(c, k);         // the targeting value at +2
      aiAdd(s, 0xB1D2, 1); s[0xAEE5] = aiCC(c, aiW(s, 0xB1D2));    // the mode at +3
      s[0x5E0D + k] = s[0xAEE5]; s[0x5E15 + k] = s[0xAECC];        // 982D-9836
      if (c->h) aiArmMove(c, k);
      return 0;
    case 0x01: case 0x02:                                         // C1/983A: an attack / a tech
      aiAdd(s, 0xB1D2, 1); aiAC14(c); aiTargetTrace(c, k);
      if (s[0xAECB] != 1) {
        int rx = 0, y = 0, hit = 0;
        if (s[0xAECB] != 0)
          for (;;) {                                              // 984D-9867: the ring $B23A picks one
            if (s[0xB23A + rx] == s[0xAECC + y]) { hit = 1; break; }
            y++; if (y < s[0xAECB]) continue;
            y = 0; rx++; if (rx < 8) continue;
            break;
          }
        if (!hit) { s[0xB242 + k] = 0xFF; s[0xAF24] = 2; return 0; }   // 98B4-98C0: no target -> re-eval
        s[0xAECC] = s[0xAECC + y];                                 // 9869-986C
      }
      if (s[0xAEE3] == 0x02) {                                    // 986F-9874
        s[0xB16E + k] = s[0xAECC];                                 // 989E-98A1
        aiAdd(s, 0xB1D2, 2);                                       // 98A4-98AF
        return 0;
      }
      aiAdd(s, 0xB1D2, 1); s[0xAEE5] = aiCC(c, aiW(s, 0xB1D2));    // 9876-9881
      aiWs(s, 0x0C, k);                                            // 9889 STX $0C
      s[0x5E0D + k] = s[0xAEE5]; s[0x5E15 + k] = s[0xAECC];        // 988B-9894
      if (c->h) { aiArmMove(c, k); if (s[0xAEE5] == 0) c->h->mvFacing[k] = 1; }   // no movement: face front
      return 0;
    case 0x04: {                                                  // C1/98C5: the random branch
      aiAdd(s, 0xB1D2, 1); aiWs(s, 0xB273, aiW(s, 0xB1D2));        // 98C7-98CE
      int roll = battleRng(s, c->rom, 0x63);                       // 98D1-98D5 (AF22 returns X = the $2C it kept)
      x = aiW(s, 0x2C);
      s[0x0A] = (uint8_t)roll;                                     // 98D8
      static const uint8_t cut[3] = { 0x19, 0x32, 0x4B };          // 98DA / 98FE / 9922
      for (int i = 0; i < 3 && roll >= cut[i]; i++) {
        int p = aiW(s, 0xB1D2);
        x = aiCC(c, p);                                            // LDA $CC0000,X / TAX
        p = (p + CtRomByte(c->rom, 0x400000L, (long)(ROM_AI_ACTION_LEN + x))) & 0xFFFF;          // LDA $FDBA4A,X / ADC $B1D2
        aiWs(s, 0xB1D2, p); aiWs(s, 0xB273, p);
      }
      aiWs(s, 0xB1D2, x);                                          // 9944 STX $B1D2 -- a stale X (8C9D replaces it)
      int e = s[0xAEE5];                                           // C1/ACCE
      s[0x0E] = (uint8_t)((e == 1 || e == 2) ? 0x04 : (e == 3 || e == 4) ? 0x0D : e);
      s[0xAEE8] = (uint8_t)((s[0xAEE8] & 0xF0) | s[0x0E]);         // 994E-9955
      return 1;
    }
    case 0x07: case 0x0B: case 0x11: case 0x12: case 0x13: case 0x14: case 0x15:   // C1/9962 / 9979 / 99B4
      s[0xAF24] = 0; return 0;
    case 0x09:                                                    // C1/9967
      s[0xAEE4] = aiCC(c, aiW(s, 0xB1D2) + 1); return 0;
    case 0x10: case 0x16:                                         // C1/9981: anybody to revive?
      aiWs(s, 0x10, 0); aiWs(s, 0x0C, 0);
      do {
        x = aiW(s, 0x10);
        if (s[0xAF0D + x] != 0xFF && s[0xAF02 + x] == 0xFF && !(s[0xAF15 + x] & 0x80)) s[0x0C]++;
        s[0x10]++;
      } while (s[0x10] < 8);
      if (s[0x0C] == 0) s[0xAF24] = 2;                             // 99A8-99B0
      return 0;
    case 0x03: case 0x05: case 0x06: case 0x08: case 0x0A:        // RTS
    case 0x0C: case 0x0D: case 0x0E: case 0x0F:
      return 0;
    default:                                                      // past the table (the turn table C1/B88D)
      c->unported |= 4;
      if (c->h) battleAiTraceUnknown(c->h, "evalop", (uint8_t)op);
      return 0;
  }
}
// C1/8C3E -- the commit.
void aiCommit(BtAi* c) {
  uint8_t* s = c->s;
  int k = s[0xB252], y, p, a;
  s[0xB242 + k] = s[0xB239];                                      // 8C43-8C46
  if (s[0xB1CF] == 0x80) return;                                  // 8C49-8C50: the first of two conditions
  if (c->sweep) { c->stopped = 1; return; }                       // --sweepaieval grades the walk up to here
  p = aiW(s, 0xB1D2);
  do p = (p + 1) & 0xFFFF; while (aiCC(c, p) != 0xFE);            // 8C53-8C5D: the condition area's end
  aiWs(s, 0xB273, (p + 1) & 0xFFFF);                              // 8C5F-8C60: the section's first entry
  y = (k << 1) & 0xFF;
  if (s[0xB2C0]) {                                                // 8C64 BNE -> 8CD6 (the reactive walk)
    aiWs(s, 0xB1D2, aiW(s, 0xB273)); a = aiCC(c, aiW(s, 0xB273));
    goto e0;
  }
  if (s[0xB263 + k] != s[0xB26B + k]) goto b2;                    // 8C6D-8C73: another section than last time
  if (aiCC(c, aiW(s, 0xB273)) == 0x04) aiWs(s, 0xB1D4 + y, aiW(s, 0xB273));   // 8C7A-8C88
 c9d:
  p = aiW(s, 0xB1D4 + y);                                         // 8C9D-8CA5
  aiWs(s, 0xB1E4 + y, p); aiWs(s, 0xB1D2, p);
  a = aiCC(c, p);
  if (!(a & 0x80)) goto e0;                                       // 8CAC BPL
 b2:
  k = s[0xB252]; y = (k << 1) & 0xFF;
  s[0xB26B + k] = s[0xB263 + k];                                  // 8CB8-8CBB
  p = aiW(s, 0xB273);
  aiWs(s, 0xB1D4 + y, p); aiWs(s, 0xB1E4 + y, p); aiWs(s, 0xB1D2, p);   // 8CC0-8CC9
  a = aiCC(c, p);
 e0:
  s[0xAEE3] = (uint8_t)a;                                         // 8CE0
  if (a & 0x80) return;                                           // 8CE3 BMI -> 8CF8
  if (aiEvalOp(c, a)) {                                           // op 04 -> C1/8C90
    k = s[0xB252]; y = (k << 1) & 0xFF;
    aiWs(s, 0xB1D4 + y, aiW(s, 0xB273));
    goto c9d;
  }
  if (s[0xB252] < 8) s[0xB2B6 + s[0xB252]] = 1;                    // 8CEA-8CF5
}
// C1/AFD2 -- the walk, A = the enemy id.
static void aiWalk(BtAi* c, int id) {
  uint8_t* s = c->s;
  int t = ROM_AI_PTR_TABLE + ((id << 1) & 0xFFFF);                  // AFD2 REP #20 / ASL A / TAX
  int x = CtRomByte(c->rom, 0x400000L, (long)(t)) | (CtRomByte(c->rom, 0x400000L, (long)(t + 1)) << 8), p;
  aiWs(s, 0xB1D2, x); aiWs(s, 0xB1D0, x);                          // AFDA / AFDE
  aiWs(s, 0x0A, 0);                                                // AFE1 TDC / STA $0A (sixteen bits)
  for (int guard = 0; guard < 0x400; guard++) {
    s[0xAF24] = 0;                                                  // AFE6
    if (aiCC(c, x + 4) != 0xFE) s[0xB1CF] = 1;                      // AFE9-AFF3
    aiB4AA(c);                                                      // AFF6
    p = aiW(s, 0xB1D2);
    s[0xB239] = aiCC(c, p);                                         // AFFD-B001
    aiCond(c, s[0xB239]);                                           // B006 JSR ($B80D,X)
    if (c->stopped) return;
    if (s[0xB1CF]) {                                                // B009-B021: the second condition
      p = (aiW(s, 0xB1D0) + 4) & 0xFFFF; aiWs(s, 0xB1D2, p);
      s[0xB239] = aiCC(c, p);
      aiCond(c, s[0xB239]);
      if (c->stopped) return;
    }
    int k = s[0xB252];
    s[0xB24A + k] = s[0xAF24];                                      // B025-B02C
    if (s[0xAF24] == 2) s[0xB2B6 + k] = 0;                          // B02F-B035
    if (s[0xAF24] == 0) break;                                      // B038 -> B08B
    s[0xB242 + k] = 0xFF;                                           // B03D-B044
    if (s[0xAF24] != 2) {                                           // B047-B05D
      s[0xB1CF] = 0;
      p = aiW(s, 0xB1D2);
      do p = (p + 1) & 0xFFFF; while (aiCC(c, p) != 0xFE);
      aiWs(s, 0xB1D2, p);
    }
    s[0xB2C0] = 0;                                                  // B060
    p = aiW(s, 0xB1D2);
    do p = (p + 1) & 0xFFFF; while (aiCC(c, p) != 0xFE);           // B063-B06D: the entries' end
    p = (p + 1) & 0xFFFF; aiWs(s, 0xB1D2, p);                       // B06F-B070
    if (aiCC(c, p) == 0xFF) break;                                  // B073-B079: block 1's end
    aiWs(s, 0xB1D0, p);                                             // B07B
    s[0xB263 + k]++;                                                // B082
    x = p;                                                          // B085 LDX $B1D2 / JMP C1/AFE6
  }
  s[0xB263 + s[0xB252]] = 0;                                        // B08B-B08F
}
// C1/8C09 -- every enemy slot not yet evaluated ($B2B6,X = 0) that is present ($AF02,X != FF or $AF15,X bit 7).
// Run at the boot (C1/80E8) and by C1/881C at the end of a turn's pass: an enemy whose last walk committed nothing
// ($AF24 = 2, or no section held) is walked again there, with its draws.
static void aiEvalAll(BtAi* c) {
  uint8_t* s = c->s;
  s[0xB252] = 0;                                                    // 8C09 STZ $B252
  do {
    s[0xB1CF] = 0;                                                  // 8C0C TDC / STA $B1CF
    int k = s[0xB252];
    s[0xB24A + k] = 0; s[0xB263 + k] = 0;                           // 8C14 / 8C17
    if (((s[0xAF15 + k] & 0x80) || s[0xAF02 + k] != 0xFF) && s[0xB2B6 + k] == 0)
      aiWalk(c, s[0xAF02 + k]);                                     // 8C2D-8C30
    s[0xB252]++;                                                    // 8C33
  } while (s[0xB252] < 8);                                          // 8C36-8C3B
}
void battleAiEvalAll(CtBattleHost* h) {
  const uint8_t* rom = CtBattleRom(NULL);
  if (!rom) return;
  BtAi c = { h, h->mem, rom, 0, 0, 0 };
  aiEvalAll(&c);
}
// --sweepaieval's entry: C1/AFD2 on `mem` with $B252 already set. Returns 1 when it stopped at the first commit that
// commits (C1/8C53), 0 when the walk returned, -1 when it met an unported handler or resolver (flags in *unported).
int CtBattleAiWalkSweep(uint8_t* mem, const uint8_t* rom, int id, int* unported) {
  BtAi c = { NULL, mem, rom, 1, 0, 0 };
  aiWalk(&c, id);
  if (unported) *unported = c.unported;
  return c.unported ? -1 : (c.stopped ? 1 : 0);
}
// ...one condition handler alone (JSR ($B80D,X) with the cursor $B1D2 already on its op byte), same contract.
int CtBattleAiCondSweep(uint8_t* mem, const uint8_t* rom, int op, int* unported) {
  BtAi c = { NULL, mem, rom, 1, 0, 0 };
  aiCond(&c, op);
  if (unported) *unported = c.unported;
  return c.unported ? -1 : (c.stopped ? 1 : 0);
}
// ...the walk and one condition handler run whole, as the cartridge runs them: the commit a condition reaches (its
// `JSR C1/8C3E`) runs to its end and the call returns -- no stop at C1/8C53. The routine-level shadow's entry points
// (ct_shadow.c): it grades the calls the cartridge makes, which return. 0 = returned, -1 = met something unported.
int CtBattleAiWalkWhole(uint8_t* mem, const uint8_t* rom, int id, int* unported) {
  BtAi c = { NULL, mem, rom, 0, 0, 0 };
  aiWalk(&c, id);
  if (unported) *unported = c.unported;
  return c.unported ? -1 : 0;
}
int CtBattleAiCondWhole(uint8_t* mem, const uint8_t* rom, int op, int* unported) {
  BtAi c = { NULL, mem, rom, 0, 0, 0 };
  aiCond(&c, op);
  if (unported) *unported = c.unported;
  return c.unported ? -1 : 0;
}
// ...C1/8C3E whole, with its eval handlers, from a condition handler's JSR (no host: the mover's state is not armed,
// its WRAM is). 0 = returned, -1 = an unported resolver or eval handler.
int CtBattleAiCommitSweep(uint8_t* mem, const uint8_t* rom, int* unported) {
  BtAi c = { NULL, mem, rom, 0, 0, 0 };
  aiCommit(&c);
  if (unported) *unported = c.unported;
  return c.unported ? -1 : 0;
}
// ...C1/AC14 alone (the cursor $B1D2 one byte before the targeting value), same contract: 0 = returned, -1 = unported.
int CtBattleAiAC14Sweep(uint8_t* mem, const uint8_t* rom, int* unported) {
  BtAi c = { NULL, mem, rom, 0, 0, 0 };
  aiAC14(&c);
  if (unported) *unported = c.unported;
  return c.unported ? -1 : 0;
}
static void aiTurnOp(BtAi* c, int op);                            // C1/B88D (with the turn, below)
// ...one turn handler, C1/B88D[op], from C1/8D88's JSR (the entry state battleAiTurn sets up). 0 = returned, 1 = returned
// past a stubbed JSR C1/C1DD (02 / 12 / 15: the victims are not this sweep's; its outputs stand as seeded), -1 =
// unported; *msg = a JSL CD/0033's A or 0.
int CtBattleAiTurnSweep(uint8_t* mem, const uint8_t* rom, int op, const uint8_t* c1dd, int* unported, int* msg) {
  BtAi c = { NULL, mem, rom, 0, 0, 0, 0, c1dd };
  aiTurnOp(&c, op);
  if (unported) *unported = c.unported;
  if (msg) *msg = c.msg;
  return c.unported ? -1 : (c.stopped ? 1 : 0);
}

// The turn (C1/8CF9 with $B2C0 = 0, from handler 12's C1/84D6). One entry per turn:
//   * no section chosen yet ($B26B = FF, C1/8D34) -> nothing;
//   * $B1D4 != $B1E4, a pointer the eval did not commit (C1/8D6B) -> step over it, no action (C1/8D70 -> 8E4A);
//   * else $AEE3 = the op (C1/8D7E) and its turn handler (C1/8D88 JSR ($B88D,X), aiTurnOp above -- every op of the
//     table but 05, battle_ai_interp.md sec. 23) decides through $B3B8: 0 -> the action (C1/8DA4); 1 -> C1/AC57 at once
//     on the handler's own header (07's arrival, 09, 0A, 10, 16); else the step alone -- held by CD/0295's box when the
//     handler posted a message (0B-0D 0F 11 14); and $AF24 != 0 -> no action, no step (07's miss, C1/C1DD's $AF23).
//     An action runs synchronously inside the turn (C1/8E47 JSR C1/AC57) and the pointer steps over its entry when
//     it returns -- at the span's end, battleSpanEndArm.
//   * C1/8E78-8E7D: $B2B6 = 0, so C1/881C's eval runs for this enemy.
// The turn draws no target (the eval's stands); its only draws are the damage pipeline's (C1/DC94, C1/E2CA,
// C1/E4AE). A tech's co-targets +3 / +4 do resolve here, through C1/AC14.
// Not ported: C1/8E23-8E45's gates (no target / actor status: no action, no step); 05 (C1/9B48).
// Returns the op of an action (01/02, BT_AI_ACT_HDR) with *tgt, else 0.
// FD/AB01 (op 01's C1/9A25) / FD/AAD2 (op 02's C1/9B1C): the action record's header, `$B2C3 = $B18C * 11`, then
// `$B18E = record+1`, `$B18F = $B18C`, `$B190 = record+2` (the element the extra effect C1/EF39 reads), `STZ $B191` --
// over CC/88CA (an enemy attack) or CC/6FCA (an enemy tech).
static void battleAiRecordHeader(uint8_t* s, const uint8_t* rom, int cls2, int act) {
  unsigned rec = (cls2 ? ROM_CLS2_ACT_REC : ROM_ENEMY_ACT_REC) + (unsigned)act * 11;
  s[0xB2C3] = (uint8_t)(act * 11); s[0xB2C4] = (uint8_t)((act * 11) >> 8);   // AAD6-AAE3 / AB05-AB12
  s[0xB18E] = CtRomByte(rom, 0x400000L, (long)(rec + 1)); s[0xB18F] = (uint8_t)act;                          // AAE9-AAF3 / AB18-AB22
  s[0xB190] = CtRomByte(rom, 0x400000L, (long)(rec + 2)); s[0xB191] = 0;                                     // AAF6-AAFD / AB25-AB2C
}
// C1/C1DD for an enemy attacker ($B18B >= 3), run by op 02's decode at C1/9AEB -- the tech's victims from its group,
// CC/86C9[$B18C * 2] (and the area byte CC/86CA[..], $0C), into $AD8E / $AD8D. The head: C1/CB93 on $B18C (the PC tech
// table's participants, read with the enemy's id as it is) and the attacker's gates -- +1D bit 7 (unless $AEB0,Y),
// +1E & 86, +1F & 18, (+21|+26) & 80 -> `$AF23 = 1` (C1/C72B): op 02 then takes C1/9B3B (`$AF24 = 2`, no name).
// The groups an enemy's table holds (00, 01, 02, 07, 08, and 0B/11/32 with $0C = 08):
//   08 (C1/C437 -> C1/C38F)   every PC whose $AEFF is not FF, in seat order ($3A = 1)
//   01 (C1/C37B -> C1/C44B)   every enemy (3..A) whose $AEFF is not FF ($3A = 1)
//   04 (C1/C3B8)              the three seats, whatever $AEFF holds ($3A = 5)
//   00 05 06 (C1/C348)        $B2AE through C1/C8F7, alive (+1D bit 7 clear) or C1/C72B; one ($3A = 0)
//   03 (C1/C3DD)              the same, but fallen or C1/C72B ($3A = 5)
//   07 (C1/C423 -> C1/C8A8)   no PC left -> C1/C72B; $B2AE's $AEFF FF -> a PC at random (`LDA #03 / JSR C1/AF22` until
//                             present) into $B2AE / $AD8E, $AD8D = 1 ($3A = 0)
//   anything else             the decode's one ($3A = 0)
// then C1/C55F: $3A 0 or 2 -> `$AD8E = C1/C8F7($B2AE)`; and $0C != 0 -> the area pass (C1/C586: CC/2AB0[$0C]).
// C1/25A3 -- C1/1FDD's routine 0 (and 4): the band. The victims are the combatants of one side inside a strip that runs
// from the attacker ($9605) toward the target ($9606), its half-width $AE = $9607 * 8 px:
//   $DB = C1/0222's bearing from the target to the attacker; C1/01F9 (scale $AE) at $DB, $DB+C0, $DB+80, $DB+40;
//   P1 = the attacker + (s($DB), s($DB+C0)); P2 = (the attacker, $9608 = 0 | the target, else) + (s($DB+80), s($DB+40));
//   the window at P1 is [$DB, $DB+40] and at P2 [$DB+C0, $DB] ($9608 = 0) or [$DB+80, $DB+C0] -- a candidate's bearing
//   from each point must lie in its window ($8C / $8D: the window wraps past 00 when its low end is >= C0).
// Candidates ($9604 != 0: the PCs 0..2, else the enemies 3..A) pass $96F5 (present), $9FF7 bit 7 clear, $A0A8 = 0,
// $A09B = 0, and are not the target; they go to $99C1.. in seat order (C1/27D9 FF-fills $99C0/$A62D first). C1/27AD then
// puts the target in $99C0 when it is on that side, and C1/27C5 closes the hole when it is not.
static int battleFootX(CtBattleHost* h, int c) { return h->mvInited ? (BT_LIVEX(h, c) & 0xFF) : h->mem[0x1D0C + c]; }
static int battleFootY(CtBattleHost* h, int c) { return h->mvInited ? (BT_LIVEY(h, c) & 0xFF) : h->mem[0x1D23 + c]; }
void battleAreaBand25A3(CtBattleHost* h) {
  uint8_t* s = h->mem;
  int sc = (s[0x9607] << 3) & 0xFF;                                     // 25A3-25A9 $AE
  int a = s[0x9605], t = s[0x9606];
  int d3 = battleFootX(h, a), d4 = battleFootY(h, a), d5 = battleFootX(h, t), d6 = battleFootY(h, t);   // 25AB-25C5
  int db = battleAtan2(d3, d4, d5, d6);                                 // 25C7 JSR C1/0222
  int p80 = battleTrigMul(db, sc), p81 = battleTrigMul((db + 0xC0) & 0xFF, sc);    // 25CA-25D7
  int p82 = battleTrigMul((db + 0x80) & 0xFF, sc), p83 = battleTrigMul((db + 0x40) & 0xFF, sc);   // 25D9-25EB
  p80 = (d3 + p80) & 0xFF; p81 = (d4 + p81) & 0xFF;                     // 25ED-25F9
  int w84 = db, w86 = (db + 0x40) & 0xFF, w88, w8A;                     // 25FB-2604
  if (!s[0x9608]) { p82 = (d3 + p82) & 0xFF; p83 = (d4 + p83) & 0xFF; w88 = (db + 0xC0) & 0xFF; w8A = db; }   // 260B-2625
  else            { p82 = (d5 + p82) & 0xFF; p83 = (d6 + p83) & 0xFF; w88 = (db + 0x80) & 0xFF; w8A = (db + 0xC0) & 0xFF; }
  int wrap1 = w84 >= 0xC0, wrap2 = w88 >= 0xC0;                         // 2643-2655 $8C / $8D
  for (int i = 0; i < 12; i++) { s[0x99C0 + i] = 0xFF; s[0xA62D + i] = 0xFF; }   // 2657 JSR C1/27D9
  int lo = 3, hi = 0x0B;                                                // 265A-266D
  if (s[0x9604]) { lo = 0; hi = 3; }
  int y = 0;
  for (int x = lo; x < hi; x++) {                                       // 2677-26FB
    if (!s[0x96F5 + x] || (s[0x9FF7 + x] & 0x80) || s[0xA0A8 + x] || s[0xA09B + x] || x == t) continue;
    int cx = battleFootX(h, x), cy = battleFootY(h, x);
    int b = battleAtan2(p80, p81, cx, cy);                              // 2691-26A3
    if (!wrap1 ? (b < w84 || w86 < b) : (w86 < b && b < w84)) continue; // 26A6-26C2
    b = battleAtan2(p82, p83, cx, cy);                                  // 26C4-26CC
    if (!wrap2 ? (b < w88 || w8A < b) : (w8A < b && b < w88)) continue; // 26CF-26EB
    s[0x99C1 + y++] = (uint8_t)x;                                       // 26ED-26F2
  }
  if (s[0x9604] ? (t < 3) : (t >= 3)) s[0x99C0] = (uint8_t)t;          // C1/27AD
  if (s[0x99C0] & 0x80)                                                 // C1/27C5
    for (int x = 0; x < 0x0B; x++) s[0x99C0 + x] = s[0x99C1 + x];
}
// C1/2701 -- C1/1FDD's routines 1 and 2: the radius. The victims are the combatants of one side whose feet, each scaled
// >>4 (C1/011A), lie within the radius of the centre $9605's: CC/FB6F[|dx|] + CC/FB6F[|dy|] (the squares, an 8-bit ADC
// that wraps) <= $9607 (C1/2784-279C). Candidates ($9604 != 0: the PCs 0..2, else the enemies 3..A) pass the band's own
// gates and are not the centre; they go to $99C1.. in seat order after C1/27D9's FF-fill, C1/27AD puts the centre in
// $99C0 when it is on that side and C1/27C5 closes the hole when it is not -- the band's tail (C1/25A3 jumps to it).
void battleAreaRadius2701(CtBattleHost* h) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  int t = s[0x9605];
  int cx = battleFootX(h, t) >> 4, cy = battleFootY(h, t) >> 4;          // 2701-2715 $80 / $82
  for (int i = 0; i < 12; i++) { s[0x99C0 + i] = 0xFF; s[0xA62D + i] = 0xFF; }   // 2717 JSR C1/27D9
  int lo = 3, hi = 0x0B;                                                // 271A-272D $8E / $90
  if (s[0x9604]) { lo = 0; hi = 3; }
  int y = 0;
  for (int x = lo; x < hi; x++) {                                       // 2737-27AB
    if (!s[0x96F5 + x] || (s[0x9FF7 + x] & 0x80) || s[0xA0A8 + x] || s[0xA09B + x] || x == t) continue;
    int dx = (battleFootX(h, x) >> 4) - cx, dy = (battleFootY(h, x) >> 4) - cy;   // 2751-277F
    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    int sq = rom ? ((CtRomByte(rom, 0x400000L, (long)(0x0CFB6F + dx)) + CtRomByte(rom, 0x400000L, (long)(0x0CFB6F + dy))) & 0xFF) : dx * dx + dy * dy;   // 2784-2795
    if (sq <= s[0x9607]) s[0x99C1 + y++] = (uint8_t)x;                  // 2797-27A4
  }
  if (s[0x9604] ? (t < 3) : (t >= 3)) s[0x99C0] = (uint8_t)t;          // C1/27AD
  if (s[0x99C0] & 0x80)                                                 // C1/27C5
    for (int x = 0; x < 0x0B; x++) s[0x99C0 + x] = s[0x99C1 + x];
}
// The sweep's entry point (ct.exe --sweepband25a3): the band on a bare $7E image, the feet read from $1D0C / $1D23.
void CtBattleAreaBandMem(uint8_t* mem) {
  static CtBattleHost h;
  memset(&h, 0, sizeof h);
  h.mem = mem;
  battleAreaBand25A3(&h);
}
// C1/C586-C730 -- the area pass of C1/C1DD (battle_ai_interp.md sec. 24), for an enemy attacker ($0C = CC/86CA[$B18C * 2],
// the tech's area byte). The
// record CC/2AB0[$0C] (bank CC) is a count and 3-byte entries `$3D, $04, $08 | $0E << 7`; for each, C1/C95C[$04 & 7F]
// stages $9604-$9608 and $04 bit 7 picks C1/2986 ($986E = $3D, the position machine: no list) or C1/1FDD ($99CC = $3D,
// the shape), whose list $99C0 is copied over $AD8E / $AECC (an enemy whose $AF12 bit 7 is set left out), the count of
// the non-FF entries into $AECB / $AD8D. C1/C74C staged, for an enemy: $06 = $B2AE, $0C = $B18B ($0A = 1, C1/C27B).
// Then C659-C72B by $3A: no list at all ($99C0/$99C1 both FF, $3A != 4) -> C1/C72B; $3A = 4 appends $B2AE; unless $3A = 5
// the absent combatants ($AEFF FF) are squeezed out; $AD8D = the index of the first FF (none -> C1/C72B).
// Every enemy tech with an area byte has 08: CC/2B30 = `01 / 00 06 02` -- C1/C813 ($9604 = $0A, $9605 = $0C, $9606 = $06,
// $9607 = 02, $9608 = 0) and C1/1FDD routine 0, the band C1/25A3.
// A PC's tech takes the same pass (C1/C1DD's PC arm C23E-C257: `STZ $0A` -- the band's candidates are the enemies -- and
// $0C = CC/1ACC[id * 2], the whole byte). C1/C74C stages $00 = participant 0's seat (`LDA $B2EA / TAX / LDA $B1BE,X`),
// $06 = $B2AE, $0C = $B18B. Lucca's Flame Toss (11, group 0C, area 05) is CC/2B24 = `01 / 00 00 82`: C1/C78D ($9605 = $00,
// the caster, `$9608 = 1`) and the band; Slash (02, area 01) is `01 / 00 00 02`. ct.exe --sweepband25a3 checks the band.
// pcAtk < 0: an enemy's tech; else the PC caster's seat and pcTgt the target. Not ported: other shapes (traced,
// nothing written). Returns 0 for C1/C72B, 2 when a shape is not ported (the caller keeps its list), else 1.
// C1/2332 -- C1/1FDD's routine 6: the row. The victims are the combatants of one side whose feet's y ($1D23) lies within
// $20 of the centre $9605's (2338-234D: the bounds clamped to 00 / FF), not the centre itself; they go to $99C1.. in seat
// order after C1/27D9's FF-fill ($9604 != 0: the PCs 0..2, else the enemies 3..A, under the band's gates) and the centre
// to $99C0 (239E-23A0), whichever side it is on. Area 0B (`06 01 ..`: the dual techs 47 Ayla+Crono and 64 Frog+Lucca).
static void battleAreaRow2332(CtBattleHost* h) {
  uint8_t* s = h->mem;
  int c = s[0x9605], cy = battleFootY(h, c);
  int lo = cy - 0x20 < 0 ? 0 : cy - 0x20, hi = cy + 0x20 > 0xFF ? 0xFF : cy + 0x20;   // 2338-234D $85 / $87
  for (int i = 0; i < 12; i++) { s[0x99C0 + i] = 0xFF; s[0xA62D + i] = 0xFF; }   // 234F JSR C1/27D9
  int x0 = 3, x1 = 0x0B;                                                // 2352-2365 $8E / $90
  if (s[0x9604]) { x0 = 0; x1 = 3; }
  int y = 0;
  for (int x = x0; x < x1; x++) {                                       // 2367-239C
    if (x == c || !s[0x96F5 + x] || (s[0x9FF7 + x] & 0x80) || s[0xA0A8 + x] || s[0xA09B + x]) continue;
    int fy = battleFootY(h, x);
    if (fy < lo || fy > hi) continue;                                   // 2383-238E
    s[0x99C1 + y++] = (uint8_t)x;                                       // 2390-2395
  }
  s[0x99C0] = (uint8_t)c;                                               // 239E-23A0
}
int battleAreaC586(CtBattleHost* h, int area, int v3A, int pcAtk, int pcTgt) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  int rec = CtRomByte(rom, 0x400000L, (long)(0x0C2AB0 + area * 2)) | (CtRomByte(rom, 0x400000L, (long)(0x0C2AB1 + area * 2)) << 8);   // C586-C58E $3B
  int cnt = CtRomByte(rom, 0x400000L, (long)(0x0C0000 + rec));                                        // C594 $14
  int r0A = 1, r0C = s[0xB18B], r06 = s[0xB2AE], r00 = -1, r02 = -1;    // C27B; C59A JSR C1/C74C (C782-C78A)
  if (pcAtk >= 0) { r0A = 0; r0C = r00 = pcAtk; r06 = pcTgt; r02 = s[0xAE97]; }   // C248 STZ $0A; C759-C76D $00, $02 (participant 1:
                                                                         //   battleTechCoActors, the same C1/C74C)
  for (int k = 0, off = 1; k < cnt; k++, off += 3) {                    // the shapes, before anything is written
    int e3D = CtRomByte(rom, 0x400000L, (long)(0x0C0000 + rec + off)), e04 = CtRomByte(rom, 0x400000L, (long)(0x0C0001 + rec + off)), fn = e04 & 0x7F;
    // C1/C813 / C1/C78D with the band (0 / 4), C1/C7A7 with the radius (1 / 2: area 03, `01 01 09`), and C1/C78D with
    // the radius around the caster (areas 02 `01 00 10` / 0A `01 00 19`: Area Bomb 1F, Tail Spin 2E, Black Hole 37 ..).
    // ...and C1/C7A7 with the row (6, C1/2332: area 0B `06 01 ..`), C1/C7E7 with the radius around participant 1 (area 06
    // `01 04 ..`: the dual tech 56 Lucca+Robo).
    int band = (e3D == 0 || e3D == 4), radius = (e3D == 1 || e3D == 2), row = (e3D == 6);
    if (!((fn == 6 && band) || (fn == 0 && r00 >= 0 && (band || radius)) || (fn == 1 && (radius || row)) ||
          (fn == 4 && r02 >= 0 && r02 < 0xFF && radius)) || (e04 & 0x80)) {
      if (getenv("CT_BATTLE_TRACE"))
        fprintf(stderr, "areafx f%d area %02X entry %d (%02X %02X): this shape is NOT PORTED -- the list kept\n",
                h->frames, area, k, e3D, e04);
      return 2;
    }
  }
  for (int k = 0, off = 1; k < cnt; k++, off += 3) {                    // C5A3-C656
    int e3D = CtRomByte(rom, 0x400000L, (long)(0x0C0000 + rec + off)), e04 = CtRomByte(rom, 0x400000L, (long)(0x0C0001 + rec + off)), e2 = CtRomByte(rom, 0x400000L, (long)(0x0C0002 + rec + off));
    int e08 = e2 & 0x7F, e0E = (e2 & 0x80) ? 1 : 0;
    int fn = e04 & 0x7F;
    s[0x9604] = (uint8_t)r0A; s[0x9607] = (uint8_t)e08;
    if (fn == 1) { s[0x9605] = (uint8_t)r06; s[0x9606] = 0; s[0x9608] = 0; }   // C1/C7A7: the target is the centre
    else if (fn == 4) { s[0x9605] = (uint8_t)r02; s[0x9606] = 0; s[0x9608] = 0; }   // C1/C7E7: participant 1 ($02)
    else { s[0x9605] = (uint8_t)(fn == 0 ? r00 : r0C); s[0x9606] = (uint8_t)r06; s[0x9608] = (uint8_t)e0E; }   // C78D / C813
    s[0x99CC] = (uint8_t)e3D;                                           // C741 STA $99CC
    if (e3D == 1 || e3D == 2) battleAreaRadius2701(h);                  // C746 LDA #07 / JSR C1/0003 -> C1/1FDD[$99CC]:
    else if (e3D == 6) battleAreaRow2332(h);                            //   1, 2 the radius C1/2701; 6 the row C1/2332;
    else battleAreaBand25A3(h);                                         //   0, 4 the band C1/25A3
    int x = k * 0x0B, y = 0;                                            // C5FE-C60B $2C = $12 * 11 (C1/C90B)
    do {                                                                // C610-C638
      int v = s[0x99C0 + x];
      if (!(v >= 3 && v != 0xFF && (s[0xAF12 + v] & 0x80))) {
        s[0xAD8E + x] = (uint8_t)v; s[0xAECC + x] = (uint8_t)v;
        if (v != 0xFF) y++;
      }
      x++;
    } while (x < 0x0B);
    s[0xAECB] = (uint8_t)y; s[0xAD8D] = (uint8_t)y;                     // C63A-C63E
  }
  if (v3A != 4 && s[0x99C0] == 0xFF && s[0x99C1] == 0xFF) return 0;    // C659-C668 (an enemy: C66F -> C72B)
  if (v3A == 4) {                                                       // C6BC-C6D9
    for (int x = 0; x < 0x0B; x++)
      if (s[0xAD8E + x] == 0xFF) { s[0xAD8E + x] = s[0xB2AE]; s[0xAD8D]++; break; }
  }
  if (v3A != 5) {                                                       // C6E2-C70F: squeeze out the absent
    int x = 0, guard = 0;
    for (;;) {
      if (++guard > 0x100) {                                            // (two absent ids at [9]/[10] spin the ROM's loop;
        fprintf(stderr, "enemyfx: C1/C6E2's squeeze did not end -- stopped\n");   //  no record reaches it)
        break;
      }
      int v = s[0xAD8E + x], from;
      if (v == 0xFF) { x++; from = x; }
      else if (s[0xAEFF + v] == 0xFF) from = x;
      else { if (++x >= 0x0B) break; continue; }
      if (from >= 0x0A) break;
      for (int yy = from; yy < 0x0A; yy++) s[0xAD8E + yy] = s[0xAD8F + yy];
    }
  }
  for (int x = 0; x < 0x0B; x++)                                        // C711-C726
    if (s[0xAD8E + x] == 0xFF) { s[0xAD8D] = (uint8_t)x; return 1; }
  return 0;                                                             // C723 -> C72B
}
static int battleEnemyVictimsC1DD(CtBattleHost* h, int atk) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  s[0xAF23] = 0;                                                  // C1DD-C1DE
  if (!rom) return 0;
  int act = s[0xB18C];
  battleTechParticipants(s, rom, act);                            // C1E1 JSR C1/CB93
  int x = (atk << 7) & 0xFFFF;
  int gated = 0;
  if (!(atk >= 3 && s[0xAEB0 + atk]) && (s[(0x5E4A + x) & 0xFFFF] & 0x80)) gated = 1;   // C1F6-C207
  if (s[(0x5E4B + x) & 0xFFFF] & 0x86) gated = 1;                 // C20A-C211
  if (s[(0x5E4C + x) & 0xFFFF] & 0x18) gated = 1;                 // C214-C21B
  if ((s[(0x5E4E + x) & 0xFFFF] | s[(0x5E53 + x) & 0xFFFF]) & 0x80) gated = 1;   // C21E-C228
  int grp = CtRomByte(rom, 0x400000L, (long)(0x0C86C9 + act * 2)), area = CtRomByte(rom, 0x400000L, (long)(0x0C86CA + act * 2));   // C27D-C287
  int n = s[0xAD8D], v3A = 0, fail = gated;
  if (!fail) {
    if (grp == 0x08 || grp == 0x01) {                             // C437 -> C38F (foes) / C37B -> C44B (own side)
      int lo = (grp == 0x08) ? 0 : 3, hi = (grp == 0x08) ? 3 : 0x0B, y = 0;
      for (int i = lo; i < hi; i++) if (s[0xAEFF + i] != 0xFF) s[0xAD8E + y++] = (uint8_t)i;
      if (!y) fail = 1; else { n = y; v3A = 1; }
    } else if (grp == 0x04) {                                     // C3B8
      for (int i = 0; i < 3; i++) s[0xAD8E + i] = (uint8_t)i;
      n = 3; v3A = 5;
    } else if (grp == 0x00 || grp == 0x05 || grp == 0x06 || grp == 0x03) {   // C348 / C3DD
      int tt = battleTargetRedirect(s, s[0xB2AE]);
      s[0xAD8E] = (uint8_t)tt;
      int dead = (tt != 0xFF) && (s[battleBlock(tt) + 0x1D] & 0x80);
      if (grp == 0x03 ? !dead : dead) fail = 1;
      n = 1; v3A = (grp == 0x03) ? 5 : 0;
    } else if (grp == 0x07 || (grp >= 0x0B && grp <= 0x0F) || grp == 0x12 || grp == 0x1A) {
      // C423 (07) / C506 (0B-0F, 12, 1A): JSR C1/C82D, an enemy attacker's arm C1/C8A8 -- no PC left -> C1/C72B; $B2AE's
      // $AEFF FF -> a PC at random (`LDA #03 / JSR C1/AF22` until present) into $B2AE / $AD8E, $AD8D = 1. Then $3A = 0
      // (07, C432) or 2 (the others, C511).
      if (s[0xAEFF] == 0xFF && s[0xAF00] == 0xFF && s[0xAF01] == 0xFF) fail = 1;   // C8A8-C8BD
      else if (s[0xAEFF + s[0xB2AE]] == 0xFF) {
        int r;
        do { r = battleRng(s, rom, 2); } while (s[0xAEFF + r] == 0xFF);   // C8CC-C8D9
        s[0xB2AE] = (uint8_t)r; s[0xAD8E] = (uint8_t)r; n = 1;
      }
      v3A = (grp == 0x07) ? 0 : 2;
    } else if (grp == 0x10 || grp == 0x11 || grp == 0x13 || grp == 0x14 || grp == 0x15 || grp == 0x1B) {
      v3A = 3;                                                    // C518-C536: the list as the decode left it
    } else if (grp == 0x0A) {
      v3A = 1;                                                    // C538-C540
    } else if (grp == 0x32) {                                     // C542-C55D
      s[0xAD8E] = (uint8_t)battleTargetRedirect(s, s[0xB2AE]); n = 1;
      v3A = 4;
    }
  }
  if (fail) { s[0xAF23] = 1; return 0; }                          // C1/C72B
  s[0xAD8D] = (uint8_t)n;
  if (v3A == 0 || v3A == 2) s[0xAD8E] = (uint8_t)battleTargetRedirect(s, s[0xB2AE]);   // C55F-C570
  s[0xAF23] = 0;                                                  // C57A STZ $12 / C57C STZ $AF23
  if (area && !battleAreaC586(h, area, v3A, -1, 0)) { s[0xAF23] = 1; return 0; }   // C57F LDA $0C / BNE -> C586
  n = s[0xAD8D];
  h->aiTurnTgtN = n < 1 ? 1 : (n > 8 ? 8 : n);
  for (int i = 0; i < h->aiTurnTgtN; i++) h->aiTurnTgtList[i] = s[0xAD8E + i];
  return n;
}
// =================================================================================================
// C1/8D88 JSR ($B88D,X) -- the turn handlers, C1/B88D[op] for ops 00-16, as the ROM runs them on WRAM
// (battle_ai_interp.md sec. 23; `ct --sweepaieval` phase 4 checks them). Entry state, C1/8D61-8D88: $B1D2 = the
// entry (C1/8D77 STX), B = 0 (C1/8D74 TDC), $AEC8 = the slot (C1/84D3,
// the scanner's, just before its JSR C1/8CF9), $B18B = the combatant (C1/8D07), $B252 = the slot (C1/8D01).
// A handler leaves its verdict in WRAM: $B3B8 = 0 -> C1/8DA4 (C1/ACF2, the target re-check, C1/D7C4 when $AEE3 = 02 else
// C1/D8D1, then C1/AC57), 1 -> C1/8E47 JSR C1/AC57 at once on the header the handler wrote itself, anything else -> the
// step alone (C1/8E4A); a non-zero $AF24 (C1/8D8B-8D90 -> 8E78) is no action and no step. c->msg is a JSL CD/0033's A
// (the message, or a tech's name: CD/0295's box, posted by the caller), which the sweep's ROM side stubs.
// Addresses below are bank $C1 unless marked; `+n` = the script byte n past the entry's op.

// C1/AC89 -- `CLC / LDA $AEC8 / JSR C1/AC89` at the end of an action's decode: the attacker's seat into $B18E, the class
// bits by $AEE3 (00: $B18F = 0; 01: $B18E |= 80, $B18F = 0, $AEEB = 4; 02: $B18E |= 40, $B18F = $0E), and `STA $10`.
static void aiAC89(uint8_t* s) {
  s[0xB18E] = (uint8_t)(((s[0xAEC8] + 3) & 0xFF) | s[0xB18E]);   // AC89 CLC / ADC #03 / ORA $B18E / STA $B18E
  s[0xB191] = 0;                                                  // AC92 STZ $B191
  int op = s[0xAEE3];
  if (op == 0x00) s[0xB18F] = 0;                                  // AC9C
  else if (op == 0x01) { s[0xB18E] |= 0x80; s[0xB18F] = 0; s[0xAEEB] = 0x04; }   // ACA5-ACB2
  else if (op == 0x02) { s[0xB18E] |= 0x40; s[0xB18F] = s[0x0E]; }              // ACBB-ACC5
  s[0x10] = s[0xB18E];                                            // ACC8 LDA $B18E / STA $10
}
// C1/ACCE -- $0E = $AEE5 mapped: 1, 2 -> 04; 3, 4 -> 0D; anything else stands.
static void aiACCE(uint8_t* s) {
  int e = s[0xAEE5];
  s[0x0E] = (uint8_t)((e == 1 || e == 2) ? 0x04 : (e == 3 || e == 4) ? 0x0D : e);
}
// C1/AD35 -- the other victims' bits: `$AE99 = OR of $8000 >> $AECC[k]` for k = count-1 .. 1 (the first entry is C1/AD09's),
// counting down in $02, shifting through $00 (16-bit DEC: it ends at 0). `carry` is the processor's carry on entry; the
// routine returns it as it leaves it (each LSR sets it: 0 for a seat 1-15 and FF, 1 for seat 16, untouched for seat 0).
int aiAD35(uint8_t* s, int carry) {
  s[0xAE99] = 0; s[0xAE9A] = 0;                                   // AD35 TDC / TAX / STX $AE99
  if (s[0xAECB] == 0) return carry;                               // AD3A LDA $AECB / BEQ ->AD67
  s[0x02] = s[0xAECB];                                            // AD3F STA $02
  unsigned w = 0;
  for (;;) {
    s[0x02]--;                                                    // AD41 DEC $02 / LDA $02 / BEQ ->AD67
    if (s[0x02] == 0) break;
    int seat = s[0xAECC + s[0x02]];                               // AD47 TAX / LDA $AECC,X / TAX / STX $00
    unsigned v = 0x8000;
    for (int k = 0; k < seat; k++) { carry = v & 1; v >>= 1; }    // AD53 LDX $00 / BEQ / LSR A / DEC $00 / BRA
    s[0x00] = 0; s[0x01] = 0;                                     //   (the count DECs to 0)
    w |= v;                                                       // AD5C ORA $AE99 / STA $AE99
    s[0xAE99] = (uint8_t)w; s[0xAE9A] = (uint8_t)(w >> 8);
  }
  return carry;
}
// FD/AB01 (an attack, CC/88CA) / FD/AAD2 (a tech, CC/6FCA) whole: `LDA $B18C / TAX / STX $28 / LDA #0B / TAX / STX $2A /
// JSL C1/FDBF` (C1/C90B, the multiply: $2C/$2E and the rotated $2A, whose bit 0 is the caller's carry) / `LDX $2C / STX
// $B2C3`, then the header bytes as battleAiRecordHeader writes them.
static void aiRecordHeaderRom(uint8_t* s, const uint8_t* rom, int cls2, int carry) {
  aiWs(s, 0x28, s[0xB18C]); aiWs(s, 0x2A, 0x0B);                  // B = 0 at both call sites (the decode's TDCs)
  battleMul16(s, carry);
  s[0xB2C3] = s[0x2C]; s[0xB2C4] = s[0x2D];
  battleAiRecordHeader(s, rom, cls2, s[0xB18C]);
}
// C1/A3D1 -- `($0E),Y` moved by $10, clamped: bit 7 of $10 set -> minus ($10 & 7F, stored back), a result that would go
// below 0 is 0 (`CMP $10 / BCS` then `SBC / BPL / TDC`); clear -> plus, a carry is FF.
static void aiA3D1(uint8_t* s, int y) {
  int a = s[0x10];
  long addr = ((long)aiW(s, 0x0E) + y) & 0x1FFFF;                 // DB = $7E: a carry runs into $7F
  if (a & 0x80) {
    a &= 0x7F; s[0x10] = (uint8_t)a;                              // A3D5 AND #7F / STA $10
    int v = s[addr];
    if (v >= a) v -= a;                                           // A3DB CMP $10 / BCS -> A3E7 SEC / SBC $10
    else { v = (v - a) & 0xFF; if (v & 0x80) v = 0; }             // A3DF SEC / SBC $10 / BPL / TDC
    s[addr] = (uint8_t)v;
  } else {
    int v = a + s[addr];                                          // A3EC CLC / ADC ($0E),Y / BCC
    s[addr] = (uint8_t)(v > 0xFF ? 0xFF : v);                     // A3F1 LDA #FF
  }
}
// The actor's block base, `TDC / LDA $B18B / ASL / TAX / REP #20 / LDA $FDA80B,X` (8-bit ASL).
static int aiActorBase(const BtAi* c) { return aiBase(c, (c->s[0xB18B] << 1) & 0xFF); }
// `LDX $B1D2 / LDA $CC00nn,X / TAX / STX $0E` (16-bit: $0F = B = 0) then `LDX $B1D2 / LDA $CC00mm,X` -> STA ($0E),Y or
// C1/A3D1 -- the block-byte stores of ops 11 / 12 / 14 / 15 / 16 (FD/A990), `n` pairs from +first.
static void aiBlockStores(BtAi* c, int y, int first, int n, int clamp) {
  uint8_t* s = c->s;
  for (int k = 0; k < n; k++) {
    int x = aiW(s, 0xB1D2);
    aiWs(s, 0x0E, aiCC(c, x + first + 2 * k));
    if (clamp) { s[0x10] = aiCC(c, x + first + 2 * k + 1); aiA3D1(s, y); }   // STA $10 / JSR C1/A3D1
    else s[(aiW(s, 0x0E) + y) & 0x1FFFF] = aiCC(c, x + first + 2 * k + 1);    // STA ($0E),Y
  }
}
// FD/B438 -- an enemy slot's block loaded from its record, CC/4700 + id * 23 (id = $AF0D,X, X = the slot; $02 = the slot,
// the caller's STX). Called by op 07's arrival (C1/9C30) and the revive loop (C1/9EDA, FD/AA2E).
//   TDC / TAY / STY $04 / LDA $AF0D,X / STA $04 / REP #20 / ASL x3 / STA $00 / ASL / ADC $00 / SBC $04 / TAX   X = id*23
//   LDA $02 / XBA / LSR / TAY                          Y = $02 * $80 (the block $5FAD,Y)
//   JSR FD/B4D6                                        the block's $80 bytes zeroed
//   +0 = id; +3/+5 = rec[0], +4/+6 = rec[1]; +$12 = rec[2] (stored twice); $00 = 0, +$1D/+$1E/+$1F = 0;
//   +$22..+$26 = rec[3..7] ($00 counting to 5); +$20 = +$25, +$21 = +$26; +$37..+$42 = rec[8..19] ($00 to $0C);
//   +$19..+$1B = rec[20..22] ($00 to 3)                RTL
// The direct page it leaves: $00 = 3 and $01 = (id * 8) >> 8 (the 16-bit STA $00), $04 = id, $05 = 0.
static void aiFDB438(uint8_t* s, const uint8_t* rom, int x) {
  int id = s[0xAF0D + x];
  aiWs(s, 0x04, 0); s[0x04] = (uint8_t)id;
  aiWs(s, 0x00, (id * 8) & 0xFFFF);
  unsigned r = ROM_ENEMY_STATS + (unsigned)id * 23;
  int y = ((aiW(s, 0x02) << 8 | aiW(s, 0x02) >> 8) & 0xFFFF) >> 1;   // LDA $02 / XBA / LSR
  long b = 0x5FAD + y;
  for (int k = 0; k < 0x80; k++) s[(b + k) & 0x1FFFF] = 0;        // FD/B4D6
  #define BLK(o) s[(b + (o)) & 0x1FFFF]
  BLK(0) = (uint8_t)id;
  BLK(3) = BLK(5) = CtRomByte(rom, 0x400000L, (long)(r + 0)); BLK(4) = BLK(6) = CtRomByte(rom, 0x400000L, (long)(r + 1));
  BLK(0x12) = CtRomByte(rom, 0x400000L, (long)(r + 2));
  s[0x00] = 0; BLK(0x1D) = BLK(0x1E) = BLK(0x1F) = 0;
  for (int k = 0; k < 5; k++) BLK(0x22 + k) = CtRomByte(rom, 0x400000L, (long)(r + 3 + k));
  s[0x00] = 5;
  BLK(0x20) = BLK(0x25); BLK(0x21) = BLK(0x26);
  for (int k = 0; k < 12; k++) BLK(0x37 + k) = CtRomByte(rom, 0x400000L, (long)(r + 8 + k));
  for (int k = 0; k < 3; k++) BLK(0x19 + k) = CtRomByte(rom, 0x400000L, (long)(r + 20 + k));
  s[0x00] = 3;
  #undef BLK
}
// C1/9E98-9F28 (op 10) = FD/A9EC-AA7A (op 16's FD/A990) -- the revive loop over the eight enemy slots: one whose formation id
// ($AF0D) is set, that is gone ($AF02 = FF) and not hidden ($AF15 bit 7) comes back -- its seat appended to $AECC by $0C,
// `$AF02 = $AF0D`, `$AFAE = $B15B` (its ATB reloaded), `$B26B = FF` (no section chosen), `$AE6D,X = X` (the slot, not the
// seat), `$AE85 = 0`, `STX $02` and FD/B438 (the block from its record), then the HP by the mode $0E: 1 -> max/2,
// 2 -> max/4, 3 -> 1 (16-bit). $10/$11 the slot, $0C/$0D the count (both 16-bit STX 0 at the start).
static void aiReviveLoop(BtAi* c) {
  uint8_t* s = c->s;
  aiWs(s, 0x10, 0); aiWs(s, 0x0C, 0);                             // TDC / TAX / STX $10 / STX $0C
  do {
    int x = aiW(s, 0x10);
    if (s[0xAF0D + x] != 0xFF && s[0xAF02 + x] == 0xFF && !(s[0xAF15 + x] & 0x80)) {
      s[0xAECC + aiW(s, 0x0C)] = (uint8_t)(x + 3);                // LDY $0C / TXA / CLC / ADC #03 / STA $AECC,Y
      s[0x0C]++;                                                  // INC $0C
      s[0xAF02 + x] = s[0xAF0D + x];
      s[0xAFAE + x] = s[0xB15B + x];
      s[0xB26B + x] = 0xFF;
      s[0xAE6D + x] = (uint8_t)x;
      s[0xAE85 + x] = 0;
      aiWs(s, 0x02, x);                                           // STX $02
      aiFDB438(s, c->rom, x);                                     // JSL FD/B438
      int b = 0x5FAD + ((aiW(s, 0x10) << 7) & 0xFFFF);            // REP / LDA $10 / XBA / LSR / TAX: X = slot * $80
      int mx = s[b + 5] | (s[b + 6] << 8), hp = -1;
      if (s[0x0E] == 1) hp = mx >> 1;                             // $5FB0,X = $5FB2,X >> 1
      else if (s[0x0E] == 2) hp = mx >> 2;
      else if (s[0x0E] == 3) hp = 1;
      if (hp >= 0) { s[b + 3] = (uint8_t)hp; s[b + 4] = (uint8_t)(hp >> 8); }
    }
    s[0x10]++;                                                    // INC $10 / LDA $10 / CMP #08 / BCS
  } while (s[0x10] < 8);
}
// The second and third targets of a tech (op 02 C1/9A7D-9AC6, ops 12/15 C1/A08C-A0D5 / A2D4-A31D): +3, then +4, each
// non-zero one through C1/AC14 (the cursor steps onto it) into $AE97 / $AE98 with $AECC kept in $10; a zero one steps the
// cursor past it.
static void aiTechCoTargets(BtAi* c) {
  uint8_t* s = c->s;
  s[0xAE97] = s[0xAE98] = 0xFF;
  for (int k = 0; k < 2; k++) {
    if (aiCC(c, aiW(s, 0xB1D2) + 1)) {
      s[0x10] = s[0xAECC];
      aiAC14(c);
      s[0xAE97 + k] = s[0xAECC];
      s[0xAECC] = s[0x10];
    } else aiAdd(s, 0xB1D2, 1);
  }
}
// The tail of op 02 / 12 / 15 from C1/C1DD's verdict on: the victims into $AECC, $B3B9, C1/AD09, C1/AD35, FD/AAD2, C1/AC89,
// C1/ACCE -- the carry into FD/AAD2's multiply is C1/9B0D's `CMP #03`, then C1/AD09's (count != 0: 1 on $AECC = FF or seat
// 16, else 0), then C1/AD35's.
static void aiTechTail(BtAi* c) {
  uint8_t* s = c->s;
  for (int k = 0; k < 0x0B; k++) s[0xAECC + k] = s[0xAD8E + k];   // TDC / TAX / LDA $AD8E,X / STA $AECC,X .. CPX #000B
  s[0xAECB] = s[0xAD8D];
  int carry = (s[0xAD8E] >= 3);                                   // LDA $AD8E / CMP #03 / BCS
  if (!carry) s[0xB3B9] = 1;
  if (s[0xAECB]) carry = (s[0xAECC] == 0xFF || s[0xAECC] == 0x10);
  battleTargetMask(s);                                            // JSR C1/AD09
  carry = aiAD35(s, carry);                                       // JSR C1/AD35
  aiRecordHeaderRom(s, c->rom, 1, carry);                         // JSL FD/AAD2
  aiAC89(s); aiACCE(s);                                           // CLC / LDA $AEC8 / JSR C1/AC89 / JSR C1/ACCE
}
static void aiTurnOp(BtAi* c, int op) {
  uint8_t* s = c->s;
  const uint8_t* rom = c->rom;
  int slot = s[0xAEC8], x, y;
  switch (op) {
    case 0x00:                                                    // C1/99B8: a move costs the turn
      s[0xB3B8] = 2; return;
    case 0x01: {                                                  // C1/99BE: the attack
      s[0xB18C] = 0;                                              // 99BE TDC / STA $B18C
      s[0xB1FC] |= 0x02;                                          // 99C2-99C7: one victim (C1/D357's loop stops)
      s[0xAD8E] = s[0xAECC] = s[0x5E15 + slot];                   // 99CA-99D4 the target the eval stored
      s[0xAD8D] = s[0xAECB] = 1;
      if (s[0xAD8E] < 3) s[0xB3B9] = 1;                           // 99DF-99E8
      battleTargetMask(s);                                        // 99EB JSR C1/AD09
      aiAdd(s, 0xB1D2, 1);
      s[0x0E] = s[0xAEE4] = aiCC(c, aiW(s, 0xB1D2));              // 99EE-99FB +1
      int carry = (s[0xAEE4] >= 1);                               // 99FE CMP #01
      if (s[0xAEE4] == 1) {                                       // 9A02-9A14: the id's own attack record, block +$1B
        s[0xB18C] = s[(0x5E48 + (((slot + 3) & 0xFF) << 7)) & 0xFFFF];
        carry = 0;                                                //   (the LSR of (slot + 3) << 8)
      }
      aiAdd(s, 0xB1D2, 1);
      s[0xAEE5] = aiCC(c, aiW(s, 0xB1D2));                        // 9A17-9A22 +2
      aiRecordHeaderRom(s, rom, 0, carry);                        // 9A25 JSL FD/AB01
      aiAC89(s); aiACCE(s);                                       // 9A29-9A30
      s[0xB3B8] = 0; return;
    }
    case 0x02: case 0x12: case 0x15: {                            // C1/9A3D, C1/9FD2, C1/A20B: a tech
      if (op != 0x02) {
        x = aiW(s, 0xB1D2);
        aiWs(s, 0xB3C7, aiCC(c, x + 0x0F));                       // LDA $CC000F,X / TAX / STX $B3C7 (16-bit)
        aiBlockStores(c, aiActorBase(c), 5, 5, op == 0x15);       // the five block bytes +5..+E (15: C1/A3D1)
      }
      s[0xB1FC] &= (uint8_t)~0x02;                                // 9A3D-9A42 / A04C / A294
      aiAdd(s, 0xB1D2, 1);
      s[0x0E] = s[0xAEE4] = s[0xB18C] = aiCC(c, aiW(s, 0xB1D2));  // the tech, +1
      aiAdd(s, 0xB1D2, 1);                                        // +2 (the eval's target byte)
      s[0xAECC] = s[0xAD8E] = s[0xB16E + slot];                   // the target the eval stored -- for 12/15 the eval
      s[0xAD8D] = s[0xAECB] = 1;                                  //   handler (C1/99B4) stores none: what $B16E holds
      aiTechCoTargets(c);
      if (op == 0x02) {                                           // 9AC9-9AE2: an FF co-target stays FF
        s[0xB2EB] = (s[0xAE97] == 0xFF) ? 0xFF : s[0xAEFF + s[0xAE97]];
        s[0xB2EC] = (s[0xAE98] == 0xFF) ? 0xFF : s[0xAEFF + s[0xAE98]];
      } else {                                                    // A0D8-A0E9: no FF test ($AEFF + FF = $AFFE)
        s[0xB2EB] = s[0xAEFF + s[0xAE97]];
        s[0xB2EC] = s[0xAEFF + s[0xAE98]];
      }
      s[0xB2AE] = s[0xAECC];
      if (c->h) battleEnemyVictimsC1DD(c->h, slot + 3);           // 9AEB / A0F2 / A33A JSR C1/C1DD
      else {                                                      //   (the sweep stubs it on both sides: its $AF23,
        c->stopped = 1;                                           //   $AD8D and $AD8E list seeded, the tail graded)
        if (c->c1dd) { s[0xAF23] = c->c1dd[0]; s[0xAD8D] = c->c1dd[1]; for (int k = 0; k < 0x0B; k++) s[0xAD8E + k] = c->c1dd[2 + k]; }
      }
      if (s[0xAF23]) { s[0xAF24] = 2; s[0xB3B8] = 0; return; }    // 9B3B / A143 / A38B: no action, no step
      if (op != 0x02) s[0xAEE3] = 0x02;                           // A0FD / A345
      aiTechTail(c);
      c->msg = (op == 0x02) ? aiCC(c, aiW(s, 0xB1D2) + 1) : s[0xB3C7];   // 9B2A LDA $CC0001,X / A136 LDA $B3C7
      s[0xB3B8] = 0; return;
    }
    case 0x03: case 0x04: case 0x06: case 0x08: case 0x0E:        // C1/9B46 9B47 9B8C 9C6E 9E62: RTS -- $B3B8 as it is
      return;
    case 0x05:                                                    // C1/9B48: the entries after it run through the
      c->unported |= 8; return;                                   //   commit's tail (JSR C1/8C63) -- no script has one
    case 0x07: {                                                  // C1/9B8D: transform into the enemy id +1
      x = aiW(s, 0xB1D2);
      s[0xAECC] = aiCC(c, x + 1); s[0xAEE4] = aiCC(c, x + 2); s[0x12] = aiCC(c, x + 3);   // 9B8E-9BA3
      s[0xAEE3] = 0x02;
      battleAiActionHeader(s);                                    // 9BAA JSR C1/ACF2
      int seat = -1;
      for (x = 3; x < 0x0B; x++) {                                // 9BAE-9BDE: a hidden seat of the formation with that id
        if (s[0xAECC] != s[0xAF0A + x]) continue;
        if (s[0xAECC] == s[0xAEFF + x]) continue;                 // 9BC2 CMP $AEFF,X / BEQ: already standing
        aiWs(s, 0x0E, x);                                         // 9BC7 STX $0E
        if (s[0xAE6D + x] != s[0x0E] && s[0xAE6D + x] != s[0xB18B]) continue;   // 9BC9-9BD3: never swapped, or with the actor
        if (s[0xAF12 + x] & 0x80) { seat = x; break; }            // 9BD5 LDA $AF12,X / BMI
      }
      if (seat < 0) s[0xAF24] = 2;                                // 9C5E: none -> no action, no step
      else {
        s[0xAF12 + seat] &= 0x7F;                                 // 9BE3-9BE8: it appears
        s[0xAEFF + seat] = s[0xAECC];                             // 9BEB-9BEE
        s[0xAECC] = (uint8_t)seat; s[0xAECB] = 1;                 // 9BF1-9BF7
        battleTargetMask(s);                                      // 9BFA JSR C1/AD09
        int a = s[0xB18B];
        s[0xAEFF + a] = 0xFF;                                     // 9BFD-9C03: the actor leaves
        int t = s[0xAE6D + seat]; s[0x0E] = (uint8_t)t;           // 9C06-9C17: the forwarding table swaps the two
        s[0xAE6D + seat] = s[0xAE6D + a]; s[0xAE6D + a] = (uint8_t)t;
        s[0xAF12 + a] |= 0x80;                                    // 9C1A-9C1F: and hides
        if (s[0x12]) {                                            // 9C22: +3 != 0 -> the arrival's block from its record
          aiWs(s, 0x02, (seat - 3) & 0xFF);                       // 9C26-9C2E TDC / LDA $AECC / SEC / SBC #03 / TAX / STX $02
          aiFDB438(s, rom, (seat - 3) & 0xFF);
        } else {                                                  // 9C36-9C59: +3 = 0 -> it takes the actor's curHP
          int ab = aiActorBase(c), nb = aiBase(c, (seat << 1) & 0xFF);
          s[nb + 3] = s[ab + 3]; s[nb + 4] = s[ab + 4];
        }
      }
      s[0xAEE3] = 0x05; s[0xB3B8] = 1; return;                    // 9C63-9C6A
    }
    case 0x09: {                                                  // C1/9C6F: leave (the actor falls, its animation +1)
      s[0xAEE4] = aiCC(c, aiW(s, 0xB1D2) + 1);
      s[0xAEE3] = 0x02;
      battleAiActionHeader(s);                                    // 9C84 JSR C1/ACF2
      int b = aiActorBase(c);
      s[b + 0x1D] |= 0x80;                                        // 9C97-9C9C
      s[0xAEFF + s[0xB18B]] = 0xFF;                               // 9C9F-9CA5
      s[0xAEE3] = 0x07; s[0xB3B8] = 1; return;                    // 9CA8-9CAF
    }
    case 0x0A: {                                                  // C1/9CB3: the actor dies, animation +1, message +2
      battleAiTargetClear(s);                                     // 9CB3 JSR C1/AC46
      x = aiW(s, 0xB1D2);
      s[0xAEE4] = aiCC(c, x + 1); s[0xB3C7] = aiCC(c, x + 2);
      s[0xAEE3] = 0x02;
      battleAiActionHeader(s);                                    // 9CD2 JSR C1/ACF2
      int b = aiActorBase(c);
      s[b + 3] = 0; s[b + 4] = 0;                                 // 9CE2 TDC / STA $0003,X (16-bit): curHP 0
      s[b + 0x1D] |= 0x80;                                        // 9CE8-9CED
      s[0xAEFF + s[0xB18B]] = 0xFF; s[0xAF0A + s[0xB18B]] = 0xFF; // 9CF0-9CF9
      s[0xAECC] = s[0xB18B]; s[0xAECB] = 1;                       // 9CFC-9D04
      c->msg = s[0xB3C7];                                         // 9D07-9D0E (before C1/AD09)
      battleTargetMask(s);                                        // 9D12 JSR C1/AD09
      s[0xB3B8] = 1; return;
    }
    case 0x0B: {                                                  // C1/9D1B: an actor block byte set (or ORed)
      x = aiW(s, 0xB1D2);
      aiWs(s, 0x0E, aiCC(c, x + 1)); aiWs(s, 0x10, aiCC(c, x + 2)); aiWs(s, 0x12, aiCC(c, x + 3));   // STX: 16-bit
      s[0xB3C7] = aiCC(c, x + 4);
      y = aiActorBase(c);
      long a = (aiW(s, 0x0E) + y) & 0x1FFFF;
      s[a] = s[0x12] ? (uint8_t)(s[a] | s[0x10]) : s[0x10];       // 9D53-9D5F
      c->msg = s[0xB3C7];
      s[0xB3B8] = 2; return;
    }
    case 0x0C: {                                                  // C1/9D72: an actor block byte moved (bit 7: down)
      x = aiW(s, 0xB1D2);
      aiWs(s, 0x0E, aiCC(c, x + 1)); aiWs(s, 0x10, aiCC(c, x + 2));
      s[0xB3C7] = aiCC(c, x + 3);
      int ix = ((s[0xB18B] << 7) + aiW(s, 0x0E)) & 0xFFFF;        // LDA $B18B / XBA / REP / LSR / CLC / ADC $0E / TAX
      int v = s[(0x5E2D + ix) & 0x1FFFF];
      if (s[0x10] & 0x80) {
        s[0x10] &= 0x7F;
        v = (v - s[0x10]) & 0xFF; if (v & 0x80) v = 0;            // SEC / SBC $10 / BPL / TDC -- the N flag, not a borrow
      } else {
        v = s[0x10] + v; if (v > 0xFF) v = 0xFF;                  // CLC / ADC / BCC / LDA #FF
      }
      s[(0x5E2D + ix) & 0x1FFFF] = (uint8_t)v;
      c->msg = s[0xB3C7];
      s[0xB3B8] = 2; return;
    }
    case 0x0D: {                                                  // C1/9DCE: one flag of +1, the first set bit from 80
      int f = aiCC(c, aiW(s, 0xB1D2) + 1);
      s[0x0E] = (uint8_t)f;
      int bx = (slot << 7) & 0xFFFF;                              // LDA $AEC8 / XBA / LSR: the slot's block, not +3
      if (f & 0x80) {}
      else if (f & 0x40) s[0xB320 + slot] = 0;                    // 9DE2-9DE9
      else if (f & 0x20) s[0x5E4A + bx] &= 0xFD;                  // 9DF2-9E03
      else if (f & 0x10) {}
      else if (f & 0x08) { s[0x96F1] = s[0x96F2] = s[0x96F3] = 0; }   // 9E12-9E18
      else if (f & 0x04) s[0xB320 + slot]++;                      // 9E21-9E2A
      else if (f & 0x02) s[0x5E4A + bx] |= 0x02;                  // 9E33-9E44
      c->msg = aiCC(c, aiW(s, 0xB1D2) + 2);                       // 9E4D-9E58
      s[0xB3B8] = 2; return;
    }
    case 0x0F:                                                    // C1/9E63: a message
      c->msg = aiCC(c, aiW(s, 0xB1D2) + 1);
      s[0xB3B8] = 2; return;
    case 0x10: case 0x16: {                                       // C1/9E78 / C1/A396: revive the fallen slots
      x = aiW(s, 0xB1D2);
      s[0x0E] = aiCC(c, x + 1);                                   // the HP mode
      aiWs(s, 0x12, aiCC(c, x + 2));                              // the animation (STX: 16-bit)
      s[0xB3C7] = aiCC(c, x + (op == 0x10 ? 3 : 0x0B));
      battleAiTargetClear(s);                                     // JSR C1/AC46
      if (op == 0x16) aiBlockStores(c, aiActorBase(c), 3, 4, 0);  // FD/A990-A9EA: the actor's four bytes +3..+A
      aiReviveLoop(c);
      s[0xAECB] = s[0x0C];                                        // 9F2B / FD/AA7F
      s[0xAE91] = s[0xB18B]; s[0xAE92] = 0x02; s[0xAE93] = s[0x12]; s[0xAE94] = 0;   // the header, written here
      battleTargetMask(s);                                        // JSR C1/AD09
      aiAD35(s, 0);                                               // JSR C1/AD35
      c->msg = s[0xB3C7];
      s[0xB3B8] = 1; return;
    }
    case 0x11: case 0x14: {                                       // C1/9F5A / C1/A188: four actor block bytes (14: clamped)
      x = aiW(s, 0xB1D2);
      if (op == 0x11) aiWs(s, 0xB3C7, aiCC(c, x + 9));            // LDA $CC0009,X / TAX / STX $B3C7 (16-bit)
      else s[0xB3C7] = aiCC(c, x + 9);                            // ... / STA $B3C7 (8-bit)
      aiBlockStores(c, aiActorBase(c), 1, 4, op == 0x14);
      c->msg = s[0xB3C7];
      s[0xB3B8] = 2; return;
    }
    case 0x13: {                                                  // C1/A14E: a target's $B158 (its ATB reload) moved
      aiAC14(c);                                                  // the target at +1
      s[0x0E] = aiCC(c, aiW(s, 0xB1D2) + 1);                      // +2
      aiWs(s, 0x2C, s[0x0E] & 0x7F);                              // AND #7F / TAX / STX $2C
      int t = s[0xAECC], v;
      if (s[0x0E] & 0x80) { v = (s[0xB158 + t] - s[0x2C]) & 0xFF; if (v & 0x80) v = 1; }   // SBC / BPL / LDA #01
      else { v = s[0x2C] + s[0xB158 + t]; if (v > 0xFF) v = 0xFF; }
      s[0xB158 + t] = (uint8_t)v;
      s[0xB3B8] = 2; return;
    }
    default:                                                      // past C1/B88D's 23 entries
      c->unported |= 8; return;
  }
}
int battleAiTurn(CtBattleHost* h, int slot, int* tgt) {
  uint8_t* s = h->mem; long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  *tgt = -1;
  h->aiTurnMsg = 0;                                                    // this turn's name, if its entry has one
  if (!rom || slot < 0 || slot >= 8) return 0;
  // C1/8CF9-8D24, the turn's head: `STA $AF24` (0), $B252 = the slot, $B18B = the combatant, $AE93-$AE96 and $AE99-$AE9B
  // := 0, $AE97 = $AE98 = FF -- on every turn, one that takes no action included.
  s[0xAEC8] = (uint8_t)slot;                                           // C1/84CE-84D3, the scanner's, before its JSR
  s[0xAF24] = 0; s[0xB252] = (uint8_t)slot; s[0xB18B] = (uint8_t)(slot + 3);
  s[0xAE93] = s[0xAE94] = s[0xAE95] = s[0xAE96] = 0;
  s[0xAE99] = s[0xAE9A] = s[0xAE9B] = 0;
  s[0xAE97] = s[0xAE98] = 0xFF;
  h->aiTurnHdr = 0;
  int act = 0;
  int ctr = s[0xB2C0] != 0;                                            // C1/8D28 LDA $B2C0 / BNE -> 8D4F: a counter's
  if (ctr || s[0xB26B + slot] != 0xFF) {                               // C1/8D34-8D3B   turn runs the block-2 entry
    int p = ctr ? aiW(s, 0xB273) : aiPtr(s, 0xB1D4, slot);             //   C1/8D4F LDX $B273 (no $B26B / $B1E4 test,
    long q = aiFlat(p);                                                //   and C1/8E4D skips the step)
    if (!ctr && p != aiPtr(s, 0xB1E4, slot)) {                         // C1/8D66-8D70
      battleAiAdvance(h, slot);
    } else if (q < romLen) {
      aiWs(s, 0xB1D2, p);                                              // C1/8D77 STX $B1D2
      uint8_t op = CtRomByte(rom, 0x400000L, (long)(q));
      s[0xAEE3] = op;                                                  // C1/8D7A-8D7E
      if (!(op & 0x80)) {                                              // C1/8D81 BPL
        BtAi c = { h, s, rom, 0, 0, 0, 0 };
        aiTurnOp(&c, op);                                              // C1/8D88 JSR ($B88D,X)
        int tr = getenv("CT_BATTLE_TRACE") != NULL;
        int rtsStale = (op == 0x03 || op == 0x04 || op == 0x06 || op == 0x08 || op == 0x0E) && s[0xB3B8] < 2;
        if ((c.unported & 8) || rtsStale) {
          // 05 (the entries after it through C1/8C63) and a bare-RTS handler left on a stale $B3B8 of 0 / 1 (an action
          // with a header no handler wrote): no script in bank $CC reaches either (sec. 23's census); traced and skipped.
          battleAiTraceUnknown(h, "turn", op);
          if (!ctr) battleAiAdvance(h, slot);
        } else if (s[0xAF24]) {                                        // C1/8D8B-8D90 -> 8E78: no action and no step --
          if (tr) fprintf(stderr, "battletrace f%d slot%d turn op%02X $AF24=%02X: no action, no step (C1/8D90)\n",   // 07 found
                          h->frames, slot, op, s[0xAF24]);             //   no one to become, a tech C1/C1DD dropped
        } else if (s[0xB3B8] == 0) {                                   // C1/8DA4: the action -- $AEE3 = 02 takes C1/D7C4
          act = (s[0xAEE3] == 0x02) ? 0x02 : 0x01;                     //   (a tech: 02, 12, 15), else C1/D8D1 (the attack)
          *tgt = s[0xAD8E];
          if (act == 0x01) { h->aiTurnTgtN = 1; h->aiTurnTgtList[0] = *tgt; }   // (a tech's list: battleEnemyVictimsC1DD)
          h->aiTurnMsg = c.msg;                                        //   the name box, before C1/4058 (C1/9B35, A13D, A385)
        } else if (s[0xB3B8] == 1) {                                   // C1/8E47 JSR C1/AC57 at once, on the header the
          act = BT_AI_ACT_HDR;                                         //   handler wrote (07 09 0A 10 16): no C1/8DA4
          *tgt = (s[0xAECC] < 11) ? s[0xAECC] : slot + 3;
          h->aiTurnMsg = c.msg; h->aiTurnHdr = 1;
          if (tr) fprintf(stderr, "battletrace f%d slot%d turn op%02X -> C1/AC57 on header %02X %02X %02X %02X (AEE3=%02X)\n",
                          h->frames, slot, op, s[0xAE91], s[0xAE92], s[0xAE93], s[0xAE94], s[0xAEE3]);
        } else if (c.msg) {                                            // the step alone, after CD/0295's box: the caller
          h->aiTurnMsg = c.msg; h->aiTurnAdv[slot] = !ctr;             //   holds the turn while the box runs (enMsgHold)
        } else {
          if (!ctr) battleAiAdvance(h, slot);                          // the step alone (C1/8E4A)
        }
      }
    }
  }
  s[0xB2B6 + slot] = 0;                                                // C1/8E7D
  return act;
}
// The counter's walk and turn, C1/8686-87FB, for one victim `v` (an enemy) of the action `by` ran, `k` its place in the
// list ($B315). C1/B488 puts $B1D2 on its block 2 (C1/B4AA's script swap first; past block 1's FF), $B273 = $B1D0 = it,
// `$B2D5 = $5E0D,X` (its move request, put back at the end, C1/87FE). Per section: `$B1CF = $AF24 = 0`, `$AEBB =
// $B16E,X`, `$B16E,X = $B3B7` (the eval's stored target: the one that hit it), `$B239` = the condition, `$B1CF = 1` when a
// second follows, `$B3CA = $B1D4[k * 2]` (the slot k's pointer, as the ROM indexes it), the condition handler(s) -- the
// walk's own (C1/B80D) -- and when one commits (`$AF24 = 0`; C1/8C3E's 8C64 arm puts $B1D2 on the entry, $B2C0 set):
// `$B16E,X = $B3B7`, C1/8CF9 (battleAiTurn's $B2C0 branch: the entry at $B273, no step), `$B1D4[k * 2] = $B3CA`, `$B24A[k]
// = $AF24`, $AF24 = 2 -> `$B2B6[k] = 0`. A section that failed (or a turn that took no action) moves on: past its
// conditions unless $AF24 = 2, past its entries; an FF ends the block; `$B263[k]++`, `$B16E,X = $AEBB`.
// Returns the turn's act (0 = no counter) and its target, as battleAiTurn does. (C1/B223's sweep after the turn and C1/B575
// at C1/8809 are the action's own tail here.)
int battleCounterTurn(CtBattleHost* h, int k, int v, int by, int* tgt) {
  uint8_t* s = h->mem; long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  *tgt = -1;
  if (!rom || v < 3 || v >= 11 || k < 0 || k > 7) return 0;
  int slot = v - 3;
  BtAi c = { h, s, rom, 0, 0, 0, 0 };
  s[0xB2C0] = 1;                                                       // the loop runs with it set (C1/864B); the port
                                                                       //   dispatches 4 frames on, after evals that clear it
  s[0xB252] = (uint8_t)slot; s[0xAEC8] = (uint8_t)slot;                // C1/86CB-86D2
  int id = s[0xAEFF + v];                                              // 86D5 (a fallen one's id: $AF0A, C1/86A5)
  if (id == 0xFF) id = s[0xAF0A + v];
  { int t = ROM_AI_PTR_TABLE + ((id << 1) & 0xFFFF);                   // C1/B488
    aiWs(s, 0xB1D2, CtRomByte(rom, 0x400000L, (long)(t)) | (CtRomByte(rom, 0x400000L, (long)(t + 1)) << 8));
    aiB4AA(&c);
    int p = aiW(s, 0xB1D2);
    for (int g = 0; g < 0x2000 && aiCC(&c, p) != 0xFF; g++) p = (p + 1) & 0xFFFF;
    aiWs(s, 0xB1D2, (p + 1) & 0xFFFF); }
  aiWs(s, 0xB273, aiW(s, 0xB1D2)); aiWs(s, 0xB1D0, aiW(s, 0xB1D2));   // 86DB-86E1
  s[0xB2D5] = s[0x5E0D + slot];                                        // 86E4-86EC
  int act = 0;
  for (int guard = 0; guard < 16; guard++) {
    s[0xB1CF] = 0; s[0xAF24] = 0;                                      // 8706-870A
    s[0xAEBB] = s[0xB16E + slot]; s[0xB16E + slot] = (uint8_t)by;      // 870D-871A
    int x = aiW(s, 0xB1D2);
    s[0xB239] = aiCC(&c, x); s[0xAF24] = 0;                            // 871E-8728
    if (aiCC(&c, x + 4) != 0xFE) s[0xB1CF] = 1;                        // 872B-8735
    int save = aiPtr(s, 0xB1D4, k);                                    // 8738-8743
    aiCond(&c, s[0xB239]);                                             // 8749 JSR ($B80D,X)
    if (s[0xB1CF]) {                                                   // 8751-8769
      x = (aiW(s, 0xB1D0) + 4) & 0xFFFF; aiWs(s, 0xB1D2, x);
      s[0xB239] = aiCC(&c, x);
      aiCond(&c, s[0xB239]);
    }
    if (!s[0xAF24]) {                                                  // 876C-87AB
      s[0xB16E + slot] = (uint8_t)by;
      int aec8 = s[0xAEC8];
      act = battleAiTurn(h, slot, tgt);                                // 8780 JSR C1/8CF9
      s[0xAEC8] = (uint8_t)aec8;
      aiPtrSet(s, 0xB1D4, k, save);                                    // 878A-8798
      s[0xB24A + k] = s[0xAF24];                                       // 879A-87A2
      if (s[0xAF24] == 2) s[0xB2B6 + k] = 0;                           // 87A5-87AB
    }
    if (!s[0xAF24]) break;                                             // 87AE-87B1 -> 87FE
    if (s[0xAF24] != 2) {                                              // 87B3-87C9
      s[0xB1CF] = 0;
      x = aiW(s, 0xB1D2);
      do x = (x + 1) & 0xFFFF; while (aiCC(&c, x) != 0xFE);
      aiWs(s, 0xB1D2, x);
    }
    x = aiW(s, 0xB1D2);                                                // 87CC-87D9
    do x = (x + 1) & 0xFFFF; while (aiCC(&c, x) != 0xFE);
    x = (x + 1) & 0xFFFF; aiWs(s, 0xB1D2, x);
    if (aiCC(&c, x) == 0xFF) { act = 0; break; }                       // 87DC-87E2
    aiWs(s, 0xB1D0, x);                                                // 87E4
    s[0xB263 + k]++;                                                   // 87E7-87EB
    s[0xB16E + slot] = s[0xAEBB];                                      // 87F1-87F8
  }
  s[0x5E0D + slot] = s[0xB2D5];                                        // 87FE-8806
  if (getenv("CT_BATTLE_TRACE"))
    fprintf(stderr, "counter f%d victim %d (k%d) by %d: act %02X tgt %d list n%d %d %d %d $AD8D=%02X $AE93=%02X\n", h->frames,
            v, k, by, act, *tgt, h->aiTurnTgtN, h->aiTurnTgtList[0], h->aiTurnTgtList[1], h->aiTurnTgtList[2], s[0xAD8D], s[0xAE93]);
  s[0xB2C0] = 0;                                                       // C1/881C -> 881F STZ $B2C0, after the loop
  return act;
}
