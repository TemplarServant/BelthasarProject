// harness_sweep_battle_ai.c -- the battle logic sweeps (--sweepaitarget ... --sweepdeadflagpc): AI targeting and eval, tech passes, rolls, stats, RNG, redirect, mul/div, dead flags, out of harness_sweep_battle.c (D8).
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include "ai_ops.h"
#include "ct_cpu_infra.h"
#include "dma.h"
#include "ct_shadow.h"
#include "harness_drive.h"
#include "battle.h"   // --sweepaitarget: C1/B8BB's resolvers (CtBattleAiResolveList)
#include "statehandler.h"
#include "harness_sweep_battle.h"
#include "harness_util.h"
#include "battle_ram.h"

// --sweepaitarget: C1/B8BB's targeting resolvers, micro-executed in bank $C1 over seeded inputs (mid-battle
// captures do not seed the port). disasm/notes/battle_enemy_move_target.md sec. H.
// Entry state: DB = $7E (every operand is a $7E address; C1/AE70's `LDA $0000,X` has X above $2000), DP = 0,
// M 8-bit, X/Y 16-bit (`CPY #0003`, `LDX #0002`). The PC comes from the ROM's table at C1/B8BB[value*2].
// Compared, poisoned first: $AECB (the count), $AECC[0..$10] (the list), $AEC9/$AECA (C1/AD68's `STY $AEC9`),
// $AF1E-$AF21 (the seat cursor, the mask, the two flag counters) and the DP scratch $0A-$0D.
// Counted apart in the report:
//   * `a4e0`: C1/ADA1's tail `JSR C1/A4E0` when $AF20 != 0 and the winner has bit $40. Not ported: A4E0 runs
//     C1/0003 -> C1/2986, which branches on $96F5,X / $9FF7,X, bytes the port does not maintain (sec. F.4).
//     The count and winner are excused; every other byte is compared.
//   * `romhang`: variant A's `BPL ->ADB3` (ADD1) jumps back to the compare with both cursors unchanged, so a
//     ring match on an entry with bit 7 clear loops for ever and the oracle run is lost.
int runSweepAiTarget(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];

  // The twelve values whose handlers are ported. 05 and 06 are deliberately absent: 05 draws the battle
  // RNG and 06 descends into C1/2986's $96F5/$9FF7 gates, and both already have their own wrapper and
  // their own grading. 07-09 and 11-17 are underived.
  static const int VAL[] = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10 };
  // $AEFF[0..$0A]: the party seats then the enemy seats, $FF = absent. Patterns chosen so the PC loop
  // (values 01/0A-10) and the enemy tail (value 02) each see present, absent and all-absent.
  static const uint8_t SEAT[5][11] = {
    { 0x00,0x01,0x02, 0x10,0x11,0x12,0x13,0x14,0x15,0x16,0x17 },   // everything present
    { 0x00,0xFF,0x02, 0x10,0xFF,0x12,0xFF,0x14,0xFF,0x16,0xFF },   // holes on both sides
    { 0xFF,0x01,0xFF, 0xFF,0xFF,0x12,0x13,0xFF,0xFF,0xFF,0x20 },   // only seat 1 of the party
    { 0xFF,0xFF,0xFF, 0x10,0x11,0x12,0x13,0x14,0x15,0x16,0x17 },   // no party at all -> count 0
    // Bit 7 set but not $FF: C1/A3FD and C1/AE7A are `CMP #FF`, an exact compare, and $80/$FE/$81/$F0/$8F
    // tell it from a bit 7 test.
    { 0x80,0x01,0xFE, 0x10,0x81,0x12,0xFF,0x14,0xF0,0x16,0x8F },
  };
  // Per-seat block bytes: +$1D (bit7 = dead), +$1E..+$21 (the stat bytes $0A selects) and +$20 (whose
  // bits $20/$10 are the two flags). The rows straddle every mask the family uses -- $FF, $02, $80, $04
  // -- both with and without a match, and both flag bits both ways.
  static const uint8_t BLK[6][3][5] = {   // [pattern][seat][ +1D, +1E, +1F, +20, +21 ]
    { {0x00,0xFF,0xFF,0xFF,0xFF}, {0x00,0xFF,0xFF,0xFF,0xFF}, {0x00,0xFF,0xFF,0xFF,0xFF} },
    { {0x00,0x02,0x01,0x00,0x00}, {0x00,0x04,0x02,0x30,0x01}, {0x00,0x80,0x04,0x10,0x02} },
    { {0x80,0x02,0x01,0x20,0x00}, {0x00,0x06,0x02,0x10,0x01}, {0x80,0x84,0x04,0x30,0x02} },
    { {0x00,0x00,0x00,0x00,0x00}, {0x00,0x00,0x00,0x00,0x00}, {0x00,0x00,0x00,0x00,0x00} },
    { {0x00,0x86,0x03,0x30,0x21}, {0x00,0x86,0x03,0x30,0x21}, {0x00,0x86,0x03,0x30,0x21} },
    { {0x00,0x02,0xFF,0x10,0xFF}, {0x80,0x04,0xFF,0x20,0xFF}, {0x00,0x04,0xFF,0x00,0xFF} },
  };
  // $B23A[0..7], the last-target ring C1/ADA1 reduces against: one that matches the first candidate,
  // one that matches the last, and one that matches nothing (the ring-exhausted arm).
  static const uint8_t RING[3][8] = {
    { 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00 },
    { 0x02,0x01,0x00,0x07,0x07,0x07,0x07,0x07 },
    { 0x09,0x0A,0x0B,0x0C,0x0D,0x0E,0x09,0x0A },
  };
  // Every byte either routine writes. Poisoned before each case, compared after it.
  static const int OUT[] = { 0x000A, 0x000B, 0x000C, 0x000D, 0xAEC9, 0xAECA, 0xAECB,
                             0xAF1E, 0xAF1F, 0xAF20, 0xAF21 };
  int ok = 0, bad = 0, shown = 0, lost = 0, skipA4E0 = 0, romHang = 0;
  int seenCount[17]; for (int k = 0; k < 17; k++) seenCount[k] = 0;
  gBtAiReduceNonTerm = 0;

  for (int vi = 0; vi < (int)(sizeof VAL / sizeof VAL[0]); vi++)
   for (int si = 0; si < 5; si++)
    for (int bi = 0; bi < 6; bi++)
     for (int ri = 0; ri < 3; ri++) {
      uint8_t* r = s->ram;
      int value = VAL[vi];
      for (int k = 0; k < 11; k++) r[BR_ROSTER_ID + k] = SEAT[si][k];
      for (int seat = 0; seat < 3; seat++) {
        int base = 0x5E2D + seat * 0x80;                    // = FD/A80B's own words, checked below
        r[base + 0x1D] = BLK[bi][seat][0];
        r[base + 0x1E] = BLK[bi][seat][1]; r[base + 0x1F] = BLK[bi][seat][2];
        r[base + 0x20] = BLK[bi][seat][3]; r[base + 0x21] = BLK[bi][seat][4];
      }
      for (int k = 0; k < 8; k++) r[BR_AI_SLOT_RING + k] = RING[ri][k];
      r[BR_AI_EVAL_SLOT] = (uint8_t)(si * 2 + 1);                    // the acting enemy's own slot (values 03/04)
      for (int k = 0; k < 0x20; k++) r[BR_ENEMY_HIT_BY + k] = (uint8_t)(0x51 + k * 0x13);   // value 04's table
      for (int k = 0; k < (int)(sizeof OUT / sizeof OUT[0]); k++) r[OUT[k]] = 0x5A;
      for (int k = 0; k <= 0x10; k++) r[BR_TARGET_LIST + k] = (uint8_t)(0x5A ^ (k * 0x11));
      memcpy(work, r, 0x20000);

      int my = CtBattleAiResolveList(work, rom, value);
      // The port's skip verdicts are checked, not trusted; both classes still micro-execute:
      //   my == -2  the ROM must not return; if it does, the non-termination reading is wrong -> fail.
      //   my == -1  the ROM runs on into C1/A4E0, which writes only $AECB / $AECC[0] / $AD8D / $986E-$9873,
      //             so every other output is final at the tail call and compared; the count and the
      //             winning entry are excused.
      int handler = rom[0x01B8BB + value * 2] | (rom[0x01B8BB + value * 2 + 1] << 8);
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;   // DB: C1/AE70 blocks
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xC1; s->cpu->pc = (uint16_t)handler;
      int returned = (CtOracleRunToPC(s, 0xC1, 0xFFFE, 200000) >= 0);
      if (my == -2) {                                       // the port claims the ROM never returns
        if (returned) { bad++;                              //   and it did: the reading is wrong
          if (shown < 8) { shown++;
            printf("  B8BB val%02X seat%d blk%d ring%d: port said NON-TERMINATING, the ROM RETURNED\n",
                   value, si, bi, ri); }
        } else romHang++;
        continue;
      }
      if (!returned) { lost++; continue; }

      // On `my == -1` only $AECB and $AECC[0] are excused (C1/A4E0's writes after C1/AE08's tail call).
      int diff = 0, excused = (my == -1);
      for (int k = 0; k < (int)(sizeof OUT / sizeof OUT[0]); k++) {
        if (excused && OUT[k] == 0xAECB) continue;
        if (work[OUT[k]] != r[OUT[k]]) diff = 1;
      }
      for (int k = excused ? 1 : 0; k <= 0x10; k++)
        if (work[BR_TARGET_LIST + k] != r[BR_TARGET_LIST + k]) diff = 1;
      if (!diff) { ok++; if (excused) skipA4E0++; seenCount[r[BR_TARGET_COUNT] > 16 ? 16 : r[BR_TARGET_COUNT]]++; }
      else {
        bad++;
        if (shown < 8) { shown++;
          printf("  B8BB mism val%02X seat%d blk%d ring%d:\n"
                 "        C  AECB=%02X list=%02X %02X %02X %02X  AF1E=%02X AF1F=%02X AF20=%02X AF21=%02X "
                 "AEC9=%02X%02X 0A=%02X 0B=%02X 0C=%02X 0D=%02X\n"
                 "        RO AECB=%02X list=%02X %02X %02X %02X  AF1E=%02X AF1F=%02X AF20=%02X AF21=%02X "
                 "AEC9=%02X%02X 0A=%02X 0B=%02X 0C=%02X 0D=%02X\n",
                 value, si, bi, ri,
                 work[BR_TARGET_COUNT], work[BR_TARGET_LIST], work[0xAECD], work[0xAECE], work[0xAECF],
                 work[BR_AI_CANDIDATE], work[BR_AI_CANDIDATE_MASK], work[BR_AI_LISTED_MARK40_COUNT], work[BR_AI_LISTED_MARK80_COUNT], work[0xAECA], work[BR_AI_LIST_CURSOR],
                 work[0x0A], work[0x0B], work[0x0C], work[0x0D],
                 r[BR_TARGET_COUNT], r[BR_TARGET_LIST], r[0xAECD], r[0xAECE], r[0xAECF],
                 r[BR_AI_CANDIDATE], r[BR_AI_CANDIDATE_MASK], r[BR_AI_LISTED_MARK40_COUNT], r[BR_AI_LISTED_MARK80_COUNT], r[0xAECA], r[BR_AI_LIST_CURSOR],
                 r[0x0A], r[0x0B], r[0x0C], r[0x0D]); }
      }
     }
  // ---- Phase 2: C1/AC14, the targeting request ----
  // It turns the resolvers' list into what a caller reads. Micro-executed whole, so the resolver runs inside
  // the oracle's own `JSR ($B8BB,X)`. The value is not seeded: C1/AC1E reads it from the bank-$CC script at the
  // cursor $B1D2, so the cursor is pointed at a ROM byte holding the wanted value, and its advance is compared.
  // The literals ($80/$C3/$FF): C1/AC2A's `BRA ->AC3F` skips the copy loop, so $AD8E stays all $FF from C1/AC46's
  // clear while $AECC[0] carries $AED8; both lists are poisoned and compared in full.
  static const int TVAL[] = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10,
                              0x80, 0xC3, 0xFF };                 // the twelve ported + three literals
  int tcur[sizeof TVAL / sizeof TVAL[0]];
  for (int k = 0; k < (int)(sizeof TVAL / sizeof TVAL[0]); k++) {
    tcur[k] = -1;
    for (int i = 1; i < 0x10000; i++)                             // bank $CC = ROM offset $0C0000
      if (rom[0x0C0000 + i] == TVAL[k]) { tcur[k] = i - 1; break; }   // the cursor is incremented first
    if (tcur[k] < 0) { printf("sweepaitarget: FAIL -- no byte %02X anywhere in bank $CC\n", TVAL[k]);
                       CtOracleDestroy(s); free(rom); return 1; }
  }
  // $AECC[0..$10] and $AD8E[0..$10] both, plus the single-target shadow and the cursor itself.
  static const int TOUT[] = { 0xB2AE, 0xB1D2, 0xB1D3, 0xAECB, 0xAF1E, 0xAF1F, 0xAF20, 0xAF21,
                              0x000A, 0x000B, 0x000C, 0x000D };
  int tok = 0, tbad = 0, tlost = 0, tshown = 0, thang = 0, tunported = 0, tliteral = 0, tempty = 0;
  for (int vi = 0; vi < (int)(sizeof TVAL / sizeof TVAL[0]); vi++)
   for (int si = 0; si < 5; si++)
    for (int bi = 0; bi < 6; bi++)
     for (int ri = 0; ri < 3; ri++) {
      uint8_t* r = s->ram;
      for (int k = 0; k < 11; k++) r[BR_ROSTER_ID + k] = SEAT[si][k];
      for (int seat = 0; seat < 3; seat++) {
        int base = 0x5E2D + seat * 0x80;
        r[base + 0x1D] = BLK[bi][seat][0];
        r[base + 0x1E] = BLK[bi][seat][1]; r[base + 0x1F] = BLK[bi][seat][2];
        r[base + 0x20] = BLK[bi][seat][3]; r[base + 0x21] = BLK[bi][seat][4];
      }
      for (int k = 0; k < 8; k++) r[BR_AI_SLOT_RING + k] = RING[ri][k];
      r[BR_AI_EVAL_SLOT] = (uint8_t)(si * 2 + 1);
      for (int k = 0; k < 0x20; k++) r[BR_ENEMY_HIT_BY + k] = (uint8_t)(0x51 + k * 0x13);
      r[BR_AI_COND_TARGET_SAVED] = (uint8_t)(0x30 + si * 3 + bi);                  // varies, so a port that took the
      r[BR_AI_SCRIPT_PTR] = (uint8_t)tcur[vi];                              //   literal from a constant fails
      r[0xB1D3] = (uint8_t)(tcur[vi] >> 8);
      for (int k = 0; k < (int)(sizeof TOUT / sizeof TOUT[0]); k++) r[TOUT[k]] = 0x5A;
      r[BR_AI_SCRIPT_PTR] = (uint8_t)tcur[vi]; r[0xB1D3] = (uint8_t)(tcur[vi] >> 8);   // (re-seed: TOUT poisons it)
      for (int k = 0; k <= 0x10; k++) r[BR_TARGET_LIST + k] = (uint8_t)(0x5A ^ (k * 0x11));
      for (int k = 0; k <= 0x10; k++) r[BR_RESOLVED_TARGETS + k] = (uint8_t)(0xA5 ^ (k * 0x11));
      memcpy(work, r, 0x20000);

      int my = CtBattleAiTargetRequest(work, rom);
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;   // DB: C1/AC14, as phase 1
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xC1; s->cpu->pc = 0xAC14;
      int returned = (CtOracleRunToPC(s, 0xC1, 0xFFFE, 200000) >= 0);
      if (my == -2) {                                             // same contract as phase 1
        if (returned) { tbad++;
          if (tshown < 6) { tshown++;
            printf("  AC14 val%02X seat%d blk%d ring%d: port said NON-TERMINATING, the ROM RETURNED\n",
                   TVAL[vi], si, bi, ri); }
        } else thang++;
        continue;
      }
      if (!returned) { tlost++; continue; }
      int excused = (my == -1);                                   // C1/A4E0's tail call, as in phase 1:
      if (excused) tunported++;                                   //   only the count and the winner
      int diff = 0;                                               //   (and its $AD8E mirror) are excused
      for (int k = 0; k < (int)(sizeof TOUT / sizeof TOUT[0]); k++) {
        if (excused && (TOUT[k] == 0xAECB || TOUT[k] == 0xB2AE)) continue;
        if (work[TOUT[k]] != r[TOUT[k]]) diff = 1;
      }
      for (int k = excused ? 1 : 0; k <= 0x10; k++) {
        if (work[BR_TARGET_LIST + k] != r[BR_TARGET_LIST + k]) diff = 1;
        if (work[BR_RESOLVED_TARGETS + k] != r[BR_RESOLVED_TARGETS + k]) diff = 1;
      }
      if (!diff) { tok++;
        if (TVAL[vi] & 0x80) tliteral++;                          // the BRA-past-the-copy arm
        if (r[BR_ACTION_TARGET] == 0xFF) tempty++;                          // the "no target is $FF" arm
      } else {
        tbad++;
        if (tshown < 6) { tshown++;
          printf("  AC14 mism val%02X seat%d blk%d ring%d:\n"
                 "        C  B2AE=%02X cur=%02X%02X AECB=%02X AECC=%02X %02X %02X AD8E=%02X %02X %02X\n"
                 "        RO B2AE=%02X cur=%02X%02X AECB=%02X AECC=%02X %02X %02X AD8E=%02X %02X %02X\n",
                 TVAL[vi], si, bi, ri,
                 work[BR_ACTION_TARGET], work[0xB1D3], work[BR_AI_SCRIPT_PTR], work[BR_TARGET_COUNT],
                 work[BR_TARGET_LIST], work[0xAECD], work[0xAECE], work[BR_RESOLVED_TARGETS], work[0xAD8F], work[0xAD90],
                 r[BR_ACTION_TARGET], r[0xB1D3], r[BR_AI_SCRIPT_PTR], r[BR_TARGET_COUNT],
                 r[BR_TARGET_LIST], r[0xAECD], r[0xAECE], r[BR_RESOLVED_TARGETS], r[0xAD8F], r[0xAD90]); }
      }
     }

  // The list-length tally: how many cases produced a count of 0, 1 and 2+. `multi` at zero would mean the
  // sweep no longer reaches multi-target lists.
  int c0 = seenCount[0], c1 = seenCount[1], multi = 0;
  for (int k = 2; k < 17; k++) multi += seenCount[k];
  printf("sweepaitarget: C1/B8BB resolvers vs micro-executed bank-$C1 handlers -> %d/%d byte-exact "
         "(%d mismatch, %d lost); counts seen: %d empty / %d single / %d MULTI; "
         "%d of them a4e0-tailed (count+winner excused, every other byte compared), "
         "%d rom-nonterminating (measured: the oracle did not return)\n",
         ok, ok + bad, bad, lost, c0, c1, multi, skipA4E0, romHang);
  printf("sweepaitarget: C1/AC14 targeting request vs micro-executed C1/AC14 -> %d/%d byte-exact "
         "(%d mismatch, %d lost) over $AECC[0..10], $AD8E[0..10], $B2AE and the $B1D2 cursor; "
         "%d took the LITERAL arm ($AD8E left all $FF by AC2A's BRA), %d resolved to NO TARGET "
         "($B2AE = $FF, not the lead PC), %d a4e0-tailed, %d rom-nonterminating\n",
         tok, tok + tbad, tbad, tlost, tliteral, tempty, tunported, thang);
  // Coverage assertions: a zero means an AC14 arm went unreached.
  if (!tliteral || !tempty)
    printf("sweepaitarget: FAIL -- an AC14 arm was never reached (literal %d, no-target %d)\n",
           tliteral, tempty);
  CtOracleDestroy(s); free(rom);
  return (bad || tbad || !tliteral || !tempty) ? 1 : 0;
}

// --sweepaieval: the enemy AI's condition walk (C1/AFD2), its condition handlers (C1/B80D), its commit (C1/8C3E), C1/AC14
// with every resolver and the turn handlers (C1/B88D), against the ROM run on the same WRAM, all of it compared but the
// stack page (disasm/notes/battle_ai_interp.md sec. 19.4, 23.5). Five battle states give the WRAM; aiEvalFuzz randomises
// the bytes the handlers read. Entry state: C1/8C09's (DB = $7E, D = 0, M 8-bit, X 16-bit).
//   phase 1  C1/AFD2 for every enemy id from each state, to the first commit (C1/8C53) or the walk's return;
//   phase 2  each condition handler alone, the cursor on real bank-$CC bytes, $B1CF 0 / 1 / $80;
//   phase 3  C1/8C3E with the entry's eval handler (C1/B85F) on real script sections.
// Excused (counted): a condition whose C1/0003 the port lacks (0F's sub-mode 08, 0E's 08 and up) or a resolver it lacks
// (05/06 need the live host; 07-09 / 11-17 underived); the ROM run is skipped. A ported case that reaches an unported
// C1/0003 fails. C1/0003 entry 5 with a ported C1/2986 sub-mode (04-07, 09-0C, 0E) runs through.
static void aiEvalFuzz(uint8_t* r, uint32_t* rng) {
  #define NEXT() (*rng = *rng * 1103515245u + 12345u, (int)((*rng >> 16) & 0xFF))
  #define FUZZ(a) do { if (NEXT() & 1) r[(a)] = (uint8_t)NEXT(); } while (0)
  for (int i = 0; i < 11; i++) { FUZZ(0xAEFF + i); if ((NEXT() & 7) == 0) r[BR_ROSTER_ID + i] = 0xFF; }
  for (int i = 0; i < 8; i++) { FUZZ(0xAF02 + i); FUZZ(0xAF0D + i); FUZZ(0xAF15 + i); FUZZ(0xAEB3 + i); FUZZ(0xB23A + i);
                                FUZZ(0xB320 + i); }
  for (int i = 0; i < 3; i++) FUZZ(0xAF0A + i);
  for (int i = 0; i < 11; i++) { FUZZ(0xB158 + i); FUZZ(0xB163 + i); }
  for (int i = 0; i < 0x20; i++) FUZZ(0xB19E + i);
  FUZZ(0xAEC6); if ((NEXT() & 3) == 0) r[BR_ENEMY_SLOT_COUNT] = (uint8_t)(NEXT() & 7);
  FUZZ(0x96F1); FUZZ(0x96F2); FUZZ(0x96F3); FUZZ(0xAED8); FUZZ(0x0026); FUZZ(0x000B);
  if (NEXT() & 1) r[0x2989] ^= 0x20;
  { uint32_t pr = *rng ^ 0x9E3779B9u;                              // the feet, on their own stream (*rng untouched,
                                                                   //   so the other bytes' draws do not move)
    for (int i = 0; i < 11; i++) {
      pr = pr * 1103515245u + 12345u; if ((pr >> 16) & 1) r[0x1D0C + i] = (uint8_t)(pr >> 20);
      pr = pr * 1103515245u + 12345u; if ((pr >> 16) & 1) r[0x1D23 + i] = (uint8_t)(pr >> 20);
      pr = pr * 1103515245u + 12345u; if (((pr >> 16) & 3) == 0) r[BR_POS_MIRROR_X + i] = (uint8_t)(pr >> 20);
      pr = pr * 1103515245u + 12345u; if (((pr >> 16) & 3) == 0) r[BR_POS_MIRROR_Y + i] = (uint8_t)(pr >> 20);
    } }
  for (int seat = 0; seat < 11; seat++)
    for (int o = 0; o < 0x80; o++)
      if ((NEXT() & 7) == 0) r[0x5E2D + seat * 0x80 + o] = (uint8_t)NEXT();
  #undef FUZZ
  #undef NEXT
}
// C1/0003 with A = 5 (C1/2986) and a sub-mode $986E the port has (battle.c aiPos2986): the ROM runs it.
static int aiEval2986Ported(const Snes* s) {
  int sub = s->ram[BR_POS_SUBMODE];
  return (s->cpu->a & 0xFF) == 5 && ((sub >= 0x04 && sub <= 0x07) || (sub >= 0x09 && sub <= 0x0C) || sub == 0x0E);
}
// Run the oracle from C1:pc until C1/8C53 (when stopAtCommit), the RTS to $FFFE, or an unported C1/0003.
// Returns 1 / 0 / 2, -1 when lost. condSeen counts the walker's JSR ($B80D,X).
static int aiEvalRunRom(Snes* s, uint16_t pc, int stopAtCommit, int* condSeen) {
  uint8_t* r = s->ram;
  s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
  s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->x = 0; s->cpu->y = 0;
  s->cpu->waiting = false; s->cpu->stopped = false;
  s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
  s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
  s->cpu->k = 0xC1; s->cpu->pc = pc;
  s->nmiEnabled = false; s->hIrqEnabled = false; s->vIrqEnabled = false;   // the CPU's accesses run the beam: no NMI
  for (int ops = 0; ops < 3000000; ops++) {                                //   may land inside a case
    if (s->cpu->k == 0xC1) {
      if (stopAtCommit && s->cpu->pc == 0x8C53) return 1;
      if (s->cpu->pc == 0xFFFE) return 0;
      if (s->cpu->pc == 0x0003 && !aiEval2986Ported(s)) return 2;
      if (condSeen && (s->cpu->pc == 0xB006 || s->cpu->pc == 0xB021)) {
        int op = (s->cpu->x >> 1) & 0xFF; if (op < 0x30) condSeen[op]++;
      }
    }
    CtOracleStep(s);
  }
  return -1;
}
// The turn handlers' run (phase 5): from C1:pc to the RTS to $FFFE -- 0, or 1 when it passed a JSR C1/C1DD, which is not
// run (the victims are not this sweep's: the RTS is taken at once, its $AF23 / $AD8D / $AD8E stand as seeded, and the
// tail after it is graded) -- or C1/0003 (2). A JSL CD/0033 (the message box CD/0295, whose waits need the NMI) is not run
// either: its A is recorded in *msg and the RTL taken at once -- the port's handler hands the same A to its caller.
static int aiTurnRunRom(Snes* s, uint16_t pc, const uint8_t* c1ddOut, int* msg) {
  uint8_t* r = s->ram;
  s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
  s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->y = 0;
  s->cpu->waiting = false; s->cpu->stopped = false;
  s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
  s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
  s->cpu->k = 0xC1; s->cpu->pc = pc;
  s->nmiEnabled = false; s->hIrqEnabled = false; s->vIrqEnabled = false;
  *msg = 0;
  int c1dd = 0;
  for (int ops = 0; ops < 3000000; ops++) {
    if (s->cpu->k == 0xC1) {
      if (s->cpu->pc == 0xFFFE) return c1dd;
      if (s->cpu->pc == 0x0003) return 2;
      if (s->cpu->pc == 0xC1DD) {                              // JSR C1/C1DD: its outputs written, RTS at once
        r[BR_ACTION_NO_TARGET] = c1ddOut[0]; r[BR_RESOLVED_TARGET_COUNT] = c1ddOut[1];
        for (int k = 0; k < 0x0B; k++) r[BR_RESOLVED_TARGETS + k] = c1ddOut[2 + k];
        uint16_t sp = s->cpu->sp;
        int lo = r[(sp + 1) & 0xFFFF], hi = r[(sp + 2) & 0xFFFF];
        s->cpu->sp = (uint16_t)(sp + 2);
        s->cpu->pc = (uint16_t)(((hi << 8) | lo) + 1);
        c1dd = 1;
        continue;
      }
    }
    if (s->cpu->k == 0xCD && s->cpu->pc == 0x0033) {           // JSL CD/0033: record, then RTL
      *msg = s->cpu->a & 0xFF;
      uint16_t sp = s->cpu->sp;
      int lo = r[(sp + 1) & 0xFFFF], hi = r[(sp + 2) & 0xFFFF], bank = r[(sp + 3) & 0xFFFF];
      s->cpu->sp = (uint16_t)(sp + 3);
      s->cpu->pc = (uint16_t)(((hi << 8) | lo) + 1); s->cpu->k = (uint8_t)bank;
      continue;
    }
    CtOracleStep(s);
  }
  return -1;
}
// Grade one case: `my` is the port's verdict (1 commit / 0 return / -1 unported), `stop` the ROM's.
typedef struct { int ok, bad, excused, lost, commits, returns, rogue, shown; } AiEvalTally;
static void aiEvalGrade(AiEvalTally* t, const char* tag, const uint8_t* work, const uint8_t* r, int my, int stop) {
  if (my < 0) { t->excused++; return; }
  if (stop == 2) { t->rogue++; t->bad++;
    if (t->shown < 12) { t->shown++; printf("  %s: the ROM ran C1/0003 and the port did not flag it\n", tag); }
    return; }
  if (stop < 0) { t->lost++; return; }
  if (stop == 1) t->commits++; else t->returns++;
  if ((my == 1) != (stop == 1)) { t->bad++;
    if (t->shown < 12) { t->shown++; printf("  %s: port %s, ROM %s\n", tag, my == 1 ? "committed" : "returned",
                                            stop == 1 ? "committed" : "returned"); }
    return; }
  int nd = 0, first = -1;
  for (int a = 0; a < 0x20000; a++) {
    if (a >= 0x0100 && a < 0x0200) continue;
    if (work[a] != r[a]) { if (first < 0) first = a; nd++; }
  }
  if (!nd) { t->ok++; return; }
  t->bad++;
  if (t->shown < 12) { t->shown++;
    printf("  %s (%s): %d byte(s) differ:", tag, stop ? "commit" : "return", nd);
    int n = 0;
    for (int a = first; a < 0x20000 && n < 12; a++) {
      if (a >= 0x0100 && a < 0x0200) continue;
      if (work[a] != r[a]) { printf(" $%04X C=%02X RO=%02X", a, work[a], r[a]); n++; }
    }
    printf("\n"); }
}
int runSweepAiEval(const char* romPath) {
  static const char* STATES[] = {
    "saves/attract_demo_battle_f1850.state", "saves/attract_07d_battle_f4540.state",
    "saves/battle_re/bat3_lake.state", "saves/battle_re/gato_cyclone.state",
    "saves/battle_re/forest_battle_3hetake.state",
  };
  enum { NST = sizeof STATES / sizeof STATES[0] };
  static uint8_t base[NST][0x20000];
  static uint8_t work[0x20000];
  int nb = 0; uint8_t* rom = NULL; Snes* s = NULL;
  for (int i = 0; i < NST; i++) {
    uint8_t* r = NULL;
    Snes* t = ctLoadStateOracle(romPath, STATES[i], &r);
    if (!t) { printf("sweepaieval: FAIL -- cannot load %s\n", STATES[i]); continue; }
    memcpy(base[nb++], t->ram, 0x20000);
    if (!s) { s = t; rom = r; } else { CtOracleDestroy(t); free(r); }
  }
  if (!s || nb != NST) { if (s) { CtOracleDestroy(s); free(rom); } return 2; }
  if (!CtBattleLoadRom(romPath)) { printf("FAIL: battle ROM load\n"); CtOracleDestroy(s); free(rom); return 2; }
  uint32_t rng = 0x2468ACE1;
  #define NEXT() (rng = rng * 1103515245u + 12345u, (int)((rng >> 16) & 0xFF))
  char tag[96];
  // ---- phase 1: the walk ----
  AiEvalTally t1; memset(&t1, 0, sizeof t1);
  int condSeen[0x30]; memset(condSeen, 0, sizeof condSeen);
  for (int c = 0; c < 256 * NST * 6; c++) {
    int id = c & 0xFF, bi = (c >> 8) % nb, k = NEXT() & 7;
    uint8_t* r = s->ram;
    memcpy(r, base[bi], 0x20000);
    r[BR_AI_EVAL_SLOT] = (uint8_t)k;
    aiEvalFuzz(r, &rng);
    s->cpu->a = (uint16_t)id;                                       // A = the id, B = 0 (C1/8C0C's TDC)
    r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
    memcpy(work, r, 0x20000);
    int unp = 0, my = CtBattleAiWalkSweep(work, rom, id, &unp);
    int stop = (my < 0) ? -1 : aiEvalRunRom(s, 0xAFD2, 1, condSeen);   // excused: the ROM run is skipped
    snprintf(tag, sizeof tag, "walk id%02X slot%d st%d", id, k, bi);
    aiEvalGrade(&t1, tag, work, r, my, stop);
  }
  // ---- phase 2: each condition handler alone, on the ROM's own bytes ----
  AiEvalTally t2; memset(&t2, 0, sizeof t2);
  int handSeen[0x29]; memset(handSeen, 0, sizeof handSeen);
  for (int op = 0; op <= AIC_STAT_EQUALS_28; op++) {
    if (op == AIC_PATH_CLEAR) continue;                             // C1/2C02's path test: unported
    int pos[4096], np = 0;
    for (int p = 1; p < 0xFFF0 && np < 4096; p++) if (rom[0x0C0000 + p] == op) pos[np++] = p;
    int step = np > 40 ? np / 40 : 1;
    uint16_t hand = (uint16_t)(rom[0x01B80D + op * 2] | (rom[0x01B80D + op * 2 + 1] << 8));
    for (int i = 0; i < np; i += step)
      for (int bi = 0; bi < nb; bi++) {
        uint8_t* r = s->ram;
        memcpy(r, base[bi], 0x20000);
        int k = NEXT() & 7;
        r[BR_AI_EVAL_SLOT] = (uint8_t)k;
        aiEvalFuzz(r, &rng);
        r[BR_AI_SCRIPT_PTR] = (uint8_t)pos[i]; r[0xB1D3] = (uint8_t)(pos[i] >> 8);
        { static const uint8_t CF[3] = { 0x00, 0x01, 0x80 }; r[BR_AI_COND_PAIR] = CF[NEXT() % 3]; }
        r[BR_AI_COMMIT_STATE] = 0; r[BR_AI_COND_OP] = (uint8_t)op;                        // the walker's AFE6 / B001
        s->cpu->a = (uint16_t)(op << 1);                               // `ASL A / TAX / JSR ($B80D,X)`
        r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
        memcpy(work, r, 0x20000);
        int unp = 0, my = CtBattleAiCondSweep(work, rom, op, &unp);
        int stop = (my < 0) ? -1 : aiEvalRunRom(s, hand, 1, NULL);
        if (stop >= 0 && stop != 2) handSeen[op]++;
        snprintf(tag, sizeof tag, "cond%02X at CC:%04X slot%d st%d B1CF=%02X", op, pos[i], k, bi, work[BR_AI_COND_PAIR]);
        aiEvalGrade(&t2, tag, work, r, my, stop);
      }
  }
  // ---- phase 3: C1/8C3E, the commit, with its eval handler ----
  AiEvalTally t3; memset(&t3, 0, sizeof t3);
  int opSeen[0x20]; memset(opSeen, 0, sizeof opSeen);
  for (int c = 0; c < 256 * NST * 4; c++) {
    int id = c & 0xFF, bi = (c >> 8) % nb, k = NEXT() & 7;
    int sp = rom[0x0C8B08 + id * 2] | (rom[0x0C8B08 + id * 2 + 1] << 8);
    int secs[16], ns = 0, q = sp;                                   // block 1's sections, by the ROM's own FE scans
    for (int g = 0; g < 16 && rom[0x0C0000 + q] != 0xFF; g++) {
      secs[ns++] = q;
      do q = (q + 1) & 0xFFFF; while (rom[0x0C0000 + q] != 0xFE);   // the condition area's end
      do q = (q + 1) & 0xFFFF; while (rom[0x0C0000 + q] != 0xFE);   // the entries' end
      q = (q + 1) & 0xFFFF;
    }
    if (!ns) continue;
    int sec = secs[NEXT() % ns];
    int cur = (sec + ((rom[0x0C0000 + sec + 4] != 0xFE && (NEXT() & 1)) ? 4 : 0) + (NEXT() & 3)) & 0xFFFF;
    int e0 = sec; do e0 = (e0 + 1) & 0xFFFF; while (rom[0x0C0000 + e0] != 0xFE);
    e0 = (e0 + 1) & 0xFFFF;                                         // the section's first entry
    int ents[16], ne = 0, e = e0;                                   // its entries by FD/BA4A, then its $FE
    for (int g = 0; g < 15 && rom[0x0C0000 + e] != 0xFE && rom[0x3DBA4A + rom[0x0C0000 + e]]; g++) {
      ents[ne++] = e; e = (e + rom[0x3DBA4A + rom[0x0C0000 + e]]) & 0xFFFF;
    }
    { int f = e0; while (rom[0x0C0000 + f] != 0xFE) f = (f + 1) & 0xFFFF; ents[ne++] = f; }
    uint8_t* r = s->ram;
    memcpy(r, base[bi], 0x20000);
    r[BR_AI_EVAL_SLOT] = (uint8_t)k;
    aiEvalFuzz(r, &rng);
    r[BR_AI_SCRIPT_PTR] = (uint8_t)cur; r[0xB1D3] = (uint8_t)(cur >> 8);
    r[BR_AI_COND_PAIR] = (NEXT() & 7) == 0 ? 0x80 : ((NEXT() & 3) == 0 ? 0x01 : 0x00);
    r[BR_COUNTER_ARMED] = (NEXT() & 7) == 0 ? 1 : 0;
    r[BR_AI_SECTION_WALK + k] = (uint8_t)(NEXT() & 3);
    r[BR_AI_SECTION + k] = (NEXT() & 1) ? r[BR_AI_SECTION_WALK + k] : (uint8_t)NEXT();
    { int pe = ents[NEXT() % ne]; r[BR_AI_TURN_ENTRY + k * 2] = (uint8_t)pe; r[0xB1D5 + k * 2] = (uint8_t)(pe >> 8); }
    r[BR_AI_COND_OP] = (uint8_t)NEXT();
    s->cpu->a = 0;
    r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
    memcpy(work, r, 0x20000);
    int unp = 0, my = CtBattleAiCommitSweep(work, rom, &unp);
    int stop = (my < 0) ? -1 : aiEvalRunRom(s, 0x8C3E, 0, NULL);
    if (my >= 0 && stop == 0 && !(r[BR_ENEMY_TURN_OP] & 0x80) && r[BR_ENEMY_TURN_OP] < 0x20) opSeen[r[BR_ENEMY_TURN_OP]]++;
    snprintf(tag, sizeof tag, "commit id%02X sec CC:%04X cur %04X slot%d st%d", id, sec, cur, k, bi);
    aiEvalGrade(&t3, tag, work, r, my, stop);
  }
  // ---- phase 4: C1/AC14 with every C1/B8BB value 00-38 (disasm/notes/battle_ai_interp.md sec. 23) ----
  // The cursor $B1D2 one byte before a bank-$CC byte holding the value (C1/AC17 INX first), 24 occurrences per value
  // spread over the bank, each from every state, the inputs fuzzed and $B18B (the actor resolvers 1A-26 leave out) drawn.
  AiEvalTally t4; memset(&t4, 0, sizeof t4);
  int valSeen[0x39]; memset(valSeen, 0, sizeof valSeen);
  for (int v = 0; v <= AIL_RANDOM_OTHER_ENEMY; v++) {
    int pos[4096], np = 0;
    for (int p = 1; p < 0xFFE0 && np < 4096; p++) if (rom[0x0C0000 + p] == v) pos[np++] = p - 1;
    int step = np > 24 ? np / 24 : 1;
    for (int i = 0; i < np; i += step)
      for (int bi = 0; bi < nb; bi++) {
        uint8_t* r = s->ram;
        memcpy(r, base[bi], 0x20000);
        int k = NEXT() & 7;
        r[BR_AI_EVAL_SLOT] = (uint8_t)k;
        aiEvalFuzz(r, &rng);
        if (NEXT() & 1) r[BR_CURRENT_ACTOR] = (uint8_t)(3 + (NEXT() & 7));
        r[BR_AI_SCRIPT_PTR] = (uint8_t)pos[i]; r[0xB1D3] = (uint8_t)(pos[i] >> 8);
        s->cpu->a = 0;
        r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
        memcpy(work, r, 0x20000);
        int unp = 0, my = CtBattleAiAC14Sweep(work, rom, &unp);
        int stop = (my < 0) ? -1 : aiEvalRunRom(s, 0xAC14, 0, NULL);
        if (my >= 0 && stop == 0) valSeen[v]++;
        snprintf(tag, sizeof tag, "AC14 val%02X at CC:%04X slot%d B18B=%02X st%d", v, pos[i] + 1, k, work[BR_CURRENT_ACTOR], bi);
        aiEvalGrade(&t4, tag, work, r, my, stop);
      }
  }
  // ---- phase 5: each C1/B88D turn handler, ops 00-16, from C1/8D88's JSR ----
  // The cursor on every entry of that op in the ROM's scripts (both blocks of every id and the two status scripts,
  // walked by FD/BA4A), topped up to 24 positions with other bank-$CC occurrences of the byte (operands whatever follows);
  // the slot drawn ($AEC8 = $B252, $B18B = +3), $AEE3 = the op, $B3B8 / $B16E / $5E15 from the fuzzed seed; A = X = op*2.
  // C1/C1DD (02 / 12 / 15) is stubbed on both sides, its outputs seeded, so the tech's tail after it -- C1/AD09, C1/AD35,
  // FD/AAD2's multiply, C1/AC89, C1/ACCE, the name -- is graded too.
  AiEvalTally t5; memset(&t5, 0, sizeof t5);
  int turnSeen[0x17]; memset(turnSeen, 0, sizeof turnSeen);
  int msgBad = 0, msgSeen = 0, arrivals = 0, revives = 0;
  for (int op = 0; op <= AIT_REVIVE_SET_STATS; op++) {
    static int ent[4096]; int ne = 0;
    for (int id = 0; id < 0x102 && ne < 4096; id++) {             // 100 / 101: CC/8D08 and CC/8D1E (C1/B4AA)
      int q = id < 0x100 ? (rom[0x0C8B08 + id * 2] | (rom[0x0C8B08 + id * 2 + 1] << 8)) : (id == 0x100 ? 0x8D08 : 0x8D1E);
      for (int blk = 0; blk < 2; blk++) {
        for (int g = 0; g < 40 && rom[0x0C0000 + q] != 0xFF; g++) {
          while (rom[0x0C0000 + q] != 0xFE) q = (q + 1) & 0xFFFF;   // the condition area, to its FE (C1/8C53's scan)
          q = (q + 1) & 0xFFFF;
          for (int m = 0; m < 40 && rom[0x0C0000 + q] != 0xFE; m++) {
            int o = rom[0x0C0000 + q], len = (o <= AIT_REVIVE_SET_STATS) ? rom[0x3DBA4A + o] : 0;
            if (o == AIT_RANDOM_ENTRY) { q = (q + 1) & 0xFFFF; continue; }  // the random branch's own byte
            if (o > AIT_REVIVE_SET_STATS || len == 0 || len >= 0x80) break;
            if (o == op && ne < 4096) ent[ne++] = q;
            q = (q + len) & 0xFFFF;
          }
          while (rom[0x0C0000 + q] != 0xFE) q = (q + 1) & 0xFFFF;
          q = (q + 1) & 0xFFFF;
        }
        q = (q + 1) & 0xFFFF;
      }
    }
    int real = ne, nraw = 0;
    for (int p = 1; p < 0xFFE0; p++) if (rom[0x0C0000 + p] == op) nraw++;   // 24 raw ones, evenly over the bank
    for (int p = 1, seen = 0, want = 0; p < 0xFFE0 && ne < 4096 && want < 24; p++)
      if (rom[0x0C0000 + p] == op && seen++ == (want * nraw) / 24) { ent[ne++] = p; want++; }
    int step = ne > 48 ? ne / 48 : 1;
    uint16_t hand = (uint16_t)(rom[0x01B88D + op * 2] | (rom[0x01B88D + op * 2 + 1] << 8));
    for (int i = 0; i < ne; i += step)
      for (int bi = 0; bi < nb; bi++) {
        uint8_t* r = s->ram;
        memcpy(r, base[bi], 0x20000);
        int k = NEXT() & 7;
        aiEvalFuzz(r, &rng);
        r[BR_ENEMY_TURN_SLOT] = r[BR_AI_EVAL_SLOT] = (uint8_t)k; r[BR_CURRENT_ACTOR] = (uint8_t)(k + 3);
        r[BR_AI_SCRIPT_PTR] = (uint8_t)ent[i]; r[0xB1D3] = (uint8_t)(ent[i] >> 8);
        r[BR_ENEMY_TURN_OP] = (uint8_t)op; r[BR_AI_COMMIT_STATE] = 0;
        if (NEXT() & 1) r[BR_ENEMY_TURN_VERDICT] = (uint8_t)NEXT();
        if (NEXT() & 1) r[BR_AI_STORED_TARGET + k] = (uint8_t)(NEXT() % 12);
        if (NEXT() & 1) r[0x5E15 + k] = (uint8_t)(NEXT() % 12);
        uint8_t c1ddOut[13];                                       // what the stubbed C1/C1DD leaves: $AF23 (1 in 1 of 4:
        c1ddOut[0] = (NEXT() & 3) == 0 ? 1 : 0;                    //   C1/9B3B), the victim count and list, written at its
        c1ddOut[1] = (uint8_t)(1 + NEXT() % 4);                    //   JSR on both sides
        for (int q = 0; q < 0x0B; q++) c1ddOut[2 + q] = (NEXT() & 7) == 0 ? 0xFF : (uint8_t)(NEXT() % 11);
        if (op == AIT_ADD_STAT && (NEXT() & 1)) {                  // half of 0C's: its block byte high, so a subtract can
          int x = ((r[BR_CURRENT_ACTOR] << 7) + rom[0x0C0000 + ((ent[i] + 1) & 0xFFFF)]) & 0xFFFF;   //   leave bit 7 set
          r[(0x5E2D + x) & 0x1FFFF] = (uint8_t)(NEXT() | 0x80);
        }
        if (op == AIT_TRANSFORM && (NEXT() & 1)) {                 // half of 07's cases: a hidden seat of the formation
          int x = 3 + (NEXT() & 7), id = rom[0x0C0000 + ((ent[i] + 1) & 0xFFFF)];   //   with the id it becomes, so the
          r[BR_STAGED_ID + x] = (uint8_t)id; r[0xAF12 + x] |= 0x80;      //   arrival (C1/9BE3 on) is graded, not only the miss
          if (NEXT() & 1) r[BR_SEAT_FORWARD + x] = (uint8_t)x;
          if (r[BR_ROSTER_ID + x] == id) r[BR_ROSTER_ID + x] = 0xFF;
        }
        s->cpu->a = (uint16_t)(op << 1); s->cpu->x = (uint16_t)(op << 1);   // C1/8D86 ASL A / TAX (B = 0, C1/8D74 TDC)
        r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
        memcpy(work, r, 0x20000);
        int unp = 0, myMsg = 0, romMsg = 0, my = CtBattleAiTurnSweep(work, rom, op, c1ddOut, &unp, &myMsg);
        int stop = (my < 0) ? -1 : aiTurnRunRom(s, hand, c1ddOut, &romMsg);
        if (my >= 0 && stop >= 0 && stop != 2) {
          turnSeen[op]++;
          if (romMsg) msgSeen++;
          if (op == AIT_TRANSFORM && !r[BR_AI_COMMIT_STATE]) arrivals++;       // 07 found its seat (C1/9BE3 on), FD/B438 or the HP copy
          if ((op == AIT_REVIVE || op == AIT_REVIVE_SET_STATS) && r[0x000C]) revives++;  // the revive loop brought a slot back (FD/B438 each)
          if (myMsg != romMsg) { msgBad++;
            if (msgBad <= 6) printf("  turn%02X at CC:%04X slot%d st%d: CD/0033 A = %02X on the ROM, %02X in the port\n",
                                    op, ent[i], k, bi, romMsg, myMsg); }
        }
        snprintf(tag, sizeof tag, "turn%02X at CC:%04X%s slot%d st%d", op, ent[i], i < real ? "" : " (raw)", k, bi);
        aiEvalGrade(&t5, tag, work, r, my, stop);
      }
  }
  #undef NEXT
  printf("sweepaieval: C1/AFD2 walk vs micro-executed C1/AFD2 -> %d/%d byte-exact over all of WRAM (%d mismatch, "
         "%d lost); %d stopped at the commit (C1/8C53), %d returned; %d excused (an unported condition or resolver); "
         "%d reached C1/0003 unflagged\n",
         t1.ok, t1.ok + t1.bad, t1.bad, t1.lost, t1.commits, t1.returns, t1.excused, t1.rogue);
  printf("sweepaieval: conditions the walk ran:");
  for (int i = 0; i < 0x30; i++) if (condSeen[i]) printf(" %02X:%d", i, condSeen[i]);
  printf("\n");
  printf("sweepaieval: C1/B80D handlers alone vs micro-executed -> %d/%d byte-exact (%d mismatch, %d lost); %d committed, "
         "%d returned; %d excused; %d reached C1/0003 unflagged\n",
         t2.ok, t2.ok + t2.bad, t2.bad, t2.lost, t2.commits, t2.returns, t2.excused, t2.rogue);
  int handMissing = 0;
  printf("sweepaieval: handlers graded:");
  for (int i = 0; i <= 0x28; i++) {
    if (i == 0x0F) continue;                                  // C1/2C02's path test: unported
    printf(" %02X:%d", i, handSeen[i]);
    if (!handSeen[i]) handMissing++;
  }
  printf("\n");
  printf("sweepaieval: C1/8C3E commit vs micro-executed -> %d/%d byte-exact (%d mismatch, %d lost); %d excused\n",
         t3.ok, t3.ok + t3.bad, t3.bad, t3.lost, t3.excused);
  printf("sweepaieval: eval ops the commit ran:");
  for (int i = 0; i < 0x20; i++) if (opSeen[i]) printf(" %02X:%d", i, opSeen[i]);
  printf("\n");
  if (handMissing) printf("sweepaieval: FAIL -- %d handler(s) never graded\n", handMissing);
  printf("sweepaieval: C1/AC14 + C1/B8BB resolvers 00-38 vs micro-executed -> %d/%d byte-exact (%d mismatch, %d lost); "
         "%d excused (C1/2986's 06 07 17 18, a revive inside 05); 0 reached C1/0003 unflagged: %s\n",
         t4.ok, t4.ok + t4.bad, t4.bad, t4.lost, t4.excused, t4.rogue ? "NO" : "yes");
  int valMissing = 0;
  printf("sweepaieval: resolvers graded:");
  for (int v = 0; v <= AIL_RANDOM_OTHER_ENEMY; v++) {
    printf(" %02X:%d", v, valSeen[v]);
    if (!valSeen[v] && !(v == AIL_NEAREST_PC || v == AIL_FARTHEST_PC || v == AIL_NEAREST_OTHER_ENEMY ||
        v == AIL_FARTHEST_ENEMY)) valMissing++;
  }
  printf("\n");
  printf("sweepaieval: C1/B88D turn handlers vs micro-executed -> %d/%d byte-exact (%d mismatch, %d lost); %d past a "
         "stubbed C1/C1DD, %d returned without; %d excused; %d reached C1/0003 unflagged; CD/0033 posted %d, its A %d wrong\n",
         t5.ok, t5.ok + t5.bad, t5.bad, t5.lost, t5.commits, t5.returns, t5.excused, t5.rogue, msgSeen, msgBad);
  int turnMissing = 0;
  printf("sweepaieval: turn handlers graded:");
  for (int op = 0; op <= AIT_REVIVE_SET_STATS; op++) {
    printf(" %02X:%d", op, turnSeen[op]);
    if (!turnSeen[op] && op != AIT_RUN_ENTRIES) turnMissing++;
  }
  printf("; 07 arrivals %d, 10/16 revives %d\n", arrivals, revives);
  if (!arrivals || !revives) turnMissing++;
  if (valMissing || turnMissing)
    printf("sweepaieval: FAIL -- %d resolver(s) / %d turn handler(s) never graded\n", valMissing, turnMissing);
  CtOracleDestroy(s); free(rom);
  return (t1.bad || t1.lost || !t1.commits || t2.bad || t2.lost || !t2.commits || !t2.returns || t3.bad || t3.lost ||
          !t3.ok || handMissing || t4.bad || t4.lost || t5.bad || t5.lost || msgBad || valMissing || turnMissing) ? 1 : 0;
}

// --sweepband25a3: C1/25A3, C1/1FDD's routine 0, the band (battle.c battleAreaBand25A3), against the ROM on the same WRAM,
// all of it compared but $0000-$01FF (the routine's scratch $80-$92 / $AE and C1/0222's $D3-$E2 are port locals). Battle
// states give the WRAM; fuzzed: the side $9604, the attacker $9605 and target $9606 (0..A), the half-width $9607 (1..4),
// $9608 (C1/C78D / C1/C813 stage the area entry's bit 7 there: the enemies' area 08 has 0, Flame Toss's area 05 has 1),
// the candidate gates $96F5 / $9FF7 bit 7 / $A0A8 / $A09B, and the feet $1D0C / $1D23 (half the cases strung along the
// attacker-target line, so the band takes several victims). Entry: C1/1FDD's `JSR ($1FEA,X)` (DB = $7E, D = 0, M 8-bit,
// X 16-bit), NMI and IRQs off. The tally counts cases with two victims or more, by side and $9608.
int runSweepBand25A3(const char* romPath) {
  static const char* STATES[] = {
    "saves/battle_re/bat3_lake.state", "saves/battle_re/bat9_lake.state", "saves/battle_re/gato_cyclone.state",
    "saves/battle_re/forest_battle_3hetake.state",
  };
  enum { NST = sizeof STATES / sizeof STATES[0] };
  static uint8_t base[NST][0x20000];
  static uint8_t work[0x20000];
  int nb = 0; uint8_t* rom = NULL; Snes* s = NULL;
  for (int i = 0; i < NST; i++) {
    uint8_t* r = NULL;
    Snes* t = ctLoadStateOracle(romPath, STATES[i], &r);
    if (!t) { printf("sweepband25a3: FAIL -- cannot load %s\n", STATES[i]); continue; }
    memcpy(base[nb++], t->ram, 0x20000);
    if (!s) { s = t; rom = r; } else { CtOracleDestroy(t); free(r); }
  }
  if (!s || nb != NST) { if (s) { CtOracleDestroy(s); free(rom); } return 2; }
  uint32_t rng = 0x2468ACE1;
  #define NEXT() (rng = rng * 1103515245u + 12345u, (int)((rng >> 16) & 0xFF))
  int ok = 0, bad = 0, lost = 0, shown = 0, multi[2][2] = { { 0, 0 }, { 0, 0 } }, cases = 8000;
  for (int c = 0; c < cases; c++) {
    uint8_t* r = s->ram;
    memcpy(r, base[c % nb], 0x20000);
    int side = (NEXT() & 3) == 0 ? (NEXT() | 1) : (NEXT() & 1);
    int far = (NEXT() & 3) == 0 ? (NEXT() | 1) : (NEXT() & 1);
    int a = NEXT() % 11, t = NEXT() % 11;
    r[BR_AREA_SIDE] = (uint8_t)side; r[BR_AREA_ORIGIN] = (uint8_t)a; r[BR_AREA_TARGET] = (uint8_t)t;
    r[BR_AREA_SIZE] = (uint8_t)(1 + NEXT() % 4); r[BR_AREA_FAR_EDGE] = (uint8_t)far;
    for (int k = 0; k < 11; k++) {
      r[BR_PRESENT + k] = (NEXT() & 7) ? 1 : 0;
      r[BR_HIDDEN + k] = (uint8_t)((NEXT() & 7) ? (NEXT() & 0x7F) : (NEXT() | 0x80));
      r[BR_TARGET_DELISTED + k] = (NEXT() & 7) ? 0 : (uint8_t)(NEXT() | 1);
      r[BR_EQUIP_STOLEN + k] = (NEXT() & 7) ? 0 : (uint8_t)(NEXT() | 1);
      r[0x1D0C + k] = (uint8_t)NEXT(); r[0x1D23 + k] = (uint8_t)NEXT();
    }
    if (c & 1) {                                        // strung along the attacker-target line, past the target too
      int ax = 0x20 + NEXT() % 0xC0, ay = 0x30 + NEXT() % 0x90, tx = 0x20 + NEXT() % 0xC0, ty = 0x30 + NEXT() % 0x90;
      r[0x1D0C + a] = (uint8_t)ax; r[0x1D23 + a] = (uint8_t)ay;
      if (t != a) { r[0x1D0C + t] = (uint8_t)tx; r[0x1D23 + t] = (uint8_t)ty; }
      for (int k = 0; k < 11; k++) {
        if (k == a || k == t) continue;
        int f = NEXT() % 0x180;                         // 0..1.5 of the way, in 1/256ths
        int jx = (NEXT() % 0x31) - 0x18, jy = (NEXT() % 0x31) - 0x18;
        r[0x1D0C + k] = (uint8_t)(ax + (tx - ax) * f / 256 + jx);
        r[0x1D23 + k] = (uint8_t)(ay + (ty - ay) * f / 256 + jy);
      }
    }
    s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
    s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
    s->cpu->waiting = false; s->cpu->stopped = false;
    s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
    s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
    s->cpu->k = 0xC1; s->cpu->pc = 0x25A3;
    s->nmiEnabled = false; s->hIrqEnabled = false; s->vIrqEnabled = false;
    memcpy(work, r, 0x20000);
    CtBattleAreaBandMem(work);
    if (CtOracleRunToPC(s, 0xC1, 0xFFFE, 2000000) < 0) { lost++; continue; }
    int nd = 0, first = -1;
    for (int k = 0x0200; k < 0x20000; k++)
      if (work[k] != r[k]) { if (first < 0) first = k; nd++; }
    if (!nd) {
      ok++;
      if (r[BR_TARGET_CANDIDATES] != 0xFF && r[BR_TARGET_CANDIDATES + 1] != 0xFF) multi[side != 0][far != 0]++;
      continue;
    }
    bad++;
    if (shown < 10) { shown++;
      printf("  case %d st%d side %02X a %d t %d w %d far %02X: %d byte(s) differ:", c, c % nb, side, a, t, r[BR_AREA_SIZE], far, nd);
      int n = 0;
      for (int k = first; k < 0x20000 && n < 12; k++)
        if (work[k] != r[k]) { printf(" $%04X C=%02X RO=%02X", k, work[k], r[k]); n++; }
      printf("\n"); }
  }
  #undef NEXT
  printf("sweepband25a3: C1/25A3 band vs micro-executed C1/25A3 -> %d/%d byte-exact over all of WRAM but $0000-$01FF "
         "(%d mismatch, %d lost); two victims or more: enemies' side $9608 0 %d, non-zero %d; the party's side $9608 0 %d, "
         "non-zero %d\n", ok, ok + bad, bad, lost, multi[0][0], multi[0][1], multi[1][0], multi[1][1]);
  CtOracleDestroy(s); free(rom);
  return (bad || lost || !multi[0][0] || !multi[0][1] || !multi[1][0] || !multi[1][1]) ? 1 : 0;
}

// --sweeptechpass: C1/F205, the victory's tech pass (single techs, then dual and triple), battle.c's battleTechPass,
// against the ROM on the same WRAM, all of it compared but the stack page. Five battle states give the WRAM; fuzzed: the
// rosters $AEFF[0..2], each seat's block (+$00 the id, +$02 bit 4, the countdown +$2D, the lifetime TP +$16..18 up to the
// 98967F cap), the tech levels $2830.. and bits $2837.., the dual/triple flags $283E.., the TP pool $B2DB-$B2DD,
// $B2AF / $B2B3.. / $B3CC / $B1F4 and $7F:01E0 (the magic gate). Entry: C1/F9E3's JSR (DB = $7E, D = 0, M 8-bit, X 16-bit),
// NMI and IRQs off (the CPU's accesses advance the beam). The tally counts cases where each kind of tech was learned.
int runSweepTechPass(const char* romPath) {
  static const char* STATES[] = {
    "saves/attract_demo_battle_f1850.state", "saves/attract_07d_battle_f4540.state",
    "saves/battle_re/bat3_lake.state", "saves/battle_re/gato_cyclone.state",
    "saves/battle_re/forest_battle_3hetake.state",
  };
  enum { NST = sizeof STATES / sizeof STATES[0] };
  static uint8_t base[NST][0x20000];
  static uint8_t work[0x20000];
  int nb = 0; uint8_t* rom = NULL; Snes* s = NULL;
  for (int i = 0; i < NST; i++) {
    uint8_t* r = NULL;
    Snes* t = ctLoadStateOracle(romPath, STATES[i], &r);
    if (!t) { printf("sweeptechpass: FAIL -- cannot load %s\n", STATES[i]); continue; }
    memcpy(base[nb++], t->ram, 0x20000);
    if (!s) { s = t; rom = r; } else { CtOracleDestroy(t); free(r); }
  }
  if (!s || nb != NST) { if (s) { CtOracleDestroy(s); free(rom); } return 2; }
  uint32_t rng = 0x13572468;
  #define NEXT() (rng = rng * 1103515245u + 12345u, (int)((rng >> 16) & 0xFF))
  int ok = 0, bad = 0, lost = 0, shown = 0, singles = 0, duals = 0, triples = 0;
  for (int c = 0; c < 6000; c++) {
    uint8_t* r = s->ram;
    memcpy(r, base[c % nb], 0x20000);
    for (int k = 0; k < 3; k++) {
      r[BR_ROSTER_ID + k] = (NEXT() & 7) == 0 ? 0xFF : (uint8_t)(NEXT() % 7);
      int b = 0x5E2D + k * 0x80;
      r[b + 0x00] = (NEXT() & 7) == 0 ? (uint8_t)(NEXT() % 7) : r[BR_ROSTER_ID + k];
      r[b + 0x02] = (uint8_t)((r[b + 0x02] & ~0x10) | ((NEXT() & 3) == 0 ? 0x10 : 0));
      int cd = NEXT() | ((NEXT() & 3) << 8); r[b + 0x2D] = (uint8_t)cd; r[b + 0x2E] = (uint8_t)(cd >> 8);
      if ((NEXT() & 7) == 0) { r[b + 0x16] = (uint8_t)(0x70 + (NEXT() & 0x1F)); r[b + 0x17] = 0x96; r[b + 0x18] = 0x98; }
      else { r[b + 0x16] = (uint8_t)NEXT(); r[b + 0x17] = (uint8_t)NEXT(); r[b + 0x18] = (uint8_t)(NEXT() & 3); }
    }
    for (int i = 0; i < 7; i++) { r[0x2830 + i] = (uint8_t)(NEXT() % 9); r[0x2837 + i] = (uint8_t)NEXT(); }
    for (int i = 0; i < 0x30; i++) r[0x283E + i] = (NEXT() & 1) ? 0 : (uint8_t)NEXT();
    int pool = NEXT() | ((NEXT() & 7) << 8);
    r[BR_TP_POOL] = (uint8_t)pool; r[0xB2DC] = (uint8_t)(pool >> 8); r[0xB2DD] = (uint8_t)(NEXT() & 1);
    r[BR_RESULT_LINE_FLAGS] = (uint8_t)NEXT(); r[0xB2B3] = (uint8_t)NEXT(); r[0xB2B4] = (uint8_t)NEXT(); r[0xB2B5] = (uint8_t)NEXT();
    uint8_t m7f = (uint8_t)NEXT(); r[0x101E0] = m7f;
    s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
    s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
    s->cpu->waiting = false; s->cpu->stopped = false;
    s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
    s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
    s->cpu->k = 0xC1; s->cpu->pc = 0xF205;
    s->nmiEnabled = false; s->hIrqEnabled = false; s->vIrqEnabled = false;
    memcpy(work, r, 0x20000);
    CtBattleTechPass(work, rom, m7f);
    if (CtOracleRunToPC(s, 0xC1, 0xFFFE, 5000000) < 0) { lost++; continue; }
    int nd = 0, first = -1;
    for (int a = 0; a < 0x20000; a++) {
      if (a >= 0x0100 && a < 0x0200) continue;
      if (work[a] != r[a]) { if (first < 0) first = a; nd++; }
    }
    if (!nd) {
      ok++;
      if (r[0xB2B3] & 0x08 || r[0xB2B4] & 0x08 || r[0xB2B5] & 0x08) singles++;
      if (r[0xB30F]) duals++;
      if (r[BR_LEARNED_TRIPLE_TECH] != 0xFF) triples++;
      continue;
    }
    bad++;
    if (shown < 10) { shown++;
      printf("  case %d st%d: %d byte(s) differ:", c, c % nb, nd);
      int n = 0;
      for (int a = first; a < 0x20000 && n < 12; a++) {
        if (a >= 0x0100 && a < 0x0200) continue;
        if (work[a] != r[a]) { printf(" $%04X C=%02X RO=%02X", a, work[a], r[a]); n++; }
      }
      printf("\n"); }
  }
  #undef NEXT
  printf("sweeptechpass: C1/F205 tech pass vs micro-executed C1/F205 -> %d/%d byte-exact over all of WRAM (%d mismatch, "
         "%d lost); cases with a single tech learned %d, a dual %d, a triple %d\n",
         ok, ok + bad, bad, lost, singles, duals, triples);
  CtOracleDestroy(s); free(rom);
  return (bad || lost || !singles || !duals || !triples) ? 1 : 0;
}

// --sweepmoveclass: C1/3760's enemy move classes 2, 3, 7 and 8 (no capture witnessed their modes), micro-executed in
// bank $C1. Entry state: M 8-bit, X/Y 16-bit, DB = $7E. X is 16-bit: C1/01F9 returns with B cleared (`AND #00FF` at
// C1/0205), and `CPY #000B` (C1/2914) and `CPX #0200` (C1/0208) are three-byte immediates. `LDX $9C` reads the word
// $9C/$9D, so $9D is seeded to 0.
// The class comes from the ROM: the seeded $A2B5 goes through CC/FBAB, and the handler is C1/3760[cls*2].
// Compared, poisoned first: $9786 (bearing), $96DE (facing), $98AF/$98B7 (the segment base), $98A7 (armed), $9829 (the
// arrival counter), $5E1D (the split commit), $9831/$9839 (the victim's recorded foot), $A039/$A050 (the C1/283D
// mirror), $A5FD and $9875 (classes 7 and 8 do not clear $A5FD; class 8 leaves $9875). Not compared: the DP scratch
// $80/$8C/$8E/$AE/$DB/$D3-$D6 (C locals in the port).
// Note: C1/28B0's presence gate is seeded to agree, not graded. The ROM reads `$96F5,Y`; the port reads $2980 / the
// staged record's +6 bit 7, a stand-in for $96F5,Y, which the port does not maintain (battle_enemy_move_target.md
// sec. F.4).

// C1/285A's four box rows for one combatant, as the ROM writes them. C1/28B0 reads the pre-built rows
// $975A/$9770/$9765/$977B for every other body (in the live engine C1/283D refreshes them), so the sweep seeds them.
// Note: the clamps branch on the sign of the position, not of the result: `BMI ->12868` subtracts with no floor
// when the foot is >= $80, and the max side clamps to $FF only when a foot >= $80 wraps under it. Seeding from the
// ROM's formula lets the sweep grade battleBoxAt.
static void mvSeedBoxRows(uint8_t* r, int c) {
  int px = r[BR_POS_MIRROR_X + c], py = r[BR_POS_MIRROR_Y + c], ex = r[BR_BOX_HALF_EXTENT_X + c], ey = r[BR_BOX_HALF_EXTENT_Y + c], v;
  v = (px - ex) & 0xFF;  if (!(px & 0x80) && (v & 0x80)) v = 0;              // 1285B-12869 -> $975A
  r[BR_BOX_MIN_X + c] = (uint8_t)v;
  v = (px + ex) & 0xFF;  if ((px & 0x80) && !(v & 0x80)) v = 0xFF;           // 1286F-1287D -> $9770
  r[BR_BOX_MAX_X + c] = (uint8_t)v;
  v = (py - ey) & 0xFF;  if (!(py & 0x80) && (v & 0x80)) v = 0;              // 12884-12892 -> $9765
  r[BR_BOX_MIN_Y + c] = (uint8_t)v;
  r[BR_BOX_MAX_Y + c] = (uint8_t)((r[0x2989] & 0x04) ? py : ((py + 8) & 0xFF));    // 12897-128AC -> $977B
}
int runSweepMoveClass(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  // battle.c caches the ROM separately (CC/FBAB and $C0F700 are read through it); without it the probe's
  // class lookup returns -1 for every case.
  if (!CtBattleLoadRom(romPath)) { printf("FAIL: CtBattleLoadRom cache\n");
                                   CtOracleDestroy(s); free(rom); return 4; }
  static uint8_t work[0x20000];
  const int SLOT = 1, CMB = SLOT + 3;

  // Every mode CC/FBAB maps to one of the four: class 2 = 07/1B/1E/1F, class 3 = 08/09,
  // class 7 = 11..18 (the handler's `else` arm is 0x18, not dead code), class 8 = 19 alone.
  static const int MODE[] = { 0x07, 0x1B, 0x1E, 0x1F, 0x08, 0x09,
                              0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19 };
  // self (x,y) and target (x,y). Rows 0-3 put the target on each side; row 4 shares the actor's
  // 32-pixel cell on both axes and row 5 on neither, which separates class 3's C1/0119 arrival test
  // (`LSR A` x5) from a plain coordinate compare.
  static const int POS[6][4] = {
    { 0x60, 0x60, 0xA0, 0x60 }, { 0xA0, 0x60, 0x60, 0x60 },
    { 0x60, 0x60, 0x60, 0xA0 }, { 0x60, 0xA0, 0x60, 0x60 },
    { 0x64, 0x66, 0x7B, 0x79 }, { 0x64, 0x66, 0x84, 0x86 },
  };
  static const int NBODY[3] = { -1, 0, 5 };   // no other body / a PC on top of the actor / an enemy far off
  int ok = 0, bad = 0, shown = 0, lost = 0, skipped = 0;
  int clsSeen = 0, blockedSeen = 0, clearSeen = 0;

  for (int mi = 0; mi < (int)(sizeof MODE / sizeof MODE[0]); mi++)
   for (int pi = 0; pi < 6; pi++)
    for (int gi = 0; gi < 3; gi++)
     for (int bi = 0; bi < 3; bi++) {
      uint8_t* r = s->ram;
      int mode = MODE[mi];
      // ---- the inputs ----
      r[0x9C] = (uint8_t)SLOT; r[0x9D] = 0;                 // `LDX $9C` reads the word (X is 16-bit)
      r[BR_MOVE_MODE_DISPATCHED] = (uint8_t)mode;                            // C1/373B's store: the mode being dispatched
      for (int c = 0; c < 11; c++) {
        r[0x1D0C + c] = 0x10; r[0x1D23 + c] = 0x10;         // parked well away from the actor
        r[BR_POS_MIRROR_X + c] = 0x10; r[BR_POS_MIRROR_Y + c] = 0x10;
        r[BR_BOX_HALF_EXTENT_X + c] = 8;    r[BR_BOX_HALF_EXTENT_Y + c] = 8;            // the C1/285A half-extents
        r[BR_PRESENT + c] = 0;                                  // absent (the ROM's gate)
        if (c < 3) r[0x2980 + c] = 0x80;                    // absent (the port's PC stand-in)
        r[BR_HIDDEN + c] = 0; r[BR_FRONT_ENTRY + c] = 0;
      }
      for (int k = 0; k < 8; k++) r[0x29BF + k * 12 + 6] = 0x80;   // absent (the port's enemy stand-in)
      r[0x1D0C + CMB] = (uint8_t)POS[pi][0]; r[0x1D23 + CMB] = (uint8_t)POS[pi][1];
      r[BR_POS_MIRROR_X + CMB] = (uint8_t)POS[pi][0]; r[BR_POS_MIRROR_Y + CMB] = (uint8_t)POS[pi][1];
      r[0x1D0C + 0]   = (uint8_t)POS[pi][2]; r[0x1D23 + 0]   = (uint8_t)POS[pi][3];
      r[BR_POS_MIRROR_X + 0]   = (uint8_t)POS[pi][2]; r[BR_POS_MIRROR_Y + 0]   = (uint8_t)POS[pi][3];
      r[BR_ENEMY_MOVE_TARGET + SLOT] = 0;                                 // the move-target is PC seat 0
      r[0x2989] = (uint8_t)((pi & 1) ? 0x04 : 0x00);        // C1/2897's box-bottom rule, both ways
      // the actor is present on both sides' readings
      r[BR_PRESENT + CMB] = 1; r[0x29BF + SLOT * 12 + 6] = 0x00;
      if (NBODY[bi] >= 0) {                                 // one more body, present on both readings
        int c = NBODY[bi];
        r[BR_PRESENT + c] = 1;
        if (c < 3) r[0x2980 + c] = 0x00; else r[0x29BF + (c - 3) * 12 + 6] = 0x00;
        int bx = (bi == 1) ? POS[pi][0] : 0x20, by = (bi == 1) ? POS[pi][1] : 0x20;
        r[0x1D0C + c] = (uint8_t)bx; r[0x1D23 + c] = (uint8_t)by;
        r[BR_POS_MIRROR_X + c] = (uint8_t)bx; r[BR_POS_MIRROR_Y + c] = (uint8_t)by;
      }
      for (int c = 0; c < 11; c++) mvSeedBoxRows(r, c);      // what C1/283D leaves for C1/28B0 to read
      for (int t = 0; t < 256; t++) {                       // the C1/2926 arena grid, staged at $7E7BFD
        int tx = t & 15, ty = t >> 4;
        r[0x7BFD + t] = (gi == 0) ? 0x00
                      : (gi == 1) ? (uint8_t)(((tx + ty) & 1) ? 0x40 : 0x00)
                                  : (uint8_t)((tx >= 8) ? 0x80 : 0x00);
      }
      r[0x5E0D + SLOT] = 0x37;                              // the requested mode class 2/3 commit to $5E1D
      // ---- poison every output ----
      static const int OUT[] = { 0x9786, 0x96DE, 0x98AF, 0x98B7, 0x98A7, 0x9829, 0x5E1D, 0x9831, 0x9839 };
      for (int k = 0; k < (int)(sizeof OUT / sizeof OUT[0]); k++) r[OUT[k] + SLOT] = 0x5A;
      r[BR_MOVE_ORBIT_CAPTURED + SLOT] = 0x5A; r[BR_GRID_CLASS_RELAX] = 0x5A;
      r[BR_ENEMY_BEARING_LATCH + SLOT] = 0;                                 // not a class-1 run: the stored-bearing latch is clear
      memcpy(work, r, 0x20000);

      int cls = CtBattleMoveClassProbe(work, SLOT);
      if (cls < 0) { skipped++; continue; }
      clsSeen |= 1 << cls;

      int handler = rom[0x013760 + cls * 2] | (rom[0x013760 + cls * 2 + 1] << 8);   // C1/3760, the ROM's own
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;   // DB: the $97xx box rows
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xC1; s->cpu->pc = (uint16_t)handler;
      if (CtOracleRunToPC(s, 0xC1, 0xFFFE, 200000) < 0) { lost++; continue; }

      if (r[BR_ENEMY_SEGMENT_LIVE + SLOT]) clearSeen++; else blockedSeen++;
      int diff = 0;
      for (int k = 0; k < (int)(sizeof OUT / sizeof OUT[0]); k++)
        if (work[OUT[k] + SLOT] != r[OUT[k] + SLOT]) diff = 1;
      if (work[BR_MOVE_ORBIT_CAPTURED + SLOT] != r[BR_MOVE_ORBIT_CAPTURED + SLOT]) diff = 1;
      if (work[BR_GRID_CLASS_RELAX] != r[BR_GRID_CLASS_RELAX]) diff = 1;
      if (work[BR_POS_MIRROR_X + CMB] != r[BR_POS_MIRROR_X + CMB]) diff = 1;
      if (work[BR_POS_MIRROR_Y + CMB] != r[BR_POS_MIRROR_Y + CMB]) diff = 1;
      if (!diff) ok++;
      else {
        bad++;
        if (shown < 8) { shown++;
          printf("  3760 mism cls%d mode%02X pos%d grid%d body%d:\n"
                 "        C  ang=%02X face=%02X base=%02X,%02X act=%02X arr=%02X 5E1D=%02X rec=%02X,%02X "
                 "mir=%02X,%02X A5FD=%02X 9875=%02X\n"
                 "        RO ang=%02X face=%02X base=%02X,%02X act=%02X arr=%02X 5E1D=%02X rec=%02X,%02X "
                 "mir=%02X,%02X A5FD=%02X 9875=%02X\n",
                 cls, mode, pi, gi, bi,
                 work[BR_ENEMY_MOVE_BEARING+SLOT], work[BR_ENEMY_FACING + SLOT], work[BR_ENEMY_SEGMENT_BASE_X+SLOT], work[BR_ENEMY_SEGMENT_BASE_Y+SLOT],
                 work[BR_ENEMY_SEGMENT_LIVE+SLOT], work[BR_ENEMY_ARRIVED+SLOT], work[0x5E1D+SLOT], work[BR_ENEMY_SETTLE_VICTIM_X+SLOT],
                 work[BR_ENEMY_SETTLE_VICTIM_Y+SLOT], work[BR_POS_MIRROR_X+CMB], work[BR_POS_MIRROR_Y+CMB], work[BR_MOVE_ORBIT_CAPTURED+SLOT], work[BR_GRID_CLASS_RELAX],
                 r[BR_ENEMY_MOVE_BEARING+SLOT], r[BR_ENEMY_FACING + SLOT], r[BR_ENEMY_SEGMENT_BASE_X+SLOT], r[BR_ENEMY_SEGMENT_BASE_Y+SLOT],
                 r[BR_ENEMY_SEGMENT_LIVE+SLOT], r[BR_ENEMY_ARRIVED+SLOT], r[0x5E1D+SLOT], r[BR_ENEMY_SETTLE_VICTIM_X+SLOT],
                 r[BR_ENEMY_SETTLE_VICTIM_Y+SLOT], r[BR_POS_MIRROR_X+CMB], r[BR_POS_MIRROR_Y+CMB], r[BR_MOVE_ORBIT_CAPTURED+SLOT], r[BR_GRID_CLASS_RELAX]); }
      }
     }
  // The armed/stopped tally: class 2's blocked step is its arrival, so a grid that never blocks leaves
  // the stop paths unexercised.
  printf("sweepmoveclass: C1/3760 classes 2/3/7/8 vs micro-executed bank-$C1 handlers -> %d/%d "
         "byte-exact (%d mismatch, %d lost, %d not-these-classes); classes reached 0x%X; "
         "%d segments left ARMED / %d STOPPED\n",
         ok, ok + bad, bad, lost, skipped, clsSeen, clearSeen, blockedSeen);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --sweephitroll: C1/DC64, the physical to-hit roll, against battleHitCore. No scenario reaches C1/DC99's `>=` (no
// fixture's draw equals the percentage) or the $3A/$3B stat-offset fallback ($AEE9/$AEEA are always staged).
// hit and evade straddle the clamp ($63/$64) and the ratios that give a non-trivial percentage, and $26 (the RNG
// cursor) is swept so the roll lands above, below and on the percentage; the report counts the boundary cases.
// The whole 128 KB is compared with $16/$17/$18/$28-$2F/$32/$33/$AE4F poisoned first; the stack is excused (below).
int runSweepHitRoll(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000], base[0x20000];
  memcpy(base, s->ram, 0x20000);
  // hit and evade: zero (evade 0 forces the clamp, since hit >= 0 always), the real stat values the
  // fixtures carry (6, 8, 10, 100), ratios that divide unevenly, and the clamp's own $63/$64.
  static const int HIT[] = { 0x00, 0x01, 0x05, 0x06, 0x08, 0x0A, 0x32, 0x63, 0x64, 0xFF };
  static const int EVA[] = { 0x00, 0x01, 0x03, 0x06, 0x08, 0x0A, 0x40, 0x63, 0x64, 0xFF };
  const int NH = (int)(sizeof HIT / sizeof HIT[0]), NE = (int)(sizeof EVA / sizeof EVA[0]);
  static const int OUT[] = { 0x0016, 0x0017, 0x0018, 0x0028, 0x0029, 0x002A, 0x002B, 0x002C, 0x002D,
                             0x002E, 0x002F, 0x0032, 0x0033, 0xAE4F };
  const int NO = (int)(sizeof OUT / sizeof OUT[0]);
  int ok = 0, bad = 0, shown = 0, lost = 0, stackLow = 0x0200;
  int nClamp = 0, nDivide = 0, nHit = 0, nMiss = 0, nBoundary = 0;
  for (int hi = 0; hi < NH; hi++)
   for (int ei = 0; ei < NE; ei++)
    for (int seed = 0; seed < 24; seed++) {                 // $26: the RNG cursor -> 24 different rolls
      uint8_t* r = s->ram;
      memcpy(r, base, 0x20000);
      r[0x26] = (uint8_t)(seed * 7 + 3);                    // the stream position C1/AF22 walks
      for (int k = 0; k < NO; k++) r[OUT[k]] = 0x5A;        // poison every byte the routine writes
      r[0x16] = (uint8_t)HIT[hi];                           // the two staged stats (C1/D174)
      r[0x18] = (uint8_t)EVA[ei];
      if (HIT[hi] >= EVA[ei]) nClamp++; else nDivide++;
      memcpy(work, r, 0x20000);
      int pct = 0, roll = 0;
      int my = CtBattleHitCoreProbe(work, rom, &pct, &roll);
      if (pct == roll) nBoundary++;   // the one value where C1/DC99's `>=` and `>` disagree
      if (my) nHit++; else nMiss++;
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0000; s->cpu->db = 0x7E;
      s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0; s->cpu->c = false;
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xC1; s->cpu->pc = 0xDC64;
      if (CtOracleRunToPC(s, 0xC1, 0xFFFE, 200000) < 0) { lost++; continue; }
      // The stack page $0100-$01FF is excused: C1/DC64 nests (C1/C90B; C1/C92A, which brackets itself in
      // PHP/PLP; C1/AF22, which pushes $2C and calls C1/C92A again), and a C call pushes nothing. The report
      // prints the deepest address the oracle touched, so a deeper push shows.
      int diff = 0, at = -1;
      for (int k = 0; k < 0x20000 && !diff; k++) {
        if (k >= 0x0100 && k <= 0x01FF) {
          if (work[k] != r[k] && k < stackLow) stackLow = k;
          continue;
        }
        if (work[k] != r[k]) { diff = 1; at = k; }
      }
      if (!diff) ok++;
      else {
        bad++;
        if (shown < 8) { shown++;
          printf("  DC64 mism hit=%02X ev=%02X seed=%02X: first at $%05X C=%02X RO=%02X"
                 "  [C 16=%02X 17=%02X 18=%02X 2C=%02X%02X | RO 16=%02X 17=%02X 18=%02X 2C=%02X%02X]\n",
                 HIT[hi], EVA[ei], r[0x26], at, work[at], r[at],
                 work[0x16], work[0x17], work[0x18], work[0x2D], work[0x2C],
                 r[0x16], r[0x17], r[0x18], r[0x2D], r[0x2C]);
        }
      }
    }
  memcpy(s->ram, base, 0x20000);
  printf("sweephitroll: battleHitCore vs micro-executed C1/DC64 -> %d/%d byte-exact over the WHOLE "
         "128 KB image (%d mismatch, %d lost); %d cases clamp (hit >= evade), %d divide; "
         "verdicts %d HIT / %d MISS; %d equal-boundary cases (roll == pct, where C1/DC99's `>=` and "
         "`>` disagree); the nested call chain's STACK is excused down to $%04X, measured\n",
         ok, ok + bad, bad, lost, nClamp, nDivide, nHit, nMiss, nBoundary, stackLow);
  int armsOk = nClamp && nDivide && nHit && nMiss && nBoundary;
  if (!armsOk) printf("sweephitroll: FAIL -- an arm was never reached (%d/%d/%d/%d)\n",
                      nClamp, nDivide, nHit, nMiss);
  CtOracleDestroy(s); free(rom);
  return (bad || !armsOk) ? 1 : 0;
}
// --sweepstatfetch: C1/E9A8, C1/E9C5 and C1/D174, the staged block bases and the stat fetch that reads them, against
// battleStageBase / battleStatFetch.
// Phase 1: the two staging halves, identical eight-instruction routines that differ only in where they store; both
// are fall-through targets (nothing JSRs them).
// Phase 2: C1/D174 adds the caller's stat offset ($AEE9 / $AEEA) to the base and indexes $5E2D; a zero offset reads
// the block's +0 like any other (no fallback).
// Both compare the whole 128 KB with every output poisoned and excuse the stack (the JSR into C1/C90B).
int runSweepStatFetch(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000], base[0x20000];
  memcpy(base, s->ram, 0x20000);
  static const int IDX[] = { 0, 1, 2, 3, 4, 7, 10, 0xFF };      // the eleven combatants, plus $FF
  static const int OFF[] = { 0x00, 0x01, 0x3A, 0x3B, 0x45, 0xFF };   // stat offsets incl. zero
  const int NI = (int)(sizeof IDX / sizeof IDX[0]), NF = (int)(sizeof OFF / sizeof OFF[0]);
  int ok = 0, bad = 0, shown = 0, lost = 0, stackLow = 0x0200;
  int nStage = 0, nFetch = 0, nZeroOff = 0;
  for (int phase = 0; phase < 2; phase++)
   for (int ai = 0; ai < NI; ai++)
    for (int bi = 0; bi < NI; bi++)
     for (int fi = 0; fi < NF; fi++)
      for (int gi = 0; gi < NF; gi++) {
       if (phase == 0 && (fi || gi)) continue;                  // staging ignores the offsets
       uint8_t* r = s->ram;
       memcpy(r, base, 0x20000);
       // distinguishable block bytes, so a base or an offset that lands one slot out cannot match
       for (int k = 0; k < 0x600; k++) r[0x5E2D + k] = (uint8_t)((k * 0x2B + 0x11) & 0xFF);
       r[0xAEE9] = (uint8_t)OFF[fi]; r[0xAEEA] = (uint8_t)OFF[gi];
       r[0x16] = 0x5A; r[0x17] = 0x5A; r[0x18] = 0x5A; r[0x19] = 0x5A;
       r[0x28] = 0x5A; r[0x29] = 0x5A; r[0x2A] = 0x5A; r[0x2B] = 0x5A;
       r[0x2C] = 0x5A; r[0x2D] = 0x5A; r[0x2E] = 0x5A; r[0x2F] = 0x5A;
       if (phase == 0) { r[0xB1F4] = 0x5A; r[0xB1F5] = 0x5A; r[BR_TARGET_BLOCK_OFS] = 0x5A; r[BR_TARGET_BLOCK_OFS + 1] = 0x5A; }
       else {                                                   // D174 reads the bases
         r[0xB1F4] = (uint8_t)(IDX[ai] * 0x80); r[0xB1F5] = (uint8_t)((IDX[ai] * 0x80) >> 8);
         r[BR_TARGET_BLOCK_OFS] = (uint8_t)(IDX[bi] * 0x80); r[BR_TARGET_BLOCK_OFS + 1] = (uint8_t)((IDX[bi] * 0x80) >> 8);
         if (OFF[fi] == 0 || OFF[gi] == 0) nZeroOff++;
       }
       memcpy(work, r, 0x20000);
       if (phase == 0) { CtBattleStageBaseProbe(work, IDX[ai], 0); nStage++; }
       else            { CtBattleStatFetchProbe(work); nFetch++; }
       s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
       s->cpu->dp = 0x0000; s->cpu->db = 0x7E;
       s->cpu->a = 0; s->cpu->y = 0; s->cpu->c = false;
       s->cpu->x = (phase == 0) ? (uint16_t)IDX[ai] : 0;        // E9A8 takes the index in X
       s->cpu->waiting = false; s->cpu->stopped = false;
       s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
       s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
       s->cpu->k = 0xC1; s->cpu->pc = (phase == 0) ? 0xE9A8 : 0xD174;
       if (CtOracleRunToPC(s, 0xC1, 0xFFFE, 200000) < 0) { lost++; continue; }
       int diff = 0, at = -1;
       for (int k = 0; k < 0x20000 && !diff; k++) {
         if (k >= 0x0100 && k <= 0x01FF) {                      // the JSR into C1/C90B -- see sweepmuldiv
           if (work[k] != r[k] && k < stackLow) stackLow = k;
           continue;
         }
         if (work[k] != r[k]) { diff = 1; at = k; }
       }
       if (!diff) ok++;
       else {
         bad++;
         if (shown < 8) { shown++;
           printf("  %s mism idx=%02X/%02X off=%02X/%02X: first at $%05X C=%02X RO=%02X"
                  "  [C 16=%02X 18=%02X B1F4=%02X%02X B1F6=%02X%02X |"
                  " RO 16=%02X 18=%02X B1F4=%02X%02X B1F6=%02X%02X]\n",
                  phase ? "D174" : "E9A8", IDX[ai], IDX[bi], OFF[fi], OFF[gi], at, work[at], r[at],
                  work[0x16], work[0x18], work[0xB1F5], work[0xB1F4], work[BR_TARGET_BLOCK_OFS + 1], work[BR_TARGET_BLOCK_OFS],
                  r[0x16], r[0x18], r[0xB1F5], r[0xB1F4], r[BR_TARGET_BLOCK_OFS + 1], r[BR_TARGET_BLOCK_OFS]); }
       }
      }
  memcpy(s->ram, base, 0x20000);
  printf("sweepstatfetch: battleStageBase/battleStatFetch vs micro-executed C1/E9A8 + C1/D174 -> "
         "%d/%d byte-exact over the WHOLE 128 KB image (%d mismatch, %d lost); %d staging cases, "
         "%d fetch, %d of the fetches carry a ZERO stat offset (the case the deleted fallback used to "
         "special-case); the C1/C90B call's stack is excused down to $%04X, measured\n",
         ok, ok + bad, bad, lost, nStage, nFetch, nZeroOff, stackLow);
  int armsOk = nStage && nFetch && nZeroOff;
  if (!armsOk) printf("sweepstatfetch: FAIL -- an arm was never reached (%d/%d/%d)\n",
                      nStage, nFetch, nZeroOff);
  CtOracleDestroy(s); free(rom);
  return (bad || !armsOk) ? 1 : 0;
}
// --sweeprevalidate: C1/D63F-D68E and C1/AD09, the target re-validation and the bitmask it publishes, against
// battleTargetRevalidate / battleTargetMask. The second reader of the $AE6D forwarding table: C1/C8F7 hops once; this
// checks the landing and rerolls if the replacement is gone too. `LDX #0003 / LDA #0B` draws from [3, $0B), the enemy
// seats (battleRng's X is a base).
// Not reachable from a fixture: the $AE6D hop ($AE6D is identity in all battle fixtures, see --sweepredirect), the
// double-absent path, the D656 bail (every enemy seat dead) and the reroll with the divide's carried-in $2E.
// The exit (D691 on normal paths and the mode-2 skip, D742 on the bail) follows from the seed alone; the harness stops
// there and checks the port's return code against it. D685's retry has no bound, but the D646 pre-loop guarantees a
// living seat in 3..$0A; the oracle runs under an op cap, so a run that never arrives counts as lost.
int runSweepRevalidate(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000], base[0x20000];
  memcpy(base, s->ram, 0x20000);
  // Roster patterns over the eleven seats. P1 kills every enemy (the D656 bail); P3 makes the redirect's
  // landing seat absent too (the double-absent path); P4 leaves one alive in the reroll's eight-seat span.
  static const int PRES[5][0x0B] = {
    { 0,0,0, 0,0,0,0,0,0,0,0 },                                   // everyone present
    { 0,0,0, 1,1,1,1,1,1,1,1 },                                   // every enemy absent -> bail
    { 0,0,0, 0,1,0,0,0,0,0,0 },                                   // seat 4 absent
    { 0,0,0, 0,1,0,0,1,0,0,0 },                                   // seats 4 and 7 absent
    { 1,1,1, 1,1,1,1,1,1,0,1 },                                   // only seat 9 alive
  };
  static const uint8_t TAB[2][0x0B] = {
    { 0,1,2,3,4,5,6,7,8,9,10 },                                   // identity -- the fixtures' state
    { 0,1,2,3,6,5,4,9,8,7,10 },                                   // 4->6 and 7->9, the ROM's swap shape
  };
  static const int TGT[]  = { 0xFF, 0x00, 0x04, 0x07, 0x09 };     // $AECC
  static const int MODE[] = { 0x00, 0x02 };                       // $AE92: 2 skips the whole block
  static const int CNT[]  = { 0x00, 0x01 };                       // $AECB: AD09's own early return
  static const int IDX[]  = { 0x00, 0x51 };                       // $26
  static const int E2[]   = { 0x0000, 0x1234 };                   // $2E, carried into the reroll's divide
  int ok = 0, bad = 0, shown = 0, lost = 0, stackLow = 0x0200;
  int nSkip = 0, nBail = 0, nKeep = 0, nHop = 0, nRoll = 0, nMask = 0;
  for (int mi = 0; mi < 2; mi++)
   for (int pi = 0; pi < 5; pi++)
    for (int ti = 0; ti < 2; ti++)
     for (int gi = 0; gi < 5; gi++)
      for (int ci = 0; ci < 2; ci++)
       for (int ii = 0; ii < 2; ii++)
        for (int ei = 0; ei < 2; ei++) {
         uint8_t* r = s->ram;
         memcpy(r, base, 0x20000);
         for (int k = 0; k < 0x0B; k++) {
           r[BR_ROSTER_ID + k] = (uint8_t)(PRES[pi][k] ? 0xFF : 0x00);
           r[BR_SEAT_FORWARD + k] = TAB[ti][k];
         }
         r[BR_ACTION_KIND] = (uint8_t)MODE[mi];
         r[BR_TARGET_COUNT] = (uint8_t)CNT[ci];
         r[BR_TARGET_LIST] = (uint8_t)TGT[gi];
         r[BR_RESOLVED_TARGETS] = 0x5A; r[BR_ACTION_NO_TARGET] = 0x40;
         r[BR_PRIMARY_TARGET_MASK] = 0x5A; r[BR_PRIMARY_TARGET_MASK + 1] = 0x5A;                       // poison the mask
         r[0x00] = 0x5A; r[0x01] = 0x5A;                           // and AD09's scratch word
         r[0x26] = (uint8_t)IDX[ii];
         r[0x2E] = (uint8_t)E2[ei]; r[0x2F] = (uint8_t)(E2[ei] >> 8);
         r[0x25] = 0x5A; r[0x28] = 0x5A; r[0x29] = 0x5A; r[0x2A] = 0x5A; r[0x2B] = 0x5A;
         r[0x32] = 0x5A; r[0x33] = 0x5A; r[BR_RNG_DRAW_COUNT] = 0x5A;
         r[0x2989] = 0x00;                                         // bit 5 clear, as every fixture has it
         // Which exit the ROM must take, derived from the seed alone, not from the port's answer.
         int anyLiving = 0;
         for (int k = 3; k < 0x0B; k++) if (!PRES[pi][k]) { anyLiving = 1; break; }
         int skip = (MODE[mi] == 0x02);
         int bail = (!skip && !anyLiving);
         int stopPc = bail ? 0xD742 : 0xD691;
         // and which arm inside, so the report can prove every one was reached
         if (skip) nSkip++;
         else if (bail) nBail++;
         else {
           int g = TGT[gi];
           if (g != 0xFF && !PRES[pi][g]) nKeep++;
           else if (g != 0xFF && !PRES[pi][TAB[ti][g]]) { nHop++; }
           else nRoll++;
           if (!skip) nMask++;
         }
         memcpy(work, r, 0x20000);
         int cRc = CtBattleRevalidateProbe(work, rom);
         s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
         s->cpu->dp = 0x0000; s->cpu->db = 0x7E;
         s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0; s->cpu->c = false;
         s->cpu->waiting = false; s->cpu->stopped = false;
         s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
         s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
         s->cpu->k = 0xC1; s->cpu->pc = 0xD63F;
         if (CtOracleRunToPC(s, 0xC1, (uint16_t)stopPc, 200000) < 0) { lost++; continue; }
         int wantRc = skip ? 0 : bail ? -1 : 1;
         int diff = 0, at = -1;
         for (int k = 0; k < 0x20000 && !diff; k++) {
           if (k >= 0x0100 && k <= 0x01FF) {
             if (work[k] != r[k] && k < stackLow) stackLow = k;
             continue;
           }
           if (work[k] != r[k]) { diff = 1; at = k; }
         }
         if (cRc != wantRc) { diff = 2; }                          // the exit the block takes
         if (!diff) ok++;
         else {
           bad++;
           if (shown < 10) { shown++;
             printf("  mism mode=%02X pres=%d tab=%d tgt=%02X cnt=%d $26=%02X $2E=%04X: %s\n",
                    MODE[mi], pi, ti, TGT[gi], CNT[ci], IDX[ii], E2[ei],
                    (diff == 2) ? "wrong EXIT" : "bytes differ");
             if (diff == 2) printf("      port rc=%d, seed says %d\n", cRc, wantRc);
             else printf("      first at $%05X C=%02X RO=%02X  [C AECC=%02X AD8E=%02X AE95=%02X%02X"
                         " AF23=%02X | RO AECC=%02X AD8E=%02X AE95=%02X%02X AF23=%02X]\n",
                         at, work[at], r[at],
                         work[BR_TARGET_LIST], work[BR_RESOLVED_TARGETS], work[BR_PRIMARY_TARGET_MASK + 1], work[BR_PRIMARY_TARGET_MASK], work[BR_ACTION_NO_TARGET],
                         r[BR_TARGET_LIST], r[BR_RESOLVED_TARGETS], r[BR_PRIMARY_TARGET_MASK + 1], r[BR_PRIMARY_TARGET_MASK], r[BR_ACTION_NO_TARGET]);
           }
         }
        }
  memcpy(s->ram, base, 0x20000);
  printf("sweeprevalidate: battleTargetRevalidate/battleTargetMask vs micro-executed C1/D63F + C1/AD09 -> "
         "%d/%d match, %d mismatch, %d lost; arms: %d mode-2 skip, %d no-enemy bail, %d target KEPT, "
         "%d followed the $AE6D HOP, %d rerolled through C1/AF22 base 3, %d reached the mask; "
         "stack excused to $%04X, measured\n",
         ok, ok + bad, bad, lost, nSkip, nBail, nKeep, nHop, nRoll, nMask, stackLow);
  int armsOk = nSkip && nBail && nKeep && nHop && nRoll && nMask;
  if (!armsOk) printf("sweeprevalidate: FAIL -- an arm was never reached (%d/%d/%d/%d/%d/%d)\n",
                      nSkip, nBail, nKeep, nHop, nRoll, nMask);
  CtOracleDestroy(s); free(rom);
  return (bad || lost || !armsOk) ? 1 : 0;
}
// --sweeprng: C1/AF22, the battle RNG, micro-executed against battleRngBase.
// Two facts no fixture reaches: X is a base (the draw lands in [X, A); every ported caller passes X = 0, and
// C1/D65C's `LDX #0003 / LDA #0B` is not ported), and three of the five exits do not advance $26.
// C1/C92A divides a 32-bit dividend ($28 low, $2E high) and AF60-AF67 sets only $28, so $2E enters holding what
// the previous divide left; `table[$26] % count` is right only when $2E is zero. $2E is swept here, and the
// report counts the X = 0 draws that formula gets wrong.
int runSweepRng(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000], base[0x20000];
  memcpy(base, s->ram, 0x20000);
  // A at entry: zero (the count-0 exit), one, the 8 and 0x0B two real call sites use, the 100 the hit
  // roll uses, and $FF -- which with base 0 is the (A-X) == $FF span exit.
  static const int CNT[]  = { 0x00, 0x01, 0x02, 0x08, 0x0B, 0x40, 0x63, 0x64, 0xFF };
  // X at entry: zero (every ported caller), the 3 C1/D65C passes, values that meet A, and $FF (exit 1).
  static const int BAS[]  = { 0x00, 0x01, 0x03, 0x0B, 0x64, 0xFE, 0xFF };
  static const int IDX[]  = { 0x00, 0x37, 0xFE };                 // $26, the stream cursor
  static const int E2[]   = { 0x0000, 0x0001, 0xABCD };            // $2E: the divide's high word, carried in
  static const int MODE[] = { 0x00, 0x20 };                        // $2989 bit 5: the no-random mode
  const int NC = (int)(sizeof CNT / sizeof CNT[0]), NB = (int)(sizeof BAS / sizeof BAS[0]);
  const int NI = 3, NE = 3, NM = 2;
  int ok = 0, bad = 0, shown = 0, lost = 0, stackLow = 0x0200;
  int nFF = 0, nMode = 0, nZero = 0, nEq = 0, nSpan = 0, nDiv = 0, nDivE2 = 0, nOldWrong = 0;
  for (int ci = 0; ci < NC; ci++)
   for (int bi = 0; bi < NB; bi++)
    for (int ii = 0; ii < NI; ii++)
     for (int ei = 0; ei < NE; ei++)
      for (int mi = 0; mi < NM; mi++) {
       int count = CNT[ci], bse = BAS[bi];
       uint8_t* r = s->ram;
       memcpy(r, base, 0x20000);
       r[0x26] = (uint8_t)IDX[ii];
       r[0x2989] = (uint8_t)MODE[mi];
       r[0x2E] = (uint8_t)E2[ei]; r[0x2F] = (uint8_t)(E2[ei] >> 8);
       r[0x2C] = 0x34; r[0x2D] = 0x12;                 // a distinctive $2C, so save/restore is visible
       r[0x25] = 0x5A; r[BR_RNG_DRAW_COUNT] = 0x5A;               // poison the two bytes AF24/AF35 stamp
       r[0x28] = 0x5A; r[0x29] = 0x5A; r[0x2A] = 0x5A; r[0x2B] = 0x5A;
       r[0x32] = 0x5A; r[0x33] = 0x5A;
       memcpy(work, r, 0x20000);
       int cOut = CtBattleRngBaseProbe(work, rom, count - 1, bse);
       // which arm did the port take -- counted from the ROM's own conditions, not from the port
       int span = ((count - bse) & 0xFF);
       if (bse == 0xFF) nFF++;
       else if (MODE[mi] & 0x20) nMode++;
       else if (count == 0) nZero++;
       else if (count == bse) nEq++;
       else if (span == 0xFF) nSpan++;
       else { nDiv++; if (E2[ei]) nDivE2++; }
       s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
       s->cpu->dp = 0x0000; s->cpu->db = 0x7E;
       s->cpu->a = (uint16_t)count; s->cpu->x = (uint16_t)bse; s->cpu->y = 0; s->cpu->c = false;
       s->cpu->waiting = false; s->cpu->stopped = false;
       s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
       s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
       s->cpu->k = 0xC1; s->cpu->pc = 0xAF22;
       if (CtOracleRunToPC(s, 0xC1, 0xFFFE, 200000) < 0) { lost++; continue; }
       int roA = (int)(s->cpu->a & 0xFF);
       // Would `table[$26] % count` have agreed, on the X = 0 draws?
       if (bse == 0 && count > 0 && !(MODE[mi] & 0x20) && span != 0xFF) {
         int oldv = (int)rom[0x3DBA61 + IDX[ii]] % count;
         if (oldv != roA) nOldWrong++;
       }
       int diff = 0, at = -1;
       for (int k = 0; k < 0x20000 && !diff; k++) {
         if (k >= 0x0100 && k <= 0x01FF) {             // the JSR into C1/C92A -- see sweepmuldiv
           if (work[k] != r[k] && k < stackLow) stackLow = k;
           continue;
         }
         if (work[k] != r[k]) { diff = 1; at = k; }
       }
       if (cOut != roA) { diff = 2; }                  // the answer, in A
       if (!diff) ok++;
       else {
         bad++;
         if (shown < 10) { shown++;
           printf("  mism A=%02X X=%02X $26=%02X $2E=%04X $2989=%02X: %s C=%02X RO=%02X"
                  "  [C 25=%02X 26=%02X 2C=%02X%02X 32=%02X | RO 25=%02X 26=%02X 2C=%02X%02X 32=%02X]\n",
                  count, bse, IDX[ii], E2[ei], MODE[mi],
                  (diff == 2) ? "returned A" : "first byte",
                  (diff == 2) ? cOut : work[at < 0 ? 0 : at],
                  (diff == 2) ? roA  : r[at < 0 ? 0 : at],
                  work[0x25], work[0x26], work[0x2D], work[0x2C], work[0x32],
                  r[0x25], r[0x26], r[0x2D], r[0x2C], r[0x32]);
           if (diff == 1) printf("      first differing byte at $%05X\n", at);
         }
       }
      }
  memcpy(s->ram, base, 0x20000);
  printf("sweeprng: battleRngBase vs micro-executed C1/AF22 -> %d/%d match, %d mismatch, %d lost; "
         "exits: %d base-$FF, %d no-random, %d count-0, %d count==base, %d span-$FF; %d divides of which "
         "%d carry a NON-ZERO $2E; the old `table[$26] %% count` model disagrees with the ROM on %d of the "
         "X=0 draws; stack excused to $%04X, measured\n",
         ok, ok + bad, bad, lost, nFF, nMode, nZero, nEq, nSpan, nDiv, nDivE2, nOldWrong, stackLow);
  int armsOk = nFF && nMode && nZero && nEq && nSpan && nDiv && nDivE2;
  if (!armsOk) printf("sweeprng: FAIL -- an arm was never reached (%d/%d/%d/%d/%d/%d/%d)\n",
                      nFF, nMode, nZero, nEq, nSpan, nDiv, nDivE2);
  CtOracleDestroy(s); free(rom);
  return (bad || !armsOk) ? 1 : 0;
}
// --sweepredirect: FD/B223 and C1/C8F7, the $AE6D per-seat forwarding table and the hop that reads it.
// $AE6D is identity in every battle fixture (only the transformation opcode C1/9B8D perturbs it), so the
// "seat absent, follow the pointer" arm is reachable only by seeding the table by hand.
// FD/B223 ends in RTL (a three-byte sentinel at $01FD-$01FF), C1/C8F7 in RTS with its answer in A. The sweep
// compares A and the whole 128 KB (C8F7 must not write); $AE6D is poisoned before the init.
int runSweepRedirect(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000], base[0x20000];
  memcpy(base, s->ram, 0x20000);
  // Tables the fixtures cannot produce. [1] is the ROM's own mutation shape -- C1/9C0A-9C17 swaps two
  // entries and leaves the other nine alone; [3] is degenerate on purpose, to prove neither side filters
  // the value it reads back out.
  static const uint8_t TAB[4][0x0B] = {
    { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 },                       // identity: the ground state
    { 0, 1, 2, 5, 4, 3, 6, 7, 8, 9, 10 },                       // seats 3 and 5 swapped
    { 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0 },                       // a full reversal
    { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF },
  };
  // Roster patterns: nobody gone, everybody gone, alternating, and just seat 5 gone.
  static const int PRES[] = { 0, 1, 2, 3 };
  // Seats, including $FF (the pass-through) and values past the eleven -- C8F7 does `TAX / LDA $AEFF,X`
  // with no range test at all, and the port must not add one.
  static const int SEAT[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 0x0A, 0x0B, 0x20, 0x7F, 0xFE, 0xFF };
  const int NT = 4, NP = 4, NS = (int)(sizeof SEAT / sizeof SEAT[0]);
  int ok = 0, bad = 0, shown = 0, lost = 0, stackLow = 0x0200;
  int nInit = 0, nHop = 0, nFollowed = 0, nMoved = 0, nPassFF = 0;
  for (int phase = 0; phase < 2; phase++)
   for (int ti = 0; ti < NT; ti++)
    for (int pi = 0; pi < NP; pi++)
     for (int si = 0; si < NS; si++) {
      if (phase == 0 && (pi || si)) continue;                    // the init reads nothing
      uint8_t* r = s->ram;
      memcpy(r, base, 0x20000);
      for (int k = 0; k < 0x0B; k++) {
        r[BR_SEAT_FORWARD + k] = (phase == 0) ? 0x5A : TAB[ti][k];        // poison, or the seeded permutation
        r[BR_ROSTER_ID + k] = (uint8_t)(pi == 0 ? 0x00 : pi == 1 ? 0xFF
                                  : pi == 2 ? ((k & 1) ? 0xFF : 0x00)
                                  : (k == 5 ? 0xFF : 0x00));
      }
      for (int k = 0x0B; k < 0x30; k++) r[BR_SEAT_FORWARD + k] = 0x5A;    // past the eleven, so an over-long
      for (int k = 0x0B; k < 0x30; k++) r[BR_ROSTER_ID + k] = 0xA5;    // loop or index cannot hide
      memcpy(work, r, 0x20000);
      int cOut = -1;
      if (phase == 0) { CtBattleRedirectInitProbe(work); nInit++; }
      else {
        cOut = CtBattleRedirectProbe(work, SEAT[si]);
        nHop++;
        if (SEAT[si] == 0xFF) nPassFF++;
        else if (r[BR_ROSTER_ID + SEAT[si]] == 0xFF) {
          nFollowed++;
          if (cOut != SEAT[si]) nMoved++;                        // the arm that no fixture reaches
        }
      }
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0000; s->cpu->db = 0x7E;
      s->cpu->x = 0; s->cpu->y = 0; s->cpu->c = false;
      s->cpu->a = (phase == 0) ? 0 : (uint16_t)SEAT[si];         // C8F7 takes the seat in A
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      if (phase == 0) {                                          // FD/B223 is RTL: three bytes
        s->cpu->sp = 0x01FC; r[0x01FD] = 0xFD; r[0x01FE] = 0xFF; r[0x01FF] = 0xC1;
        s->cpu->k = 0xFD; s->cpu->pc = 0xB223;
      } else {
        s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
        s->cpu->k = 0xC1; s->cpu->pc = 0xC8F7;
      }
      if (CtOracleRunToPC(s, 0xC1, 0xFFFE, 200000) < 0) { lost++; continue; }
      int roA = (int)(s->cpu->a & 0xFF);
      int diff = 0, at = -1;
      for (int k = 0; k < 0x20000 && !diff; k++) {
        if (k >= 0x0100 && k <= 0x01FF) {
          if (work[k] != r[k] && k < stackLow) stackLow = k;
          continue;
        }
        if (work[k] != r[k]) { diff = 1; at = k; }
      }
      if (phase == 1 && cOut != roA) { diff = 2; at = -1; }      // the answer, in A
      if (!diff) ok++;
      else {
        bad++;
        if (shown < 8) { shown++;
          printf("  %s mism tab=%d pres=%d seat=%02X: %s C=%02X RO=%02X  [AE6D %02X %02X %02X"
                 " | AEFF %02X %02X %02X]\n",
                 phase ? "C8F7" : "B223", ti, pi, SEAT[si],
                 (diff == 2) ? "returned A" : "first byte",
                 (diff == 2) ? cOut : work[at < 0 ? 0 : at], (diff == 2) ? roA : r[at < 0 ? 0 : at],
                 work[BR_SEAT_FORWARD], work[0xAE6E], work[0xAE6F],
                 work[BR_ROSTER_ID], work[0xAF00], work[0xAF01]);
          if (diff == 1) printf("      first differing byte at $%05X\n", at);
        }
      }
     }
  memcpy(s->ram, base, 0x20000);
  printf("sweepredirect: battleRedirectInit/battleTargetRedirect vs micro-executed FD/B223 + C1/C8F7 -> "
         "%d/%d match, %d mismatch, %d lost; %d init, %d hops of which %d hit the ABSENT arm and %d were "
         "actually FORWARDED to a different seat, %d pass $FF through; stack excused to $%04X, measured\n",
         ok, ok + bad, bad, lost, nInit, nHop, nFollowed, nMoved, nPassFF, stackLow);
  int armsOk = nInit && nHop && nFollowed && nMoved && nPassFF;
  if (!armsOk) printf("sweepredirect: FAIL -- an arm was never reached (%d/%d/%d/%d/%d)\n",
                      nInit, nHop, nFollowed, nMoved, nPassFF);
  CtOracleDestroy(s); free(rom);
  return (bad || !armsOk) ? 1 : 0;
}
// --sweepmuldiv: C1/C90B and C1/C92A, the battle software multiply and divide, micro-executed against
// battleMul16 / battleDiv32. Their state matters: C1/DC64 chains them, the multiply leaving its high word in $2E
// for the divide to take as the middle word of a 48-bit register. The compare covers the whole 128 KB (only the
// RTS sentinel excused) with $28/$2A/$2C/$2E/$32 poisoned. Both carry-in values are swept: the multiply's first
// `ROR $2A` shifts the caller's carry into $2A, and the divide restores the caller's flags with PHP/PLP.
int runSweepMulDiv(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000], base[0x20000];
  memcpy(base, s->ram, 0x20000);
  // Operands that straddle every edge these two have: zero (the divide's two early exits), one, a byte,
  // the 100 C1/DC64 multiplies by, values whose product crosses 16 bits, and $FFFF.
  static const int OPS[] = { 0x0000, 0x0001, 0x0002, 0x0008, 0x0063, 0x0064, 0x00FF, 0x0100,
                             0x1234, 0x8000, 0xFFFF };
  static const int MID[] = { 0x0000, 0x0001, 0xABCD };      // $2E: the divide's middle word, carried in
  const int NO = (int)(sizeof OPS / sizeof OPS[0]), NM = 3;
  int ok = 0, bad = 0, shown = 0, lost = 0, nMul = 0, nDiv = 0;
  int divEarly = 0, mulHigh = 0, carrySeen[2] = { 0, 0 }, phpSkip = 0;
  for (int which = 0; which < 2; which++)
   for (int ai = 0; ai < NO; ai++)
    for (int bi = 0; bi < NO; bi++)
     for (int mi = 0; mi < NM; mi++)
      for (int cy = 0; cy < 2; cy++) {
       uint8_t* r = s->ram;
       memcpy(r, base, 0x20000);
       r[0x28] = (uint8_t)OPS[ai];  r[0x29] = (uint8_t)(OPS[ai] >> 8);
       r[0x2A] = (uint8_t)OPS[bi];  r[0x2B] = (uint8_t)(OPS[bi] >> 8);
       r[0x2E] = (uint8_t)MID[mi];  r[0x2F] = (uint8_t)(MID[mi] >> 8);
       r[0x2C] = 0x5A; r[0x2D] = 0x5A;                      // poison the outputs
       r[0x32] = 0x5A; r[0x33] = 0x5A;
       memcpy(work, r, 0x20000);
       if (which == 0) { CtBattleMul16Probe(work, cy); nMul++; }
       else            { CtBattleDiv32Probe(work, cy); nDiv++; }
       if (which == 1 && (OPS[ai] == 0 || OPS[bi] == 0)) divEarly++;
       if (which == 0 && (work[0x2E] | work[0x2F])) mulHigh++;
       carrySeen[cy]++;
       s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
       s->cpu->dp = 0x0000; s->cpu->db = 0x7E;   // DB: these are direct-page words, DP 0
       s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0; s->cpu->c = (cy != 0);
       s->cpu->waiting = false; s->cpu->stopped = false;
       s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
       s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
       s->cpu->k = 0xC1; s->cpu->pc = (which == 0) ? 0xC90B : 0xC92A;
       if (CtOracleRunToPC(s, 0xC1, 0xFFFE, 200000) < 0) { lost++; continue; }
       // $01FD is the divide's PHP (the caller's P). The port has no status register to push, so that byte is
       // excused for C1/C92A only.
       int diff = 0, at = -1;
       for (int k = 0; k < 0x20000 && !diff; k++) {
         if (k == 0x01FE || k == 0x01FF) continue;
         if (which == 1 && k == 0x01FD) { phpSkip++; continue; }
         if (work[k] != r[k]) { diff = 1; at = k; }
       }
       if (!diff) ok++;
       else {
         bad++;
         if (shown < 8) { shown++;
           printf("  %s mism $28=%04X $2A=%04X $2E=%04X c=%d: first at $%05X C=%02X RO=%02X"
                  "  [C 28=%02X%02X 2A=%02X%02X 2C=%02X%02X 2E=%02X%02X 32=%02X%02X |"
                  " RO 28=%02X%02X 2A=%02X%02X 2C=%02X%02X 2E=%02X%02X 32=%02X%02X]\n",
                  which ? "C92A" : "C90B", OPS[ai], OPS[bi], MID[mi], cy, at, work[at], r[at],
                  work[0x29], work[0x28], work[0x2B], work[0x2A], work[0x2D], work[0x2C],
                  work[0x2F], work[0x2E], work[0x33], work[0x32],
                  r[0x29], r[0x28], r[0x2B], r[0x2A], r[0x2D], r[0x2C],
                  r[0x2F], r[0x2E], r[0x33], r[0x32]); }
       }
      }
  memcpy(s->ram, base, 0x20000);
  printf("sweepmuldiv: battleMul16/battleDiv32 vs micro-executed C1/C90B + C1/C92A -> %d/%d byte-exact "
         "over the WHOLE 128 KB image (only the RTS sentinel excused; %d mismatch, %d lost); "
         "%d multiply cases, %d divide, %d of the divides take an early exit ($28 or $2A zero), "
         "%d multiplies leave a non-zero HIGH word in $2E; the divide's PHP byte at $01FD is the ONE "
         "address excused, on %d of its cases\n",
         ok, ok + bad, bad, lost, nMul, nDiv, divEarly, mulHigh, phpSkip);
  int armsOk = nMul && nDiv && divEarly && mulHigh && carrySeen[0] && carrySeen[1];
  if (!armsOk) printf("sweepmuldiv: FAIL -- an arm was never reached (%d/%d/%d/%d/%d/%d)\n",
                      nMul, nDiv, divEarly, mulHigh, carrySeen[0], carrySeen[1]);
  CtOracleDestroy(s); free(rom);
  return (bad || !armsOk) ? 1 : 0;
}
// --sweepdeadflag: C1/B279, the per-combatant dead-flag refresh, micro-executed one combatant at a time as
// C1/A452 calls it (X = cmb*$80, Y = cmb) and as the 11-slot sweep C1/B223 calls it; grades
// CtBattleDeadFlagProbe. Besides the flag byte, the living path republishes $AEFF,Y from $AF0A,Y, clears the
// $24 all-dead latch and sets bit 0 of $B03A,Y; each output is poisoned independently of its inputs.
// Every arm is compared over the same bytes, the enemy death mark (C1/B3A0) included; the PC death arm past
// the B2D9 fork is --sweepdeadflagpc's.
int runSweepDeadFlag(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000], base[0x20000];
  memcpy(base, s->ram, 0x20000);                   // every case starts from the same WRAM
  // $AF0A,Y, the presence gate. `CMP #FF` is exact, so $80 (bit 7 set, not $FF) must behave like a present
  // combatant (the distinction --sweepaitarget needed a fifth seat row to reach).
  static const uint8_t ROSTER[4] = { 0xFF, 0x00, 0x5E, 0x80 };
  static const uint16_t HP[3]    = { 0x0000, 0x0001, 0x0190 };   // straddle the `BEQ` on the 16-bit read
  static const uint8_t HID[2]    = { 0x00, 0x80 };               // $AF12,Y bit7 (enemies only, CPY #0003)
  static const uint8_t FLAG[3]   = { 0x00, 0x01, 0xFF };         // $5E4A start (proves AND #7F, not STZ)
                                                                 //   and $B03A start (proves ORA #01)
  int ok = 0, bad = 0, shown = 0, lost = 0;
  int nAbsent = 0, nLiving = 0, nDeadPc = 0, nDeadEnemy = 0, nSkipMark = 0, nMark = 0;
  for (int cmb = 0; cmb < 11; cmb++)
   for (int ri = 0; ri < 4; ri++)
    for (int hp = 0; hp < 3; hp++)
     for (int hi = 0; hi < 2; hi++)
      for (int fi = 0; fi < 3; fi++) {
       uint8_t* r = s->ram;
       memcpy(r, base, 0x20000);
       int blk = 0x5E2D + cmb * 0x80;
       r[BR_STAGED_ID + cmb] = ROSTER[ri];
       r[0xAF12 + cmb] = HID[hi];
       r[blk + 0x03] = (uint8_t)HP[hp]; r[blk + 0x04] = (uint8_t)(HP[hp] >> 8);
       r[blk + 0x1D] = FLAG[fi];
       r[BR_ATB_FLAG + cmb] = FLAG[fi];
       r[0x0024] = 0x5A;                                         // poison: the living path zeroes it
       r[BR_ROSTER_ID + cmb] = 0x5A;                                   // poison: the living path republishes it
       // C1/B3A0's own three bytes. $AE82 rides the FLAG index rather than costing an axis of its own:
       // the $FF row carries "already flagged", which is B3A3's `BNE ->B3B7` skip, and the other two
       // rows carry 0, so both arms of that branch are reached at every enemy seat.
       r[BR_DEATH_LATCHED + cmb] = (uint8_t)((fi == 2) ? 0x01 : 0x00);
       r[BR_DYING_MARK + cmb] = 0x5A; r[BR_DEATH_SCAN_REQ] = 0x5A;
       r[blk + 0x02] = 0x5A;                                     // B2D1's `AND #FE` target
       for (int k = 0x1E; k <= 0x21; k++) r[blk + k] = 0x5A;     // B2C3's four status bytes
       memcpy(work, r, 0x20000);

       int arm = CtBattleDeadFlagProbe(work, cmb);
       s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
       s->cpu->dp = 0x0000; s->cpu->db = 0x7E;   // DB: $5E4A/$AEFF/$B03A are all $7E
       s->cpu->a = 0; s->cpu->x = (uint16_t)(cmb * 0x80); s->cpu->y = (uint16_t)cmb;
       s->cpu->waiting = false; s->cpu->stopped = false;
       s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
       s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
       s->cpu->k = 0xC1; s->cpu->pc = 0xB279;
       int returned = (CtOracleRunToPC(s, 0xC1, 0xFFFE, 200000) >= 0);

       if (!returned) { lost++; continue; }
       if (arm == 0) nAbsent++; else if (arm == 1) nLiving++;
       else if (arm == 2) nDeadPc++;
       else { nDeadEnemy++; if (work[BR_DEATH_SCAN_REQ] == 0x5A) nSkipMark++; else nMark++; }
       // Every arm is compared over the same bytes. The PC tail ($FD:A849) writes $5E4F, $B18B and $AD89/$AD8A,
       // outside this window; $AEB0/$AEB2 staying poisoned shows that a PC never reaches C1/B3A0.
       int OUT[12] = { 0x0024, 0xAEFF + cmb, 0xB03A + cmb, blk + 0x1D, blk + 0x02,
                       blk + 0x1E, blk + 0x1F, blk + 0x20, blk + 0x21,
                       0xAEB0 + cmb, 0xAEB2, 0xAE82 + cmb };
       int diff = 0;
       for (int k = 0; k < 12; k++) if (work[OUT[k]] != r[OUT[k]]) diff = 1;
       if (!diff) ok++;
       else {
         bad++;
         if (shown < 6) { shown++;
           printf("  B279 mism cmb%d ros%02X hp%04X hid%02X flag%02X arm%d:",
                  cmb, ROSTER[ri], HP[hp], HID[hi], FLAG[fi], arm);
           for (int k = 0; k < 12; k++) if (work[OUT[k]] != r[OUT[k]])
             printf(" %04X C=%02X RO=%02X", OUT[k], work[OUT[k]], r[OUT[k]]);
           printf("\n"); }
       }
      }
  memcpy(s->ram, base, 0x20000);
  printf("sweepdeadflag: CtBattleDeadFlagProbe vs micro-executed C1/B279 -> %d/%d byte-exact "
         "(%d mismatch, %d lost) over $24, $AEFF, $B03A, the flag byte, $5E2F, the four status bytes "
         "and C1/B3A0's $AE82/$AEB0/$AEB2; arms: %d absent, %d living, %d dead/hidden PC, %d "
         "dead/hidden ENEMY -- %d of those WROTE the death mark and %d took B3A3's skip\n",
         ok, ok + bad, bad, lost, nAbsent, nLiving, nDeadPc, nDeadEnemy, nMark, nSkipMark);
  printf("sweepdeadflag: the PC death arm past the fork -- B2D9's `CPY #0003 / BCC ->B2E1` sends seats 0-2 "
         "into the $FD:A849 / C1/BC60 dispatch -- is --sweepdeadflagpc's (sweepdeadflagpc-b2e1-pc-arm); this "
         "sweep compares everything BEFORE that fork on those %d cases\n", nDeadPc);
  int armsOk = nAbsent && nLiving && nDeadPc && nDeadEnemy && nSkipMark && nMark;
  if (!armsOk) printf("sweepdeadflag: FAIL -- an arm was never reached (%d/%d/%d/%d/%d/%d)\n",
                      nAbsent, nLiving, nDeadPc, nDeadEnemy, nSkipMark, nMark);
  CtOracleDestroy(s); free(rom);
  return (bad || !armsOk) ? 1 : 0;
}
// --sweepdeadflagpc: C1/B279's PC arm past B2D9, micro-executed over all of WRAM except the stack page:
// B2E1-B30D (the command record's +1 bit 4 -> $B18B, C1/BC60; $06 = the record), B392-B39E (the fallen PC's
// gauge, $9F22 = $99DD = $AFAB = $B158) and the lifeline B30F-B373 (+22 bit 7; $AD89 = +39 * 5 via C1/C90B,
// $B1FD, C1/E89F's record, $B2C7/$B202, C1/EBF8's slot, $AE91-$AE94, $AECC, C1/AD09's mask) up to its
// `JSR C1/AC57`, where the port's host runs action 7A (battleLifelineStage). Axes per PC seat: $AF0A, curHP 0/1,
// +22 00/80, the record's +1 10/EF, +39 00/05/FF, $AD9B 00/01, $AECB 00/01. Outputs are poisoned.
int runSweepDeadFlagPc(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000], base[0x20000];
  memcpy(base, s->ram, 0x20000);
  static const uint8_t ROSTER[2] = { 0x00, 0x03 };
  static const uint16_t HP[2]    = { 0x0000, 0x0001 };
  static const uint8_t LL[2]     = { 0x00, 0x80 };
  static const uint8_t REC[2]    = { 0x10, 0xEF };
  static const uint8_t MAG[3]    = { 0x00, 0x05, 0xFF };
  int ok = 0, bad = 0, lost = 0, shown = 0, nLiving = 0, nDead = 0, nLife = 0, nRec = 0;
  for (int cmb = 0; cmb < 3; cmb++)
   for (int ri = 0; ri < 2; ri++)
    for (int hp = 0; hp < 2; hp++)
     for (int li = 0; li < 2; li++)
      for (int rc = 0; rc < 2; rc++)
       for (int mg = 0; mg < 3; mg++)
        for (int ab = 0; ab < 2; ab++)
         for (int cb = 0; cb < 2; cb++) {
          uint8_t* r = s->ram;
          memcpy(r, base, 0x20000);
          int blk = 0x5E2D + cmb * 0x80, rec = 0x93EE + 7 * cmb;
          r[BR_STAGED_ID + cmb] = ROSTER[ri];
          r[blk + 0x03] = (uint8_t)HP[hp]; r[blk + 0x04] = 0;
          r[blk + 0x1D] = 0x80; r[BR_ATB_FLAG + cmb] = 0x81;
          r[blk + 0x22] = LL[li];
          r[rec + 1] = REC[rc];
          r[blk + 0x39] = MAG[mg];
          r[BR_POPUP_SET] = (uint8_t)ab; r[BR_TARGET_COUNT] = (uint8_t)cb;
          r[BR_ATB_RELOAD + cmb] = 0x48; r[BR_ATB_BAR_MAX + cmb] = r[BR_ATB_GAUGE_TIMER + cmb] = r[BR_ATB_TIMER + cmb] = 0x5A;   // poisoned outputs
          r[BR_CURRENT_ACTOR] = 0x5A; r[0x0006] = r[0x0007] = 0x5A; r[BR_FORMULA_TARGET] = 0x5A; r[BR_STAGE_AMOUNT] = r[BR_STAGE_AMOUNT + 1] = 0x5A;
          r[BR_EFFECT_INDEX] = 0x5A; r[BR_DELTA_STAGE_FLAGS] = r[BR_DELTA_STAGE_FLAGS_COPY] = 0x5A; r[BR_TARGET_LIST] = 0x5A;
          for (int k = 0; k < 7; k++) r[BR_ACTION_ACTOR + k] = 0x5A;
          memcpy(work, r, 0x20000);
          int arm = CtBattleDeadFlagProbe(work, cmb);
          s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
          s->cpu->dp = 0x0000; s->cpu->db = 0x7E;
          s->cpu->a = 0; s->cpu->x = (uint16_t)(cmb * 0x80); s->cpu->y = (uint16_t)cmb;
          s->cpu->waiting = false; s->cpu->stopped = false;
          s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
          s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
          s->cpu->k = 0xC1; s->cpu->pc = 0xB279;
          // the lifeline arm stops at its JSR C1/AC57 (the action is the host's); every other arm at the RTS
          int stopPc = (arm == 4) ? 0xAC57 : 0xFFFE;
          if (CtOracleRunToPC(s, 0xC1, (uint16_t)stopPc, 400000) < 0) { lost++; continue; }
          if (arm == 1) nLiving++; else if (arm == 2) nDead++; else if (arm == 4) nLife++;
          if (!(REC[rc] & 0x10) || arm == 1) {} else nRec++;
          int diff = -1;
          for (int a = 0; a < 0x10000; a++) {
            if (a >= 0x0100 && a < 0x0200) continue;               // the stack page (PHX / PHY / the JSRs)
            if (work[a] != r[a]) { diff = a; break; }
          }
          if (diff < 0) ok++;
          else {
            bad++;
            if (shown < 8) { shown++;
              printf("  B2E1 mism cmb%d ros%02X hp%d ll%02X rec%02X mag%02X ad9b%d aecb%d arm%d: first $%04X C=%02X RO=%02X\n",
                     cmb, ROSTER[ri], HP[hp], LL[li], REC[rc], MAG[mg], ab, cb, arm, diff, work[diff], r[diff]); }
          }
         }
  memcpy(s->ram, base, 0x20000);
  printf("sweepdeadflagpc: C1/B279's PC arm vs micro-executed -> %d/%d byte-exact over all of WRAM but the stack page "
         "(%d mismatch, %d lost); arms: %d living, %d fallen (B392), %d lifeline (to C1/AC57); %d with the record's bit 4\n",
         ok, ok + bad, bad, lost, nLiving, nDead, nLife, nRec);
  int armsOk = nLiving && nDead && nLife && nRec;
  if (!armsOk) printf("sweepdeadflagpc: FAIL -- an arm was never reached (%d/%d/%d/%d)\n", nLiving, nDead, nLife, nRec);
  CtOracleDestroy(s); free(rom);
  return (bad || lost || !armsOk) ? 1 : 0;
}


