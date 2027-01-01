// battle_ai.c - the enemy AI interpreter.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include "rom_tables.h"
#include "ai_ops.h"
#include "battle_ram.h"
#include "romview.h"
#include "battle.h"
#include "battle_module.h"

// ============================================================================
// Enemy AI interpreter (battle_interp_verify.md T1, part 2 P2.A). Pointer table CC/8B08[id*2] -> two
// $FF-delimited blocks (block 1 autonomous, block 2 when hit) -> alternating $FE-delimited sections
// (4-byte condition list / action list); the first satisfied condition wins and a persistent per-section
// cursor walks its action list, advancing by FD/BA4A[op] (ROM_AI_ACTION_LEN). The cursor skips move-only ops
// (op 00 -> C1/9810 arms $5E0D/$5E15 movement) until it lands on a substantive op (01 attack, 02 tech,
// 0F message, 10 revive), which is this turn's action, then advances past it (wrapping at $FE). Not derived:
// leading op 0x0A (Hetake block 2, C1/9978 = RTS), traced and skipped in battleOpenAction. Every byte is read
// from the loaded ROM at interpret time.
long aiFlat(int ptr16) { return 0x0C0000L | (ptr16 & 0xFFFF); }   // a decoded pointer is a place in bank CC

void battleAiTraceUnknown(CtBattleHost* h, const char* what, uint8_t op) {
  static int on = -1; if (on < 0) { const char* t = getenv("CT_BATTLE_TRACE"); on = (t && *t) ? 1 : 0; }
  if (!on) return;
  fprintf(stderr, "battletrace f%d ai-unknown-%s op=%02X (unpinned for the four decoded scripts -- "
                  "safe skip, T1.A/mandate)\n", h->frames, what, op);
}
// =================================================================================================
// C1/B8BB's resolver family, the list form: these fill `$AECC[0..]` and put the count in `$AECB`. X is 16 bits in this
// block (`tools/romdis.py <addr> <len> 1 0`). battle_enemy_move_target.md sec. G.
//
// C1/AE70 -- the candidate filter of values 0A..10. `x` = the seat*2 the callers pass in X; the seat is in $AF1E, the
// selectors are $0A (a block offset) and $AF1F (a bit mask). Returns the accumulator's low byte at the RTS (resolver
// 1F's `STA $0E`, C1/A8E9). battle_ai_interp.md, "Source notes".
static int battleAiCandidate(uint8_t* s, const uint8_t* rom, int x) {
  s[0x0B] = 0;                                                    // AE71 STZ $0B (the offset's high byte)
  int y = s[BR_AI_CANDIDATE];                                              // AE73 LDA $AF1E / TAY
  if (s[BR_ROSTER_ID + y] == 0xFF) { s[0x0D] = 0; return 0xFF; }        // AE77-AE7C -> AED0: absent/dead seat (A = FF)
  int base = CtRomByte(rom, 0x400000L, (long)(ROM_CMB_BLOCK_TBL + x)) | (CtRomByte(rom, 0x400000L, (long)(ROM_CMB_BLOCK_TBL + x + 1)) << 8);   // AE80, long,X
  s[0x0C] = (uint8_t)base; s[0x0D] = (uint8_t)(base >> 8);        // AE84 STA $0C -- 16-bit
  int off = (base + s[0x0A]) & 0xFFFF;                            // AE86 CLC / ADC $0A -- 16-bit
  if (!(s[off] & s[BR_AI_CANDIDATE_MASK])) { s[0x0D] = 0; return s[off]; }      // AE8D LDA $0000,X / AE90 BIT $AF1F
  if (s[base + 0x1D] & 0x80) { s[0x0D] = 0; return s[base + 0x1D]; }   // AE97 LDA $001D,X / AE9A BMI -- dead
  int n = s[BR_TARGET_COUNT];                                              // AE9D LDA $AECB / TAY
  s[BR_TARGET_LIST + n] = s[BR_AI_CANDIDATE];                                      // AEA4 STA $AECC,Y -- append the seat
  s[BR_TARGET_COUNT] = (uint8_t)(n + 1);                                   // AEA7 INC $AECB -- 8-bit
  // Two flag bits off the seat's block +$20, each with its own counter; C1/ADA1 reduces on them.
  if (s[base + 0x20] & 0x20) {                                    // AEAC LDA $0020,X / AEAF BIT #20
    s[BR_TARGET_LIST + n] = (uint8_t)(s[BR_TARGET_LIST + n] | 0x40); s[BR_AI_LISTED_MARK40_COUNT]++; // AEB3-AEBB
  }
  int a = s[base + 0x20];                                         // AEBE LDA $0020,X
  if (a & 0x10) {                                                 // AEC1 BIT #10
    s[BR_TARGET_LIST + n] = (uint8_t)(s[BR_TARGET_LIST + n] | 0x80); s[BR_AI_LISTED_MARK80_COUNT]++; // AEC5-AECD
    a = s[BR_TARGET_LIST + n];                                            //   (A = the entry ORA #80)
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
  int n = s[BR_TARGET_COUNT];
  if (n == 0) return 0;                                           // ADA5 BEQ -> AE20 RTS: nothing at all
  if (n >= 2) {
    // ADAB: $AF21 (the bit7-flagged count) picks which of two otherwise identical scans runs; the only
    // difference is ADCE's extra `LDA $AECC,Y / BPL ->ADB3`.
    int variantA = (s[BR_AI_LISTED_MARK80_COUNT] != 0);
    int x = 0, y = 0, matched = 0;
    // Note: the ROM can loop forever here. Variant A's `BPL ->ADB3` (ADD1, `B9 CC AE 10 E0`) jumps back to
    // the compare with X and Y unchanged, so a ring match on an entry whose bit 7 is clear re-tests the same
    // entry for ever. The guard is the port's; the sweep counts the seeds that reach it.
    for (int guard = 0; guard < 4096; guard++) {
      if ((s[BR_TARGET_LIST + y] & 0x0F) == s[BR_AI_SLOT_RING + x]) {              // ADB3-ADBB / ADDB-ADE3
        if (!variantA || (s[BR_TARGET_LIST + y] & 0x80)) {                // ADCE-ADD1: variant A wants bit 7
          s[BR_TARGET_LIST] = s[BR_TARGET_LIST + y];                              // ADD3 / ADF6-ADF9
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
      if (s[BR_AI_LISTED_MARK40_COUNT] != 0 && (s[BR_TARGET_LIST] & 0x40)) return -1;        // AE08 JSR C1/A4E0 -- not ported
    } else if (x < 8) { gBtAiReduceNonTerm++; return -2; }        // the guard tripped, not the ring's end
  }
  s[BR_TARGET_COUNT] = 1;                                                  // AE13 LDA #01 / STA $AECB
  s[BR_TARGET_LIST] = (uint8_t)(s[BR_TARGET_LIST] & 0x0F);                        // AE18 LDA $AECC / AND #0F / STA
  return 0;                                                       // AE20 RTS
}
// C1/AD68 -- the three-seat sweep with the mask wide open, which is why values 0A..0D are four
// one-liners that differ only in the block offset they put in $0A.
static int battleAiScanSeats(uint8_t* s, const uint8_t* rom, int mask, int alsoAec9) {
  s[BR_TARGET_COUNT] = 0; s[BR_AI_LISTED_MARK40_COUNT] = 0; s[BR_AI_LISTED_MARK80_COUNT] = 0;                    // AD69-AD71 / A573-A57B
  if (alsoAec9) { s[BR_AI_LIST_CURSOR] = 0; s[BR_AI_LIST_CURSOR + 1] = 0; }                 // AD74 STY $AEC9 -- 16-bit, AD68 only
  s[BR_AI_CANDIDATE_MASK] = (uint8_t)mask;                                      // AD77 LDA #FF / A582 LDA #mask
  s[BR_AI_CANDIDATE] = 0;                                                  // AD7D / A587 STZ $AF1E
  battleAiCandidate(s, rom, 0);                                   // X = 0
  s[BR_AI_CANDIDATE] = 1; battleAiCandidate(s, rom, 2);                    // LDX #0002 / INC $AF1E
  s[BR_AI_CANDIDATE] = 2; battleAiCandidate(s, rom, 4);                    // LDX #0004 / INC $AF1E
  return battleAiReduce(s);                                       // AD9D / A59F JSR C1/ADA1
}
// C1/A7A9 .. C1/AA25 -- resolvers 1A-25: one sweep over the enemy seats 3..10 through C1/AE70, then C1/ADA1; `excl`
// leaves the actor $B18B out. `stxBug` keeps resolver 1F's `STA $0E` where the others `STX $0E` (C1/A8E9).
// battle_ai_interp.md, "Source notes".
static int battleAiScanEnemies(uint8_t* s, const uint8_t* rom, int off, int mask, int excl, int stxBug) {
  s[BR_TARGET_COUNT] = 0; s[BR_AI_LISTED_MARK40_COUNT] = 0; s[BR_AI_LISTED_MARK80_COUNT] = 0;
  int x = 6;                                                      // TDC / LDA #06 / TAX
  s[0x0E] = 6; s[0x0F] = 0;                                       // STX $0E (16-bit)
  s[0x0A] = (uint8_t)off;                                         // STA $0A (8-bit)
  s[BR_AI_CANDIDATE_MASK] = (uint8_t)mask;
  s[BR_AI_CANDIDATE] = 3;
  do {
    int a = -1;
    if (!excl || s[BR_AI_CANDIDATE] != s[BR_CURRENT_ACTOR]) a = battleAiCandidate(s, rom, x);   // CMP $B18B / BEQ / JSR C1/AE70
    x = ((s[0x0E] | (s[0x0F] << 8)) + 2) & 0xFFFF;                 // LDX $0E / INX / INX
    if (stxBug) { if (a >= 0) s[0x0E] = (uint8_t)a; }             // 1F: STA $0E (8-bit; 1F never skips, a >= 0)
    else { s[0x0E] = (uint8_t)x; s[0x0F] = (uint8_t)(x >> 8); }   // STX $0E
    s[BR_AI_CANDIDATE]++;                                                  // INC $AF1E
  } while (s[BR_AI_CANDIDATE] < 0x0B);                                     // CMP #0B / BCC
  return battleAiReduce(s);                                       // JSR C1/ADA1
}
// C1/A765 (19) / C1/AA61 (26) -- the living enemy with the lowest HP over seats 3..10 (26: other than the actor $B18B).
// The count $AECB is 1 even when no seat qualified ($AECC as found). battle_ai_interp.md, "Source notes".
static void battleAiLowestHpEnemy(uint8_t* s, const uint8_t* rom, int excl) {
  int best = 0xFFFF;
  s[0x0E] = 3;
  do {
    int seat = s[0x0E];
    if (s[BR_ROSTER_ID + seat] != 0xFF && !(excl && seat == s[BR_CURRENT_ACTOR])) {
      int b = CtRomByte(rom, 0x400000L, (long)(ROM_CMB_BLOCK_TBL + seat * 2)) | (CtRomByte(rom, 0x400000L, (long)(ROM_CMB_BLOCK_TBL + seat * 2 + 1)) << 8);
      int hp = s[b + 3] | (s[b + 4] << 8);
      if (hp != 0 && hp < best) { best = hp; s[BR_TARGET_LIST] = (uint8_t)seat; }
    }
    s[0x0E]++;
  } while (s[0x0E] < 0x0B);
  s[0x02] = (uint8_t)best; s[0x03] = 0;                           // STY $02 ... STZ $03
  s[BR_TARGET_COUNT] = 1;
}
// The dispatch itself, on the raw targeting byte. Returns 0 when the list is valid, -1 when this value's
// handler is not ported (the caller must not read the list), -2 on the ROM's own non-termination.
static int battleAiResolveList(uint8_t* s, const uint8_t* rom, int value) {
  switch (value) {
    case AIL_NONE: return 0;                                      // C1/A3F6: a bare RTS -- sets nothing,
                                                                  //   not even $AECB
    case AIL_PCS: case AIL_EVERYONE: {                            // C1/A3F7 / C1/A411
      int x = 0;
      for (int y = 0; y < 3; y++) {                               // A3F9-A40A: the three PC seats
        if (s[BR_ROSTER_ID + y] == 0xFF) continue;                      // A3FA LDA $AEFF,Y / CMP #FF
        s[BR_TARGET_LIST + x] = (uint8_t)y; x++;                          // A401 TYA / STA $AECC,X / INX
      }
      s[BR_TARGET_COUNT] = (uint8_t)x;                                     // A40C TXA / STA $AECB
      if (value == AIL_EVERYONE) {                                // A411 JSR A3F7, then Y = 3..$0A with
        for (int y = 3; y < 0x0B; y++) {                          //   X carried over, not reset
          if (s[BR_ROSTER_ID + y] == 0xFF) continue;
          s[BR_TARGET_LIST + x] = (uint8_t)y; x++;
        }
        s[BR_TARGET_COUNT] = (uint8_t)x;                                   // A429 TXA / STA $AECB
      }
      return 0;
    }
    case AIL_SELF:                                                // C1/A42E -- self
      s[BR_TARGET_LIST] = (uint8_t)(s[BR_AI_EVAL_SLOT] + 3);                       // A42E LDA $B252 / CLC / ADC #03 (8-bit)
      s[BR_TARGET_COUNT] = 1;                                              // A437 LDA #01 / STA $AECB
      return 0;
    case AIL_LAST_ATTACKER: {                                     // C1/A43D -- a stored target, not a
      int x = (s[BR_AI_EVAL_SLOT] * 4) & 0xFF;                             //   computed one. ASL/ASL are 8-bit;
      s[BR_TARGET_LIST] = (uint8_t)(s[BR_ENEMY_HIT_BY + x] & 0x0F);                //   the TDC is what keeps X's high half 0
      s[BR_TARGET_COUNT] = 1;
      return 0;
    }
    case AIL_LOWEST_HP_PC: {                                      // C1/A508 -- the living PC with the lowest HP
      // `TDC / LDY $5E30 / CMP #00 / BNE`: A is the TDC's 0, so the BNE never branches and `LDY #7FFF` always runs --
      // seat 0's HP never enters the race; it is only the default (A515 STZ $AECC). Seats 1 and 2: `LDY $5EB0 / BEQ /
      // CPY $02 / BCS` -- a living HP below the best so far takes the seat (a tie keeps the earlier). 16-bit Y.
      int best = 0x7FFF;                                          // A510-A513
      s[BR_TARGET_LIST] = 0;                                              // A515
      for (int y = 1; y < 3; y++) {                               // A518-A537
        int hp = s[BR_CUR_HP + y * 0x80] | (s[BR_CUR_HP + 1 + y * 0x80] << 8);
        if (hp == 0 || hp >= best) continue;
        best = hp; s[BR_TARGET_LIST] = (uint8_t)y;
      }
      s[0x02] = (uint8_t)best; s[0x03] = 0;                       // STY $02 (16-bit) ... A53E STZ $03
      s[BR_TARGET_COUNT] = 1;                                              // A538-A53B
      return 0;
    }
    case AIL_PC_STATUS_1D:                                        // C1/A541 -- the 0A-0D family one byte down:
    case AIL_PC_STATUS_1E: case AIL_PC_STATUS_1F: case AIL_PC_STATUS_20: case AIL_PC_STATUS_21:  // C1/A54B/A555/A55F/A569
      s[0x0A] = (uint8_t)(0x1D + (value - 0x09));                 // `LDA #1D..21 / TAX / STX $0A` -- a
      s[0x0B] = 0;                                                //   16-bit STX, so $0B is zeroed too
      return battleAiScanSeats(s, rom, 0xFF, 1);                  // JSR C1/AD68
    case AIL_PC_ASLEEP: case AIL_PC_STOPPED: case AIL_PC_CONFUSED: {  // C1/A573 / A5A3 / A5D3
      static const int MASK[3] = { 0x02, 0x80, 0x04 };            //   the sweep inlined, $0A fixed at $1E
      s[0x0A] = 0x1E;                                             // `85 0A` -- 8-bit, $0B untouched here
      return battleAiScanSeats(s, rom, MASK[value - 0x0E], 0);    //   (C1/AE70 zeroes it on entry)
    }
    case AIL_PC_PROTECTED: case AIL_PC_MAGIC_WALL: case AIL_PC_STATUS_20_BIT4: case AIL_PC_BLOCK_01_BIT3: {  // C1/A603 / A633 / A663 / A693: 0E-10's code with
      static const int A0A[4] = { 0x21, 0x21, 0x20, 0x01 };       //   its own `LDA #nn / STA $0A` (8-bit) and mask
      static const int MSK[4] = { 0x04, 0x40, 0x10, 0x08 };       //   `LDA #nn / STA $AF1F`
      s[0x0A] = (uint8_t)A0A[value - 0x11];
      return battleAiScanSeats(s, rom, MSK[value - 0x11], 0);
    }
    case AIL_OTHER_ENEMIES: case AIL_ENEMIES: {                   // C1/A6C3 / A6ED -- every living enemy seat 3..10,
      int x = 0, self = -1;                                       //   15 without the actor ($B252 + 3)
      if (value == AIL_OTHER_ENEMIES) {                           // A6C3 TDC / STZ $0B / TAX / LDA $B252 / ADC #03
        self = (s[BR_AI_EVAL_SLOT] + 3) & 0xFF;                            //   / STA $0A
        s[0x0B] = 0; s[0x0A] = (uint8_t)self;
      }
      for (int y = 3; y < 0x0B; y++) {                            // A6CF / A6EF LDY #0003 .. CPY #000B
        if (y == self) continue;                                  // A6D2 CPY $0A / BEQ (16-bit: $0B is 0)
        if (s[BR_ROSTER_ID + y] == 0xFF) continue;                      // LDA $AEFF,Y / CMP #FF / BEQ
        s[BR_TARGET_LIST + x] = (uint8_t)y; x++;                          // TYA / STA $AECC,X / INX
      }
      s[BR_TARGET_COUNT] = (uint8_t)x;                                     // TXA / STA $AECB
      return 0;
    }
    // ---- 19-38 (battle_ai_interp.md sec. 23). 18 is C1/2986's (the wrapper below). ----
    case AIL_LOWEST_HP_ENEMY: battleAiLowestHpEnemy(s, rom, 0); return 0;  // C1/A765
    case AIL_LOWEST_HP_OTHER_ENEMY: battleAiLowestHpEnemy(s, rom, 1); return 0;  // C1/AA61: the actor ($B18B) left out
    case AIL_OTHER_ENEMY_STATUS_1D: case AIL_ENEMY_STATUS_1D: case AIL_OTHER_ENEMY_STATUS_1E: case AIL_ENEMY_STATUS_1E:
    case AIL_OTHER_ENEMY_STATUS_1F: case AIL_ENEMY_STATUS_1F:   // C1/A7A9 A7E5 A819 A855 A889 A8C5:
    case AIL_OTHER_ENEMY_ASLEEP: case AIL_OTHER_ENEMY_STOPPED: case AIL_OTHER_ENEMY_CONFUSED: case AIL_OTHER_ENEMY_MAGIC_WALL:
    case AIL_OTHER_ENEMY_STATUS_1D_BIT1: case AIL_OTHER_ENEMY_BLOCK_19_BIT0: {   // C1/A8F9 A935 A971 A9AD A9E9 AA25
      static const uint8_t OFF[12]  = { 0x1D, 0x1D, 0x1E, 0x1E, 0x1F, 0x1F, 0x1E, 0x1E, 0x1E, 0x21, 0x1D, 0x19 };
      static const uint8_t MASK[12] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x02, 0x80, 0x04, 0x40, 0x02, 0x01 };
      static const uint8_t EXCL[12] = { 1, 0, 1, 0, 1, 0, 1, 1, 1, 1, 1, 1 };   // 1B/1D/1F take the actor too
      int i = value - 0x1A;
      return battleAiScanEnemies(s, rom, OFF[i], MASK[i], EXCL[i], value == AIL_ENEMY_STATUS_1F);
    }
    case AIL_ENEMY_SLOT_0: case AIL_ENEMY_SLOT_1: case AIL_ENEMY_SLOT_2: case AIL_ENEMY_SLOT_3:  // C1/AAAB .. AAF8: a fixed enemy seat 3..0A --
    case AIL_ENEMY_SLOT_4: case AIL_ENEMY_SLOT_5: case AIL_ENEMY_SLOT_6: case AIL_ENEMY_SLOT_7:  //   `LDA #nn / STA $AECC / LDA #01 / STA $AECB`,
      s[BR_TARGET_LIST] = (uint8_t)(value - 0x24);                        //   no presence test
      s[BR_TARGET_COUNT] = 1;
      return 0;
    case AIL_SEAT_0: case AIL_SEAT_1: case AIL_SEAT_2: case AIL_SEAT_3:  // C1/AB4E .. AB90: a fixed seat 00..06, the same
    case AIL_SEAT_4: case AIL_SEAT_5: case AIL_SEAT_6:            //   two stores
      s[BR_TARGET_LIST] = (uint8_t)(value - 0x30);
      s[BR_TARGET_COUNT] = 1;
      return 0;
    case AIL_RANDOM_HIDDEN_ENEMY: {                               // C1/AB03 -- every enemy slot (0..7, not a seat)
      int y = 0;                                                  //   whose $AF15 has bit 7
      for (int x = 0; x < 8; x++)                                 // TDC / TAX / TAY ; LDA $AF15,X / BIT #80 / BEQ
        if (s[BR_ENEMY_HIDDEN_FLAGS + x] & 0x80) { s[BR_TARGET_LIST + y] = (uint8_t)x; y++; }   //   TXA / STA $AECC,Y / INY ; CPX #0008
      s[BR_TARGET_COUNT] = (uint8_t)y;                                     // CPY #0000 / BNE ; TDC / STA $AECB (0) -- or TYA
      if (y >= 2) {                                               // CMP #02 / BCC -> RTS
        int r = battleRngBase(s, rom, y - 1, 0);                  // TDC / TAX / LDA $AECB / JSR C1/AF22: rand(0..n-1)
        s[BR_TARGET_LIST] = s[BR_TARGET_LIST + r];                                // TAX / LDA $AECC,X / STA $AECC
        for (int x = 1; x < 0x0B; x++) s[BR_TARGET_LIST + x] = 0xFF;      // LDX #0001 / LDA #FF / STA $AECC,X .. CPX #000B
        s[BR_TARGET_COUNT] = 1;
      }
      return 0;
    }
    case AIL_HIGHEST_HP_PC: {                                     // C1/AB9B -- the PC with the highest HP: no presence
      int best = s[BR_CUR_HP] | (s[BR_CUR_HP + 1] << 8);                    //   or life test at all; seat 0 is the default and a
      s[BR_TARGET_LIST] = 0;                                              //   tie goes to the later seat (`CPY $02 / BCC skip`)
      for (int y = 1; y < 3; y++) {                               //   TDC / LDY $5E30 / STY $02 / STZ $AECC
        int hp = s[BR_CUR_HP + y * 0x80] | (s[BR_CUR_HP + 1 + y * 0x80] << 8);   // LDY $5EB0 / LDY $5F30
        if (hp < best) continue;
        best = hp; s[BR_TARGET_LIST] = (uint8_t)y;                        //   STY $02 / LDA #01|#02 / STA $AECC
      }
      s[0x02] = (uint8_t)best; s[0x03] = 0;                       // (STY $02 16-bit) ... STZ $03
      s[BR_TARGET_COUNT] = 1;                                              // TDC / LDA #01 / STA $AECB
      return 0;
    }
    case AIL_RANDOM_OTHER_ENEMY: {                                // C1/ABC9 -- a random other living enemy:
      s[0x0B] = 0;                                                //   TDC / STZ $0B / TAX
      s[0x0A] = (uint8_t)(s[BR_AI_EVAL_SLOT] + 3);                         //   LDA $B252 / CLC / ADC #03 / STA $0A
      int x = 0;
      for (int y = 3; y < 0x0B; y++) {                            //   LDY #0003 .. CPY #000B / BNE
        if (y == s[0x0A]) continue;                               //   CPY $0A (16-bit: $0B = 0) / BEQ
        if (s[BR_ROSTER_ID + y] == 0xFF) continue;                      //   LDA $AEFF,Y / CMP #FF / BEQ
        s[BR_TARGET_LIST + x] = (uint8_t)y; x++;                          //   TYA / STA $AECC,X / INX
      }
      if (x >= 2) {                                               //   TXA / CMP #02 / BCC -> STA $AECB (the count)
        int r = battleRngBase(s, rom, x - 1, 0);                  //   LDX #0000 / JSR C1/AF22: rand(0..n-1)
        s[BR_TARGET_LIST] = s[BR_TARGET_LIST + r];                                //   TAX / LDA $AECC,X / STA $AECC
        s[BR_TARGET_LIST + 1] = 0xFF;                                         //   LDA #FF / LDX #0001 / STA $AECC,X / INX / CPX #0000
        x = 1;                                                    //   / BCC -- the compare is with zero: carry always set,
      }                                                           //   one store. LDA #01
      s[BR_TARGET_COUNT] = (uint8_t)x;                                     //   STA $AECB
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
// C1/AC14 -- the targeting request: the script's value picks a resolver (C1/B8BB) whose list $AECC is mirrored into
// $AD8E, the first entry into $B2AE; bit 7 set = the literal $AED8 and no mirror. "No target" is $FF.
// battle_ai_interp.md, "Source notes".
// C1/AC46 -- the clear: eleven entries of each list (`CPX #000B / BCC`), filled with $FF.
void battleAiTargetClear(uint8_t* s) {
  for (int x = 0; x < 0x0B; x++) { s[BR_TARGET_LIST + x] = 0xFF; s[BR_RESOLVED_TARGETS + x] = 0xFF; }   // AC48-AC54
}
// Returns what the resolver returned: 0 = the lists are valid, -1 = this value's handler is not ported
// (the caller must not read them), -2 = the ROM's own non-termination. The literal path is always 0.
static int battleAiTargetRequest(uint8_t* s, const uint8_t* rom) {
  battleAiTargetClear(s);                                         // AC14 JSR C1/AC46
  int x = (s[BR_AI_SCRIPT_PTR] | (s[BR_AI_SCRIPT_PTR + 1] << 8));                         // AC17 LDX $B1D2 -- 16-bit
  x = (x + 1) & 0xFFFF;                                           // AC1A INX
  s[BR_AI_SCRIPT_PTR] = (uint8_t)x; s[BR_AI_SCRIPT_PTR + 1] = (uint8_t)(x >> 8);          // AC1B STX $B1D2
  int value = CtRomByte(rom, 0x400000L, (long)(ROM_BANK_CC + x));                        // AC1E LDA $CC0000,X
  int rc = 0;
  if (value & 0x80) {                                             // AC22 BPL -> the resolver path
    s[BR_TARGET_LIST] = s[BR_AI_COND_TARGET_SAVED];                                        // AC24/AC27 -- and no $AD8E copy
  } else {
    rc = battleAiResolveList(s, rom, value);                      // AC2C ASL A / TAX / JSR ($B8BB,X)
    for (int k = 0; k < 0x0B; k++) s[BR_RESOLVED_TARGETS + k] = s[BR_TARGET_LIST + k]; // AC33-AC3D, unconditional
  }
  s[BR_ACTION_TARGET] = s[BR_TARGET_LIST];                                          // AC3F -- on both paths
  return rc;
}
int CtBattleAiTargetRequest(uint8_t* mem, const uint8_t* rom) {
  return battleAiTargetRequest(mem, rom);                         // the sweep's entry point
}

// C1/B8BB[value*2] for battleAiTarget: 05 (C1/A452) a random living PC, 06 (C1/A4AF) the nearest (C1/2986). A value it
// does not resolve falls back to the lead PC -- a port decision: the ROM leaves $B2AE = $FF.
// battle_enemy_move_target.md sec. C.
//
// C1/2B37 -- the position machine's metric: |dx|^2 + |dy|^2 over the mirror feet in sixteen bits, against $9893.
// battle_ai_interp.md, "Source notes". (with C1/2986's sub-modes 0-3)
unsigned battlePosMetric(uint8_t* s, int x, int y, unsigned thr) {
  s[BR_RANGE_THRESHOLD] = (uint8_t)thr; s[BR_RANGE_THRESHOLD + 1] = (uint8_t)(thr >> 8);         // 2B37-2B3E (2B1F: 0100, 2B13: 0010, 2B2B: 0900)
  int ax = s[BR_POS_MIRROR_X + x], bx = s[(BR_POS_MIRROR_X + y) & 0xFFFF];
  s[0x80] = (uint8_t)ax; s[0x81] = 0; s[0x82] = (uint8_t)bx; s[0x83] = 0;
  int dx = ax - bx; if (dx < 0) dx = -dx;                             // 2B57-2B63
  s[0xAD] = (uint8_t)dx; s[0xAE] = (uint8_t)dx;                       // 2B64 STA $AD (16) / 2B69 STA $AE
  int ay = s[BR_POS_MIRROR_Y + x], by = s[(BR_POS_MIRROR_Y + y) & 0xFFFF];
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
  s[BR_RANGE_VERDICT] = (sum > thr) ? 0xFF : 0x00;                              // 2BA5-2BB8 CMP $9893
  return sum;
}
static unsigned battlePos2B37(uint8_t* s, int x, int y) { return battlePosMetric(s, x, y, 0x0400); }
int battleAiPosScan(CtBattleHost* h, int self, int mode) {
  uint8_t* s = h->mem;
  int farthest = (mode == 1 || mode == 3);
  int c0 = s[BR_POS_OTHER];
  BT_MIRX(h, self) = BT_LIVEX(h, self); BT_MIRY(h, self) = BT_LIVEY(h, self);            // C1/298E-2997
  s[(BR_POS_MIRROR_X + c0) & 0xFFFF] = s[(BR_FOOT_X + c0) & 0xFFFF];                              // C1/299A-29A3 ($9870 as it stands)
  s[(BR_POS_MIRROR_Y + c0) & 0xFFFF] = s[(BR_FOOT_Y + c0) & 0xFFFF];
  s[BR_RANGE_VERDICT] = 0;                                                                      // C1/29A6
  unsigned best = farthest ? 0u : 0xFFFFu;                                            // $86 (29B7 / 29FF / 2A46 / 2A9A)
  int lo = (mode >= 2) ? 3 : 0, hi = (mode >= 2) ? 11 : 3;
  s[0x86] = (uint8_t)best; s[0x87] = (uint8_t)(best >> 8);
  s[0x85] = 0;                                                                        // STX $84 (16-bit)
  if (mode == 2) s[0x8A] = s[BR_POS_SELF];                                                 // C1/2A4D-2A50
  for (int seat = lo; seat < hi; seat++) {
    s[0x84] = (uint8_t)seat;
    if (mode == 2 && seat == s[0x8A]) continue;                                       // C1/2A52-2A56
    s[BR_POS_OTHER] = (uint8_t)seat;
    if (!s[BR_PRESENT + seat] || (s[BR_HIDDEN + seat] & 0x80)) continue;                     // $96F5,X / $9FF7,X BMI
    { int b = gRom ? (CtRomByte(gRom, 0x400000L, (long)(ROM_COMBATANT_X128 + seat * 2)) | (CtRomByte(gRom, 0x400000L, (long)(0x0CF8EE + seat * 2)) << 8)) : seat * 0x80;
      if (s[(BR_COMBATANT_STATUS + b) & 0xFFFF] & 0x80) continue; }                                // CC:F8ED -> $5E4A,X BMI
    unsigned d2 = battlePos2B37(s, self, seat);                                       // JSR C1/2B37
    if (farthest ? (d2 >= best) : (d2 <= best)) {
      best = d2; s[0x86] = (uint8_t)d2; s[0x87] = (uint8_t)(d2 >> 8);
      s[BR_POS_FOUND] = (uint8_t)seat; s[BR_POS_FOUND + 1] = 0;                                       // LDA $84 / STA $9873 (16-bit)
    }
  }
  s[0x84] = (uint8_t)hi;                                                              // the INC $84 that ends the loop
  return s[BR_POS_FOUND];
}
static int battleAiTarget(CtBattleHost* h, int value, int atk) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  if (value == AIL_RANDOM_PC) {                               // 05 random living PC (C1/A452): thirds + re-roll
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
    int mode = value == AIL_FARTHEST_PC ? 1 : value == AIL_NEAREST_OTHER_ENEMY ? 2 : value == AIL_FARTHEST_ENEMY ? 3 : 0;
    s[BR_POS_SELF] = (uint8_t)atk; s[BR_POS_SUBMODE] = (uint8_t)mode;
    int bestSeat = battleAiPosScan(h, atk, mode);             // C1/2986 sub-mode 0 / 1 / 2 / 3
    if (value == AIL_FARTHEST_PC) return (bestSeat & 0x80) ? -1 : bestSeat; // C1/A4F7 LDA $9873 / BMI -- and no $AEFF test
    if (value == AIL_NEAREST_OTHER_ENEMY || value == AIL_FARTHEST_ENEMY)  // C1/A71C / C1/A74A LDA $9873 / CMP $986F / BNE
      return (bestSeat == atk) ? -1 : bestSeat;
    if (!(bestSeat & 0x80) && !(s[BR_ROSTER_ID + bestSeat] & 0x80)) // C1/A4CC LDA $AEFF,X / BMI -> unresolved
      return bestSeat;
    // ...and unresolved is no target: A4C9 / A4CF `BMI ->A4DF` (RTS) with A4B0's `$AECB` = 0. MEASURED on the rule's
    // cartridge, route leg 124 (the Blackbird's deck, seats 0/1 left out, `$AEFF` = FF): after enemy 1's attack on seat 2,
    // its 06 at f27755 leaves `$AECB` = 00 and the walk home starts on f27763 (C1/374D `$9753` = FF); the port's lead-PC
    // fallback named the absent seat 0 and the enemy stood 64 frames until the player's command.
    if (value == AIL_NEAREST_PC) return -1;
  }
  return battleLeadPc(s);                                     // no staged position / any other value -> lead PC
}
// =================================================================================================
// C1/AC14 for values 05 and 06, entered one step in: the callers already hold the targeting value (AC17-AC1E).
// C1/A452 -- resolver 05, a random living PC. Returns 0, -1 when a C1/B279 met a fallen PC's lifeline (C1/B30F), -2 on
// the ROM's own endless retry. battle_ai_interp.md, "Source notes".
static int battleAiResolve05(uint8_t* s, const uint8_t* rom) {
  s[BR_TARGET_COUNT] = 0;                                                  // A452
  if (s[0x24]) return 0;                                          // A455-A458
  int rc = 0;
  for (int guard = 0; guard < 4096; guard++) {
    for (int y = 0; y < 3; y++) if (battleDeadFlagOne(s, y, 0) == 5) rc = -1;   // A45A-A472
    if ((s[BR_ROSTER_ID] & 0x80) && (s[BR_ROSTER_ID + 1] & 0x80) && (s[BR_ROSTER_ID + 2] & 0x80)) return rc;   // A475-A484
    int r = battleRng(s, rom, 0x62);                              // A486-A48A: count $63
    int y = (r < 0x21) ? 0 : (r < 0x42) ? 1 : 2;                  // A48D-A49D
    if (!(s[BR_ROSTER_ID + y] & 0x80)) { s[BR_TARGET_LIST] = (uint8_t)y; s[BR_TARGET_COUNT] = 1; return rc; }   // A49F-A4AB
  }
  return -2;
}
// ------------------------------------------------------------------------------------------------
// $AE6D..$AE77 -- the per-seat forwarding table, "who took this seat's place": FD/B223 seeds the identity, C1/9B8D
// swaps two entries, C1/C8F7 and C1/D63F read it. battle_ai_interp.md "The per-seat forwarding table $AE6D".
void battleRedirectInit(uint8_t* s) {
  for (int i = 0; i < 0x0B; i++) s[BR_SEAT_FORWARD + i] = (uint8_t)i;        // FD/B223: INC A / CMP #0B / BCC
}

// C1/C8F7 -- $FF propagates; a present seat ($AEFF,X) stays; an absent one follows $AE6D,X.
int battleTargetRedirect(const uint8_t* s, int seat) {
  if (seat == 0xFF) return 0xFF;                                   // C8F7 CMP #FF / C8F9 BEQ
  if (s[BR_ROSTER_ID + seat] != 0xFF) return seat;                       // C8FF CMP #FF / C901 BNE
  return s[BR_SEAT_FORWARD + seat];                                         // C903 LDA $AE6D,X
}

// C1/AD09 -- the target bitmask: $AE95 (16-bit) gets bit (15 - seat) for $AECC; an empty list or $FF leaves it zero.
// The $00/$01 scratch writes are kept: the sweep compares the whole image. battle_ai_interp.md, "Source notes".
void battleTargetMask(uint8_t* s) {
  s[BR_PRIMARY_TARGET_MASK] = 0; s[BR_PRIMARY_TARGET_MASK + 1] = 0;                                    // AD0B STX $AE95, 16-bit
  if (s[BR_TARGET_COUNT] == 0) return;                                      // AD0E / AD11
  int seat = s[BR_TARGET_LIST];
  if (seat == 0xFF) return;                                        // AD16 / AD18
  s[0x00] = (uint8_t)seat; s[0x01] = 0x00;                         // AD1B STX $00, 16-bit
  int w = 0x8000;                                                  // AD1F LDA #8000
  while (s[0x00] | (s[0x01] << 8)) {                               // AD22 LDX $00 / AD24 BEQ
    w >>= 1;                                                       // AD26 LSR A
    int d = ((s[0x00] | (s[0x01] << 8)) - 1) & 0xFFFF;             // AD27 DEC $00 -- 16-bit, M is wide here
    s[0x00] = (uint8_t)d; s[0x01] = (uint8_t)(d >> 8);
  }
  w |= s[BR_PRIMARY_TARGET_MASK] | (s[BR_PRIMARY_TARGET_MASK + 1] << 8);                               // AD2B ORA $AE95 (zero on this path)
  s[BR_PRIMARY_TARGET_MASK] = (uint8_t)w; s[BR_PRIMARY_TARGET_MASK + 1] = (uint8_t)(w >> 8);           // AD2E STA $AE95
}

// C1/D63F-D68E -- the target re-validation: an absent $AECC follows $AE6D once, then rerolls over seats 3..$0A
// (C1/AF22) until a living one. Returns 1 when it published a target, 0 on the mode-2 skip ($AE92), -1 on the D656
// bail. battle_ai_interp.md, "Source notes".
int battleTargetRevalidate(uint8_t* s, const uint8_t* rom) {
  if (s[BR_ACTION_KIND] == 0x02) return 0;                                 // D63F / D642 / D644
  int live = -1;
  for (int x = 3; x < 0x0B; x++)                                   // D646-D654
    if (s[BR_ROSTER_ID + x] != 0xFF) { live = x; break; }
  if (live < 0) { s[BR_ACTION_NO_TARGET] = (uint8_t)(s[BR_ACTION_NO_TARGET] + 1); return -1; }   // D656 INC $AF23 / D659 JMP D742
  int seat = -1;
  int t = s[BR_TARGET_LIST];                                               // D65D
  if (t != 0xFF) {                                                 // D660 / D662
    seat = t;                                                      // D664 TAX
    if (s[BR_ROSTER_ID + seat] == 0xFF) {                                // D665-D66A
      seat = s[BR_SEAT_FORWARD + seat];                                     // D66C LDA $AE6D,X / D66F TAX
      if (s[BR_ROSTER_ID + seat] == 0xFF) seat = -1;                     // D670-D675
    }
  }
  if (seat < 0) {
    int guard = 0;
    do {
      seat = battleRngBase(s, rom, 0x0A, 3);                       // D677/D67A: A = $0B (count), X = 3
      // The ROM has no bound here and needs none (the pre-loop above); this guard is the port's, and
      // --sweeprevalidate checks against the oracle that it never fires.
      if (++guard > 4096) break;
    } while (s[BR_ROSTER_ID + seat] == 0xFF);                            // D67F-D685
  }
  s[BR_TARGET_LIST] = (uint8_t)seat;                                       // D687 TXA / D688 STA $AECC
  s[BR_RESOLVED_TARGETS] = (uint8_t)seat;                                       // D68B STA $AD8E
  battleTargetMask(s);                                             // D68E JSR C1/AD09
  return 1;
}
// battleStageAtkHeader runs battleTargetRevalidate for the PC's command at D63F's place, between D629 and D691, with
// the committed seat in $AECC (C1/BFDF); battleComputeDamage strikes the seat it leaves.

// The per-enemy action pointer (C1/8C3E, C1/8CF9, C1/8E4A): $B1D4,Y the entry the next turn executes, $B1E4,Y the
// entry the last eval committed, $B26B,X its section, $B2B6,X evaluated since the last turn.
// battle_ai_interp.md sec. 17.
static int aiPtr(const uint8_t* s, int base, int slot) { return s[base + 2 * slot] | (s[base + 2 * slot + 1] << 8); }
static void aiPtrSet(uint8_t* s, int base, int slot, int v) {
  s[base + 2 * slot] = (uint8_t)v; s[base + 2 * slot + 1] = (uint8_t)(v >> 8);
}
// C1/8E57-8E72: `LDX $B1D4,Y / STX $B273 / LDA $CC0000,X / TAX / LDA $FDBA4A,X / ADC $B273 / STA $B1D4,Y` --
// the pointer steps over the entry it stands on, by the ROM's own length table (read raw, as the ROM reads it).
void battleAiAdvance(CtBattleHost* h, int slot) {
  uint8_t* s = h->mem; long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  if (!rom || slot < 0 || slot >= 8) return;
  int p = aiPtr(s, BR_AI_TURN_ENTRY, slot);
  long q = aiFlat(p);
  if (q >= romLen) return;
  aiPtrSet(s, BR_AI_TURN_ENTRY, slot, p + CtRomByte(rom, 0x400000L, (long)(ROM_AI_ACTION_LEN + CtRomByte(rom, 0x400000L, (long)(q)))));
}


static int aiW(const uint8_t* s, int a) { return s[a] | (s[a + 1] << 8); }
static void aiWs(uint8_t* s, int a, int v) { s[a] = (uint8_t)v; s[a + 1] = (uint8_t)(v >> 8); }
static uint8_t aiCC(const BtAi* c, int x) { return CtRomByte(c->rom, 0x400000L, (long)((uint32_t)ROM_BANK_CC + (x & 0xFFFF))); }   // LDA $CC0000,X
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
  if (v == AIL_RANDOM_PC) {                                       // C1/A452
    int rc = battleAiResolve05(s, c->rom);
    if (rc < 0) c->unported |= 1;                                 // a revive inside the resolver / the endless retry
    if (rc == -2) s[BR_TARGET_COUNT] = 0;
    return;
  }
  if (v == AIL_NEAREST_PC || v == AIL_FARTHEST_PC) {
    if (!c->h) { c->unported |= 1; return; }
    int seat = battleAiTarget(c->h, v, s[BR_AI_EVAL_SLOT] + 3);
    s[BR_TARGET_COUNT] = 0;                                                // A4AF / A4E0 STZ $AECB
    if (seat < 0) return;                                         // A4FA BMI: no target
    s[BR_TARGET_LIST] = (uint8_t)seat; s[BR_TARGET_COUNT] = 1; s[BR_RESOLVED_TARGET_COUNT] = 1;      // A4D1-A4DC / A4FC-A504
    return;
  }
  if (v == AIL_NEAREST_OTHER_ENEMY || v == AIL_FARTHEST_ENEMY) {  // C1/A709: the nearest other enemy; C1/A737: the
    if (!c->h) { c->unported |= 1; return; }                      //   farthest (the actor in the race: then none)
    int seat = battleAiTarget(c->h, v, s[BR_AI_EVAL_SLOT] + 3);
    if (seat < 0) { s[BR_TARGET_LIST] = 0xFF; s[BR_TARGET_COUNT] = 0; }            // A724-A729 / A752-A757
    else { s[BR_TARGET_LIST] = (uint8_t)seat; s[BR_TARGET_COUNT] = 1; }            // A72E-A733 / A75C-A761
    return;
  }
  if (battleAiResolveList(s, c->rom, v) < 0) {                    // beyond the table / ADA1's hang
    c->unported |= 1;
    if (c->h) { battleAiTraceUnknown(c->h, "resolver", (uint8_t)v); s[BR_TARGET_COUNT] = 0; }   // the port's: no list
  }
}
static void aiAC2C(BtAi* c, int v) {                              // C1/AC2C (condition 02 enters it directly)
  uint8_t* s = c->s;
  aiResolve(c, v);
  for (int k = 0; k < 0x0B; k++) s[BR_RESOLVED_TARGETS + k] = s[BR_TARGET_LIST + k];   // AC31-AC3D
  s[BR_ACTION_TARGET] = s[BR_TARGET_LIST];                                          // AC3F
}
static void aiAC14(BtAi* c) {                                     // C1/AC14: the value is the script's next byte
  uint8_t* s = c->s;
  battleAiTargetClear(s);                                         // AC14 JSR C1/AC46
  aiAdd(s, BR_AI_SCRIPT_PTR, 1);                                            // AC17-AC1B
  int v = aiCC(c, aiW(s, BR_AI_SCRIPT_PTR));
  if (v & 0x80) { s[BR_TARGET_LIST] = s[BR_AI_COND_TARGET_SAVED]; s[BR_ACTION_TARGET] = s[BR_TARGET_LIST]; } // AC22-AC2A -> AC3F, no $AD8E copy
  else aiAC2C(c, v);
}
// C1/AE21 -- the reduction the condition handlers run on their marked (bit 7) candidates.
static void aiAE21(uint8_t* s) {
  int n = s[BR_TARGET_COUNT], a;
  if (n == 0) { s[BR_AI_COMMIT_STATE]++; return; }                            // AE24 BEQ -> AE6C INC $AF24
  if (n == 1) {                                                   // AE50: the first marked entry below the count --
    int x = 0;                                                    //   and when entry 0 is not marked, `TXA` leaves
    for (;;) {                                                    //   the count in A (AE59-AE5E falls to AE60)
      a = s[BR_TARGET_LIST + x];
      if (a & 0x80) break;
      x = (x + 1) & 0xFFFF; a = x & 0xFF;
      if (a == s[BR_TARGET_COUNT]) break;
    }
  } else {                                                        // AE2A: X over $AECC[0..A], Y over $B163[0..A]
    int x = 0, y = 0, hit = 0;
    for (;;) {
      if ((s[BR_TARGET_LIST + x] & 0x0F) == s[BR_TURN_ORDER + y] && (s[BR_TARGET_LIST + y] & 0x80)) { hit = 1; break; }   // AE32 / AE47
      y++; if (y < 0x0B) continue;                                //   (AE47 tests entry Y, not X)
      y = 0; x++; if (x < 0x0B) continue;
      break;
    }
    if (!hit) { s[BR_AI_COMMIT_STATE]++; return; }                            // AE45 -> AE6C
    a = s[BR_TARGET_LIST + y];
  }
  s[BR_TARGET_LIST] = (uint8_t)(a & 0x7F); s[BR_TARGET_COUNT] = 1;                  // AE60-AE67
}
static void aiAEFD(uint8_t* s) {                                  // C1/AEFD -- the two-condition handshake
  if (s[BR_AI_COND_PAIR] & 0x01) { s[BR_AI_COND_TARGET_SAVED] = (uint8_t)(s[BR_TARGET_LIST] & 0x0F); s[BR_AI_COND_PAIR] = 0x80; }   // AF0D-AF18
  else if (s[BR_AI_COND_PAIR] & 0x80) s[BR_AI_COND_PAIR] = 0;                        // AF1D-AF1E
}
// C1/B4AA -- the status override: the enemy's block ($5E2D + (slot+3)*$80, C1/C90B) +$21|+$26 bit 7 -> CC/8D08,
// else (+$1E ^ +$23) & +$1E bit 2 -> CC/8D1E. `STX $B1D2` first stores the walker's own X (the section): no change.
static void aiB4AA(BtAi* c) {
  uint8_t* s = c->s;
  aiWs(s, 0x28, (uint8_t)(s[BR_AI_EVAL_SLOT] + 3)); aiWs(s, 0x2A, 0x0080); // B4AE-B4BA (TDC: the high bytes 0)
  battleMul16(s, 0);                                              // B4BC JSR C1/C90B (carry: B4B1 CLC / ADC #03)
  int x = aiW(s, 0x2C);
  if ((s[BR_COMBATANT_BLOCK + 0x21 + x] | s[BR_COMBATANT_BLOCK + 0x26 + x]) & 0x80) aiWs(s, BR_AI_SCRIPT_PTR, 0x8D08);                     // B4C1-B4DD
  else if (((s[BR_COMBATANT_BLOCK + 0x1E + x] ^ s[BR_COMBATANT_BLOCK + 0x23 + x]) & s[BR_COMBATANT_BLOCK + 0x1E + x]) & 0x04) aiWs(s, BR_AI_SCRIPT_PTR, 0x8D1E);   // B4CB-B4E5
}
// C1/0003 entry 5 = C1/2986, the position machine, for the sub-modes the conditions ask for (0C 0D 0E 10 1F). Feet:
// the live host's in a battle, the WRAM's ($1D0C/$1D23, $A039/$A050) under --sweepaieval. Not ported: 08 (C1/2C02),
// 0D and the table's tail -- returns 0 and the caller flags the case. battle_ai_interp.md, "Source notes".
static int aiFoot(const BtAi* c, int i, int y) {
  if (c->h && c->h->mvInited && i < 11) return (y ? BT_LIVEY(c->h, i) : BT_LIVEX(c->h, i)) & 0xFF;
  return c->s[(y ? BR_FOOT_Y : BR_FOOT_X) + i];
}
static int aiMir(const BtAi* c, int i, int y) {
  if (c->h && c->h->mvInited && i < 11) return (y ? BT_MIRY(c->h, i) : BT_MIRX(c->h, i)) & 0xFF;
  return c->s[(y ? BR_POS_MIRROR_Y : BR_POS_MIRROR_X) + i];
}
static void aiMirSet(BtAi* c, int i) {
  int fx = aiFoot(c, i, 0), fy = aiFoot(c, i, 1);
  if (c->h && c->h->mvInited && i < 11) { BT_MIRX(c->h, i) = fx; BT_MIRY(c->h, i) = fy; }
  else { c->s[BR_POS_MIRROR_X + i] = (uint8_t)fx; c->s[BR_POS_MIRROR_Y + i] = (uint8_t)fy; }
}
static int aiPos2986(BtAi* c) {
  uint8_t* s = c->s;
  int x = s[BR_POS_SELF], y = s[BR_POS_OTHER], sub = s[BR_POS_SUBMODE];
  aiMirSet(c, x); aiMirSet(c, y);                                   // 298E-29A3
  s[BR_RANGE_VERDICT] = 0;                                                    // 29A6
  switch (sub) {
    case 0x04: case 0x0E: {
      aiWs(s, BR_RANGE_THRESHOLD, sub == 0x0E ? 0x0900 : 0x0400);                // 2B2B-2B3E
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
      s[BR_RANGE_VERDICT] = sum > aiW(s, BR_RANGE_THRESHOLD) ? 0xFF : 0x00;                  // 2BA5-2BB8
      return 1;
    }
    case 0x05: {
      int d = (aiFoot(c, x, 1) - aiFoot(c, y, 1)) & 0xFF;              // 2BC4-2BC8 SEC / SBC (8-bit)
      if (d & 0x80) d = (-d) & 0xFF;                                    // 2BCB-2BCF
      if (d > 0x20) s[BR_RANGE_VERDICT]--;                                        // 2BD0-2BD6
      return 1;
    }
    case 0x06: if (aiFoot(c, x, 1) >= aiFoot(c, y, 1)) s[BR_RANGE_VERDICT]--; return 1;   // 2BE2-2BEA
    case 0x07: if (aiFoot(c, x, 0) >= aiFoot(c, y, 0)) s[BR_RANGE_VERDICT]--; return 1;   // 2BF6-2BFE
    case 0x09: if ((aiFoot(c, x, 1) >> 4) < 0x08) s[BR_RANGE_VERDICT]--; return 1;        // 2CAB-2CB6
    case 0x0A: if ((aiFoot(c, x, 1) >> 4) >= 0x08) s[BR_RANGE_VERDICT]--; return 1;       // 2CBE-2CC9
    case 0x0B: if ((aiFoot(c, x, 0) >> 4) < 0x0B) s[BR_RANGE_VERDICT]--; return 1;        // 2CD1-2CDC
    case 0x0C: if ((aiFoot(c, x, 0) >> 4) >= 0x05) s[BR_RANGE_VERDICT]--; return 1;       // 2CE4-2CEF
    default: return 0;
  }
}

// JSR ($B80D,X) -- the condition handlers. The cursor $B1D2 stands on the condition's op byte at entry.
static void aiCond(BtAi* c, int op) {
  uint8_t* s = c->s;
  int x, k = s[BR_AI_EVAL_SLOT], k4 = (s[BR_AI_EVAL_SLOT] << 2) & 0xFF;             // `LDA $B252 / ASL / ASL / TAX` (8-bit)
  switch (op) {
    case AIC_ALWAYS: case AIC_ALWAYS_16: case AIC_ALWAYS_19:      // C1/8EA7, 95D6, 9652: always
      AICOMMIT(); return;
    case AIC_HP_HALF_OR_LESS: {                                   // C1/8EAB: HP at or below half
      aiAC14(c);
      if (s[BR_TARGET_COUNT] == 0) return;                                 // 8EB1 -> 8F10 RTS -- $AF24 stays 0
      aiWs(s, BR_AI_LIST_CURSOR, 0); aiWs(s, 0x0A, 0);                        // 8EB8 / 8EBB STX (sixteen bits)
      do {
        int b = aiBase(c, (s[BR_TARGET_LIST + aiW(s, BR_AI_LIST_CURSOR)] << 1) & 0xFF);   // 8EC4 ASL A -- eight bits here
        if (!(s[(b + 0x1E) & 0xFFFF] & 0x80)) {                   // 8ECD LDA $001D,X (16-bit) / BMI: +$1E's bit 7
          aiWs(s, 0x08, aiW(s, (b + 3) & 0xFFFF));                 // 8ED2 LDA $0003,X / STA $08
          if ((aiW(s, (b + 5) & 0xFFFF) >> 1) >= aiW(s, 0x08)) {  // 8ED7 LDA $0005,X / LSR / CMP $08 / BCC
            s[BR_TARGET_LIST + aiW(s, BR_AI_LIST_CURSOR)] |= 0x80; s[0x0A]++;         // 8EE2-8EED
          }
        }
        s[BR_AI_LIST_CURSOR]++;                                               // 8EF2 INC $AEC9 (8-bit)
      } while (s[BR_AI_LIST_CURSOR] < s[BR_TARGET_COUNT]);                            // 8EF5-8EFB
      s[BR_TARGET_COUNT] = s[0x0A];                                        // 8EFD-8EFF
      aiAE21(s);
      if (s[BR_AI_COMMIT_STATE] == 0) { aiAEFD(s); AICOMMIT(); }              // 8F05-8F0D
      return;
    }
    case AIC_SIDE_HAS_STATUS: {                                   // C1/8F11: a status mask on the side's seats
      aiWs(s, 0x04, 0); aiWs(s, 0x06, 0);                          // 8F13 / 8F15 STX (sixteen bits)
      x = aiW(s, BR_AI_SCRIPT_PTR);
      s[0x08] = aiCC(c, x + 1); s[0x02] = aiCC(c, x + 3);         // 8F1A / 8F20
      aiWs(s, 0x00, aiCC(c, x + 2));                               // 8F26 LDA / TAX / STX $00 (B = 0: 8F11's TDC)
      battleAiTargetClear(s);                                     // 8F2D JSR C1/AC46
      aiAC2C(c, s[0x08] == 0 ? 0x01 : 0x16);                      // 8F30-8F39 LDA $08 / INC A / CMP #01 / LDA #16
      do {
        int e = s[BR_TARGET_LIST + aiW(s, 0x04)];                          // 8F3C LDX $04 / LDA $AECC,X
        int off = (((e << 8) >> 1) + aiW(s, 0x00)) & 0xFFFF;       // 8F41 REP / CLC / XBA / LSR / ADC $00
        if ((s[BR_COMBATANT_BLOCK + 0x1D + off] & s[0x02]) == s[0x02]) {              // 8F4C LDA $5E4A,X / AND $02 / CMP $02
          s[0x06]++; s[BR_TARGET_LIST + aiW(s, 0x04)] |= 0x80;             // 8F55-8F5E
        }
        s[0x04]++;                                                 // 8F61 INC $04
      } while (s[0x04] < s[BR_TARGET_COUNT]);                              // 8F63-8F68
      if (s[0x06] == 0) AIFAIL();
      s[BR_TARGET_COUNT] = s[0x06]; aiAE21(s);                             // 8F6E-8F71
      if (s[BR_AI_COMMIT_STATE] != 0) AIFAIL();
      aiAEFD(s); AICOMMIT(); return;
    }
    case AIC_TARGET_IS_ID: {                                      // C1/8F87: the seat's roster byte
      aiAC14(c);
      if (s[BR_TARGET_COUNT] == 0) AIFAIL();
      aiAdd(s, BR_AI_SCRIPT_PTR, 1); s[0x08] = aiCC(c, aiW(s, BR_AI_SCRIPT_PTR));      // 8F8F-8F9A
      aiWs(s, 0x06, 0); x = 0;                                     // 8F9C TDC / TAX / TAY / STX $06
      do {
        if (s[BR_ROSTER_ID + s[BR_TARGET_LIST + x]] == s[0x08]) { s[0x06]++; s[BR_TARGET_LIST + x] |= 0x80; }   // 8FA1-8FB3
        x++;
      } while ((x & 0xFF) != s[BR_TARGET_COUNT]);                          // 8FB6 INX / TXA / CMP $AECB / BNE
      if (s[0x06] == 0) AIFAIL();
      s[BR_TARGET_COUNT] = s[0x06]; aiAE21(s);
      if (s[BR_AI_COMMIT_STATE] != 0) AIFAIL();
      aiAEFD(s); AICOMMIT(); return;
    }
    case AIC_ENEMY_ID_STANDING: {                                 // C1/8FDA: an enemy id present (or absent)
      aiAdd(s, BR_AI_SCRIPT_PTR, 2); x = aiW(s, BR_AI_SCRIPT_PTR);
      s[0x08] = aiCC(c, x); s[0x0A] = aiCC(c, x + 1);
      int found = 0; x = 0;
      do { if (s[BR_ENEMY_ALIVE_ID + x] == s[0x08]) { found = 1; break; } x++; } while ((x & 0xFF) != s[BR_ENEMY_SLOT_COUNT]);
      if (found ? s[0x0A] == 0 : s[0x0A] != 0) { AICOMMIT(); return; }   // 8FFE-9008
      AIFAIL();
    }
    case AIC_ENEMY_COUNT_AT_MOST: {                               // C1/9013: at most N enemies standing
      s[0x08] = aiCC(c, aiW(s, BR_AI_SCRIPT_PTR) + 1);
      aiWs(s, 0x0A, 0);                                            // 901E STX $0A
      for (x = 0; x < 8; x++)
        if (s[BR_ENEMY_ALIVE_ID + x] != 0xFF && s[BR_ENEMY_HIDDEN_FLAGS + x] == 0) s[0x0A]++;   // 9020-902C
      if (s[0x08] < s[0x0A]) AIFAIL();                            // 9034-9038 BCC
      AICOMMIT(); return;
    }
    case AIC_BATTLE_TIME_AT_LEAST: {                              // C1/9045: the 24-bit $96F1 at least the operand
      x = aiW(s, BR_AI_SCRIPT_PTR);
      s[0x08] = aiCC(c, x + 1); s[0x09] = aiCC(c, x + 2); s[0x0A] = aiCC(c, x + 3);
      long have = s[BR_BATTLE_FRAME_COUNTER] | (s[BR_BATTLE_FRAME_COUNTER + 1] << 8) | ((long)s[BR_BATTLE_FRAME_COUNTER + 2] << 16);
      long want = s[0x08] | (s[0x09] << 8) | ((long)s[0x0A] << 16);
      if (have < want) AIFAIL();                                  // 905A-9075, high byte first
      AICOMMIT(); return;
    }
    case AIC_SLOT_COUNTER_AT_LEAST: {                             // C1/9082: $B320,X against the operand
      x = aiW(s, BR_AI_SCRIPT_PTR);
      s[0x08] = aiCC(c, x + 1); s[0x0A] = aiCC(c, x + 2);
      int v = s[BR_AI_SLOT_COUNTER + k];
      if (s[0x0A] == 1 ? v <= s[0x08] : v >= s[0x08]) { AICOMMIT(); return; }   // 90A8-90AF / 909A-909F
      AIFAIL();
    }
    case AIC_HP_AT_MOST: {                                        // C1/90BE: HP at or below the operand
      aiAC14(c);
      if (s[BR_TARGET_COUNT] == 0) AIFAIL();
      aiAdd(s, BR_AI_SCRIPT_PTR, 1); x = aiW(s, BR_AI_SCRIPT_PTR);
      s[0x08] = aiCC(c, x); s[0x09] = aiCC(c, x + 1);
      aiWs(s, 0x0A, 0); aiWs(s, 0x0C, 0);                          // 90DB / 90DD STX (sixteen bits)
      do {
        int b = aiBase(c, s[BR_TARGET_LIST + aiW(s, 0x0A)] << 1);          // 90E7 ASL A -- sixteen bits here
        if (aiW(s, (b + 3) & 0xFFFF) <= aiW(s, 0x08)) {            // 90EE LDA $0003,X / CMP $08 / BEQ / BCS
          s[BR_TARGET_LIST + aiW(s, 0x0A)] |= 0x80; s[0x0C]++;
        }
        s[0x0A]++;                                                 // 9108 INC $0A
      } while (s[0x0A] < s[BR_TARGET_COUNT]);
      s[0x09] = 0;                                                 // 9111 STZ $09
      if (s[0x0C] == 0) AIFAIL();
      s[BR_TARGET_COUNT] = s[0x0C]; aiAE21(s);
      if (s[BR_AI_COMMIT_STATE] != 0) AIFAIL();
      aiAEFD(s); AICOMMIT(); return;
    }
    case AIC_STAT_AT_LEAST: case AIC_STAT_AT_MOST: {              // C1/9130 (>=) / C1/91F9 (<=): a block byte
      if (op == AIC_STAT_AT_MOST) { s[0x0A] = 0; s[0x0B] = 0; }    // 91F9 STZ $0A / STZ $0B
      aiAC14(c);
      if (s[BR_TARGET_COUNT] == 0) AIFAIL();
      aiAdd(s, BR_AI_SCRIPT_PTR, 1); s[0x0A] = aiCC(c, aiW(s, BR_AI_SCRIPT_PTR)); s[0x0B] = 0;
      aiAdd(s, BR_AI_SCRIPT_PTR, 1); s[0x08] = aiCC(c, aiW(s, BR_AI_SCRIPT_PTR));
      aiWs(s, 0x0E, 0); x = 0;                                     // TDC / TAX / STX $0E
      for (;;) {
        int v = aiInd(s, 0x0A, aiBase(c, s[BR_TARGET_LIST + x] << 1));     // LDA ($0A),Y, Y = the seat's block
        if (op == AIC_STAT_AT_LEAST ? v >= s[0x08] : v <= s[0x08]) break;  // 9167 BCS / 9234 BEQ-BCC
        s[0x0E]++; x = aiW(s, 0x0E);                               // INC $0E / LDX $0E
        if (s[0x0E] >= s[BR_TARGET_COUNT]) AIFAIL();
      }
      aiAE21(s);                                                   // on the unmarked list (9178 / 9247)
      if (s[BR_AI_COMMIT_STATE] != 0) AIFAIL();
      aiAEFD(s); AICOMMIT(); return;
    }
    case AIC_STAT_HAS_ANY_BIT: {                                  // C1/918E: a block byte's bits (BIT)
      aiAC14(c);
      if (s[BR_TARGET_COUNT] == 0) AIFAIL();
      if (s[BR_TARGET_COUNT] != 1) {                                       // 919A: the first entry the ring $B23A names
        int rx = 0, y = 0, hit = 0;
        for (;;) {
          if (s[BR_AI_SLOT_RING + rx] == s[BR_TARGET_LIST + y]) { hit = 1; break; }
          y++; if (y < s[BR_TARGET_COUNT]) continue;
          y = 0; rx++; if (rx < 8) continue;
          break;
        }
        if (!hit) AIFAIL();
        s[BR_TARGET_LIST] = s[BR_TARGET_LIST + y];                                 // 91B6-91B9
      }
      aiAdd(s, BR_AI_SCRIPT_PTR, 1); s[0x0A] = aiCC(c, aiW(s, BR_AI_SCRIPT_PTR)); s[0x0B] = 0;
      s[0x08] = aiInd(s, 0x0A, aiBase(c, s[BR_TARGET_LIST] << 1));         // 91CC-91DD
      aiAdd(s, BR_AI_SCRIPT_PTR, 1);
      if (!(aiCC(c, aiW(s, BR_AI_SCRIPT_PTR)) & s[0x08])) AIFAIL();          // 91E6 LDA / BIT $08 / BEQ
      AICOMMIT(); return;
    }
    case AIC_HIT_BY_TECH: case AIC_HIT_BY_TECH_ID: {              // C1/942A / C1/9474: $B19E's high nibble (+$B19F)
      x = aiW(s, BR_AI_SCRIPT_PTR);
      int pol;
      if (op == AIC_HIT_BY_TECH) { s[0x02] = aiCC(c, x + 3); pol = s[0x02]; }
      else { s[0x04] = aiCC(c, x + 3); s[0x02] = aiCC(c, x + 2); pol = s[0x04]; }
      int a = aiCC(c, x + 1);
      if (a == 0) s[0x00] = 0x40; else if (a == 1) s[0x00] = 0x50; else AIFAIL();
      int ok;
      if (!pol) ok = (s[BR_ENEMY_HIT_BY + k4] & 0xF0) == s[0x00] && (op == AIC_HIT_BY_TECH ||
          s[BR_ENEMY_HIT_BY + 1 + k4] == s[0x02]);
      else      ok = (s[BR_ENEMY_HIT_BY + k4] & 0xF0) != s[0x00] && (op == AIC_HIT_BY_TECH ||
          s[BR_ENEMY_HIT_BY + 1 + k4] != s[0x02]);
      if (ok) { AICOMMIT(); return; }
      AIFAIL();
    }
    case AIC_HIT_BY_FLAG_10: {                                    // C1/94D2: $B19E bit 4
      x = aiW(s, BR_AI_SCRIPT_PTR);
      s[0x02] = aiCC(c, x + 3);
      s[0x00] = (uint8_t)((aiCC(c, x + 1) & 0x01) << 4);
      int d = (s[BR_ENEMY_HIT_BY + k4] & 0x10) ^ s[0x00];
      if (s[0x02] == 0 ? d == 0 : d != 0) { AICOMMIT(); return; }
      AIFAIL();
    }
    case AIC_HIT_BY_CHARACTER: {                                  // C1/9514
      x = aiW(s, BR_AI_SCRIPT_PTR);
      s[0x04] = aiCC(c, x + 3); s[0x02] = aiCC(c, x + 2); s[0x00] = aiCC(c, x + 1);
      int e = s[BR_ENEMY_HIT_BY + k4], ok;
      if (e & 0x10) AIFAIL();                                     // 953B / 9551 / 9567: bit 4 fails every arm
      if (s[0x02] == 0) ok = (s[0x04] == 0) ? s[BR_STAGED_ID + (e & 0x0F)] == s[0x00]   // 953F AND #0F / TAX
                                            : s[BR_STAGED_ID] != s[0x00];               // 9551's AND #10 left 0: X = 0
      else ok = (s[0x04] != 0);                                   // 956B `LDA $04`: 0 -> none of 1/2/5; else the
      if (ok) { AICOMMIT(); return; }                             //   957F chain commits on every value
      AIFAIL();
    }
    case AIC_HIT_BY_ELEMENT: {                                    // C1/959A: $B1A0's bits
      x = aiW(s, BR_AI_SCRIPT_PTR);
      s[0x04] = aiCC(c, x + 3); s[0x02] = aiCC(c, x + 1);
      int all = (s[BR_ENEMY_HIT_BY + 2 + k4] & s[0x02]) == s[0x02];
      if (s[0x04] == 0 ? all : !all) { AICOMMIT(); return; }
      AIFAIL();
    }
    case AIC_CHANCE: {                                            // C1/95DA: rand(0..99) below the operand
      s[0x00] = aiCC(c, aiW(s, BR_AI_SCRIPT_PTR) + 1);
      int r = battleRng(s, c->rom, 0x63);                          // 95E4 TDC / TAX / LDA #64 / JSR C1/AF22
      if (r < s[0x00]) { AICOMMIT(); return; }
      AIFAIL();
    }
    case AIC_STAT_EQUALS: case AIC_STAT_EQUALS_23: case AIC_STAT_EQUALS_24: case AIC_STAT_EQUALS_25: case AIC_STAT_EQUALS_26:
    case AIC_STAT_EQUALS_27: case AIC_STAT_EQUALS_28: {   // C1/95FA: a block byte equal
      aiAdd(s, BR_AI_SCRIPT_PTR, 1); s[0x08] = aiCC(c, aiW(s, BR_AI_SCRIPT_PTR));
      aiAC14(c);                                                   // the value is the next byte (+2)
      if (s[BR_TARGET_COUNT] == 0) AIFAIL();
      s[0x0A] = aiCC(c, aiW(s, BR_AI_SCRIPT_PTR) + 1);                       // 960F -- eight bits: $0B is whatever it held
      aiWs(s, 0x0E, 0); x = 0;                                     // 9618 TDC / TAX / STX $0E
      for (;;) {
        x = (s[BR_TARGET_LIST + x] << 1) & 0xFFFF;                         // 961C LDA $AECC,X / ASL / TAX -- and X keeps it:
        if (aiInd(s, 0x0A, aiBase(c, x)) == s[0x08]) break;        //   9631-9638 never reload X from $0E
        s[0x0E]++;
        if (s[0x0E] >= s[BR_TARGET_COUNT]) AIFAIL();
      }
      aiAE21(s);
      if (s[BR_AI_COMMIT_STATE] != 0) AIFAIL();
      aiAEFD(s); AICOMMIT(); return;
    }
    case AIC_NO_OTHER_ID_STANDING: {                              // C1/9656: another enemy than id $08
      aiAdd(s, BR_AI_SCRIPT_PTR, 1); x = aiW(s, BR_AI_SCRIPT_PTR);
      s[0x08] = aiCC(c, x); s[0x0A] = aiCC(c, x + 1); s[0x0C] = aiCC(c, x + 2);
      for (x = 0;;) {
        int a = s[BR_ENEMY_ALIVE_ID + x];
        if (a != 0xFF && a != s[0x08] && (s[0x0A] == 0 || (x & 0xFF) != s[BR_AI_EVAL_SLOT])) {   // 9677-9694
          if (s[0x0C] == 0) AIFAIL();                              // 9696
          AICOMMIT(); return;
        }
        x++;                                                       // 967F INX / TXA / CMP $AEC6 / BNE
        if ((x & 0xFF) == s[BR_ENEMY_SLOT_COUNT]) break;
      }
      if (s[0x0A] == 0) { AICOMMIT(); return; }                    // 9686
      AIFAIL();
    }
    case AIC_PC_COUNT_AT_MOST: {                                  // C1/96A5: fewer PCs than the operand + 1
      aiAdd(s, BR_AI_SCRIPT_PTR, 1);
      s[0x08] = (uint8_t)(aiCC(c, aiW(s, BR_AI_SCRIPT_PTR)) + 1);
      int y = 0;
      for (x = 0; x < 3; x++) if (s[BR_ROSTER_ID + x] != 0xFF) y++;
      if (y < s[0x08]) { AICOMMIT(); return; }
      AIFAIL();
    }
    case AIC_CHARACTER_IN_PARTY: {                                // C1/96D4 -- ends $AF24 = 1 on every path
      aiAC14(c);
      if (s[BR_TARGET_COUNT] != 0) {
        aiAdd(s, BR_AI_SCRIPT_PTR, 1); x = aiW(s, BR_AI_SCRIPT_PTR);
        s[0x08] = aiCC(c, x); s[0x0A] = aiCC(c, x + 1);
        int i, found = 0;
        for (i = 0; i < 3; i++) if (s[BR_TARGET_LIST] == s[BR_STAGED_ID + i]) { found = 1; break; }
        int com = found ? (s[0x0A] != 1 && (s[0x08] == 1 || s[BR_ROSTER_ID + i] != 0xFF))   // 9702-9717
                        : (s[0x0A] != 0);                                            // 9719-971D
        if (com) AICOMMIT();
      }
      s[BR_AI_COMMIT_STATE] = 1; return;                                       // 9722, after the commit too
    }
    case AIC_TARGET_GONE: {                                       // C1/9728: the target's enemy id absent
      aiAC14(c);                                                   // (no count test)
      aiAdd(s, BR_AI_SCRIPT_PTR, 2);
      s[0x0A] = aiCC(c, aiW(s, BR_AI_SCRIPT_PTR));
      int gone = s[BR_ENEMY_ALIVE_ID + s[BR_TARGET_LIST]] == 0xFF;
      if (gone ? s[0x0A] != 0 : s[0x0A] == 0) { AICOMMIT(); return; }
      AIFAIL();
    }
    case AIC_ALWAYS_THEN_GO_ON:                                   // C1/975C: commit, then $AF24 = 1
      AICOMMIT(); s[BR_AI_COMMIT_STATE] = 1; return;
    case AIC_SELF_DYING:                                          // C1/97AB
      if (s[BR_DYING_MARK + 3 + k]) { AICOMMIT(); return; }
      AIFAIL();
    case AIC_SELF_HIDDEN:                                         // C1/97C0
      if (s[BR_ENEMY_HIDDEN_FLAGS + k]) { AICOMMIT(); return; }
      AIFAIL();
    case AIC_TARGET_ATB_RELOAD_BELOW: {                           // C1/97D5: the target's $B158 against the operand
      aiAC14(c);
      x = aiW(s, BR_AI_SCRIPT_PTR);
      s[0x08] = aiCC(c, x + 1); s[0x09] = aiCC(c, x + 2);
      int v = s[BR_ATB_RELOAD + s[BR_TARGET_LIST]];
      if (s[0x09] == 0 ? v < s[0x08] : v >= s[0x08]) { aiCommit(c); if (c->stopped) return; }
      else s[BR_AI_COMMIT_STATE] = 1;
      s[0x09] = 0;                                                 // 980D STZ $09 -- both paths
      return;
    }
    case AIC_TARGET_WITHIN_32: case AIC_TARGET_WITHIN_48:         // C1/925D / C1/9765: the target at +1 within 32 / 48 px
      // `JSR C1/AC14` (the target, +1 byte), none -> fail; then C1/2986 with $986E = 04 or 0E: the dist^2 between
      // the feet; the +2 byte is the polarity (00 -> pass when within). battle_counter_gating.md sec. 1.
      aiAC14(c);
      if (!s[BR_TARGET_COUNT]) AIFAIL();                                    // 9260-9263 / 9768-976B
      s[BR_POS_SELF] = (uint8_t)(s[BR_AI_EVAL_SLOT] + 3);                         // 9265-926B
      s[BR_POS_SUBMODE] = op == AIC_TARGET_WITHIN_32 ? 0x04 : 0x0E;         // 926E-9270
      s[BR_POS_OTHER] = s[BR_TARGET_LIST];                                        // 9273-9276
      aiPos2986(c);                                                 // 9279 LDA #05 / JSR C1/0003
      if (aiCC(c, aiW(s, BR_AI_SCRIPT_PTR) + 1) ? !s[BR_RANGE_VERDICT] : s[BR_RANGE_VERDICT]) AIFAIL();   // 927E-9291
      s[BR_TARGET_COUNT] = 1;                                                // 9293-9295
      AICOMMIT();                                                   // 9298 JSR C1/8C3E
      return;
    case AIC_TARGET_SAME_ROW: case AIC_TARGET_BELOW_OR_RIGHT: {   // C1/92A3 / C1/9314: mark the targets in range of self
      // 0D: $986E = 05, |dy| <= 20; 0E: $986E = the +3 byte + 6 (06: self above, 07: self left of the entry). Each list
      // entry but self goes through C1/2986; a 0 marks it (bit 7) and counts it in $0C; then $AECB = $0C, C1/AE21, and on
      // a reduced list the polarity at +1 against the last entry's $9872. Neither appears in a script (the census of
      // CC/8B08): only the condition sweep reaches them. A list that is empty leaves $AF24 as it was (92A9 -> RTS).
      aiAC14(c);
      if (!s[BR_TARGET_COUNT]) return;                                       // 92A9 / 931A
      int sub = op == AIC_TARGET_SAME_ROW ? 0x05 : (aiCC(c, aiW(s, BR_AI_SCRIPT_PTR) + 2) + 6) & 0xFF;  // 92B8 / 931C-9326 `LDA $CC0002,X` (cursor on +1)
      if (sub == 0x08 || sub > 0x0C) {                              // C1/2C02's path test and the table's tail: not ported
        c->unported |= 2;
        if (c->h) battleAiTraceUnknown(c->h, "cond", (uint8_t)op);
        AIFAIL();
      }
      s[BR_POS_SUBMODE] = (uint8_t)sub;
      s[BR_POS_SELF] = (uint8_t)(s[BR_AI_EVAL_SLOT] + 3); s[0x0E] = s[BR_POS_SELF]; s[0x0F] = 0;   // 92AB-92B6 / 9329-9334
      aiWs(s, 0x0A, 0); aiWs(s, 0x0C, 0);                           // 92BD TDC / TAX / STX $0A / STX $0C
      do {
        x = aiW(s, 0x0A);
        int e = s[BR_TARGET_LIST + x];
        if (e != s[0x0E]) {                                         // 92C8 CMP $0E / BEQ
          s[BR_POS_OTHER] = (uint8_t)e;
          aiPos2986(c);                                             // 92CF LDA #05 / JSR C1/0003
          if (!s[BR_RANGE_VERDICT]) { s[BR_TARGET_LIST + x] |= 0x80; s[0x0C]++; }     // 92D4-92E3
        }
        s[0x0A]++;                                                  // 92E5 INC $0A (8-bit)
      } while (s[0x0A] < s[BR_TARGET_COUNT]);                                // 92E7-92EC
      s[BR_TARGET_COUNT] = s[0x0C];                                          // 92EE-92F0
      aiAE21(s);                                                    // 92F3
      if (s[BR_AI_COMMIT_STATE]) return;                                        // 92F6-92F9
      if (aiCC(c, aiW(s, BR_AI_SCRIPT_PTR) + 1) ? !s[BR_RANGE_VERDICT] : s[BR_RANGE_VERDICT]) return;   // 92FB-930E
      AICOMMIT();                                                   // 9310 JSR C1/8C3E
      return;
    }
    case AIC_SELF_SCREEN_AREA: {                                  // C1/93E6: where this enemy stands on the screen
      // +3 / +2 pick the sub-mode: 00/00 -> 09, 00/x -> 0A, x/x -> 0B, x/00 -> 0C (pass, $9872 = 0: Y >= 80, Y < 80,
      // X >= B0, X < 50). $9870 is whatever it held (the head mirrors that seat too). Pass: C1/8C3E; else $AF24 = 1.
      // One script: F8's `10 00 01 01`.
      x = aiW(s, BR_AI_SCRIPT_PTR);
      int b3 = aiCC(c, x + 3), b2 = aiCC(c, x + 2);                 // 93E9 / 93EF / 93FD
      s[BR_POS_SUBMODE] = b3 ? (b2 ? 0x0B : 0x0C) : (b2 ? 0x0A : 0x09);     // 93F5-9409
      s[BR_POS_SELF] = (uint8_t)(s[BR_AI_EVAL_SLOT] + 3);                         // 940C-9412
      aiPos2986(c);                                                 // 9415 LDA #05 / JSR C1/0003
      if (s[BR_RANGE_VERDICT]) AIFAIL();                                      // 941A-941D -> 9424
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
  int raw = s[BR_ACTION_TARGET], t = battleTargetRedirect(s, raw);
  fprintf(stderr, "aitarget f%d val=%02X atk=%d n=%02X list=%02X %02X %02X ad8e=%02X %02X %02X ad8d=%02X B2AE=%02X "
                  "seat=%d\n", c->h->frames, aiCC(c, aiW(s, BR_AI_SCRIPT_PTR)), k + 3, s[BR_TARGET_COUNT], s[BR_TARGET_LIST], s[BR_TARGET_LIST + 1], s[BR_TARGET_LIST + 2],
          s[BR_RESOLVED_TARGETS], s[BR_RESOLVED_TARGETS + 1], s[BR_RESOLVED_TARGETS + 2], s[BR_RESOLVED_TARGET_COUNT], raw, t == 0xFF ? battleLeadPc(s) : t);
}
static void aiArmMove(BtAi* c, int k) {
  uint8_t* s = c->s;
  int t = battleTargetRedirect(s, s[BR_TARGET_LIST]);
  if (t == 0xFF) t = battleLeadPc(s);                             // the port's mover needs a seat; $5E15 keeps the FF
  battleMoveArm(c->h, k, s[BR_ENEMY_TURN_P2], t);
  s[BR_ENEMY_TARGET_REQ + k] = s[BR_TARGET_LIST];                                      // 9836 / 9894 STA $5E15,X -- the list's first entry
}
static int aiEvalOp(BtAi* c, int op) {
  uint8_t* s = c->s;
  int k = s[BR_AI_EVAL_SLOT], x;
  switch (op) {
    case AIE_MOVE:                                                // C1/9810: a move
      aiAdd(s, BR_AI_SCRIPT_PTR, 1); aiAC14(c); aiTargetTrace(c, k);         // the targeting value at +2
      aiAdd(s, BR_AI_SCRIPT_PTR, 1); s[BR_ENEMY_TURN_P2] = aiCC(c, aiW(s, BR_AI_SCRIPT_PTR));    // the mode at +3
      s[BR_ENEMY_MOVE_REQ + k] = s[BR_ENEMY_TURN_P2]; s[BR_ENEMY_TARGET_REQ + k] = s[BR_TARGET_LIST];        // 982D-9836
      if (c->h) aiArmMove(c, k);
      return 0;
    case AIE_ATTACK: case AIE_TECH:                               // C1/983A: an attack / a tech
      aiAdd(s, BR_AI_SCRIPT_PTR, 1); aiAC14(c); aiTargetTrace(c, k);
      if (s[BR_TARGET_COUNT] != 1) {
        int rx = 0, y = 0, hit = 0;
        if (s[BR_TARGET_COUNT] != 0)
          for (;;) {                                              // 984D-9867: the ring $B23A picks one
            if (s[BR_AI_SLOT_RING + rx] == s[BR_TARGET_LIST + y]) { hit = 1; break; }
            y++; if (y < s[BR_TARGET_COUNT]) continue;
            y = 0; rx++; if (rx < 8) continue;
            break;
          }
        if (!hit) { s[BR_AI_REEVAL_MARK + k] = 0xFF; s[BR_AI_COMMIT_STATE] = 2; return 0; }   // 98B4-98C0: no target -> re-eval
        s[BR_TARGET_LIST] = s[BR_TARGET_LIST + y];                                 // 9869-986C
      }
      if (s[BR_ENEMY_TURN_OP] == AIE_TECH) {                                // 986F-9874
        s[BR_AI_STORED_TARGET + k] = s[BR_TARGET_LIST];                                 // 989E-98A1
        aiAdd(s, BR_AI_SCRIPT_PTR, 2);                                       // 98A4-98AF
        return 0;
      }
      aiAdd(s, BR_AI_SCRIPT_PTR, 1); s[BR_ENEMY_TURN_P2] = aiCC(c, aiW(s, BR_AI_SCRIPT_PTR));    // 9876-9881
      aiWs(s, 0x0C, k);                                            // 9889 STX $0C
      s[BR_ENEMY_MOVE_REQ + k] = s[BR_ENEMY_TURN_P2]; s[BR_ENEMY_TARGET_REQ + k] = s[BR_TARGET_LIST];        // 988B-9894
      if (c->h) { aiArmMove(c, k); if (s[BR_ENEMY_TURN_P2] == 0) c->h->mvFacing[k] = 1; }   // no movement: face front
      return 0;
    case AIE_RANDOM_ENTRY: {                                      // C1/98C5: the random branch
      aiAdd(s, BR_AI_SCRIPT_PTR, 1); aiWs(s, BR_AI_SECTION_ENTRY, aiW(s, BR_AI_SCRIPT_PTR));        // 98C7-98CE
      int roll = battleRng(s, c->rom, 0x63);                       // 98D1-98D5 (AF22 returns X = the $2C it kept)
      x = aiW(s, 0x2C);
      s[0x0A] = (uint8_t)roll;                                     // 98D8
      static const uint8_t cut[3] = { 0x19, 0x32, 0x4B };          // 98DA / 98FE / 9922
      for (int i = 0; i < 3 && roll >= cut[i]; i++) {
        int p = aiW(s, BR_AI_SCRIPT_PTR);
        x = aiCC(c, p);                                            // LDA $CC0000,X / TAX
        p = (p + CtRomByte(c->rom, 0x400000L, (long)(ROM_AI_ACTION_LEN + x))) & 0xFFFF;          // LDA $FDBA4A,X / ADC $B1D2
        aiWs(s, BR_AI_SCRIPT_PTR, p); aiWs(s, BR_AI_SECTION_ENTRY, p);
      }
      aiWs(s, BR_AI_SCRIPT_PTR, x);                                          // 9944 STX $B1D2 -- a stale X (8C9D replaces it)
      int e = s[BR_ENEMY_TURN_P2];                                           // C1/ACCE
      s[0x0E] = (uint8_t)((e == 1 || e == 2) ? 0x04 : (e == 3 || e == 4) ? 0x0D : e);
      s[BR_ATTACK_HEADER + 2] = (uint8_t)((s[BR_ATTACK_HEADER + 2] & 0xF0) | s[0x0E]);         // 994E-9955
      return 1;
    }
    case AIE_TRANSFORM: case AIE_SET_STAT: case AIE_SET_STATS: case AIE_SET_STATS_TECH: case AIE_ADD_ATB_RELOAD: case AIE_ADD_STATS:
    case AIE_ADD_STATS_TECH:   // C1/9962 / 9979 / 99B4
      s[BR_AI_COMMIT_STATE] = 0; return 0;
    case AIE_LEAVE:                                               // C1/9967
      s[BR_ENEMY_TURN_P1] = aiCC(c, aiW(s, BR_AI_SCRIPT_PTR) + 1); return 0;
    case AIE_REVIVE: case AIE_REVIVE_SET_STATS:                   // C1/9981: anybody to revive?
      aiWs(s, 0x10, 0); aiWs(s, 0x0C, 0);
      do {
        x = aiW(s, 0x10);
        if (s[BR_ENEMY_ID + x] != 0xFF && s[BR_ENEMY_ALIVE_ID + x] == 0xFF && !(s[BR_ENEMY_HIDDEN_FLAGS + x] & 0x80)) s[0x0C]++;
        s[0x10]++;
      } while (s[0x10] < 8);
      if (s[0x0C] == 0) s[BR_AI_COMMIT_STATE] = 2;                             // 99A8-99B0
      return 0;
    case AIE_NOP_03: case AIE_RUN_ENTRIES: case AIE_NOP_06: case AIE_NOP_08: case AIE_DIE:  // RTS
    case AIE_ADD_STAT: case AIE_UPDATE_AI_STATE: case AIE_NOP_0E: case AIE_MESSAGE:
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
  int k = s[BR_AI_EVAL_SLOT], y, p, a;
  s[BR_AI_REEVAL_MARK + k] = s[BR_AI_COND_OP];                                      // 8C43-8C46
  if (s[BR_AI_COND_PAIR] == 0x80) return;                                  // 8C49-8C50: the first of two conditions
  if (c->sweep) { c->stopped = 1; return; }                       // --sweepaieval grades the walk up to here
  p = aiW(s, BR_AI_SCRIPT_PTR);
  do p = (p + 1) & 0xFFFF; while (aiCC(c, p) != 0xFE);            // 8C53-8C5D: the condition area's end
  aiWs(s, BR_AI_SECTION_ENTRY, (p + 1) & 0xFFFF);                              // 8C5F-8C60: the section's first entry
  y = (k << 1) & 0xFF;
  if (s[BR_COUNTER_ARMED]) {                                                // 8C64 BNE -> 8CD6 (the reactive walk)
    aiWs(s, BR_AI_SCRIPT_PTR, aiW(s, BR_AI_SECTION_ENTRY)); a = aiCC(c, aiW(s, BR_AI_SECTION_ENTRY));
    goto e0;
  }
  if (s[BR_AI_SECTION_WALK + k] != s[BR_AI_SECTION + k]) goto b2;                    // 8C6D-8C73: another section than last time
  if (aiCC(c, aiW(s, BR_AI_SECTION_ENTRY)) == AIE_RANDOM_ENTRY) aiWs(s, BR_AI_TURN_ENTRY + y, aiW(s, BR_AI_SECTION_ENTRY));  // 8C7A-8C88
 c9d:
  p = aiW(s, BR_AI_TURN_ENTRY + y);                                         // 8C9D-8CA5
  aiWs(s, BR_AI_COMMITTED_ENTRY + y, p); aiWs(s, BR_AI_SCRIPT_PTR, p);
  a = aiCC(c, p);
  if (!(a & 0x80)) goto e0;                                       // 8CAC BPL
 b2:
  k = s[BR_AI_EVAL_SLOT]; y = (k << 1) & 0xFF;
  s[BR_AI_SECTION + k] = s[BR_AI_SECTION_WALK + k];                                  // 8CB8-8CBB
  p = aiW(s, BR_AI_SECTION_ENTRY);
  aiWs(s, BR_AI_TURN_ENTRY + y, p); aiWs(s, BR_AI_COMMITTED_ENTRY + y, p); aiWs(s, BR_AI_SCRIPT_PTR, p);   // 8CC0-8CC9
  a = aiCC(c, p);
 e0:
  s[BR_ENEMY_TURN_OP] = (uint8_t)a;                                         // 8CE0
  if (a & 0x80) return;                                           // 8CE3 BMI -> 8CF8
  if (aiEvalOp(c, a)) {                                           // op 04 -> C1/8C90
    k = s[BR_AI_EVAL_SLOT]; y = (k << 1) & 0xFF;
    aiWs(s, BR_AI_TURN_ENTRY + y, aiW(s, BR_AI_SECTION_ENTRY));
    goto c9d;
  }
  if (s[BR_AI_EVAL_SLOT] < 8) s[BR_AI_EVALUATED + s[BR_AI_EVAL_SLOT]] = 1;                    // 8CEA-8CF5
}
// C1/AFD2 -- the walk, A = the enemy id.
static void aiWalk(BtAi* c, int id) {
  uint8_t* s = c->s;
  int t = ROM_AI_PTR_TABLE + ((id << 1) & 0xFFFF);                  // AFD2 REP #20 / ASL A / TAX
  int x = CtRomByte(c->rom, 0x400000L, (long)(t)) | (CtRomByte(c->rom, 0x400000L, (long)(t + 1)) << 8), p;
  aiWs(s, BR_AI_SCRIPT_PTR, x); aiWs(s, BR_AI_SECTION_PTR, x);                          // AFDA / AFDE
  aiWs(s, 0x0A, 0);                                                // AFE1 TDC / STA $0A (sixteen bits)
  for (int guard = 0; guard < 0x400; guard++) {
    s[BR_AI_COMMIT_STATE] = 0;                                                  // AFE6
    if (aiCC(c, x + 4) != 0xFE) s[BR_AI_COND_PAIR] = 1;                      // AFE9-AFF3
    aiB4AA(c);                                                      // AFF6
    p = aiW(s, BR_AI_SCRIPT_PTR);
    s[BR_AI_COND_OP] = aiCC(c, p);                                         // AFFD-B001
    aiCond(c, s[BR_AI_COND_OP]);                                           // B006 JSR ($B80D,X)
    if (c->stopped) return;
    if (s[BR_AI_COND_PAIR]) {                                                // B009-B021: the second condition
      p = (aiW(s, BR_AI_SECTION_PTR) + 4) & 0xFFFF; aiWs(s, BR_AI_SCRIPT_PTR, p);
      s[BR_AI_COND_OP] = aiCC(c, p);
      aiCond(c, s[BR_AI_COND_OP]);
      if (c->stopped) return;
    }
    int k = s[BR_AI_EVAL_SLOT];
    s[BR_AI_LAST_COMMIT_STATE + k] = s[BR_AI_COMMIT_STATE];                                      // B025-B02C
    if (s[BR_AI_COMMIT_STATE] == 2) s[BR_AI_EVALUATED + k] = 0;                          // B02F-B035
    if (s[BR_AI_COMMIT_STATE] == 0) break;                                      // B038 -> B08B
    s[BR_AI_REEVAL_MARK + k] = 0xFF;                                           // B03D-B044
    if (s[BR_AI_COMMIT_STATE] != 2) {                                           // B047-B05D
      s[BR_AI_COND_PAIR] = 0;
      p = aiW(s, BR_AI_SCRIPT_PTR);
      do p = (p + 1) & 0xFFFF; while (aiCC(c, p) != 0xFE);
      aiWs(s, BR_AI_SCRIPT_PTR, p);
    }
    s[BR_COUNTER_ARMED] = 0;                                                  // B060
    p = aiW(s, BR_AI_SCRIPT_PTR);
    do p = (p + 1) & 0xFFFF; while (aiCC(c, p) != 0xFE);           // B063-B06D: the entries' end
    p = (p + 1) & 0xFFFF; aiWs(s, BR_AI_SCRIPT_PTR, p);                       // B06F-B070
    if (aiCC(c, p) == 0xFF) break;                                  // B073-B079: block 1's end
    aiWs(s, BR_AI_SECTION_PTR, p);                                             // B07B
    s[BR_AI_SECTION_WALK + k]++;                                                // B082
    x = p;                                                          // B085 LDX $B1D2 / JMP C1/AFE6
  }
  s[BR_AI_SECTION_WALK + s[BR_AI_EVAL_SLOT]] = 0;                                        // B08B-B08F
}
// C1/8C09 -- every enemy slot not yet evaluated ($B2B6,X = 0) that is present ($AF02,X != FF or $AF15,X bit 7).
// Run at the boot (C1/80E8) and by C1/881C at the end of a turn's pass: an enemy whose last walk committed nothing
// ($AF24 = 2, or no section held) is walked again there, with its draws.
static void aiEvalAll(BtAi* c) {
  uint8_t* s = c->s;
  s[BR_AI_EVAL_SLOT] = 0;                                                    // 8C09 STZ $B252
  do {
    s[BR_AI_COND_PAIR] = 0;                                                  // 8C0C TDC / STA $B1CF
    int k = s[BR_AI_EVAL_SLOT];
    s[BR_AI_LAST_COMMIT_STATE + k] = 0; s[BR_AI_SECTION_WALK + k] = 0;                           // 8C14 / 8C17
    if (((s[BR_ENEMY_HIDDEN_FLAGS + k] & 0x80) || s[BR_ENEMY_ALIVE_ID + k] != 0xFF) && s[BR_AI_EVALUATED + k] == 0)
      aiWalk(c, s[BR_ENEMY_ALIVE_ID + k]);                                     // 8C2D-8C30
    s[BR_AI_EVAL_SLOT]++;                                                    // 8C33
  } while (s[BR_AI_EVAL_SLOT] < 8);                                          // 8C36-8C3B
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

// The turn (C1/8CF9 with $B2C0 = 0, from handler 12's C1/84D6): one entry per turn, the op's handler
// (C1/8D88 JSR ($B88D,X)) deciding through $B3B8 / $AF24. Returns the op of an action (01/02, BT_AI_ACT_HDR) with
// *tgt, else 0. battle_ai_interp.md sec. 17, 23 and "Source notes".
//
// FD/AB01 (op 01's C1/9A25) / FD/AAD2 (op 02's C1/9B1C): the action record's header, over CC/88CA (an enemy attack)
// or CC/6FCA (an enemy tech).
static void battleAiRecordHeader(uint8_t* s, const uint8_t* rom, int cls2, int act) {
  unsigned rec = (cls2 ? ROM_CLS2_ACT_REC : ROM_ENEMY_ACT_REC) + (unsigned)act * 11;
  s[BR_ACTION_REC_OFS] = (uint8_t)(act * 11); s[BR_ACTION_REC_OFS + 1] = (uint8_t)((act * 11) >> 8);   // AAD6-AAE3 / AB05-AB12
  s[BR_HIT_BY_STAGE] = CtRomByte(rom, 0x400000L, (long)(rec + 1)); s[BR_HIT_BY_STAGE + 1] = (uint8_t)act;                          // AAE9-AAF3 / AB18-AB22
  s[BR_HIT_BY_STAGE + 2] = CtRomByte(rom, 0x400000L, (long)(rec + 2)); s[BR_HIT_BY_STAGE + 3] = 0;                                     // AAF6-AAFD / AB25-AB2C
}
// C1/C1DD for an enemy attacker ($B18B >= 3), run by op 02's decode at C1/9AEB: the tech's victims from its group
// CC/86C9[$B18C * 2] and area byte CC/86CA[..] into $AD8E / $AD8D. battle_ai_interp.md sec. 24.
//
// C1/25A3 -- C1/1FDD's routine 0 (and 4), the band: one side's combatants inside a strip from the attacker ($9605)
// toward the target ($9606), half-width $9607 * 8 px. battle_ai_interp.md, "Source notes".
static int battleFootX(CtBattleHost* h, int c) { return h->mvInited ? (BT_LIVEX(h, c) & 0xFF) : h->mem[BR_FOOT_X + c]; }
static int battleFootY(CtBattleHost* h, int c) { return h->mvInited ? (BT_LIVEY(h, c) & 0xFF) : h->mem[BR_FOOT_Y + c]; }
void battleAreaBand25A3(CtBattleHost* h) {
  uint8_t* s = h->mem;
  int sc = (s[BR_AREA_SIZE] << 3) & 0xFF;                                     // 25A3-25A9 $AE
  int a = s[BR_AREA_ORIGIN], t = s[BR_AREA_TARGET];
  int d3 = battleFootX(h, a), d4 = battleFootY(h, a), d5 = battleFootX(h, t), d6 = battleFootY(h, t);   // 25AB-25C5
  int db = battleAtan2(d3, d4, d5, d6);                                 // 25C7 JSR C1/0222
  int p80 = battleTrigMul(db, sc), p81 = battleTrigMul((db + 0xC0) & 0xFF, sc);    // 25CA-25D7
  int p82 = battleTrigMul((db + 0x80) & 0xFF, sc), p83 = battleTrigMul((db + 0x40) & 0xFF, sc);   // 25D9-25EB
  p80 = (d3 + p80) & 0xFF; p81 = (d4 + p81) & 0xFF;                     // 25ED-25F9
  int w84 = db, w86 = (db + 0x40) & 0xFF, w88, w8A;                     // 25FB-2604
  if (!s[BR_AREA_FAR_EDGE]) { p82 = (d3 + p82) & 0xFF; p83 = (d4 + p83) & 0xFF; w88 = (db + 0xC0) & 0xFF; w8A = db; }   // 260B-2625
  else            { p82 = (d5 + p82) & 0xFF; p83 = (d6 + p83) & 0xFF; w88 = (db + 0x80) & 0xFF; w8A = (db + 0xC0) & 0xFF; }
  int wrap1 = w84 >= 0xC0, wrap2 = w88 >= 0xC0;                         // 2643-2655 $8C / $8D
  for (int i = 0; i < 12; i++) { s[BR_TARGET_CANDIDATES + i] = 0xFF; s[BR_TARGET_HIGHLIGHT + i] = 0xFF; }   // 2657 JSR C1/27D9
  int lo = 3, hi = 0x0B;                                                // 265A-266D
  if (s[BR_AREA_SIDE]) { lo = 0; hi = 3; }
  int y = 0;
  for (int x = lo; x < hi; x++) {                                       // 2677-26FB
    if (!s[BR_PRESENT + x] || (s[BR_HIDDEN + x] & 0x80) || s[BR_TARGET_DELISTED + x] || s[BR_EQUIP_STOLEN + x] || x == t) continue;
    int cx = battleFootX(h, x), cy = battleFootY(h, x);
    int b = battleAtan2(p80, p81, cx, cy);                              // 2691-26A3
    if (!wrap1 ? (b < w84 || w86 < b) : (w86 < b && b < w84)) continue; // 26A6-26C2
    b = battleAtan2(p82, p83, cx, cy);                                  // 26C4-26CC
    if (!wrap2 ? (b < w88 || w8A < b) : (w8A < b && b < w88)) continue; // 26CF-26EB
    s[BR_TARGET_CANDIDATES + 1 + y++] = (uint8_t)x;                                       // 26ED-26F2
  }
  if (s[BR_AREA_SIDE] ? (t < 3) : (t >= 3)) s[BR_TARGET_CANDIDATES] = (uint8_t)t;          // C1/27AD
  if (s[BR_TARGET_CANDIDATES] & 0x80)                                                 // C1/27C5
    for (int x = 0; x < 0x0B; x++) s[BR_TARGET_CANDIDATES + x] = s[BR_TARGET_CANDIDATES + 1 + x];
}
// C1/2701 -- C1/1FDD's routines 1 and 2, the radius: one side's combatants whose feet (>>4, C1/011A) lie within $9607
// of the centre $9605's (CC/FB6F squares, C1/2784-279C); the band's tail. battle_ai_interp.md, "Source notes".
void battleAreaRadius2701(CtBattleHost* h) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  int t = s[BR_AREA_ORIGIN];
  int cx = battleFootX(h, t) >> 4, cy = battleFootY(h, t) >> 4;          // 2701-2715 $80 / $82
  for (int i = 0; i < 12; i++) { s[BR_TARGET_CANDIDATES + i] = 0xFF; s[BR_TARGET_HIGHLIGHT + i] = 0xFF; }   // 2717 JSR C1/27D9
  int lo = 3, hi = 0x0B;                                                // 271A-272D $8E / $90
  if (s[BR_AREA_SIDE]) { lo = 0; hi = 3; }
  int y = 0;
  for (int x = lo; x < hi; x++) {                                       // 2737-27AB
    if (!s[BR_PRESENT + x] || (s[BR_HIDDEN + x] & 0x80) || s[BR_TARGET_DELISTED + x] || s[BR_EQUIP_STOLEN + x] || x == t) continue;
    int dx = (battleFootX(h, x) >> 4) - cx, dy = (battleFootY(h, x) >> 4) - cy;   // 2751-277F
    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    int sq = rom ? ((CtRomByte(rom, 0x400000L, (long)(ROM_SQUARES + dx)) + CtRomByte(rom, 0x400000L, (long)(ROM_SQUARES + dy))) & 0xFF) : dx * dx + dy * dy;   // 2784-2795
    if (sq <= s[BR_AREA_SIZE]) s[BR_TARGET_CANDIDATES + 1 + y++] = (uint8_t)x;                  // 2797-27A4
  }
  if (s[BR_AREA_SIDE] ? (t < 3) : (t >= 3)) s[BR_TARGET_CANDIDATES] = (uint8_t)t;          // C1/27AD
  if (s[BR_TARGET_CANDIDATES] & 0x80)                                                 // C1/27C5
    for (int x = 0; x < 0x0B; x++) s[BR_TARGET_CANDIDATES + x] = s[BR_TARGET_CANDIDATES + 1 + x];
}
// The sweep's entry point (ct.exe --sweepband25a3): the band on a bare $7E image, the feet read from $1D0C / $1D23.
void CtBattleAreaBandMem(uint8_t* mem) {
  static CtBattleHost h;
  memset(&h, 0, sizeof h);
  h.mem = mem;
  battleAreaBand25A3(&h);
}
// C1/C586-C730 -- the area pass of C1/C1DD: the record CC/2AB0[$0C] stages $9604-$9608 and picks C1/2986 or C1/1FDD.
// pcAtk < 0: an enemy's tech; else the PC caster's seat and pcTgt the target. Returns 0 for C1/C72B, 2 when a shape
// is not ported (the caller keeps its list), else 1. battle_ai_interp.md sec. 24.
//
// C1/2332 -- C1/1FDD's routine 6, the row: one side's combatants whose feet's y ($1D23) lies within $20 of the centre
// $9605's. battle_ai_interp.md, "Source notes".
static void battleAreaRow2332(CtBattleHost* h) {
  uint8_t* s = h->mem;
  int c = s[BR_AREA_ORIGIN], cy = battleFootY(h, c);
  int lo = cy - 0x20 < 0 ? 0 : cy - 0x20, hi = cy + 0x20 > 0xFF ? 0xFF : cy + 0x20;   // 2338-234D $85 / $87
  for (int i = 0; i < 12; i++) { s[BR_TARGET_CANDIDATES + i] = 0xFF; s[BR_TARGET_HIGHLIGHT + i] = 0xFF; }   // 234F JSR C1/27D9
  int x0 = 3, x1 = 0x0B;                                                // 2352-2365 $8E / $90
  if (s[BR_AREA_SIDE]) { x0 = 0; x1 = 3; }
  int y = 0;
  for (int x = x0; x < x1; x++) {                                       // 2367-239C
    if (x == c || !s[BR_PRESENT + x] || (s[BR_HIDDEN + x] & 0x80) || s[BR_TARGET_DELISTED + x] || s[BR_EQUIP_STOLEN + x]) continue;
    int fy = battleFootY(h, x);
    if (fy < lo || fy > hi) continue;                                   // 2383-238E
    s[BR_TARGET_CANDIDATES + 1 + y++] = (uint8_t)x;                                       // 2390-2395
  }
  s[BR_TARGET_CANDIDATES] = (uint8_t)c;                                               // 239E-23A0
}
int battleAreaC586(CtBattleHost* h, int area, int v3A, int pcAtk, int pcTgt) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  int rec = CtRomByte(rom, 0x400000L, (long)(ROM_AREA_REC_PTRS + area * 2)) | (CtRomByte(rom, 0x400000L, (long)(ROM_AREA_REC_PTRS + 1 + area * 2)) << 8);   // C586-C58E $3B
  int cnt = CtRomByte(rom, 0x400000L, (long)(ROM_BANK_CC + rec));                                        // C594 $14
  int r0A = 1, r0C = s[BR_CURRENT_ACTOR], r06 = s[BR_ACTION_TARGET], r00 = -1, r02 = -1;    // C27B; C59A JSR C1/C74C (C782-C78A)
  if (pcAtk >= 0) { r0A = 0; r0C = r00 = pcAtk; r06 = pcTgt; r02 = s[BR_COACTOR_SEAT]; }   // C248 STZ $0A; C759-C76D $00, $02 (participant 1:
                                                                         //   battleTechCoActors, the same C1/C74C)
  for (int k = 0, off = 1; k < cnt; k++, off += 3) {                    // the shapes, before anything is written
    int e3D = CtRomByte(rom, 0x400000L, (long)(ROM_BANK_CC + rec + off)), e04 = CtRomByte(rom, 0x400000L, (long)(0x0C0001 + rec + off)), fn = e04 & 0x7F;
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
    s[BR_AREA_SIDE] = (uint8_t)r0A; s[BR_AREA_SIZE] = (uint8_t)e08;
    if (fn == 1) { s[BR_AREA_ORIGIN] = (uint8_t)r06; s[BR_AREA_TARGET] = 0; s[BR_AREA_FAR_EDGE] = 0; }   // C1/C7A7: the target is the centre
    else if (fn == 4) { s[BR_AREA_ORIGIN] = (uint8_t)r02; s[BR_AREA_TARGET] = 0; s[BR_AREA_FAR_EDGE] = 0; }   // C1/C7E7: participant 1 ($02)
    else { s[BR_AREA_ORIGIN] = (uint8_t)(fn == 0 ? r00 : r0C); s[BR_AREA_TARGET] = (uint8_t)r06; s[BR_AREA_FAR_EDGE] = (uint8_t)e0E; }   // C78D / C813
    s[BR_AREA_TEST_KIND] = (uint8_t)e3D;                                           // C741 STA $99CC
    if (e3D == 1 || e3D == 2) battleAreaRadius2701(h);                  // C746 LDA #07 / JSR C1/0003 -> C1/1FDD[$99CC]:
    else if (e3D == 6) battleAreaRow2332(h);                            //   1, 2 the radius C1/2701; 6 the row C1/2332;
    else battleAreaBand25A3(h);                                         //   0, 4 the band C1/25A3
    int x = k * 0x0B, y = 0;                                            // C5FE-C60B $2C = $12 * 11 (C1/C90B)
    do {                                                                // C610-C638
      int v = s[BR_TARGET_CANDIDATES + x];
      if (!(v >= 3 && v != 0xFF && (s[BR_HIDDEN_FLAGS_BY_COMBATANT + v] & 0x80))) {
        s[BR_RESOLVED_TARGETS + x] = (uint8_t)v; s[BR_TARGET_LIST + x] = (uint8_t)v;
        if (v != 0xFF) y++;
      }
      x++;
    } while (x < 0x0B);
    s[BR_TARGET_COUNT] = (uint8_t)y; s[BR_RESOLVED_TARGET_COUNT] = (uint8_t)y;                     // C63A-C63E
  }
  if (v3A != 4 && s[BR_TARGET_CANDIDATES] == 0xFF && s[BR_TARGET_CANDIDATES + 1] == 0xFF) return 0;    // C659-C668 (an enemy: C66F -> C72B)
  if (v3A == 4) {                                                       // C6BC-C6D9
    for (int x = 0; x < 0x0B; x++)
      if (s[BR_RESOLVED_TARGETS + x] == 0xFF) { s[BR_RESOLVED_TARGETS + x] = s[BR_ACTION_TARGET]; s[BR_RESOLVED_TARGET_COUNT]++; break; }
  }
  if (v3A != 5) {                                                       // C6E2-C70F: squeeze out the absent
    int x = 0, guard = 0;
    for (;;) {
      if (++guard > 0x100) {                                            // (two absent ids at [9]/[10] spin the ROM's loop;
        fprintf(stderr, "enemyfx: C1/C6E2's squeeze did not end -- stopped\n");   //  no record reaches it)
        break;
      }
      int v = s[BR_RESOLVED_TARGETS + x], from;
      if (v == 0xFF) { x++; from = x; }
      else if (s[BR_ROSTER_ID + v] == 0xFF) from = x;
      else { if (++x >= 0x0B) break; continue; }
      if (from >= 0x0A) break;
      for (int yy = from; yy < 0x0A; yy++) s[BR_RESOLVED_TARGETS + yy] = s[BR_RESOLVED_TARGETS + 1 + yy];
    }
  }
  for (int x = 0; x < 0x0B; x++)                                        // C711-C726
    if (s[BR_RESOLVED_TARGETS + x] == 0xFF) { s[BR_RESOLVED_TARGET_COUNT] = (uint8_t)x; return 1; }
  return 0;                                                             // C723 -> C72B
}
static int battleEnemyVictimsC1DD(CtBattleHost* h, int atk) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  s[BR_ACTION_NO_TARGET] = 0;                                                  // C1DD-C1DE
  if (!rom) return 0;
  int act = s[BR_ACTION_REC_INDEX];
  battleTechParticipants(s, rom, act);                            // C1E1 JSR C1/CB93
  int x = (atk << 7) & 0xFFFF;
  int gated = 0;
  if (!(atk >= 3 && s[BR_DYING_MARK + atk]) && (s[(BR_COMBATANT_STATUS + x) & 0xFFFF] & 0x80)) gated = 1;   // C1F6-C207
  if (s[(BR_COMBATANT_STATUS + 1 + x) & 0xFFFF] & 0x86) gated = 1;                 // C20A-C211
  if (s[(BR_COMBATANT_STATUS + 2 + x) & 0xFFFF] & 0x18) gated = 1;                 // C214-C21B
  if ((s[(BR_COMBATANT_STATUS + 4 + x) & 0xFFFF] | s[(BR_COMBATANT_STATUS + 9 + x) & 0xFFFF]) & 0x80) gated = 1;   // C21E-C228
  int grp = CtRomByte(rom, 0x400000L, (long)(ROM_ENEMY_ACT_TARGETS + act * 2)), area = CtRomByte(rom, 0x400000L, (long)(0x0C86CA + act * 2));   // C27D-C287
  int n = s[BR_RESOLVED_TARGET_COUNT], v3A = 0, fail = gated;
  if (!fail) {
    if (grp == 0x08 || grp == 0x01) {                             // C437 -> C38F (foes) / C37B -> C44B (own side)
      int lo = (grp == 0x08) ? 0 : 3, hi = (grp == 0x08) ? 3 : 0x0B, y = 0;
      for (int i = lo; i < hi; i++) if (s[BR_ROSTER_ID + i] != 0xFF) s[BR_RESOLVED_TARGETS + y++] = (uint8_t)i;
      if (!y) fail = 1; else { n = y; v3A = 1; }
    } else if (grp == 0x04) {                                     // C3B8
      for (int i = 0; i < 3; i++) s[BR_RESOLVED_TARGETS + i] = (uint8_t)i;
      n = 3; v3A = 5;
    } else if (grp == 0x00 || grp == 0x05 || grp == 0x06 || grp == 0x03) {   // C348 / C3DD
      int tt = battleTargetRedirect(s, s[BR_ACTION_TARGET]);
      s[BR_RESOLVED_TARGETS] = (uint8_t)tt;
      int dead = (tt != 0xFF) && (s[battleBlock(tt) + 0x1D] & 0x80);
      if (grp == 0x03 ? !dead : dead) fail = 1;
      n = 1; v3A = (grp == 0x03) ? 5 : 0;
    } else if (grp == 0x07 || (grp >= 0x0B && grp <= 0x0F) || grp == 0x12 || grp == 0x1A) {
      // C423 (07) / C506 (0B-0F, 12, 1A): JSR C1/C82D, an enemy attacker's arm C1/C8A8 -- no PC left -> C1/C72B; $B2AE's
      // $AEFF FF -> a PC at random (`LDA #03 / JSR C1/AF22` until present) into $B2AE / $AD8E, $AD8D = 1. Then $3A = 0
      // (07, C432) or 2 (the others, C511).
      if (s[BR_ROSTER_ID] == 0xFF && s[BR_ROSTER_ID + 1] == 0xFF && s[BR_ROSTER_ID + 2] == 0xFF) fail = 1;   // C8A8-C8BD
      else if (s[BR_ROSTER_ID + s[BR_ACTION_TARGET]] == 0xFF) {
        int r;
        do { r = battleRng(s, rom, 2); } while (s[BR_ROSTER_ID + r] == 0xFF);   // C8CC-C8D9
        s[BR_ACTION_TARGET] = (uint8_t)r; s[BR_RESOLVED_TARGETS] = (uint8_t)r; n = 1;
      }
      v3A = (grp == 0x07) ? 0 : 2;
    } else if (grp == 0x10 || grp == 0x11 || grp == 0x13 || grp == 0x14 || grp == 0x15 || grp == 0x1B) {
      v3A = 3;                                                    // C518-C536: the list as the decode left it
    } else if (grp == 0x0A) {
      v3A = 1;                                                    // C538-C540
    } else if (grp == 0x32) {                                     // C542-C55D
      s[BR_RESOLVED_TARGETS] = (uint8_t)battleTargetRedirect(s, s[BR_ACTION_TARGET]); n = 1;
      v3A = 4;
    }
  }
  if (fail) { s[BR_ACTION_NO_TARGET] = 1; return 0; }                          // C1/C72B
  s[BR_RESOLVED_TARGET_COUNT] = (uint8_t)n;
  if (v3A == 0 || v3A == 2) s[BR_RESOLVED_TARGETS] = (uint8_t)battleTargetRedirect(s, s[BR_ACTION_TARGET]);   // C55F-C570
  s[BR_ACTION_NO_TARGET] = 0;                                                  // C57A STZ $12 / C57C STZ $AF23
  if (area && !battleAreaC586(h, area, v3A, -1, 0)) { s[BR_ACTION_NO_TARGET] = 1; return 0; }   // C57F LDA $0C / BNE -> C586
  n = s[BR_RESOLVED_TARGET_COUNT];
  h->aiTurnTgtN = n < 1 ? 1 : (n > 8 ? 8 : n);
  for (int i = 0; i < h->aiTurnTgtN; i++) h->aiTurnTgtList[i] = s[BR_RESOLVED_TARGETS + i];
  return n;
}
// =================================================================================================
// C1/8D88 JSR ($B88D,X) -- the turn handlers, C1/B88D[op] for ops 00-16, as the ROM runs them on WRAM; the verdict is
// left in $B3B8 / $AF24, c->msg is a JSL CD/0033's A. battle_ai_interp.md sec. 23.
// Addresses below are bank $C1 unless marked; `+n` = the script byte n past the entry's op.

// C1/AC89 -- `CLC / LDA $AEC8 / JSR C1/AC89` at the end of an action's decode: the attacker's seat into $B18E, the class
// bits by $AEE3 (00: $B18F = 0; 01: $B18E |= 80, $B18F = 0, $AEEB = 4; 02: $B18E |= 40, $B18F = $0E), and `STA $10`.
static void aiAC89(uint8_t* s) {
  s[BR_HIT_BY_STAGE] = (uint8_t)(((s[BR_ENEMY_TURN_SLOT] + 3) & 0xFF) | s[BR_HIT_BY_STAGE]);   // AC89 CLC / ADC #03 / ORA $B18E / STA $B18E
  s[BR_HIT_BY_STAGE + 3] = 0;                                                  // AC92 STZ $B191
  int op = s[BR_ENEMY_TURN_OP];
  if (op == AIT_MOVE) s[BR_HIT_BY_STAGE + 1] = 0;                              // AC9C
  else if (op == AIT_ATTACK) { s[BR_HIT_BY_STAGE] |= 0x80; s[BR_HIT_BY_STAGE + 1] = 0; s[BR_ATTACK_HEADER + 5] = 0x04; }  // ACA5-ACB2
  else if (op == AIT_TECH) { s[BR_HIT_BY_STAGE] |= 0x40; s[BR_HIT_BY_STAGE + 1] = s[0x0E]; }          // ACBB-ACC5
  s[0x10] = s[BR_HIT_BY_STAGE];                                            // ACC8 LDA $B18E / STA $10
}
// C1/ACCE -- $0E = $AEE5 mapped: 1, 2 -> 04; 3, 4 -> 0D; anything else stands.
static void aiACCE(uint8_t* s) {
  int e = s[BR_ENEMY_TURN_P2];
  s[0x0E] = (uint8_t)((e == 1 || e == 2) ? 0x04 : (e == 3 || e == 4) ? 0x0D : e);
}
// C1/AD35 -- the other victims' bits: `$AE99 = OR of $8000 >> $AECC[k]` for k = count-1 .. 1 (the first entry is C1/AD09's),
// counting down in $02, shifting through $00 (16-bit DEC: it ends at 0). `carry` is the processor's carry on entry; the
// routine returns it as it leaves it (each LSR sets it: 0 for a seat 1-15 and FF, 1 for seat 16, untouched for seat 0).
int aiAD35(uint8_t* s, int carry) {
  s[BR_OTHER_TARGETS_MASK] = 0; s[BR_OTHER_TARGETS_MASK + 1] = 0;                                   // AD35 TDC / TAX / STX $AE99
  if (s[BR_TARGET_COUNT] == 0) return carry;                               // AD3A LDA $AECB / BEQ ->AD67
  s[0x02] = s[BR_TARGET_COUNT];                                            // AD3F STA $02
  unsigned w = 0;
  for (;;) {
    s[0x02]--;                                                    // AD41 DEC $02 / LDA $02 / BEQ ->AD67
    if (s[0x02] == 0) break;
    int seat = s[BR_TARGET_LIST + s[0x02]];                               // AD47 TAX / LDA $AECC,X / TAX / STX $00
    unsigned v = 0x8000;
    for (int k = 0; k < seat; k++) { carry = v & 1; v >>= 1; }    // AD53 LDX $00 / BEQ / LSR A / DEC $00 / BRA
    s[0x00] = 0; s[0x01] = 0;                                     //   (the count DECs to 0)
    w |= v;                                                       // AD5C ORA $AE99 / STA $AE99
    s[BR_OTHER_TARGETS_MASK] = (uint8_t)w; s[BR_OTHER_TARGETS_MASK + 1] = (uint8_t)(w >> 8);
  }
  return carry;
}
// FD/AB01 (an attack, CC/88CA) / FD/AAD2 (a tech, CC/6FCA) whole: `LDA $B18C / TAX / STX $28 / LDA #0B / TAX / STX $2A /
// JSL C1/FDBF` (C1/C90B, the multiply: $2C/$2E and the rotated $2A, whose bit 0 is the caller's carry) / `LDX $2C / STX
// $B2C3`, then the header bytes as battleAiRecordHeader writes them.
static void aiRecordHeaderRom(uint8_t* s, const uint8_t* rom, int cls2, int carry) {
  aiWs(s, 0x28, s[BR_ACTION_REC_INDEX]); aiWs(s, 0x2A, 0x0B);                  // B = 0 at both call sites (the decode's TDCs)
  battleMul16(s, carry);
  s[BR_ACTION_REC_OFS] = s[0x2C]; s[BR_ACTION_REC_OFS + 1] = s[0x2D];
  battleAiRecordHeader(s, rom, cls2, s[BR_ACTION_REC_INDEX]);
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
static int aiActorBase(const BtAi* c) { return aiBase(c, (c->s[BR_CURRENT_ACTOR] << 1) & 0xFF); }
// `LDX $B1D2 / LDA $CC00nn,X / TAX / STX $0E` (16-bit: $0F = B = 0) then `LDX $B1D2 / LDA $CC00mm,X` -> STA ($0E),Y or
// C1/A3D1 -- the block-byte stores of ops 11 / 12 / 14 / 15 / 16 (FD/A990), `n` pairs from +first.
static void aiBlockStores(BtAi* c, int y, int first, int n, int clamp) {
  uint8_t* s = c->s;
  for (int k = 0; k < n; k++) {
    int x = aiW(s, BR_AI_SCRIPT_PTR);
    aiWs(s, 0x0E, aiCC(c, x + first + 2 * k));
    if (clamp) { s[0x10] = aiCC(c, x + first + 2 * k + 1); aiA3D1(s, y); }   // STA $10 / JSR C1/A3D1
    else s[(aiW(s, 0x0E) + y) & 0x1FFFF] = aiCC(c, x + first + 2 * k + 1);    // STA ($0E),Y
  }
}
// FD/B438 -- an enemy slot's block ($5FAD + slot * $80) loaded from its record, CC/4700 + id * 23 (id = $AF0D,X).
// Called by op 07's arrival (C1/9C30) and the revive loop (C1/9EDA, FD/AA2E). battle_ai_interp.md, "Source notes".
static void aiFDB438(uint8_t* s, const uint8_t* rom, int x) {
  int id = s[BR_ENEMY_ID + x];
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
// C1/9E98-9F28 (op 10) = FD/A9EC-AA7A (op 16's FD/A990) -- the revive loop over the eight enemy slots: one set
// ($AF0D), gone ($AF02 = FF) and not hidden ($AF15 bit 7) comes back; HP by the mode $0E: 1 -> max/2, 2 -> max/4,
// 3 -> 1. battle_ai_interp.md, "Source notes".
static void aiReviveLoop(BtAi* c) {
  uint8_t* s = c->s;
  aiWs(s, 0x10, 0); aiWs(s, 0x0C, 0);                             // TDC / TAX / STX $10 / STX $0C
  do {
    int x = aiW(s, 0x10);
    if (s[BR_ENEMY_ID + x] != 0xFF && s[BR_ENEMY_ALIVE_ID + x] == 0xFF && !(s[BR_ENEMY_HIDDEN_FLAGS + x] & 0x80)) {
      s[BR_TARGET_LIST + aiW(s, 0x0C)] = (uint8_t)(x + 3);                // LDY $0C / TXA / CLC / ADC #03 / STA $AECC,Y
      s[0x0C]++;                                                  // INC $0C
      s[BR_ENEMY_ALIVE_ID + x] = s[BR_ENEMY_ID + x];
      s[BR_ATB_TIMER + 3 + x] = s[BR_ATB_RELOAD + 3 + x];
      s[BR_AI_SECTION + x] = 0xFF;
      s[BR_SEAT_FORWARD + x] = (uint8_t)x;
      s[BR_DEATH_LATCHED + 3 + x] = 0;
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
  s[BR_COACTOR_SEAT] = s[BR_COACTOR_SEAT + 1] = 0xFF;
  for (int k = 0; k < 2; k++) {
    if (aiCC(c, aiW(s, BR_AI_SCRIPT_PTR) + 1)) {
      s[0x10] = s[BR_TARGET_LIST];
      aiAC14(c);
      s[BR_COACTOR_SEAT + k] = s[BR_TARGET_LIST];
      s[BR_TARGET_LIST] = s[0x10];
    } else aiAdd(s, BR_AI_SCRIPT_PTR, 1);
  }
}
// The tail of op 02 / 12 / 15 from C1/C1DD's verdict on: the victims into $AECC, $B3B9, C1/AD09, C1/AD35, FD/AAD2, C1/AC89,
// C1/ACCE -- the carry into FD/AAD2's multiply is C1/9B0D's `CMP #03`, then C1/AD09's (count != 0: 1 on $AECC = FF or seat
// 16, else 0), then C1/AD35's.
static void aiTechTail(BtAi* c) {
  uint8_t* s = c->s;
  for (int k = 0; k < 0x0B; k++) s[BR_TARGET_LIST + k] = s[BR_RESOLVED_TARGETS + k];   // TDC / TAX / LDA $AD8E,X / STA $AECC,X .. CPX #000B
  s[BR_TARGET_COUNT] = s[BR_RESOLVED_TARGET_COUNT];
  int carry = (s[BR_RESOLVED_TARGETS] >= 3);                                   // LDA $AD8E / CMP #03 / BCS
  if (!carry) s[BR_PC_VICTIM_MARK] = 1;
  if (s[BR_TARGET_COUNT]) carry = (s[BR_TARGET_LIST] == 0xFF || s[BR_TARGET_LIST] == 0x10);
  battleTargetMask(s);                                            // JSR C1/AD09
  carry = aiAD35(s, carry);                                       // JSR C1/AD35
  aiRecordHeaderRom(s, c->rom, 1, carry);                         // JSL FD/AAD2
  aiAC89(s); aiACCE(s);                                           // CLC / LDA $AEC8 / JSR C1/AC89 / JSR C1/ACCE
}
static void aiTurnOp(BtAi* c, int op) {
  uint8_t* s = c->s;
  const uint8_t* rom = c->rom;
  int slot = s[BR_ENEMY_TURN_SLOT], x, y;
  switch (op) {
    case AIT_MOVE:                                                // C1/99B8: a move costs the turn
      s[BR_ENEMY_TURN_VERDICT] = 2; return;
    case AIT_ATTACK: {                                            // C1/99BE: the attack
      s[BR_ACTION_REC_INDEX] = 0;                                              // 99BE TDC / STA $B18C
      s[BR_FORMULA_FLAGS] |= 0x02;                                          // 99C2-99C7: one victim (C1/D357's loop stops)
      s[BR_RESOLVED_TARGETS] = s[BR_TARGET_LIST] = s[BR_ENEMY_TARGET_REQ + slot];                   // 99CA-99D4 the target the eval stored
      s[BR_RESOLVED_TARGET_COUNT] = s[BR_TARGET_COUNT] = 1;
      if (s[BR_RESOLVED_TARGETS] < 3) s[BR_PC_VICTIM_MARK] = 1;                           // 99DF-99E8
      battleTargetMask(s);                                        // 99EB JSR C1/AD09
      aiAdd(s, BR_AI_SCRIPT_PTR, 1);
      s[0x0E] = s[BR_ENEMY_TURN_P1] = aiCC(c, aiW(s, BR_AI_SCRIPT_PTR));              // 99EE-99FB +1
      int carry = (s[BR_ENEMY_TURN_P1] >= 1);                               // 99FE CMP #01
      if (s[BR_ENEMY_TURN_P1] == 1) {                                       // 9A02-9A14: the id's own attack record, block +$1B
        s[BR_ACTION_REC_INDEX] = s[(BR_COMBATANT_ATTACK_REC + (((slot + 3) & 0xFF) << 7)) & 0xFFFF];
        carry = 0;                                                //   (the LSR of (slot + 3) << 8)
      }
      aiAdd(s, BR_AI_SCRIPT_PTR, 1);
      s[BR_ENEMY_TURN_P2] = aiCC(c, aiW(s, BR_AI_SCRIPT_PTR));                        // 9A17-9A22 +2
      aiRecordHeaderRom(s, rom, 0, carry);                        // 9A25 JSL FD/AB01
      aiAC89(s); aiACCE(s);                                       // 9A29-9A30
      s[BR_ENEMY_TURN_VERDICT] = 0; return;
    }
    case AIT_TECH: case AIT_SET_STATS_TECH: case AIT_ADD_STATS_TECH: {  // C1/9A3D, C1/9FD2, C1/A20B: a tech
      if (op != AIT_TECH) {
        x = aiW(s, BR_AI_SCRIPT_PTR);
        aiWs(s, BR_ENEMY_TURN_MSG, aiCC(c, x + 0x0F));                       // LDA $CC000F,X / TAX / STX $B3C7 (16-bit)
        aiBlockStores(c, aiActorBase(c), 5, 5, op == AIT_ADD_STATS_TECH);  // the five block bytes +5..+E (15: C1/A3D1)
      }
      s[BR_FORMULA_FLAGS] &= (uint8_t)~0x02;                                // 9A3D-9A42 / A04C / A294
      aiAdd(s, BR_AI_SCRIPT_PTR, 1);
      s[0x0E] = s[BR_ENEMY_TURN_P1] = s[BR_ACTION_REC_INDEX] = aiCC(c, aiW(s, BR_AI_SCRIPT_PTR));  // the tech, +1
      aiAdd(s, BR_AI_SCRIPT_PTR, 1);                                        // +2 (the eval's target byte)
      s[BR_TARGET_LIST] = s[BR_RESOLVED_TARGETS] = s[BR_AI_STORED_TARGET + slot];                   // the target the eval stored -- for 12/15 the eval
      s[BR_RESOLVED_TARGET_COUNT] = s[BR_TARGET_COUNT] = 1;                                  //   handler (C1/99B4) stores none: what $B16E holds
      aiTechCoTargets(c);
      if (op == AIT_TECH) {                                       // 9AC9-9AE2: an FF co-target stays FF
        s[BR_TECH_PARTICIPANTS + 1] = (s[BR_COACTOR_SEAT] == 0xFF) ? 0xFF : s[BR_ROSTER_ID + s[BR_COACTOR_SEAT]];
        s[BR_TECH_PARTICIPANTS + 2] = (s[BR_COACTOR_SEAT + 1] == 0xFF) ? 0xFF : s[BR_ROSTER_ID + s[BR_COACTOR_SEAT + 1]];
      } else {                                                    // A0D8-A0E9: no FF test ($AEFF + FF = $AFFE)
        s[BR_TECH_PARTICIPANTS + 1] = s[BR_ROSTER_ID + s[BR_COACTOR_SEAT]];
        s[BR_TECH_PARTICIPANTS + 2] = s[BR_ROSTER_ID + s[BR_COACTOR_SEAT + 1]];
      }
      s[BR_ACTION_TARGET] = s[BR_TARGET_LIST];
      if (c->h) battleEnemyVictimsC1DD(c->h, slot + 3);           // 9AEB / A0F2 / A33A JSR C1/C1DD
      else {                                                      //   (the sweep stubs it on both sides: its $AF23,
        c->stopped = 1;                                           //   $AD8D and $AD8E list seeded, the tail graded)
        if (c->c1dd) { s[BR_ACTION_NO_TARGET] = c->c1dd[0]; s[BR_RESOLVED_TARGET_COUNT] = c->c1dd[1]; for (int k = 0; k < 0x0B; k++) s[BR_RESOLVED_TARGETS + k] = c->c1dd[2 + k]; }
      }
      if (s[BR_ACTION_NO_TARGET]) { s[BR_AI_COMMIT_STATE] = 2; s[BR_ENEMY_TURN_VERDICT] = 0; return; }    // 9B3B / A143 / A38B: no action, no step
      if (op != AIT_TECH) s[BR_ENEMY_TURN_OP] = AIT_TECH;                   // A0FD / A345
      aiTechTail(c);
      c->msg = (op == AIT_TECH) ? aiCC(c, aiW(s, BR_AI_SCRIPT_PTR) + 1) : s[BR_ENEMY_TURN_MSG];  // 9B2A LDA $CC0001,X / A136 LDA $B3C7
      s[BR_ENEMY_TURN_VERDICT] = 0; return;
    }
    case AIT_NOP_03: case AIT_RANDOM_ENTRY: case AIT_NOP_06: case AIT_NOP_08: case AIT_NOP_0E:  // C1/9B46 9B47 9B8C 9C6E 9E62: RTS -- $B3B8 as it is
      return;
    case AIT_RUN_ENTRIES:                                         // C1/9B48: the entries after it run through the
      c->unported |= 8; return;                                   //   commit's tail (JSR C1/8C63) -- no script has one
    case AIT_TRANSFORM: {                                         // C1/9B8D: transform into the enemy id +1
      x = aiW(s, BR_AI_SCRIPT_PTR);
      s[BR_TARGET_LIST] = aiCC(c, x + 1); s[BR_ENEMY_TURN_P1] = aiCC(c, x + 2); s[0x12] = aiCC(c, x + 3);   // 9B8E-9BA3
      s[BR_ENEMY_TURN_OP] = AIT_TECH;
      battleAiActionHeader(s);                                    // 9BAA JSR C1/ACF2
      int seat = -1;
      for (x = 3; x < 0x0B; x++) {                                // 9BAE-9BDE: a hidden seat of the formation with that id
        if (s[BR_TARGET_LIST] != s[BR_STAGED_ID + x]) continue;
        if (s[BR_TARGET_LIST] == s[BR_ROSTER_ID + x]) continue;                 // 9BC2 CMP $AEFF,X / BEQ: already standing
        aiWs(s, 0x0E, x);                                         // 9BC7 STX $0E
        if (s[BR_SEAT_FORWARD + x] != s[0x0E] && s[BR_SEAT_FORWARD + x] != s[BR_CURRENT_ACTOR]) continue;   // 9BC9-9BD3: never swapped, or with the actor
        if (s[BR_HIDDEN_FLAGS_BY_COMBATANT + x] & 0x80) { seat = x; break; }            // 9BD5 LDA $AF12,X / BMI
      }
      if (seat < 0) s[BR_AI_COMMIT_STATE] = 2;                                // 9C5E: none -> no action, no step
      else {
        s[BR_HIDDEN_FLAGS_BY_COMBATANT + seat] &= 0x7F;                                 // 9BE3-9BE8: it appears
        s[BR_ROSTER_ID + seat] = s[BR_TARGET_LIST];                             // 9BEB-9BEE
        s[BR_TARGET_LIST] = (uint8_t)seat; s[BR_TARGET_COUNT] = 1;                 // 9BF1-9BF7
        battleTargetMask(s);                                      // 9BFA JSR C1/AD09
        int a = s[BR_CURRENT_ACTOR];
        s[BR_ROSTER_ID + a] = 0xFF;                                     // 9BFD-9C03: the actor leaves
        int t = s[BR_SEAT_FORWARD + seat]; s[0x0E] = (uint8_t)t;           // 9C06-9C17: the forwarding table swaps the two
        s[BR_SEAT_FORWARD + seat] = s[BR_SEAT_FORWARD + a]; s[BR_SEAT_FORWARD + a] = (uint8_t)t;
        s[BR_HIDDEN_FLAGS_BY_COMBATANT + a] |= 0x80;                                    // 9C1A-9C1F: and hides
        if (s[0x12]) {                                            // 9C22: +3 != 0 -> the arrival's block from its record
          aiWs(s, 0x02, (seat - 3) & 0xFF);                       // 9C26-9C2E TDC / LDA $AECC / SEC / SBC #03 / TAX / STX $02
          aiFDB438(s, rom, (seat - 3) & 0xFF);
        } else {                                                  // 9C36-9C59: +3 = 0 -> it takes the actor's curHP
          int ab = aiActorBase(c), nb = aiBase(c, (seat << 1) & 0xFF);
          s[nb + 3] = s[ab + 3]; s[nb + 4] = s[ab + 4];
        }
      }
      s[BR_ENEMY_TURN_OP] = AIT_RUN_ENTRIES; s[BR_ENEMY_TURN_VERDICT] = 1; return;         // 9C63-9C6A
    }
    case AIT_LEAVE: {                                             // C1/9C6F: leave (the actor falls, its animation +1)
      s[BR_ENEMY_TURN_P1] = aiCC(c, aiW(s, BR_AI_SCRIPT_PTR) + 1);
      s[BR_ENEMY_TURN_OP] = AIT_TECH;
      battleAiActionHeader(s);                                    // 9C84 JSR C1/ACF2
      int b = aiActorBase(c);
      s[b + 0x1D] |= 0x80;                                        // 9C97-9C9C
      s[BR_ROSTER_ID + s[BR_CURRENT_ACTOR]] = 0xFF;                               // 9C9F-9CA5
      s[BR_ENEMY_TURN_OP] = AIT_TRANSFORM; s[BR_ENEMY_TURN_VERDICT] = 1; return;           // 9CA8-9CAF
    }
    case AIT_DIE: {                                               // C1/9CB3: the actor dies, animation +1, message +2
      battleAiTargetClear(s);                                     // 9CB3 JSR C1/AC46
      x = aiW(s, BR_AI_SCRIPT_PTR);
      s[BR_ENEMY_TURN_P1] = aiCC(c, x + 1); s[BR_ENEMY_TURN_MSG] = aiCC(c, x + 2);
      s[BR_ENEMY_TURN_OP] = AIT_TECH;
      battleAiActionHeader(s);                                    // 9CD2 JSR C1/ACF2
      int b = aiActorBase(c);
      s[b + 3] = 0; s[b + 4] = 0;                                 // 9CE2 TDC / STA $0003,X (16-bit): curHP 0
      s[b + 0x1D] |= 0x80;                                        // 9CE8-9CED
      s[BR_ROSTER_ID + s[BR_CURRENT_ACTOR]] = 0xFF; s[BR_STAGED_ID + s[BR_CURRENT_ACTOR]] = 0xFF; // 9CF0-9CF9
      s[BR_TARGET_LIST] = s[BR_CURRENT_ACTOR]; s[BR_TARGET_COUNT] = 1;                       // 9CFC-9D04
      c->msg = s[BR_ENEMY_TURN_MSG];                                         // 9D07-9D0E (before C1/AD09)
      battleTargetMask(s);                                        // 9D12 JSR C1/AD09
      s[BR_ENEMY_TURN_VERDICT] = 1; return;
    }
    case AIT_SET_STAT: {                                          // C1/9D1B: an actor block byte set (or ORed)
      x = aiW(s, BR_AI_SCRIPT_PTR);
      aiWs(s, 0x0E, aiCC(c, x + 1)); aiWs(s, 0x10, aiCC(c, x + 2)); aiWs(s, 0x12, aiCC(c, x + 3));   // STX: 16-bit
      s[BR_ENEMY_TURN_MSG] = aiCC(c, x + 4);
      y = aiActorBase(c);
      long a = (aiW(s, 0x0E) + y) & 0x1FFFF;
      s[a] = s[0x12] ? (uint8_t)(s[a] | s[0x10]) : s[0x10];       // 9D53-9D5F
      c->msg = s[BR_ENEMY_TURN_MSG];
      s[BR_ENEMY_TURN_VERDICT] = 2; return;
    }
    case AIT_ADD_STAT: {                                          // C1/9D72: an actor block byte moved (bit 7: down)
      x = aiW(s, BR_AI_SCRIPT_PTR);
      aiWs(s, 0x0E, aiCC(c, x + 1)); aiWs(s, 0x10, aiCC(c, x + 2));
      s[BR_ENEMY_TURN_MSG] = aiCC(c, x + 3);
      int ix = ((s[BR_CURRENT_ACTOR] << 7) + aiW(s, 0x0E)) & 0xFFFF;        // LDA $B18B / XBA / REP / LSR / CLC / ADC $0E / TAX
      int v = s[(BR_COMBATANT_BLOCK + ix) & 0x1FFFF];
      if (s[0x10] & 0x80) {
        s[0x10] &= 0x7F;
        v = (v - s[0x10]) & 0xFF; if (v & 0x80) v = 0;            // SEC / SBC $10 / BPL / TDC -- the N flag, not a borrow
      } else {
        v = s[0x10] + v; if (v > 0xFF) v = 0xFF;                  // CLC / ADC / BCC / LDA #FF
      }
      s[(BR_COMBATANT_BLOCK + ix) & 0x1FFFF] = (uint8_t)v;
      c->msg = s[BR_ENEMY_TURN_MSG];
      s[BR_ENEMY_TURN_VERDICT] = 2; return;
    }
    case AIT_UPDATE_AI_STATE: {                                   // C1/9DCE: one flag of +1, the first set bit from 80
      int f = aiCC(c, aiW(s, BR_AI_SCRIPT_PTR) + 1);
      s[0x0E] = (uint8_t)f;
      int bx = (slot << 7) & 0xFFFF;                              // LDA $AEC8 / XBA / LSR: the slot's block, not +3
      if (f & 0x80) {}
      else if (f & 0x40) s[BR_AI_SLOT_COUNTER + slot] = 0;                    // 9DE2-9DE9
      else if (f & 0x20) s[BR_COMBATANT_BLOCK + 0x1D + bx] &= 0xFD;                  // 9DF2-9E03
      else if (f & 0x10) {}
      else if (f & 0x08) { s[BR_BATTLE_FRAME_COUNTER] = s[BR_BATTLE_FRAME_COUNTER + 1] = s[BR_BATTLE_FRAME_COUNTER + 2] = 0; }   // 9E12-9E18
      else if (f & 0x04) s[BR_AI_SLOT_COUNTER + slot]++;                      // 9E21-9E2A
      else if (f & 0x02) s[BR_COMBATANT_BLOCK + 0x1D + bx] |= 0x02;                  // 9E33-9E44
      c->msg = aiCC(c, aiW(s, BR_AI_SCRIPT_PTR) + 2);                       // 9E4D-9E58
      s[BR_ENEMY_TURN_VERDICT] = 2; return;
    }
    case AIT_MESSAGE:                                             // C1/9E63: a message
      c->msg = aiCC(c, aiW(s, BR_AI_SCRIPT_PTR) + 1);
      s[BR_ENEMY_TURN_VERDICT] = 2; return;
    case AIT_REVIVE: case AIT_REVIVE_SET_STATS: {                 // C1/9E78 / C1/A396: revive the fallen slots
      x = aiW(s, BR_AI_SCRIPT_PTR);
      s[0x0E] = aiCC(c, x + 1);                                   // the HP mode
      aiWs(s, 0x12, aiCC(c, x + 2));                              // the animation (STX: 16-bit)
      s[BR_ENEMY_TURN_MSG] = aiCC(c, x + (op == AIT_REVIVE ? 3 : 0x0B));
      battleAiTargetClear(s);                                     // JSR C1/AC46
      if (op == AIT_REVIVE_SET_STATS) aiBlockStores(c, aiActorBase(c), 3, 4, 0);  // FD/A990-A9EA: the actor's four bytes +3..+A
      aiReviveLoop(c);
      s[BR_TARGET_COUNT] = s[0x0C];                                        // 9F2B / FD/AA7F
      s[BR_ACTION_ACTOR] = s[BR_CURRENT_ACTOR]; s[BR_ACTION_KIND] = 0x02; s[BR_ACTION_ID] = s[0x12]; s[BR_ACTION_HDR_FLAGS] = 0;   // the header, written here
      battleTargetMask(s);                                        // JSR C1/AD09
      aiAD35(s, 0);                                               // JSR C1/AD35
      c->msg = s[BR_ENEMY_TURN_MSG];
      s[BR_ENEMY_TURN_VERDICT] = 1; return;
    }
    case AIT_SET_STATS: case AIT_ADD_STATS: {                     // C1/9F5A / C1/A188: four actor block bytes (14: clamped)
      x = aiW(s, BR_AI_SCRIPT_PTR);
      if (op == AIT_SET_STATS) aiWs(s, BR_ENEMY_TURN_MSG, aiCC(c, x + 9));   // LDA $CC0009,X / TAX / STX $B3C7 (16-bit)
      else s[BR_ENEMY_TURN_MSG] = aiCC(c, x + 9);                            // ... / STA $B3C7 (8-bit)
      aiBlockStores(c, aiActorBase(c), 1, 4, op == AIT_ADD_STATS);
      c->msg = s[BR_ENEMY_TURN_MSG];
      s[BR_ENEMY_TURN_VERDICT] = 2; return;
    }
    case AIT_ADD_ATB_RELOAD: {                                    // C1/A14E: a target's $B158 (its ATB reload) moved
      aiAC14(c);                                                  // the target at +1
      s[0x0E] = aiCC(c, aiW(s, BR_AI_SCRIPT_PTR) + 1);                      // +2
      aiWs(s, 0x2C, s[0x0E] & 0x7F);                              // AND #7F / TAX / STX $2C
      int t = s[BR_TARGET_LIST], v;
      if (s[0x0E] & 0x80) { v = (s[BR_ATB_RELOAD + t] - s[0x2C]) & 0xFF; if (v & 0x80) v = 1; }   // SBC / BPL / LDA #01
      else { v = s[0x2C] + s[BR_ATB_RELOAD + t]; if (v > 0xFF) v = 0xFF; }
      s[BR_ATB_RELOAD + t] = (uint8_t)v;
      s[BR_ENEMY_TURN_VERDICT] = 2; return;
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
  s[BR_ENEMY_TURN_SLOT] = (uint8_t)slot;                                           // C1/84CE-84D3, the scanner's, before its JSR
  s[BR_AI_COMMIT_STATE] = 0; s[BR_AI_EVAL_SLOT] = (uint8_t)slot; s[BR_CURRENT_ACTOR] = (uint8_t)(slot + 3);
  s[BR_ACTION_ID] = s[BR_ACTION_HDR_FLAGS] = s[BR_PRIMARY_TARGET_MASK] = s[BR_PRIMARY_TARGET_MASK + 1] = 0;
  s[BR_OTHER_TARGETS_MASK] = s[BR_OTHER_TARGETS_MASK + 1] = s[BR_ACTION_CRIT] = 0;
  s[BR_COACTOR_SEAT] = s[BR_COACTOR_SEAT + 1] = 0xFF;
  h->aiTurnHdr = 0;
  int act = 0;
  int ctr = s[BR_COUNTER_ARMED] != 0;                                            // C1/8D28 LDA $B2C0 / BNE -> 8D4F: a counter's
  if (ctr || s[BR_AI_SECTION + slot] != 0xFF) {                               // C1/8D34-8D3B   turn runs the block-2 entry
    int p = ctr ? aiW(s, BR_AI_SECTION_ENTRY) : aiPtr(s, BR_AI_TURN_ENTRY, slot);             //   C1/8D4F LDX $B273 (no $B26B / $B1E4 test,
    long q = aiFlat(p);                                                //   and C1/8E4D skips the step)
    if (!ctr && p != aiPtr(s, BR_AI_COMMITTED_ENTRY, slot)) {                         // C1/8D66-8D70
      battleAiAdvance(h, slot);
    } else if (q < romLen) {
      aiWs(s, BR_AI_SCRIPT_PTR, p);                                              // C1/8D77 STX $B1D2
      uint8_t op = CtRomByte(rom, 0x400000L, (long)(q));
      s[BR_ENEMY_TURN_OP] = op;                                                  // C1/8D7A-8D7E
      if (!(op & 0x80)) {                                              // C1/8D81 BPL
        BtAi c = { h, s, rom, 0, 0, 0, 0 };
        aiTurnOp(&c, op);                                              // C1/8D88 JSR ($B88D,X)
        int tr = getenv("CT_BATTLE_TRACE") != NULL;
        int rtsStale = (op == AIT_NOP_03 || op == AIT_RANDOM_ENTRY || op == AIT_NOP_06 || op == AIT_NOP_08 || op == AIT_NOP_0E) &&
            s[BR_ENEMY_TURN_VERDICT] < 2;
        if ((c.unported & 8) || rtsStale) {
          // 05 (the entries after it through C1/8C63) and a bare-RTS handler left on a stale $B3B8 of 0 / 1 (an action
          // with a header no handler wrote): no script in bank $CC reaches either (sec. 23's census); traced and skipped.
          battleAiTraceUnknown(h, "turn", op);
          if (!ctr) battleAiAdvance(h, slot);
        } else if (s[BR_AI_COMMIT_STATE]) {                                        // C1/8D8B-8D90 -> 8E78: no action and no step --
          if (tr) fprintf(stderr, "battletrace f%d slot%d turn op%02X $AF24=%02X: no action, no step (C1/8D90)\n",   // 07 found
                          h->frames, slot, op, s[BR_AI_COMMIT_STATE]);             //   no one to become, a tech C1/C1DD dropped
        } else if (s[BR_ENEMY_TURN_VERDICT] == 0) {                                   // C1/8DA4: the action -- $AEE3 = 02 takes C1/D7C4
          act = (s[BR_ENEMY_TURN_OP] == AIT_TECH) ? AIT_TECH : AIT_ATTACK;       //   (a tech: 02, 12, 15), else C1/D8D1 (the attack)
          *tgt = s[BR_RESOLVED_TARGETS];
          if (act == AIT_ATTACK) { h->aiTurnTgtN = 1; h->aiTurnTgtList[0] = *tgt; }  // (a tech's list: battleEnemyVictimsC1DD)
          h->aiTurnMsg = c.msg;                                        //   the name box, before C1/4058 (C1/9B35, A13D, A385)
        } else if (s[BR_ENEMY_TURN_VERDICT] == 1) {                                   // C1/8E47 JSR C1/AC57 at once, on the header the
          act = BT_AI_ACT_HDR;                                         //   handler wrote (07 09 0A 10 16): no C1/8DA4
          *tgt = (s[BR_TARGET_LIST] < 11) ? s[BR_TARGET_LIST] : slot + 3;
          h->aiTurnMsg = c.msg; h->aiTurnHdr = 1;
          if (tr) fprintf(stderr, "battletrace f%d slot%d turn op%02X -> C1/AC57 on header %02X %02X %02X %02X (AEE3=%02X)\n",
                          h->frames, slot, op, s[BR_ACTION_ACTOR], s[BR_ACTION_KIND], s[BR_ACTION_ID], s[BR_ACTION_HDR_FLAGS], s[BR_ENEMY_TURN_OP]);
        } else if (c.msg) {                                            // the step alone, after CD/0295's box: the caller
          h->aiTurnMsg = c.msg; h->aiTurnAdv[slot] = !ctr;             //   holds the turn while the box runs (enMsgHold)
        } else {
          if (!ctr) battleAiAdvance(h, slot);                          // the step alone (C1/8E4A)
        }
      }
    }
  }
  s[BR_AI_EVALUATED + slot] = 0;                                                // C1/8E7D
  return act;
}
// The counter's walk and turn, C1/8686-87FB, for one victim `v` (an enemy) of the action `by` ran, `k` its place in
// the list ($B315): block 2's sections (C1/B488), the walk's own condition handlers (C1/B80D), then C1/8CF9.
// Returns the turn's act (0 = no counter) and its target, as battleAiTurn does. battle_ai_interp.md, "Source notes".
int battleCounterTurn(CtBattleHost* h, int k, int v, int by, int* tgt) {
  uint8_t* s = h->mem; long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  *tgt = -1;
  if (!rom || v < 3 || v >= 11 || k < 0 || k > 7) return 0;
  int slot = v - 3;
  BtAi c = { h, s, rom, 0, 0, 0, 0 };
  s[BR_COUNTER_ARMED] = 1;                                                       // the loop runs with it set (C1/864B); the port
                                                                       //   dispatches 4 frames on, after evals that clear it
  s[BR_AI_EVAL_SLOT] = (uint8_t)slot; s[BR_ENEMY_TURN_SLOT] = (uint8_t)slot;                // C1/86CB-86D2
  int id = s[BR_ROSTER_ID + v];                                              // 86D5 (a fallen one's id: $AF0A, C1/86A5)
  if (id == 0xFF) id = s[BR_STAGED_ID + v];
  { int t = ROM_AI_PTR_TABLE + ((id << 1) & 0xFFFF);                   // C1/B488
    aiWs(s, BR_AI_SCRIPT_PTR, CtRomByte(rom, 0x400000L, (long)(t)) | (CtRomByte(rom, 0x400000L, (long)(t + 1)) << 8));
    aiB4AA(&c);
    int p = aiW(s, BR_AI_SCRIPT_PTR);
    for (int g = 0; g < 0x2000 && aiCC(&c, p) != 0xFF; g++) p = (p + 1) & 0xFFFF;
    aiWs(s, BR_AI_SCRIPT_PTR, (p + 1) & 0xFFFF); }
  aiWs(s, BR_AI_SECTION_ENTRY, aiW(s, BR_AI_SCRIPT_PTR)); aiWs(s, BR_AI_SECTION_PTR, aiW(s, BR_AI_SCRIPT_PTR));   // 86DB-86E1
  s[BR_AI_MOVE_REQ_SAVED] = s[BR_ENEMY_MOVE_REQ + slot];                                        // 86E4-86EC
  int act = 0;
  for (int guard = 0; guard < 16; guard++) {
    s[BR_AI_COND_PAIR] = 0; s[BR_AI_COMMIT_STATE] = 0;                                      // 8706-870A
    s[BR_AI_STORED_TARGET_PARKED] = s[BR_AI_STORED_TARGET + slot]; s[BR_AI_STORED_TARGET + slot] = (uint8_t)by;      // 870D-871A
    int x = aiW(s, BR_AI_SCRIPT_PTR);
    s[BR_AI_COND_OP] = aiCC(&c, x); s[BR_AI_COMMIT_STATE] = 0;                            // 871E-8728
    if (aiCC(&c, x + 4) != 0xFE) s[BR_AI_COND_PAIR] = 1;                        // 872B-8735
    int save = aiPtr(s, BR_AI_TURN_ENTRY, k);                                    // 8738-8743
    aiCond(&c, s[BR_AI_COND_OP]);                                             // 8749 JSR ($B80D,X)
    if (s[BR_AI_COND_PAIR]) {                                                   // 8751-8769
      x = (aiW(s, BR_AI_SECTION_PTR) + 4) & 0xFFFF; aiWs(s, BR_AI_SCRIPT_PTR, x);
      s[BR_AI_COND_OP] = aiCC(&c, x);
      aiCond(&c, s[BR_AI_COND_OP]);
    }
    if (!s[BR_AI_COMMIT_STATE]) {                                                  // 876C-87AB
      s[BR_AI_STORED_TARGET + slot] = (uint8_t)by;
      int aec8 = s[BR_ENEMY_TURN_SLOT];
      act = battleAiTurn(h, slot, tgt);                                // 8780 JSR C1/8CF9
      s[BR_ENEMY_TURN_SLOT] = (uint8_t)aec8;
      aiPtrSet(s, BR_AI_TURN_ENTRY, k, save);                                    // 878A-8798
      s[BR_AI_LAST_COMMIT_STATE + k] = s[BR_AI_COMMIT_STATE];                                       // 879A-87A2
      if (s[BR_AI_COMMIT_STATE] == 2) s[BR_AI_EVALUATED + k] = 0;                           // 87A5-87AB
    }
    if (!s[BR_AI_COMMIT_STATE]) break;                                             // 87AE-87B1 -> 87FE
    if (s[BR_AI_COMMIT_STATE] != 2) {                                              // 87B3-87C9
      s[BR_AI_COND_PAIR] = 0;
      x = aiW(s, BR_AI_SCRIPT_PTR);
      do x = (x + 1) & 0xFFFF; while (aiCC(&c, x) != 0xFE);
      aiWs(s, BR_AI_SCRIPT_PTR, x);
    }
    x = aiW(s, BR_AI_SCRIPT_PTR);                                                // 87CC-87D9
    do x = (x + 1) & 0xFFFF; while (aiCC(&c, x) != 0xFE);
    x = (x + 1) & 0xFFFF; aiWs(s, BR_AI_SCRIPT_PTR, x);
    if (aiCC(&c, x) == 0xFF) { act = 0; break; }                       // 87DC-87E2
    aiWs(s, BR_AI_SECTION_PTR, x);                                                // 87E4
    s[BR_AI_SECTION_WALK + k]++;                                                   // 87E7-87EB
    s[BR_AI_STORED_TARGET + slot] = s[BR_AI_STORED_TARGET_PARKED];                                      // 87F1-87F8
  }
  s[BR_ENEMY_MOVE_REQ + slot] = s[BR_AI_MOVE_REQ_SAVED];                                        // 87FE-8806
  if (getenv("CT_BATTLE_TRACE"))
    fprintf(stderr, "counter f%d victim %d (k%d) by %d: act %02X tgt %d list n%d %d %d %d $AD8D=%02X $AE93=%02X\n", h->frames,
            v, k, by, act, *tgt, h->aiTurnTgtN, h->aiTurnTgtList[0], h->aiTurnTgtList[1], h->aiTurnTgtList[2], s[BR_RESOLVED_TARGET_COUNT], s[BR_ACTION_ID]);
  s[BR_COUNTER_ARMED] = 0;                                                       // C1/881C -> 881F STZ $B2C0, after the loop
  return act;
}
