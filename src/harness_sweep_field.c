// The field engine's micro-execution sweeps, moved out of main.c unchanged (docs/ROADMAP.md D8; the modes are
// listed in docs/DEBUG_SURFACE.md). Each grades a port routine against the ROM's by micro-execution on the oracle.
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include "rom_verify.h"
#include "ct_cpu_infra.h"
#include "../snes/dma.h"
#include "ct_lake_state.h"
#include "ct_shadow.h"
#include "harness_drive.h"
#include "boot.h"
#include "lz.h"
#include "romview.h"
#include "scene.h"
#include "assets.h"
#include "ct_vm.h"
#include "oam.h"
#include "move.h"
#include "input.h"
#include "player.h"
#include "collision.h"
#include "world.h"
#include "audio.h"
#include "battle.h"   // --sweepaitarget: C1/B8BB's resolvers (CtBattleAiResolveList)
#include "statehandler.h"
#include "harness_sweep_field.h"

// NPC collision: CtCollisionActorMovable against the ROM's C0/5B95 by micro-execution. 5B95's actor-box
// handlers are not reached in live play (the $1C80 & 2 gate is off in the traces), so a synthetic two-actor
// table (mover + one solid candidate, gate on) sweeps the facing and the candidate's offset across the
// 0x100 box boundary, with candIdx both above and below moverIdx (the carry from CPX). The ROM's 5B95 runs
// by micro-execution (DP = 0, sentinel return) and its carry (blocked) is diffed with the port.
static void sa_setActor(uint8_t* r, int idx, int active, int solid, int inactiveHi, int x, int y) {
  r[0x0F00 + idx] = (uint8_t)active; r[0x1100 + idx] = (uint8_t)(inactiveHi ? 0x80 : 0x00);
  r[0x1B01 + idx] = (uint8_t)(solid ? 0x01 : 0x00);
  r[0x1800 + idx] = (uint8_t)x; r[0x1801 + idx] = (uint8_t)(x >> 8);
  r[0x1880 + idx] = (uint8_t)y; r[0x1881 + idx] = (uint8_t)(y >> 8);
}
int runSweepActor(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  static const int OFF[] = { -0x181, -0x101, -0x100, -0xFF, -0x80, -0x01, 0, 0x01, 0x80, 0xFF, 0x100, 0x101, 0x181 };
  int NO = (int)(sizeof(OFF) / sizeof(OFF[0]));
  int calls = 0, ok = 0, bad = 0, shown = 0, lost = 0, blk = 0;
  int MC[2][2] = { { 2, 4 }, { 4, 2 } };                   // (mover,cand): carryIn = candIdx>=moverIdx
  int moverX = 0x4000, moverY = 0x4000;
  for (int arr = 0; arr < 2; arr++) {
    int M = MC[arr][0], C = MC[arr][1];
    for (int facing = 0; facing < 4; facing++)
      for (int ix = 0; ix < NO; ix++)
        for (int iy = 0; iy < NO; iy++) {
          uint8_t* r = s->ram;
          for (int i = 0; i <= 6; i += 2) sa_setActor(r, i, 0, 0, 0, 0, 0);   // clear idx 0,2,4,6
          r[0x12000] = 3;                                  // $7F2000 = 3 -> scan idx 6,4,2
          sa_setActor(r, M, 1, 0, 0, moverX, moverY);      // mover (active)
          r[0x1C80 + M] = 0x02; r[0x1600 + M] = (uint8_t)facing;
          sa_setActor(r, C, 1, 1, 0, (moverX + OFF[ix]) & 0xFFFF, (moverY + OFF[iy]) & 0xFFFF);  // solid candidate
          r[0x006D] = (uint8_t)M;                          // $6D mover idx (DP=0)
          memcpy(work, r, 0x20000);
          int my = CtCollisionActorMovable(work, M);
          s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
          s->cpu->dp = 0x0000; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
          s->cpu->waiting = false; s->cpu->stopped = false;
          s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
          s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
          s->cpu->k = 0xC0; s->cpu->pc = 0x5B95;
          int opsr = CtOracleRunToPC(s, 0xC0, 0xFFFE, 4000);
          if (opsr < 0) { lost++; continue; }
          int orc = s->cpu->c ? 1 : 0;
          calls++; if (orc) blk++;
          if (my == orc) ok++;
          else { bad++; if (shown < 16) { shown++; printf("  ACTOR mism M%d C%d face%d off(%+d,%+d): C=%d oracle=%d\n",
            M, C, facing, OFF[ix], OFF[iy], my, orc); } }
        }
  }
  printf("sweepactor: CtCollisionActorMovable vs micro-executed C0/5B95 -> %d/%d byte-exact (%d mismatch, %d blocked, %d lost)\n",
         ok, calls, bad, blk, lost);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --sweepcb3a: CtFieldFrameLookup's row select against the ROM's C0/CB3A by micro-execution over a
// synthetic sweep of its inputs (same shape as --sweepactor). CB3A picks the animation row with
//     CB3D BEQ (facing 0) / CB3F CMP #02 / CB41 BEQ (facing 2) / CB43 BPL -> x3 / fallthrough -> x1
// and that BPL tests the sign of (A - 2), since CMP leaves N from the subtraction: facing 1 gives 0xFF, N
// set, the x1 row. Scenario checks rarely reach an owned object at facing 1, so the inputs are driven.
// The sweep holds $1780 != 3: the cfg == 3 short-circuit (CBF2-CBF9 LDA $1301,X) is in CB3A's caller,
// which the port's function folds in.
int runSweepCb3a(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  // Facings 0..3 plus values above 3: op 0xA6 stores its operand raw (no & 3), so $1600 can hold anything,
  // and the (A-2) rule and a bit7-of-A rule disagree there too.
  static const int FACE[] = { 0, 1, 2, 3, 4, 0x7F, 0x80, 0x81, 0xFF };
  static const int B1480[] = { 0x0008, 0x0028, 0x0100 };
  static const int B1500[] = { 0x0000, 0x72C0, 0x1234 };
  static const int MOD[]   = { 0, 3, 6 };
  static const int MOD2[]  = { 5, 1, 2 };           // $1781, never equal to MOD[i] (see below)
  static const int PH[]    = { 0, 1, 5 };
  static const int REP[]   = { 0, 1, 2, 3 };        // $7F0B01,X -- the mode-2 repeat/direction state
  int NF = (int)(sizeof(FACE)/sizeof(FACE[0])), NA = 3, NB = 3, NM = 3, NP = 3, NR = 4;
  int calls = 0, ok = 0, bad = 0, shown = 0, lost = 0, noc = 0;
  const int idx = 2;                                        // one object slot is enough: pure function
  for (int fi = 0; fi < NF; fi++)
   for (int ai = 0; ai < NA; ai++)
    for (int bi = 0; bi < NB; bi++)
     for (int cfg = 0; cfg < 3; cfg++)                      // 0,1,2 -- never 3 (caller short-circuit)
      for (int mi = 0; mi < NM; mi++)
       for (int pi = 0; pi < NP; pi++) {
         uint8_t* r = s->ram;
         r[0x1600 + idx] = (uint8_t)FACE[fi];
         r[0x1480 + idx] = (uint8_t)B1480[ai]; r[0x1481 + idx] = (uint8_t)(B1480[ai] >> 8);
         r[0x1500 + idx] = (uint8_t)B1500[bi]; r[0x1501 + idx] = (uint8_t)(B1500[bi] >> 8);
         r[0x1780 + idx] = (uint8_t)cfg;
         // Note: the two sequence counters must differ, or `cfg == 2 ? $1781 : $1680` could not be told
         // from reading either one always. MOD2 differs at every index, so CB8D's choice is observable; the
         // report asserts the split below.
         r[0x1781 + idx] = (uint8_t)MOD2[mi];               // cfg==2 reads $1781 (CB8D)
         r[0x1680 + idx] = (uint8_t)MOD[mi];                // else $1680 (CBB1)
         r[0x1681 + idx] = (uint8_t)PH[pi];
         r[0x10B01 + idx] = (uint8_t)REP[(fi + ai + bi + mi + pi) % NR];   // $7F0B01 ping-pong state
         memcpy(work, r, 0x20000);
         int my = CtFieldFrameLookup(work, rom, len, idx);
         int myPh = work[0x1681 + idx];                     // the CBBB sentinel writeback
         // micro-execute C0/CB3A. DP = $0100 (the field frame's, C0/0018 LDA #0100 / TCD); the
         // caller sets $D8 = 0xE4 at CBEE before entering, so seed it.
         s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
         s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->y = 0;
         s->cpu->x = (uint16_t)idx;
         s->cpu->waiting = false; s->cpu->stopped = false;
         s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
         r[0x01D8] = 0xE4;                                  // $D8 with DP=$0100
         r[0x016D] = (uint8_t)idx;                          // $6D
         s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
         s->cpu->k = 0xC0; s->cpu->pc = 0xCB3A;
         int opsr = CtOracleRunToPC(s, 0xC0, 0xFFFE, 8000);
         if (opsr < 0) { lost++; continue; }
         int oc = s->cpu->c ? 1 : 0, oa = s->cpu->a & 0xFF, oph = r[0x1681 + idx];
         calls++;
         // Carry clear is the mode-2 repeat path (C0/CBA4-CBB0: `LDA $7F0B01,X / DEC A / ... / CLC / RTS`),
         // the ROM saying "do not commit this frame". CtFieldFrameLookup returns a byte with no commit
         // signal (move.c defers the cfg == 2 ping-pong), so these get their own pinned count instead of
         // being scored as mismatches; porting the repeat path moves it.
         if (!oc) noc++;
         int myRep = work[0x10B01 + idx], oRep = r[0x10B01 + idx];
         int match = oc ? (my == oa && myPh == oph && myRep == oRep)
                        : (my < 0  && myPh == oph && myRep == oRep);
         if (match) ok++;
         else {
           bad++;
           if (shown < 16) { shown++;
             printf("  CB3A mism face%02X 1480=%04X 1500=%04X cfg%d mod%d ph%d: C=%02X(ph%02X) oracle=%02X(ph%02X) c=%d\n",
                    FACE[fi], B1480[ai], B1500[bi], cfg, MOD[mi], PH[pi], my, myPh, oa, oph, oc); }
         }
       }
  printf("sweepcb3a: CtFieldFrameLookup vs micro-executed C0/CB3A -> %d/%d byte-exact (%d mismatch, "
         "%d mode2-noncommit, %d lost)\n", ok, calls, bad, noc, lost);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --sweepc98a: CtAnimTimerTick against the ROM's C0/C98A by micro-execution over a synthetic sweep of its
// own inputs (same shape as --sweepcb3a). Scenario checks never reach a mode-2 object, so the inputs are
// driven. C0/C98A is two routines and this sweep grades both:
//   C98A-CA06  the enqueue. $76/$77 are the head/tail of a singly-linked FIFO whose next pointer is
//              $1081,X and whose null is >= $80. State ($1100,X) picks the end: >= 3 appends at the
//              tail $77 (C9A6), == 0 pushes at the head $76 (C9D0), == 1/2 appends too (C9E2) unless
//              the one-shot $78 == 2 sends it to the front. An object already in the list (X == $77, or
//              $1081,X < $80) is rejected, and the INC $1681,X that advances the phase is on the accept
//              paths only.
//   CA09-CA75  the reload: mod*4 + $1580 + phase -> a byte in bank $E4; non-zero = the new timer, zero =
//              end of row -> re-look-up at the phaseless base and reset/reverse the phase.
// Scoring is strict over all seven outputs, with a breakdown so the two halves can be told apart.
int runSweepC98a(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  const int idx = 2, other = 5;                    // `other` = a second object, to be the list peer
  static const int TMR[]  = { 0, 1, 4 };           // 0 and 1 both reach C997; 4 = still counting -> RTS
  static const int ST[]   = { 0, 1, 2, 3, 0x80 };  // the five arms of the C997 dispatch
  static const int Q76[]  = { 0xFF, 2, 5 };        // head: null / us / the peer
  static const int Q77[]  = { 0xFF, 2, 5 };        // tail: null / us / the peer
  // Note: the third value is what grades C9E4's `CMP #02`: with only 0 and 2 seeded it could not be told
  // from a plain non-zero test. $01 reaches the arm the ROM does not take.
  static const int F78[]  = { 0, 1, 2 };           // the one-shot front-jump flag (C9E4 CMP #02)
  static const int LNK[]  = { 0x03, 0xFF };        // $1081,X: already linked / null
  static const int MOD[]  = { 0, 3 };
  static const int BASE[] = { 0x0000, 0x72C0, 0xFFF0 };  // FFF0: CA23's ADC can carry into CA2E's
  static const int PH[]   = { 0, 1, 5 };
  static const int REP[]  = { 0, 1, 2 };           // $7F0B01,X -- the mode-2 ping-pong state
  const int NT = 3, NS = 5, N76 = 3, N77 = 3, N78 = 3, NL = 2, NM = 4, ND = 2, NB = 3, NP = 3, NR = 3;
  long total = (long)NT*NS*N76*N77*N78*NL*NM*ND*NB*NP*NR;
  int calls = 0, ok = 0, bad = 0, animBad = 0, queueBad = 0, shown = 0, lost = 0;
  for (long q = 0; q < total; q++) {
    long t = q;
    int ti = (int)(t % NT); t /= NT;   int si = (int)(t % NS); t /= NS;
    int i76 = (int)(t % N76); t /= N76; int i77 = (int)(t % N77); t /= N77;
    int i78 = (int)(t % N78); t /= N78; int il = (int)(t % NL); t /= NL;
    int mode = (int)(t % NM); t /= NM;  int di = (int)(t % ND); t /= ND;
    int bi = (int)(t % NB); t /= NB;    int pi = (int)(t % NP); t /= NP;
    int ri = (int)(t % NR);
    uint8_t* r = s->ram;
    r[0x1601 + idx] = (uint8_t)TMR[ti];
    r[0x1100 + idx] = (uint8_t)ST[si];
    r[0x0176] = (uint8_t)Q76[i76];                 // DP = $0100, so $76 is at $7E0176
    r[0x0177] = (uint8_t)Q77[i77];
    r[0x0178] = (uint8_t)F78[i78];
    r[0x1081 + idx] = (uint8_t)LNK[il];
    r[0x1081 + other] = 0xFF;                      // the peer starts unlinked, so a link into it shows
    r[0x1780 + idx] = (uint8_t)mode;
    r[0x1680 + idx] = (uint8_t)MOD[di];            // mode 0/1 reads $1680 (CA18)
    r[0x1781 + idx] = (uint8_t)(MOD[di] + 1);      // mode 2/3 reads $1781 (CA13) -- different, so a
    r[0x1580 + idx] = (uint8_t)BASE[bi];           //   mis-selection cannot hide behind a shared value
    r[0x1581 + idx] = (uint8_t)(BASE[bi] >> 8);
    r[0x1681 + idx] = (uint8_t)PH[pi];
    r[0x10B01 + idx] = (uint8_t)REP[ri];
    memcpy(work, r, 0x20000);
    CtAnimTimerTick(work, rom, len, idx);
    // micro-execute C0/C98A with the field frame's DP ($0100) and DB $7E.
    s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
    s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->y = 0;
    s->cpu->x = (uint16_t)idx;
    s->cpu->waiting = false; s->cpu->stopped = false;
    s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
    r[0x016D] = (uint8_t)idx;                      // $6D = the actor index the routine re-latches at CA09
    s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
    s->cpu->k = 0xC0; s->cpu->pc = 0xC98A;
    if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 8000) < 0) { lost++; continue; }
    calls++;
    int aB = work[0x1601 + idx] != r[0x1601 + idx] || work[0x1681 + idx] != r[0x1681 + idx]
          || work[0x10B01 + idx] != r[0x10B01 + idx];
    int qB = work[0x1081 + idx] != r[0x1081 + idx] || work[0x1081 + other] != r[0x1081 + other]
          || work[0x0176] != r[0x0176] || work[0x0177] != r[0x0177] || work[0x0178] != r[0x0178];
    if (aB) animBad++;
    if (qB) queueBad++;
    if (!aB && !qB) ok++;
    else {
      bad++;
      if (shown < 12) { shown++;
        printf("  C98A mism t%d st%02X 76=%02X 77=%02X 78=%d lnk%02X m%d mod%d base%04X ph%d rep%d:\n"
               "        C  tmr%02X ph%02X rep%02X lnk%02X/%02X q76=%02X q77=%02X q78=%02X\n"
               "        RO tmr%02X ph%02X rep%02X lnk%02X/%02X q76=%02X q77=%02X q78=%02X\n",
               TMR[ti], ST[si], Q76[i76], Q77[i77], F78[i78], LNK[il], mode, MOD[di], BASE[bi],
               PH[pi], REP[ri],
               work[0x1601+idx], work[0x1681+idx], work[0x10B01+idx], work[0x1081+idx],
               work[0x1081+other], work[0x0176], work[0x0177], work[0x0178],
               r[0x1601+idx], r[0x1681+idx], r[0x10B01+idx], r[0x1081+idx],
               r[0x1081+other], r[0x0176], r[0x0177], r[0x0178]); }
    }
  }
  printf("sweepc98a: CtAnimTimerTick vs micro-executed C0/C98A -> %d/%d byte-exact (%d mismatch: "
         "%d anim-state, %d queue, %d lost)\n", ok, calls, bad, animBad, queueBad, lost);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --sweepcad9: CtAnimDrainVisit (C0/CAD9, the animation-queue drain's per-object visit) and the four-slot
// arena C0/E952, by micro-execution over a synthetic cross-product. It grades what makes $0F01 move: the
// four gate tests and the alloc-or-drop decision.
// Compared: the carry, $0F01,X (the committed frame), $0BC0..$0BC3 (the arena), $0D80,X (the granted
// base), $1B00,X (the staged-pass count), and the tile half below. Anything else the oracle writes is out
// of scope, as with VMDIFF_WMASK. A -1 return from CtAnimDrainVisit (an unported path) is counted on its
// own, neither as a match nor as a mismatch.
int runSweepCad9(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);   // real $1200/$1280/$1300/$1380/$0D00 tables
  static uint8_t work[0x20000];
  const int idx = 2;                                  // obj1, a real class-0 sprite in this state
  static const int ST[]   = { 0x00, 0x04, 0x80 };     // $1100,X -- CADE tests bit7 only, so 0 passes
  static const int EN[]   = { 0x00, 0x01, 0x80 };     // $1A81,X -- BEQ and BMI both reject
  static const int WIN[]  = { 0x00, 0x80 };           // $0F00,X -- the camera-window latch
  static const int CLS[]  = { 0x00, 0x01, 0x02, 0x23 };  // $1201,X -- &3 = 0,1,2,3 (0x23 also proves
                                                         //   the high bits are ignored)
  static const int NB00[] = { 0x00, 0x01, 0x02, 0x80, 0x81, 0x82 };  // $1B00,X -- the masked pass
                                                         //   select (CF17 / D518 `AND #7F`).
                                                         //   Class 1 has two passes, class 2 three,
                                                         //   so 0/1/2 and their bit7 twins are all
                                                         //   needed to reach every leg.
  static const int MODE[] = { 0, 2, 3 };              // $1780,X -- incl. 2 (ping-pong) and 3 (pose)
  // $0F01,X. 0x14 is what $1780 == 3 resolves to ($1301,X, seeded below), and 0x10 is what the lookup
  // returns for every non-mode-3 case here: the oracle is a fresh boot, so $1480/$1500/$1580 are zero and
  // C0/CB3A lands on $E4:0001 = 0x10. Without 0x10 class 2's equality guard is unreachable (D50D-D514
  // returns SEC for mode 3 before the guard). Class 1's guard is reached through its mode-3 path CF21.
  static const int CUR[]  = { 0x00, 0x10, 0x14, 0xFF };
  static const int FACE[] = { 0, 1, 2, 3 };           // $1600,X
  static const int POOL[] = { 0x80808080, 0x02808080, 0x80808002, 0x02020202 };  // $0BC0..$0BC3:
                                          // all free / slot0 ours / slot3 ours / full (alloc fails)
  static const int SIXE[] = { 0x00, 0x02 };           // $6E -- CDC1's index is the word $6D/$6E
  const int NS=3, NE=3, NW=2, NC=4, NM=3, NF=4, NA=4, NP=4, NX=2, NN=6;
  long total = (long)NS*NE*NW*NC*NM*NF*NA*NP*NX*NN;
  int calls=0, ok=0, bad=0, shown=0, lost=0, unported=0, tileSkip=0;
  for (long q = 0; q < total; q++) {
    long t = q;
    int si=(int)(t%NS); t/=NS;  int ei=(int)(t%NE); t/=NE;  int wi=(int)(t%NW); t/=NW;
    int ci=(int)(t%NC); t/=NC;  int mi=(int)(t%NM); t/=NM;  int fi=(int)(t%NF); t/=NF;
    int ai=(int)(t%NA); t/=NA;  int pi=(int)(t%NP); t/=NP;  int xi=(int)(t%NX); t/=NX;
    int nb=(int)(t%NN);
    uint8_t* r = s->ram;
    r[0x1100 + idx] = (uint8_t)ST[si];
    r[0x1A81 + idx] = (uint8_t)EN[ei];
    r[0x0F00 + idx] = (uint8_t)WIN[wi];
    r[0x1201 + idx] = (uint8_t)CLS[ci];
    r[0x1780 + idx] = (uint8_t)MODE[mi];
    r[0x0F01 + idx] = (uint8_t)CUR[fi];
    r[0x1600 + idx] = (uint8_t)FACE[ai];
    r[0x1301 + idx] = 0x14;                           // the $1780==3 static pose
    r[0x1681 + idx] = 1;  r[0x1680 + idx] = 0;  r[0x1781 + idx] = 0;
    r[0x10B01 + idx] = 1;                             // $7F0B01 -- the mode-2 ping-pong state
    for (int k = 0; k < 4; k++) r[0x0BC0 + k] = (uint8_t)(POOL[pi] >> (24 - k * 8));
    // The tile half's inputs. A fresh-boot oracle leaves the sprite pointer tables zero, which sends
    // C0/E687's bank dispatch into the C0/E6B6 copier, whose `STA $000n,Y` writes reach bank 0 (the DMA
    // registers); bank $D2 selects the C0/E7BC copier and keeps every fetch in ROM. $CF and $CD are varied
    // so that C0/E687 also falls through to the C0/E6B6 arm (which reads bank $D5 hardcoded, ignoring $CF),
    // C0/E534's `[$CD],Y` can disagree with it, and E691's 16-bit `ADC $CD` wraps: $D6 reaches the
    // fallback, $F000 + a high tile index the wrap.
    static const int GBANK[4] = { 0xD2, 0xD6, 0xD3, 0xD4 };
    r[0x1200 + idx] = (uint8_t)GBANK[pi];
    r[0x1280 + idx] = 0x00; r[0x1281 + idx] = (uint8_t)((nb & 1) ? 0xF0 : 0x00);   // $CD
    // The record base is varied so the sweep reaches records with a negative X displacement and a Y
    // displacement >= $E8, which grade the +2/+3 sign extension and the >= $E8 priority split.
    r[0x1300 + idx] = 0xD2;
    r[0x1380 + idx] = (uint8_t)(ai * 0x40); r[0x1381 + idx] = (uint8_t)(fi * 0x11);
    // $0D00's low byte == $68 selects class 2's alternate staging geometry (D520/D52D/D539), a different
    // interleave of the same 48 tiles; three of its six legs need it.
    r[0x0D00 + idx] = (uint8_t)(ai == 1 ? 0x68 : 0x40 + ai * 2);
    r[0x0D01 + idx] = (uint8_t)(ai & 1);
    r[0x0F81 + idx] = (uint8_t)((ai * 2) & 0x0E);
    r[0x0C00 + idx] = (uint8_t)(0x10 * (ai & 3)); r[0x0C01 + idx] = (uint8_t)(0x30 - 0x10 * (ai & 3));
    r[0x1700 + idx] = (uint8_t)(pi * 0x20); r[0x1701 + idx] = 0x00;   // slot << 5
    r[0x0179] = 0x00;                                  // $79, the upload cursor
    for (int k = 0; k < 0x74; k++) r[0x0940 + k] = 0;  // the seven queue tables + terminator
    // $09A0 must not start at zero, or the 16-bit `INC $09A0,X` could not be told from an 8-bit one and the
    // 16-bit terminator STZ would write zeros over zeros. $00FF+1 = $0100 as a word but $00 as a byte, and
    // the next slot carries a poison value.
    r[0x09A0] = 0xFF; r[0x09A1] = 0x00;
    r[0x09A2] = 0x5A; r[0x09A3] = 0xA5;
    for (int k = 0; k < 0x100; k++) r[0x14802 + k] = 0;  // $7F4802.. the OBJ template. Must cover
                                                        // 12 pieces x 8 bytes plus the $1700 base,
                                                        // or stale bytes leak between iterations.
    r[0x016D] = (uint8_t)idx; r[0x016E] = (uint8_t)SIXE[xi];   // DP = $0100
    int x16 = r[0x016D] | (r[0x016E] << 8);
    r[0x1B00 + idx] = (uint8_t)NB00[nb];   // class 1 reads it to pick its pass (CF14)
    r[0x1B00 + x16] = (uint8_t)NB00[nb];   // and D308 vs D4F0/D11A disagree on index width
    // ($79 and the $09A0 row are seeded with the rest of the tile-half inputs above; zeroing them again
    //  here would hide the 16-bit INC.)
    memcpy(work, r, 0x20000);
    int my = CtAnimDrainVisit(work, rom, len, idx);
    // micro-execute C0/CAD9 with the field frame's DP ($0100) and DB $7E, X 8-bit (CA7C REP #10 /
    // CA7E SEP #10 leaves it narrow at the JSR site).
    s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
    s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->y = 0;
    s->cpu->x = (uint16_t)idx;
    s->cpu->waiting = false; s->cpu->stopped = false;
    s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
    s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
    s->cpu->k = 0xC0; s->cpu->pc = 0xCAD9;
    if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 400000) < 0) { lost++; continue; }
    if (my < 0) { unported++; continue; }              // an unported path -- see the header
    calls++;
    int oc = s->cpu->c ? 1 : 0;
    int diff = (my != oc)
            || work[0x0F01 + idx] != r[0x0F01 + idx]
            || work[0x0D80 + idx] != r[0x0D80 + idx] || work[0x0D81 + idx] != r[0x0D81 + idx]
            || work[0x1B00 + x16] != r[0x1B00 + x16]
            ;
    // The tile half: the seven upload-queue tables (plus the 16-bit terminator the append writes one slot
    // past the cursor), the $79 cursor, the OBJ template at $7F4802 + $1700,X, and the pixel copy's 512-byte
    // output at $7F:3800 (C0/E534/E687). Classes 1 and 2 append to the queue once per pass with per-pass
    // lengths (C0/D394 `ADC #0200` inside class 1's pass 2).
    int tileCmp = 1;   // all four classes now stage; nothing is excluded from the tile compare
    if (tileCmp) {
      if (work[0x0179] != r[0x0179]) diff = 1;
      for (int k = 0; k < 0x74; k++) if (work[0x0940 + k] != r[0x0940 + k]) diff = 1;
      for (int k = 0; k < 0x60; k++) if (work[0x14802 + k] != r[0x14802 + k]) diff = 1;   // 12 pieces
      for (int k = 0; k < 0x800; k++) if (work[0x13800 + k] != r[0x13800 + k]) diff = 1;
    } else tileSkip++;
    for (int k = 0; k < 4; k++) if (work[0x0BC0 + k] != r[0x0BC0 + k]) diff = 1;
    if (!diff) ok++;
    else {
      bad++;
      if (shown < 12) { shown++;
        printf("  CAD9 mism st%02X en%02X win%02X cls%02X m%d cur%02X face%d pool%08X 6E%02X:\n"
               "        C  c=%d 0F01=%02X 0D80=%02X%02X 1B00=%02X pool=%02X%02X%02X%02X\n"
               "        RO c=%d 0F01=%02X 0D80=%02X%02X 1B00=%02X pool=%02X%02X%02X%02X\n",
               ST[si], EN[ei], WIN[wi], CLS[ci], MODE[mi], CUR[fi], FACE[ai], POOL[pi], SIXE[xi],
               my, work[0x0F01+idx], work[0x0D81+idx], work[0x0D80+idx], work[0x1B00+x16],
               work[0x0BC0], work[0x0BC1], work[0x0BC2], work[0x0BC3],
               oc, r[0x0F01+idx], r[0x0D81+idx], r[0x0D80+idx], r[0x1B00+x16],
               r[0x0BC0], r[0x0BC1], r[0x0BC2], r[0x0BC3]); }
    }
  }
  // ---- The arena on its own: all seven routines over every pool state ----
  // The sweep above reaches the arena only through the classes' own claims, so the 1-, 2- and 3-slot
  // claims and releases are driven directly here: 3 values per slot (free / ours / another object's) over
  // 4 slots = 81 pool states, x 7 routines.
  int aOk = 0, aBad = 0, aShown = 0;
  static const struct { const char* n; int addr; int alloc; int n_; } AR[] = {
    { "alloc1", 0xE952, 1, 1 }, { "alloc2", 0xE97A, 1, 2 }, { "alloc3", 0xE9AA, 1, 3 },
    { "free1",  0xE9E2, 0, 1 }, { "free2",  0xE9FF, 0, 2 }, { "free3",  0xEA1F, 0, 3 },
    { "freerun",0xEA42, 0, 0 },                              // 0 = C0/EA42, the consecutive-run free
  };
  for (int ri = 0; ri < 7; ri++)
    for (int p = 0; p < 81; p++) {
      uint8_t* r = s->ram;
      int v = p;
      for (int k = 0; k < 4; k++) {                          // slot k: free / ours / another's
        static const int SV[3] = { 0x80, -1, 0x04 };
        int sv = SV[v % 3]; v /= 3;
        r[0x0BC0 + k] = (uint8_t)(sv < 0 ? idx : sv);
      }
      // $0BC4..$0BC6 are marked free on purpose. The pool is four slots and the ROM's scan bounds are
      // 4/3/2 (`CPX #04` / `#03` / `#02`); with free bytes past the pool, a port that scanned one entry too
      // far would succeed and therefore diverge, instead of failing on an occupied byte by chance.
      for (int k = 4; k < 7; k++) r[0x0BC0 + k] = 0x80;
      r[0x016D] = (uint8_t)idx;
      r[0x0D80 + idx] = 0xAA; r[0x0D81 + idx] = 0xBB;        // poison, so a missing write shows
      memcpy(work, r, 0x20000);
      int myC = -1;
      if (AR[ri].alloc)      myC = CtArenaAlloc(work, idx, AR[ri].n_);
      else if (AR[ri].n_)    CtArenaFree(work, idx, AR[ri].n_);
      else                   CtArenaFreeRun(work, idx);
      s->cpu->e = false; s->cpu->mf = true; s->cpu->d = false; s->cpu->i = true;
      // Width contract: E9E2/E9FF/EA1F open with SEP #10 and close with REP #10, so they are entered
      // X-16. EA42 brackets neither and is entered X-8. The allocators run X-8 throughout.
      s->cpu->xf = (AR[ri].alloc || AR[ri].addr == 0xEA42);
      s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->y = 0;
      s->cpu->x = (uint16_t)idx;
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xC0; s->cpu->pc = (uint16_t)AR[ri].addr;
      if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 4000) < 0) { lost++; continue; }
      int diff = 0;
      for (int k = 0; k < 4; k++) if (work[0x0BC0 + k] != r[0x0BC0 + k]) diff = 1;
      if (work[0x0D80 + idx] != r[0x0D80 + idx] || work[0x0D81 + idx] != r[0x0D81 + idx]) diff = 1;
      // Only the allocators have a carry contract. C0/EA42 leaves a data-dependent carry that no ROM
      // caller reads (EA62 falls out of a CMP), so it is not graded.
      if (AR[ri].alloc && myC != (s->cpu->c ? 1 : 0)) diff = 1;
      if (!diff) aOk++;
      else {
        aBad++;
        if (aShown < 8) { aShown++;
          printf("  ARENA %s pool%02X%02X%02X%02X: C=%02X%02X%02X%02X/%02X%02X c%d  RO=%02X%02X%02X%02X/%02X%02X c%d\n",
                 AR[ri].n, work[0x0BC0], work[0x0BC1], work[0x0BC2], work[0x0BC3],
                 work[0x0BC0], work[0x0BC1], work[0x0BC2], work[0x0BC3],
                 work[0x0D81+idx], work[0x0D80+idx], myC,
                 r[0x0BC0], r[0x0BC1], r[0x0BC2], r[0x0BC3], r[0x0D81+idx], r[0x0D80+idx],
                 s->cpu->c ? 1 : 0); }
      }
    }
  printf("sweepcad9: CtAnimDrainVisit + arena vs micro-executed C0/CAD9 -> %d/%d byte-exact "
         "(%d mismatch, %d unported, %d lost, %d class1/2-tilehalf); arena %d/%d over 7 routines "
         "x 81 pool states (%d mismatch)\n", ok, calls, bad, unported, lost, tileSkip,
         aOk, aOk + aBad, aBad);
  CtOracleDestroy(s); free(rom);
  return (bad || aBad) ? 1 : 0;
}

// --sweeploader: the object loader, C0/4557 + C0/4590, by micro-execution. It fills $1200/$1280/$1300/
// $1380/$1400/$1480/$1500/$1580/$1201 from a sprite id, inputs the whole animation pipeline reads
// (disasm/notes/object_loader.md).
// Graded in two spans, because C0/4590 as a whole never returns in a synthetic state: past the descriptor
// walk it calls graphics decompression, the palette allocator and party bookkeeping (C0/73A5, C0/71A5,
// C0/0A80, C3/0002 ...), and its dedup helper can BRL away when the cache is full (C0/5CB3):
//   span 1  C0/4590 -> C0/4626   the prologue (via its one JSR, C0/4557) and the whole descriptor walk.
//                                Every `20` byte a raw scan finds in between is the operand of a REP/SEP.
//   span 2  C0/5C90 -> RTS       the per-scene graphics dedup cache.
// The decompression queue ($0300-$0303) and the $71 cursor are outside both spans and outside the port.
int runSweepLoader(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  const int idx = 2;
  int calls = 0, ok = 0, bad = 0, shown = 0, lost = 0;
  // Sprite ids across the NPC range, plus values that exercise the dedup cache's hit/miss/full arms.
  static const int ID[] = { 0x00, 0x01, 0x05, 0x10, 0x2A, 0x40, 0x7F, 0x80, 0xC0, 0xFF };
  // $71 must be seeded in the staging range: the heap is $7F:8000-$FFFF and C0/46CA halts the machine
  // (BRL C0/2E1E) if the cursor falls below $8000, so a seed of 0 just makes the ROM never return. The
  // values are ones seen live; the wrap arm cannot be graded by micro-execution.
  static const int GFX[] = { 0x8000, 0x9000, 0xB860 };     // $71, the graphics staging cursor
  static const int CACHE[] = { 0, 1, 2 };                  // dedup: empty / holds our id / full
  static const int IPV[] = { 0x0000, 0x0040 };             // the script IP the id is read from
  // $81 matters: 4686's `CMP #01 / BMI` is signed, so $81 takes the same arm as 0, which separates the
  // ROM's test from `p == 0`.
  static const int PARTY[] = { 0x00, 0x01, 0x02, 0x81 };    // $73: the party-slot arms
  for (int ii = 0; ii < 10; ii++)
   for (int gi = 0; gi < 3; gi++)
    for (int ci = 0; ci < 3; ci++)
     for (int yi = 0; yi < 4; yi++)
      for (int pi = 0; pi < 2; pi++) {
      uint8_t* r = s->ram;
      // The four base pointers, as C0/0BB0-0C0E leaves them: all bank $E4.
      r[0x01AF] = 0x00; r[0x01B0] = 0x20; r[0x01B1] = 0xE4;
      r[0x01B2] = 0x00; r[0x01B3] = 0x23; r[0x01B4] = 0xE4;
      r[0x01B5] = 0x00; r[0x01B6] = 0x26; r[0x01B7] = 0xE4;
      r[0x01B8] = 0x00; r[0x01B9] = 0x28; r[0x01BA] = 0xE4;
      r[0x0171] = (uint8_t)GFX[gi]; r[0x0172] = (uint8_t)(GFX[gi] >> 8);
      r[0x0173] = (uint8_t)PARTY[yi];                      // $73: the party-slot branch at 4686
      int ip = IPV[pi];
      r[0x12001 + ip + 1] = (uint8_t)ID[ii];               // the sprite id the loader consumes
      for (int k = 0; k < 16; k++) { r[0x0920 + k] = 0xFF; r[0x0930 + k] = 0xFF; }
      if (CACHE[ci] == 1) {                                // a hit on an object that already owns it
        int rec = 0x24F023 + ID[ii] * 5;
        r[0x0920 + 3] = (uint8_t)(rec < len ? rom[rec] : 0);
        r[0x0930 + 3] = 0x08;
        r[0x1280 + 8] = 0xAA; r[0x1281 + 8] = 0xBB;        // the owner's graphics address
      } else if (CACHE[ci] == 2) {                         // full: no free slot, no hit
        for (int k = 0; k < 16; k++) { r[0x0920 + k] = 0x7E; r[0x0930 + k] = 0x04; }
      }
      // poison every output so a missing write shows
      static const int OUT[] = { 0x1100, 0x1101, 0x1200, 0x1201, 0x1280, 0x1281, 0x1300, 0x1380,
                                 0x1381, 0x1400, 0x1401, 0x1480, 0x1481, 0x1500, 0x1501, 0x1580,
                                 0x1581, 0x1600, 0x1680, 0x1681, 0x1B01, 0x0C00, 0x0C01 };
      for (int k = 0; k < (int)(sizeof(OUT)/sizeof(OUT[0])); k++) r[OUT[k] + idx] = 0x5A;
      // The graphics half's outputs, none indexed by the object: the 6-byte request record plus C3/0002's
      // size report, the cursor, the party counter and its three destinations.
      static const int GOUT[] = { 0x01E3, 0x0300, 0x0301, 0x0302, 0x0303, 0x0304, 0x0305, 0x0306,
                                  0x0307, 0x0171, 0x0172, 0x0173, 0x29C8, 0x29C9, 0x29D4, 0x29D5,
                                  0x29E0, 0x29E1 };
      for (int k = 0; k < (int)(sizeof(GOUT)/sizeof(GOUT[0])); k++) r[GOUT[k]] = 0x5A;
      r[0x0171] = (uint8_t)GFX[gi]; r[0x0172] = (uint8_t)(GFX[gi] >> 8);   // re-seed after the poison
      r[0x0173] = (uint8_t)PARTY[yi];
      r[0x016D] = (uint8_t)idx; r[0x016E] = 0;
      memcpy(work, r, 0x20000);
      int myIp = CtObjLoad(work, rom, len, idx, ip, 4);
      // micro-execute C0/4590 with Y = the script IP, DP = $0100, DB = $00 (bank 0 mirrors WRAM and
      // maps $4202/$4203/$4216 -- the loader uses the hardware multiplier).
      // X/Y are 16-bit here: C0/4557 does `TYX / LDA $7F2001,X` on a 16-bit script IP, which a narrow
      // index would truncate.
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0;
      s->cpu->x = (uint16_t)idx; s->cpu->y = (uint16_t)ip;
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      r[0x016D] = (uint8_t)idx;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      // Where span 1 stops depends on the dedup: a hit falls through to the $1280 copy at 4631-4638, a miss
      // branches to the graphics path at 466B, and a full cache makes C0/5C90 BRL away at 5CB3 and never
      // come back, so that arm stops before the call. The hit and miss arms run to the RTS ($FFFE via the
      // seeded stack), so the oracle executes JSL C3/0002 and the port's ct_lz_decompress is graded on it.
      int tgt = (CACHE[ci] == 2) ? 0x4626 : 0xFFFE;
      s->cpu->k = 0xC0; s->cpu->pc = 0x4590;
      if (CtOracleRunToPC(s, 0xC0, tgt, 200000) < 0) { lost++; continue; }      // span 1
      calls++;
      // 459A `STY $C7` saves the script IP after the prologue's two INYs, and both exits restore
      // it with `LDX $C7` -- so $C7 is where the advanced IP lives, not Y.
      int diff = (myIp & 0xFFFF) != (r[0x01C7] | (r[0x01C8] << 8));
      for (int k = 0; k < (int)(sizeof(OUT)/sizeof(OUT[0])); k++) {
        if (CACHE[ci] == 2 && (OUT[k] == 0x1280 || OUT[k] == 0x1281)) continue;   // see above
        if (work[OUT[k] + idx] != r[OUT[k] + idx]) diff = 1;
      }
      if (CACHE[ci] != 2) {
        for (int k = 0; k < (int)(sizeof(GOUT)/sizeof(GOUT[0])); k++)
          if (work[GOUT[k]] != r[GOUT[k]]) diff = 1;
        // And the decompressed sheet itself, the whole $7F:8000-$FFFF heap: a decompressor that got the
        // length right and the bytes wrong would pass on the size report alone.
        for (int k = 0x18000; k < 0x20000; k++) if (work[k] != r[k]) { diff = 1; break; }
      }
      // span 2: the dedup, from the state span 1 left behind ($E3 is already set).
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false;
      s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->sp = 0x01FD;
      r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      if (CACHE[ci] != 2) {
        for (int k = 0; k < 16; k++)
          if (work[0x0920 + k] != r[0x0920 + k] || work[0x0930 + k] != r[0x0930 + k]) diff = 1;
      }   // the full arm BRLs away at C0/5CB3 and never returns, so span 1 stops before the call
          // and neither side touches the cache -- comparing it there would grade nothing.
      if (!diff) ok++;
      else {
        bad++;
        if (shown < 10) { shown++;
          printf("  LOAD mism id%02X gfx%04X cache%d ip%04X: ipC=%04X ipRO=%04X\n"
                 "       C  1101=%02X 1201=%02X 1280=%02X%02X 1300=%02X 1380=%02X%02X 1400=%02X%02X"
                 " 1480=%02X%02X 1500=%02X%02X 1580=%02X%02X\n"
                 "       RO 1101=%02X 1201=%02X 1280=%02X%02X 1300=%02X 1380=%02X%02X 1400=%02X%02X"
                 " 1480=%02X%02X 1500=%02X%02X 1580=%02X%02X\n",
                 ID[ii], GFX[gi], CACHE[ci], ip, myIp & 0xFFFF, s->cpu->y & 0xFFFF,
                 work[0x1101+idx], work[0x1201+idx], work[0x1281+idx], work[0x1280+idx],
                 work[0x1300+idx], work[0x1381+idx], work[0x1380+idx], work[0x1401+idx],
                 work[0x1400+idx], work[0x1481+idx], work[0x1480+idx], work[0x1501+idx],
                 work[0x1500+idx], work[0x1581+idx], work[0x1580+idx],
                 r[0x1101+idx], r[0x1201+idx], r[0x1281+idx], r[0x1280+idx],
                 r[0x1300+idx], r[0x1381+idx], r[0x1380+idx], r[0x1401+idx],
                 r[0x1400+idx], r[0x1481+idx], r[0x1480+idx], r[0x1501+idx],
                 r[0x1500+idx], r[0x1581+idx], r[0x1580+idx]); }
      }
     }
  printf("sweeploader: CtObjLoad vs micro-executed C0/4590 -> %d/%d byte-exact (%d mismatch, %d lost)\n",
         ok, calls, bad, lost);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --sweepanim: CtPlayerAnimSelect (C0/9E84, the PC's facing selector) by micro-execution over a
// cross-product of its inputs (same shape as --sweepcb3a / --sweepc98a / --sweepcad9). A scenario reaches
// one facing sequence on one actor, so most table slots and every early arm need the inputs driven.
// Seeded: the velocity deltas $1D2C/$1D2D (the table index), the early-arm flag $1D34, the facing $1600,X
// and mode $1680,X (so the CMP early-out and the diagonals' keep-else-force are exercised), the idle
// counter $0158/$0159, the blink cursor $01F8, the live velocity $1D32/$1D33, the control flags
// $011F/$0162, the lead index $0197 and the object index $016D. Compared: every byte the routine can
// write -- $1600,X $1680,X $1681,X $1601,X $0158 $0159 $01E5 $01F8 $01DB.
int runSweepAnim(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  // The deltas span both signs and both sides of the >>3 shift. The slot histogram is part of the check:
  // ix = (fold(dy) | fold(dx)>>3) & $7E, and C0/A0B5 (facing 0, run tail) sits only at X = $40, which needs
  // the $40 and $C0 deltas. The printed "17/17" says every table target was reached.
  static const int DELTA[10] = { 0x00, 0x08, 0x10, 0x18, 0x20, 0x40, 0xF8, 0xF0, 0xE8, 0xC0 };
  static const int MODE[4]  = { 0x00, 0x01, 0x06, 0x17 };   // incl. the values the CMP guards test
  static const int FACE[4]  = { 0x00, 0x01, 0x02, 0x03 };   // both diagonal cases: already-a-component or not
  // The scenario vector, chosen to hit each early arm and each idle-chain exit at least once rather
  // than to be large: $1D34 / $011F / $0162 / $1D32 / $1D33 / $0158-9 / $016D / $01F8.
  static const struct { int d34, f11F, f162, v32, v33, cnt, idx, f8; } SC[14] = {
    { 0x00, 1, 0, 0x00, 0x00, 0x0000, 0x02, 0x00 },   // idle: BCC -> A211 stand
    { 0x00, 1, 0, 0x10, 0x00, 0x0000, 0x02, 0x00 },   // moving: run tail takes A1A4
    { 0x00, 1, 0, 0x00, 0x00, 0x0000, 0x04, 0x00 },   // not the lead: CPY $97 fails in both A18C and A1E9
    { 0x00, 0, 0, 0x00, 0x00, 0x0000, 0x02, 0x00 },   // $011F == 0 -> A211
    { 0x00, 1, 2, 0x00, 0x00, 0x0000, 0x02, 0x00 },   // $0162 == 2 && lead -> A1D2, k = $19
    { 0x00, 1, 2, 0x00, 0x00, 0x0000, 0x04, 0x00 },   // $0162 == 2 but not lead -> falls to A1F7
    { 0x00, 1, 0, 0x00, 0x00, 0x02FF, 0x02, 0x00 },   // the exact-$02FF blink entry
    { 0x00, 1, 0, 0x00, 0x00, 0x037F, 0x02, 0x11 },   // blink via (c & $7F) == $7F
    { 0x00, 1, 0, 0x00, 0x00, 0x0300, 0x02, 0x00 },   // > $02FF, low bits not $7F -> writes nothing
    { 0x00, 1, 0, 0x00, 0x00, 0x0100, 0x02, 0x00 },   // < $02FF -> A211
    { 0x00, 1, 0, 0x00, 0x00, 0x047F, 0x02, 0x03 },   // blink, different $FE00 cursor -> the CMP #08 gate
    { 0x01, 1, 0, 0x00, 0x00, 0x0000, 0x02, 0x00 },   // $1D34 != 0, bit2 clear -> INC $E5, then the table
    { 0x04, 1, 0, 0x00, 0x00, 0x0000, 0x02, 0x00 },   // $1D34 bit2 set -> the 9E95 arm
    { 0x05, 1, 0, 0x00, 0x00, 0x0000, 0x02, 0x00 },   // bit2 set with another bit -> same arm
  };
  // Every byte C0/9E84 can write. Per-object entries carry a +idx offset; the rest are absolute.
  static const struct { int off, perObj; const char* n; } OUT[9] = {
    { 0x1600, 1, "face" }, { 0x1680, 1, "mode" }, { 0x1681, 1, "phase" }, { 0x1601, 1, "timer" },
    { 0x0158, 0, "cnt.l" }, { 0x0159, 0, "cnt.h" }, { 0x01E5, 0, "$E5" }, { 0x01F8, 0, "$F8" },
    { 0x01DB, 0, "$DB" } };
  int ok = 0, bad = 0, calls = 0, lost = 0, shown = 0;
  int slotHist[17]; for (int i = 0; i < 17; i++) slotHist[i] = 0;
  int distinct = 0;
  for (int a = 0; a < 10; a++)
   for (int b = 0; b < 10; b++)
    for (int m = 0; m < 4; m++)
     for (int fc = 0; fc < 4; fc++)
      for (int sc = 0; sc < 14; sc++) {
        uint8_t* r = s->ram;
        int idx = SC[sc].idx;
        r[0x1D2C] = (uint8_t)DELTA[a];  r[0x1D2D] = (uint8_t)DELTA[b];
        r[0x1D34] = (uint8_t)SC[sc].d34;
        r[0x1D32] = (uint8_t)SC[sc].v32; r[0x1D33] = (uint8_t)SC[sc].v33;
        r[0x011F] = (uint8_t)SC[sc].f11F; r[0x0162] = (uint8_t)SC[sc].f162;
        r[0x0158] = (uint8_t)SC[sc].cnt; r[0x0159] = (uint8_t)(SC[sc].cnt >> 8);
        r[0x01F8] = (uint8_t)SC[sc].f8;
        r[0x0197] = 0x02;                                  // the lead PC index
        r[0x016D] = (uint8_t)idx;                          // $6D -- what LDY $6D reads
        r[0x1600 + idx] = (uint8_t)FACE[fc];
        r[0x1680 + idx] = (uint8_t)MODE[m];
        r[0x1681 + idx] = 0x5A; r[0x1601 + idx] = 0x5A;    // poison: a tail that does not reset them
        r[0x01E5] = 0x5A; r[0x01DB] = 0x5A;                //   must leave the poison intact
        memcpy(work, r, 0x20000);
        CtPlayerAnimSelect(work, rom, len, idx);
        // Which table slot did this land on? Recomputed the ROM's way for the histogram only.
        { int bx = r[0x1D2C]; if (bx & 0x80) bx = ((bx ^ 0xFF) + 0x21) & 0xFF;
          int by = r[0x1D2D]; if (by & 0x80) by = ((by ^ 0xFF) + 0x21) & 0xFF;
          int ix = (by | ((bx >> 3) & 0xFF)) & 0x7E;
          int tgt = rom[0x9FF7 + ix] | (rom[0x9FF8 + ix] << 8);
          static const int SLOT[17] = { 0x9FF2, 0xA079, 0xA083, 0xA08D, 0xA097, 0xA0A1, 0xA0AB,
                                        0xA0B5, 0xA0BF, 0xA0C9, 0xA0DE, 0xA0F3, 0xA108, 0xA11D,
                                        0xA132, 0xA147, 0xA15C };
          for (int q = 0; q < 17; q++) if (SLOT[q] == tgt) { if (!slotHist[q]) distinct++; slotHist[q]++; break; } }
        // Micro-execute the ROM. DP = $0100 (so $58/$62/$97/$E5/$F8/$DB/$6D are the $01xx bytes) and
        // DB = $00, which is what the field engine runs with -- and what makes A236's `LDA $FE00,X`
        // reach $00:FE00, the bank-$C0 mirror, rather than WRAM.
        s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
        s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
        s->cpu->waiting = false; s->cpu->stopped = false;
        s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
        s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
        s->cpu->k = 0xC0; s->cpu->pc = 0x9E84;
        if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 200000) < 0) { lost++; continue; }
        calls++;
        int diff = 0, at = -1;
        for (int q = 0; q < 9 && !diff; q++) {
          int o = OUT[q].off + (OUT[q].perObj ? idx : 0);
          if (work[o] != r[o]) { diff = 1; at = q; }
        }
        if (!diff) ok++;
        else { bad++;
          if (shown < 10) { shown++;
            int o = OUT[at].off + (OUT[at].perObj ? idx : 0);
            printf("  sweepanim MISMATCH %s($%04X): C=%02X RO=%02X   dx=%02X dy=%02X mode=%02X face=%02X sc=%d idx=%02X\n",
                   OUT[at].n, o, work[o], r[o], DELTA[a], DELTA[b], MODE[m], FACE[fc], sc, idx); } }
      }
  printf("sweepanim: CtPlayerAnimSelect vs micro-executed C0/9E84 -> %d/%d byte-exact (%d mismatch, "
         "%d lost, %d/17 table slots reached)\n", ok, calls, bad, lost, distinct);
  // A clean score over a grid that never reaches a handler would imply coverage it does not have, so
  // unreached slots are reported.
  if (distinct < 17) printf("  sweepanim WARNING: %d of the 17 table slots were NEVER REACHED -- the "
                            "seed grid is blind to them and the score above does not cover them\n",
                            17 - distinct);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --sweepiris: the iris window builder C3/0077 (ct_vm.c ctIrisCircle, entered by C0/2214/226F's `LDA #00 /
// JSL C3/0008`) by micro-execution over a grid of its inputs: the argument in A, the centre $0350/$0352, the radius $0354,
// the table $0356 and its bank $0358 (bit 0: $7F, clear: $7E). Centres at and past the screen's edges
// reach the clamps: left at 0 (BPL / LDA #0000), right at $FF (CMP #00FF / BMI / LDA #00FF), a circle
// above row 1 skips the top fill (CMP #0001 / BMI / BEQ), one reaching row $DF skips the bottom fill
// (CMP #00DF / BPL). Every call starts from a poisoned image; compared: both banks from the table's base
// - $200 to base + $400 (the routine writes above its base when the circle runs off the top) and its
// scratch $03F0-$03F7.
//   sweepiris: CtIrisCircleImage vs micro-executed C3/0077 -> <ok>/<calls> byte-exact (<bad> mismatch, <lost> lost)
int runSweepIris(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  static const int CX[7] = { 0x00, 0x01, 0x10, 0x87, 0xE8, 0xF8, 0xFF };
  static const int CY[8] = { 0x00, 0x01, 0x02, 0x10, 0x37, 0x67, 0xD0, 0xDF };
  static const int R[12] = { 0x00, 0x01, 0x02, 0x03, 0x05, 0x0E, 0x0F, 0x10, 0x1F, 0x20, 0x21, 0x40 };
  static const struct { int base, bank; } BUF[3] = { { 0x17C8, 0x7F }, { 0x1AC8, 0x7F }, { 0x3000, 0x7E } };
  // The argument (A at the JSL; 007F's AND #00FF keeps its low byte): 00 the iris and the fixed circles (C0/2214,
  // 226F, 2514, 2589), 01 the colour circle's half-height copy (C0/232A, 238A), 80 the circle with no outside fill
  // (C0/2725), 81 the two together, 02 the early exit of 014E (`CMP #0001 / BNE`).
  static const int ARG[5] = { 0x00, 0x01, 0x80, 0x81, 0x02 };
  int ok = 0, bad = 0, calls = 0, lost = 0, shown = 0;
  for (int ai = 0; ai < 5; ai++)
  for (int bi = 0; bi < 3; bi++)
   for (int a = 0; a < 7; a++)
    for (int b = 0; b < 8; b++)
     for (int c = 0; c < 12; c++) {
       uint8_t* r = s->ram;
       int base = BUF[bi].base, bank = BUF[bi].bank, boff = (bank & 1) ? 0x10000 : 0;
       for (int k = -0x200; k < 0x400; k++) r[boff + ((base + k) & 0xFFFF)] = (uint8_t)(0xA5 ^ k);   // poison
       for (int k = 0; k < 8; k++) r[0x03F0 + k] = 0x5A;
       r[0x0350] = (uint8_t)CX[a]; r[0x0351] = 0x77; r[0x0352] = (uint8_t)CY[b]; r[0x0353] = 0x77;   // high bytes: C3/0077
       r[0x0354] = (uint8_t)R[c]; r[0x0355] = 0x77;                                                 //   zeroes them itself
       r[0x0356] = (uint8_t)base; r[0x0357] = (uint8_t)(base >> 8); r[0x0358] = (uint8_t)bank;
       memcpy(work, r, 0x20000);
       CtIrisCircleImage(work, (uint8_t)ARG[ai]);
       // The field's call: M 8-bit, X 16-bit, DP $0100, A = #00 (the high byte is whatever -- 007F's AND #00FF drops it),
       // `JSL C3/0008`; the RTL returns to C0:FFFE.
       s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
       s->cpu->dp = 0x0100; s->cpu->db = 0x7E; s->cpu->a = (uint16_t)(0x3C00 | ARG[ai]); s->cpu->x = 0x1AC8; s->cpu->y = 0x0010;
       s->cpu->waiting = false; s->cpu->stopped = false;
       s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
       s->cpu->sp = 0x01FC; r[0x01FD] = 0xFD; r[0x01FE] = 0xFF; r[0x01FF] = 0xC0;
       s->cpu->k = 0xC3; s->cpu->pc = 0x0008;
       if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 400000) < 0) { lost++; continue; }
       calls++;
       int at = -1;
       for (int k = -0x200; k < 0x400 && at < 0; k++) { int o = boff + ((base + k) & 0xFFFF); if (work[o] != r[o]) at = o; }
       for (int k = 0; k < 8 && at < 0; k++) if (work[0x03F0 + k] != r[0x03F0 + k]) at = 0x03F0 + k;
       for (int k = 0x0350; k < 0x0359 && at < 0; k++) if (work[k] != r[k]) at = k;
       if (at < 0) ok++;
       else { bad++;
         if (shown < 10) { shown++;
           printf("  sweepiris MISMATCH at $%05X: C=%02X ROM=%02X   A=%02X centre (%02X,%02X) r=%02X table %02X:%04X\n",
                  at, work[at], r[at], ARG[ai], CX[a], CY[b], R[c], bank, base); } }
     }
  printf("sweepiris: CtIrisCircleImage vs micro-executed C3/0077 -> %d/%d byte-exact (%d mismatch, %d lost)\n",
         ok, calls, bad, lost);
  CtOracleDestroy(s); free(rom);
  return bad || lost ? 1 : 0;
}

// --sweeppoly: the quad window builder C3/0EFA (ct_vm.c ctPolyQuad, entered by C0/2409's `JSL C3/0011`:
// the combat tutorial's yellow line) by micro-execution over its inputs: the four vertices $0360-$0367 and
// the table $0350/$0352 ($7F:17C8 / $7F:1AC8, the two the game uses, and a $7E one for the BCC twin at
// 0FE3). The vertex bytes come from the tutorial's own four FE lines (each frame of each interpolation, as
// C0/2409 hands them over) and from a fixed pseudo-random draw over edge values (00 01 7F 80 DF FE FF and
// the line's own): flat edges, ties for the top, edges going up first, a quad wider than the screen.
// Every call starts from a poisoned image; compared: the whole 128 KB but the stack page.
//   sweeppoly: CtPolyQuadImage vs micro-executed C3/0EFA -> <ok>/<calls> byte-exact (<bad> mismatch, <lost> lost)
int runSweepPoly(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t img0[0x20000], work[0x20000];
  memcpy(img0, s->ram, 0x20000);
  for (int k = 0; k < 0x20000; k++) if ((k & 0xFFFF) >= 0x0300 && (k & 0xFFFF) < 0x2000) img0[k] = (uint8_t)(0x5A ^ (k * 7));   // poison
  // the tutorial's four lines (scene 254 obj0: `FE 30 ..` x3 and `FE 18 ..`, then `FE 30 B8 00 ..` / `FE 30 78 00 ..`)
  static const uint8_t FE[6][17] = {
    { 0x30, 0x48,0x48, 0x4E,0x4E, 0x48,0x48, 0x52,0x52, 0x48,0xFF, 0x52,0x80, 0x48,0xFF, 0x4E,0x7C },
    { 0x30, 0x48,0x48, 0x4E,0x4E, 0x48,0x48, 0x52,0x52, 0x48,0xE6, 0x52,0x78, 0x48,0xE6, 0x4E,0x74 },
    { 0x18, 0x48,0x48, 0x4E,0x4E, 0x48,0x48, 0x52,0x52, 0x48,0x7C, 0x52,0x58, 0x48,0x7C, 0x4E,0x54 },
    { 0x30, 0xB8,0x00, 0x5E,0x5E, 0xB8,0x00, 0x62,0x62, 0xB8,0xFF, 0x62,0x62, 0xB8,0xFF, 0x5E,0x5E },
    { 0x30, 0x78,0x00, 0x5E,0x5E, 0x78,0x00, 0x62,0x62, 0x78,0xFF, 0x62,0x62, 0x78,0xFF, 0x5E,0x5E },
    { 0x30, 0x10,0xF0, 0x00,0xDF, 0xF0,0x10, 0x00,0xDF, 0x80,0x80, 0x00,0xFF, 0x7F,0x01, 0xDF,0x00 },
  };
  static const uint8_t POOL[] = { 0x00, 0x01, 0x02, 0x48, 0x4E, 0x52, 0x7C, 0x7F, 0x80, 0x81, 0xDF, 0xE0, 0xFE, 0xFF };
  static const struct { int base, bank; } BUF[3] = { { 0x17C8, 0x7F }, { 0x1AC8, 0x7F }, { 0x3000, 0x7E } };
  int ok = 0, bad = 0, calls = 0, lost = 0, shown = 0;
  uint32_t lcg = 0x2409u;
  for (int t = 0; t < 6 * 49 + 3000; t++) {
    uint8_t v[8];
    if (t < 6 * 49) {                                   // the interpolation, frame by frame, as C0/2409 steps it
      const uint8_t* p = FE[t / 49]; int fr = t % 49, D = p[0];
      for (int k = 0; k < 8; k++) { int a = p[1 + 2 * k], b = p[2 + 2 * k]; v[k] = (uint8_t)(a + (fr < D ? (b - a) * fr / D : b - a)); }
    } else for (int k = 0; k < 8; k++) {
      lcg = lcg * 1103515245u + 12345u; uint32_t q = lcg >> 16;
      v[k] = (q & 1) ? POOL[(q >> 1) % sizeof POOL] : (uint8_t)(q >> 4);
    }
    int bi = t % 3, base = BUF[bi].base, bank = BUF[bi].bank;
    // A vertex on line FF makes the bottom fill `$F0 = (100 - FF) * 2 - 1` = FFFF: a 64 KB MVN through the
    // table's bank, which in $7E overwrites the ROM's own stack and never returns. The game cannot reach
    // it (C0/2409 always hands $7F), so the $7E twin is drawn without that line.
    if (bank == 0x7E) for (int k = 1; k < 8; k += 2) if (v[k] == 0xFF) v[k] = 0xFE;
    uint8_t* r = s->ram;
    memcpy(r, img0, 0x20000);
    for (int k = 0; k < 8; k++) r[0x0360 + k] = v[k];
    r[0x0350] = (uint8_t)base; r[0x0351] = (uint8_t)(base >> 8); r[0x0352] = (uint8_t)bank;
    memcpy(work, r, 0x20000);
    CtPolyQuadImage(work);
    // The field's call (C0/24A3): M 8-bit, X 16-bit, DP $0100, `JSL C3/0011`; the RTL returns to C0:FFFE.
    s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
    s->cpu->dp = 0x0100; s->cpu->db = 0x7E; s->cpu->a = 0x007F; s->cpu->x = (uint16_t)base; s->cpu->y = 0x0010;
    s->cpu->waiting = false; s->cpu->stopped = false;
    s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
    s->cpu->sp = 0x01FC; r[0x01FD] = 0xFD; r[0x01FE] = 0xFF; r[0x01FF] = 0xC0;
    s->cpu->k = 0xC3; s->cpu->pc = 0x0011;
    if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 8000000) < 0) { lost++;
      if (lost <= 5) printf("  sweeppoly LOST quad (%02X,%02X) (%02X,%02X) (%02X,%02X) (%02X,%02X) table %02X:%04X\n", v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], bank, base);
      continue; }
    calls++;
    int at = -1;
    for (int k = 0; k < 0x20000 && at < 0; k++) { if (k >= 0x0100 && k < 0x0200) continue; if (work[k] != r[k]) at = k; }
    if (at < 0) ok++;
    else { bad++;
      if (shown < 10) { shown++;
        printf("  sweeppoly MISMATCH at $%05X: C=%02X ROM=%02X   quad (%02X,%02X) (%02X,%02X) (%02X,%02X) (%02X,%02X) table %02X:%04X\n",
               at, work[at], r[at], v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], bank, base); } }
  }
  printf("sweeppoly: CtPolyQuadImage vs micro-executed C3/0EFA -> %d/%d byte-exact (%d mismatch, %d lost)\n",
         ok, calls, bad, lost);
  CtOracleDestroy(s); free(rom);
  return bad || lost ? 1 : 0;
}

// --sweepop02: VM op 0x02 (C0/5FB6, the priority call) by micro-execution of the handler. Scenario runs
// do not dispatch this opcode on an owned object, so the inputs are driven.
// The contract is the handler's, not only its memory writes: the runner takes the new IP from the
// returned X and the continue/yield decision from the carry, so both are compared. Every arm exits IP+3
// with SEC.
int runSweepOp02(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  const int IP = 0x0300;                                   // operands land at $7F2301/$7F2302, clear
                                                           // of every seeded fn table below
  static const int TGT[3]  = { 0x04, 0x10, 0x12 };
  // operand 2 packs newPrio in bits 7..3 and the fn slot in bits 3..0, so this list sweeps both.
  static const int OP2[9]  = { 0x00, 0x0A, 0x11, 0x19, 0x22, 0x3B, 0x45, 0x7C, 0xF3 };
  static const int CUR[5]  = { 0x00, 0x01, 0x02, 0x03, 0x07 };   // the target's current priority
  // The three reject gates, one at a time: 0 = none, 1 = $1C01,X != 0, 2 = $1100,X bit7, 3 = $1000,X
  // bit7. Setting them together would let a port that checks only one of the three pass.
  static const int GATE[4] = { 0, 1, 2, 3 };
  static const int PARK[2] = { 0, 1 };         // is the defer arm's destination slot already taken?
  int ok = 0, bad = 0, calls = 0, lost = 0, shown = 0;
  int armHist[4]; for (int i = 0; i < 4; i++) armHist[i] = 0;   // reject / equal / call / defer
  for (int t = 0; t < 3; t++)
   for (int o = 0; o < 9; o++)
    for (int c = 0; c < 5; c++)
     for (int g = 0; g < 4; g++)
      for (int pk = 0; pk < 2; pk++) {
        uint8_t* r = s->ram;
        int tgt = TGT[t];
        // The script: the opcode at IP is never read by the handler (the runner already consumed it),
        // but seed it anyway so the memory image is a truthful script.
        r[0x12001 + IP]     = 0x02;
        r[0x12001 + IP + 1] = (uint8_t)tgt;                 // 5FBA operand 1
        r[0x12001 + IP + 2] = (uint8_t)OP2[o];              // 5FD9 operand 2
        r[0x1C00 + tgt] = (uint8_t)CUR[c];
        r[0x1C01 + tgt] = (uint8_t)((GATE[g] == 1) ? 0x01 : 0x00);
        r[0x1100 + tgt] = (uint8_t)((GATE[g] == 2) ? 0x80 : 0x00);
        r[0x1000 + tgt] = (uint8_t)((GATE[g] == 3) ? 0x80 : 0x00);
        r[0x1180 + tgt] = 0xEF; r[0x1181 + tgt] = 0xBE;     // a distinctive live IP to watch get saved
        r[0x1A80 + tgt] = 0x5A; r[0x1A01 + tgt] = 0x5A;     // poison: only the call arm clears these
        r[0x016D] = 0x02;                                   // the caller's index ($6D), not the target
        // The object's script-function pointer table at $7F2001 + idx*16 + slot*2.
        for (int k = 0; k < 16; k++) {
          int e = 0x12001 + tgt * 16 + k * 2;
          r[e] = (uint8_t)(0x40 + k); r[e + 1] = (uint8_t)(0x07 + t);
        }
        // The whole $7F0580 priority-save page: distinct per slot so a wrong row or a wrong stride
        // shows up as a value, not just as a zero.
        for (int k = 0; k < 0x400; k++) r[0x10580 + k] = (uint8_t)(k * 7);
        // Note: `>> 4`, not `>> 3`: operand 2 is newPrio:slot, one nibble each, and the PARK row staged
        // here must be the row the routine reads.
        { int newp = (OP2[o] >> 4) & 0xFF;
          int park = 0x10580 + ((newp * 128 + tgt) & 0xFFFF);
          r[park] = (uint8_t)(PARK[pk] ? 0x33 : 0); r[park + 1] = (uint8_t)(PARK[pk] ? 0x44 : 0); }
        // Poison the direct-page scratch: a full-image compare cannot see a store whose value is already
        // there, and $01DC is zero in the settled state (5FC1's `STZ $DC`). $01D9-$01E4 is the block
        // ctVmCall02 stages ($D9 cur, $DB/$DC target, $DD operand 2, $DF newPrio, $E1 the save index, $E3
        // the table offset); poisoned, a missing write is as visible as a wrong one.
        for (int k = 0x01D9; k <= 0x01E4; k++) r[k] = 0x5A;
        memcpy(work, r, 0x20000);
        int myCarry = 0;
        int myIp = CtVmOp02(work, IP, &myCarry);
        { int newp = (OP2[o] >> 4) & 0xFF, cur2 = CUR[c];
          int arm = GATE[g] ? 0 : (newp == cur2 ? 1 : (newp < cur2 ? 2 : 3));
          armHist[arm]++; }
        // Micro-execute. Y = the IP (the runner's convention; the handler opens INY / TYX), X/Y are
        // 16-bit because Y carries a full script pointer, M is 8-bit, DP = $0100 and DB = $00.
        s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
        s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = IP;
        s->cpu->waiting = false; s->cpu->stopped = false; s->cpu->c = false;
        s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
        s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
        s->cpu->k = 0xC0; s->cpu->pc = 0x5FB6;
        if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 200000) < 0) { lost++; continue; }
        calls++;
        int roIp = s->cpu->x & 0xFFFF, roC = s->cpu->c ? 1 : 0;
        int diff = 0; const char* what = NULL; int at = -1;
        if (myIp != roIp)   { diff = 1; what = "retIP"; }
        else if (myCarry != roC) { diff = 1; what = "carry"; }
        else {
          // The whole image is compared, not a hand-listed write set: the routine also writes the shared
          // direct-page scratch $01D9/$01DB/$01DC/$01DD/$01DF/$01E1/$01E3. Only $01FE/$01FF, the RTS
          // sentinel this harness planted, are excused.
          for (int k = 0; k < 0x20000 && !diff; k++) {
            if (k == 0x01FE || k == 0x01FF) continue;
            if (work[k] != r[k]) { diff = 1; what = "byte"; at = k; }
          }
        }
        if (!diff) ok++;
        else { bad++;
          if (shown < 10) { shown++;
            printf("  sweepop02 MISMATCH %s", what);
            if (at >= 0) printf("($%05X): C=%02X RO=%02X", at, work[at], r[at]);
            else printf(": C=%04X/%d RO=%04X/%d", myIp, myCarry, roIp, roC);
            printf("   tgt=%02X op2=%02X cur=%02X gate=%d park=%d\n", tgt, OP2[o], CUR[c], GATE[g], PARK[pk]); } }
      }
  printf("sweepop02: CtVmOp02 vs micro-executed C0/5FB6 -> %d/%d byte-exact over the WHOLE 128 KB "
         "image (only the RTS sentinel excused), the returned IP and the carry (%d mismatch, %d lost)\n",
         ok, calls, bad, lost);
  printf("  arms exercised: reject %d, same-priority %d, CALL %d, DEFER %d\n",
         armHist[0], armHist[1], armHist[2], armHist[3]);
  if (!armHist[0] || !armHist[1] || !armHist[2] || !armHist[3])
    printf("  sweepop02 WARNING: an arm was never exercised -- the seed grid is blind to it\n");
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --sweepa88d: CtObjActiveGate (C0/A88D, the object activation gate) by micro-execution.
// Compared: the carry, which is the routine's product (both arms of C0/A810 do `JSR C0/A88D / BCC` to skip
// C98A/A98A/AB45/A9CD), the four camera-window bytes $01C3-$01C6 and the latch $0F00,X. The port stops
// there (the rising-edge one-shot, the four sub-calls and the falling-edge tails are separate mechanisms),
// so those bytes are excluded by name.
// $0154 bit 7 is seeded set: C0/7170 and C0/734C, the OBJ palette allocator's assign and release that A88D
// calls on its two edges, both open `LDA $54 / BMI ->exit`, so the oracle runs the whole routine with
// nothing to do in the palette (ported in ct_vm.c, disasm/notes/objpal_allocator.md).
int runSweepA88d(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  static const int IDX[2]  = { 0x02, 0x10 };
  static const int ST[3]   = { 0x00, 0x04, 0x80 };            // state: <3, >=3, and the bit7 reject
  static const int VIS[4]  = { 0x00, 0x01, 0x7F, 0x80 };      // $1A81: the BEQ and BMI rejects + both live values
  // Camera tuples chosen so every saturation is exercised: rows 1 and 2 drive $1D0A < 4 and $1D0E < 2
  // (the -> 0 clamps), rows 3 and 4 drive $1D0C > $FB and $1D10 > $FA (the -> $FF clamps).
  static const struct { int a, c, e, g; } CAM[5] = {
    { 0x40, 0x80, 0x20, 0x61 },   // $1D10 odd so c6 = $66 is even and a doubled position can equal it
    { 0x02, 0x80, 0x01, 0x60 },
    { 0x40, 0xFE, 0x20, 0xFD },
    { 0x00, 0xFF, 0x00, 0xFF },
    { 0x50, 0x54, 0x30, 0x33 },      // a narrow window: most positions fall outside
  };
  // Positions around and outside the window, including >= 0x80 so the 8-bit ASL drops bit 7, and four
  // that land on an edge: a doubled position is always even, so $1E/$0F/$42/$33 give tx == c3, ty == c5,
  // tx == c4 and ty == c6 for the camera rows above. They grade the `>=`-vs-`>` boundary (BCS).
  static const int POS[11] = { 0x00, 0x0F, 0x1E, 0x20, 0x2C, 0x33, 0x41, 0x42, 0x7F, 0x80, 0xC0 };
  static const int LATCH[2] = { 0x00, 0x80 };                 // prior $0F00,X: both edges
  int ok = 0, bad = 0, calls = 0, lost = 0, shown = 0;
  int nAct = 0, nIn = 0;
  for (int ii = 0; ii < 2; ii++)
   for (int st = 0; st < 3; st++)
    for (int vi = 0; vi < 4; vi++)
     for (int cm = 0; cm < 5; cm++)
      for (int px = 0; px < 11; px++)
       for (int py = 0; py < 11; py++)
        for (int la = 0; la < 2; la++) {
          uint8_t* r = s->ram;
          int idx = IDX[ii];
          r[0x016D] = (uint8_t)idx;                            // $6D -- what A88D's LDX reads
          r[0x1100 + idx] = (uint8_t)ST[st];
          r[0x1A81 + idx] = (uint8_t)VIS[vi];
          r[0x1D0A] = (uint8_t)CAM[cm].a; r[0x1D0C] = (uint8_t)CAM[cm].c;
          r[0x1D0E] = (uint8_t)CAM[cm].e; r[0x1D10] = (uint8_t)CAM[cm].g;
          r[0x1801 + idx] = (uint8_t)POS[px]; r[0x1881 + idx] = (uint8_t)POS[py];
          r[0x0F00 + idx] = (uint8_t)LATCH[la];
          r[0x0154] |= 0x80;                                   // 7170/734C inert by their own gate
          r[0x01C3] = 0x5A; r[0x01C4] = 0x5A;                  // poison: a run that rejects on a flag
          r[0x01C5] = 0x5A; r[0x01C6] = 0x5A;                  //   must leave the window unwritten
          memcpy(work, r, 0x20000);
          int myAct = CtObjActiveGate(work, idx);
          if (myAct) nAct++; else nIn++;
          // Micro-execute. X/Y 8-bit (the routine indexes objects with a byte), M 8-bit, DP = $0100,
          // DB = $00 -- the field engine's own widths.
          s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
          s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
          s->cpu->waiting = false; s->cpu->stopped = false; s->cpu->c = false;
          s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
          s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
          s->cpu->k = 0xC0; s->cpu->pc = 0xA88D;
          if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 200000) < 0) { lost++; continue; }
          calls++;
          int roC = s->cpu->c ? 1 : 0;
          int diff = 0, at = -1; const char* what = NULL;
          if (myAct != roC) { diff = 1; what = "carry"; }
          else {
            // $01C5 is compared only on the inactive verdict: C0/A9CD, the Y-sorted list link A88D calls on
            // the activate edge, reuses $C5 as scratch (`A9F2 STY $C5` ... `A9FD LDY $C5`) without restoring
            // it, so on an activation the oracle's $01C5 holds A9CD's list index. The port does not call A9CD
            // here (CtObjListLink is graded by --sweeplist); the inactive cases still grade the $1D0E-2 clamp.
            static const int W[5] = { 0x01C3, 0x01C4, 0x01C5, 0x01C6, 0x0F00 };
            for (int q = 0; q < 5 && !diff; q++) {
              if (q == 2 && myAct) continue;                   // see above: A9F2 STY $C5
              int o = W[q] + (q == 4 ? idx : 0);
              if (work[o] != r[o]) { diff = 1; what = "byte"; at = o; }
            }
          }
          if (!diff) ok++;
          else { bad++;
            if (shown < 10) { shown++;
              printf("  sweepa88d MISMATCH %s", what);
              if (at >= 0) printf("($%05X): C=%02X RO=%02X", at, work[at], r[at]);
              else printf(": C=%d RO=%d", myAct, roC);
              printf("   idx=%02X st=%02X vis=%02X cam=%d px=%02X py=%02X latch=%02X\n",
                     idx, ST[st], VIS[vi], cm, POS[px], POS[py], LATCH[la]); } }
        }
  printf("sweepa88d: CtObjActiveGate vs micro-executed C0/A88D -> %d/%d byte-exact on the carry, the "
         "$01C3-$01C6 window and the $0F00 latch (%d mismatch, %d lost)\n", ok, calls, bad, lost);
  printf("  verdicts: %d active, %d inactive\n", nAct, nIn);
  if (!nAct || !nIn)
    printf("  sweepa88d WARNING: only one verdict was ever produced -- the seed grid is degenerate\n");
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --sweepsolid: C0/5B95, the object-solid test, micro-executed and graded in three phases. Real data
// cannot reach line 5BC3 (the candidate's $0F00): with 5B99 (the mover's own $0F00) ported, an activated
// mover is on camera and so is everything near it, so the inputs are driven (as in --sweepowregion).
//   Phase 1, the six gates against the ROM's carry:
//     5B99 mover $0F00 | 5BA0 mover $1C80 bit1 | 5BC3 cand $0F00 | 5BD5 cand $1100 bit7
//     5BD7 cand == mover | 5BDB cand $1B01 bit0
//   The port side is CtVmSolidMoverGate/CtVmSolidCandGate, the functions npcSolidTile calls (not a copy).
//   Geometry is held constant and passing (the candidate 8 px along the heading, inside the 16 px box).
//   Phase 2, the distance box: C0/5BFA / 5C20 / 5C47 / 5C6D compare $1800/$1880 against #0100 = 16.0 px
//   in 12.4, directional and half-open, selected by $1600,X; the port compares the destination tile.
//   Phase 3, the scan range: 5BBD starts at X = $7F2000*2, one past the last object, and 5BC8's `DEX DEX /
//   BNE` exits at 0, so the ROM probes index N and never index 0, while the port walks N-1..0.
int runSweepSolid(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM %s\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  enum { NOBJ = 4, MOVER = 1 };
  Snes* s2 = s;   // the box phase drives the same oracle
  static const int MACT[2] = { 0x00, 0x80 };             // mover $0F00
  static const int MCOL[4] = { 0x00, 0x01, 0x02, 0x03 }; // mover $1C80 (bit1 gates; bit0 is MAP)
  static const int CACT[2] = { 0x00, 0x80 };             // candidate $0F00
  static const int CCLS[3] = { 0x00, 0x04, 0x80 };       // candidate $1100 (bit7 = unloaded slot)
  static const int CSOL[2] = { 0x00, 0x01 };             // candidate $1B01 (bit0 = solid)
  static const int CIDX[2] = { 2, MOVER };               // a real candidate, and the mover itself
  int ok = 0, bad = 0, lost = 0, shown = 0, nBlock = 0, nPass = 0, nInv = 0;
  for (int ma = 0; ma < 2; ma++)
   for (int mc = 0; mc < 4; mc++)
    for (int ca = 0; ca < 2; ca++)
     for (int cc = 0; cc < 3; cc++)
      for (int cs = 0; cs < 2; cs++)
       for (int ci = 0; ci < 2; ci++)
        for (int h = 0; h < 4; h++) {
          uint8_t* r = s->ram;
          for (int k = 0; k < 0x20; k++) {               // poison every per-object byte the scan reads
            r[0x0F00 + k] = 0x00; r[0x1100 + k] = 0x80; r[0x1B01 + k] = 0x00;
            r[0x1C80 + k] = 0x00; r[0x1600 + k] = 0x00;
            r[0x1A81 + k] = 0x01;                        // see the inverse seed below
            r[0x1800 + k] = 0x00; r[0x1801 + k] = 0x00;
            r[0x1880 + k] = 0x00; r[0x1881 + k] = 0x00;
          }
          r[0x12000] = (uint8_t)NOBJ; r[0x12001] = 0x00; // $7F2000 object count
          r[0x0F00 + NOBJ * 2] = 0x00;                   // the ROM probes index N first: keep it inert
          int cand = CIDX[ci], mx = 0x0400, my = 0x0400; // 64.0 px in 12.4
          r[0x0F00 + MOVER * 2] = (uint8_t)MACT[ma];
          r[0x1C80 + MOVER * 2] = (uint8_t)MCOL[mc];
          r[0x1600 + MOVER * 2] = (uint8_t)h;
          r[0x1100 + MOVER * 2] = 0x04;
          // The mover is seeded solid and active-looking as a candidate, so when cand == MOVER only 5BD7's
          // `CPX $6D / BEQ` can reject it.
          r[0x1B01 + MOVER * 2] = 0x01;
          r[0x1A81 + MOVER * 2] = (uint8_t)(MACT[ma] ? 0x00 : 0x01);
          r[0x1800 + MOVER * 2] = (uint8_t)mx; r[0x1801 + MOVER * 2] = (uint8_t)(mx >> 8);
          r[0x1880 + MOVER * 2] = (uint8_t)my; r[0x1881 + MOVER * 2] = (uint8_t)(my >> 8);
          int cx = mx + (h == 3 ? 0x80 : h == 2 ? -0x80 : 0);   // 8 px along the heading
          int cy = my + (h == 1 ? 0x80 : h == 0 ? -0x80 : 0);
          if (cand != MOVER) {
            r[0x0F00 + cand * 2] = (uint8_t)CACT[ca];
            r[0x1100 + cand * 2] = (uint8_t)CCLS[cc];
            r[0x1B01 + cand * 2] = (uint8_t)CSOL[cs];
            r[0x1800 + cand * 2] = (uint8_t)cx; r[0x1801 + cand * 2] = (uint8_t)(cx >> 8);
            r[0x1880 + cand * 2] = (uint8_t)cy; r[0x1881 + cand * 2] = (uint8_t)(cy >> 8);
            // $1A81 is seeded as the inverse of $0F00, so a test that reads the script-visibility byte
            // instead of the activation latch flips its answer on every seed.
            r[0x1A81 + cand * 2] = (uint8_t)(CACT[ca] ? 0x00 : 0x01);
            if (CACT[ca] == 0) nInv++;
          }
          int mine = 0;                                  // ours: the functions npcSolidTile calls
          if (CtVmSolidMoverGate(r, MOVER * 2))
            for (int i = NOBJ - 1; i >= 0 && !mine; i--)
              if (i == cand && CtVmSolidCandGate(r, MOVER * 2, i * 2)) mine = 1;
          if (mine) nBlock++; else nPass++;
          s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
          s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
          s->cpu->waiting = false; s->cpu->stopped = false; s->cpu->c = !mine;   // seed the opposite carry
          s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
          s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
          r[0x016D] = (uint8_t)(MOVER * 2);              // $6D under DP = $0100
          s->cpu->k = 0xC0; s->cpu->pc = 0x5B95;
          if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 200000) < 0) { lost++; continue; }
          int romBlk = s->cpu->c ? 1 : 0;
          if (romBlk == mine) ok++;
          else { bad++;
            if (shown++ < 8)
              printf("  sweepsolid MISMATCH: mAct=%02X mCol=%02X cAct=%02X cCls=%02X cSol=%02X cand=%d head=%d -> C=%d ROM=%d\n",
                     MACT[ma], MCOL[mc], CACT[ca], CCLS[cc], CSOL[cs], cand, h, mine, romBlk); }
        }
  printf("sweepsolid: C0/5B95 gate chain vs CtVmSolidMoverGate/CtVmSolidCandGate -> %d/%d exact "
         "(%d mismatch, %d lost); %d seeds BLOCK and %d PASS, so both verdicts are exercised\n",
         ok, ok + bad, bad, lost, nBlock, nPass);
  printf("sweepsolid: %d seeds carry $1A81 as the exact INVERSE of $0F00, so reading the script-"
         "visibility byte instead of the activation latch is caught rather than tolerated\n", nInv);
  // ---- Phase 2: the distance box (C0/5BFA / 5C20 / 5C47 / 5C6D), swept across every boundary ----
  // All gates are held open so a verdict here is purely geometric. The offsets bracket both edges of
  // #0100 on both signs, and both index orders are driven (cand below and above the mover), because 5BD7's
  // `CPX $6D` leaves the carry the first SBC runs on: the same candidate at the same distance decides
  // differently depending on its index. Every offset is also driven on the cross axis, whose carry is
  // always 0 (the primary CMP).
  static const int OFS[13] = { 0, 1, -1, 0xFF, 0x100, 0x101, -0xFF, -0x100, -0x101, 8, -8, 0x180, -0x180 };
  int bok = 0, bbad = 0, blost = 0, bshown = 0, bBlock = 0, bPass = 0, bOrderLo = 0, bOrderHi = 0;
  for (int h = 0; h < 4; h++)
   for (int oi = 0; oi < 13; oi++)
    for (int oj = 0; oj < 13; oj++)
     for (int lo = 0; lo < 2; lo++) {
       uint8_t* r = s2->ram;
       int mover = lo ? 3 : 1, cand = lo ? 1 : 3;     // lo=1 puts the candidate below the mover's index
       for (int k = 0; k < 0x20; k++) {
         r[0x0F00 + k] = 0x00; r[0x1100 + k] = 0x80; r[0x1B01 + k] = 0x00;
         r[0x1C80 + k] = 0x00; r[0x1600 + k] = 0x00; r[0x1A81 + k] = 0x00;
         r[0x1800 + k] = 0x00; r[0x1801 + k] = 0x00;
         r[0x1880 + k] = 0x00; r[0x1881 + k] = 0x00;
       }
       r[0x12000] = 0x05; r[0x12001] = 0x00;          // $7F2000 = 5 objects (indices 0..4)
       r[0x0F00 + 5 * 2] = 0x00;                      // the one-past probe stays inert
       int mx = 0x0800, my = 0x0800;                  // 128.0 px, far from the 16-bit edges
       r[0x0F00 + mover * 2] = 0x80; r[0x1C80 + mover * 2] = 0x02; r[0x1100 + mover * 2] = 0x04;
       r[0x1600 + mover * 2] = (uint8_t)h;
       r[0x1800 + mover * 2] = (uint8_t)mx; r[0x1801 + mover * 2] = (uint8_t)(mx >> 8);
       r[0x1880 + mover * 2] = (uint8_t)my; r[0x1881 + mover * 2] = (uint8_t)(my >> 8);
       int dx = (h <= 1) ? OFS[oj] : OFS[oi];         // primary axis is Y for up/down, X for left/right
       int dy = (h <= 1) ? OFS[oi] : OFS[oj];
       int cx = mx + dx, cy = my + dy;
       r[0x0F00 + cand * 2] = 0x80; r[0x1100 + cand * 2] = 0x04; r[0x1B01 + cand * 2] = 0x01;
       r[0x1800 + cand * 2] = (uint8_t)cx; r[0x1801 + cand * 2] = (uint8_t)(cx >> 8);
       r[0x1880 + cand * 2] = (uint8_t)cy; r[0x1881 + cand * 2] = (uint8_t)(cy >> 8);
       int mine = CtVmSolidBox(r, mover * 2, cand * 2, h);
       if (mine) bBlock++; else bPass++;
       if (lo) bOrderLo++; else bOrderHi++;
       s2->cpu->e = false; s2->cpu->mf = true; s2->cpu->xf = true; s2->cpu->d = false; s2->cpu->i = true;
       s2->cpu->dp = 0x0100; s2->cpu->db = 0x00; s2->cpu->a = 0; s2->cpu->x = 0; s2->cpu->y = 0;
       s2->cpu->waiting = false; s2->cpu->stopped = false; s2->cpu->c = !mine;
       s2->cpu->nmiWanted = s2->cpu->irqWanted = s2->cpu->intWanted = s2->cpu->resetWanted = false;
       s2->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
       r[0x016D] = (uint8_t)(mover * 2);
       s2->cpu->k = 0xC0; s2->cpu->pc = 0x5B95;
       if (CtOracleRunToPC(s2, 0xC0, 0xFFFE, 200000) < 0) { blost++; continue; }
       int romBlk = s2->cpu->c ? 1 : 0;
       if (romBlk == mine) bok++;
       else { bbad++;
         if (bshown++ < 10)
           printf("  sweepsolid BOX MISMATCH: head=%d d=(%d,%d) candIdx=%d moverIdx=%d -> C=%d ROM=%d\n",
                  h, dx, dy, cand, mover, mine, romBlk); }
     }
  printf("sweepsolid: C0/5BFA/5C20/5C47/5C6D distance box vs CtVmSolidBox -> %d/%d exact "
         "(%d mismatch, %d lost); %d BLOCK / %d PASS, and %d/%d seeds run the candidate BELOW/ABOVE the "
         "mover's index, so 5BD7's carry into the first SBC is graded\n",
         bok, bok + bbad, bbad, blost, bBlock, bPass, bOrderLo, bOrderHi);
  if (!bBlock || !bPass || !bOrderLo || !bOrderHi)
    printf("  sweepsolid WARNING: the box sweep never produced one of its verdicts or index orders\n");
  // ---- Phase 3: the scan range (5BBD start, 5BC8 exit at zero), driven end to end ----
  // The phases above evaluate one candidate the caller already chose, so the loop bounds never enter
  // their verdict. This runs the whole scan (CtVmSolidScan, the function npcSolidTile calls) with one
  // qualifying blocker walked across every slot from 0 to nobj inclusive. Two slots decide it:
  //   index 0     the ROM never tests it (5BC8's `DEX DEX / BNE` exits at zero) -> must not block
  //   index nobj  the ROM probes it (5BBD starts at $7F2000*2, one past the last object) -> blocks
  // A port that walks nobj-1..0 gets both backwards.
  int sok = 0, sbad = 0, slost = 0, sshown = 0, sBlock = 0, sPass = 0, sZero = 0, sPast = 0;
  for (int h = 0; h < 4; h++)
   for (int nb = 3; nb <= 5; nb++)
    for (int slot = 0; slot <= nb; slot++)
     for (int mv = 1; mv < nb; mv++) {
       if (slot == mv) continue;                      // the mover cannot be its own blocker (5BD7)
       uint8_t* r = s2->ram;
       for (int k = 0; k < 0x20; k++) {
         r[0x0F00 + k] = 0x00; r[0x1100 + k] = 0x80; r[0x1B01 + k] = 0x00;
         r[0x1C80 + k] = 0x00; r[0x1600 + k] = 0x00; r[0x1A81 + k] = 0x00;
         r[0x1800 + k] = 0x00; r[0x1801 + k] = 0x00;
         r[0x1880 + k] = 0x00; r[0x1881 + k] = 0x00;
       }
       r[0x12000] = (uint8_t)nb; r[0x12001] = 0x00;
       int mx = 0x0800, my = 0x0800;
       r[0x0F00 + mv * 2] = 0x80; r[0x1C80 + mv * 2] = 0x02; r[0x1100 + mv * 2] = 0x04;
       r[0x1600 + mv * 2] = (uint8_t)h;
       r[0x1800 + mv * 2] = (uint8_t)mx; r[0x1801 + mv * 2] = (uint8_t)(mx >> 8);
       r[0x1880 + mv * 2] = (uint8_t)my; r[0x1881 + mv * 2] = (uint8_t)(my >> 8);
       int cx = mx + (h == 3 ? 0x80 : h == 2 ? -0x80 : 0);        // 8 px along the heading: inside
       int cy = my + (h == 1 ? 0x80 : h == 0 ? -0x80 : 0);
       r[0x0F00 + slot * 2] = 0x80; r[0x1100 + slot * 2] = 0x04; r[0x1B01 + slot * 2] = 0x01;
       r[0x1800 + slot * 2] = (uint8_t)cx; r[0x1801 + slot * 2] = (uint8_t)(cx >> 8);
       r[0x1880 + slot * 2] = (uint8_t)cy; r[0x1881 + slot * 2] = (uint8_t)(cy >> 8);
       if (slot == 0) sZero++;
       if (slot == nb) sPast++;
       int mine = CtVmSolidScan(r, nb, mv * 2, h, NULL, NULL);    // the scan npcSolidTile calls
       if (mine) sBlock++; else sPass++;
       s2->cpu->e = false; s2->cpu->mf = true; s2->cpu->xf = true; s2->cpu->d = false; s2->cpu->i = true;
       s2->cpu->dp = 0x0100; s2->cpu->db = 0x00; s2->cpu->a = 0; s2->cpu->x = 0; s2->cpu->y = 0;
       s2->cpu->waiting = false; s2->cpu->stopped = false; s2->cpu->c = !mine;
       s2->cpu->nmiWanted = s2->cpu->irqWanted = s2->cpu->intWanted = s2->cpu->resetWanted = false;
       s2->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
       r[0x016D] = (uint8_t)(mv * 2);
       s2->cpu->k = 0xC0; s2->cpu->pc = 0x5B95;
       if (CtOracleRunToPC(s2, 0xC0, 0xFFFE, 200000) < 0) { slost++; continue; }
       int romBlk = s2->cpu->c ? 1 : 0;
       if (romBlk == mine) sok++;
       else { sbad++;
         if (sshown++ < 10)
           printf("  sweepsolid SCAN MISMATCH: nobj=%d mover=%d blockerSlot=%d head=%d -> C=%d ROM=%d\n",
                  nb, mv, slot, h, mine, romBlk); }
     }
  printf("sweepsolid: C0/5BBD/5BC8 scan RANGE vs CtVmSolidScan -> %d/%d exact (%d mismatch, %d lost); "
         "%d BLOCK / %d PASS, with %d seeds putting the ONLY blocker at index 0 (never tested) and %d "
         "at index nobj (the one-past probe) -- the two slots the range is about\n",
         sok, sok + sbad, sbad, slost, sBlock, sPass, sZero, sPast);
  if (!sZero || !sPast || !sBlock || !sPass)
    printf("  sweepsolid WARNING: the scan sweep never reached index 0, index nobj, or one verdict\n");
  // Gates, distance box and scan range are all graded above; npcSolidTile calls the same functions.
  printf("sweepsolid: nothing of C0/5B95 is left unported -- gates, distance box and scan range "
         "are all graded against micro-execution above\n");
  if (!nBlock || !nPass)
    printf("  sweepsolid WARNING: one verdict was never produced -- the sweep is blind\n");
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --sweeptouch: the player's touch redirect, C0/5B8D's gate and C0/3154's body, both micro-executed.
// $0154 bit 1 is seeded set so that C0/31B1 (the tail 31AD calls on both non-reject paths, a tile-based
// shove of the touched object; not ported) exits at once through its own `31B1 LDA $54 / BIT #02 /
// BNE ->31BB(RTS)`, as --sweepa88d does with bit 7 for the palette.
int runSweepTouch(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  // ---- Part 1: C0/5B8D, the gate: two instructions, so all 256 latch values are swept ----
  int gOk = 0, gBad = 0;
  for (int v = 0; v < 256; v++) {
    uint8_t* r = s->ram;
    r[0x01EB] = (uint8_t)v;
    int mine = !(v & 0x80);                            // 5B8F BPL ->5B93 SEC ; else 5B91 CLC
    s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
    s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
    s->cpu->waiting = false; s->cpu->stopped = false; s->cpu->c = !mine;   // seed the opposite carry
    s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
    s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
    s->cpu->k = 0xC0; s->cpu->pc = 0x5B8D;
    if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 1000) < 0) { gBad++; continue; }
    if ((s->cpu->c ? 1 : 0) == mine) gOk++; else gBad++;
  }
  // ---- Part 2: C0/3154, the redirect ----
  static const int TGT[3]  = { 0x04, 0x12, 0x16 };
  static const int CUR[6]  = { 0x00, 0x02, 0x03, 0x04, 0x07, 0x0F };   // both sides of `CMP #03`
  static const int GATE[4] = { 0, 1, 2, 3 };   // 0 none, 1 $1C01, 2 $1100 bit7, 3 $1000 bit7 -- one at a time
  static const int IP[3]   = { 0x0000, 0x073F, 0xBEEF };
  int ok = 0, bad = 0, calls = 0, lost = 0, shown = 0;
  int nDo = 0, nSkip = 0;
  for (int t = 0; t < 3; t++)
   for (int c = 0; c < 6; c++)
    for (int g = 0; g < 4; g++)
     for (int ipx = 0; ipx < 3; ipx++) {
       uint8_t* r = s->ram;
       int tgt = TGT[t];
       r[0x01EB] = (uint8_t)tgt;
       r[0x1C00 + tgt] = (uint8_t)CUR[c];
       r[0x1C01 + tgt] = (uint8_t)((GATE[g] == 1) ? 0x01 : 0x00);
       r[0x1100 + tgt] = (uint8_t)((GATE[g] == 2) ? 0x80 : 0x00);
       r[0x1000 + tgt] = (uint8_t)((GATE[g] == 3) ? 0x80 : 0x00);
       r[0x1180 + tgt] = (uint8_t)IP[ipx]; r[0x1181 + tgt] = (uint8_t)(IP[ipx] >> 8);
       r[0x1A80 + tgt] = 0x5A; r[0x1A01 + tgt] = 0x5A; r[0x1001 + tgt] = 0x5A;   // poison
       r[0x0154] |= 0x02;                                // C0/31B1 inert by its own gate
       for (int k = 0; k < 16; k++) {                    // the object's fn-pointer table
         int e = 0x12001 + tgt * 16 + k * 2;
         r[e] = (uint8_t)(0x50 + k); r[e + 1] = (uint8_t)(0x09 + t);
       }
       for (int k = 0; k < 0x400; k++) r[0x10580 + k] = (uint8_t)(k * 5 + 1);
       memcpy(work, r, 0x20000);
       CtVmTouchRedirect(work);
       if (!GATE[g] && CUR[c] >= 3) nDo++; else nSkip++;
       s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
       s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
       s->cpu->waiting = false; s->cpu->stopped = false; s->cpu->c = false;
       s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
       s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
       s->cpu->k = 0xC0; s->cpu->pc = 0x3154;
       if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 200000) < 0) { lost++; continue; }
       calls++;
       int diff = 0, at = -1;
       static const int W[6] = { 0x1180, 0x1181, 0x1C00, 0x1A80, 0x1A01, 0x1001 };
       for (int q = 0; q < 6 && !diff; q++)
         if (work[W[q] + tgt] != r[W[q] + tgt]) { diff = 1; at = W[q] + tgt; }
       for (int k = 0; k < 0x400 && !diff; k++)
         if (work[0x10580 + k] != r[0x10580 + k]) { diff = 1; at = 0x10580 + k; }
       if (!diff) ok++;
       else { bad++;
         if (shown < 10) { shown++;
           printf("  sweeptouch MISMATCH ($%05X): C=%02X RO=%02X   tgt=%02X cur=%02X gate=%d ip=%04X\n",
                  at, work[at], r[at], tgt, CUR[c], GATE[g], IP[ipx]); } }
     }
  printf("sweeptouch: C0/5B8D gate %d/256 + CtVmTouchRedirect vs micro-executed C0/3154 -> %d/%d "
         "byte-exact incl. the whole $7F0580 page (%d mismatch, %d lost)\n", gOk, ok, calls, bad, lost);
  printf("  arms exercised: redirect %d, skipped %d\n", nDo, nSkip);
  if (!nDo || !nSkip || gBad)
    printf("  sweeptouch WARNING: an arm was never exercised, or the gate disagreed\n");
  CtOracleDestroy(s); free(rom);
  return (bad || gBad) ? 1 : 0;
}

// --sweepdoorlist: the opened-door list at $7F:1CC8 (disasm/notes/field_door_list.md) micro-executed against the port:
//   (1) C0/28E1 (the re-apply, C0/286C's first JSR) vs CtWramDoorListApply, over a junk map span and lists of 0..16
//       entries whose cells hold the five closed door ids (or anything), compared over the whole 128 KB;
//   (2) C0/28C0 (the append) vs CtWramDoorListAppend: empty, partial and full lists, a tile already listed or not, a
//       "tile" with bit 15 set, compared over the whole 128 KB;
//   (3) the door request, C0/0C76 with $0117 = $10 -> C0/0D45 -> JSR C0/28C0 -> the handler dispatch (C0/0D4C .. 149D),
//       vs CtWramDoorListAppend + CtWramDoorOpen, compared on the list and the whole map span $7E:3000..$7F:2FFF
//       (the handlers' other writes -- the VRAM queue $09D0, $015F, the camera scratch, the SFX mailbox -- are not
//       the map's). Rows 0 and 1 are seeded so a block's upper rows wrap X into bank $7F; the E6 handler's 16-bit INC
//       at (r-1,c) is seeded with $FF so it carries into (r-1,c+1).
// Entry: M 8-bit, X 16-bit, D = $0100 (C0/28C0's `CMP $5B` is $015B), DB = $00, a JSR from C0/FFFD. $1E05 bit 7 clear,
// so C0/1B90's JSL C7:0004 skips the sound driver.
int runSweepDoorList(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  uint8_t* r = s->ram;
  uint32_t rng = 0x2935C0DE;
  // The pinned MSVC inputs used the second draw for both NEXT() operands.
  // Sequence those draws explicitly below so every compiler uses the same corpus.
  #define NEXT() (rng = rng * 1103515245u + 12345u, (int)((rng >> 16) & 0xFF))
  static const uint8_t IDS[5] = { 0xE6, 0xEC, 0xEE, 0xFA, 0xFC };
  int ok[3] = { 0 }, bad[3] = { 0 }, lost[3] = { 0 }, shown = 0;
  int armSeen[5] = { 0 }, walked = 0, fullLists = 0, appended = 0, dups = 0, fulls = 0, negs = 0;
  int hSeen[6] = { 0 }, carries = 0, wraps = 0;
  for (int part = 0; part < 3; part++) {
    int cases = part == 1 ? 2000 : 3000;
    for (int c = 0; c < cases; c++) {
      for (int i = 0x3000; i < 0x13000; i++) r[i] = (uint8_t)NEXT();       // the map span, junk (the list is inside it)
      int n = NEXT() % 17;                                                  // live entries
      if (part == 0 && (c & 7) == 0) n = 16;
      int idx[16];
      for (int k = 0; k < 16; k++) {
        int row = NEXT() & 0x3F, col = NEXT() & 0x3F;
        if (NEXT() < 32) row = NEXT() & 1;                                  // the top rows: the block wraps into $7F
        if (NEXT() < 16) {
          NEXT(); int byte = NEXT();
          idx[k] = ((byte << 8) | byte) & 0x7FFF;
        } else idx[k] = (row << 8) | col;
        int w = idx[k];
        if (k >= n) {
          NEXT(); int byte = NEXT();
          w = (byte << 8) | byte;
          if (k == n) w |= 0x8000;
        }
        r[0x11CC8 + k * 2] = (uint8_t)w; r[0x11CC9 + k * 2] = (uint8_t)(w >> 8);
      }
      int tile = 0;
      if (part == 0) {
        for (int k = 0; k < n; k++) if (NEXT() < 214) r[0x3000 + idx[k]] = IDS[NEXT() % 5];
        for (int k = 0; k < n; k++) { walked++; for (int a = 0; a < 5; a++) if (r[0x3000 + idx[k]] == IDS[a]) armSeen[a]++; }
        if (n == 16) fullLists++;
      } else {
        int row = NEXT() & 0x3F, col = NEXT() & 0x3F;
        if (NEXT() < 48) row = NEXT() & 1;
        tile = (row << 8) | col;
        if (part == 1) {
          int pick = NEXT() % 4;
          if (pick == 0 && n > 0) tile = idx[NEXT() % n];                   // already listed
          else if (pick == 1) { NEXT(); int byte = NEXT(); tile = (byte << 8) | byte; } // bit 15 too
        } else {
          int id = NEXT() < 214 ? IDS[NEXT() % 5] : NEXT();
          r[0x3000 + tile] = (uint8_t)id;
          if (id == 0xE6 && (NEXT() & 1)) { r[0x3000 + ((tile - 0x100) & 0xFFFF)] = 0xFF; carries++; }
          int h = 5; for (int a = 0; a < 5; a++) if (id == IDS[a]) h = a;
          hSeen[h]++;
          if (h < 5 && row < (h >= 3 ? 2 : 1)) wraps++;
          r[0x0117] = 0x10; r[0x0118] = 0x00; r[0x1E05] = 0x00;
        }
        r[0x015B] = (uint8_t)tile; r[0x015C] = (uint8_t)(tile >> 8);
      }
      memcpy(work, r, 0x20000);
      if (part == 0) CtWramDoorListApply((CtWram*)work);
      else {
        CtWramDoorListAppend((CtWram*)work, tile);
        if (part == 2) CtWramDoorOpen((CtWram*)work, tile);
      }
      static const uint16_t ENTRY[3] = { 0x28E1, 0x28C0, 0x0C76 };
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      work[0x01FE] = 0xFD; work[0x01FF] = 0xFF;
      s->cpu->k = 0xC0; s->cpu->pc = ENTRY[part];
      if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 400000) < 0) { lost[part]++; continue; }
      int lo = part == 2 ? 0x3000 : 0, hi = part == 2 ? 0x13000 : 0x20000, diff = -1;
      for (int q = lo; q < hi && diff < 0; q++)
        if ((q < 0x01F4 || q >= 0x0200) && work[q] != r[q]) diff = q;
      if (part == 1) {                                                      // which of the routine's three exits
        int was = 0; for (int k = 0; k < n; k++) if (idx[k] == tile) was = 1;
        if (tile & 0x8000) negs++;
        if (was) dups++; else if (n == 16) fulls++; else appended++;
      }
      if (diff < 0) ok[part]++;
      else { bad[part]++;
        if (shown++ < 10) printf("  sweepdoorlist part %d case %d tile %04X n=%d: first diff $%05X rom=%02X port=%02X\n",
                                 part, c, tile, n, diff, r[diff], work[diff]); }
    }
  }
  #undef NEXT
  printf("sweepdoorlist: C0/28E1 vs CtWramDoorListApply -> %d/3000 byte-exact over the whole 128KB (%d mismatched, %d lost); "
         "C0/28C0 vs CtWramDoorListAppend -> %d/2000 (%d, %d); C0/0C76 door request vs CtWramDoorListAppend + CtWramDoorOpen "
         "-> %d/3000 on the list and the map span $7E:3000-$7F:2FFF (%d, %d)\n",
         ok[0], bad[0], lost[0], ok[1], bad[1], lost[1], ok[2], bad[2], lost[2]);
  printf("  liveness: re-apply arms E6/EC/EE/FA/FC %d/%d/%d/%d/%d over %d entries walked, %d full lists; append new %d / "
         "already listed %d / list full %d / bit-15 tiles %d; handlers E6/EC/EE/FA/FC %d/%d/%d/%d/%d, not a door %d, "
         "E6 carries %d, blocks reaching above row 0 %d\n",
         armSeen[0], armSeen[1], armSeen[2], armSeen[3], armSeen[4], walked, fullLists, appended, dups, fulls, negs,
         hSeen[0], hSeen[1], hSeen[2], hSeen[3], hSeen[4], hSeen[5], carries, wraps);
  CtOracleDestroy(s); free(rom);
  return (bad[0] || bad[1] || bad[2] || lost[0] || lost[1] || lost[2]) ? 1 : 0;
}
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
      r[0x01EB] = (uint8_t)tx; r[0x01EC] = 0x00;              // the latched target
      r[0x1C00 + tx] = (uint8_t)CUR[c];
      r[0x1C01 + tx] = (uint8_t)G1C01[g];
      r[0x1100 + tx] = (uint8_t)G1100[g];
      r[0x1000 + tx] = (uint8_t)G1000[g];
      r[0x1180 + tx] = 0x37; r[0x1181 + tx] = 0x13;           // a distinct current IP
      r[0x1A80 + tx] = 0x5A; r[0x1A01 + tx] = 0x5A; r[0x1001 + tx] = 0x5A;   // poison: the three STZs
      for (int k = 0; k < 16; k++) {                          // the object's 16-entry fn table
        int e = 0x12001 + tx * 16 + k * 2;                    // $7F2001 + obj*32 + k*2
        r[e] = (uint8_t)(0x40 + k); r[e + 1] = (uint8_t)(0x0A + t);
      }
      for (int k = 0; k < 0x800; k++) r[0x10580 + k] = (uint8_t)(k * 7 + 3);  // the return-stack page
      r[0x0154] |= 0x02;                                     // C0/31B1 inert by its own gate -- seeded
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
       // ---- the script: the opcode plus four operand bytes, so even 0x4A's five-byte form is fed
       r[0x12001 + IP] = (uint8_t)OPS[oi].op;
       r[0x12001 + IP + 1] = (uint8_t)oper;
       r[0x12001 + IP + 2] = 0x7E;                 // op 0x4A pointer MID -> bank $7E when used
       r[0x12001 + IP + 3] = 0x7E;                 // op 0x4A pointer bank
       r[0x12001 + IP + 4] = (uint8_t)(0xA0 + sv); // op 0x4A value
       // ---- per-object state the arms select on
       r[0x016D] = (uint8_t)idx; r[0x016E] = 0x00;
       // $7F2000 is the object count: C0/5B95 scans candidates from (it * 2) downwards, so every opcode
       // that reaches the actor collision depends on it. Seeded here for every case, so a value set in one
       // opcode's block cannot leak into the next.
       r[0x12000] = 0x08;
       r[0x10B01 + idx] = (uint8_t)st;             // op 0xAB's arm selector
       // ops 0xBA/0xBC/0xBD compare this counter against $08/$10/$20, so it must reach values below,
       // equal to and above those limits, or two of their three arms never run.
       r[0x10A01 + idx] = (uint8_t)(sv == 0 ? 0x00 : sv == 1 ? 0x08 : sv == 2 ? 0x10 :
                                    sv == 3 ? 0x20 : 0x40);   // op 0xAD's counter
       r[0x1C00 + idx] = (uint8_t)st;              // op 0x00's priority
       r[0x1781 + idx] = 0x02;                     // op 0xAB's "same id?" comparand
       r[0x1780 + idx] = (uint8_t)(sv & 1);        // op 0xAB's conditional-$1680 gate
       r[0x1680 + idx] = (uint8_t)(sv == 2 ? 0xFF : 0x30);
       r[0x1681 + idx] = 0x5A; r[0x1601 + idx] = 0x5A;          // poison
       r[0x1000 + idx] = (uint8_t)(0x80 | sv);     // op 0x87's bit-7 carry-over
       // ops 0x0B/0x0C read-modify-write $1000 at the operand's object, and 0x0B's carry turns on whether
       // that target is self, which the grid reaches because OPER carries 0x02 and IDX is 0x02. Seed the
       // operand's slot on both sides of bit 7 so the OR and the AND are each observable.
       r[0x1000 + oper] = (uint8_t)((sv & 1) ? 0x80 : 0x00);
       r[0x1C01 + idx] = 0x5A;                     // ops 0x08/0x09 write it
       r[0x1001 + idx] = 0x5A; r[0x1A00 + idx] = 0x5A;
       r[0x01D0] = 0x5A; r[0x01D1] = 0x5A; r[0x01D2] = 0x5A; r[0x01D9] = 0x5A;
       r[0x011F] = 0x5A; r[0x10000] = 0x5A;
       // op 0x00's $7F0580 ladder: one non-zero slot above the seeded priority, so both its paths run
       for (int k = 0; k < 0x400; k++) r[0x10580 + k] = 0x00;
       r[0x10580 + ((6 * 0x80 + idx) & 0xFFFF)]     = 0x3F;
       r[0x10580 + ((6 * 0x80 + idx + 1) & 0xFFFF)] = 0x07;      // slot[6] = $073F
       // ---- state the handlers below branch on, driven off the ov/sv grid so that every arm is
       // reached rather than merely compiled.
       r[0x0F80 + idx] = (uint8_t)((sv & 1) ? 0x80 : 0x00);      // op 0x8B's priority-block gate (bit 7)
       // op 0x8B indexes the collision planes by the word $01D9|$01DA<<8, and its two operands are the
       // script bytes at IP+1 and IP+2, so seed the cell it will land on, with bit 6 set in one plane and
       // clear in the other, swapped by sv, so both 0x20 and 0x30 come out.
       { int t8b = (oper | (0x7E << 8)) & 0xFFFF;
         r[0x7000 + t8b] = (uint8_t)((sv & 1) ? 0x40 : 0x00);
         r[0x7040 + t8b] = (uint8_t)((sv & 2) ? 0x40 : 0x00); }
       // op 0x8E writes $0F80 unconditionally and $0F01/$1601 on both arms; all three are poisoned so the
       // writes are graded. Its bit-7 arm indexes the tile planes by the object's current tile
       // ($1801|$1881<<8), a different cell from the one op 0x8B computes from its operands, so that one is
       // seeded too, with bit 6 set in one plane and clear in the other so both $30 and $20 come out.
       r[0x0F01 + idx] = 0x5A;
       r[0x1C80 + idx] = 0x5A; r[0x1301 + idx] = 0x5A; r[0x1A81 + idx] = 0x5A;
       // ---- the two conditional branches need a usable mode byte. The shared operand at IP+3 is $7E (op
       // 0x4A's pointer bank), and C0/6467 is a 16-entry table, so $7E would send every case off the end.
       // Modes 0..15 are driven off the grid. Bit 7 is set on half of them for op 0x16 only, where it is
       // not part of the mode but selects the $7F0100 page and is masked away; op 0x12 uses the byte raw,
       // so bit 7 there would only make the mode off-table.
       if (OPS[oi].op == 0x12) r[0x12001 + IP + 3] = (uint8_t)((sv * 3 + ov) & 0x0F);
       if (OPS[oi].op == 0x16)
         r[0x12001 + IP + 3] = (uint8_t)(((sv * 3 + ov) & 0x0F) | ((ov & 1) ? 0x80 : 0x00));
       // the compared operands: the local array C0/62ED reads at $7F0200 + var*2 and the global byte
       // C0/6410/6427 reads at $7F0000 + index (+$100 on the bit-7 arm).
       // Note: one seed is $FF on purpose. Op 0x72 is a 16-bit `INC`, whose high byte changes only when
       // the low byte carries, so $FF is the only input that tells a 16-bit increment from an 8-bit one.
       r[0x10200 + ((oper * 2) & 0xFFFF)] = (uint8_t)(sv == 4 ? 0xFF : 0xA0 + sv);
       // ops 0x72 and 0x76 are 16-bit writers of this array, so the byte above the variable is an output
       // too. It is poisoned, or a port that made them 8-bit would compare equal here.
       r[0x10200 + ((oper * 2 + 1) & 0xFFFF)] = 0x5A;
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
         r[0x10B00 + idx] = 0x5A;                             // $7F0B00,X, the anim drain's phase
         // C0/ACFD's and C0/ABA2's direct-page staging. $01DA and $01DC are left out on purpose: the
         // 16-bit predicate modes read them (see the note above).
         static const int DPO[] = { 0x01DB, 0x01DE, 0x01DF, 0x01E0, 0x01E1, 0x01E2, 0x01E3, 0x01E4,
                                    0x01E5, 0x01E9, 0x01EA, 0x01EF, 0x01F0, 0x01F1, 0x01F2, 0x01F3 };
         for (int k = 0; k < (int)(sizeof(DPO)/sizeof(DPO[0])); k++) r[DPO[k]] = 0x5A; }
       { int c8e = (r[0x1801 + idx] | (r[0x1881 + idx] << 8)) & 0xFFFF;
         r[0x7000 + c8e] = (uint8_t)((sv & 1) ? 0x40 : 0x00);
         r[0x7040 + c8e] = (uint8_t)((sv & 2) ? 0x40 : 0x00); }
       // Note: $1A80 and $1780 must not share a driver: the move opcodes' done arm needs $1A80 != 0 and
       // moveArriveAnim (C0/5690) returns at once when $1780 != 0, so correlated seeds would never run the
       // arrival animation.
       // ---- op 0xFF's portable half (subcmd $90..$9F minus the two blocked ones).
       if (OPS[oi].op == 0xFF) {
         // Note: never seed a subcmd below $90, nor $96 / $9F. Below $90 the ROM resets the stack pointer
         // (`3FD6 LDX #06FF / TXS`) and leaves through `JSL $FD:FFF7` or a `JML`, so the oracle runs away
         // and corrupts its RAM for every later case; $96 leaves via `JML $FD:C000` and $9F via `JSL
         // $C2:8004`. $A0-$A3 are the ROM's invalid-opcode panic. All of those trap in the port.
         // The subcmd and the state must not share an axis: the subcmd comes from the remainder of ov*5+sv
         // over the 14 portable values, the state from the quotient plus ii (which op 0xFF never reads;
         // $016D is untouched here), so every subcmd meets all four phases.
         { static const uint8_t SUBS[14] = { 0x90, 0x91, 0x92, 0x93, 0x94, 0x95, 0x97, 0x98,
                                             0x99, 0x9A, 0x9B, 0x9C, 0x9D, 0x9E };
           int k = ov * 5 + sv, ph = ((k / 14) * 2 + ii) % 4;
           int sc = SUBS[k % 14];
           r[0x12001 + IP + 1] = (uint8_t)sc;
           // phase 0 = start, 1 = the finish state, 2 = start-but-busy, 3 = somebody else's mode.
           // op 0x9E finishes on $0D where 0x92..0x95 finish on $03.
           r[0x0139] = (uint8_t)(ph == 0 ? 0x00
                               : ph == 1 ? (sc == 0x9E ? 0x0D : 0x03)
                               : ph == 2 ? 0x00 : 0x07);
           r[0x0350] = (uint8_t)(ph == 2 ? 0x01 : 0x00); }
         r[0x12001 + IP + 2] = (uint8_t)(0x21 + ov * 7);   // the three operands $90/$97 consume
         r[0x12001 + IP + 3] = (uint8_t)(0x54 - ov * 3);
         r[0x12001 + IP + 4] = (uint8_t)(0x8A + ov * 5);
         // Note: the low bits must be non-zero on every row. TRB clears bit 7 and leaves the rest, a store
         // of 0 clears everything, and with $0128 = $80 exactly the two agree. Keyed to sv, never zero.
         r[0x0128] = (uint8_t)(0x80 | (0x15 + sv * 3));    // TRB $28 clears bit 7 -- seed it set
         r[0x0154] = (uint8_t)(0x02 | (ov * 9));           // ...and TRB $54 clears bit 1
         r[0x0119] = (uint8_t)(0x40 + ov);                 // the brightness the short finish zeroes
         r[0x013A] = 0x5A; r[0x013B] = 0x5A; r[0x013C] = 0x5A; r[0x013D] = 0x5A;
         r[0x01DF] = 0x5A; r[0x0351] = 0x5A; r[0x0352] = 0x5A; r[0x0353] = 0x5A; r[0x0354] = 0x5A;
         r[0x0BD9] = 0x5A; r[0x0BDA] = 0x5A; r[0x0BDB] = 0x5A;
         r[0x0BDC] = 0x5A;   // poisoned and never written: the ROM skips it between
         r[0x0BDD] = 0x5A;   //   $0BDB and $0BDD, so a port that clears the whole run is caught
         r[0x11522] = 0x5A; r[0x11523] = 0x5A;
       }
       // ---- op 0xE4 copies a tile rectangle, up to eight planes per call.
       if (OPS[oi].op == 0xE4) {
         // Note: the mask must reach all eight bits and combinations of them. C0/AF4E's tests are
         // cumulative, not exclusive (one opcode can block-move six planes and then merge two single bits),
         // so single-bit masks would miss an arm running in the wrong order or a base applied to the wrong
         // plane. These are shapes the scripts use plus the all-bits and empty cases. $3F runs all six block
         // moves and neither merge, so C0/B096's own spills to $01DF-$01E2 are not overwritten by the
         // bit-6/bit-7 blocks before the compare.
         { static const uint8_t MASK[6] = { 0x00, 0x3F, 0x41, 0x79, 0x82, 0xFF };
           r[0x12001 + IP + 7] = MASK[ov]; }
         // A small rect near the plane origin: width/height are (x2-x1) and (y2-y1) as separate 8-bit
         // subtractions, so the two halves of each pair are independent coordinates.
         // Note: one row must overflow 256 columns. C0/B096 advances a row by arithmetic (back up width+1,
         // add $100) while the merge blocks mask ($FF00, then OR the saved column); they differ only when
         // x1 + width + 1 crosses $100. sv 4 is that row.
         { static const uint8_t X1[5] = { 0x02, 0x00, 0x05, 0x01, 0xF0 };
           static const uint8_t Y1[5] = { 0x01, 0x00, 0x02, 0x04, 0x01 };
           static const uint8_t W[5]  = { 0x03, 0x00, 0x02, 0x05, 0x20 };   // x2 = x1 + W
           static const uint8_t H[5]  = { 0x02, 0x00, 0x04, 0x01, 0x03 };   // y2 = y1 + H
           r[0x12001 + IP + 1] = X1[sv];
           r[0x12001 + IP + 2] = Y1[sv];
           r[0x12001 + IP + 3] = (uint8_t)(X1[sv] + W[sv]);
           r[0x12001 + IP + 4] = (uint8_t)(Y1[sv] + H[sv]);
           // The destination is offset from the source in both axes, so a row-advance error that lands
           // one row off does not still copy the right bytes.
           r[0x12001 + IP + 5] = (uint8_t)(X1[sv] + 0x10);
           r[0x12001 + IP + 6] = (uint8_t)(Y1[sv] + 0x08); }
         // The six plane windows the bases name ($3000/$3040/$3080/$30C0/$7000/$7040), filled with a
         // pattern that varies per byte so a wrong base or a wrong row stride shows up, and whose bit 0 and
         // bit 1 vary independently for the two merge arms.
         for (int k = 0; k < 0x1400; k++)
           r[0x3000 + k] = (uint8_t)((k * 7 + (k >> 5) + ov * 13) & 0xFF);
         for (int k = 0; k < 0x0800; k++)
           r[0x7000 + k] = (uint8_t)((k * 5 + (k >> 4) + sv * 11) & 0xFF);
         r[0x013E] = 0x5A; r[0x013F] = 0x5A; r[0x0140] = 0x5A; r[0x0141] = 0x5A;
         r[0x0142] = 0x5A; r[0x0143] = 0x5A; r[0x0144] = 0x5A; r[0x0145] = 0x5A;
         r[0x01DB] = 0x5A; r[0x01DC] = 0x5A; r[0x01DD] = 0x5A; r[0x01DE] = 0x5A;
         r[0x01DF] = 0x5A; r[0x01E0] = 0x5A; r[0x01E1] = 0x5A; r[0x01E2] = 0x5A;
         r[0x01E3] = 0x5A; r[0x01E4] = 0x5A; r[0x01F0] = 0x5A; r[0x01F1] = 0x5A;
         r[0x01C7] = 0x5A; r[0x01C8] = 0x5A; r[0x01D9] = 0x5A;
         r[0x0117] = (uint8_t)(0x05 + ov);   // 0xE4 must not touch it; 0xE5 sets bit 5
       }
       // ---- the mover neighbourhood. All eight park on their own opcode and only one arm of each
       // consumes the bytes, so the grid has to reach every arm through per-object state.
       if (OPS[oi].op == 0x97 || OPS[oi].op == 0xA1 || OPS[oi].op == 0x9D ||
           OPS[oi].op == 0x9E || OPS[oi].op == 0x9F || OPS[oi].op == 0x98 ||
           OPS[oi].op == 0x99 || OPS[oi].op == 0x8F ||
           OPS[oi].op == 0x94 || OPS[oi].op == 0x95 ||
           OPS[oi].op == 0xB5 || OPS[oi].op == 0xB6) {
         // Note: $1A01 and $1A80 must not share a driver: the legged members split on both, and the three
         // exits (busy-park / leg-drain / start) need all three combinations.
         r[0x1A01 + idx] = (uint8_t)((sv == 0) ? 0x07 : 0x00);
         r[0x1A80 + idx] = (uint8_t)((sv == 0 || sv == 1) ? 0x03 : 0x00);
         // $1C81 bit 0 gates C0/305D (0x97/0xA1) and bit 1 gates C0/30B3 (0x9E/0x9F/0x98/0x99);
         // op 0x8F tests neither.
         r[0x1C81 + idx] = (uint8_t)((ov & 1) ? 0x03 : 0x00);
         r[0x1000 + idx] = (uint8_t)(0x04 + ov);
         r[0x12001 + IP + 1] = (uint8_t)((OPS[oi].op == 0x9F || OPS[oi].op == 0x99 ||
                                          OPS[oi].op == 0x8F || OPS[oi].op == 0x95 ||
                                          OPS[oi].op == 0xB6) ? ((ov % 3) * 2) : (0x06 + (ov % 3) * 2));
         r[0x12001 + IP + 2] = (uint8_t)(0x03 + ov);            // the legged pair's duration
         // Only the objects this family can name are touched: the sweep carries one RAM image from case to
         // case, so wider writes would leak into the next opcode. The three slots resolve to objects 6, $0A
         // and $0E and the raw form names 6, 8 and $0A, so this set covers every target either mode produces.
         { r[0x0197] = 0x06; r[0x0199] = 0x0A; r[0x019B] = 0x0E;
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
             r[0x1100 + k] = (uint8_t)(((q + sv) % 4 == 0) ? 0x80 : 0x02);
             r[0x1800 + k] = (uint8_t)(k * 3);  r[0x1801 + k] = TX[(q + ov) % 6];
             r[0x1880 + k] = (uint8_t)(k * 5);  r[0x1881 + k] = TY[(q + sv) % 6];
             r[0x1680 + k] = 0x30; r[0x1681 + k] = 0x5A; r[0x1601 + k] = 0x5A;
             r[0x1780 + k] = (uint8_t)(((q + ov) & 3) ? 0x00 : 0x01);
           } }
         // Note: C0/5B95's own inputs must be seeded, not inherited. Every step arm calls it, and it scans
         // candidates from $7F2000*2 downwards testing $0F00 / $1100 bit 7 / not-self / $1B01 bit 0,
         // spilling the winner to $01E9; left to leftovers, the arm it reaches would depend on the previous
         // opcode.
         r[0x1C80 + idx] = (uint8_t)((sv & 1) ? 0x02 : 0x00);   // 5BA3 gate: bit 1 arms the scan
         for (int k = 0; k <= 0x10; k += 2) {
           r[0x0F00 + k] = (uint8_t)(((k >> 1) + ov) % 3 ? 0x01 : 0x00);   // active
           r[0x1B01 + k] = (uint8_t)(((k >> 1) + sv) % 3 ? 0x01 : 0x00);   // solid
           // ...with positions near self: C0/5B95 reports blocked only when a candidate's box overlaps, so
           // candidates parked wherever the previous case left them make the +$30 heading nudge unreachable.
           if (k != 0x06 && k != 0x08 && k != 0x0A && k != 0x0E) {
             r[0x1800 + k] = (uint8_t)(0x08 + ((k * 3 + ov) & 0x1F));
             r[0x1801 + k] = (uint8_t)(0x14 + ((k >> 2) & 1));
             r[0x1880 + k] = (uint8_t)(0x08 + ((k * 5 + sv) & 0x1F));
             r[0x1881 + k] = 0x1A;
           }
           if (k != 0x06 && k != 0x08 && k != 0x0A && k != 0x0E)
             r[0x1100 + k] = (uint8_t)(((k >> 1) + sv) % 5 == 0 ? 0x80 : 0x02);
         }
         r[0x0F00 + idx] = 0x01;                                // 5B99: an inactive mover exits early
         r[0x1780 + idx] = (uint8_t)((ov & 2) ? 0x01 : 0x00);   // moveArriveAnim's own gate, on self
         r[0x1680 + idx] = 0x30; r[0x1681 + idx] = 0x5A; r[0x1601 + idx] = 0x5A;
         // Self's tile, with a varying sub-tile half so C0/30B3's $FFF0 masking is exercised: it compares
         // the 16-bit positions masked to $FFF0, so with multiples of $10 in the low byte the mask would be
         // a no-op. The $08 offset makes it bite.
         r[0x1800 + idx] = (uint8_t)(0x08 + ov * 0x20); r[0x1801 + idx] = 0x14;
         r[0x1880 + idx] = (uint8_t)(0x08 + sv * 0x30); r[0x1881 + idx] = 0x1A;
         // One target is aligned with self: C0/30B3 compares the positions masked to $FFF0, and its CLC exit
         // (aligned, caller completes) needs both axes equal; that row grades its $1900/$1980 pre-clear, its
         // return value and its mask. Object $0A is a target of both the raw form (0x9E/0x98) and the slot
         // form (0x9F/0x99). Y matches on half the rows only, so the Y-adjust path stays reachable too.
         r[0x1800 + 0x0A] = r[0x1800 + idx]; r[0x1801 + 0x0A] = r[0x1801 + idx];
         r[0x1880 + 0x0A] = (uint8_t)((sv & 1) ? r[0x1880 + idx] : (r[0x1880 + idx] + 0x20));
         r[0x1881 + 0x0A] = r[0x1881 + idx];
         r[0x1100 + 0x0A] = 0x02;                               // and it must be active to be used
         // ...and one target with X misaligned but Y already equal: C0/30B3's third exit (tx != sx, then
         // ty == sy) sets $1900 and returns 1 without touching $1980, which keeps its pre-cleared value.
         // Object $06 is a target of both addressing forms (raw ov%3==0, and slot 0 -> $0197 = $06).
         r[0x1800 + 0x06] = (uint8_t)(r[0x1800 + idx] + 0x20);   // masked X differs
         r[0x1801 + 0x06] = r[0x1801 + idx];                     // ...but the tile is adjacent
         r[0x1880 + 0x06] = r[0x1880 + idx];                     // masked Y equal
         r[0x1881 + 0x06] = r[0x1881 + idx];
         r[0x1100 + 0x06] = 0x02;
         // op 0x8F's camera box, on the same halved bytes op 0x28 uses.
         { static const uint8_t CX[5] = { 0x20, 0x22, 0x24, 0x0C, 0x3C };
           r[0x1D0A] = CX[sv]; r[0x1D0B] = 0x5B;
           r[0x1D0E] = CX[(sv + 2) % 5]; r[0x1D0F] = 0x5B; }
         r[0x1900 + idx] = 0x5A; r[0x1980 + idx] = 0x5A;
         // Note: $1600 must hold a legal facing (0..3), not poison. C0/5B95 reads it at 5BA9 and does "ASL
         // A / STA $D9" with no mask, then 5BE4 "LDX $D9" / 5BE6 "JSR ($5BF2,X)" dispatches through it; a $5A
         // would index past the four-entry table and the oracle would run away, corrupting its RAM for every
         // later case. Ops 0xA1/0x9E/0x9F never write $1600, so they run 5B95 against whatever is here.
         r[0x1600 + idx] = (uint8_t)(ov & 3);
         r[0x01E3] = 0x5A; r[0x01E4] = 0x5A;   // ops 0xB5/0xB6's `STY $E3`, 16-bit
         r[0x01E9] = 0x5A; r[0x01EA] = 0x5A; r[0x01DB] = 0x5A; r[0x01DD] = 0x5A;
         r[0x01F2] = 0x5A; r[0x01F3] = 0x5A;
       }
       if (OPS[oi].op == 0x97 || OPS[oi].op == 0xA1 || OPS[oi].op == 0x9D) {
         // op 0x97 reads both targets through the scene-var array, so the array must hold tile values that
         // straddle the object's own tile; otherwise every case is "arrived" or none is, and the four-way
         // arm split collapses.
         for (int k = 0; k < 0x200; k++)
           r[0x10200 + k] = (uint8_t)((k & 1) ? 0x5A : (0x1C + ((k + ov) & 0x0F)));
         r[0x12001 + IP + 1] = (uint8_t)(0x02 + ov * 2);
         r[0x12001 + IP + 2] = (uint8_t)(0x03 + ov * 2);
       }
       if (OPS[oi].op == 0x92 || OPS[oi].op == 0x96 || OPS[oi].op == 0x97 || OPS[oi].op == 0x9C)
         r[0x1780 + idx] = (uint8_t)(ov & 1);
       r[0x1A80 + idx] = (uint8_t)(sv & 1);                      // op 0x92's in-progress flag
       r[0x1A01 + idx] = (uint8_t)(ov & 1);                      // ...and the mover ticket it tests
       r[0x1C81 + idx] = (uint8_t)(sv & 1);                      // op 0x96's snap-to-centre opt-in
       // ...and bit 1 back on for the mover family, after the generic line above (which runs later in this
       // function than their own block and clears it). Bit 0 gates C0/305D and bit 1 gates C0/30B3; without
       // bit 1 C0/30B3 is never called.
       if (OPS[oi].op == 0x9E || OPS[oi].op == 0x9F || OPS[oi].op == 0x98 || OPS[oi].op == 0x99 ||
           OPS[oi].op == 0x94 || OPS[oi].op == 0x95 || OPS[oi].op == 0xB5 || OPS[oi].op == 0xB6) {
         r[0x1C81 + idx] = (uint8_t)((ov & 1) ? 0x02 : 0x00);
         // ...and restore the two head flags the generic lines above also clobber. `$1A01 = ov & 1` would
         // make the ticket busy exactly when the $1C81 bit-1 gate (also `ov & 1`) is set, and a busy ticket
         // parks at the head before the gate is reached, so C0/30B3 would be unreachable for the six
         // non-legged callers. The ticket is driven from sv so the two are independent.
         r[0x1A01 + idx] = (uint8_t)((sv == 0) ? 0x07 : 0x00);
         r[0x1A80 + idx] = (uint8_t)((sv == 0 || sv == 1) ? 0x03 : 0x00);
       }
       r[0x01C7] = 0x5A; r[0x01C8] = 0x5A;                       // poison the STY $C7 IP spill
       r[0x01EE] = 0x5A; r[0x01DA] = 0x5A;                       // ...and the heading / tile-Y scratch
       // ...and only then the two high bytes the 16-bit predicate modes read. This must come after the
       // $01DA poison above, which would otherwise reset it (see the $01DA / $01DC note above).
       r[0x01DA] = 0x01; r[0x01DC] = 0x02;
       // ---- op 0xBB's four arms. $012D is a required precondition, not a selector: C0/3572's BNE
       // continues when it is non-zero, and falling through (== 0) runs the ROM's panic handler, which
       // never returns (`3570 3572 3574 3577 2E1E ...`). $0129 (a request already in flight) and
       // $7F0A00+idx (ours completed) pick between park / issue / consume.
       r[0x012D] = 0x01;
       // op 0xB8 writes $012B/$012C/$012D, so they must be poisoned for it even though op 0xBB needs $012D
       // non-zero as an input. Both hold: 0xB8 runs before anything reads them.
       if (OPS[oi].op == 0xB8) { r[0x012B] = 0x5A; r[0x012C] = 0x5A; r[0x012D] = 0x5A; }
       // ops 0x48/0x49 read through a script-supplied 24-bit pointer; the shared operands make
       // it $7E7E?? which is real WRAM in the flat image, so seed a recognisable pair there.
       if (OPS[oi].op == 0x48 || OPS[oi].op == 0x49) {
         r[0x01CD] = 0x5A; r[0x01CE] = 0x5A; r[0x01CF] = 0x5A;
         r[0x7E00 + (sv & 7)] = (uint8_t)(0xC3 + sv); r[0x7E01 + (sv & 7)] = (uint8_t)(0xD4 + sv);
       }
       r[0x0129] = (uint8_t)((sv == 1) ? 0x01 : 0x00);
       r[0x10A00 + idx] = (uint8_t)((sv == 2) ? 0x01 : 0x00);
       r[0x012A] = 0x5A; r[0x012E] = 0x5A; r[0x0132] = 0x5A; r[0x0130] = 0x5A;   // $0130 poisoned: the 3 variants differ only in what they store there
       r[0x0154] = (uint8_t)(0x20 | (sv & 1));   // TRB must clear bit 5 and leave the rest alone
       r[0x1100 + oper] = 0x5A; r[0x1A81 + oper] = 0x5A;         // ops 0x0A/0x7C/0x7D write the operand's object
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
       r[0x0118] = (uint8_t)((sv & 1) ? 0x02 : 0x00);   // 0xF2 parks on bit 1, 0xF3 on bit 3
       r[0x0119] = 0x5A; r[0x011B] = 0x5A; r[0x011C] = 0x5A; r[0x011D] = 0x5A;
       // ---- op 0x8D's outputs are poisoned (OUT1 above): this sweep reuses one RAM image across all
       // cases, so the previous case's oracle run leaves $7E in $1801, and a port that dropped the high
       // half of the 16-bit `4C31 STA $1800,X` would compare equal to it.
       // ---- op 0x80's world. Its arm is chosen by party membership ($7E2980-2982) and, for the two
       // follower slots, by whether a leader exists, state nothing else here touches; unseeded, every
       // case would take the not-in-party arm.
       if (OPS[oi].op == 0x80 || OPS[oi].op == 0x57 || OPS[oi].op == 0x5C || OPS[oi].op == 0x62 ||
           OPS[oi].op == 0x68 || OPS[oi].op == 0x6A || OPS[oi].op == 0x6C || OPS[oi].op == 0x6D) {
         // The seven immediates carry their PC id in the opcode, so the party array has to be keyed on
         // that id rather than on the script operand op 0x80 reads.
         int pcid = OPS[oi].op == 0x80 ? oper :
                    OPS[oi].op == 0x57 ? 0 : OPS[oi].op == 0x5C ? 1 : OPS[oi].op == 0x62 ? 2 :
                    OPS[oi].op == 0x6A ? 3 : OPS[oi].op == 0x68 ? 4 : OPS[oi].op == 0x6C ? 5 : 6;
         r[0x2980] = 0xE0; r[0x2981] = 0xE1; r[0x2982] = 0xE2;   // ids no OPER value can equal
         if (sv == 1) r[0x2980] = (uint8_t)pcid;                 // -> slot 0, the leader
         if (sv == 2 || sv == 4) r[0x2981] = (uint8_t)pcid;      // -> slot 1
         if (sv == 3) r[0x2982] = (uint8_t)pcid;                 // -> slot 2
         // $0197 bit 7 = no leader (435E BMI). Driven so that both the follow arm and the default fallback
         // run for each follower slot: sv 4 kills the leader for slot 1, and ii does it for slot 2.
         int noLead = (sv == 4) || (ii == 1 && sv == 3);
         r[0x0197] = (uint8_t)(noLead ? 0x80 : 0x04);   // an input for slots 1/2, an output for 0
         r[0x0178] = (uint8_t)(sv & 1);                          // the $78 block, taken both ways
         // The arrival staging the default placement reads. These are inputs (written by the
         // ChangeLocation handler C0/3B1B, not by this opcode), so they are seeded, not poisoned.
         r[0x0102] = 0x11; r[0x0103] = 0x22; r[0x0104] = (uint8_t)(sv * 3);
         // The leader object the follow arm copies from ($0197 = 4 above).
         r[0x1800 + 4] = 0x34; r[0x1801 + 4] = 0x12;
         r[0x1880 + 4] = 0x78; r[0x1881 + 4] = 0x56; r[0x1600 + 4] = 0x03;
         // Note: $0198/$019A/$019C are not poisoned. They are the high halves of the three 16-bit `STX
         // $97/$99/$9B` spills, so the ROM writes 0 into them and a port that skipped the write compares
         // equal (the poison audit names all three). But they are also inputs: `436E LDX $97` and `437D LDX
         // $97` are 16-bit loads, so a $5A there makes the ROM read bank-0 addresses above $2000 (MMIO/ROM)
         // that a flat 128 KB WRAM image cannot represent. They are seeded to 0, the only value the engine
         // produces, and left in the audit's residue. $0197 is absent too: slots 1 and 2 read it.
         r[0x0198] = 0x00; r[0x019A] = 0x00; r[0x019C] = 0x00;
         static const int O80[] = { 0x0B89, 0x0B8A, 0x0B8B, 0x0B8C, 0x018D, 0x018E, 0x018F, 0x0190,
                                    0x0191, 0x0192, 0x0193, 0x01AB, 0x01AC, 0x01AD,
                                    0x0199, 0x019B, 0x01BF, 0x01C0 };
         for (int k = 0; k < (int)(sizeof(O80)/sizeof(O80[0])); k++) r[O80[k]] = 0x5A;
         static const int P80[] = { 0x0D00, 0x0D01, 0x1700, 0x1701, 0x1000, 0x1100, 0x1101, 0x1C80,
                                    0x1A81, 0x1B01, 0x1601, 0x1280, 0x1281, 0x1200, 0x1380, 0x1381,
                                    0x1300, 0x1400, 0x1401, 0x1480, 0x1481, 0x1500, 0x1501, 0x1580,
                                    0x1581, 0x1201, 0x1901 };
         for (int k = 0; k < (int)(sizeof(P80)/sizeof(P80[0])); k++) r[P80[k] + idx] = 0x5A;
         r[0x01C7] = 0x5A; r[0x01C8] = 0x5A;                     // 4496's STY $C7 spill
       }
       // ---- the call family (0x02/0x03/0x05/0x06/0x07). The target's live IP must be non-zero, or the
       // `STA $7F0580,X` that saves it writes 0 over the cleared ladder and grades nothing; its priority
       // must vary so the call, defer and same-level arms are reachable; and one sv must leave the defer
       // slot occupied, because `6057 BNE ->6078` skips both the $E3 staging and the park on that path.
       if (OPS[oi].op == 0x02 || OPS[oi].op == 0x03 || OPS[oi].op == 0x05 ||
           OPS[oi].op == 0x06 || OPS[oi].op == 0x07) {
         int tg[2] = { oper, 0x04 };                  // 0x02/0x03 name it directly, the rest via $97
         for (int k = 0; k < 2; k++) {
           int t = tg[k];
           r[0x1180 + t] = (uint8_t)(0x40 + sv); r[0x1181 + t] = 0x0E;   // a live IP worth saving
           r[0x1C00 + t] = (uint8_t)(sv < 2 ? 0x0F : sv == 2 ? 0x07 : 0x02);
           r[0x1A80 + t] = 0x5A; r[0x1A01 + t] = 0x5A;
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
       if (OPS[oi].op == 0x05 || OPS[oi].op == 0x06 || OPS[oi].op == 0x07) {
         for (int k = 0; k < 8; k++) r[0x0197 + k] = 0x80;          // every slot empty by default
         if (sv != 0) r[0x0197 + (oper & 7)] = (uint8_t)((sv & 1) ? idx : 0x04);
         r[0x1C01 + 0x04] = (uint8_t)((sv == 2) ? 0x01 : 0x00);
         r[0x1100 + 0x04] = (uint8_t)((sv == 3) ? 0x80 : 0x04);
         r[0x1C00 + 0x04] = 0x05; r[0x1180 + 0x04] = 0xC7; r[0x1181 + 0x04] = 0x0E;
         r[0x1A80 + 0x04] = 0x5A; r[0x1A01 + 0x04] = 0x5A;
       }
       // ---- the C0/3D7A neighbourhood. 0xF3 gates on $0118 bit 3; 0xE7 is a three-state counter at
       // $1D00 whose arms are 0 / 1 / anything-else. Drive both off sv so all three of 0xE7's arms and both
       // of 0xF3's run, and poison everything the five of them write.
       if (OPS[oi].op == 0xF3 || OPS[oi].op == 0xF4 || OPS[oi].op == 0xE5 ||
           OPS[oi].op == 0xE6 || OPS[oi].op == 0xE7) {
         // Note: the shared script seeds reach only IP+4, and these opcodes are five and eight bytes long.
         // Op 0xE6's mask byte must vary: a fixed $7E has bit 0 clear ($1D24 never written) and bits 1 and 2
         // both set, writing the same value; op 0xE5's $45 mask needs bit 3 of its flag byte to vary to
         // tell `& 7` from `& 0x0F`.
         r[0x12001 + IP + 3] = (uint8_t)(sv + 1);          // 0xE6's select mask: 1,2,3,4,5
         r[0x12001 + IP + 5] = (uint8_t)(0xB0 + sv);
         r[0x12001 + IP + 6] = (uint8_t)(0xC0 + sv);
         r[0x12001 + IP + 7] = (uint8_t)(sv * 5);          // 0xE5's flag byte, bit 3 both ways
         r[0x0118] = (uint8_t)((sv & 1) ? 0x08 : 0x00);
         r[0x1D00] = (uint8_t)(sv < 2 ? 0 : sv == 2 ? 1 : 3);
         static const int O3D[] = { 0x013E, 0x013F, 0x0140, 0x0141, 0x0142, 0x0143, 0x0144,
                                    0x0145, 0x01BC, 0x1D4E, 0x1D4F, 0x1D4D, 0x1D24, 0x1D25,
                                    0x1D26, 0x1D27, 0x1D28, 0x1D29, 0x1D02, 0x1D03 };
         for (int k = 0; k < (int)(sizeof(O3D)/sizeof(O3D[0])); k++) r[O3D[k]] = 0x5A;
         r[0x0117] = (uint8_t)(0x40 | (sv & 1));   // TSB must OR bit 5 in, not overwrite
       }
       // ---- ops 0x19/0x1A/0x1C write the result word $7F0A80,X; 0x65/0x66 read-modify-write a global
       // flag byte whose page is bit 7 of operand 1, so both pages must be seeded and poisoned or the page
       // bit is untestable.
       if (OPS[oi].op == 0x19 || OPS[oi].op == 0x1A || OPS[oi].op == 0x1C ||
           OPS[oi].op == 0x65 || OPS[oi].op == 0x66 || OPS[oi].op == 0x4F) {
         r[0x10A80 + idx] = (uint8_t)(sv == 1 ? oper : 0x5A);   // 0x1A compares against operand 1
         r[0x10A81 + idx] = 0x5A;
         // operand 1 doubles as 0x65/0x66's bit selector: bit 7 picks the page, low nibble the
         // mask, and OPER carries 0x21 and 0xFF so both pages and both halves of the table run.
         r[0x10000 + r[0x12001 + IP + 2]] = (uint8_t)(0xA0 + sv);
         r[0x10100 + r[0x12001 + IP + 2]] = (uint8_t)(0x50 + sv);
       }
       // ---- ops 0xA8/0xA9 turn to face a target. Their same-tile fallback runs only when the two objects
       // share a tile, so the target matches this object on some rows; and 0xA9 resolves through
       // $0197+slot, which the op-0x80 block also uses, so it is seeded here for the rows that block skips.
       if (OPS[oi].op == 0xA8 || OPS[oi].op == 0xA9) {
         int t = (OPS[oi].op == 0xA8) ? oper : 0x04;
         // One row leaves the slot empty ($80): op 0xA9 does not test bit 7 the way the party-slot calls
         // do, and only an empty slot can grade that absence.
         for (int k = 0; k < 8; k++) r[0x0197 + k] = (uint8_t)((sv == 4) ? 0x80 : 0x04);
         r[0x1100 + t] = (uint8_t)((sv == 3) ? 0x80 : 0x04);        // 55AC BMI -- the skip arm
         r[0x1801 + t] = (uint8_t)((sv & 1) ? r[0x1801 + idx] : 0x40);
         r[0x1881 + t] = (uint8_t)((sv & 1) ? r[0x1881 + idx] : 0x60);
         r[0x1800 + t] = (uint8_t)(0x30 + sv); r[0x1880 + t] = (uint8_t)(0x90 + sv);
         r[0x1600 + idx] = 0x5A; r[0x1601 + idx] = 0x5A;
         r[0x01F0] = 0x5A; r[0x01F1] = 0x5A; r[0x01F2] = 0x5A; r[0x01F3] = 0x5A;
       }
       // ---- the C0/68C6 assignment grid reads and writes both arrays with different index rules
       // (local = byte, doubled; global = word, raw). Seed a spread of both, and poison the destinations,
       // or an 8-bit/16-bit pair cannot be told apart.
       if (OPS[oi].op >= 0x50 && OPS[oi].op <= 0x6F) {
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
           r[0x12001 + IP + 1] = O1[sv]; }
         r[0x12001 + IP + 2] = (uint8_t)(sv + 4);
         r[0x12001 + IP + 3] = (uint8_t)(sv + 9);
         r[0x01D9] = 0x5A; r[0x01DA] = 0x5A;
       }
       // ---- op 0xD8 branches on $0117 bit 0 then $0118 bit 0; sv must reach all three arms, and its two
       // staged bytes at $7E2989/$7E2A1F need poisoning.
       if (OPS[oi].op == 0xD8) {
         r[0x0117] = (uint8_t)((sv == 1) ? 0x01 : 0x40);
         r[0x0118] = (uint8_t)((sv == 2 || sv == 3) ? 0x01 : 0x80);
         r[0x2989] = 0x5A; r[0x2A1F] = 0x5A; r[0x011F] = 0x5A;
       }
       // ---- op 0x88 has five arms selected by its operand, each with its own length and one of them
       // variable, so the selector is driven directly rather than left to OPER. sv picks: 0 = restore,
       // 1 = the $20 exact arm, 2 = a $4x arm, 3 = an $8x upload, 4 = a value matching nothing (the default
       // ip+2 arm).
       if (OPS[oi].op == 0x88) {
         // The last selector is $25: $20 and $30 are compared whole at 489E/48A2, before the `48A6 AND
         // #F0`, so only a $2x that is not $20 tells an exact test from a masked one.
         static const uint8_t SEL[5] = { 0x00, 0x20, 0x43, 0x85, 0x25 };
         r[0x12001 + IP + 1] = SEL[sv];
         r[0x12001 + IP + 2] = (uint8_t)((sv == 3) ? 0x06 : 0x39);  // the $8x count word, low
         r[0x12001 + IP + 3] = (uint8_t)((sv == 3) ? 0x00 : 0xC4);  // ...and high
         r[0x12001 + IP + 4] = 0x5C;
         // The effect table: half the rows leave a free slot, half fill it completely so the allocator
         // fails and the two allocating arms take their CLC exits. It is also partially full: with every
         // slot free the allocator returns offset 0 whatever its stride; slot 0 occupied makes it return 12.
         for (int k = 0; k < 0x60; k++)
           r[0x0520 + k] = (uint8_t)((ov & 1) ? 0x77 : (k == 0 ? 0x77 : 0x00));
         r[0x10B80 + idx] = (uint8_t)((ov & 2) ? 0x0C : 0xFF);      // active slot vs "none"
         r[0x10B81 + idx] = (uint8_t)((ov & 2) ? 0x00 : 0xFF);
         r[0x0F81 + idx] = (uint8_t)(sv + 1);
         r[0x1400 + idx] = 0x40; r[0x1401 + idx] = 0xF0;            // the $E4 palette source
         r[0x01DB] = 0x5A; r[0x01DC] = 0x5A; r[0x01DD] = 0x5A; r[0x01DE] = 0x5A;
         r[0x01C1] = 0x5A; r[0x01C2] = 0x5A;
         for (int k = 0; k < 0x40; k++) r[0x2100 + k] = 0x5A;       // the MVN destinations
         for (int k = 0; k < 0x40; k++) r[0x2300 + k] = 0x5A;
         for (int k = 0; k < 0x40; k++) r[0x2000 + k] = 0x5A;
         for (int k = 0; k < 0x20; k++) r[0x12001 + IP + 4 + k] = (uint8_t)(0xE0 + k);
       }
       // ---- op 0x7A divides distance by velocity, so both axes must be driven zero and non-zero or its
       // three ticket sources (X divide / Y divide / the literal) do not all run. Its speed feeds C0/AC69,
       // so that must vary too.
       if (OPS[oi].op == 0x7A) {
         r[0x1801 + idx] = 0x20; r[0x1881 + idx] = 0x30;      // this object's tile
         // One row puts the target behind the object ($10 against a tile of $20): without a negative delta
         // the `EOR #FF / INC A` magnitude step is never taken.
         { static const uint8_t TX[5] = { 0x35, 0x20, 0x10, 0x20, 0x35 };
           r[0x12001 + IP + 1] = TX[sv]; }                                     // target X
         // The target must sometimes sit above the object: C0/AC69's velocity sign comes from the heading,
         // which C0/ABA2 recomputes from these tiles at 4D46 (seeding $01EE directly is pointless), and only
         // a negative Y velocity grades AC69's sign extension of $1981.
         { static const uint8_t TY[5] = { 0x48, 0x48, 0x18, 0x30, 0x48 };
           r[0x12001 + IP + 2] = TY[sv]; }                                     // target Y
         r[0x12001 + IP + 3] = (uint8_t)(0x03 + sv);                           // operand 3
         r[0x1A00 + idx] = (uint8_t)(sv == 4 ? 0x00 : 0x20 + sv * 8);          // speed -> AC69
         r[0x01EE] = 0x5A;   // an output here: C0/ABA2 at 4D46 recomputes it before AC69 reads it
         r[0x1900 + idx] = 0x5A; r[0x1901 + idx] = 0x5A;
         r[0x1980 + idx] = 0x5A; r[0x1981 + idx] = 0x5A;
         r[0x1B80 + idx] = 0x5A; r[0x1B81 + idx] = 0x5A; r[0x01C1] = 0x5A;
         r[0x01F0] = 0x5A; r[0x01F1] = 0x5A; r[0x01F2] = 0x5A; r[0x01F3] = 0x5A;
       }
       // ---- the read-object-state block C0/658F..66A5 and its three skip-branch relatives.
       if (OPS[oi].op == 0x20 || OPS[oi].op == 0x21 || OPS[oi].op == 0x22 || OPS[oi].op == 0x23 ||
           OPS[oi].op == 0x24 || OPS[oi].op == 0x27 || OPS[oi].op == 0x28 || OPS[oi].op == 0x2D) {
         // Operand 1 is an object index for 0x21/0x23/0x27/0x28, a party slot for 0x22/0x24, and op 0x2D's
         // displacement. One value serves all three roles; do not write it twice.
         int o28 = 0x04 + ov * 6;
         r[0x12001 + IP + 1] = (uint8_t)((OPS[oi].op == 0x22 || OPS[oi].op == 0x24) ? (ov + 1) : o28);
         // IP+2 is vx for 0x21, vf for 0x23 and the displacement for 0x27/0x28; written once, so the vx ==
         // vy row below survives.
         r[0x12001 + IP + 2] = (uint8_t)(0x11 + ov * 5);
         // One row makes vy equal vx. Op 0x21 loads both bytes before storing either, X first, so with
         // vx == vy the Y byte is the survivor; a port that stores as it loads differs only here.
         r[0x12001 + IP + 3] = (uint8_t)((ov == 2) ? (0x11 + ov * 5) : (0x40 + ov * 3));
         // The party-slot table holds distinct values at consecutive addresses: `B5 97 LDA $97,X` indexes
         // by the raw slot, and with a flat table slot and slot*2 would read the same byte.
         for (int k = 0; k < 0x10; k++) r[0x0197 + k] = (uint8_t)(0x05 + k * 7);
         for (int k = 0; k < 0x100; k++) {
           r[0x1801 + k] = (uint8_t)(0x03 + ((k * 7 + ov) & 0x1F));
           r[0x1881 + k] = (uint8_t)(0x42 + ((k * 5 + sv) & 0x1F));   // disjoint from the X range
           r[0x1600 + k] = (uint8_t)((k + ov) & 0x03);
           r[0x0F00 + k] = (uint8_t)(((k + sv) & 1) ? 0x00 : 0x81);
         }
         // The camera high bytes must be odd. The read and the LSR are 8-bit, so with an even high byte a
         // 16-bit read-then-shift produces the same low byte and the width is ungraded.
         r[0x1D0A] = 0x20; r[0x1D0B] = 0x5B;
         r[0x1D0E] = 0x30; r[0x1D0F] = 0x5B;
         // ...so the box test sees dx = $1801[o] - $10 and dy = $1881[o] - $18. The two objects' tiles land
         // on the boundaries, dx from sv and dy from ov independently, so 0/1/2 and $0C/$0D/$0E all occur
         // and the asymmetry (dx <= $0D but dy <= $0C) is graded.
         { static const uint8_t DXV[5] = { 0x10, 0x11, 0x12, 0x1D, 0x1E };   // dx = 0,1,2,$0D,$0E
           static const uint8_t DYV[6] = { 0x18, 0x19, 0x1A, 0x23, 0x24, 0x25 };  // dy = 0,1,2,$0B,$0C,$0D
           r[0x1801 + o28] = DXV[sv]; r[0x1881 + o28] = DYV[ov]; }
         r[0x00F8] = (uint8_t)((sv == 0 || sv == 1) ? 0x00 : 0x20);
         r[0x00F9] = (uint8_t)((sv == 1) ? 0x80 : 0x00);
         r[0x2980] = (uint8_t)(0x62 + ov);
         for (int k = 0; k < 0x200; k++) r[0x10200 + k] = 0x5A;
         r[0x01D9] = 0x5A; r[0x01DA] = 0x5A; r[0x01DB] = 0x5A; r[0x01DC] = 0x5A;
         r[0x01DD] = 0x5A; r[0x01DE] = 0x5A;
       }
       // ---- ops 0xC0/0xC3/0xC4, the decision-box request+wait.
       if (OPS[oi].op == 0xC0 || OPS[oi].op == 0xC3 || OPS[oi].op == 0xC4) {
         // $012D stays non-zero: zero is the ROM's panic arm, which ends in `BRA -2` and never returns
         // (the same reason as for the 0xBB family).
         r[0x012D] = 0x01;
         // sv picks the arm: in-flight park / completed / issue.
         { static const uint8_t Q129[5] = { 0x01, 0x00, 0x00, 0x00, 0x00 };
           r[0x0129] = Q129[sv]; }
         // $016E must sometimes be non-zero. The completion index comes from a 16-bit `LDX $6D` while $012E
         // is written from an 8-bit `LDA $6D` of the same DP word; with the high byte zero they agree.
         r[0x016E] = (uint8_t)((ov & 1) ? 0x01 : 0x00);
         { int x6 = idx | (r[0x016E] << 8);
           for (int k = 0; k < 0x200; k++) { r[0x10A00 + k] = 0x5A; r[0x10A80 + k] = 0x5A; }
           r[0x10A00 + x6] = (uint8_t)((sv == 1 || sv == 3) ? (0x40 + ov) : 0x00); }
         r[0x0166] = (uint8_t)(0x71 + ov * 3);                 // copied to $7F0A80 on completion
         r[0x12001 + IP + 1] = (uint8_t)(0x30 + ov * 7);
         // Operand 2 feeds three places: verbatim to $01D9, its low two bits to $0165 and bits 2-3 to
         // $0164. Values must differ in both nibbles or the two shifts cannot be told apart.
         r[0x12001 + IP + 2] = (uint8_t)(0x1B + ov * 0x25);
         // $0154 carries bit 5 on some rows: the tail's `TRB $54` clears it, and with the bit already clear
         // everywhere a TSB (which sets) or a plain store would compare equal.
         { static const uint8_t P54C[6] = { 0x20, 0x21, 0x00, 0xA5, 0x60, 0x1F };
           r[0x0154] = P54C[ov]; }
         r[0x0130] = 0x5A; r[0x012A] = 0x5A; r[0x012E] = 0x5A; r[0x0132] = 0x5A;
         r[0x0162] = 0x5A; r[0x0164] = 0x5A; r[0x0165] = 0x5A; r[0x01D9] = 0x5A;
       }
       // ---- ops 0x13/0x14/0x15, the rest of the compare-and-branch family.
       if (OPS[oi].op == 0x13 || OPS[oi].op == 0x14 || OPS[oi].op == 0x15) {
         // The off-table mode is not seeded, as for ops 0x12/0x16: past the table the ROM dispatches into
         // whatever bytes follow (code, not a vector), so the oracle runs somewhere underivable and the port
         // can only trap. The bound still differs within the family (0x14 goes through the table base, 16
         // entries; 0x13 and 0x15 enter at entry 8, so only 8 remain) and each grid stays inside its own.
         { static const uint8_t M8[5]  = { 0x00, 0x02, 0x04, 0x06, 0x07 };   // 0x13 / 0x15: wide half
           static const uint8_t M16[5] = { 0x00, 0x03, 0x07, 0x0A, 0x0F };   // 0x14: narrow AND wide
           r[0x12001 + IP + (OPS[oi].op == 0x13 ? 4 : 3)] =
             (OPS[oi].op == 0x14) ? M16[sv] : M8[sv]; }
         // Variable indices, and for 0x13 a 16-bit immediate whose high byte is sometimes non-zero, so the
         // wide comparand can be told from an 8-bit one.
         r[0x12001 + IP + 1] = (uint8_t)(0x02 + ov * 3);
         if (OPS[oi].op == 0x13) {
           r[0x12001 + IP + 2] = (uint8_t)(0x40 + ov * 9);
           r[0x12001 + IP + 3] = (uint8_t)((ov & 1) ? 0x01 : 0x00);
           r[0x12001 + IP + 5] = (uint8_t)(0x06 + ov * 7);      // the displacement
         } else {
           r[0x12001 + IP + 2] = (uint8_t)(0x05 + ov * 4);      // the second variable index
           r[0x12001 + IP + 4] = (uint8_t)(0x06 + ov * 7);      // the displacement
         }
         // The array's odd bytes vary too: they are the high halves of the 16-bit words 0x13 and 0x15
         // compare, and a constant would collapse a wide compare onto its 8-bit twin (the SEP #20 question).
         for (int k = 0; k < 0x200; k++)
           r[0x10200 + k] = (uint8_t)((k & 1) ? (0x81 + (((k >> 1) + ov) & 0x07))
                                              : (0x10 + ((k * 5 + sv) & 0x3F)));
         r[0x01D9] = 0x5A; r[0x01DB] = 0x5A;
         // $01DA and $01DC are not poisoned to the same value: op 0x14 never writes them and its modes 8..15
         // compare through them as high halves (the same measure as for ops 0x12/0x16). They are also kept
         // clear of the $81..$88 the array's odd bytes hold, so 0x13/0x15 failing to write them shows up.
         r[0x01DA] = 0x01; r[0x01DC] = 0x02;
         r[0x01C3] = 0x5A; r[0x01C4] = 0x5A;
       }
       // ---- op 0x8C: op 0x8B's indirect twin.
       if (OPS[oi].op == 0x8C) {
         // The array is filled to $200, not $40: the `ASL A` that turns the operand into an offset is
         // 16-bit, so an index of $80 reaches offset $100 instead of wrapping. The pattern does not repeat
         // with period $100 (the `k >> 5` term), or offsets $000 and $100 would hold the same byte and the
         // 16-bit-vs-8-bit ASL could not be told apart. Values stay under $40 so a tile cell is a real
         // (row, col) in the 64-wide plane.
         for (int k = 0; k < 0x200; k++)
           r[0x10200 + k] = (uint8_t)((k & 1) ? 0x5A : ((k + (k >> 5) + ov * 11) & 0x3F));
         // Indices spanning both halves of the array, so the wide shift is exercised.
         { static const uint8_t VXI[6] = { 0x03, 0x41, 0x80, 0xB7, 0xFE, 0x1C };
           static const uint8_t VYI[6] = { 0x55, 0x0A, 0xC3, 0x2E, 0x91, 0xE8 };
           r[0x12001 + IP + 1] = VXI[ov]; r[0x12001 + IP + 2] = VYI[ov]; }
         // The bit-7 gate on $0F80 picks whether the tile-attribute block runs at all.
         r[0x0F80 + idx] = (uint8_t)((sv & 1) ? 0x80 | sv : sv);
         // $1800 stays poisoned: op 0x8B writes it and op 0x8C does not, so a spurious `= 0x80` copied from
         // the sibling would otherwise compare equal on quiet WRAM.
         r[0x1800 + idx] = 0x5A; r[0x1801 + idx] = 0x5A;
         r[0x1880 + idx] = 0x5A; r[0x1881 + idx] = 0x5A;
         r[0x0C00 + idx] = 0x5A; r[0x0C01 + idx] = 0x5A;
         // The planes are seeded over the whole range a 16-bit cell reaches: the cell is tx | (ty << 8), so
         // with both under $40 it spans $0000-$3F3F, and a $200-byte seed would leave every row but the
         // first reading leftovers. The pattern depends on bit 8 (ty): with tx < $40 the cell's bit 6 comes
         // from ty << 2, whose low bit is always zero, so a `(k >> 6) & 1` term alone would not separate t
         // from (t & $FF). One fill covers both planes: $7040 is the same array $40 further on, and a
         // 64-wide row on a 256-byte pitch keeps them from overlapping.
         for (int k = 0; k < 0x4080; k++)
           // The (k >> 6) term makes the two planes independent: plane 2 sits $40 later, and with tx < $40
           // that offset touches bit 6 alone. Without it the planes agree and swapping them is invisible.
           r[0x7000 + k] = (uint8_t)(((k ^ (k >> 3) ^ (k >> 6) ^ (k >> 8)) & 1) ? 0x40 : 0x00);
       }
       // ---- ops 0x2C / 0x7F.
       if (OPS[oi].op == 0x2C) {
         // Operand 2 exceeds $1F on some rows: it is shifted left by three into a 16-bit store whose high
         // half lands on $1D92, which an earlier STZ has just cleared; below $20 the high half is 0 and the
         // STZ and the store agree.
         r[0x12001 + IP + 1] = (uint8_t)(0x07 + ov * 0x29);
         r[0x12001 + IP + 2] = (uint8_t)(0x11 + ov * 0x2B);
         r[0x1D3F] = 0x5A; r[0x1D40] = 0x5A; r[0x1D8F] = 0x5A; r[0x1D90] = 0x5A;
         r[0x1D91] = 0x5A; r[0x1D92] = 0x5A;
       }
       if (OPS[oi].op == 0x7F) {
         // The cursor is read, incremented and written back, so it starts at values that make the +1
         // observable, including $FF, where it wraps to 0 rather than reaching $100.
         { static const uint8_t F8[5] = { 0x00, 0x01, 0x7F, 0xFE, 0xFF };
           r[0x01F8] = F8[sv]; }
         r[0x12001 + IP + 1] = (uint8_t)(0x04 + ov * 5);
         r[0x01D9] = 0x5A;
         for (int k = 0; k < 0x40; k++) r[0x10200 + k] = 0x5A;
       }
       // ---- op 0x81 falls through into the same descriptor walk op 0x80 calls, so the grid has to
       // separate four descriptor bytes that all index different tables.
       if (OPS[oi].op == 0x81) {
         // Ids 0x00-0x06 are identity descriptors (`0n 0n 0n 0n 00`, the seven PCs): d0 = d1 = d2 = d3 = id,
         // so nothing would separate the gfx, assembly, palette and anim indices, nor id*5 from id*1. These
         // six all have four distinct descriptor bytes and cover d4 != 0 twice (0x0F -> 1, 0xD5 -> 5, and 5
         // cannot be confused with the constant 1 this opcode writes to $1B01/$1600), d2*24 > 255 (the
         // 16-bit $1400 store), 3*d0 > 255 (0x17, 0xD5) and id*5 > 255 (0x3A, 0x7C, 0xD5, which grades $01C0).
         static const uint8_t ID81[6] = { 0x09, 0x0F, 0x17, 0xD5, 0x3A, 0x7C };
         r[0x12001 + IP + 1] = ID81[ov];
         // Every store here is unconditional, so on quiet WRAM a missing one compares equal. Poison the
         // whole per-object row, both halves of each 16-bit pair.
         { static const int PO[] = { 0x1100, 0x1101, 0x1200, 0x1201, 0x1280, 0x1281, 0x1300,
                                     0x1380, 0x1381, 0x1400, 0x1401, 0x1480, 0x1481, 0x1500,
                                     0x1501, 0x1580, 0x1581, 0x1600, 0x1680, 0x1681, 0x1B01,
                                     0x0C00, 0x0C01 };
           for (int k = 0; k < (int)(sizeof(PO)/sizeof(PO[0])); k++) r[PO[k] + idx] = 0x5A; }
         r[0x01C7] = 0x5A; r[0x01C8] = 0x5A; r[0x01BF] = 0x5A; r[0x01C0] = 0x5A;
         r[0x01D9] = 0x5A; r[0x01DA] = 0x5A;   // written twice -- d1 then d0; the final value is d0
       }
       // ---- op 0xFE builds eight interpolation channels through the SNES divider.
       if (OPS[oi].op == 0xFE) {
         // A zero duration is seeded on purpose: the handler has no zero guard, so the divide-by-zero result
         // is not derivable from the ROM; the port asserts the documented $FFFF and this row makes the oracle
         // adjudicate it. sv 1 sits at 1, the divisor that makes quotient == dividend.
         { static const uint8_t DUR[5] = { 0x00, 0x01, 0x08, 0x40, 0xFF };
           r[0x12001 + IP + 1] = DUR[sv]; }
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
           r[0x12001 + IP + 2 + i * 2] = (uint8_t)a;
           r[0x12001 + IP + 3 + i * 2] = (uint8_t)b;
         }
         r[0x01F0] = 0x5A; r[0x01F1] = 0x5A; r[0x01F4] = 0x5A; r[0x01F5] = 0x5A;
         r[0x01F6] = 0x5A; r[0x01F7] = 0x5A; r[0x01EE] = 0x5A; r[0x0139] = 0x5A;
         r[0x01C7] = 0x5A; r[0x01C8] = 0x5A;
         for (int k = 0; k < 0x40; k++) r[0x11CE8 + k] = 0x5A;   // $7F1CE8/E9.. and $7F1CF9..
       }
       // ---- ops 0x2F / 0x8A: small, but their outputs must be poisoned to be graded at all.
       if (OPS[oi].op == 0x2F) { r[0x0BE3] = 0x5A; r[0x0BE4] = 0x5A; }
       if (OPS[oi].op == 0x8A) {
         r[0x12001 + IP + 1] = (uint8_t)(0x02 + ov * 3);
         for (int k = 0; k < 0x40; k++)
           r[0x10200 + k] = (uint8_t)((k & 1) ? 0x5A : (0x60 + k + ov));   // odd bytes stay poison so
         r[0x1A00 + idx] = 0x5A;                                          // a stride of 1 shows up
       }
       // ---- ops 0x2A/0x2B/0x32 OR a bit into $0154. TSB is test-and-set, so the seed carries other bits
       // (never the op's own), or an OR could not be told from an assignment.
       if (OPS[oi].op == 0x2A || OPS[oi].op == 0x2B || OPS[oi].op == 0x32) {
         static const uint8_t P54[6] = { 0x00, 0x01, 0x20, 0x83, 0x40, 0xA1 };
         r[0x0154] = (uint8_t)(P54[ov] & (uint8_t)~0x1C);   // clear all three of 04/08/10
       }
       // ---- the $C1 item + gold family (0xC7/0xC9/0xCA/0xCB/0xCC/0xCD/0xCE).
       if (OPS[oi].op == 0xC7 || OPS[oi].op == 0xC9 || OPS[oi].op == 0xCA ||
           OPS[oi].op == 0xCB || OPS[oi].op == 0xCC || OPS[oi].op == 0xCD || OPS[oi].op == 0xCE) {
         // The argument includes zero: every leaf's first branch is `CPY #0000 / BEQ`, and that arm returns
         // a different constant for the gold leaves ($FF) than for the item ones (0).
         // Item ids and gold amounts share the operand, so this doubles as the gold value: $0000 exercises
         // the zero arm, $0064 and $2710 are plain values, and $9680/$9FFF straddle the second stage of
         // AddGold's two-stage clamp (`CMP #9680`).
         static const uint16_t ARG[6] = { 0x0000, 0x0007, 0x0064, 0x2710, 0x9680, 0x9FFF };
         r[0x12001 + IP + 1] = (uint8_t)ARG[ov];
         r[0x12001 + IP + 2] = (uint8_t)(ARG[ov] >> 8);      // the 16-bit half for 0xCC/0xCD/0xCE
         r[0x12001 + IP + 3] = (uint8_t)(0x04 + sv * 7);     // 0xCC's branch displacement
         // For the 8-bit ops the branch byte is at IP+2, which the line above owns: 0xC9 reads its
         // displacement from the spill (ip+2), the same byte as the high half of the wide operand. Keying it
         // to sv keeps it varying for both readings.
         // the inventory: a partially populated table. All-empty makes "first free slot" and "slot 0"
         // identical, and all-full hides the free-slot capture entirely.
         for (int k = 0; k < 0x100; k++) { r[0x2400 + k] = 0x00; r[0x2500 + k] = 0x00; }
         r[0x2400 + 0] = 0x11; r[0x2500 + 0] = 0x05;
         r[0x2400 + 1] = 0x07; r[0x2500 + 1] = (uint8_t)(sv == 2 ? 0x63 : sv == 3 ? 0x01 : 0x20);
         r[0x2400 + 2] = 0x22; r[0x2500 + 2] = 0x63;         // a full stack -- the CMP #63 arm
         if (sv == 4) for (int k = 0; k < 0x100; k++) r[0x2400 + k] = (uint8_t)(0x30 + k);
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
           r[0x2C53] = G53[sv]; r[0x2C54] = G54[sv]; r[0x2C55] = G55[sv]; }
         r[0xAEF7] = 0x5A; r[0xAEF8] = 0x5A; r[0xAEF9] = 0x5A;    // poison the scratch triple
         r[0xAEFA] = 0x5A; r[0xAEFB] = 0x5A;
         r[0x01D9] = 0x5A; r[0x01DA] = 0x5A; r[0x01C7] = 0x5A; r[0x01C8] = 0x5A;
         for (int k = 0; k < 0x40; k++) r[0x10200 + k] = (uint8_t)(0x40 + k);   // 0xC7's $7F0200
       }
       // ---- the $C2 party gate (0xCF/0xD0/0xD1/0xD2/0xD3/0xD4/0xD7/0xF8/0xF9/0xFA).
       if (OPS[oi].op == 0xCF || OPS[oi].op == 0xD0 || OPS[oi].op == 0xD1 || OPS[oi].op == 0xD2 ||
           OPS[oi].op == 0xD3 || OPS[oi].op == 0xD4 || OPS[oi].op == 0xD7 ||
           OPS[oi].op == 0xF8 || OPS[oi].op == 0xF9 || OPS[oi].op == 0xFA) {
         // The operand is a PC char-id (or, for 0xD7, an item id). Real ids are 0-6, but one exceeds 7:
         // C2/8C93 does `LDX $C0 / LDA $FFF9BB,X` with an 8-bit X and no mask, so an id past the table's
         // eight entries reads the code behind it ($09 reads $DA where a masked read would give $40).
         static const uint8_t PC[6] = { 0x00, 0x01, 0x03, 0x09, 0x02, 0x05 };
         r[0x12001 + IP + 1] = PC[ov];
         r[0x12001 + IP + 2] = (uint8_t)(0x03 + sv * 5);    // 0xCF/0xD2 displacement; 0xD7 slot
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
         for (int k = 0; k < 9; k++) r[0x2980 + k] = ROSTER[sv][k];
         r[0x29AF] = 0x5A;                                  // poison the TSB target
         // op 0xD3/0xD4's object slots and the char-id array they index. Row 2 puts the hole at slot 1, the
         // only way to reach `3998 BMI ->39B1`, the branch that jumps into the compaction instead of falling
         // through to slot 2.
         static const uint8_t OBJ97[5] = { 0x02, 0x80, 0x02, 0x02, 0x80 };
         static const uint8_t OBJ99[5] = { 0x05, 0x05, 0x80, 0x05, 0x80 };
         static const uint8_t OBJ9B[5] = { 0x08, 0x08, 0x08, 0x80, 0x80 };
         r[0x0197] = OBJ97[sv]; r[0x0199] = OBJ99[sv]; r[0x019B] = OBJ9B[sv];
         for (int k = 0; k < 0x100; k++) { r[0x1100 + k] = 0x5A; r[0x1101 + k] = 0x5A; }
         r[0x1101 + 0x02] = 0x01; r[0x1101 + 0x05] = 0x03; r[0x1101 + 0x08] = 0x06;
         for (int k = 0; k < 10; k++) r[0x018D + k] = (uint8_t)(k == 2 ? 0x80 : 0x10 + k); // 0xD3
         r[0x0178] = 0x5A; r[0x01DB] = 0x5A;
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
         for (int k = 0; k < 0x60; k++) r[0x21A0 + k] = (uint8_t)(0xC0 + k);   // the 3 palette rows
         // the tech bitmap $FF:F958 walks. All-set and all-clear are both needed (they decide whether a
         // combination's three techs are all learned), and the two alternating patterns separate the `t & 7`
         // bit from the `t >> 3` byte index. It also varies byte by byte: a uniform fill pins the value but
         // leaves the index free, so `$2837 + (t >> 3)` and `$2837 + (t >> 4)` would read the same byte. Row
         // 0 stays all-set: it is the only row that reaches `F9AE INC $A4,X`, the all-three-learned arm.
         { static const uint8_t TECH[5] = { 0xFF, 0x00, 0xAA, 0x55, 0xF0 };
           for (int k = 0; k < 0x20; k++)
             r[0x2837 + k] = (uint8_t)(sv == 0 ? 0xFF : (TECH[sv] ^ (uint8_t)(k * 0x5B))); }
         for (int k = 0; k < 5; k++) r[0x2857 + k] = 0x5A;  // C2/82E1's output window
         r[0x041B] = 0x5A; r[0x041C] = 0x5A;                // C2/F5ED's weapon spill
         for (int k = 0; k < 0x0A; k++) r[0x04A0 + k] = 0x5A;
         for (int k = 0; k < 0x0A; k++) r[0x04C0 + k] = 0x5A;
         r[0x01D9] = 0x5A; r[0x01DA] = 0x5A; r[0x01C7] = 0x5A; r[0x01C8] = 0x5A;
         // op 0xD7 reads the item count out of the same $2400/$2500 pair the $C1 side owns. A slot whose id
         // matches but whose count is zero is present, because C2/87FA skips it rather than accepting it;
         // without it `BNE` and `BRA` would score the same.
         for (int k = 0; k < 0x100; k++) { r[0x2400 + k] = 0x00; r[0x2500 + k] = 0x00; }
         r[0x2400 + 0] = 0x00; r[0x2500 + 0] = 0x00;
         r[0x2400 + 1] = 0x01; r[0x2500 + 1] = 0x00;        // matches PC[1] with a zero count
         r[0x2400 + 2] = 0x03; r[0x2500 + 2] = 0x11;
         r[0x2400 + 3] = 0x06; r[0x2500 + 3] = (uint8_t)(0x01 + sv);
         r[0x2400 + 9] = 0x01; r[0x2500 + 9] = 0x27;        // the second slot holding id 1 -- the
         for (int k = 0; k < 0x40; k++) r[0x10200 + k] = (uint8_t)(0x40 + k);   //  one 87FA accepts
       }
       // ---- op 0x4E (C0/6846) copies an inline blob out of the script into WRAM.
       if (OPS[oi].op == 0x4E) {
         // The arm and the length sit on different axes: the bank byte picks which of the two MVNs runs
         // and the length how much it moves, so one axis for both would let a swapped destination hide
         // inside a short copy. Bank rides ov, length rides sv.
         r[0x12001 + IP + 3] = (uint8_t)((ov & 1) ? 0x7E : 0x7F);
         // One length exceeds $FF: `685E LDA $7F2001,X` is a 16-bit read, and with every length under $100
         // the high byte would always be zero. $0103 moves 257 bytes; $0014 keeps an odd count in the grid.
         static const uint16_t L4E[5] = { 0x000B, 0x0103, 0x0014, 0x0005, 0x0023 };
         r[0x12001 + IP + 4] = (uint8_t)L4E[sv];
         r[0x12001 + IP + 5] = (uint8_t)(L4E[sv] >> 8);
         // The destination varies too: a fixed address makes the 16-bit `LDA $7F2001,X` that reads it
         // indistinguishable from an 8-bit one, and hides an off-by-one in the base.
         int d4E = 0x4000 + ov * 0x111;
         r[0x12001 + IP + 1] = (uint8_t)d4E;
         r[0x12001 + IP + 2] = (uint8_t)(d4E >> 8);
         // Poison both destinations past the longest copy (33 bytes), in both banks: otherwise an over-long
         // or short copy compares equal past its end, and a write to the wrong bank would only be caught if
         // that bank happened to differ.
         for (int k = 0; k < 0x140; k++) {
           r[(d4E + k) & 0xFFFF] = (uint8_t)(0x5A);
           r[0x10000 + ((d4E + k) & 0xFFFF)] = (uint8_t)(0xA5);
         }
         // the inline payload at ip+6: a varying pattern, so a wrong source offset shows up
         for (int k = 0; k < 0x140; k++) r[0x12001 + IP + 6 + k] = (uint8_t)(0x11 + k * 7 + sv);
         r[0x01C1] = 0x5A; r[0x01C2] = 0x5A;
       }
       // ---- op 0xC8's request/ack/park, ops 0xDD/0xDE's location staging, and the
       // C0/66B2..6790 button-branch family.
       { int o = OPS[oi].op;
         int isBtn = (o == 0x30 || o == 0x31 || (o >= 0x34 && o <= 0x39) || o == 0x3B ||
                      o == 0x3C || (o >= 0x3F && o <= 0x44) || o == 0x47);
         if (o == 0xC8 || o == 0xDD || o == 0xDE || isBtn) {
           // The two gate bits are independent: op 0xC8 tests $0117 bit 6 first and only then $0118 bit 6,
           // so one axis for both would make the ack arm unreachable. $0117 is keyed to sv and $0118 to ov,
           // so all four combinations occur.
           r[0x0117] = (uint8_t)((sv & 1) ? 0x40 : 0x00);
           r[0x0118] = (uint8_t)((ov & 1) ? 0x40 : 0x00);
           r[0x0125] = 0x5A; r[0x011E] = 0x5A;
           for (int k = 0; k < 6; k++) r[0x0100 + k] = 0x5A;   // 0xDD's staging window
           // The four operand bytes. The first one's high byte does triple duty in 0xDD/0xDE: it is masked
           // to nine bits for the destination, shifted for the middle nibble and tested for bit 7, so it
           // carries a set bit 7, a non-zero middle nibble and a ninth bit.
           static const uint8_t W1L[6] = { 0x00, 0x34, 0xFF, 0x07, 0x91, 0xC3 };
           static const uint8_t W1H[6] = { 0x00, 0x01, 0x8B, 0x1E, 0x40, 0xF7 };
           r[0x12001 + IP + 1] = W1L[ov]; r[0x12001 + IP + 2] = W1H[ov];
           r[0x12001 + IP + 3] = (uint8_t)(0x20 + sv * 9);
           r[0x12001 + IP + 4] = (uint8_t)(0x70 - sv * 5);
           // The branch displacement lives at IP+1, which the line above owns for 0xDD/0xDE; for the
           // branch family that byte is the displacement, so W1L doubles as it and spans $00..$FF.
           // The four source bytes differ from each other: $00F2 and $00F8 are read absolute (bank $00)
           // and $0150/$0151 through DP $0100, and one shared pattern would hide a confusion of the two.
           static const uint8_t BTN[5] = { 0x00, 0xFF, 0xAA, 0x55, 0x9C };
           r[0x00F2] = BTN[sv];
           r[0x00F8] = (uint8_t)(BTN[sv] ^ 0x6D);
           r[0x0150] = (uint8_t)(BTN[sv] ^ 0x3B);
           r[0x0151] = (uint8_t)(BTN[(sv + 2) % 5]);
           r[0x016B] = 0x5A;
           r[0x01D9] = 0x5A; r[0x01DA] = 0x5A;
         } }
       // ---- op 0x83 (C0/46DF) loads a field enemy. It shares C0/4557 and the descriptor walk with
       // op 0x82, so it needs op 0x82's seeds plus its own three-way graphics arm.
       if (OPS[oi].op == 0x83) {
         // The id is the first operand and it picks the arm: >= $F8 is ROM-direct, below that goes
         // through the dedup (real sites use ids $F8/$F9/$FA and a long tail below). It is keyed to ov
         // and the dedup table below to sv, so "which arm" and "is the table populated" are independent.
         static const uint8_t ID83[6] = { 0x00, 0x2E, 0x3D, 0xF5, 0xF8, 0xFA };
         r[0x12001 + IP + 1] = ID83[ov];
         // The second operand is n = (op2 & $7F) + 1 and the state-6 gate (bit 7); real sites use
         // {3..10} and {$83..$8A}. Both halves vary, or $0B88+n, $0D00,X and $1700,X are pinned and the
         // state-6 override never fires. n must also reach an odd value and one >= $10: `(n & 1) << 3`
         // is 0 for even n, and only n >= $10 makes `(n & $FE) << 4` carry into the high byte, which
         // separates the 8-bit `47C2 STX $D9` from a 16-bit one. $04 and $88 make n odd, $1F makes n = $20.
         static const uint8_t OP283[5] = { 0x04, 0x05, 0x1F, 0x88, 0x8B };
         r[0x12001 + IP + 2] = OP283[sv];
         // the dedup table: half the rows leave $E3 already resident (a hit), half leave it absent with
         // free slots (a miss -> decompress), and one row fills it so the full halt is reached.
         for (int k = 0; k < 16; k++) { r[0x0920 + k] = 0xFF; r[0x0930 + k] = 0x5A; }
         if (sv == 1 || sv == 3) { r[0x0920 + 2] = (uint8_t)rom[0x24F600 + ID83[ov] * 10];
                                   r[0x0930 + 2] = 0x12; }        // a hit owned by the other idx
         // the owner's staging address must DIFFER from the cursor the prologue just stamped, or
         // "copy the owner's $1280" and "keep my own" are the same bytes and the hit arm is blind
         r[0x1280 + 0x12] = 0x33; r[0x1281 + 0x12] = 0x77;
         r[0x1280 + 0x02] = 0x44; r[0x1281 + 0x02] = 0x88;
         r[0x0171] = 0x00; r[0x0172] = (uint8_t)(0x90 + ov);       // the $71 staging cursor
         r[0x0B88 + 0] = 0x5A;                                     // poison the $0B88 claim window
         for (int k = 0; k < 0x20; k++) r[0x0B88 + k] = 0x5A;
         r[0x0D00 + idx] = 0x5A; r[0x0D01 + idx] = 0x5A;
         r[0x1700 + idx] = 0x5A; r[0x1701 + idx] = 0x5A;
         r[0x01E1] = 0x5A; r[0x01E3] = 0x5A; r[0x01BF] = 0x5A; r[0x01C0] = 0x5A;
         r[0x1B01 + idx] = 0x5A; r[0x1201 + idx] = 0x5A;
         for (int k = 0; k < 8; k++) r[0x0300 + k] = 0x5A;
         // The four base pointers are required: the walk and all three graphics arms read the ROM through
         // [$AF]/[$B2]/[$B5]/[$B8], boot constants pointing into bank $E4. Unseeded, they read outside the
         // ROM, the port's source bank comes back 0 and its `sBk >= 0xC0` guard skips the decompress,
         // while the oracle still runs C3/0002.
         r[0x01AF] = 0x00; r[0x01B0] = 0x20; r[0x01B1] = 0xE4;
         r[0x01B2] = 0x00; r[0x01B3] = 0x23; r[0x01B4] = 0xE4;
         r[0x01B5] = 0x00; r[0x01B6] = 0x26; r[0x01B7] = 0xE4;
         r[0x01B8] = 0x00; r[0x01B9] = 0x28; r[0x01BA] = 0xE4;
       }
       // ---- the sound-mailbox family (0xE8/0xEA/0xEB/0xEC). C0/3C11 / 3C2F / 3C4C / 3C98.
       if (OPS[oi].op == 0xE8 || OPS[oi].op == 0xEA ||
           OPS[oi].op == 0xEB || OPS[oi].op == 0xEC) {
         // Note: $1E05 bit 7 stays clear on every row. It is the driver's ready latch: with it set the
         // oracle enters $C7:061C, writes the four APU ports and spins on `CMP $2140` for an SPC700 echo
         // ($400 tries, then it re-sends and retries without bound). The 2-frame sweep state has no driver
         // image, so the oracle would never come back. The driver half is therefore not graded here.
         // The low bits still vary so `& 0x80` cannot be confused with `& 0x40` or a plain test.
         static const uint8_t GATE[6] = { 0x00, 0x40, 0x7F, 0x20, 0x53, 0x60 };
         r[0x1E05] = GATE[ov];
         // Poison the whole mailbox. $1E03 matters most: only 0xEB writes it, so this separates "leave
         // the sticky byte alone" from "write 0".
         for (int k = 0; k < 5; k++) r[0x1E00 + k] = 0x5A;
         r[0x29AE] = 0x5A;                          // op 0xEA's shadow copy
         r[0x01C7] = 0x5A; r[0x01C8] = 0x5A;        // the 16-bit spill, four different values
         // 0xEB needs op1 != op2, and 0xEC needs three distinct operands, or a swapped pair or a wrong
         // index reads the same byte; the generic script fill puts $7E at both IP+2 and IP+3.
         r[0x12001 + IP + 2] = (uint8_t)(0x11 + ov * 0x13);
         r[0x12001 + IP + 3] = (uint8_t)(0xC4 - ov * 0x07);
       }
       // ---- op 0x29 (C0/3E84) arms the BG3 caption plane and walks the $FD:A000 record table.
       if (OPS[oi].op == 0x29) {
         // The operand is overridden so bit 7 and the record number sit on different axes: bit 7 comes
         // from sv, the record from ov, and record 0 is kept because for it the walk loop never runs.
         // Record 49 matters: records 0-46 of the $FD:A000 table all terminate with exactly $80, and only
         // from record 47 up are the terminators $F0, $AD and $AF, so a `== 0x80` test instead of `& 0x80`
         // is invisible on every low record.
         static const uint8_t REC29[6] = { 0x00, 0x01, 0x02, 0x05, 0x31, 0x7F };
         r[0x12001 + IP + 1] = (uint8_t)(((sv & 1) ? 0x80 : 0x00) | REC29[ov]);
         // `TSB $1D36` / `TSB $1D35` are test-and-set: the seed carries other bits and never bit 2, or an
         // OR could not be told from an assignment.
         static const uint8_t P1D[6] = { 0x00, 0x01, 0x20, 0x83, 0x40, 0xA1 };
         r[0x1D35] = (uint8_t)(P1D[ov] & (uint8_t)~0x04);
         r[0x1D36] = (uint8_t)(P1D[(ov + 3) % 6] & (uint8_t)~0x04);
         // the two STZs need distinct non-zero starting values, or dropping either one is invisible
         r[0x1D39] = (uint8_t)(0x11 + ov); r[0x1D3A] = (uint8_t)(0x91 + ov);
         r[0x0BE1] = 0x5A; r[0x0BE2] = 0x5A; r[0x0BE9] = 0x5A;      // poison the three outputs
         r[0x01DD] = 0x5A; r[0x01C7] = 0x5A; r[0x01C8] = 0x5A;
         for (int k = 0; k < 8; k++) r[0x0300 + k] = 0x5A;          // the LZ request + size report
         for (int k = 0; k < 0x480; k++) r[0x15080 + k] = 0x5A;     // the caption font destination
         for (int k = 0; k < 0x800; k++) r[0xC800 + k] = 0x5A;      // the staging buffer C0/75A0
         for (int k = 0; k < 8; k++) r[0x0148 + k] = 0x5A;          // clears -- $5A so a zero fill
       }                                                           // shows, and the $48/$4A/$4B/
       // ---- op 0x33 (C0/3711) assigns a palette slot from the operand and uploads 24 ROM bytes
       // twice. Its `TSB $54` needs the same treatment as 0x2A/0x2B/0x32 (other bits set, its own bit 7
       // never), or the OR could not be told from an assignment.
       if (OPS[oi].op == 0x33) {
         static const uint8_t P54_33[6] = { 0x00, 0x01, 0x22, 0x43, 0x14, 0x69 };
         r[0x0154] = P54_33[ov];
         // OPER carries the pal spread on its own: {00,01,02,03,21,FF} -> pal {0,2,4,6,2,14}, which grades
         // `ASL A / AND #0E`: $03 separates the ASL (6 vs 2) and $FF the mask ($0E vs $1E). `AND #0E` and
         // `AND #0F` are equivalent here (the ASL clears bit 0), so no seed can part them.
         // The source is keyed to sv and ii, never to ov: ov picks the palette slot, and driving the ROM
         // offset from it too would make a wrong pal and a wrong source move together.
         for (int k = 0; k < 0x80; k++) r[0x1400 + k] = 0x5A;      // poison the neighbouring slots,
         int s33 = 0xF000 + sv * 0x18 + ii * 0xF0;                 // so a wrong index reads $5A5A
         r[0x1400 + idx] = (uint8_t)s33; r[0x1401 + idx] = (uint8_t)(s33 >> 8);
         for (int k = 0; k < 0x80; k++) r[0x0F80 + k] = 0x5A;      // ...and the same for $0F81,X
         for (int k = 0; k < 0x400; k++) r[0x2000 + k] = 0x5A;     // the two MVN destinations:
       }                                                          // $2102 + pal*16, and again +$200
       // ---- ops 0x1E/0x1F/0x25/0x26 write the object the operand names; 0xA7 writes the current one
       // through the $7F0200 array. Both need targets that are not the current object, or the two entry
       // points into the C0/554B tail cannot be told apart.
       if (OPS[oi].op == 0x1E || OPS[oi].op == 0x1F || OPS[oi].op == 0x25 ||
           OPS[oi].op == 0x26 || OPS[oi].op == 0xA7) {
         // ov == 1 aims at the current object and every other row aims elsewhere: with the operand always
         // equal to idx, entering the tail at 554B (LDX $6D) and at 554D (operand kept) write the same byte.
         static const uint8_t TG[6] = { 0x10, 0x02, 0x1C, 0x06, 0x28, 0x0A };
         r[0x12001 + IP + 1] = (uint8_t)((OPS[oi].op == 0xA7) ? (0x03 + ov) : TG[ov]);
         for (int k = 0; k < 0x40; k++) { r[0x1600 + k] = 0x5A; r[0x1601 + k] = 0x5A; }
         // op 0xA7's indirect source. Values 0..3 are the real facings, but out-of-range values are seeded
         // too: the tail stores A verbatim and does not mask it.
         for (int k = 0; k < 0x40; k++)
           r[0x10200 + k] = (uint8_t)((k & 1) ? 0x5A : ((k / 2 + ov) & 0x07));
       }
       // ---- op 0xE0 is a one-shot guarded by $0117 bit 7, and everything it derives comes from its
       // first operand's high byte, so ov drives that byte and not just the word.
       if (OPS[oi].op == 0xE0) {
         r[0x0117] = (uint8_t)(sv == 0 ? (0x80 | ov) : (ov * 0x11) & 0x7F);   // bit 7 = the guard
         // The high byte feeds three derivations: bit 8 of the `AND #01FF` location, the shifted middle
         // nibble in $0116, and bit 7 OR'd over it. These six give both values of bit 0 and bit 7 and six
         // different middle nibbles, so no two of the three can be confused.
         { static const uint8_t HB[6] = { 0x00, 0x83, 0x1E, 0xA5, 0x71, 0xFF };
           r[0x12001 + IP + 1] = (uint8_t)(0x30 + ov);
           r[0x12001 + IP + 2] = HB[ov]; }
         r[0x12001 + IP + 3] = (uint8_t)(0x5C - ov * 3);
         r[0x12001 + IP + 4] = (uint8_t)(0x90 + ov * 5);
         // $0116 is an output, but TSB is an OR: seed it non-zero so the store-then-OR pair can be told
         // from a single combined store.
         r[0x0116] = (uint8_t)(0x24 + sv);
         r[0x0112] = 0x5A; r[0x0113] = 0x5A; r[0x0114] = 0x5A; r[0x0115] = 0x5A;
         r[0x0119] = 0x5A; r[0x01D9] = 0x5A; r[0x01DA] = 0x5A;
       }
       // ---- op 0xE2 is op 0xE0's guard with four local indices for operands. Every operand names a
       // different local, the array differs byte by byte (the location word's high byte included, so a cut
       // to its bit 0 shows) and the guard takes both values (so a facing read from the wrong local shows).
       if (OPS[oi].op == 0xE2) {
         r[0x0117] = (uint8_t)(sv == 0 ? (0x80 | ov) : (ov * 0x11) & 0x7F);   // 3B9E bit 7 = the guard
         { static const uint8_t O1[6] = { 0x00, 0x07, 0x21, 0x80, 0xC3, 0xFF };   // $7F0200 .. $7F03FE (and 03FF)
           r[0x12001 + IP + 1] = O1[ov];
           r[0x12001 + IP + 2] = (uint8_t)(0x10 + ov * 3);
           r[0x12001 + IP + 3] = (uint8_t)(0x41 + ov * 5);
           r[0x12001 + IP + 4] = (uint8_t)(0xE8 + ov); }
         for (int k = 0; k < 0x200; k++) r[0x10200 + k] = (uint8_t)((k * 13 + (k >> 3) + ov * 7 + sv * 29 + 0x31) & 0xFF);
         r[0x0112] = 0x5A; r[0x0113] = 0x5A; r[0x0114] = 0x5A; r[0x0115] = 0x5A; r[0x0116] = 0x5A;
         r[0x0119] = 0x5A; r[0x01C7] = 0x5A; r[0x01C8] = 0x5A;
       }
       // ---- the poke family (0x4A/0x4B/0x4C/0x4D) all share C0/67E3's 24-bit pointer, so sv drives where
       // the store lands and ov drives what goes through it.
       if (OPS[oi].op == 0x4A || OPS[oi].op == 0x4B ||
           OPS[oi].op == 0x4C || OPS[oi].op == 0x4D) {
         // The destination classes ctFlatAddr24 distinguishes, plus one that leaves WRAM. The last row is
         // the WRAM mirror's final byte and the only row that grades the bank carry on a 16-bit `STA [$D0]`:
         // $7E:FFFF carries to $7F:0000, which the flat image places at fa+1, so it grades nothing; from
         // $00:1FFF the carry reaches $00:2000, a hardware register, so the correct code writes one byte and
         // an fa+1 shortcut corrupts $2000.
         static const int DST[5][2] = { { 0x7E, 0x7E00 }, { 0x7F, 0x7E00 }, { 0x00, 0x1F00 },
                                        { 0xC0, 0x8000 }, { 0x00, 0x1FFF } };
         r[0x12001 + IP + 1] = (uint8_t)(DST[sv][1] & 0xFF);
         r[0x12001 + IP + 2] = (uint8_t)(DST[sv][1] >> 8);
         r[0x12001 + IP + 3] = (uint8_t)DST[sv][0];
         r[0x12001 + IP + 4] = (uint8_t)(0x11 + ov * 0x25);   // literal value / local-var selector
         r[0x12001 + IP + 5] = (uint8_t)(0x93 - ov * 7);      // op 0x4B's high half
         // The $7F0200 word array ops 0x4C/0x4D index. $C0..$FF keeps it clear of the $5A sentinel.
         for (int k = 0; k < 0x200; k++) r[0x10200 + k] = (uint8_t)(0xC0 + ((k * 5 + ov) & 0x3F));
         { static const int PD[] = { 0x7E00, 0x7E01, 0x17E00, 0x17E01, 0x1F00, 0x1F01,
                                     0x1FFF, 0x2000, 0xFFFF, 0x10000 };
           for (int k = 0; k < (int)(sizeof(PD)/sizeof(PD[0])); k++) r[PD[k]] = 0x5A; }
         r[0x01D0] = 0x5A; r[0x01D1] = 0x5A; r[0x01D2] = 0x5A;
         r[0x01D9] = 0x5A; r[0x01DA] = 0x5A;
       }
       // ---- op 0x2E dispatches on its operand's high nibble, so sv picks the arm and ov drives what
       // that arm then measures.
       if (OPS[oi].op == 0x2E) {
         // The default arm is sometimes $90: the selector is `AND #F0`, and with only $40/$50/$80/$20 an
         // `AND #E0` would agree. $90 defaults under #F0 but becomes the blob arm under #E0.
         static const uint8_t HI[5] = { 0x40, 0x50, 0x80, 0x80, 0x20 };
         r[0x12001 + IP + 1] = (uint8_t)((sv == 4 && (ov & 1) ? 0x90 : HI[sv]) | ov);
         // The slot table is sometimes full, and the free slot is not always the first: the allocator walks
         // $0520 in steps of 12 up to $60, and the full-table arm differs from success in the carry alone.
         // TAKEN[ov] is how many leading slots are occupied (8 = full).
         { static const uint8_t TAKEN[6] = { 0, 3, 7, 8, 1, 5 };
           for (int k = 0; k < 8; k++) {
             r[0x0520 + k * 12] = (uint8_t)(k < TAKEN[ov] ? (0x60 + k) : 0x00);
             for (int f = 1; f < 12; f++) r[0x0520 + k * 12 + f] = 0x5A;   // poison the fields
           } }
         // The $80 arm's index and 16-bit length. Length >= 3 keeps `DEC A` x3 out of the 16-bit underflow
         // that would turn one opcode into a 64 KB block move.
         r[0x12001 + IP + 2] = (uint8_t)(0x02 + sv * 2 + ov);             // table index
         // ip+4 is two different operands: the alloc arm reads it as the byte whose nibbles are splatted
         // into $0527/$0528, the blob arm reads ip+3/ip+4 as one 16-bit length. It is seeded per arm.
         if (sv <= 1) {
           r[0x12001 + IP + 4] = (uint8_t)(0x19 + ov * 0x27);             // the nibble-splat source
         } else {
           // sv 3 carries a non-zero high byte, the only thing that grades the 16-bit read.
           int wlen = (sv == 3) ? (0x0103 + ov) : (5 + ov);
           r[0x12001 + IP + 3] = (uint8_t)wlen; r[0x12001 + IP + 4] = (uint8_t)(wlen >> 8);
         }
         if (sv <= 1) r[0x12001 + IP + 3] = (uint8_t)(0x31 + ov);         // just an operand here
         for (int k = 0; k < 0x140; k++)                                  // payload, past the longest
           r[0x12001 + IP + 5 + k] = (uint8_t)(0xC0 + ((k * 3 + ov + sv * 5) & 0x3F));
         for (int k = 0; k < 0x800; k++) r[0x2000 + k] = 0x5A;           // poison both destinations
         r[0x01C1] = 0x5A; r[0x01C2] = 0x5A; r[0x01D9] = 0x5A;
         r[0x01DB] = 0x5A; r[0x01DC] = 0x5A; r[0x01DD] = 0x5A; r[0x01DE] = 0x5A;
         r[0x01C7] = 0x5A; r[0x01C8] = 0x5A;
       }
       // ---- ops 0xD9 / 0xDA release party slots. They ignore $016D entirely, which frees the ii axis
       // to drive something real (see the priority zeroing below).
       if (OPS[oi].op == 0xD9 || OPS[oi].op == 0xDA) {
         static const uint8_t OBJ[3] = { 0x04, 0x08, 0x0C };
         static const uint8_t B7[6][3] = { {0,0,0}, {0,0,1}, {0,1,0},
                                           {1,0,0}, {1,0,1}, {1,1,1} };   // which slots read empty
         // Priorities and $1180 entries across a span wide enough for a 16-bit index, which the write path
         // uses. All non-zero: zero is the completion path's park condition and is applied just below.
         for (int k = 0; k < 0x200; k++) {
           r[0x1C00 + k] = (uint8_t)(((k * 7 + sv * 3 + ov) & 0x1F) + 1);
           // $80..$BF, clear of the $5A poison: these bytes are copied verbatim onto the $7F0580 slot
           // stack, which is poisoned with $5A, so a copy at $40..$7F could store $5A onto $5A.
           r[0x1180 + k] = (uint8_t)(0x80 + ((k * 5 + ov) & 0x3F));
           r[0x1A80 + (k & 0xFF)] = 0x5A; r[0x1A01 + (k & 0xFF)] = 0x5A;
           r[0x1001 + (k & 0xFF)] = 0x5A;
         }
         for (int s = 0; s < 3; s++) {
           r[0x0197 + s * 2] = (uint8_t)(OBJ[s] | (B7[ov][s] ? 0x80 : 0x00));
           // The high bytes are not all zero: slot 0's read index is a 16-bit `A6 LDX $97` while the other
           // four copies zero-extend an 8-bit `AA TAX`, and every $1180 write index is 16-bit; with
           // $0198/$019A/$019C at zero the two forms coincide. Driven by ov, not sv: the only arm that reads
           // slot 0 is phase 0, which sv also selects.
           r[0x0198 + s * 2] = (uint8_t)((ov + s) % 3);
         }
         // ii picks whether one slot's object sits at priority zero. On the completion path that is the
         // park condition, and pairing it with the bit-7 pattern grades the skip: a flagged slot is not
         // tested at all, so a zeroed priority behind a set bit 7 still completes.
         if (ii) r[0x1C00 + OBJ[ov % 3]] = 0x00;
         r[0x01AB] = (uint8_t)(0x10 + ov * 4);                  // the clear block's index
         r[0x011F] = 0x5A;                                      // op 0xD9 zeroes this -- poison
         { static const uint8_t P54[6] = { 0x00, 0x20, 0x40, 0x82, 0x14, 0x68 };
           r[0x0154] = P54[ov]; }                               // ...none of them carrying bit 0
         // The six coordinate bytes. Each pair's two sign bits pick one of four quadrant codes, so the signs
         // are driven from independent bit sources and all four codes occur for each of the three pairs.
         { int src[6] = { ov & 1, (ov >> 1) & 1, (ov >> 2) & 1,
                          sv & 1, (sv >> 1) & 1, ((sv >> 2) ^ (ov & 1)) & 1 };
           for (int k = 0; k < 6; k++)
             r[0x12001 + IP + 1 + k] = (uint8_t)((src[k] ? 0x80 : 0x00) | (0x11 + k * 7 + sv * 3)); }
         if (OPS[oi].op == 0xD9) {
           // CMP #04 / BCS -- 3 and 4 straddle it, so both are in the grid rather than near it.
           static const uint8_t PH[5] = { 0x00, 0x00, 0x03, 0x04, 0x07 };
           r[0x103FC] = PH[sv];
         } else {
           // 0xDA's own latch and counter. CMP #03 / BCS -- 2 and 3 straddle it.
           static const uint8_t L54[5] = { 0, 0, 1, 1, 1 };
           static const uint8_t PH[5]  = { 0x00, 0x00, 0x00, 0x02, 0x03 };
           r[0x0154] = (uint8_t)(r[0x0154] | L54[sv]);
           r[0x103FE] = PH[sv];
         }
         r[0x01AC] = 0x5A; r[0x01AD] = 0x5A;                    // poison -- outputs
         r[0x01D9] = 0x5A; r[0x01DA] = 0x5A; r[0x01DB] = 0x5A; r[0x01DD] = 0x5A;
         r[0x01C3] = 0x5A; r[0x01C4] = 0x5A; r[0x01C7] = 0x5A; r[0x01C8] = 0x5A;
         // $7F0580's slot stack overlaps $7F0C00/$7F0D00/$7F0F00 for large offsets (in the ROM too), so
         // the whole window is poisoned rather than the three rows. It is wide enough that every reachable
         // `prod + dpv` lands inside it; a store past the poison would compare against leftover state.
         for (int k = 0x0500; k < 0x2000; k++) r[0x10000 + k] = 0x5A;
         for (int k = 0; k < 0x60; k++) r[0x13728 + k] = 0x5A;  // the three dest rows, stride $20
       }
       // ---- op 0xF1 has five arms and two lengths, and the arm is picked entirely by the two operands,
       // so sv drives the arm and ov drives everything the arm then measures.
       if (OPS[oi].op == 0xF1) {
         // operand 1 == 0 is arm E, the only two-byte form -- give it exactly one sv row.
         static const uint8_t O1[6] = { 0x37, 0xA5, 0xE0, 0x1F, 0x62, 0xC3 };
         r[0x12001 + IP + 1] = (uint8_t)(sv == 0 ? 0x00 : O1[ov]);
         // operand 2 selects among the other four: 0 / 0x01..0x7F / 0x80 exactly / 0x80|n. 0x80 exactly
         // needs its own row: it is the only value where `AND #7F` yields zero, and it separates the two
         // negative arms (the `BEQ ->3D5F` at 3D52).
         r[0x12001 + IP + 2] = (uint8_t)(sv == 1 ? 0x00 :
                                         sv == 2 ? (0x01 + ov * 0x13) :        // 01..60, all < 80
                                         sv == 3 ? 0x80 :
                                         sv == 4 ? (0x81 + ov * 0x13) : 0x44); // 81..E0, none == 80
         // $0121's low five bits differ from the operand's: arms B and D copy $0122 whole while every other
         // write masks it, so agreeing low bits would land the masked and unmasked stores on the same byte.
         // Indexed by ov+sv so it shares a driver with neither the arm nor the operand.
         static const uint8_t P21[6] = { 0x5C, 0xB3, 0x0E, 0xF1, 0x27, 0xAA };
         r[0x0121] = P21[(ov + sv) % 6];
         // $0BDF is an input on arm E alone (it restores the CGADSUB shadow). It varies, so copying it can be
         // told from storing a constant.
         r[0x0BDF] = (uint8_t)(0x21 + ov);
         // $0118 must not already hold 0x18: TSB is an OR, so a seed containing both bits makes it look like
         // a plain store. These six give neither bit, bit 3 alone, bit 4 alone and three unrelated patterns,
         // which separates |=18 from |=08 and |=10.
         { static const uint8_t P18[6] = { 0x00, 0x05, 0x08, 0x10, 0x22, 0x41 };
           r[0x0118] = P18[ov]; }
         r[0x0122] = 0x5A; r[0x0123] = 0x5A; r[0x0124] = 0x5A;   // poison -- outputs
         r[0x0BE0] = 0x5A; r[0x01D9] = 0x5A;
       }
       // ---- op 0x04's world, gated like op 0x82's. It has six reachable arms across two entry paths, and
       // what selects the path ($7F0980 indexed by the caller) is state no other opcode here touches. All
       // six are driven off the ov/sv grid: ov picks which reject gate is armed and the latch, sv the
       // requested priority, and the target's current priority is set against it so that both sides of
       // the `requested < current` test occur on every arm.
       int latch04 = 0;
       if (OPS[oi].op == 0x04) {
         int tgt = oper;
         latch04 = (ov & 1);
         r[0x10980 + idx] = (uint8_t)((ov & 1) ? 0x01 : 0x00);   // 0 -> fresh arm, 1 -> poll arm
         r[0x12001 + IP + 2] = (uint8_t)((sv << 4) | 0x03);      // operand2 = requested<<4 | fn slot 3
         // The target's current priority, chosen so that `requested == current` (the boundary that
         // separates `>=` from `>` in 614C/614E and 61D4/61D6) occurs: at sv == 2 on the cur == 2 rows and
         // sv == 3 on the cur == 3 rows.
         r[0x1C00 + tgt] = (uint8_t)((ov < 3) ? 0x02 : 0x03);
         // The $1C01 gate sits on ov == 0, not ov == 2: ov selects the target index from OPER[], and
         // OPER[0] is $00. With the gate elsewhere the issue arm (the only arm that reads the function
         // pointer table) would be reached only with target index 0, where tgt*8, tgt*16 and tgt*32 are the
         // same address; with it on ov == 0 the issue arm gets target $02 and the table stride is graded.
         r[0x1C01 + tgt] = (uint8_t)((ov == 0) ? 0x01 : 0x00);   // 6127's gate -- parks, not skips
         r[0x1100 + tgt] = (uint8_t)((ov == 4) ? 0x80 : 0x04);   // 612C / 61B4
         r[0x1000 + tgt] = (uint8_t)((ov == 5) ? 0x80 : 0x00);   // 6131 / 61B9
         r[0x1180 + tgt] = 0xC7; r[0x1181 + tgt] = 0x0E;         // a live IP worth saving to $7F0580
         r[0x1A80 + tgt] = 0x5A; r[0x1A01 + tgt] = 0x5A;         // poison the two mover STZs
         r[0x01DB] = 0x5A; r[0x01DC] = 0x5A; r[0x01DD] = 0x5A;   // ...and every DP byte it stages
         r[0x01DF] = 0x5A; r[0x01E1] = 0x5A; r[0x01E2] = 0x5A;
         r[0x01E3] = 0x5A; r[0x01E4] = 0x5A;
         // The fn-pointer table the issue arm reads, at $7F2001 + operand1*16 + slot*2, seeded injectively
         // (word k holds $1000+k, so every distinct index yields a distinct value): an address-derived fill
         // tests that the port reads the right entry, which catches a stride error. $400 bytes is the whole
         // table (32 objects x 16 words) and stops well short of the script at IP $0500.
         for (int k = 0; k < 0x400; k += 2) {
           r[0x12001 + k]     = (uint8_t)(0x1000 + k);
           r[0x12001 + k + 1] = (uint8_t)((0x1000 + k) >> 8);
         }
       }
       // ---- the loaders' world (ops 0x80/0x81/0x82), gated like op 0x12's and 0x16's mode byte because
       // it is not neutral: it re-points four RAM pointers and poisons sixteen per-object bytes, which must
       // not change the inputs of the other opcodes. The loaders read the ROM through RAM pointers, so
       // without these four bases (as C0/0BB0-0C0E leaves them, all bank $E4) both sides would walk the
       // same wrong table at whatever address the previous case left behind and agree. The table lookups
       // reached through [$AF]/[$B2]/[$B5]/[$B8] (e.g. ctLoaderWalk's `(next - this) >> 2` anim length)
       // need them for all three opcodes: unset, the reads fall outside the ROM and return 0.
       if (OPS[oi].op == 0x80 || OPS[oi].op == 0x81 || OPS[oi].op == 0x82) {
         r[0x01AF] = 0x00; r[0x01B0] = 0x20; r[0x01B1] = 0xE4;
         r[0x01B2] = 0x00; r[0x01B3] = 0x23; r[0x01B4] = 0xE4;
         r[0x01B5] = 0x00; r[0x01B6] = 0x26; r[0x01B7] = 0xE4;
         r[0x01B8] = 0x00; r[0x01B9] = 0x28; r[0x01BA] = 0xE4;
       }
       if (OPS[oi].op == 0x82) {
         // $71 is re-seeded every case: the miss arm advances it by the decompressed size, so left to drift
         // it crosses $FFFF within a few cases and C0/46CA `BRL C0/2E1E` halts the oracle.
         r[0x0171] = 0x00; r[0x0172] = 0x90;                     // inside the $7F:8000-$FFFF heap
         r[0x0173] = (uint8_t)st;                                // the party counter, 4686's arms
         // The dedup cache. sv == 1 plants our id on slot 3 owned by object 8, the hit arm (4629 falls
         // through to the $1280 copy at 4631); every other sv leaves it empty, the miss arm, which runs the
         // real JSL C3/0002. The full arm is not reached: C0/5CB3 BRLs to the halt and never returns, so it
         // is not micro-executable from here; --sweeploader grades it by stopping the oracle short of the call.
         // The staging heap is wiped: the miss arm decompresses a sheet into $7F:8000-$FFFF, and the previous
         // case decompressed the same sheet to the same place, so without the $5A fill a port that
         // decompressed nothing would compare equal on most of it.
         memset(r + 0x18000, 0x5A, 0x8000);
         for (int k = 0; k < 16; k++) { r[0x0920 + k] = 0xFF; r[0x0930 + k] = 0xFF; }
         if (sv == 1) { int rec = 0x24F023 + oper * 5;
                        r[0x0920 + 3] = (uint8_t)(rec < len ? rom[rec] : 0); r[0x0930 + 3] = 0x08;
                        r[0x1280 + 8] = 0xAA; r[0x1281 + 8] = 0xBB; }
         r[0x01E3] = 0x5A; r[0x0300] = 0x5A; r[0x0301] = 0x5A; r[0x0302] = 0x5A;  // poison the
         r[0x0303] = 0x5A; r[0x0304] = 0x5A; r[0x0305] = 0x5A;                    // 6-byte request
         r[0x0306] = 0x5A; r[0x0307] = 0x5A;                                      // + C3/0002's size
         r[0x1B01 + idx] = 0x5A; r[0x1201 + idx] = 0x5A; r[0x1300 + idx] = 0x5A;
         r[0x1380 + idx] = 0x5A; r[0x1381 + idx] = 0x5A;
         r[0x1400 + idx] = 0x5A; r[0x1401 + idx] = 0x5A;
         r[0x1480 + idx] = 0x5A; r[0x1481 + idx] = 0x5A;
         r[0x1500 + idx] = 0x5A; r[0x1501 + idx] = 0x5A;
         r[0x1580 + idx] = 0x5A; r[0x1581 + idx] = 0x5A; r[0x1101 + idx] = 0x5A;
         r[0x0C00 + idx] = 0x5A; r[0x0C01 + idx] = 0x5A; r[0x1200 + idx] = 0x5A;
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
       if (OPS[oi].op == 0x80 || OPS[oi].op == 0x57 || OPS[oi].op == 0x5C || OPS[oi].op == 0x62 ||
           OPS[oi].op == 0x68 || OPS[oi].op == 0x6A || OPS[oi].op == 0x6C || OPS[oi].op == 0x6D) {
         int st80 = r[0x1100 + idx], fol = (r[0x1801 + idx] == 0x12);
         arm80[st80 == 0x80 ? 0 : st80 == 0 ? 1 : st80 == 1 ? (fol ? 2 : 3) : (fol ? 4 : 5)]++;
         if (oper > 6) noStore80++;
       }
       if (OPS[oi].op == 0x04) {
         int adv = ((roIp - IP) & 0xFFFF) != 0, d9 = (r[0x01D9] != 0x5A);
         int a;
         if (!latch04) a = adv ? 1 : (!d9 ? 0 : (r[0x10980 + idx] ? 3 : 2));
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
                  idx, oper, st, work[0x01EE], r[0x01EE], work[0x1801 + idx], work[0x1881 + idx]); } }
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

// CtBuildVelocityPriority (C0/ACFD, the field velocity + priority builder) against micro-execution of the ROM
// routine, compared over the whole 128 KB WRAM image. ACFD is driven directly with seeded inputs: --sweepops
// reaches it only through the two move opcodes, which never take the bounce arm. Arms counted and reported:
//   * both components zero -> the early exit at AD73 that skips position, priority and $DC
//   * $DD == 0 with $DB != 0 -> the AD6F STZ $DE path (which the second copy omits)
//   * $1C80,X bit 0 clear -> the ADFA arm, which has no bounce test
//   * bit 0 set + plane2 bit 7 -> the bounce at AE27, re-entering the second copy at AE37
//   * a second blocked cell on the retry -> AF27, which zeroes both components
//   * $0F80 bit 7 set -> the tile-property priority; clear -> the ADD7 fixed-nibble law
int runSweepAcfd(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  static const int IDX[2] = { 0x02, 0x12 };
  static const int ANG[8] = { 0x00, 0x20, 0x40, 0x7F, 0x80, 0x81, 0xC0, 0xFF };
  static const int SPD[3] = { 0x00, 0x10, 0xFF };
  static const int POS[3] = { 0x0080, 0x17F0, 0xFF40 };      // sub-tile + tile, to move the cell around
  int ok = 0, bad = 0, calls = 0, lost = 0, shown = 0;
  int armZero = 0, armDDzero = 0, armNoGate = 0, armBounce = 0, armDouble = 0, armTile = 0, armFixed = 0;
  for (int ii = 0; ii < 2; ii++)
   for (int ai = 0; ai < 8; ai++)
    for (int si = 0; si < 3; si++)
     for (int pi = 0; pi < 3; pi++)
      for (int fl = 0; fl < 4; fl++) {
        uint8_t* r = s->ram;
        int idx = IDX[ii];
        // The collision planes: a pattern over the whole reachable window, so bit 7 (the bounce trigger)
        // and bit 6 (the priority bit) both vary, in the retry's cell too.
        for (int k = 0; k < 0x2000; k++) r[0x7000 + k] = (uint8_t)((k * 37) ^ (k >> 3) ^ (fl << 6));
        r[0x1D1E] = 0x3F; r[0x1D1F] = 0x3F;                  // the AD99 mask, bounding the cell
        r[0x01EE] = (uint8_t)ANG[ai]; r[0x01EF] = 0x5A;
        r[0x1A00 + idx] = (uint8_t)SPD[si];
        r[0x1800 + idx] = (uint8_t)POS[pi];  r[0x1801 + idx] = (uint8_t)(POS[pi] >> 8);
        r[0x1880 + idx] = (uint8_t)(POS[pi] >> 4); r[0x1881 + idx] = (uint8_t)(POS[pi] >> 12);
        r[0x0F80 + idx] = (uint8_t)((fl & 1) ? 0x80 : 0x25);  // bit7 selects tile-vs-fixed priority
        r[0x1C80 + idx] = (uint8_t)((fl & 2) ? 0x01 : 0x00);  // bit0 gates the bounce test
        // The bounce ring index. The retry's heading is $C0:FE00[$01F8 + 1]; only k = 39 and k = 161 of
        // that table hold $40 or $C0 (X component 0), the only way to reach $DD == 0 on the retry, where
        // the two copies' handling of `STZ $DE` differs. Two of these seeds are chosen to reach them.
        static const int F8SEED[8] = { 0x10, 0x26, 0xA0, 0x3F, 0x7E, 0xC1, 0x05, 0x99 };
        r[0x01F8] = (uint8_t)F8SEED[ai];
        // Poison every byte the routine writes, so a missing write is a mismatch.
        r[0x01D9] = 0x5A; r[0x01DA] = 0x5A; r[0x01DB] = 0x5A; r[0x01DC] = 0x5A; r[0x01DD] = 0x5A;
        r[0x01DE] = 0x5A; r[0x01DF] = 0x5A; r[0x01E0] = 0x5A; r[0x01E1] = 0x5A; r[0x01E5] = 0x5A;
        r[0x1900 + idx] = 0x5A; r[0x1980 + idx] = 0x5A;
        r[0x0C00 + idx] = 0x5A; r[0x0C01 + idx] = 0x5A;
        r[0x016D] = (uint8_t)idx; r[0x016E] = 0x00;
        memcpy(work, r, 0x20000);
        // Tally the arms this seed reaches, from the ROM's own inputs.
        { int e5pre = 0; (void)e5pre;
          if (SPD[si] == 0) armZero++;
          if ((fl & 2) == 0) armNoGate++;
          if (fl & 1) armTile++; else armFixed++; }
        CtBuildVelocityPriority(work, rom, idx);
        // Micro-execute C0/ACFD with the caller's registers (X = idx, A 8-bit, X/Y 16-bit, DP = $0100,
        // DB = $00) and a fake return address.
        s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
        s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = idx; s->cpu->y = 0;
        s->cpu->waiting = false; s->cpu->stopped = false; s->cpu->c = false;
        s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
        s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
        s->cpu->k = 0xC0; s->cpu->pc = 0xACFD;
        if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 400000) < 0) { lost++; continue; }
        calls++;
        // the bounce shows afterwards: the ROM rewrites $01EE and bumps $01F8
        if (r[0x01F8] != (uint8_t)F8SEED[ai]) { armBounce++; if (r[0x01DD] == 0 && r[0x01DB] == 0) armDouble++; }
        if (r[0x01DD] == 0) armDDzero++;
        int diff = 0, at = -1; const char* what = NULL;
        for (int k = 0; k < 0x20000; k++) {
          if (k >= 0x01F4 && k < 0x0200) continue;            // CPU stack headroom
          if (work[k] != r[k]) { diff = 1; at = k; what = "wram"; break; }
        }
        if (!diff) ok++;
        else { bad++;
          if (shown < 12) { shown++;
            printf("  sweepacfd MISMATCH %s at $%05X: C=%02X RO=%02X   idx=%02X ang=%02X spd=%02X pos=%04X fl=%d\n",
                   what, at, work[at], r[at], idx, ANG[ai], SPD[si], POS[pi], fl); } }
      }
  printf("sweepacfd: C0/ACFD (velocity + priority) vs micro-execution -> %d/%d byte-exact over the "
         "WHOLE 128KB image (%d mismatch, %d lost)\n", ok, calls, bad, lost);
  printf("   arms reached: zero-speed %d, $DD==0 %d, no-gate %d, BOUNCE %d (of which double-blocked %d), "
         "tile-prio %d, fixed-prio %d\n", armZero, armDDzero, armNoGate, armBounce, armDouble, armTile, armFixed);
  // A sweep that never reaches the bounce fails.
  if (!armBounce) printf("   WARNING: the BOUNCE arm was never exercised -- this score does not cover it\n");
  CtOracleDestroy(s); free(rom);
  return (bad || !armBounce) ? 1 : 0;
}

// CtMoveDirAngle (C0/ABA2, the field heading builder) against micro-execution of the ROM routine, over the
// whole 128 KB WRAM image. The grid sweeps the four staged bytes ($01F0 curX, $01F1 curY, $01F2 tgtX, $01F3
// tgtY) over values that reach every arm and straddle the unsigned wrap (target $00 from current $FF borrows).
// Only the fake return address $01FE/$01FF is excluded (ABA2 has no JSR), so $01F4/$01F5 are graded: the
// `STA $F4` at AC0D/AC30/AC50 is a 16-bit store.
int runSweepAba2(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  // $00/$01 and $FE/$FF sit on both sides of the unsigned wrap; $1F/$20 and $3F/$40 sit on both
  // sides of the two scale-selector bits, so every BIT #$40 / BIT #$20 edge is crossed.
  static const int V[10] = { 0x00, 0x01, 0x1F, 0x20, 0x3F, 0x40, 0x7F, 0x80, 0xFE, 0xFF };
  int ok = 0, bad = 0, calls = 0, lost = 0, shown = 0;
  int q[4] = { 0, 0, 0, 0 }, arm[3] = { 0, 0, 0 };
  for (int a = 0; a < 10; a++)
   for (int b = 0; b < 10; b++)
    for (int c = 0; c < 10; c++)
     for (int d = 0; d < 10; d++) {
       uint8_t* r = s->ram;
       r[0x01F0] = (uint8_t)V[a]; r[0x01F1] = (uint8_t)V[b];
       r[0x01F2] = (uint8_t)V[c]; r[0x01F3] = (uint8_t)V[d];
       // Poison every byte the routine writes. $01F8 too: the `LDA $F7` loads are 16-bit (M is clear by
       // then) and read $01F8; the masks discard it, and the poison checks that.
       r[0x01EE] = 0x5A; r[0x01EF] = 0x5A; r[0x01F4] = 0x5A; r[0x01F5] = 0x5A;
       r[0x01F6] = 0x5A; r[0x01F7] = 0x5A; r[0x01F8] = 0x5A;
       memcpy(work, r, 0x20000);
       CtMoveDirAngle(work, rom);
       // Micro-execute the ROM routine with the field VM's registers: A 8-bit, X/Y 16-bit (the `TAX` at
       // AC1B/AC3C/AC5D depends on it), DP = $0100, DB = $00.
       s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
       s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
       s->cpu->waiting = false; s->cpu->stopped = false; s->cpu->c = false;
       s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
       s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
       s->cpu->k = 0xC0; s->cpu->pc = 0xABA2;
       if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 100000) < 0) { lost++; continue; }
       calls++;
       // tally the arms the ROM actually took, from its own outputs
       { int base = r[0x01EE] & 0xC0; int f6 = r[0x01F6], f7 = r[0x01F7];
         q[base >> 6]++;
         if ((f6 & 0x40) || (f7 & 0x40)) arm[0]++; else if ((f6 & 0x20) || (f7 & 0x20)) arm[1]++; else arm[2]++; }
       int diff = 0, at = -1;
       for (int k = 0; k < 0x20000; k++) {
         if (k >= 0x01FE) { if (k < 0x0200) continue; }    // only the fake return address
         if (work[k] != r[k]) { diff = 1; at = k; break; }
       }
       if (!diff) ok++;
       else { bad++;
         if (shown < 12) { shown++;
           printf("  sweepaba2 MISMATCH at $%05X: C=%02X RO=%02X   cur=(%02X,%02X) tgt=(%02X,%02X)  $01EE C=%02X RO=%02X\n",
                  at, work[at], r[at], V[a], V[b], V[c], V[d], work[0x01EE], r[0x01EE]); } }
     }
  // Phase 2: exhaustive. The outputs depend only on the two (delta, borrow) pairs of the `SEC / SBC` on
  // $01F0-$01F3. Per axis that is 511 combinations: 256 without a borrow (cur $00, tgt d) and 255 with one
  // (cur $FF, tgt < $FF), so 511^2 covers them all. Phase 1's whole-image compare found which bytes the
  // routine writes, so this phase compares only those.
  int ok2 = 0, bad2 = 0, shown2 = 0;
  static const int TOUCH[7] = { 0x01EE, 0x01EF, 0x01F4, 0x01F5, 0x01F6, 0x01F7, 0x01F8 };
  for (int yi = 0; yi < 511; yi++)
   for (int xi = 0; xi < 511; xi++) {
     uint8_t* r = s->ram;
     int cy = (yi < 256) ? 0x00 : 0xFF, ty = (yi < 256) ? yi : ((yi - 256 + 1) - 1) & 0xFF;
     int cx = (xi < 256) ? 0x00 : 0xFF, tx = (xi < 256) ? xi : ((xi - 256 + 1) - 1) & 0xFF;
     r[0x01F0] = (uint8_t)cx; r[0x01F1] = (uint8_t)cy;
     r[0x01F2] = (uint8_t)tx; r[0x01F3] = (uint8_t)ty;
     for (int k = 0; k < 7; k++) r[TOUCH[k]] = 0x5A;
     memcpy(work, r, 0x20000);
     CtMoveDirAngle(work, rom);
     s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
     s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
     s->cpu->waiting = false; s->cpu->stopped = false; s->cpu->c = false;
     s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
     s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
     s->cpu->k = 0xC0; s->cpu->pc = 0xABA2;
     if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 100000) < 0) { lost++; continue; }
     int d2 = 0;
     for (int k = 0; k < 7; k++) if (work[TOUCH[k]] != r[TOUCH[k]]) { d2 = TOUCH[k]; break; }
     if (!d2) ok2++;
     else { bad2++;
       if (shown2 < 8) { shown2++;
         printf("  sweepaba2 PHASE2 MISMATCH at $%05X: C=%02X RO=%02X   cur=(%02X,%02X) tgt=(%02X,%02X)\n",
                d2, work[d2], r[d2], cx, cy, tx, ty); } }
   }
  printf("sweepaba2: C0/ABA2 (heading builder) vs micro-execution -> %d/%d byte-exact over the WHOLE "
         "128KB image (%d mismatch, %d lost)\n", ok, calls, bad, lost);
  printf("   phase 2, EXHAUSTIVE over all 511x511 (delta,borrow) pairs -> %d/%d exact (%d mismatch)\n",
         ok2, ok2 + bad2, bad2);
  bad += bad2;
  printf("   quadrants reached: +Y+X %d, +Y-X %d, -Y-X %d, -Y+X %d | scale arms: >>2 %d, >>1 %d, none %d\n",
         q[0], q[1], q[2], q[3], arm[0], arm[1], arm[2]);
  // A grid that misses a quadrant or a scale arm fails.
  { int gap = 0;
    for (int i = 0; i < 4; i++) if (!q[i]) gap = 1;
    for (int i = 0; i < 3; i++) if (!arm[i]) gap = 1;
    if (gap) { printf("   WARNING: an arm was never exercised -- this score does not cover it\n"); return 1; } }
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --sweepvram: the C0/B1B2 VRAM upload. Compares all 64 KB of VRAM after the oracle's channel-7 DMAs against a
// buffer the port filled.
int runSweepVram(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000], myVram[0x10000];
  // Each row is one queue shape: {entries, dstA, srcA, lenA, dstB, srcB, lenB}. They cover an odd length
  // (mode 1 ends mid-pair and the word address does not advance), a destination near the top of VRAM (the
  // word address is 15-bit), a length of zero ($10000 bytes on hardware) and a flag with a zero low byte
  // and a non-zero high one (the walk reads it 8-bit and stops).
  struct { int n, dA, sA, lA, dB, sB, lB, flagHi; } Q[] = {
    { 1, 0x0000, 0x3800, 0x0100, 0x0080, 0x3900, 0x0100, 0 },
    { 3, 0x0200, 0x3800, 0x0040, 0x0240, 0x3A00, 0x0080, 0 },
    { 1, 0x0400, 0x3801, 0x0021, 0x0420, 0x3B00, 0x0007, 0 },   // odd lengths
    { 1, 0x7FE0, 0x3C00, 0x0100, 0x7FF0, 0x3D00, 0x0100, 0 },   // wraps the 15-bit word address
    { 1, 0x1000, 0x8000, 0x0000, 0x1000, 0x8000, 0x0010, 0 },   // lenA = 0 -> $10000 bytes
    { 0, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0 },   // empty queue: only the gate clear
    { 1, 0x0600, 0x3800, 0x0100, 0x0680, 0x3900, 0x0100, 1 },   // flag = $0100: low byte 0 -> stop
  };
  int ok = 0, bad = 0, calls = 0, lost = 0, shown = 0;
  for (int qi = 0; qi < (int)(sizeof(Q)/sizeof(Q[0])); qi++) {
    uint8_t* r = s->ram;
    for (int k = 0; k < 0x8000; k++) r[0x10000 + 0x3800 + (k & 0x7FFF)] = (uint8_t)(0x31 + k * 0x0B);
    for (int k = 0; k < 0x20; k++) { r[0x0940 + k] = 0; r[0x0950 + k] = 0; r[0x0960 + k] = 0;
                                     r[0x0970 + k] = 0; r[0x0980 + k] = 0; r[0x0990 + k] = 0;
                                     r[0x09A0 + k] = 0; }
    for (int e = 0; e < Q[qi].n; e++) {
      int x = e * 2, bump = e * 0x40;
      #define QW(t, v) do { r[(t) + x] = (uint8_t)(v); r[(t) + x + 1] = (uint8_t)((v) >> 8); } while (0)
      QW(0x0950, (Q[qi].dA + bump) & 0xFFFF); QW(0x0940, Q[qi].sA); QW(0x0980, Q[qi].lA);
      QW(0x0970, (Q[qi].dB + bump) & 0xFFFF); QW(0x0960, Q[qi].sB); QW(0x0990, Q[qi].lB);
      r[0x09A0 + x] = (uint8_t)(Q[qi].flagHi ? 0x00 : 0x01);
      r[0x09A1 + x] = (uint8_t)(Q[qi].flagHi ? 0x01 : 0x00);
      #undef QW
    }
    memset(s->ppu->vram, 0xA5, 0x10000);
    memset(myVram, 0xA5, 0x10000);
    memcpy(work, r, 0x20000);
    CtAnimUploadFlush(work, myVram);
    // B1B2 opens with REP #20 / LDA #0900 / TCD, so it installs its own DP; DB = $00 reaches both
    // WRAM and the $21xx/$43xx registers.
    s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
    s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
    s->cpu->waiting = false; s->cpu->stopped = false;
    s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
    s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
    s->cpu->k = 0xC0; s->cpu->pc = 0xB1B2;
    if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 2000000) < 0) { lost++; continue; }
    calls++;
    int diff = 0, at = -1;
    for (int k = 0; k < 0x20; k++) if (work[0x09A0 + k] != r[0x09A0 + k]) { diff = 1; at = 0x09A0 + k; break; }
    // LakeSnes keeps VRAM as 32768 16-bit words: compare it through a byte pointer.
    const uint8_t* ov = (const uint8_t*)s->ppu->vram;
    if (!diff) for (int k = 0; k < 0x10000; k++)
      if (myVram[k] != ov[k]) { diff = 1; at = -2 - k; break; }
    if (!diff) ok++;
    else { bad++;
      if (shown < 8) { shown++;
        if (at <= -2) printf("  B1B2 shape%d: VRAM differs at $%04X  C=%02X RO=%02X\n",
                             qi, -2 - at, myVram[-2 - at], ov[-2 - at]);
        else          printf("  B1B2 shape%d: $%04X  C=%02X RO=%02X\n", qi, at, work[at], r[at]); } }
  }
  printf("sweepvram: CtAnimUploadFlush vs micro-executed C0/B1B2 -> %d/%d byte-exact incl. all 64KB VRAM (%d mismatch, %d lost)\n",
         ok, calls, bad, lost);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// The scene-entry init chain: C0/6F79, C0/E935, C0/B204 and C0/A7E9, four of the eight routines C0/56B0 runs on
// a scene load, against CtObjSceneInit. They precede the animation tree: C0/A9CD links an object only if
// $0E01,X is negative, which only C0/B204 sets. Three write through the WRAM port ($2180, DP = $2100) and one
// ends with three chained MVNs.
int runSweepInit(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  static const int NOBJ[] = { 1, 4, 0x14, 0x40 };     // A7E9 is driven by $7F2000, not a fixed length
  static const int POISON[] = { 0x5A, 0x00 };         // a fill routine must not depend on the prior value
  static const uint16_t SEQ[] = { 0x6F79, 0xE935, 0xB204, 0xA7E9 };   // C0/56B0's order
  int ok = 0, bad = 0, calls = 0, lost = 0, shown = 0;
  for (int ni = 0; ni < 4; ni++)
   for (int pi = 0; pi < 2; pi++) {
     uint8_t* r = s->ram;
     for (int k = 0; k < 0x100; k++) { r[0x0B00 + k] = (uint8_t)POISON[pi];
                                       r[0x0E00 + k] = (uint8_t)POISON[pi];
                                       r[0x0F00 + k] = (uint8_t)POISON[pi]; }
     r[0x12000] = (uint8_t)NOBJ[ni]; r[0x12001] = 0x00;      // $7F2000 = flat offset 0x10000 + 0x2000
     memcpy(work, r, 0x20000);
     CtObjSceneInit(work, NOBJ[ni]);
     int died = 0;
     for (int q = 0; q < 4 && !died; q++) {
       s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
       s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
       s->cpu->waiting = false; s->cpu->stopped = false;
       s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
       s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
       s->cpu->k = 0xC0; s->cpu->pc = SEQ[q];
       if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 400000) < 0) died = 1;
     }
     if (died) { lost++; continue; }
     calls++;
     int diff = 0, at = -1;
     for (int k = 0; k < 0x100 && !diff; k++) {
       if (work[0x0B00 + k] != r[0x0B00 + k]) { diff = 1; at = 0x0B00 + k; }
       else if (work[0x0E00 + k] != r[0x0E00 + k]) { diff = 1; at = 0x0E00 + k; }
       else if (work[0x0F00 + k] != r[0x0F00 + k]) { diff = 1; at = 0x0F00 + k; }
     }
     if (!diff) ok++;
     else { bad++;
       if (shown < 8) { shown++;
         printf("  INIT mism nobj%02X poison%02X: first at $%04X  C=%02X RO=%02X\n",
                NOBJ[ni], POISON[pi], at, work[at], r[at]); } }
   }
  printf("sweepinit: CtObjSceneInit vs micro-executed C0/6F79+E935+B204+A7E9 -> %d/%d byte-exact (%d mismatch, %d lost)\n",
         ok, calls, bad, lost);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// C2/2F94, the overworld music-zone object (the fade -> wait -> play cycle that swaps the music when the player
// enters another region), micro-executed state by state against CtWorldMusicObj + CtWorldSoundRequest over
// every byte the machine touches. The states are seeded: on world 0 no reachable cell lets the player walk
// across a region boundary.
int runSweepOwMusic(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  uint8_t* r = s->ram;
  static uint8_t work[0x20000];
  enum { B = 0x0EB0 };                               // the block the music object occupies on world 0
                                                     // (an enum: WATCH's initialiser needs a constant)
  // Every byte the machine reads or writes.
  static const int WATCH[] = { 0x00EB, 0x02AE, 0x1BE8, 0x1BE9, 0x1BEA, 0x1BEB, 0x1BEC, 0x1BED, 0x1BEE,
                               0x1E00, 0x1E01, 0x1E02, 0x1E03, B + 2, B + 3, B + 4 };
  const int NW = (int)(sizeof WATCH / sizeof WATCH[0]);
  static const uint8_t ST[]   = { 0, 1, 2, 3 };
  static const uint8_t CTR[]  = { 0x00, 0x3B, 0x3C, 0xFF };      // straddle the 60-frame threshold
  static const uint8_t PEND[] = { 0x00, 0x01, 0xFF };            // idle / staged / posting
  static const uint8_t MODE[] = { 0x00, 0x01, 0x03, 0x07 };      // $027C: in and out of {0,1,7}
  static const uint8_t SHAD[] = { 0x01, 0x1E };                  // $02AE against the region's song
  static const uint8_t ED[]   = { 0x00, 0x01 };                  // $7F01ED
  // A position axis, so the row's `- 1` (the DEC A) is graded; rowDisc counts the seeds where the row and the
  // row above differ, and the mode fails on zero.
  // Note: the columns must be even. The seeded grid steps 0x150 per row (+0x50 a byte), which moves only the
  // high nibble, so on an odd column row and row - 1 give the same region.
  static const uint16_t POSX[] = { 0x0140, 0x0280, 0x03A0 };     // cols 20, 40, 58 (even)
  static const uint16_t POSY[] = { 0x0120, 0x0208, 0x0311 };
  int ok = 0, bad = 0, calls = 0, lost = 0, shown = 0, hitPlay = 0, hitFade = 0, hitStop = 0;
  int rowDisc = 0, gateOk = 0, gateBad = 0, gateRefused = 0;
  for (int i = 0; i < 3072; i++) r[0x7200 + i] = (uint8_t)((i * 7 + 1) & 0xFF);   // a real-looking grid
  for (int i = 0; i < 16; i++) r[0x1B9B + i] = (uint8_t)(i == 0 ? 0x01 : i == 1 ? 0x1E : 0x3C);
  for (int a = 0; a < 4; a++) for (int b = 0; b < 4; b++) for (int c = 0; c < 3; c++)
   for (int d = 0; d < 4; d++) for (int e = 0; e < 2; e++) for (int f = 0; f < 2; f++)
    for (int g = 0; g < 3; g++) {
      r[B + 0] = 0x94; r[B + 1] = 0x2F;                          // the class word = the handler
      r[B + 2] = ST[a]; r[B + 3] = CTR[b]; r[B + 4] = 0;
      r[0x1BEC] = PEND[c]; r[0x1BED] = 0; r[0x1BEE] = 0;
      r[0x027C] = MODE[d]; r[0x027E] = 0;
      r[0x02AE] = SHAD[e]; r[0x29AE] = 0x1E; r[0x101ED] = ED[f];
      r[0x0283] = (uint8_t)POSX[g]; r[0x0284] = (uint8_t)(POSX[g] >> 8);
      r[0x0285] = (uint8_t)POSY[g]; r[0x0286] = (uint8_t)(POSY[g] >> 8);
      { int cc = POSX[g] >> 4, rr = POSY[g] >> 4;                 // does the DEC A matter at this spot?
        if (CtWorldRegion(r, cc, rr - 1) != CtWorldRegion(r, cc, rr)) rowDisc++; }
      r[0x00EB] = 0x01;
      r[0x1BE8] = r[0x1BE9] = r[0x1BEA] = r[0x1BEB] = 0xA5;      // poison the staging
      r[0x1E00] = r[0x1E01] = r[0x1E02] = r[0x1E03] = 0xA5;
      r[0x004E] = (uint8_t)B; r[0x004F] = (uint8_t)(B >> 8);   // $4E = the block base, as C2/053C sets it
      memcpy(work, r, 0x20000);
      int keep = CtWorldMusicObj(work, B);
      // The handler is called directly: C2/0535 is the object loop's body and would run on into the following
      // blocks. The dispatcher's contract (INC $0003,X on CLC, class := 0 on SEC, C2/0543-054E) is the caller's,
      // so the carry is compared instead. Entry state as the dispatcher leaves it: SEP #20 at C2/053A, X 16-bit,
      // DP and DB zero.
      CtCallSetup in = { 0xC22F94, 0, (uint16_t)B, 0, 0x0000, 0x0000, 1, 0, 0, 0, 200000 };
      CtCallResult out;
      if (!CtOracleCallRoutine(s, &in, &out)) { lost++; continue; }
      calls++;
      int romKeep = (out.regs.p & 1) ? 0 : 1;                  // CLC = keep, SEC = kill
      if (work[0x1E00] == 0x10) hitPlay++;
      if (work[0x1E00] == 0x81 && work[0x1E01] == 0x0C) hitFade++;
      if (work[0x1E00] == 0x81 && work[0x1E01] == 0x00) hitStop++;
      int diff = (keep != romKeep);
      for (int k = 0; k < NW; k++) if (work[WATCH[k]] != r[WATCH[k]]) diff = 1;
      if (!diff) ok++;
      else { bad++; if (shown < 8) { shown++;
        printf("  2F94 mism st=%d ctr=%02X pend=%02X mode=%02X shad=%02X ed=%d keep C=%d RO=%d:",
               ST[a], CTR[b], PEND[c], MODE[d], SHAD[e], ED[f], keep, romKeep);
        for (int k = 0; k < NW; k++) if (work[WATCH[k]] != r[WATCH[k]])
          printf(" %04X C=%02X RO=%02X", WATCH[k], work[WATCH[k]], r[WATCH[k]]);
        printf("\n"); } }
    }
  // Phase 2: C2/2ED9 on its own. Through the handler its priority compare is unreachable (every state writes
  // $1BED = 0 first, so `$1BEE < $1BED` is false); this cross product reaches it.
  for (int pe = 0; pe < 3; pe++) for (int nd = 0; nd < 4; nd++) for (int pd = 0; pd < 4; pd++) {
    r[0x1BEC] = PEND[pe]; r[0x1BED] = (uint8_t)nd; r[0x1BEE] = (uint8_t)pd;
    r[0x1BE8] = 0x10; r[0x1BE9] = 0x2A; r[0x1BEA] = 0xFF; r[0x1BEB] = 0x80;
    r[0x1E00] = r[0x1E01] = r[0x1E02] = r[0x1E03] = 0xA5;
    memcpy(work, r, 0x20000);
    int acc = CtWorldSoundRequest(work);
    CtCallSetup in2 = { 0xC22ED9, 0, 0, 0, 0x0000, 0x0000, 1, 0, 0, 0, 200000 };
    CtCallResult o2;
    if (!CtOracleCallRoutine(s, &in2, &o2)) { lost++; continue; }
    int romAcc = (o2.regs.p & 1) ? 0 : 1;
    if (!romAcc) gateRefused++;
    int bad2 = (acc != romAcc);
    for (int k = 0; k < NW; k++) if (work[WATCH[k]] != r[WATCH[k]]) bad2 = 1;
    if (bad2) { gateBad++; if (shown < 8) { shown++;
      printf("  2ED9 mism pend=%02X new=%d pending=%d: acc C=%d RO=%d\n", PEND[pe], nd, pd, acc, romAcc); } }
    else gateOk++;
  }
  printf("sweepowmusic: CtWorldSoundRequest vs micro-executed C2/2ED9 -> %d/%d byte-exact "
         "(%d mismatch), %d of them REFUSED so the $1BEC/$1BED/$1BEE gate is graded\n",
         gateOk, gateOk + gateBad, gateBad, gateRefused);
  printf("sweepowmusic: CtWorldMusicObj vs micro-executed C2/2F94 -> %d/%d byte-exact over %d watched "
         "addresses (%d mismatch, %d lost); arms reached: fade $81/$0C %d, play $10 %d, stop $81/$00 %d\n",
         ok, calls, NW, bad, lost, hitFade, hitPlay, hitStop);
  printf("sweepowmusic: %d of %d seeds sit where the row and the row ABOVE are DIFFERENT regions, so "
         "the `- 1` at C2/2FFE is graded\n", rowDisc, calls);
  // Coverage assertions: a zero means an arm went unreached.
  int armsOk = hitFade && hitPlay && hitStop && rowDisc && gateRefused;
  if (!armsOk) printf("sweepowmusic: FAIL -- an arm was never reached, the grid is blind\n");
  bad += gateBad;
  CtOracleDestroy(s); free(rom);
  return (bad || !armsOk) ? 1 : 0;
}

