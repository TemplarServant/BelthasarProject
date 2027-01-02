// The field engine's micro-execution sweeps, moved out of main.c unchanged (docs/ROADMAP.md D8; the modes are
// listed in docs/DEBUG_SURFACE.md). Each grades a port routine against the ROM's by micro-execution on the oracle.
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include "ct_cpu_infra.h"
#include "dma.h"
#include "ct_shadow.h"
#include "harness_drive.h"
#include "ct_vm.h"
#include "move.h"
#include "collision.h"
#include "world.h"
#include "statehandler.h"
#include "harness_sweep_field.h"
#include "field_ram.h"
#include "battle_ram.h"
#include "menu_ram.h"
#include "field_vm.h"
#include "room_runner.h"

// NPC collision: CtCollisionActorMovable against the ROM's C0/5B95 by micro-execution. 5B95's actor-box
// handlers are not reached in live play (the $1C80 & 2 gate is off in the traces), so a synthetic two-actor
// table (mover + one solid candidate, gate on) sweeps the facing and the candidate's offset across the
// 0x100 box boundary, with candIdx both above and below moverIdx (the carry from CPX). The ROM's 5B95 runs
// by micro-execution (DP = 0, sentinel return) and its carry (blocked) is diffed with the port.
static void sa_setActor(uint8_t* r, int idx, int active, int solid, int inactiveHi, int x, int y) {
  r[0x0F00 + idx] = (uint8_t)active; r[FV_OBJ_STATE + idx] = (uint8_t)(inactiveHi ? 0x80 : 0x00);
  r[FV_OBJ_SOLID + idx] = (uint8_t)(solid ? 0x01 : 0x00);
  r[MR_FIELD_OBJ_X + idx] = (uint8_t)x; r[MR_FIELD_OBJ_X + 1 + idx] = (uint8_t)(x >> 8);
  r[MR_FIELD_OBJ_Y + idx] = (uint8_t)y; r[MR_FIELD_OBJ_Y + 1 + idx] = (uint8_t)(y >> 8);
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
          r[FV_SCRIPT_IMAGE] = 3;                                  // $7F2000 = 3 -> scan idx 6,4,2
          sa_setActor(r, M, 1, 0, 0, moverX, moverY);      // mover (active)
          r[FV_OBJ_COLLISION_FLAGS + M] = 0x02; r[FV_OBJ_FACING + M] = (uint8_t)facing;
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
         r[FV_OBJ_FACING + idx] = (uint8_t)FACE[fi];
         r[FV_OBJ_ANIM_FACING_STRIDE + idx] = (uint8_t)B1480[ai]; r[FV_OBJ_ANIM_FACING_STRIDE + 1 + idx] = (uint8_t)(B1480[ai] >> 8);
         r[FV_OBJ_ANIM_SEQ_BASE + idx] = (uint8_t)B1500[bi]; r[FV_OBJ_ANIM_SEQ_BASE + 1 + idx] = (uint8_t)(B1500[bi] >> 8);
         r[FV_OBJ_ANIM_PLAY + idx] = (uint8_t)cfg;
         // Note: the two sequence counters must differ, or `cfg == 2 ? $1781 : $1680` could not be told
         // from reading either one always. MOD2 differs at every index, so CB8D's choice is observable; the
         // report asserts the split below.
         r[FV_OBJ_ANIM_ONCE_ID + idx] = (uint8_t)MOD2[mi];               // cfg==2 reads $1781 (CB8D)
         r[FV_OBJ_ANIM_MODE + idx] = (uint8_t)MOD[mi];                // else $1680 (CBB1)
         r[FV_OBJ_ANIM_PHASE + idx] = (uint8_t)PH[pi];
         r[FV_OBJ_ANIM_OP_STATE + idx] = (uint8_t)REP[(fi + ai + bi + mi + pi) % NR];   // $7F0B01 ping-pong state
         memcpy(work, r, 0x20000);
         int my = CtFieldFrameLookup(work, rom, len, idx);
         int myPh = work[FV_OBJ_ANIM_PHASE + idx];                     // the CBBB sentinel writeback
         // micro-execute C0/CB3A. DP = $0100 (the field frame's, C0/0018 LDA #0100 / TCD); the
         // caller sets $D8 = 0xE4 at CBEE before entering, so seed it.
         s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
         s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->y = 0;
         s->cpu->x = (uint16_t)idx;
         s->cpu->waiting = false; s->cpu->stopped = false;
         s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
         r[0x01D8] = 0xE4;                                  // $D8 with DP=$0100
         r[FR_CURRENT_OBJECT] = (uint8_t)idx;                          // $6D
         s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
         s->cpu->k = 0xC0; s->cpu->pc = 0xCB3A;
         int opsr = CtOracleRunToPC(s, 0xC0, 0xFFFE, 8000);
         if (opsr < 0) { lost++; continue; }
         int oc = s->cpu->c ? 1 : 0, oa = s->cpu->a & 0xFF, oph = r[FV_OBJ_ANIM_PHASE + idx];
         calls++;
         // Carry clear is the mode-2 repeat path (C0/CBA4-CBB0: `LDA $7F0B01,X / DEC A / ... / CLC / RTS`),
         // the ROM saying "do not commit this frame". CtFieldFrameLookup returns a byte with no commit
         // signal (move.c defers the cfg == 2 ping-pong), so these get their own pinned count instead of
         // being scored as mismatches; porting the repeat path moves it.
         if (!oc) noc++;
         int myRep = work[FV_OBJ_ANIM_OP_STATE + idx], oRep = r[FV_OBJ_ANIM_OP_STATE + idx];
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
    r[FV_OBJ_ANIM_TIMER + idx] = (uint8_t)TMR[ti];
    r[FV_OBJ_STATE + idx] = (uint8_t)ST[si];
    r[FV_ANIM_QUEUE_HEAD] = (uint8_t)Q76[i76];                 // DP = $0100, so $76 is at $7E0176
    r[FV_ANIM_QUEUE_TAIL] = (uint8_t)Q77[i77];
    r[FV_JOINER_ANIMATES_FIRST] = (uint8_t)F78[i78];
    r[FV_OBJ_ANIM_QUEUE_NEXT + idx] = (uint8_t)LNK[il];
    r[FV_OBJ_ANIM_QUEUE_NEXT + other] = 0xFF;                      // the peer starts unlinked, so a link into it shows
    r[FV_OBJ_ANIM_PLAY + idx] = (uint8_t)mode;
    r[FV_OBJ_ANIM_MODE + idx] = (uint8_t)MOD[di];            // mode 0/1 reads $1680 (CA18)
    r[FV_OBJ_ANIM_ONCE_ID + idx] = (uint8_t)(MOD[di] + 1);      // mode 2/3 reads $1781 (CA13) -- different, so a
    r[0x1580 + idx] = (uint8_t)BASE[bi];           //   mis-selection cannot hide behind a shared value
    r[0x1581 + idx] = (uint8_t)(BASE[bi] >> 8);
    r[FV_OBJ_ANIM_PHASE + idx] = (uint8_t)PH[pi];
    r[FV_OBJ_ANIM_OP_STATE + idx] = (uint8_t)REP[ri];
    memcpy(work, r, 0x20000);
    CtAnimTimerTick(work, rom, len, idx);
    // micro-execute C0/C98A with the field frame's DP ($0100) and DB $7E.
    s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
    s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->y = 0;
    s->cpu->x = (uint16_t)idx;
    s->cpu->waiting = false; s->cpu->stopped = false;
    s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
    r[FR_CURRENT_OBJECT] = (uint8_t)idx;                      // $6D = the actor index the routine re-latches at CA09
    s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
    s->cpu->k = 0xC0; s->cpu->pc = 0xC98A;
    if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 8000) < 0) { lost++; continue; }
    calls++;
    int aB = work[FV_OBJ_ANIM_TIMER + idx] != r[FV_OBJ_ANIM_TIMER + idx] || work[FV_OBJ_ANIM_PHASE + idx] != r[FV_OBJ_ANIM_PHASE + idx]
          || work[FV_OBJ_ANIM_OP_STATE + idx] != r[FV_OBJ_ANIM_OP_STATE + idx];
    int qB = work[FV_OBJ_ANIM_QUEUE_NEXT + idx] != r[FV_OBJ_ANIM_QUEUE_NEXT + idx] || work[FV_OBJ_ANIM_QUEUE_NEXT + other] != r[FV_OBJ_ANIM_QUEUE_NEXT + other]
          || work[FV_ANIM_QUEUE_HEAD] != r[FV_ANIM_QUEUE_HEAD] || work[FV_ANIM_QUEUE_TAIL] != r[FV_ANIM_QUEUE_TAIL] || work[FV_JOINER_ANIMATES_FIRST] != r[FV_JOINER_ANIMATES_FIRST];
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
               work[FV_OBJ_ANIM_TIMER+idx], work[FV_OBJ_ANIM_PHASE+idx], work[FV_OBJ_ANIM_OP_STATE+idx], work[FV_OBJ_ANIM_QUEUE_NEXT+idx],
               work[FV_OBJ_ANIM_QUEUE_NEXT+other], work[FV_ANIM_QUEUE_HEAD], work[FV_ANIM_QUEUE_TAIL], work[FV_JOINER_ANIMATES_FIRST],
               r[FV_OBJ_ANIM_TIMER+idx], r[FV_OBJ_ANIM_PHASE+idx], r[FV_OBJ_ANIM_OP_STATE+idx], r[FV_OBJ_ANIM_QUEUE_NEXT+idx],
               r[FV_OBJ_ANIM_QUEUE_NEXT+other], r[FV_ANIM_QUEUE_HEAD], r[FV_ANIM_QUEUE_TAIL], r[FV_JOINER_ANIMATES_FIRST]); }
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
    r[FV_OBJ_STATE + idx] = (uint8_t)ST[si];
    r[FV_OBJ_VISIBLE + idx] = (uint8_t)EN[ei];
    r[0x0F00 + idx] = (uint8_t)WIN[wi];
    r[FV_OBJ_CLASS + idx] = (uint8_t)CLS[ci];
    r[FV_OBJ_ANIM_PLAY + idx] = (uint8_t)MODE[mi];
    r[0x0F01 + idx] = (uint8_t)CUR[fi];
    r[FV_OBJ_FACING + idx] = (uint8_t)FACE[ai];
    r[FV_OBJ_STATIC_FRAME + idx] = 0x14;                           // the $1780==3 static pose
    r[FV_OBJ_ANIM_PHASE + idx] = 1;  r[FV_OBJ_ANIM_MODE + idx] = 0;  r[FV_OBJ_ANIM_ONCE_ID + idx] = 0;
    r[FV_OBJ_ANIM_OP_STATE + idx] = 1;                             // $7F0B01 -- the mode-2 ping-pong state
    for (int k = 0; k < 4; k++) r[FV_ARENA_OWNER + k] = (uint8_t)(POOL[pi] >> (24 - k * 8));
    // The tile half's inputs. A fresh-boot oracle leaves the sprite pointer tables zero, which sends
    // C0/E687's bank dispatch into the C0/E6B6 copier, whose `STA $000n,Y` writes reach bank 0 (the DMA
    // registers); bank $D2 selects the C0/E7BC copier and keeps every fetch in ROM. $CF and $CD are varied
    // so that C0/E687 also falls through to the C0/E6B6 arm (which reads bank $D5 hardcoded, ignoring $CF),
    // C0/E534's `[$CD],Y` can disagree with it, and E691's 16-bit `ADC $CD` wraps: $D6 reaches the
    // fallback, $F000 + a high tile index the wrap.
    static const int GBANK[4] = { 0xD2, 0xD6, 0xD3, 0xD4 };
    r[FV_OBJ_GFX_BANK + idx] = (uint8_t)GBANK[pi];
    r[FV_OBJ_GFX_ADDR + idx] = 0x00; r[FV_OBJ_GFX_ADDR + 1 + idx] = (uint8_t)((nb & 1) ? 0xF0 : 0x00);   // $CD
    // The record base is varied so the sweep reaches records with a negative X displacement and a Y
    // displacement >= $E8, which grade the +2/+3 sign extension and the >= $E8 priority split.
    r[FV_OBJ_ASM_BANK + idx] = 0xD2;
    r[FV_OBJ_ASM_ADDR + idx] = (uint8_t)(ai * 0x40); r[FV_OBJ_ASM_ADDR + 1 + idx] = (uint8_t)(fi * 0x11);
    // $0D00's low byte == $68 selects class 2's alternate staging geometry (D520/D52D/D539), a different
    // interleave of the same 48 tiles; three of its six legs need it.
    r[0x0D00 + idx] = (uint8_t)(ai == 1 ? 0x68 : 0x40 + ai * 2);
    r[0x0D01 + idx] = (uint8_t)(ai & 1);
    r[FV_OBJ_PALETTE + idx] = (uint8_t)((ai * 2) & 0x0E);
    r[FV_OBJ_PRIO + idx] = (uint8_t)(0x10 * (ai & 3)); r[FV_OBJ_PRIO + 1 + idx] = (uint8_t)(0x30 - 0x10 * (ai & 3));
    r[FV_OBJ_TEMPLATE_OFFSET + idx] = (uint8_t)(pi * 0x20); r[FV_OBJ_TEMPLATE_OFFSET + 1 + idx] = 0x00;   // slot << 5
    r[FV_ANIM_UPLOAD_CURSOR] = 0x00;                                  // $79, the upload cursor
    for (int k = 0; k < 0x74; k++) r[FR_OBJ_UPLOAD_SRC_A + k] = 0;  // the seven queue tables + terminator
    // $09A0 must not start at zero, or the 16-bit `INC $09A0,X` could not be told from an 8-bit one and the
    // 16-bit terminator STZ would write zeros over zeros. $00FF+1 = $0100 as a word but $00 as a byte, and
    // the next slot carries a poison value.
    r[FR_OBJ_UPLOAD_USED] = 0xFF; r[FR_OBJ_UPLOAD_USED + 1] = 0x00;
    r[0x09A2] = 0x5A; r[0x09A3] = 0xA5;
    for (int k = 0; k < 0x100; k++) r[0x14802 + k] = 0;  // $7F4802.. the OBJ template. Must cover
                                                        // 12 pieces x 8 bytes plus the $1700 base,
                                                        // or stale bytes leak between iterations.
    r[FR_CURRENT_OBJECT] = (uint8_t)idx; r[FR_CURRENT_OBJECT + 1] = (uint8_t)SIXE[xi];   // DP = $0100
    int x16 = r[FR_CURRENT_OBJECT] | (r[FR_CURRENT_OBJECT + 1] << 8);
    r[MR_FIELD_OBJ_STAGED_PASSES + idx] = (uint8_t)NB00[nb];   // class 1 reads it to pick its pass (CF14)
    r[MR_FIELD_OBJ_STAGED_PASSES + x16] = (uint8_t)NB00[nb];   // and D308 vs D4F0/D11A disagree on index width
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
            || work[FV_OBJ_ARENA_BASE + idx] != r[FV_OBJ_ARENA_BASE + idx] || work[FV_OBJ_ARENA_BASE + 1 + idx] != r[FV_OBJ_ARENA_BASE + 1 + idx]
            || work[MR_FIELD_OBJ_STAGED_PASSES + x16] != r[MR_FIELD_OBJ_STAGED_PASSES + x16]
            ;
    // The tile half: the seven upload-queue tables (plus the 16-bit terminator the append writes one slot
    // past the cursor), the $79 cursor, the OBJ template at $7F4802 + $1700,X, and the pixel copy's 512-byte
    // output at $7F:3800 (C0/E534/E687). Classes 1 and 2 append to the queue once per pass with per-pass
    // lengths (C0/D394 `ADC #0200` inside class 1's pass 2).
    int tileCmp = 1;   // all four classes now stage; nothing is excluded from the tile compare
    if (tileCmp) {
      if (work[FV_ANIM_UPLOAD_CURSOR] != r[FV_ANIM_UPLOAD_CURSOR]) diff = 1;
      for (int k = 0; k < 0x74; k++) if (work[FR_OBJ_UPLOAD_SRC_A + k] != r[FR_OBJ_UPLOAD_SRC_A + k]) diff = 1;
      for (int k = 0; k < 0x60; k++) if (work[0x14802 + k] != r[0x14802 + k]) diff = 1;   // 12 pieces
      for (int k = 0; k < 0x800; k++) if (work[0x13800 + k] != r[0x13800 + k]) diff = 1;
    } else tileSkip++;
    for (int k = 0; k < 4; k++) if (work[FV_ARENA_OWNER + k] != r[FV_ARENA_OWNER + k]) diff = 1;
    if (!diff) ok++;
    else {
      bad++;
      if (shown < 12) { shown++;
        printf("  CAD9 mism st%02X en%02X win%02X cls%02X m%d cur%02X face%d pool%08X 6E%02X:\n"
               "        C  c=%d 0F01=%02X 0D80=%02X%02X 1B00=%02X pool=%02X%02X%02X%02X\n"
               "        RO c=%d 0F01=%02X 0D80=%02X%02X 1B00=%02X pool=%02X%02X%02X%02X\n",
               ST[si], EN[ei], WIN[wi], CLS[ci], MODE[mi], CUR[fi], FACE[ai], POOL[pi], SIXE[xi],
               my, work[0x0F01+idx], work[FV_OBJ_ARENA_BASE + 1+idx], work[FV_OBJ_ARENA_BASE+idx], work[MR_FIELD_OBJ_STAGED_PASSES+x16],
               work[FV_ARENA_OWNER], work[0x0BC1], work[0x0BC2], work[0x0BC3],
               oc, r[0x0F01+idx], r[FV_OBJ_ARENA_BASE + 1+idx], r[FV_OBJ_ARENA_BASE+idx], r[MR_FIELD_OBJ_STAGED_PASSES+x16],
               r[FV_ARENA_OWNER], r[0x0BC1], r[0x0BC2], r[0x0BC3]); }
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
        r[FV_ARENA_OWNER + k] = (uint8_t)(sv < 0 ? idx : sv);
      }
      // $0BC4..$0BC6 are marked free on purpose. The pool is four slots and the ROM's scan bounds are
      // 4/3/2 (`CPX #04` / `#03` / `#02`); with free bytes past the pool, a port that scanned one entry too
      // far would succeed and therefore diverge, instead of failing on an occupied byte by chance.
      for (int k = 4; k < 7; k++) r[FV_ARENA_OWNER + k] = 0x80;
      r[FR_CURRENT_OBJECT] = (uint8_t)idx;
      r[FV_OBJ_ARENA_BASE + idx] = 0xAA; r[FV_OBJ_ARENA_BASE + 1 + idx] = 0xBB;        // poison, so a missing write shows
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
      for (int k = 0; k < 4; k++) if (work[FV_ARENA_OWNER + k] != r[FV_ARENA_OWNER + k]) diff = 1;
      if (work[FV_OBJ_ARENA_BASE + idx] != r[FV_OBJ_ARENA_BASE + idx] || work[FV_OBJ_ARENA_BASE + 1 + idx] != r[FV_OBJ_ARENA_BASE + 1 + idx]) diff = 1;
      // Only the allocators have a carry contract. C0/EA42 leaves a data-dependent carry that no ROM
      // caller reads (EA62 falls out of a CMP), so it is not graded.
      if (AR[ri].alloc && myC != (s->cpu->c ? 1 : 0)) diff = 1;
      if (!diff) aOk++;
      else {
        aBad++;
        if (aShown < 8) { aShown++;
          printf("  ARENA %s pool%02X%02X%02X%02X: C=%02X%02X%02X%02X/%02X%02X c%d  RO=%02X%02X%02X%02X/%02X%02X c%d\n",
                 AR[ri].n, work[FV_ARENA_OWNER], work[0x0BC1], work[0x0BC2], work[0x0BC3],
                 work[FV_ARENA_OWNER], work[0x0BC1], work[0x0BC2], work[0x0BC3],
                 work[FV_OBJ_ARENA_BASE + 1+idx], work[FV_OBJ_ARENA_BASE+idx], myC,
                 r[FV_ARENA_OWNER], r[0x0BC1], r[0x0BC2], r[0x0BC3], r[FV_OBJ_ARENA_BASE + 1+idx], r[FV_OBJ_ARENA_BASE+idx],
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
      r[0x01AF] = 0x00; r[0x01B0] = 0x20; r[FV_GFX_PACKET_TABLE_BANK] = 0xE4;
      r[0x01B2] = 0x00; r[0x01B3] = 0x23; r[FV_FRAME_RECORD_TABLE_BANK] = 0xE4;
      r[0x01B5] = 0x00; r[0x01B6] = 0x26; r[FV_SEQ_BASE_TABLE_BANK] = 0xE4;
      r[0x01B8] = 0x00; r[0x01B9] = 0x28; r[FV_SPEED_TABLE_BANK] = 0xE4;
      r[FV_SPRITE_HEAP_CURSOR] = (uint8_t)GFX[gi]; r[FV_SPRITE_HEAP_CURSOR + 1] = (uint8_t)(GFX[gi] >> 8);
      r[FV_OP82_LOAD_COUNT] = (uint8_t)PARTY[yi];                      // $73: the party-slot branch at 4686
      int ip = IPV[pi];
      r[FV_SCRIPT_IMAGE + 1 + ip + 1] = (uint8_t)ID[ii];               // the sprite id the loader consumes
      for (int k = 0; k < 16; k++) { r[0x0920 + k] = 0xFF; r[FR_GFX_SLOT_OWNER + k] = 0xFF; }
      if (CACHE[ci] == 1) {                                // a hit on an object that already owns it
        int rec = 0x24F023 + ID[ii] * 5;
        r[0x0920 + 3] = (uint8_t)(rec < len ? rom[rec] : 0);
        r[FR_GFX_SLOT_OWNER + 3] = 0x08;
        r[FV_OBJ_GFX_ADDR + 8] = 0xAA; r[FV_OBJ_GFX_ADDR + 1 + 8] = 0xBB;        // the owner's graphics address
      } else if (CACHE[ci] == 2) {                         // full: no free slot, no hit
        for (int k = 0; k < 16; k++) { r[0x0920 + k] = 0x7E; r[FR_GFX_SLOT_OWNER + k] = 0x04; }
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
      r[FV_SPRITE_HEAP_CURSOR] = (uint8_t)GFX[gi]; r[FV_SPRITE_HEAP_CURSOR + 1] = (uint8_t)(GFX[gi] >> 8);   // re-seed after the poison
      r[FV_OP82_LOAD_COUNT] = (uint8_t)PARTY[yi];
      r[FR_CURRENT_OBJECT] = (uint8_t)idx; r[FR_CURRENT_OBJECT + 1] = 0;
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
      r[FR_CURRENT_OBJECT] = (uint8_t)idx;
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
      int diff = (myIp & 0xFFFF) != (r[FV_SCRIPT_IP_SPILL] | (r[FV_SCRIPT_IP_SPILL + 1] << 8));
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
          if (work[0x0920 + k] != r[0x0920 + k] || work[FR_GFX_SLOT_OWNER + k] != r[FR_GFX_SLOT_OWNER + k]) diff = 1;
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
                 work[FV_OBJ_LOAD_ID+idx], work[FV_OBJ_CLASS+idx], work[FV_OBJ_GFX_ADDR + 1+idx], work[FV_OBJ_GFX_ADDR+idx],
                 work[FV_OBJ_ASM_BANK+idx], work[FV_OBJ_ASM_ADDR + 1+idx], work[FV_OBJ_ASM_ADDR+idx], work[FV_OBJ_PAL_OFFSET + 1+idx],
                 work[FV_OBJ_PAL_OFFSET+idx], work[FV_OBJ_ANIM_FACING_STRIDE + 1+idx], work[FV_OBJ_ANIM_FACING_STRIDE+idx], work[FV_OBJ_ANIM_SEQ_BASE + 1+idx],
                 work[FV_OBJ_ANIM_SEQ_BASE+idx], work[0x1581+idx], work[0x1580+idx],
                 r[FV_OBJ_LOAD_ID+idx], r[FV_OBJ_CLASS+idx], r[FV_OBJ_GFX_ADDR + 1+idx], r[FV_OBJ_GFX_ADDR+idx],
                 r[FV_OBJ_ASM_BANK+idx], r[FV_OBJ_ASM_ADDR + 1+idx], r[FV_OBJ_ASM_ADDR+idx], r[FV_OBJ_PAL_OFFSET + 1+idx],
                 r[FV_OBJ_PAL_OFFSET+idx], r[FV_OBJ_ANIM_FACING_STRIDE + 1+idx], r[FV_OBJ_ANIM_FACING_STRIDE+idx], r[FV_OBJ_ANIM_SEQ_BASE + 1+idx],
                 r[FV_OBJ_ANIM_SEQ_BASE+idx], r[0x1581+idx], r[0x1580+idx]); }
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
        r[FV_LEAD_PREADJ_X] = (uint8_t)DELTA[a];  r[FV_LEAD_PREADJ_X + 1] = (uint8_t)DELTA[b];
        r[FV_LEAD_SHAPE] = (uint8_t)SC[sc].d34;
        r[FV_LEAD_VEL_X] = (uint8_t)SC[sc].v32; r[FV_LEAD_VEL_X + 1] = (uint8_t)SC[sc].v33;
        r[FR_PLAYER_CONTROL] = (uint8_t)SC[sc].f11F; r[FR_DECISION_STATE] = (uint8_t)SC[sc].f162;
        r[BR_FIELD_IDLE_COUNTER] = (uint8_t)SC[sc].cnt; r[BR_FIELD_IDLE_COUNTER + 1] = (uint8_t)(SC[sc].cnt >> 8);
        r[FR_RANDOM_CURSOR] = (uint8_t)SC[sc].f8;
        r[FV_PARTY_LEAD] = 0x02;                                  // the lead PC index
        r[FR_CURRENT_OBJECT] = (uint8_t)idx;                          // $6D -- what LDY $6D reads
        r[FV_OBJ_FACING + idx] = (uint8_t)FACE[fc];
        r[FV_OBJ_ANIM_MODE + idx] = (uint8_t)MODE[m];
        r[FV_OBJ_ANIM_PHASE + idx] = 0x5A; r[FV_OBJ_ANIM_TIMER + idx] = 0x5A;    // poison: a tail that does not reset them
        r[0x01E5] = 0x5A; r[0x01DB] = 0x5A;                //   must leave the poison intact
        memcpy(work, r, 0x20000);
        CtPlayerAnimSelect(work, rom, len, idx);
        // Which table slot did this land on? Recomputed the ROM's way for the histogram only.
        { int bx = r[FV_LEAD_PREADJ_X]; if (bx & 0x80) bx = ((bx ^ 0xFF) + 0x21) & 0xFF;
          int by = r[FV_LEAD_PREADJ_X + 1]; if (by & 0x80) by = ((by ^ 0xFF) + 0x21) & 0xFF;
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
       r[FV_WIPE_MODE] = (uint8_t)CX[a]; r[FV_WIPE_STEP] = 0x77; r[FV_WIPE_TABLE_PTR] = (uint8_t)CY[b]; r[FV_WIPE_TABLE_PTR + 1] = 0x77;   // high bytes: C3/0077
       r[FV_WIPE_TABLE_PTR + 2] = (uint8_t)R[c]; r[0x0355] = 0x77;                                                 //   zeroes them itself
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
// 0FE3). The vertex bytes come from six lines of our own (each frame of each interpolation, as
// C0/2409 hands them over) and from a fixed pseudo-random draw over edge values (00 01 7F 80 DF FE FF and
// a few between): flat edges, ties for the top, edges going up first, a quad wider than the screen.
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
  // lines of our own, each {frames, from, to of x and y of the four vertices}: a point opening into a wide falling band, one
  // that rises, a short one of 0x18 frames, and two flat bars that open to both sides of the screen
  static const uint8_t FE[6][17] = {
    { 0x30, 0x20,0x20, 0x31,0x31, 0x20,0x20, 0x39,0x39, 0x20,0xFF, 0x39,0x9B, 0x20,0xFF, 0x31,0x93 },
    { 0x30, 0x64,0x64, 0xA6,0xA6, 0x64,0x64, 0xAD,0xAD, 0x64,0xD5, 0xAD,0x2A, 0x64,0xD5, 0xA6,0x23 },
    { 0x18, 0x0B,0x0B, 0x15,0x15, 0x0B,0x0B, 0x1C,0x1C, 0x0B,0x6E, 0x1C,0x25, 0x0B,0x6E, 0x15,0x1E },
    { 0x30, 0x9A,0x00, 0x70,0x70, 0x9A,0x00, 0x77,0x77, 0x9A,0xFF, 0x77,0x77, 0x9A,0xFF, 0x70,0x70 },
    { 0x30, 0x3D,0x00, 0x87,0x87, 0x3D,0x00, 0x88,0x88, 0x3D,0xFF, 0x88,0x88, 0x3D,0xFF, 0x87,0x87 },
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
    r[FV_WIPE_MODE] = (uint8_t)base; r[FV_WIPE_STEP] = (uint8_t)(base >> 8); r[FV_WIPE_TABLE_PTR] = (uint8_t)bank;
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
        r[FV_SCRIPT_IMAGE + 1 + IP]     = 0x02;
        r[FV_SCRIPT_IMAGE + 1 + IP + 1] = (uint8_t)tgt;                 // 5FBA operand 1
        r[FV_SCRIPT_IMAGE + 1 + IP + 2] = (uint8_t)OP2[o];              // 5FD9 operand 2
        r[FV_OBJ_LEVEL + tgt] = (uint8_t)CUR[c];
        r[FV_OBJ_CALL_BUSY + tgt] = (uint8_t)((GATE[g] == 1) ? 0x01 : 0x00);
        r[FV_OBJ_STATE + tgt] = (uint8_t)((GATE[g] == 2) ? 0x80 : 0x00);
        r[FV_OBJ_SCHED_PERIOD + tgt] = (uint8_t)((GATE[g] == 3) ? 0x80 : 0x00);
        r[FV_OBJ_IP + tgt] = 0xEF; r[FV_OBJ_IP + 1 + tgt] = 0xBE;     // a distinctive live IP to watch get saved
        r[FV_OBJ_LEG_ARMED + tgt] = 0x5A; r[FV_OBJ_STEP_TICKET + tgt] = 0x5A;     // poison: only the call arm clears these
        r[FR_CURRENT_OBJECT] = 0x02;                                   // the caller's index ($6D), not the target
        // The object's script-function pointer table at $7F2001 + idx*16 + slot*2.
        for (int k = 0; k < 16; k++) {
          int e = 0x12001 + tgt * 16 + k * 2;
          r[e] = (uint8_t)(0x40 + k); r[e + 1] = (uint8_t)(0x07 + t);
        }
        // The whole $7F0580 priority-save page: distinct per slot so a wrong row or a wrong stride
        // shows up as a value, not just as a zero.
        for (int k = 0; k < 0x400; k++) r[FV_CALL_SAVE + k] = (uint8_t)(k * 7);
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
static int runSweepA88d(const char* romPath) {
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
          r[FR_CURRENT_OBJECT] = (uint8_t)idx;                            // $6D -- what A88D's LDX reads
          r[FV_OBJ_STATE + idx] = (uint8_t)ST[st];
          r[FV_OBJ_VISIBLE + idx] = (uint8_t)VIS[vi];
          r[FR_CAM_LEFT] = (uint8_t)CAM[cm].a; r[FR_CAM_RIGHT] = (uint8_t)CAM[cm].c;
          r[FR_CAM_TOP] = (uint8_t)CAM[cm].e; r[FR_CAM_BOTTOM] = (uint8_t)CAM[cm].g;
          r[MR_FIELD_OBJ_X + 1 + idx] = (uint8_t)POS[px]; r[MR_FIELD_OBJ_Y + 1 + idx] = (uint8_t)POS[py];
          r[0x0F00 + idx] = (uint8_t)LATCH[la];
          r[FR_SCRIPT_REQUEST_FLAGS] |= 0x80;                                   // 7170/734C inert by their own gate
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

// --sweepstep: ctObjStep, one frame of an object's movement, against the original's own code from C0/A819 (the choice by
// mode and the three ways to step) to where it goes on with the object. The whole 128 KB is compared but for the stack and
// the scratch $01D9 C0/AA31 puts a speed in. The grid crosses each edge of a tile and both wraps of the map, up and down.
static int runSweepStep(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  static const uint8_t MODE[8] = { 0, 1, 2, 3, 6, 7, 8, 0x80 }, TICKET[3] = { 0, 1, 0x1C }, FREE[3] = { 0, 4, 0x80 }, GRAVITY[3] = { 0, 4, 0xF0 };
  static const uint16_t PLACE[8] = { 0x0000, 0x000F, 0x0880, 0x08F0, 0x08FF, 0x0900, 0xFFF0, 0x7FFF };
  static const uint16_t SPEED[7] = { 0x0000, 0x0010, 0xFFF0, 0x007F, 0xFF80, 0xFEFF, 0x0101 };   // (the high byte counts in a jump only)
  const int x = 0x0A;
  int calls = 0, bad = 0, lost = 0, moved = 0, held = 0, jumped = 0;
  for (unsigned c = 0; c < 8u * 3 * 3 * 2 * 8 * 8 * 7 * 7; c++) {
    unsigned k = c;
    uint8_t* r = s->ram;
    const int mode = MODE[k % 8]; k /= 8;
    const int ticket = TICKET[k % 3]; k /= 3;
    const int third = k % 3; k /= 3;
    const int jump = k % 2; k /= 2;
    const int from = PLACE[k % 8]; k /= 8;
    const int fromY = PLACE[k % 8]; k /= 8;
    const int right = SPEED[k % 7]; k /= 7;
    const int down = SPEED[k % 7];
    r[FR_CURRENT_OBJECT] = (uint8_t)x;
    r[FV_OBJ_STATE + x] = (uint8_t)mode; r[FV_OBJ_STEP_TICKET + x] = (uint8_t)ticket; r[FV_OBJ_STEP_FREE + x] = FREE[third];
    r[FV_OBJ_ARC_ARMED + x] = (uint8_t)jump; r[FV_OBJ_ARC_GRAVITY + x] = GRAVITY[third];
    r[MR_FIELD_OBJ_X + x] = (uint8_t)from; r[MR_FIELD_OBJ_X + 1 + x] = (uint8_t)(from >> 8);
    r[MR_FIELD_OBJ_Y + x] = (uint8_t)fromY; r[MR_FIELD_OBJ_Y + 1 + x] = (uint8_t)(fromY >> 8);
    r[FV_OBJ_VEL_X + x] = (uint8_t)right; r[FV_OBJ_VEL_X + 1 + x] = (uint8_t)(right >> 8);
    r[FV_OBJ_VEL_Y + x] = (uint8_t)down; r[FV_OBJ_VEL_Y + 1 + x] = (uint8_t)(down >> 8);
    r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
    memcpy(work, r, sizeof work);
    ctObjStep(work, x);
    Cpu* p = s->cpu;
    p->e = false; p->mf = true; p->xf = true; p->d = false; p->i = true; p->c = false;
    p->dp = 0x0100; p->db = 0x00; p->a = 0; p->x = (uint16_t)x; p->y = 0; p->sp = 0x01FD;
    p->waiting = p->stopped = p->nmiWanted = p->irqWanted = p->intWanted = p->resetWanted = false;
    p->k = 0xC0; p->pc = 0xA819;
    int steps = 0;                                          // (A82D / A873 the window test, A83E the next object, A86B mode 7)
    while (p->pc != 0xA82D && p->pc != 0xA873 && p->pc != 0xA83E && p->pc != 0xA86B && steps < 400) { CtOracleStep(s); steps++; }
    if (steps >= 400) { lost++; continue; }
    calls++;
    if (r[MR_FIELD_OBJ_X + x] != (uint8_t)from || r[MR_FIELD_OBJ_Y + x] != (uint8_t)fromY) { moved++; jumped += jump; }
    if (ticket > 1 && !r[FV_OBJ_STEP_TICKET + x]) held++;
    work[0x01D9] = r[0x01D9]; memcpy(work + 0x01E8, r + 0x01E8, 0x18);
    if (!memcmp(work, r, sizeof work)) continue;
    for (int i = 0; i < 0x20000; i++) {
      if (work[i] == r[i]) continue;
      if (bad++ < 10) printf("  sweepstep MISMATCH $%05X: C=%02X RO=%02X   mode=%02X ticket=%02X third=%d jump=%d at=(%04X,%04X) speed=(%04X,%04X)\n",
                             i, work[i], r[i], mode, ticket, third, jump, from, fromY, right, down);
      break;
    }
  }
  printf("sweepstep: ctObjStep vs micro-executed C0/A819 -> %d/%d the same in 128 KB (%d mismatch, %d lost)\n", calls - bad, calls, bad, lost);
  printf("  the grid: %d moved, %d of them in a jump, %d held at a tile's edge\n", moved, jumped, held);
  CtOracleDestroy(s); free(rom);
  return bad || lost || !moved || !jumped || !held;
}

// --sweepqueue: ctRoomQueueBuild, who runs in a frame and in which order, against the original's C0/59D9 on made-up rooms: any
// number of objects, waits, pauses, removed ones and leads. The original's list is followed from $0174 through $1080,X; the
// rest of the 128 KB is compared but for the list itself, its loop's end $01BD and the stack.
static int runSweepQueue(const char* romPath) {
  enum { CASES = 20000 };
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  static const uint8_t WAIT[4] = { 0, 1, 2, 0x81 }, PERIOD[4] = { 1, 4, 0x7F, 0x84 }, MODE[8] = { 0, 1, 2, 3, 7, 8, 0x80, 0x83 };
  uint32_t roll = 1;
  int bad = 0, lost = 0, ran = 0, inFront = 0, paused = 0;
  for (int c = 0; c < CASES; c++) {
    uint8_t* r = s->ram;
    r[FV_SCRIPT_IMAGE] = (uint8_t)(1 + c % CT_ROOM_OBJECTS);
    for (int x = 0; x < 2 * CT_ROOM_OBJECTS; x += 2) {
      roll = roll * 1103515245u + 12345u;
      r[FV_OBJ_SCHED_COUNTDOWN + x] = WAIT[roll >> 16 & 3]; r[FV_OBJ_SCHED_PERIOD + x] = PERIOD[roll >> 18 & 3];
      r[FV_OBJ_STATE + x] = MODE[roll >> 20 & 7]; r[FV_OBJ_RUN_QUEUE_NEXT + x] = 0x80;
    }
    r[FV_RUN_QUEUE_HEAD] = r[FV_RUN_QUEUE_TAIL] = 0x80;
    r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
    memcpy(work, r, sizeof work);
    uint8_t order[CT_ROOM_OBJECTS];
    const int count = ctRoomQueueBuild(work, work[FV_SCRIPT_IMAGE], order);
    Cpu* p = s->cpu;
    p->e = false; p->mf = true; p->xf = true; p->d = false; p->i = true; p->c = false;
    p->dp = 0x0100; p->db = 0x00; p->a = 0; p->x = 0; p->y = 0; p->sp = 0x01FD;
    p->waiting = p->stopped = p->nmiWanted = p->irqWanted = p->intWanted = p->resetWanted = false;
    p->k = 0xC0; p->pc = 0x59D9;
    if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 200000) < 0) { lost++; continue; }
    int same = 1, n = 0;
    for (int x = r[FV_RUN_QUEUE_HEAD]; !(x & 0x80) && n < CT_ROOM_OBJECTS; x = r[FV_OBJ_RUN_QUEUE_NEXT + x], n++)
      if (n >= count || order[n] != x / 2) same = 0;
    if (n != count) same = 0;
    ran += n;
    for (int i = 0; i < n; i++) inFront += i > 0 && r[FV_OBJ_STATE + 2 * order[i]] == 0;
    for (int x = 0; x < 2 * r[FV_SCRIPT_IMAGE]; x += 2) paused += r[FV_OBJ_SCHED_PERIOD + x] >> 7;
    for (int x = 0; x < 2 * CT_ROOM_OBJECTS; x += 2) work[FV_OBJ_RUN_QUEUE_NEXT + x] = r[FV_OBJ_RUN_QUEUE_NEXT + x];
    work[FV_RUN_QUEUE_HEAD] = r[FV_RUN_QUEUE_HEAD]; work[FV_RUN_QUEUE_TAIL] = r[FV_RUN_QUEUE_TAIL];
    work[0x01BD] = r[0x01BD]; memcpy(work + 0x01E8, r + 0x01E8, 0x18);
    if (memcmp(work, r, sizeof work)) same = 0;
    if (!same && bad++ < 10) printf("  sweepqueue MISMATCH room %d of %d objects: %d run, the original's %d\n", c, r[FV_SCRIPT_IMAGE], count, n);
  }
  printf("sweepqueue: ctRoomQueueBuild vs micro-executed C0/59D9 -> %d/%d rooms the same (%d mismatch, %d lost)\n", CASES - bad - lost, CASES, bad, lost);
  printf("  the rooms: %d objects ran, %d leads behind another lead, %d were paused\n", ran, inFront, paused);
  CtOracleDestroy(s); free(rom);
  return bad || lost;
}

int runSweepRoom(const char* romPath, int which) {
  return which == CT_SWEEP_QUEUE ? runSweepQueue(romPath) : which == CT_SWEEP_STEP ? runSweepStep(romPath) : runSweepA88d(romPath);
}

// --sweepsolid: C0/5B95, the object-solid test, micro-executed and graded in three phases. Real data
// cannot reach line 5BC3 (the candidate's $0F00): with 5B99 (the mover's own $0F00) ported, an activated
// mover is on camera and so is everything near it, so the inputs are driven (as in --sweepowregion).
//   Phase 1, the six gates against the ROM's carry:
//     5B99 mover $0F00 | 5BA0 mover $1C80 bit1 | 5BC3 cand $0F00 | 5BD5 cand $1100 bit7
//     5BD7 cand == mover | 5BDB cand $1B01 bit0
//   The port side is CtCollisionActorMovable, the test every move op calls, in all three phases.
//   Geometry is held constant and passing (the candidate 8 px along the heading, inside the 16 px box).
//   Phase 2, the distance box: C0/5BFA / 5C20 / 5C47 / 5C6D compare $1800/$1880 against #0100 = 16.0 px
//   in 12.4, directional and half-open, selected by $1600,X.
//   Phase 3, the scan range: 5BBD starts at X = $7F2000*2, one past the last object, and 5BC8's `DEX DEX /
//   BNE` exits at 0, so index N is probed and index 0 never.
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
            r[0x0F00 + k] = 0x00; r[FV_OBJ_STATE + k] = 0x80; r[FV_OBJ_SOLID + k] = 0x00;
            r[FV_OBJ_COLLISION_FLAGS + k] = 0x00; r[FV_OBJ_FACING + k] = 0x00;
            r[FV_OBJ_VISIBLE + k] = 0x01;                        // see the inverse seed below
            r[MR_FIELD_OBJ_X + k] = 0x00; r[MR_FIELD_OBJ_X + 1 + k] = 0x00;
            r[MR_FIELD_OBJ_Y + k] = 0x00; r[MR_FIELD_OBJ_Y + 1 + k] = 0x00;
          }
          r[FV_SCRIPT_IMAGE] = (uint8_t)NOBJ; r[FV_SCRIPT_IMAGE + 1] = 0x00; // $7F2000 object count
          r[0x0F00 + NOBJ * 2] = 0x00;                   // the ROM probes index N first: keep it inert
          int cand = CIDX[ci], mx = 0x0400, my = 0x0400; // 64.0 px in 12.4
          r[0x0F00 + MOVER * 2] = (uint8_t)MACT[ma];
          r[FV_OBJ_COLLISION_FLAGS + MOVER * 2] = (uint8_t)MCOL[mc];
          r[FV_OBJ_FACING + MOVER * 2] = (uint8_t)h;
          r[FV_OBJ_STATE + MOVER * 2] = 0x04;
          // The mover is seeded solid and active-looking as a candidate, so when cand == MOVER only 5BD7's
          // `CPX $6D / BEQ` can reject it.
          r[FV_OBJ_SOLID + MOVER * 2] = 0x01;
          r[FV_OBJ_VISIBLE + MOVER * 2] = (uint8_t)(MACT[ma] ? 0x00 : 0x01);
          r[MR_FIELD_OBJ_X + MOVER * 2] = (uint8_t)mx; r[MR_FIELD_OBJ_X + 1 + MOVER * 2] = (uint8_t)(mx >> 8);
          r[MR_FIELD_OBJ_Y + MOVER * 2] = (uint8_t)my; r[MR_FIELD_OBJ_Y + 1 + MOVER * 2] = (uint8_t)(my >> 8);
          int cx = mx + (h == 3 ? 0x80 : h == 2 ? -0x80 : 0);   // 8 px along the heading
          int cy = my + (h == 1 ? 0x80 : h == 0 ? -0x80 : 0);
          if (cand != MOVER) {
            r[0x0F00 + cand * 2] = (uint8_t)CACT[ca];
            r[FV_OBJ_STATE + cand * 2] = (uint8_t)CCLS[cc];
            r[FV_OBJ_SOLID + cand * 2] = (uint8_t)CSOL[cs];
            r[MR_FIELD_OBJ_X + cand * 2] = (uint8_t)cx; r[MR_FIELD_OBJ_X + 1 + cand * 2] = (uint8_t)(cx >> 8);
            r[MR_FIELD_OBJ_Y + cand * 2] = (uint8_t)cy; r[MR_FIELD_OBJ_Y + 1 + cand * 2] = (uint8_t)(cy >> 8);
            // $1A81 is seeded as the inverse of $0F00, so a test that reads the script-visibility byte
            // instead of the activation latch flips its answer on every seed.
            r[FV_OBJ_VISIBLE + cand * 2] = (uint8_t)(CACT[ca] ? 0x00 : 0x01);
            if (CACT[ca] == 0) nInv++;
          }
          int mine = CtCollisionActorMovable(r, MOVER * 2);
          if (mine) nBlock++; else nPass++;
          s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
          s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
          s->cpu->waiting = false; s->cpu->stopped = false; s->cpu->c = !mine;   // seed the opposite carry
          s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
          s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
          r[FR_CURRENT_OBJECT] = (uint8_t)(MOVER * 2);              // $6D under DP = $0100
          s->cpu->k = 0xC0; s->cpu->pc = 0x5B95;
          if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 200000) < 0) { lost++; continue; }
          int romBlk = s->cpu->c ? 1 : 0;
          if (romBlk == mine) ok++;
          else { bad++;
            if (shown++ < 8)
              printf("  sweepsolid MISMATCH: mAct=%02X mCol=%02X cAct=%02X cCls=%02X cSol=%02X cand=%d head=%d -> C=%d ROM=%d\n",
                     MACT[ma], MCOL[mc], CACT[ca], CCLS[cc], CSOL[cs], cand, h, mine, romBlk); }
        }
  printf("sweepsolid: C0/5B95 gate chain vs CtCollisionActorMovable -> %d/%d exact "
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
         r[0x0F00 + k] = 0x00; r[FV_OBJ_STATE + k] = 0x80; r[FV_OBJ_SOLID + k] = 0x00;
         r[FV_OBJ_COLLISION_FLAGS + k] = 0x00; r[FV_OBJ_FACING + k] = 0x00; r[FV_OBJ_VISIBLE + k] = 0x00;
         r[MR_FIELD_OBJ_X + k] = 0x00; r[MR_FIELD_OBJ_X + 1 + k] = 0x00;
         r[MR_FIELD_OBJ_Y + k] = 0x00; r[MR_FIELD_OBJ_Y + 1 + k] = 0x00;
       }
       r[FV_SCRIPT_IMAGE] = 0x05; r[FV_SCRIPT_IMAGE + 1] = 0x00;          // $7F2000 = 5 objects (indices 0..4)
       r[0x0F00 + 5 * 2] = 0x00;                      // the one-past probe stays inert
       int mx = 0x0800, my = 0x0800;                  // 128.0 px, far from the 16-bit edges
       r[0x0F00 + mover * 2] = 0x80; r[FV_OBJ_COLLISION_FLAGS + mover * 2] = 0x02; r[FV_OBJ_STATE + mover * 2] = 0x04;
       r[FV_OBJ_FACING + mover * 2] = (uint8_t)h;
       r[MR_FIELD_OBJ_X + mover * 2] = (uint8_t)mx; r[MR_FIELD_OBJ_X + 1 + mover * 2] = (uint8_t)(mx >> 8);
       r[MR_FIELD_OBJ_Y + mover * 2] = (uint8_t)my; r[MR_FIELD_OBJ_Y + 1 + mover * 2] = (uint8_t)(my >> 8);
       int dx = (h <= 1) ? OFS[oj] : OFS[oi];         // primary axis is Y for up/down, X for left/right
       int dy = (h <= 1) ? OFS[oi] : OFS[oj];
       int cx = mx + dx, cy = my + dy;
       r[0x0F00 + cand * 2] = 0x80; r[FV_OBJ_STATE + cand * 2] = 0x04; r[FV_OBJ_SOLID + cand * 2] = 0x01;
       r[MR_FIELD_OBJ_X + cand * 2] = (uint8_t)cx; r[MR_FIELD_OBJ_X + 1 + cand * 2] = (uint8_t)(cx >> 8);
       r[MR_FIELD_OBJ_Y + cand * 2] = (uint8_t)cy; r[MR_FIELD_OBJ_Y + 1 + cand * 2] = (uint8_t)(cy >> 8);
       int mine = CtCollisionActorMovable(r, mover * 2);
       if (mine) bBlock++; else bPass++;
       if (lo) bOrderLo++; else bOrderHi++;
       s2->cpu->e = false; s2->cpu->mf = true; s2->cpu->xf = true; s2->cpu->d = false; s2->cpu->i = true;
       s2->cpu->dp = 0x0100; s2->cpu->db = 0x00; s2->cpu->a = 0; s2->cpu->x = 0; s2->cpu->y = 0;
       s2->cpu->waiting = false; s2->cpu->stopped = false; s2->cpu->c = !mine;
       s2->cpu->nmiWanted = s2->cpu->irqWanted = s2->cpu->intWanted = s2->cpu->resetWanted = false;
       s2->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
       r[FR_CURRENT_OBJECT] = (uint8_t)(mover * 2);
       s2->cpu->k = 0xC0; s2->cpu->pc = 0x5B95;
       if (CtOracleRunToPC(s2, 0xC0, 0xFFFE, 200000) < 0) { blost++; continue; }
       int romBlk = s2->cpu->c ? 1 : 0;
       if (romBlk == mine) bok++;
       else { bbad++;
         if (bshown++ < 10)
           printf("  sweepsolid BOX MISMATCH: head=%d d=(%d,%d) candIdx=%d moverIdx=%d -> C=%d ROM=%d\n",
                  h, dx, dy, cand, mover, mine, romBlk); }
     }
  printf("sweepsolid: C0/5BFA/5C20/5C47/5C6D distance box vs CtCollisionActorMovable -> %d/%d exact "
         "(%d mismatch, %d lost); %d BLOCK / %d PASS, and %d/%d seeds run the candidate BELOW/ABOVE the "
         "mover's index, so 5BD7's carry into the first SBC is graded\n",
         bok, bok + bbad, bbad, blost, bBlock, bPass, bOrderLo, bOrderHi);
  if (!bBlock || !bPass || !bOrderLo || !bOrderHi)
    printf("  sweepsolid WARNING: the box sweep never produced one of its verdicts or index orders\n");
  // ---- Phase 3: the scan range (5BBD start, 5BC8 exit at zero), driven end to end ----
  // The phases above run the whole scan too, but keep their one candidate in a slot the bounds always reach. Here one
  // qualifying blocker walks across every slot from 0 to nobj inclusive. Two slots decide it:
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
         r[0x0F00 + k] = 0x00; r[FV_OBJ_STATE + k] = 0x80; r[FV_OBJ_SOLID + k] = 0x00;
         r[FV_OBJ_COLLISION_FLAGS + k] = 0x00; r[FV_OBJ_FACING + k] = 0x00; r[FV_OBJ_VISIBLE + k] = 0x00;
         r[MR_FIELD_OBJ_X + k] = 0x00; r[MR_FIELD_OBJ_X + 1 + k] = 0x00;
         r[MR_FIELD_OBJ_Y + k] = 0x00; r[MR_FIELD_OBJ_Y + 1 + k] = 0x00;
       }
       r[FV_SCRIPT_IMAGE] = (uint8_t)nb; r[FV_SCRIPT_IMAGE + 1] = 0x00;
       int mx = 0x0800, my = 0x0800;
       r[0x0F00 + mv * 2] = 0x80; r[FV_OBJ_COLLISION_FLAGS + mv * 2] = 0x02; r[FV_OBJ_STATE + mv * 2] = 0x04;
       r[FV_OBJ_FACING + mv * 2] = (uint8_t)h;
       r[MR_FIELD_OBJ_X + mv * 2] = (uint8_t)mx; r[MR_FIELD_OBJ_X + 1 + mv * 2] = (uint8_t)(mx >> 8);
       r[MR_FIELD_OBJ_Y + mv * 2] = (uint8_t)my; r[MR_FIELD_OBJ_Y + 1 + mv * 2] = (uint8_t)(my >> 8);
       int cx = mx + (h == 3 ? 0x80 : h == 2 ? -0x80 : 0);        // 8 px along the heading: inside
       int cy = my + (h == 1 ? 0x80 : h == 0 ? -0x80 : 0);
       r[0x0F00 + slot * 2] = 0x80; r[FV_OBJ_STATE + slot * 2] = 0x04; r[FV_OBJ_SOLID + slot * 2] = 0x01;
       r[MR_FIELD_OBJ_X + slot * 2] = (uint8_t)cx; r[MR_FIELD_OBJ_X + 1 + slot * 2] = (uint8_t)(cx >> 8);
       r[MR_FIELD_OBJ_Y + slot * 2] = (uint8_t)cy; r[MR_FIELD_OBJ_Y + 1 + slot * 2] = (uint8_t)(cy >> 8);
       if (slot == 0) sZero++;
       if (slot == nb) sPast++;
       int mine = CtCollisionActorMovable(r, mv * 2);
       if (mine) sBlock++; else sPass++;
       s2->cpu->e = false; s2->cpu->mf = true; s2->cpu->xf = true; s2->cpu->d = false; s2->cpu->i = true;
       s2->cpu->dp = 0x0100; s2->cpu->db = 0x00; s2->cpu->a = 0; s2->cpu->x = 0; s2->cpu->y = 0;
       s2->cpu->waiting = false; s2->cpu->stopped = false; s2->cpu->c = !mine;
       s2->cpu->nmiWanted = s2->cpu->irqWanted = s2->cpu->intWanted = s2->cpu->resetWanted = false;
       s2->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
       r[FR_CURRENT_OBJECT] = (uint8_t)(mv * 2);
       s2->cpu->k = 0xC0; s2->cpu->pc = 0x5B95;
       if (CtOracleRunToPC(s2, 0xC0, 0xFFFE, 200000) < 0) { slost++; continue; }
       int romBlk = s2->cpu->c ? 1 : 0;
       if (romBlk == mine) sok++;
       else { sbad++;
         if (sshown++ < 10)
           printf("  sweepsolid SCAN MISMATCH: nobj=%d mover=%d blockerSlot=%d head=%d -> C=%d ROM=%d\n",
                  nb, mv, slot, h, mine, romBlk); }
     }
  printf("sweepsolid: C0/5BBD/5BC8 scan RANGE vs CtCollisionActorMovable -> %d/%d exact (%d mismatch, %d lost); "
         "%d BLOCK / %d PASS, with %d seeds putting the ONLY blocker at index 0 (never tested) and %d "
         "at index nobj (the one-past probe) -- the two slots the range is about\n",
         sok, sok + sbad, sbad, slost, sBlock, sPass, sZero, sPast);
  if (!sZero || !sPast || !sBlock || !sPass)
    printf("  sweepsolid WARNING: the scan sweep never reached index 0, index nobj, or one verdict\n");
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
    r[FV_TOUCH_LATCH] = (uint8_t)v;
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
       r[FV_TOUCH_LATCH] = (uint8_t)tgt;
       r[FV_OBJ_LEVEL + tgt] = (uint8_t)CUR[c];
       r[FV_OBJ_CALL_BUSY + tgt] = (uint8_t)((GATE[g] == 1) ? 0x01 : 0x00);
       r[FV_OBJ_STATE + tgt] = (uint8_t)((GATE[g] == 2) ? 0x80 : 0x00);
       r[FV_OBJ_SCHED_PERIOD + tgt] = (uint8_t)((GATE[g] == 3) ? 0x80 : 0x00);
       r[FV_OBJ_IP + tgt] = (uint8_t)IP[ipx]; r[FV_OBJ_IP + 1 + tgt] = (uint8_t)(IP[ipx] >> 8);
       r[FV_OBJ_LEG_ARMED + tgt] = 0x5A; r[FV_OBJ_STEP_TICKET + tgt] = 0x5A; r[FV_OBJ_SCHED_COUNTDOWN + tgt] = 0x5A;   // poison
       r[FR_SCRIPT_REQUEST_FLAGS] |= 0x02;                                // C0/31B1 inert by its own gate
       for (int k = 0; k < 16; k++) {                    // the object's fn-pointer table
         int e = 0x12001 + tgt * 16 + k * 2;
         r[e] = (uint8_t)(0x50 + k); r[e + 1] = (uint8_t)(0x09 + t);
       }
       for (int k = 0; k < 0x400; k++) r[FV_CALL_SAVE + k] = (uint8_t)(k * 5 + 1);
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
         if (work[FV_CALL_SAVE + k] != r[FV_CALL_SAVE + k]) { diff = 1; at = 0x10580 + k; }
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
        for (int k = 0; k < n; k++) if (NEXT() < 214) r[FR_MAP_BG1_CELLS + idx[k]] = IDS[NEXT() % 5];
        for (int k = 0; k < n; k++) { walked++; for (int a = 0; a < 5; a++) if (r[FR_MAP_BG1_CELLS + idx[k]] == IDS[a]) armSeen[a]++; }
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
          r[FR_MAP_BG1_CELLS + tile] = (uint8_t)id;
          if (id == 0xE6 && (NEXT() & 1)) { r[FR_MAP_BG1_CELLS + ((tile - 0x100) & 0xFFFF)] = 0xFF; carries++; }
          int h = 5; for (int a = 0; a < 5; a++) if (id == IDS[a]) h = a;
          hSeen[h]++;
          if (h < 5 && row < (h >= 3 ? 2 : 1)) wraps++;
          r[FR_TRANSFER_REQ] = 0x10; r[FR_ACK_FADE_FLAGS] = 0x00; r[FR_SOUND_DRIVER_READY] = 0x00;
        }
        r[FR_DOOR_REQUEST_TILE] = (uint8_t)tile; r[FR_DOOR_REQUEST_TILE + 1] = (uint8_t)(tile >> 8);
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
// (--sweepact and --sweepops, the activate invoke's guards and the field VM's opcodes against the micro-executed ROM: harness_sweep_act.c)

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
        for (int k = 0; k < 0x2000; k++) r[FR_TILE_PROP1 + k] = (uint8_t)((k * 37) ^ (k >> 3) ^ (fl << 6));
        r[FR_MAP_MASK_X] = 0x3F; r[FR_MAP_MASK_Y] = 0x3F;                  // the AD99 mask, bounding the cell
        r[0x01EE] = (uint8_t)ANG[ai]; r[0x01EF] = 0x5A;
        r[FV_OBJ_SPEED + idx] = (uint8_t)SPD[si];
        r[MR_FIELD_OBJ_X + idx] = (uint8_t)POS[pi];  r[MR_FIELD_OBJ_X + 1 + idx] = (uint8_t)(POS[pi] >> 8);
        r[MR_FIELD_OBJ_Y + idx] = (uint8_t)(POS[pi] >> 4); r[MR_FIELD_OBJ_Y + 1 + idx] = (uint8_t)(POS[pi] >> 12);
        r[FV_OBJ_PRIO_MODE + idx] = (uint8_t)((fl & 1) ? 0x80 : 0x25);  // bit7 selects tile-vs-fixed priority
        r[FV_OBJ_COLLISION_FLAGS + idx] = (uint8_t)((fl & 2) ? 0x01 : 0x00);  // bit0 gates the bounce test
        // The bounce ring index. The retry's heading is $C0:FE00[$01F8 + 1]; only k = 39 and k = 161 of
        // that table hold $40 or $C0 (X component 0), the only way to reach $DD == 0 on the retry, where
        // the two copies' handling of `STZ $DE` differs. Two of these seeds are chosen to reach them.
        static const int F8SEED[8] = { 0x10, 0x26, 0xA0, 0x3F, 0x7E, 0xC1, 0x05, 0x99 };
        r[FR_RANDOM_CURSOR] = (uint8_t)F8SEED[ai];
        // Poison every byte the routine writes, so a missing write is a mismatch.
        r[0x01D9] = 0x5A; r[0x01DA] = 0x5A; r[0x01DB] = 0x5A; r[0x01DC] = 0x5A; r[0x01DD] = 0x5A;
        r[0x01DE] = 0x5A; r[0x01DF] = 0x5A; r[0x01E0] = 0x5A; r[0x01E1] = 0x5A; r[0x01E5] = 0x5A;
        r[FV_OBJ_VEL_X + idx] = 0x5A; r[FV_OBJ_VEL_Y + idx] = 0x5A;
        r[FV_OBJ_PRIO + idx] = 0x5A; r[FV_OBJ_PRIO + 1 + idx] = 0x5A;
        r[FR_CURRENT_OBJECT] = (uint8_t)idx; r[FR_CURRENT_OBJECT + 1] = 0x00;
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
        if (r[FR_RANDOM_CURSOR] != (uint8_t)F8SEED[ai]) { armBounce++; if (r[0x01DD] == 0 && r[0x01DB] == 0) armDouble++; }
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
       r[FV_HEADING_TARGET_X] = (uint8_t)V[c]; r[FV_HEADING_TARGET_Y] = (uint8_t)V[d];
       // Poison every byte the routine writes. $01F8 too: the `LDA $F7` loads are 16-bit (M is clear by
       // then) and read $01F8; the masks discard it, and the poison checks that.
       r[0x01EE] = 0x5A; r[0x01EF] = 0x5A; r[0x01F4] = 0x5A; r[0x01F5] = 0x5A;
       r[0x01F6] = 0x5A; r[0x01F7] = 0x5A; r[FR_RANDOM_CURSOR] = 0x5A;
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
     r[FV_HEADING_TARGET_X] = (uint8_t)tx; r[FV_HEADING_TARGET_Y] = (uint8_t)ty;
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
    for (int k = 0; k < 0x20; k++) { r[FR_OBJ_UPLOAD_SRC_A + k] = 0; r[FR_OBJ_UPLOAD_DST_A + k] = 0; r[FR_OBJ_UPLOAD_SRC_A + 0x20 + k] = 0;
                                     r[FR_OBJ_UPLOAD_DST_A + 0x20 + k] = 0; r[FR_OBJ_UPLOAD_LEN_A + k] = 0; r[FR_OBJ_UPLOAD_LEN_A + 0x10 + k] = 0;
                                     r[FR_OBJ_UPLOAD_USED + k] = 0; }
    for (int e = 0; e < Q[qi].n; e++) {
      int x = e * 2, bump = e * 0x40;
      #define QW(t, v) do { r[(t) + x] = (uint8_t)(v); r[(t) + x + 1] = (uint8_t)((v) >> 8); } while (0)
      QW(0x0950, (Q[qi].dA + bump) & 0xFFFF); QW(0x0940, Q[qi].sA); QW(0x0980, Q[qi].lA);
      QW(0x0970, (Q[qi].dB + bump) & 0xFFFF); QW(0x0960, Q[qi].sB); QW(0x0990, Q[qi].lB);
      r[FR_OBJ_UPLOAD_USED + x] = (uint8_t)(Q[qi].flagHi ? 0x00 : 0x01);
      r[FR_OBJ_UPLOAD_USED + 1 + x] = (uint8_t)(Q[qi].flagHi ? 0x01 : 0x00);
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
    for (int k = 0; k < 0x20; k++) if (work[FR_OBJ_UPLOAD_USED + k] != r[FR_OBJ_UPLOAD_USED + k]) { diff = 1; at = 0x09A0 + k; break; }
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
                                       r[FV_DRAW_BUCKET_HEAD + k] = (uint8_t)POISON[pi];
                                       r[0x0F00 + k] = (uint8_t)POISON[pi]; }
     r[FV_SCRIPT_IMAGE] = (uint8_t)NOBJ[ni]; r[FV_SCRIPT_IMAGE + 1] = 0x00;      // $7F2000 = flat offset 0x10000 + 0x2000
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
       else if (work[FV_DRAW_BUCKET_HEAD + k] != r[FV_DRAW_BUCKET_HEAD + k]) { diff = 1; at = 0x0E00 + k; }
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
      r[0x02AE] = SHAD[e]; r[MR_FIELD_SONG_ID] = 0x1E; r[0x101ED] = ED[f];
      r[0x0283] = (uint8_t)POSX[g]; r[0x0284] = (uint8_t)(POSX[g] >> 8);
      r[0x0285] = (uint8_t)POSY[g]; r[0x0286] = (uint8_t)(POSY[g] >> 8);
      { int cc = POSX[g] >> 4, rr = POSY[g] >> 4;                 // does the DEC A matter at this spot?
        if (CtWorldRegion(r, cc, rr - 1) != CtWorldRegion(r, cc, rr)) rowDisc++; }
      r[0x00EB] = 0x01;
      r[0x1BE8] = r[0x1BE9] = r[0x1BEA] = r[0x1BEB] = 0xA5;      // poison the staging
      r[BR_SOUND_CMD] = r[BR_SOUND_CMD + 1] = r[BR_SOUND_CMD + 2] = r[BR_SOUND_CMD + 3] = 0xA5;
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
      if (work[BR_SOUND_CMD] == 0x10) hitPlay++;
      if (work[BR_SOUND_CMD] == 0x81 && work[BR_SOUND_CMD + 1] == 0x0C) hitFade++;
      if (work[BR_SOUND_CMD] == 0x81 && work[BR_SOUND_CMD + 1] == 0x00) hitStop++;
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
    r[BR_SOUND_CMD] = r[BR_SOUND_CMD + 1] = r[BR_SOUND_CMD + 2] = r[BR_SOUND_CMD + 3] = 0xA5;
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

