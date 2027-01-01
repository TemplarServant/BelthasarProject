// The overworld's and the battle engine's micro-execution sweeps, moved out of main.c unchanged (docs/ROADMAP.md D8;
// the modes are listed in docs/DEBUG_SURFACE.md). Each grades a port routine against the ROM's by micro-execution.
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include "fx_ops.h"
#include "ct_cpu_infra.h"
#include "dma.h"
#include "ct_shadow.h"
#include "harness_drive.h"
#include "scene.h"
#include "ct_vm.h"
#include "oam.h"
#include "move.h"
#include "collision.h"
#include "world.h"
#include "audio.h"
#include "battle.h"   // --sweepaitarget: C1/B8BB's resolvers (CtBattleAiResolveList)
#include "statehandler.h"
#include "harness_sweep_battle.h"
#include "harness_util.h"
#include "battle_ram.h"
#include "battle_effects.h"
#include "battle_fxscatter.h"

// C2/62ED, the overworld's per-cell region nibble (the player's position -> music zone, `$1B9B,X` -> song, C2/2F25),
// micro-executed against CtWorldRegion. The grid is seeded so each byte's two nibbles differ: on world 0's own data
// a swapped even/odd select does not show.
int runSweepOwRegion(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  uint8_t* r = s->ram;
  // A grid whose high and low nibbles NEVER match, so every cell discriminates the select.
  for (int i = 0; i < 3072; i++) {
    uint8_t hi = (uint8_t)((i * 7 + 1) & 0x0F), lo = (uint8_t)((i * 11 + 6) & 0x0F);
    if (hi == lo) lo = (uint8_t)((lo + 1) & 0x0F);
    r[0x7200 + i] = (uint8_t)((hi << 4) | lo);
  }
  int ok = 0, bad = 0, calls = 0, lost = 0, shown = 0, nDistinct = 0;
  for (int row = 0; row < 64; row++)
    for (int col = 0; col < 96; col++) {
      r[0x0000] = (uint8_t)col; r[0x0001] = (uint8_t)row;
      uint8_t mine = CtWorldRegion(r, col, row);
      // DB must be $00: `62F5 STA $4202` is ABSOLUTE, so a $7E data bank would write WRAM instead of
      // the multiplier and the row offset would come back as whatever $4216 last held.
      CtCallSetup in = { 0xC262ED, 0, 0, 0, 0x0000, 0x0000, 1, 0, 0, 0, 200000 };
      CtCallResult out;
      if (!CtOracleCallRoutine(s, &in, &out)) { lost++; continue; }
      calls++;
      uint8_t theirs = (uint8_t)(out.regs.a & 0xFF);
      if (mine == theirs) ok++;
      else { bad++; if (shown < 10) { shown++;
        printf("  62ED mism col=%d row=%d byte=%02X: C=%X ROM=%X\n",
               col, row, r[0x7200 + row * 48 + (col >> 1)], mine, theirs); } }
      if ((r[0x7200 + row * 48 + (col >> 1)] >> 4) != (r[0x7200 + row * 48 + (col >> 1)] & 0x0F)) nDistinct++;
    }
  printf("sweepowregion: CtWorldRegion vs micro-executed C2/62ED -> %d/%d byte-exact "
         "(%d mismatch, %d lost); %d/%d cells have DIFFERING nibbles, so the even/odd select is graded\n",
         ok, calls, bad, lost, nDistinct, calls);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// C0/305D, the arrival snap (the path C0/5129 takes on arrival when $1C81,X bit 0 is set), against
// ctArriveSnap305D. The sub-tile seeds straddle the X centre ($80) and the Y bottom ($F0) with a non-zero low
// nibble, since `AND #F0` drops the sub-pixel ($8F and $80 behave alike).
int runSweepSnap(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  const int idx = 2;
  static const int SUB[] = { 0x00, 0x0F, 0x70, 0x7F, 0x80, 0x8F, 0x90, 0xF0, 0xFF };
  static const int HI[]  = { 0x00, 0x13 };            // the position's high byte must not matter
  int ok = 0, bad = 0, calls = 0, lost = 0, shown = 0;
  for (int xi = 0; xi < 9; xi++)
   for (int yi = 0; yi < 9; yi++)
    for (int hi = 0; hi < 2; hi++) {
      uint8_t* r = s->ram;
      r[0x1800 + idx] = (uint8_t)SUB[xi]; r[0x1801 + idx] = (uint8_t)HI[hi];
      r[0x1880 + idx] = (uint8_t)SUB[yi]; r[0x1881 + idx] = (uint8_t)HI[hi];
      r[0x1900 + idx] = 0x5A; r[0x1980 + idx] = 0x5A; r[0x1A01 + idx] = 0x5A;   // poison
      r[0x016D] = (uint8_t)idx; r[0x016E] = 0;
      memcpy(work, r, 0x20000);
      int my = ctSweepSnapCall(work, idx);
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = (uint16_t)idx; s->cpu->y = 0;
      s->cpu->c = false;
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xC0; s->cpu->pc = 0x305D;
      if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 200000) < 0) { lost++; continue; }
      calls++;
      int oc = s->cpu->c ? 1 : 0;
      int diff = (my != oc)
              || work[0x1900 + idx] != r[0x1900 + idx]
              || work[0x1980 + idx] != r[0x1980 + idx]
              || work[0x1A01 + idx] != r[0x1A01 + idx]
              || work[0x1800 + idx] != r[0x1800 + idx]
              || work[0x1880 + idx] != r[0x1880 + idx];
      if (!diff) ok++;
      else { bad++;
        if (shown < 10) { shown++;
          printf("  305D mism x%02X y%02X hi%02X: C c=%d vx=%02X vy=%02X t=%02X  RO c=%d vx=%02X vy=%02X t=%02X\n",
                 SUB[xi], SUB[yi], HI[hi], my, work[0x1900+idx], work[0x1980+idx], work[0x1A01+idx],
                 oc, r[0x1900+idx], r[0x1980+idx], r[0x1A01+idx]); } }
    }
  printf("sweepsnap: ctArriveSnap305D vs micro-executed C0/305D -> %d/%d byte-exact (%d mismatch, %d lost)\n",
         ok, calls, bad, lost);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// The Y-sorted sprite list, C0/A98A (unlink) and C0/A9CD (link), which bracket C0/AB45 in the movement pass,
// against CtObjListUnlink / CtObjListLink. The chain order depends on history (--checksort shows a rebuild from
// scratch does not reproduce it), so the list must be maintained incrementally. The seeds include incoherent
// states (a flag that says linked while prev/next disagree, a bucket head that does not point at us): the ROM
// validates none of it and branches on the flag and the signs of prev/head.
int runSweepList(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  const int idx = 2;
  static const int FLAG[] = { 0x80, 0x00 };            // bit7 = out of the list
  static const int PREV[] = { 0x80, 0x04, 0x10 };      // $80 = we are the head
  // $FF as well as $80: A9AD stores A, and on the head arm with a negative next A still holds that
  // next rather than $80.
  static const int NEXT[] = { 0x80, 0x06, 0x20, 0xFF };// $80/$FF = we are the tail
  static const int SY[]   = { 0x00, 0x33, 0x80, 0xFF };// -> buckets 0, $18, $40, $7E
  static const int HEAD[] = { 0x80, -1, 0x0A };        // empty / points at us / points at another
  int uOk = 0, uBad = 0, uShown = 0, uCalls = 0;
  int lOk = 0, lBad = 0, lShown = 0, lCalls = 0, lost = 0;
  for (int which = 0; which < 2; which++)
   for (int fi = 0; fi < 2; fi++)
    for (int pi = 0; pi < 3; pi++)
     for (int ni = 0; ni < 4; ni++)
      for (int yi = 0; yi < 4; yi++)
       for (int hi = 0; hi < 3; hi++) {
         uint8_t* r = s->ram;
         // A distinguishable pattern across both pages, so any stray write shows. $0F00 is inside the
         // window: A9BC stores through Y with no sign test, so the tail case writes $0E80 + $80 = $0F00,
         // object 0's activation latch, as the ROM does.
         for (int k = 0; k < 0x180; k++) r[0x0E00 + k] = (uint8_t)(0x11 + k * 0x07);
         r[0x0E01 + idx] = (uint8_t)FLAG[fi];
         r[0x0E80 + idx] = (uint8_t)PREV[pi];
         r[0x0E81 + idx] = (uint8_t)NEXT[ni];
         r[0x0A80 + idx] = (uint8_t)SY[yi]; r[0x0A81 + idx] = 0x01;   // bit8 set: must not bucket
         int bucket = (SY[yi] >> 1) & 0xFE;
         r[0x0E00 + bucket] = (uint8_t)(HEAD[hi] < 0 ? idx : HEAD[hi]);
         r[0x016D] = (uint8_t)idx; r[0x016E] = 0;
         memcpy(work, r, 0x20000);
         if (which == 0) CtObjListUnlink(work, idx); else CtObjListLink(work, idx);
         // Both open with SEP #30, so the entry widths are their own business.
         s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
         s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->y = 0;
         s->cpu->x = (uint16_t)idx; s->cpu->c = false;
         s->cpu->waiting = false; s->cpu->stopped = false;
         s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
         s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
         s->cpu->k = 0xC0; s->cpu->pc = (uint16_t)(which == 0 ? 0xA98A : 0xA9CD);
         if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 200000) < 0) { lost++; continue; }
         int diff = 0;
         for (int k = 0; k < 0x180; k++) if (work[0x0E00 + k] != r[0x0E00 + k]) { diff = 1; break; }
         if (which == 0) {
           uCalls++;
           if (!diff) uOk++;
           else { uBad++;
             if (uShown < 8) { uShown++;
               printf("  A98A mism f%02X p%02X n%02X y%02X h%02X: C %02X/%02X/%02X head=%02X  RO %02X/%02X/%02X head=%02X\n",
                      FLAG[fi], PREV[pi], NEXT[ni], SY[yi], HEAD[hi] < 0 ? idx : HEAD[hi],
                      work[0x0E01+idx], work[0x0E80+idx], work[0x0E81+idx], work[0x0E00+bucket],
                      r[0x0E01+idx], r[0x0E80+idx], r[0x0E81+idx], r[0x0E00+bucket]); } }
         } else {
           lCalls++;
           if (!diff) lOk++;
           else { lBad++;
             if (lShown < 8) { lShown++;
               printf("  A9CD mism f%02X p%02X n%02X y%02X h%02X: C %02X/%02X/%02X head=%02X  RO %02X/%02X/%02X head=%02X\n",
                      FLAG[fi], PREV[pi], NEXT[ni], SY[yi], HEAD[hi] < 0 ? idx : HEAD[hi],
                      work[0x0E01+idx], work[0x0E80+idx], work[0x0E81+idx], work[0x0E00+bucket],
                      r[0x0E01+idx], r[0x0E80+idx], r[0x0E81+idx], r[0x0E00+bucket]); } }
         }
       }
  printf("sweeplist: CtObjListUnlink vs C0/A98A -> %d/%d byte-exact (%d mismatch); "
         "CtObjListLink vs C0/A9CD -> %d/%d (%d mismatch, %d lost)\n",
         uOk, uCalls, uBad, lOk, lCalls, lBad, lost);
  CtOracleDestroy(s); free(rom);
  return (uBad || lBad) ? 1 : 0;
}

// The per-object screen position, C0/AB45 (read by the C0/CAD9 tree), against CtObjScreenPos over its six
// inputs. The X and Y seeds come from different indices into the same arrays, so a port that computed Y from
// the X inputs would differ.
int runSweepScreen(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  const int idx = 2;
  static const int PH[]  = { 0x0000, 0x0003, 0x0007, 0x0008, 0xFFFF };  // AND #0007: 0,3,7,0,7
  static const int CAM[] = { 0x0000, 0x0020, 0x00FF, 0xAA40 };          // AND #00FF drops the high
  // The world seeds straddle the borrow both ways and give a bit 8 set without a borrow ($1F00 >> 4 = $1F0
  // against a small camera), so `ORA #0100` and `AND #01FF` are told apart.
  static const int W[]   = { 0x0000, 0x0100, 0x0800, 0x1F00, 0x8000, 0xFFF0 };
  static const int OUT[] = { 0x01D9, 0x01DA, 0x01DB, 0x01DC, 0x01DD, 0x01DE, 0x01DF, 0x01E0 };
  int ok = 0, bad = 0, shown = 0, calls = 0, lost = 0;
  for (int pi = 0; pi < 5; pi++)
   for (int ci = 0; ci < 4; ci++)
    for (int xi = 0; xi < 6; xi++)
     for (int yi = 0; yi < 6; yi++) {
       uint8_t* r = s->ram;
       int phX = PH[pi], phY = PH[(pi + 2) % 5];
       int camX = CAM[ci], camY = CAM[(ci + 1) % 4];
       int wx = W[xi], wy = W[yi];
       r[0x1D87] = (uint8_t)phX;  r[0x1D88] = (uint8_t)(phX >> 8);
       r[0x1D89] = (uint8_t)phY;  r[0x1D8A] = (uint8_t)(phY >> 8);
       r[0x1D0A] = (uint8_t)camX; r[0x1D0B] = (uint8_t)(camX >> 8);
       r[0x1D0E] = (uint8_t)camY; r[0x1D0F] = (uint8_t)(camY >> 8);
       r[0x1800 + idx] = (uint8_t)wx; r[0x1801 + idx] = (uint8_t)(wx >> 8);
       r[0x1880 + idx] = (uint8_t)wy; r[0x1881 + idx] = (uint8_t)(wy >> 8);
       r[0x0A00 + idx] = 0x5A; r[0x0A01 + idx] = 0x5A;                  // poison
       r[0x0A80 + idx] = 0x5A; r[0x0A81 + idx] = 0x5A;
       for (int k = 0; k < (int)(sizeof(OUT)/sizeof(OUT[0])); k++) r[OUT[k]] = 0x5A;
       r[0x016D] = (uint8_t)idx; r[0x016E] = 0;
       memcpy(work, r, 0x20000);
       CtObjScreenPos(work, idx);
       // AB45 opens with REP #20, so the entry M width is its own business; X stays 16-bit (the
       // routine never touches #10) and DB = $00 puts $1D0A/$1800 in WRAM.
       s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
       s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->y = 0;
       s->cpu->x = (uint16_t)idx; s->cpu->c = false;
       s->cpu->waiting = false; s->cpu->stopped = false;
       s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
       s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
       s->cpu->k = 0xC0; s->cpu->pc = 0xAB45;
       if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 200000) < 0) { lost++; continue; }
       calls++;
       int diff = 0;
       if (work[0x0A00 + idx] != r[0x0A00 + idx] || work[0x0A01 + idx] != r[0x0A01 + idx]) diff = 1;
       if (work[0x0A80 + idx] != r[0x0A80 + idx] || work[0x0A81 + idx] != r[0x0A81 + idx]) diff = 1;
       for (int k = 0; k < (int)(sizeof(OUT)/sizeof(OUT[0])); k++)
         if (work[OUT[k]] != r[OUT[k]]) diff = 1;
       if (!diff) ok++;
       else {
         bad++;
         if (shown < 10) { shown++;
           printf("  AB45 mism ph%04X/%04X cam%04X/%04X w%04X/%04X: C %04X/%04X  RO %04X/%04X\n",
                  phX, phY, camX, camY, wx, wy,
                  work[0x0A00+idx] | (work[0x0A01+idx] << 8), work[0x0A80+idx] | (work[0x0A81+idx] << 8),
                  r[0x0A00+idx] | (r[0x0A01+idx] << 8), r[0x0A80+idx] | (r[0x0A81+idx] << 8)); }
       }
     }
  printf("sweepscreen: CtObjScreenPos vs micro-executed C0/AB45 -> %d/%d byte-exact (%d mismatch, %d lost)\n",
         ok, calls, bad, lost);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// The OBJ slot allocator, which fills $1700 and $0D00 for the CAD9 tree: C0/6F9A (the state dispatch and both
// claim paths) against CtObjSlotAlloc, and C0/7056 (the release) against CtObjSlotFree.
// The state is swept: C0/6F9A does `LDA $1100,X / ASL A / TAX / JSR ($6FA7,X)`, and the nine-entry table there
// sends seven states to $6FB9 (a bare RTS), so only states 3 and 4 allocate. States above 8 are not swept: the
// ROM would read $6FB9/$6FBA as a pointer, a case the engine cannot reach.
int runSweepSlot(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  const int idx = 2;
  int lost = 0;

  // ---- Half A: C0/6F9A, the claim ----
  // The pool patterns make the two scans disagree. Class 0 walks $19 down to $01; every other class walks $0C
  // up to $16 in steps of two for a consecutive pair. Pattern 4 (evens free) separates them: class 0 finds $18,
  // the pair scan finds nothing.
  static const int STATE[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 0x83, 0xFF };
  static const int NPAT = 10;
  int aOk = 0, aBad = 0, aShown = 0, aCalls = 0;
  for (int si = 0; si < 11; si++)
    for (int cls = 0; cls < 4; cls++)
      for (int pi = 0; pi < NPAT; pi++) {
        uint8_t* r = s->ram;
        for (int k = 0; k < 0x20; k++) {
          int free_;
          switch (pi) {
            case 0: free_ = 1; break;                                  // everything free
            case 1: free_ = 0; break;                                  // everything taken
            case 2: free_ = (k == 0x19); break;                        // only the top single slot
            case 3: free_ = (k == 0x01); break;                        // only the bottom one: full scan
            case 4: free_ = ((k & 1) == 0); break;                     // evens free -> no pair exists
            case 5: free_ = (k == 0x0C || k == 0x0D); break;           // only the first pair
            case 6: free_ = (k == 0x16 || k == 0x17); break;           // only the last pair
            case 7: free_ = (k == 0x03 || k == 0x10 || k == 0x11); break;
            // Only slot 0 free: the single scan runs $19 down and ends on `BNE` at X=0, so slot 0 is
            // never handed out.
            case 8: free_ = (k == 0x00); break;
            // A free pair at an odd start: the pair scan steps by two and does not see $0D/$0E.
            default: free_ = (k == 0x0D || k == 0x0E); break;
          }
          r[0x0B88 + k] = (uint8_t)(free_ ? 0x80 : 0x02);
        }
        r[0x1100 + idx] = (uint8_t)STATE[si];
        r[0x1201 + idx] = (uint8_t)cls;
        r[0x0D00 + idx] = 0x5A; r[0x0D01 + idx] = 0x5A;                // poison, so a missing write shows
        r[0x1700 + idx] = 0x5A; r[0x1701 + idx] = 0x5A;
        r[0x016D] = (uint8_t)idx; r[0x016E] = 0;
        memcpy(work, r, 0x20000);
        int my = CtObjSlotAlloc(work, idx);
        // Entry is M8/X8: 6FD1 REP #20 / 6FFF SEP #20 bracket the only 16-bit stretch, and
        // `LDX #19` / `CPX #18` are one-byte operands. DB = $00 so `$1100,X` reaches WRAM.
        s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
        s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->y = 0;
        s->cpu->x = (uint16_t)idx; s->cpu->c = false;
        s->cpu->waiting = false; s->cpu->stopped = false;
        s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
        s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
        s->cpu->k = 0xC0; s->cpu->pc = 0x6F9A;
        if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 200000) < 0) { lost++; continue; }
        aCalls++;
        int oc = s->cpu->c ? 1 : 0;
        int diff = 0;
        for (int k = 0; k < 0x20; k++) if (work[0x0B88 + k] != r[0x0B88 + k]) diff = 1;
        if (work[0x0D00 + idx] != r[0x0D00 + idx] || work[0x0D01 + idx] != r[0x0D01 + idx]) diff = 1;
        if (work[0x1700 + idx] != r[0x1700 + idx] || work[0x1701 + idx] != r[0x1701 + idx]) diff = 1;
        // my < 0 = the RTS arms. The port names no carry there, but a bare RTS reached without touching P
        // keeps the entry carry (seeded 0), and that is graded.
        if (my < 0) { if (oc != 0) diff = 1; }
        else if (my != oc) diff = 1;
        if (!diff) aOk++;
        else {
          aBad++;
          if (aShown < 10) { aShown++;
            printf("  6F9A mism st%02X cls%d pat%d: C c=%d 0D00=%02X%02X 1700=%02X%02X  "
                   "RO c=%d 0D00=%02X%02X 1700=%02X%02X\n", STATE[si], cls, pi,
                   my, work[0x0D01+idx], work[0x0D00+idx], work[0x1701+idx], work[0x1700+idx],
                   oc, r[0x0D01+idx], r[0x0D00+idx], r[0x1701+idx], r[0x1700+idx]); }
        }
      }

  // ---- Half B: C0/7056, the release ----
  // The slot is recovered as $1700,X >> 5, so $1700 is driven directly, including values that are not
  // slot << 5. The release ignores the class and frees the pair iff the neighbour is also ours, so OWN
  // seeds the neighbour independently.
  static const int TMPL[] = { 0x0000, 0x0020, 0x0180, 0x01A0, 0x02C0, 0x0320, 0x0015, 0x03FF };
  static const int OWN[] = { 0, 1, 2, 3 };   // 0 = neither ours, 1 = slot only, 2 = both, 3 = neighbour only
  int fOk = 0, fBad = 0, fShown = 0, fCalls = 0;
  for (int ti = 0; ti < 8; ti++)
    for (int oi = 0; oi < 4; oi++) {
      uint8_t* r = s->ram;
      for (int k = 0; k < 0x20; k++) r[0x0B88 + k] = 0x04;             // owned by someone else
      int slot = (TMPL[ti] >> 5) & 0xFF;
      if (slot < 0x20) {
        if (OWN[oi] == 1 || OWN[oi] == 2) r[0x0B88 + slot] = (uint8_t)idx;
        if (OWN[oi] == 2 || OWN[oi] == 3) r[0x0B89 + slot] = (uint8_t)idx;
      }
      r[0x1700 + idx] = (uint8_t)TMPL[ti]; r[0x1701 + idx] = (uint8_t)(TMPL[ti] >> 8);
      r[0x016D] = (uint8_t)idx; r[0x016E] = 0;
      memcpy(work, r, 0x20000);
      int my = CtObjSlotFree(work, idx);
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->y = 0;
      s->cpu->x = (uint16_t)idx; s->cpu->c = false;
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xC0; s->cpu->pc = 0x7056;
      if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 200000) < 0) { lost++; continue; }
      fCalls++;
      int oc = s->cpu->c ? 1 : 0;
      int diff = (my != oc);
      for (int k = 0; k < 0x20; k++) if (work[0x0B88 + k] != r[0x0B88 + k]) diff = 1;
      if (!diff) fOk++;
      else {
        fBad++;
        if (fShown < 10) { fShown++;
          printf("  7056 mism tmpl%04X own%d slot%02X: C c=%d pool[%02X]=%02X/%02X  "
                 "RO c=%d pool[%02X]=%02X/%02X\n", TMPL[ti], OWN[oi], slot, my, slot,
                 work[0x0B88 + (slot & 0x1F)], work[0x0B89 + (slot & 0x1F)], oc, slot,
                 r[0x0B88 + (slot & 0x1F)], r[0x0B89 + (slot & 0x1F)]); }
      }
    }

  printf("sweepslot: CtObjSlotAlloc vs C0/6F9A -> %d/%d byte-exact (%d mismatch); "
         "CtObjSlotFree vs C0/7056 -> %d/%d (%d mismatch, %d lost)\n",
         aOk, aCalls, aBad, fOk, fCalls, fBad, lost);
  CtOracleDestroy(s); free(rom);
  return (aBad || fBad) ? 1 : 0;
}

// The two ends of the arena's lifecycle: C0/B701 (the release and the draw pass's per-object gate) against
// CtAnimRelease, and C0/CA76 (the FIFO drain that sets the order) against CtAnimDrainPass. With --sweepc98a (the
// enqueue) and --sweepcad9 (the visit) this covers the loop:
//   C0/00D3 JSR C0/A810  movement -> C0/C98A per object  = enqueue
//   C0/00D6 JSR C0/CA76  the drain -> C0/CAD9 per pop    = the E952 grant
//   C0/00DB BRL C0/B271  the draw  -> C0/B309 -> C0/B701 = the free
// C0/CA76 stops when the V counter (two $213D reads, CA88-CA91) reaches the word $6B/$6C. The start line is
// seeded through `snes->vPos`; see half B for which cases are graded (disasm/notes/anim_drain_cad9.md).
int runSweepDrain(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  int lost = 0;

  // ---- Half A: C0/B701, the release + draw gate ----
  // The three class arms are one law: T = (class & 3) + 1 = the arena arity, and (n & 0x7F) < T means "not
  // fully staged". Class 3 tail-calls C0/C73A, outside that law (it reads no $1B00,X and frees nothing); C73A
  // ends in bare RTSs, so its carry is what its last ADC left (C97D's `ADC $C5` on path A, C7EF/C814's
  // `ADC #0008` on paths B and C).
  static const int NVAL[] = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x7F,
                              0x80, 0x81, 0x82, 0x83, 0x84, 0xFF };   // $1B00,X
  static const int RPOOL[] = { 0x80808080, 0x02020202, 0x02808080, 0x80020280 };
  const int idx = 2;
  int rOk = 0, rBad = 0, rShown = 0, emitSkip = 0;
  for (int cls = 0; cls < 4; cls++)
    for (int ni = 0; ni < 12; ni++)
      for (int pi = 0; pi < 4; pi++) {
        uint8_t* r = s->ram;
        r[0x1201 + idx] = (uint8_t)cls;
        r[0x1B00 + idx] = (uint8_t)NVAL[ni];
        // The emitters' inputs. The three Y clamps are chosen by the object's screen Y (>= $100, $80..$FF,
        // <= $7F): `B796 STA $C5` is a 16-bit store that puts bit 8 into $C6.
        // The screen Y follows `pi` and its bit 8 `ni`, independently, so the reposition emitter reaches
        // path C (n = $80). pi = 1 gives $60, which with the live +4 seed carries while staying below $80:
        // the case that separates `BPL` from `BCC`.
        r[0x0A00 + idx] = (uint8_t)(0x30 + ni * 4); r[0x0A01 + idx] = (uint8_t)(ni & 1);
        static const int SY[4] = { 0x20, 0x60, 0xA0, 0xF0 };   // one per Y-range, plus a high one
        r[0x0A80 + idx] = (uint8_t)SY[pi]; r[0x0A81 + idx] = (uint8_t)(ni & 1);
        r[0x1700 + idx] = (uint8_t)(pi * 0x20); r[0x1701 + idx] = 0x00;
        // Seed both buffers with different junk: the reposition emitter reads the live record, the
        // instantiate one the staged record. Between them they cover the displacement ranges the clamps
        // branch on: bit 7 clear and set, and sums that straddle $E0 with and without a carry.
        for (int k = 0; k < 0x100; k++) { r[0x14802 + k] = (uint8_t)((k * 0x35) & 0xFF);
                                          r[0x14BC0 + k] = (uint8_t)((0xE3 - k * 0x17) & 0xFF); }
        r[0x14F00 + idx] = 0x5A; r[0x14F01 + idx] = 0xA5;
        r[0x14F80 + idx] = 0x3C; r[0x14F81 + idx] = 0xC3;   // class 3's 5th and 6th high bytes (C7AE/C7C2)
        // 0x1A0: class 3 runs 24 records, so with the largest seeded base ($60) its last record's +4 sits
        // at $4CDC.
        for (int k = 0; k < 0x1A0; k++) r[0x14B40 + k] = (uint8_t)((0xE3 - k * 0x17) & 0xFF);
        for (int k = 0; k < 4; k++) r[0x0BC0 + k] = (uint8_t)(RPOOL[pi] >> (24 - k * 8));
        r[0x016D] = (uint8_t)idx; r[0x016E] = 0;
        memcpy(work, r, 0x20000);
        int my = CtAnimRelease(work, idx);
        // Entry state per C0/00D9 REP #10 then B299/B29E (`LDA #00 / STA $6E`): X/Y 16-bit, M 8-bit.
        s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
        s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->y = 0;
        s->cpu->x = (uint16_t)idx;
        s->cpu->waiting = false; s->cpu->stopped = false;
        s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
        s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
        s->cpu->k = 0xC0; s->cpu->pc = 0xB701;
        if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 200000) < 0) { lost++; continue; }
        int oc = s->cpu->c ? 1 : 0;
        if (my < 0) { emitSkip++; continue; }   // a class whose gate the port refuses: none is left
        int diff = (my != oc) || work[0x1B00 + idx] != r[0x1B00 + idx];
        for (int k = 0; k < 4; k++) if (work[0x0BC0 + k] != r[0x0BC0 + k]) diff = 1;
        // The seven OAM emitters: class 0's pair (C0/B788 reposition, C0/B8CA instantiate), class 1's
        // (BA65/BCDC), class 2's (BFF2/C2BF) and class 3's C0/C73A. All are compared (`emitSkip` stays 0).
        {
          // From $4B40: class 2's third high-table byte lands at $4B40 (C0BA), below the record window;
          // class 3 puts its fourth at $4B41 and its fifth and sixth at $4F80/$4F81 (C786/C79A/C7AE/C7C2).
          for (int k = 0; k < 0x1A0; k++) if (work[0x14B40 + k] != r[0x14B40 + k]) diff = 1;
          if (work[0x14F00 + idx] != r[0x14F00 + idx]) diff = 1;
          if (work[0x14F01 + idx] != r[0x14F01 + idx]) diff = 1;
          if (work[0x14F80 + idx] != r[0x14F80 + idx]) diff = 1;
          if (work[0x14F81 + idx] != r[0x14F81 + idx]) diff = 1;
        }
        if (!diff) rOk++;
        else {
          rBad++;
          if (rShown < 8) { rShown++;
            printf("  B701 mism cls%d n%02X pool%08X: C c=%d n=%02X pool=%02X%02X%02X%02X  "
                   "RO c=%d n=%02X pool=%02X%02X%02X%02X\n", cls, NVAL[ni], RPOOL[pi],
                   my, work[0x1B00+idx], work[0x0BC0], work[0x0BC1], work[0x0BC2], work[0x0BC3],
                   oc, r[0x1B00+idx], r[0x0BC0], r[0x0BC1], r[0x0BC2], r[0x0BC3]); }
        }
      }

  // ---- Half B: C0/CA76, the FIFO drain ----
  // A synthetic three-object queue linked head -> A -> B -> C = tail. Graded: the loop (the $09A0 prologue
  // gate, CA80's `STZ $79`, the raster deadline, the visit order and the two pop shapes, mid-list and
  // head == tail). The per-object visit is --sweepcad9's. The oracle is a fresh boot with zero sprite pointer
  // tables ($1200-$1380), where a class-0 visit sends C0/CBDC's blit through a null pointer, so the queue holds
  // objects that reach a CLC without a handler: class 3 (passes the four gate tests, returns at CAFF) and
  // gate-rejected ones. CA76 cannot tell why CAD9 returned CLC.
  // The V counter advances during the micro-execution (the CPU callbacks drive snes_runCycles) and the port
  // has no clock, so a case is graded only when its outcome does not depend on it: a start already in vblank
  // (>= 0xF0, CA97's signed BPL lifts the limit) or at/past the budget (immediate exit). The rest is counted
  // as clock-dependent.
  static const int SCAN[] = { 0x00, 0x40, 0x77, 0x78, 0x80, 0xC0, 0xEF, 0xF0, 0x100 };
  // 0x0078 is the budget measured on every state tried; 0x0180 is unreachable (NTSC vPos tops out at 0x105),
  // so "always proceeds" is clock-independent and $6C is non-zero (CA99 compares the word).
  static const int BUDG[] = { 0x0000, 0x0010, 0x0078, 0x0180 };
  static const int Q9A0[] = { 0x00, 0x01 };
  static const int DPOOL[] = { 0x80808080, 0x02020202, 0x80808002 };
  static const int LINK[] = { 0, 1, 2 };            // which of the 3 is the head (rotates the order)
  // Per-object make-up. Class 3 passes every gate and returns CLC at CAFF without a handler; the other
  // three each fail one gate test and are popped through the CAE0 exit.
  static const struct { int st; int en; int win; int cls; } MK[4] = {
    { 0x04, 0x01, 0x80, 0x03 },   // passes all gates, class 3 -> CLC at CAFF, no handler
    { 0x84, 0x01, 0x80, 0x03 },   // CADE: $1100 bit7 set
    { 0x04, 0x00, 0x80, 0x03 },   // CAE5: $1A81 == 0
    { 0x04, 0x01, 0x00, 0x03 },   // CAEC: outside the camera window
  };
  // No class-0/1/2 object: a class-1 object (the drain's SEC branch) crashes the oracle here, even with a ROM
  // bank seeded in the pointer tables. Not graded: the drain's SEC branch (see src/core/room/move.c); --sweepcad9 covers
  // the class-1 visit itself.
  const int OB[3] = { 2, 4, 6 };
  int dOk = 0, dBad = 0, dShown = 0, dSkipped = 0, dClock = 0;
  for (int si = 0; si < 9; si++)
   for (int bg = 0; bg < 4; bg++)
    for (int qi = 0; qi < 2; qi++)
      for (int pi = 0; pi < 3; pi++)
        for (int li = 0; li < 3; li++)
          for (int cur = 0; cur < 4; cur++) {       // cur 0 = all pass; 1..3 = one object fails
                                                    // one of the three gates
            uint8_t* r = s->ram;
            int a = OB[LINK[li]], b = OB[(LINK[li] + 1) % 3], c = OB[(LINK[li] + 2) % 3];
            for (int k = 0; k < 3; k++) {
              int o = OB[k];
              int m = (k == cur % 3) ? cur : 0;     // one distinguished object, the rest MK[0]
              r[0x1100 + o] = (uint8_t)MK[m].st; r[0x1A81 + o] = (uint8_t)MK[m].en;
              r[0x0F00 + o] = (uint8_t)MK[m].win;  r[0x1201 + o] = (uint8_t)MK[m].cls;
              r[0x1B00 + o] = 0x00;                 // class 1 starts at pass 1 (CF17 AND #7F)
              r[0x1780 + o] = 0x00;                 // not mode 3 -> the two-pass path
              // The sprite pointer tables hold a ROM bank: with zero, C0/E687's bank dispatch falls
              // through to the C0/E6B6 copier, whose `STA $000n,Y` writes bank 0 (the DMA registers).
              // Bank $D2 selects the C0/E7BC copier and keeps every fetch inside ROM.
              r[0x1200 + o] = 0xD2; r[0x1280 + o] = 0x00; r[0x1281 + o] = 0x00;
              r[0x1300 + o] = 0xD2; r[0x1380 + o] = 0x00; r[0x1381 + o] = 0x00;
              r[0x0D00 + o] = 0x00; r[0x0D01 + o] = 0x00;
              r[0x0F01 + o] = 0x14;
              r[0x1081 + o] = 0x80;
            }
            r[0x1081 + a] = (uint8_t)b; r[0x1081 + b] = (uint8_t)c;
            r[0x0176] = (uint8_t)a; r[0x0177] = (uint8_t)c;
            for (int k = 0; k < 4; k++) r[0x0BC0 + k] = (uint8_t)(DPOOL[pi] >> (24 - k * 8));
            r[0x09A0] = (uint8_t)Q9A0[qi]; r[0x09A1] = 0x46;   // 0x46 = the stale high byte, measured
            r[0x0179] = 0xEE;                                  // poison, so CA80's STZ is graded
            r[0x016B] = (uint8_t)BUDG[bg];                     // CA99 CMP $6B is a 16-bit compare
            r[0x016C] = (uint8_t)(BUDG[bg] >> 8);
            r[0x016D] = 0; r[0x016E] = 0;
            memcpy(work, r, 0x20000);
            // Graded only where the clock cannot change the answer, with margin: a start of 0xEF reaches
            // 0xF0 during the prologue and CA97's BPL lifts the limit, so the exit case stops at 0xC0.
            int graded = (SCAN[si] >= 0xF0) || (SCAN[si] >= BUDG[bg] && SCAN[si] <= 0xC0)
                      || BUDG[bg] > 0x105;
            int mv = CtAnimDrainPass(work, rom, len, SCAN[si]);
            s->vPos = (uint16_t)SCAN[si];                      // the start line, an input
            s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
            s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->y = 0; s->cpu->x = 0;
            s->cpu->waiting = false; s->cpu->stopped = false;
            s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
            s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
            s->cpu->k = 0xC0; s->cpu->pc = 0xCA76;
            if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 200000) < 0) { lost++; continue; }
            if (mv < 0) { dSkipped++; continue; }
            if (!graded) { dClock++; continue; }
            int diff = work[0x0176] != r[0x0176] || work[0x0177] != r[0x0177]
                    || work[0x016D] != r[0x016D];      // CAA6 STA $6D, the per-visit latch
            int committed = 0;
            for (int k = 0; k < 3; k++) {
              int o = OB[k];
              if (work[0x1081 + o] != r[0x1081 + o] || work[0x0F01 + o] != r[0x0F01 + o]
               || work[0x1B00 + o] != r[0x1B00 + o] || work[0x0D80 + o] != r[0x0D80 + o]
               || work[0x0D81 + o] != r[0x0D81 + o]) diff = 1;
              if (r[0x0F01 + o] != 0x14) committed = 1;   // nothing should commit here
            }
            for (int k = 0; k < 4; k++) if (work[0x0BC0 + k] != r[0x0BC0 + k]) diff = 1;
            // $79 is compared only when nothing committed (a class-0 commit does `$79 += 2` in CC7C-CCB4, the
            // upload-queue append, outside this port); that grades CA80's `STZ $79`.
            if (!committed && work[0x0179] != r[0x0179]) diff = 1;
            if (!diff) dOk++;
            else {
              dBad++;
              if (dShown < 8) { dShown++;
                printf("  CA76 mism scan%03X q9A0=%d pool%08X head%d cur%d visits=%d:\n"
                       "        C  76=%02X 77=%02X lnk=%02X/%02X/%02X 0F01=%02X/%02X/%02X pool=%02X%02X%02X%02X 79=%02X\n"
                       "        RO 76=%02X 77=%02X lnk=%02X/%02X/%02X 0F01=%02X/%02X/%02X pool=%02X%02X%02X%02X 79=%02X\n",
                       SCAN[si], Q9A0[qi], DPOOL[pi], LINK[li], cur, mv,
                       work[0x0176], work[0x0177], work[0x1081+OB[0]], work[0x1081+OB[1]], work[0x1081+OB[2]],
                       work[0x0F01+OB[0]], work[0x0F01+OB[1]], work[0x0F01+OB[2]],
                       work[0x0BC0], work[0x0BC1], work[0x0BC2], work[0x0BC3], work[0x0179],
                       r[0x0176], r[0x0177], r[0x1081+OB[0]], r[0x1081+OB[1]], r[0x1081+OB[2]],
                       r[0x0F01+OB[0]], r[0x0F01+OB[1]], r[0x0F01+OB[2]],
                       r[0x0BC0], r[0x0BC1], r[0x0BC2], r[0x0BC3], r[0x0179]); }
            }
          }
  printf("sweepdrain: B701 release %d/%d byte-exact (%d mismatch, %d emitters-left-unported); "
         "CA76 FIFO drain %d/%d byte-exact (%d mismatch, %d clock-dependent, %d unported-class, "
         "%d lost)\n",
         rOk, rOk + rBad, rBad, emitSkip, dOk, dOk + dBad, dBad, dClock, dSkipped, lost);
  CtOracleDestroy(s); free(rom);
  return (rBad || dBad) ? 1 : 0;
}

// ---- Battle sweeps (banks $C1, $CD) ----

// --sweepfxline: the battle effect's window rasterizer, program op D9 n k (CD/19B1: the clamp CD/2433, the angle
// CE/E7CF, the corners CD/2466, the scan conversion D1/F9AF through the $2180 WRAM port), micro-executed against
// battle.c's battleFxLine over seeded inputs.
// Entry state (the program runner's, CD/16AF `JSR ($16B5,X)`): M 8-bit, X/Y 16-bit, DB = $7E, DP = 0, the operands
// behind the long pointer $40-$42. The inputs span the byte range: both clamps, every octant, degenerate quads
// (flat tops, zero-height edges -> the divider's x/0 = FFFF), corners that wrap past 00/FF, both $7C parities.
// Compared, poisoned first: $5DA0..$5DAB, $CD08, $CC64, $CD0D..$CD1D and both window buffers $C161..$C860. Not
// compared: the DP scratch $00-$4C (the battle NMI saves and restores $00-$2A, D1/E7A9 MVN; $45-$4C are the
// handlers' locals) and APU port 3 (the low byte of each 16-bit `STA $217F`).
int runSweepFxLine(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  if (!CtBattleLoadRom(romPath)) { printf("FAIL: battle ROM load\n"); free(rom); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  uint32_t rng = 0x13579BDF;
  #define NEXT() (rng = rng * 1103515245u + 12345u, (int)((rng >> 16) & 0xFF))
  int ok = 0, bad = 0, lost = 0, shown = 0, cases = 0;
  int modeSeen[3] = { 0, 0, 0 };
  for (int c = 0; c < 6000; c++) {
    uint8_t* r = s->ram;
    int n = c & 1, k = (c >> 1) % 3, par = (c >> 3) & 1;
    int x1 = NEXT(), y1 = NEXT(), x2 = NEXT(), y2 = NEXT(), w = NEXT();
    if (c % 7 == 1) { x2 = x1; }                                    // vertical segments
    if (c % 7 == 2) { y2 = y1; }                                    // horizontal ones (flat tops)
    if (c % 7 == 3) { x1 = 0x78; y1 = 0xB1; x2 = 0x78; y2 = 0x40 + (c & 0x7F); w = 6; }   // the X-Strike's own shape
    if (c % 11 == 4) w = 0;
    for (int i = 0; i < 12; i++) r[0x5DA0 + i] = (uint8_t)(0xA5 ^ (i * 0x1D));
    r[0x5DA0 + k * 4] = (uint8_t)x1; r[0x5DA1 + k * 4] = (uint8_t)y1;
    r[0x5DA2 + k * 4] = (uint8_t)x2; r[0x5DA3 + k * 4] = (uint8_t)y2;
    r[0x5D8E] = (uint8_t)w;
    r[0x007C] = (uint8_t)(0x40 + par); r[0x007D] = 0;
    for (int i = 0; i < 0x1100; i++) r[0xC100 + i] = (uint8_t)(0x96 ^ (i * 7));   // $C100..$D1FF: any reach of the port
    r[BR_FX_SEGMENT_ANGLE] = 0x5A; r[BR_FX_WINDOW_PAIR] = 0x5A;
    for (int i = 0; i < 0x11; i++) r[BR_FX_QUAD_X + i] = (uint8_t)(0x3C ^ i);
    r[0x0300] = (uint8_t)n; r[0x0301] = (uint8_t)k;
    r[0x0040] = 0x00; r[0x0041] = 0x03; r[0x0042] = 0x7E;
    memcpy(work, r, 0x20000);
    CtBattleFxLineMem(work, n, k);
    s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
    s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
    s->cpu->waiting = false; s->cpu->stopped = false;
    s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
    s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
    s->cpu->k = 0xCD; s->cpu->pc = 0x19B1;
    cases++;
    if (CtOracleRunToPC(s, 0xCD, 0xFFFE, 400000) < 0) { lost++; continue; }
    int diff = 0, firstDiff = -1;
    static const int RANGES[][2] = { { 0x5DA0, 12 }, { 0xCD08, 1 }, { 0xCC64, 1 }, { 0xCD0D, 0x11 }, { 0xC100, 0x1100 } };
    for (int g = 0; g < 5 && !diff; g++)
      for (int i = 0; i < RANGES[g][1]; i++)
        if (work[RANGES[g][0] + i] != r[RANGES[g][0] + i]) { diff = 1; firstDiff = RANGES[g][0] + i; break; }
    { int lines = 0;                                                // liveness: lines the ROM drew
      for (int i = 0; i < 0x700; i += 4) if (r[BR_FX_LINE_BUFFER_A + i] != (uint8_t)(0x96 ^ ((i + 0x61) * 7))) lines++;
      if (lines) modeSeen[0]++;
      if (lines > 20) modeSeen[1]++;
      if (r[0x5DA0 + k * 4] != x1 || r[0x5DA1 + k * 4] != y1 || r[0x5DA2 + k * 4] != x2 || r[0x5DA3 + k * 4] != y2) modeSeen[2]++; }
    if (!diff) ok++;
    else {
      bad++;
      if (shown < 10) { shown++;
        printf("  D9 n=%d k=%d $7C=%d seg (%02X,%02X)->(%02X,%02X) w=%02X: first diff $%04X rom=%02X port=%02X  "
               "rom CD08=%02X corners", n, k, par, x1, y1, x2, y2, w, firstDiff, r[firstDiff], work[firstDiff], r[BR_FX_SEGMENT_ANGLE]);
        for (int i = 0; i < 16; i += 2) printf(" %02X", r[BR_FX_QUAD_X + n + i]);
        printf("  port CD08=%02X corners", work[BR_FX_SEGMENT_ANGLE]);
        for (int i = 0; i < 16; i += 2) printf(" %02X", work[BR_FX_QUAD_X + n + i]);
        printf("\n");
      }
    }
  }
  #undef NEXT
  printf("sweepfxline: CD/19B1 (D9 n k) vs battleFxLine -> %d/%d byte-exact (%d mismatched, %d lost); liveness: %d cases drew "
         "window lines (%d drew more than 20), %d were clamped\n", ok, cases, bad, lost, modeSeen[0], modeSeen[1], modeSeen[2]);
  CtOracleDestroy(s); free(rom);
  return (bad || lost || ok == 0) ? 1 : 0;
}
// --sweepfxshape: the battle effect's shape window, program ops 8A (CD/2FED set), 89 (CD/2FBC step), AB (CD/24F3 centre on
// a bound point) and 8B (CD/2FB7: the half-chord circle CD/31AA, then one of six shapes CD:319E -- the table builders
// 31FE / 3273 / 3337 through the $2180 port, the placers 35A5 / 352D / 347D / 33D9 and the unrolled copy CE/E1C7-E7C7),
// micro-executed against battle.c's battleFxShape*. Seeded (single techs reach only shapes 0-2) over the whole range:
// radii 00..FF (the placers take r whole, the table r & 7F; r & 7F = 0 draws nothing), centres anywhere (the clips at
// lines 0 and DE, x 00 and FF), cy = 0 on shape 2 (the placers' 16-bit index runs round), both $7C parities, records 0..3.
// Entry state (the runner's, CD/16AF): M 8-bit, X/Y 16-bit, A = 0 (B = 0 for the `ASL / TAX` dispatch), DB = $7E, DP = 0,
// the operands at $7E:0300 behind the long pointer $40-$42.
// Compared, poisoned first: all of WRAM from $0200 up, and $40/$41 (8A / 89 advance it by 3); not the DP locals or the
// stack. Refused (counted): the port returns 1 where the ROM would enter the copy outside CE/E1C7..E7C7 (d > 512 bytes,
// or a top below line DE so `cy - r > DE` and E7C7 - 3d lands after the RTS).
int runSweepFxShape(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  if (!CtBattleLoadRom(romPath)) { printf("FAIL: battle ROM load\n"); free(rom); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  uint32_t rng = 0x2468ACE1;
  #define NEXT() (rng = rng * 1103515245u + 12345u, (int)((rng >> 16) & 0xFF))
  int ok = 0, bad = 0, lost = 0, refused = 0, shown = 0, cases = 0;
  int drew[6] = { 0 }, runaway = 0, nodraw = 0, opsOk[4] = { 0 };
  static const int OPS[4] = { FXOP_SHAPE_SET, FXOP_SHAPE_STEP, FXOP_SHAPE_AT_POINT, FXOP_SHAPE_DRAW };
  static const uint16_t ENTRY[4] = { 0x2FED, 0x2FBC, 0x24F3, 0x2FB7 };
  for (int c = 0; c < 8000; c++) {
    uint8_t* r = s->ram;
    int oi = (c % 10 < 7) ? 3 : (c % 10 - 7);                      // 70 % op 8B, 10 % each of 8A / 89 / AB
    int op = OPS[oi], par = (c >> 1) & 1;
    uint8_t b[4] = { (uint8_t)NEXT(), (uint8_t)NEXT(), (uint8_t)NEXT(), (uint8_t)NEXT() };
    for (int i = 0; i < 0x400; i++) r[BR_FX_SHAPE_HALF_CHORD + i] = (uint8_t)(0x5C ^ (i * 13) ^ c);   // the tables and the $2180 stream
    for (int i = 0; i < 0x1100; i++) r[0xC100 + i] = (uint8_t)(0x96 ^ (i * 7) ^ (c >> 3));   // both window buffers and around
    for (int i = 0; i < 8; i++) r[BR_FX_SHAPE_RADIUS + i] = (uint8_t)NEXT();   // $CAA4..$CAAB: both records, $CAAA
    r[BR_FX_SHAPE_KIND] = (uint8_t)NEXT(); r[0xCAD2] = (uint8_t)NEXT(); r[BR_BOOT_NMI_STEPS_ON] = (uint8_t)NEXT(); r[BR_FX3D_X] = (uint8_t)NEXT();
    for (int i = 0; i < 4; i++) r[0x5DA0 + i] = (uint8_t)NEXT();
    if (op == FXOP_SHAPE_DRAW) {
      int k = (c % 23 == 5) ? (NEXT() & 3) : (NEXT() & 1);         // the records programs name (0/1), a few beyond
      b[0] = (uint8_t)k;
      int shape = NEXT() % 6, rr = NEXT(), sel = NEXT() % 10;
      if (sel < 6) rr = 1 + (rr % 0x7F);                           // the programs' range: 1..7F
      else if (sel == 6) rr = (rr & 1) ? 0x00 : 0x80;               // r & 7F = 0: nothing is drawn
      r[BR_FX_SHAPE_KIND + k] = (uint8_t)shape;
      r[BR_FX_SHAPE_RADIUS + k] = (uint8_t)rr;
      int cy = NEXT(); if (c % 3 == 0) cy = 8 + (cy % 0xCC);       // mostly on screen (AB clamps y to 08..D4)
      if (c % 97 == 7) { cy = 0; r[BR_FX_SHAPE_KIND + k] = 2; }              // shape 2 with cy = 0: the column's X runs round
      r[BR_FX_SHAPE_CENTRE_Y + k] = (uint8_t)cy;
    }
    r[0x0300] = b[0]; r[0x0301] = b[1]; r[0x0302] = b[2]; r[0x0303] = b[3];
    r[0x007C] = (uint8_t)(0x40 + par); r[0x007D] = 0;
    r[0x0040] = 0x00; r[0x0041] = 0x03; r[0x0042] = 0x7E;
    memcpy(work, r, 0x20000);
    int adv = 0;
    int ref = CtBattleFxShapeOpMem(work, op, b, &adv);
    cases++;
    if (ref) { refused++; continue; }
    s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
    s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
    s->cpu->waiting = false; s->cpu->stopped = false;
    s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
    s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
    s->cpu->k = 0xCD; s->cpu->pc = ENTRY[oi];
    if (CtOracleRunToPC(s, 0xCD, 0xFFFE, 3000000) < 0) { lost++; continue; }
    int diff = 0, firstDiff = -1;
    int p40 = r[0x0040] | (r[0x0041] << 8);
    if (p40 != 0x0300 + adv) { diff = 1; firstDiff = 0x40; }
    for (int i = 0x0200; i < 0x20000 && !diff; i++) if (work[i] != r[i]) { diff = 1; firstDiff = i; }
    if (op == FXOP_SHAPE_DRAW && !diff) {
      int k = b[0], changed = 0;
      for (int i = 0; i < 0x700; i++) if (r[BR_FX_LINE_BUFFER_A + i] != (uint8_t)(0x96 ^ ((i + 0x61) * 7) ^ (c >> 3))) { changed = 1; break; }
      if ((r[BR_FX_SHAPE_RADIUS + k] & 0x7F) == 0) nodraw++;
      else if (changed && r[BR_FX_SHAPE_KIND + k] < 6) drew[r[BR_FX_SHAPE_KIND + k]]++;
      if (r[BR_FX_SHAPE_KIND + k] == 2 && r[BR_FX_SHAPE_CENTRE_Y + k] == 0 && (r[BR_FX_SHAPE_RADIUS + k] & 0x7F)) runaway++;   // the column's X ran round
    }
    if (!diff) { ok++; opsOk[oi]++; }
    else {
      bad++;
      if (shown < 10) { shown++;
        printf("  %02X %02X %02X %02X %02X $7C=%d: first diff $%05X rom=%02X port=%02X  (shape rec: CAA4=%02X%02X CAA6=%02X%02X "
               "CAA8=%02X%02X CAD1=%02X%02X)\n", op, b[0], b[1], b[2], b[3], par, firstDiff,
               firstDiff >= 0 ? r[firstDiff] : 0, firstDiff >= 0 ? work[firstDiff] : 0, r[BR_FX_SHAPE_RADIUS], r[0xCAA5], r[BR_FX_SHAPE_CENTRE_X],
               r[0xCAA7], r[BR_FX_SHAPE_CENTRE_Y], r[0xCAA9], r[BR_FX_SHAPE_KIND], r[0xCAD2]);
      }
    }
  }
  #undef NEXT
  printf("sweepfxshape: 8A/89/AB/8B (CD/2FED 2FBC 24F3 2FB7) vs battleFxShape* -> %d/%d byte-exact (%d mismatched, %d lost, %d "
         "refused); 8A %d 89 %d AB %d 8B %d; 8B drew shapes 0-5: %d %d %d %d %d %d, %d drew nothing (r&7F=0), %d ran the "
         "column round (cy=0)\n", ok, cases - refused, bad, lost, refused, opsOk[0], opsOk[1], opsOk[2], opsOk[3],
         drew[0], drew[1], drew[2], drew[3], drew[4], drew[5], nodraw, runaway);
  CtOracleDestroy(s); free(rom);
  return (bad || lost || ok == 0) ? 1 : 0;
}
// --sweepfxquad: battle effect-program ops 85 86 A1 A3 A4 AC BD C3 D2 DA E0 (battle.c battleFxOpsQuadTri) against the ROM's
// handlers on seeded inputs, entered as CD/16A6 enters them: M 8-bit, X/Y 16-bit, DB = $7E, DP = 0, $43 = the slot (0 /
// $10), A = X = op << 1 (B = 0), Y = $40 = the operand address ($7E:0300), the handler taken from the ROM's table CD:16B5.
// Compared, WRAM poisoned first: all of it except the direct page $00-$4F (the battle NMI saves and restores $00-$2A,
// D1/E7A9 / D1/E885 MVN; $2B-$4F are the handlers' locals and the runner's pointer) and the stack page, plus the $40 the
// handler leaves (the op's length). Not compared: APU port 3 (the low byte of the rasterizers' 16-bit `STA $217F`).
int runSweepFxQuad(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  if (!CtBattleLoadRom(romPath)) { printf("FAIL: battle ROM load\n"); free(rom); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static const uint8_t OPS[] =
      { FXOP_BLOCK_LOOP_START, FXOP_BLOCK_LOOP_END, FXOP_TRIANGLE_FILL, FXOP_OBJECT_STEP, FXOP_OBJECT_VERTICES, FXOP_BEAM_ROTATED, FXOP_SHAPE_KIND, FXOP_INC_STORE_0F, FXOP_PALETTE_FROM_STORE, FXOP_CONE, FXOP_KEEP_SPRITES };
  const int NOPS = (int)sizeof OPS;
  static uint8_t work[0x20000];
  uint32_t rng = 0x2468ACE1;
  #define NEXT() (rng = rng * 1103515245u + 12345u, (int)((rng >> 16) & 0xFF))
  int ok[16] = { 0 }, bad[16] = { 0 }, lost[16] = { 0 }, live[16] = { 0 }, cases[16] = { 0 }, shown = 0, lenBad = 0;
  for (int c = 0; c < NOPS * 3000; c++) {
    int oi = c % NOPS, op = OPS[oi], q = c / NOPS;
    uint8_t* r = s->ram;
    for (int i = 0; i < 0x20000; i += 2) { r[i] = (uint8_t)(0x96 ^ (i * 7)); r[i + 1] = (uint8_t)(0x3C ^ (i >> 3)); }   // poison
    for (int i = 0; i < 12; i++) r[0x5DA0 + i] = (uint8_t)NEXT();  // the bound points (the clamp and the segments)
    if (q % 5 == 1) { r[0x5DA6] = r[0x5DA4]; }                     // a vertical pair 1 (the angle's own octants)
    if (q % 5 == 2) { r[0x5DA7] = r[0x5DA5]; }
    r[0x5D8A] = (uint8_t)((q % 9 == 3) ? 0xFF : NEXT());           // D2's palette id (FF = none)
    r[0x5D8E] = (uint8_t)((q % 11 == 4) ? 0 : NEXT());             // the half-width
    r[0x5D8F] = (uint8_t)NEXT();
    for (int i = 0; i < 0x6E; i++) r[BR_FX_PROG_ACTIVE + i] = (uint8_t)NEXT();   // the slot records, $CA95/96 and the 3-D objects
    for (int i = 0; i < 0x25; i++) r[BR_FX_SHAPE_KIND + i] = (uint8_t)NEXT();   //   ($CAD1..$CAF5)
    if (q % 6 == 1) { r[BR_FX3D_TRI_Y + 4] = r[BR_FX3D_TRI_Y]; r[0xCAF1] = r[0xCAED]; }   // flat tops / bottoms / points on one line
    if (q % 6 == 2) { r[BR_FX3D_TRI_Y + 8] = r[BR_FX3D_TRI_Y + 4]; r[0xCAF5] = r[0xCAF1]; }
    if (q % 6 == 3) { r[BR_FX3D_TRI_Y + 8] = r[BR_FX3D_TRI_Y]; r[BR_FX3D_TRI_X + 4] = r[BR_FX3D_TRI_X]; }
    for (int i = 0; i < 0x11; i++) r[BR_FX_QUAD_X + i] = (uint8_t)NEXT();
    r[BR_FX_SEGMENT_ANGLE] = (uint8_t)NEXT(); r[BR_FX_WINDOW_PAIR] = (uint8_t)NEXT(); r[BR_FX_OAM_CLEAR_OFF] = (uint8_t)NEXT();
    int X = (q & 1) ? 0x10 : 0x00;
    if (op == FXOP_BLOCK_LOOP_END && (q % 4 == 0)) r[BR_FX_PROG_LOOP_COUNT + X] = 1;  // the loop's last pass (the exit arm)
    r[0x007C] = (uint8_t)NEXT(); r[0x007D] = (uint8_t)NEXT();      // which buffer is drawn ($7C & 1)
    uint8_t b[8];
    for (int i = 0; i < 8; i++) b[i] = (uint8_t)NEXT();
    if (op == FXOP_BEAM_ROTATED || op == FXOP_CONE) { b[0] = (uint8_t)(b[0] & 3); b[1] = (uint8_t)(b[1] % 3); }  // quad n, pair k (programs: 00 00)
    if (op == FXOP_TRIANGLE_FILL || op == FXOP_OBJECT_STEP || op == FXOP_OBJECT_VERTICES) b[0] = (uint8_t)(b[0] & 1);  // the object (programs: 0 / 1)
    for (int i = 0; i < 8; i++) r[0x0300 + i] = b[i];
    r[0x0040] = 0x00; r[0x0041] = 0x03; r[0x0042] = 0x7E; r[0x0043] = (uint8_t)X; r[0x0044] = 0;
    memcpy(work, r, 0x20000);
    int pp = CtBattleFxOpMem(work, X, op, b);
    int ix = (op << 1) & 0xFF;
    int handler = rom[0x0D16B5 + ix] | (rom[0x0D16B5 + ix + 1] << 8);   // CD/16AF JSR ($16B5,X)
    s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
    s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = (uint16_t)ix; s->cpu->x = (uint16_t)ix; s->cpu->y = 0x0300;
    s->cpu->waiting = false; s->cpu->stopped = false;
    s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
    s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
    s->cpu->k = 0xCD; s->cpu->pc = (uint16_t)handler;
    cases[oi]++;
    if (CtOracleRunToPC(s, 0xCD, 0xFFFE, 400000) < 0) { lost[oi]++; continue; }
    int diff = -1;
    if (pp < 0) diff = 0x10000;
    for (int i = 0x50; i < 0x20000 && diff < 0; i++) {
      if (i == 0x100) i = 0x200;
      if (work[i] != r[i]) diff = i;
    }
    int rp = r[0x40] | (r[0x41] << 8);
    if (diff < 0 && rp != pp) { diff = 0x40; lenBad++; }
    { int changed = 0;                                             // liveness: for the rasterizers, window lines the ROM
      if (op == FXOP_TRIANGLE_FILL || op == FXOP_BEAM_ROTATED || op == FXOP_CONE) {  //   drew (a buffer byte off its poison); for D2, a
        for (int i = 0xC161; i < 0xC861 && !changed; i++)          //   palette word written; else always counted
          if (r[i] != (uint8_t)((i & 1) ? (0x3C ^ ((i - 1) >> 3)) : (0x96 ^ (i * 7)))) changed = 1;
      } else if (op == FXOP_PALETTE_FROM_STORE) changed = r[0x5D8A] != 0xFF;
      else changed = 1;
      if (changed) live[oi]++; }
    if (diff < 0) ok[oi]++;
    else {
      bad[oi]++;
      if (shown < 12) { shown++;
        printf("  op %02X X=%02X b=%02X %02X %02X %02X %02X %02X %02X: first diff $%04X rom=%02X port=%02X ($40 rom %04X port %04X)\n",
               op, X, b[0], b[1], b[2], b[3], b[4], b[5], b[6], diff, diff < 0x20000 ? r[diff] : 0, diff < 0x20000 ? work[diff] : 0, rp, pp);
      }
    }
  }
  #undef NEXT
  int tOk = 0, tBad = 0, tLost = 0, tCases = 0;
  for (int i = 0; i < NOPS; i++) {
    printf("  op %02X: %d/%d byte-exact (%d mismatched, %d lost), %d drew/wrote\n", OPS[i], ok[i], cases[i], bad[i], lost[i], live[i]);
    tOk += ok[i]; tBad += bad[i]; tLost += lost[i]; tCases += cases[i];
  }
  printf("sweepfxquad: 85 86 A1 A3 A4 AC BD C3 D2 DA E0 vs battleFxOpsQuadTri -> %d/%d byte-exact (%d mismatched, %d lost, "
         "%d $40 lengths off)\n", tOk, tCases, tBad, tLost, lenBad);
  CtOracleDestroy(s); free(rom);
  return (tBad || tLost || tOk == 0) ? 1 : 0;
}
// --sweepfxops: battle effect-program ops 88.01 88.02 80.00 80.13 C4 C5 A2 A5 A6 A7 B1 B9 D7 EA 82 against battle.c's
// battleFleeProgOp at their sites: one D1 address per distinct (op, operands) the 148 programs hold (the listing of
// disasm/notes/battle_fx_program_census.md), so every operand the ROM feeds these handlers is graded.
// Entry state: the runner's dispatch CD/16A6 (`STX $43 / ASL A / TAX / LDY $40 / INY / STY $40 / JSR ($16B5,X) / LDX $43
// / RTS`), A = the opcode (B = 0), X = the slot (0 / $10), $40-$42 = the op's D1 address, M 8-bit, X/Y 16-bit, DB = $7E,
// DP = 0, so the ASL's carry (D7's random path reads it) and the pre-INY are the ROM's. All of WRAM is seeded noise.
// Compared: all 128 KB but $0040-$0044 (the dispatch's pointer and slot) and the stack, and $40 against the port's `p`.
// CtOracleRunToPC steps opcodes only, so no NMI/IRQ interleaves; the multiplier (C4/C5's CD/3BFD) is the oracle's.
int runSweepFxOps(const char* romPath) {
  static const uint16_t SITES[] = {   // D1 addresses (fxprog_listing.txt: the first site of each distinct op + operands)
    0x7AFF, 0x7B5C, 0x9CAD, 0x9D85, 0x7205, 0x72AC, 0x72B1, 0x85DA, 0x85E4, 0x9214,
    0x94BF, 0x99ED, 0x9CA4, 0x9EFA, 0xA039, 0xA03E, 0xA055, 0xA05A, 0x7F71, 0x80F5,
    0x8104, 0x8113, 0xA053, 0xA06F, 0xA08B, 0x802E, 0x8145, 0x815C, 0x8173, 0xA094,
    0xA0AF, 0xA0CA, 0x7F51, 0x7F5D, 0x80C0, 0x80CF, 0x80DE, 0x80ED, 0x80FC, 0x810B,
    0x935B, 0x936D, 0x9EFF, 0x9F04, 0x7F6E, 0x80C5, 0x80F2, 0x813E, 0x8147, 0x852E,
    0x855C, 0x861C, 0x861F, 0x9451, 0x97C9, 0x7256, 0x7351, 0x7496, 0x74BD, 0x7548,
    0x7DE7, 0x7DEA, 0x8097, 0x80A7, 0x95B0, 0x95D8, 0x9AA7, 0x79FA, 0x8742, 0x9E9E,
    0x828A, 0x828E, 0x8291, 0x8293, 0x8296, 0x8298, 0x829B, 0x73AC, 0x740E,
    // op 82, every operand byte the programs hold (40): its `STX $45` (CD/2DDC, 16-bit) is the in-frame writer of the
    // $46 op D7 reads (program 4F: `82 BF / 82 BF` .. `D7 80 / 85 09 / D7 00` in one frame)
    0x8AF9, 0x7CA6, 0x9ACD, 0x9AC5, 0x89FB, 0x8A30, 0x6D23, 0x6C8D, 0x6C76, 0x6A71, 0x790B, 0x9A01, 0x7CBC, 0x8CB8,
    0x846E, 0x9249, 0x7323, 0x9E9A, 0x91DF, 0x75ED, 0x9E96, 0x8407, 0x8486, 0x8A7F, 0x8CBA, 0x75E1, 0x6A53, 0x6F5B,
    0x9E1B, 0x9E19, 0x9586, 0x9A12, 0x9B0B, 0x963F, 0x91FE, 0xA1AD, 0x9A79, 0x9E93, 0x814E, 0x7C9E,
  };
  int NS = (int)(sizeof SITES / sizeof SITES[0]);
  // CT_SWEEPFXOPS_SEED=<128 KB WRAM>: grade one cartridge visit (ct --hookpc <handler> with CT_HOOK_DUMPWRAM) instead of
  // the noise: the site is the dump's $40 - 1, the slot its $43.
  uint8_t* seed = NULL; int seedSite = -1, seedX = 0;
  { const char* sp = getenv("CT_SWEEPFXOPS_SEED");
    if (sp && *sp) {
      int sl = 0; seed = CtReadFile(sp, &sl);
      if (!seed || sl < 0x20000) { printf("FAIL: cannot read a 128 KB WRAM seed '%s'\n", sp); free(seed); return 2; }
      seedSite = ((seed[0x40] | (seed[0x41] << 8)) - 1) & 0xFFFF; seedX = seed[0x43];
      NS = 1;
    } }
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  if (!CtBattleLoadRom(romPath)) { printf("FAIL: battle ROM load\n"); free(rom); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  uint32_t rng = 0x2468ACE1;
  #define NEXT() (rng = rng * 1103515245u + 12345u, (int)((rng >> 16) & 0xFF))
  int ok = 0, bad = 0, lost = 0, stop = 0, shown = 0, cases = 0, perOp[256] = { 0 }, perOpBad[256] = { 0 };
  int reps = 64;
  { const char* e = getenv("CT_SWEEPFXOPS_REPS"); if (e && atoi(e) > 0) reps = atoi(e); }
  if (seed) reps = 1;
  for (int si = 0; si < NS; si++) {
    int at = seed ? seedSite : SITES[si], op = rom[0x110000 + at], sub = rom[0x110000 + at + 1];
    for (int c = 0; c < reps; c++) {
      uint8_t* r = s->ram;
      int X = (c & 1) ? 0x10 : 0x00;
      if (seed) { memcpy(r, seed, 0x20000); X = seedX; }
      else {
        for (int i = 0; i < 0x20000; i++) r[i] = (uint8_t)NEXT();
        if (c & 2) { r[0x46] = 0; }                                 // half the D7 cases on a zero high byte
        r[0x007C] = (uint8_t)NEXT(); r[0x007D] = (uint8_t)NEXT();
      }
      r[0x0040] = (uint8_t)at; r[0x0041] = (uint8_t)(at >> 8); r[0x0042] = 0xD1;
      memcpy(work, r, 0x20000);
      int pp = CtBattleFxProgOpMem(work, X, at);
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = (uint16_t)op; s->cpu->x = (uint16_t)X; s->cpu->y = 0;
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xCD; s->cpu->pc = 0x16A6;
      cases++; perOp[op]++;
      if (CtOracleRunToPC(s, 0xCD, 0xFFFE, 400000) < 0) { lost++; perOpBad[op]++; continue; }
      if (pp < 0) { stop++; perOpBad[op]++; continue; }
      int romP = r[0x40] | (r[0x41] << 8);
      int firstDiff = -1;
      for (int i = 0; i < 0x20000 && firstDiff < 0; i++) {
        if ((i >= 0x40 && i <= 0x44) || (i >= 0x100 && i < 0x200)) continue;
        if (work[i] != r[i]) firstDiff = i;
      }
      if (firstDiff < 0 && romP == pp) { ok++; continue; }
      bad++; perOpBad[op]++;
      if (shown < 16) { shown++;
        printf("  D1/%04X op %02X %02X slot %02X $7C=%02X $46=%02X: ", at, op, sub, X, r[0x7C], work[0x46]);
        if (romP != pp) printf("$40 rom %04X port %04X  ", romP, pp);
        if (firstDiff >= 0) printf("first diff $%05X rom=%02X port=%02X", firstDiff, r[firstDiff], work[firstDiff]);
        printf("\n");
      }
    }
  }
  #undef NEXT
  printf("sweepfxops: %d sites x %d cases -> %d/%d byte-exact (%d mismatched, %d port STOPs, %d lost); per op:", NS, reps, ok,
         cases, bad, stop, lost);
  for (int o = 0; o < 256; o++) if (perOp[o]) printf(" %02X %d/%d", o, perOp[o] - perOpBad[o], perOp[o]);
  if (seed) printf("  (replay of D1/%04X slot %02X from the seed)", seedSite, seedX);
  printf("\n");
  // Op 88's four sub-ops through their table, D1/FBCE entered as CD/29DA enters it (`LDA [$40] / ASL / TAX / JSL D1FBCE`:
  // A 8-bit, X = sub * 2 16-bit, DB = $7E, DP = 0); 88 03 (D1/FBDA) has no site in any program. Seeded whole-WRAM noise,
  // its own seed; compared: all 128 KB but the stack.
  if (!seed) {
    int ok88[4] = { 0 }, bad88[4] = { 0 }, lost88 = 0;
    uint32_t rng2 = 0x88038803;
    #define NEXT2() (rng2 = rng2 * 1103515245u + 12345u, (int)((rng2 >> 16) & 0xFF))
    for (int c = 0; c < 256; c++) {
      int sub = c & 3;
      uint8_t* r = s->ram;
      for (int i = 0; i < 0x20000; i++) r[i] = (uint8_t)NEXT2();
      memcpy(work, r, 0x20000);
      CtBattleFxOp88Mem(work, sub);
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = (uint16_t)(sub * 2); s->cpu->x = (uint16_t)(sub * 2); s->cpu->y = 0;
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01F0; r[0x01F1] = 0xFD; r[0x01F2] = 0xFF; r[0x01F3] = 0xD1;   // RTL -> D1:FFFE
      s->cpu->k = 0xD1; s->cpu->pc = 0xFBCE;
      if (CtOracleRunToPC(s, 0xD1, 0xFFFE, 400000) < 0) { lost88++; continue; }
      int firstDiff = -1;
      for (int i = 0; i < 0x20000 && firstDiff < 0; i++) {
        if (i >= 0x100 && i < 0x200) continue;
        if (work[i] != r[i]) firstDiff = i;
      }
      if (firstDiff < 0) ok88[sub]++;
      else { bad88[sub]++; if (shown < 20) { shown++; printf("  88 %02X $7C=%02X: first diff $%05X rom=%02X port=%02X\n", sub,
                                                             r[0x7C], firstDiff, r[firstDiff], work[firstDiff]); } }
    }
    #undef NEXT2
    printf("sweepfxops-88: D1/FBCE sub-ops 00 01 02 03 (D1/FCF4 FC38 FC96 FBDA) -> %d/64 %d/64 %d/64 %d/64 byte-exact "
           "(%d mismatched, %d lost)\n", ok88[0], ok88[1], ok88[2], ok88[3], bad88[0] + bad88[1] + bad88[2] + bad88[3], lost88);
    if (bad88[0] || bad88[1] || bad88[2] || bad88[3] || lost88) bad++;
  }
  CtOracleDestroy(s); free(rom); free(seed);
  return (bad || lost || stop || ok == 0) ? 1 : 0;
}
// --sweepfx80: effect-program ops 80.04 80.05 80.12 AF B3 B8 E3, and A1 (which shares B8's triangle raster,
// battleFxTriRasterV), against battleFleeProgOp at the first D1 site of each distinct (op, operand), entered as
// --sweepfxops enters them. DA shares the raster too, but its head (CD/1937's arms, CE/E7CF) leaves $49-$4D the port does
// not write, so --sweepfxquad grades it from $50 up. WRAM is seeded noise; for the triangle ops a quarter of the cases
// each put points 0-1 on one line, point 0 or 1 on line 0, or points 0-1 on one column.
// Compared: all 128 KB but $0000-$002A (the DP the battle NMI saves at D1/E7A9 and restores at D1/E885), $0040-$0044 and
// the stack, and $40 against the port's (every op here is two bytes). CT_SWEEPFX80_SEED=<128 KB WRAM>: replay one
// cartridge visit, as --sweepfxops.
int runSweepFx80(const char* romPath) {
  static const uint16_t SITES[] = { 0x9AB7 /* 80 04 */, 0x6DBD /* 80 05 */, 0x90F7 /* 80 12 */, 0x8522 /* AF 00 */,
                                    0x9AC7 /* B3 64 */, 0x8A9E /* B8 00 */, 0x6DB2 /* E3 00 */,
                                    0x6B1A /* A1 00 */, 0x72E9 /* A1 01 */ };
  int NS = (int)(sizeof SITES / sizeof SITES[0]);
  uint8_t* seed = NULL; int seedSite = -1, seedX = 0;
  { const char* sp = getenv("CT_SWEEPFX80_SEED");
    if (sp && *sp) {
      int sl = 0; seed = CtReadFile(sp, &sl);
      if (!seed || sl < 0x20000) { printf("FAIL: cannot read a 128 KB WRAM seed '%s'\n", sp); free(seed); return 2; }
      seedSite = ((seed[0x40] | (seed[0x41] << 8)) - 1) & 0xFFFF; seedX = seed[0x43];
      NS = 1;
    } }
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  if (!CtBattleLoadRom(romPath)) { printf("FAIL: battle ROM load\n"); free(rom); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  uint32_t rng = 0x5EED0080;
  #define NEXT() (rng = rng * 1103515245u + 12345u, (int)((rng >> 16) & 0xFF))
  int ok = 0, bad = 0, lost = 0, stop = 0, shown = 0, cases = 0, perOp[256] = { 0 }, perOpBad[256] = { 0 };
  int reps = 256;
  { const char* e = getenv("CT_SWEEPFX80_REPS"); if (e && atoi(e) > 0) reps = atoi(e); }
  if (seed) reps = 1;
  for (int si = 0; si < NS; si++) {
    int at = seed ? seedSite : SITES[si], op = rom[0x110000 + at], o = rom[0x110000 + at + 1];
    for (int c = 0; c < reps; c++) {
      uint8_t* r = s->ram;
      int X = (c & 1) ? 0x10 : 0x00;
      if (seed) { memcpy(r, seed, 0x20000); X = seedX; }
      else {
        for (int i = 0; i < 0x20000; i++) r[i] = (uint8_t)NEXT();
        int q = (c >> 1) & 3;
        if (op == FXOP_WEDGE_FILL || op == FXOP_TRIANGLE_FILL) {
          int k = o & 0xFF;
          if (q == 1) r[BR_FX3D_TRI_Y + 4 + k] = r[BR_FX3D_TRI_Y + k];               // y0 = y1
          if (q == 2) r[((c >> 3) & 1) ? 0xCAF0 + k : 0xCAEC + k] = 0;   // an apex on line 0
          if (q == 3) r[BR_FX3D_TRI_X + 4 + k] = r[BR_FX3D_TRI_X + k];               // x0 = x1
        }
      }
      r[0x0040] = (uint8_t)at; r[0x0041] = (uint8_t)(at >> 8); r[0x0042] = 0xD1;
      memcpy(work, r, 0x20000);
      int pp = CtBattleFxProgOpMem(work, X, at);
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = (uint16_t)op; s->cpu->x = (uint16_t)X; s->cpu->y = 0;
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xCD; s->cpu->pc = 0x16A6;
      cases++; perOp[op]++;
      if (CtOracleRunToPC(s, 0xCD, 0xFFFE, 2000000) < 0) { lost++; perOpBad[op]++; continue; }
      if (pp < 0) { stop++; perOpBad[op]++; continue; }
      int romP = r[0x40] | (r[0x41] << 8);
      int firstDiff = -1;
      for (int i = 0x2B; i < 0x20000 && firstDiff < 0; i++) {
        if ((i >= 0x40 && i <= 0x44) || (i >= 0x100 && i < 0x200)) continue;
        if (work[i] != r[i]) firstDiff = i;
      }
      if (firstDiff < 0 && romP == pp) { ok++; continue; }
      bad++; perOpBad[op]++;
      if (shown < 16) { shown++;
        printf("  D1/%04X op %02X %02X slot %02X $7C=%02X: ", at, op, o, X, r[0x7C]);
        if (romP != pp) printf("$40 rom %04X port %04X  ", romP, pp);
        if (firstDiff >= 0) {
          int n = 0;
          printf("differs at");
          for (int i = firstDiff; i < 0x20000 && n < 8; i++) {
            if ((i >= 0x40 && i <= 0x44) || (i >= 0x100 && i < 0x200)) continue;
            if (work[i] != r[i]) { printf(" $%05X rom=%02X port=%02X", i, r[i], work[i]); n++; }
          }
        }
        printf("\n");
      }
    }
  }
  #undef NEXT
  printf("sweepfx80: %d sites x %d cases -> %d/%d byte-exact (%d mismatched, %d port STOPs, %d lost); per op:", NS, reps, ok,
         cases, bad, stop, lost);
  for (int o = 0; o < 256; o++) if (perOp[o]) printf(" %02X %d/%d", o, perOp[o] - perOpBad[o], perOp[o]);
  if (seed) printf("  (replay of D1/%04X slot %02X from the seed)", seedSite, seedX);
  printf("\n");
  CtOracleDestroy(s); free(rom); free(seed);
  return (bad || lost || stop || ok == 0) ? 1 : 0;
}
// --sweepfxmisc: battle effect-program ops D0 D1 D3 D4 D5 D6 DF E7 E8 E9 EE F0 F4 (battle.c battleFxOpsMisc) against the
// ROM's handlers at one D1 site per distinct (op, operands) the programs hold (programs 00 4E 6B 75 7E 83 89, see
// disasm/notes/battle_fx_program_census.md), entered through CD/16A6 as --sweepfxops (so the carry DF's first `ADC $7C`
// meets is the ASL's). WRAM is seeded noise; a quarter of the cases steer to where the branches split: D5's $CAA4,X = 0,
// D6's $CAA4,X = $5D8E, E8's $CD38 and EE's $5DA1/$CD3A/$CD3B in the programs' range.
// Compared: all 128 KB but $0040-$0044 and the stack (the DP locals $45-$4A included), for F4 also not $00-$2A (D1/F9AF's
// scratch, restored by the battle NMI), and $40 against the port's `p` (length or jump target).
// CT_SWEEPFXMISC_SEED=<128 KB WRAM>: replay one cartridge visit, as --sweepfxops.
int runSweepFxMisc(const char* romPath) {
  static const uint16_t SITES[] = {
    0x6B96, 0x6D89, 0x6E3A, 0x6E46, 0x70F1, 0x7101, 0x710A, 0x746D, 0x746F, 0x7478, 0x747A, 0x748A,
    0x7770, 0x777B, 0x7782, 0x82CE, 0x8347, 0x8378, 0x839A, 0x839F, 0x83AE, 0x83CB, 0x83D2,
  };
  int NS = (int)(sizeof SITES / sizeof SITES[0]);
  uint8_t* seed = NULL; int seedSite = -1, seedX = 0;
  { const char* sp = getenv("CT_SWEEPFXMISC_SEED");
    if (sp && *sp) {
      int sl = 0; seed = CtReadFile(sp, &sl);
      if (!seed || sl < 0x20000) { printf("FAIL: cannot read a 128 KB WRAM seed '%s'\n", sp); free(seed); return 2; }
      seedSite = ((seed[0x40] | (seed[0x41] << 8)) - 1) & 0xFFFF; seedX = seed[0x43];
      NS = 1;
    } }
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); free(seed); return 2; }
  if (!CtBattleLoadRom(romPath)) { printf("FAIL: battle ROM load\n"); free(rom); free(seed); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); free(seed); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  uint32_t rng = 0x13579BDF;
  #define NEXT() (rng = rng * 1103515245u + 12345u, (int)((rng >> 16) & 0xFF))
  int ok = 0, bad = 0, lost = 0, stop = 0, shown = 0, cases = 0, perOp[256] = { 0 }, perOpBad[256] = { 0 };
  int moved[256] = { 0 }, fell[256] = { 0 };                       // $40 left at or before the op (a branch back) vs. after
  int reps = 256;
  { const char* e = getenv("CT_SWEEPFXMISC_REPS"); if (e && atoi(e) > 0) reps = atoi(e); }
  if (seed) reps = 1;
  for (int si = 0; si < NS; si++) {
    int at = seed ? seedSite : SITES[si], op = rom[0x110000 + at];
    int b0 = rom[0x110000 + ((at + 1) & 0xFFFF)], b1 = rom[0x110000 + ((at + 2) & 0xFFFF)];
    for (int c = 0; c < reps; c++) {
      uint8_t* r = s->ram;
      int X = (c & 1) ? 0x10 : 0x00;
      if (seed) { memcpy(r, seed, 0x20000); X = seedX; }
      else {
        for (int i = 0; i < 0x20000; i++) r[i] = (uint8_t)NEXT();
        r[0x007C] = (uint8_t)NEXT(); r[0x007D] = (uint8_t)NEXT();
        if ((c & 3) == 2) {                                        // the split points
          if (op == FXOP_LOOP_UNTIL_RADIUS_ZERO) r[BR_FX_SHAPE_RADIUS + b0] = 0;
          if (op == FXOP_LOOP_UNTIL_RADIUS_FULL) r[BR_FX_SHAPE_RADIUS + b0] = r[0x5D8E];
          if (op == FXOP_BAND_GROW) r[BR_FX_BAND_HALF_HEIGHT] = (uint8_t)(NEXT() % 0x60);
          if (op == FXOP_POINT_BAND_GROW) { r[0x5DA1] = (uint8_t)(8 + NEXT() % 0xCD); r[0xCD3A] = (uint8_t)(NEXT() % 9); r[0xCD3B] = (uint8_t)(NEXT() % 10); }
          if (op == FXOP_RADIUS_GROW) r[0x5D8E] = (uint8_t)(NEXT() & 0x3F);
          if (op == FXOP_RADIUS_SHRINK) r[0x5D89] = (uint8_t)(NEXT() & 0x0F);
        }
      }
      r[0x0040] = (uint8_t)at; r[0x0041] = (uint8_t)(at >> 8); r[0x0042] = 0xD1;
      memcpy(work, r, 0x20000);
      int pp = CtBattleFxProgOpMem(work, X, at);
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = (uint16_t)op; s->cpu->x = (uint16_t)X; s->cpu->y = 0;
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xCD; s->cpu->pc = 0x16A6;
      cases++; perOp[op]++;
      if (CtOracleRunToPC(s, 0xCD, 0xFFFE, 4000000) < 0) { lost++; perOpBad[op]++; continue; }
      if (pp < 0) { stop++; perOpBad[op]++; continue; }
      int romP = r[0x40] | (r[0x41] << 8);
      if (romP <= at) moved[op]++; else fell[op]++;
      int firstDiff = -1;
      for (int i = 0; i < 0x20000 && firstDiff < 0; i++) {
        if ((i >= 0x40 && i <= 0x44) || (i >= 0x100 && i < 0x200)) continue;
        if (op == FXOP_SWAYING_BEAM && i <= 0x2A) continue;
        if (work[i] != r[i]) firstDiff = i;
      }
      if (firstDiff < 0 && romP == pp) { ok++; continue; }
      bad++; perOpBad[op]++;
      if (shown < 16) { shown++;
        printf("  D1/%04X op %02X %02X %02X slot %02X $7C=%02X: ", at, op, b0, b1, X, r[0x7C]);
        if (romP != pp) printf("$40 rom %04X port %04X  ", romP, pp);
        if (firstDiff >= 0) printf("first diff $%05X rom=%02X port=%02X", firstDiff, r[firstDiff], work[firstDiff]);
        printf("\n");
      }
    }
  }
  #undef NEXT
  printf("sweepfxmisc: %d sites x %d cases -> %d/%d byte-exact (%d mismatched, %d port STOPs, %d lost); per op (exact/cases, "
         "$40 back|on):", NS, reps, ok, cases, bad, stop, lost);
  for (int o = 0; o < 256; o++) if (perOp[o]) printf(" %02X %d/%d %d|%d", o, perOp[o] - perOpBad[o], perOp[o], moved[o], fell[o]);
  if (seed) printf("  (replay of D1/%04X slot %02X from the seed)", seedSite, seedX);
  printf("\n");
  CtOracleDestroy(s); free(rom); free(seed);
  return (bad || lost || stop || ok == 0) ? 1 : 0;
}
// --sweepfx3d: battle effect-program ops A8 BA BC BE (the rotated 3-D objects, battle.c battleFxOpA8 / BA / BC / BE)
// against the ROM's handlers at every site the programs hold them (A8 x28, BC x22, BE x6, BA x12), entered through CD/16A6
// as --sweepfxops, over whole-WRAM noise. Compared: all 128 KB but $0000-$002A (the battle NMI's scratch, saved to $CC65
// at D1/E7A9 and restored at D1/E885), $0040-$0044 and the stack, so $45-$51 (the rotation's angles, CD/211B's scale
// locals, CD/38B6's line base) are graded; and $40 (the length law: A8 10, BC 6, BA/BE 2). The multiplier and WMDATA
// (CD/3685's 16-bit `STA $217F`) are the oracle's.
int runSweepFx3d(const char* romPath) {
  static const uint16_t SITES[] = {
    0x6AF3, 0x6B10, 0x6B39, 0x6B62, 0x925F, 0x927A, 0x9892, 0x989E, 0x98AA, 0x98CF, 0x98F2, 0x9915, 0x993B, 0x995E,   // A8
    0x9981, 0x9F19, 0x9F23, 0x9F3C, 0x9F48, 0x9F5A, 0x9F66, 0x9FA4, 0x9FB2, 0x9FBE, 0x9FD0, 0x9FDC, 0x9FEE, 0x9FFA,
    0x7F3A, 0x8024, 0x8030, 0x803F, 0x804B, 0x805A, 0x8066, 0x934E, 0x9360, 0x9372, 0x93AF, 0x93BE, 0x93CD, 0x93DF,   // BC
    0x93EE, 0x93FD, 0x944B, 0x945F, 0x9471, 0x948B, 0x949C, 0x94AB,
    0x802A, 0x8036, 0x8045, 0x8051, 0x8060, 0x806C,                                                                   // BE
    0x8141, 0x814A, 0x8158, 0x8161, 0x816F, 0x8178, 0x81AC, 0x81B2, 0x81BD, 0x81C3, 0x81CE, 0x81D4,                 // BA
  };
  int NS = (int)(sizeof SITES / sizeof SITES[0]);
  // CT_SWEEPFX3D_SEED=<128 KB WRAM>: replay one cartridge visit, as --sweepfxops.
  uint8_t* seed = NULL; int seedSite = -1, seedX = 0;
  { const char* sp = getenv("CT_SWEEPFX3D_SEED");
    if (sp && *sp) {
      int sl = 0; seed = CtReadFile(sp, &sl);
      if (!seed || sl < 0x20000) { printf("FAIL: cannot read a 128 KB WRAM seed '%s'\n", sp); free(seed); return 2; }
      seedSite = ((seed[0x40] | (seed[0x41] << 8)) - 1) & 0xFFFF; seedX = seed[0x43];
      NS = 1;
    } }
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); free(seed); return 2; }
  if (!CtBattleLoadRom(romPath)) { printf("FAIL: battle ROM load\n"); free(rom); free(seed); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); free(seed); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000], pre[0x700];
  uint32_t rng = 0x5EED3D01;
  #define NEXT() (rng = rng * 1103515245u + 12345u, (int)((rng >> 16) & 0xFF))
  int ok = 0, bad = 0, lost = 0, stop = 0, shown = 0, cases = 0, drew = 0, perOp[256] = { 0 }, perOpBad[256] = { 0 };
  int reps = 64;
  { const char* e = getenv("CT_SWEEPFX3D_REPS"); if (e && atoi(e) > 0) reps = atoi(e); }
  if (seed) reps = 1;
  for (int si = 0; si < NS; si++) {
    int at = seed ? seedSite : SITES[si], op = rom[0x110000 + at];
    for (int c = 0; c < reps; c++) {
      uint8_t* r = s->ram;
      int X = (c & 1) ? 0x10 : 0x00;
      if (seed) { memcpy(r, seed, 0x20000); X = seedX; }
      else {
        for (int i = 0; i < 0x20000; i++) r[i] = (uint8_t)NEXT();
        if (c & 2) { r[BR_FX3D_SCALE] = 0xFF; r[0xCAFD] = 0xFF; }        // half the cases at A7's full scale
      }
      r[0x0040] = (uint8_t)at; r[0x0041] = (uint8_t)(at >> 8); r[0x0042] = 0xD1;
      memcpy(work, r, 0x20000);
      memcpy(pre, r + 0xC161, sizeof pre);
      int pp = CtBattleFxProgOpMem(work, X, at);
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = (uint16_t)op; s->cpu->x = (uint16_t)X; s->cpu->y = 0;
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xCD; s->cpu->pc = 0x16A6;
      cases++; perOp[op]++;
      if (CtOracleRunToPC(s, 0xCD, 0xFFFE, 400000) < 0) { lost++; perOpBad[op]++; continue; }
      if (pp < 0) { stop++; perOpBad[op]++; continue; }
      if (op == FXOP_MODEL_SPIN || op == FXOP_MODEL_DRAW_20) {      // liveness: a window line the ROM filled
        for (int i = 0xC161; i < 0xC861; i++) if (r[i] != pre[i - 0xC161]) { drew++; break; }
      }
      int romP = r[0x40] | (r[0x41] << 8);
      int firstDiff = -1;
      for (int i = 0; i < 0x20000 && firstDiff < 0; i++) {
        if (i <= 0x2A || (i >= 0x40 && i <= 0x44) || (i >= 0x100 && i < 0x200)) continue;
        if (work[i] != r[i]) firstDiff = i;
      }
      if (firstDiff < 0 && romP == pp) { ok++; continue; }
      bad++; perOpBad[op]++;
      if (shown < 16) { shown++;
        printf("  D1/%04X op %02X slot %02X $7C=%02X: ", at, op, X, r[0x7C]);
        if (romP != pp) printf("$40 rom %04X port %04X  ", romP, pp);
        if (firstDiff >= 0) printf("first diff $%05X rom=%02X port=%02X", firstDiff, r[firstDiff], work[firstDiff]);
        printf("\n");
      }
    }
  }
  #undef NEXT
  printf("sweepfx3d: %d sites x %d cases -> %d/%d byte-exact (%d mismatched, %d port STOPs, %d lost); per op:", NS, reps, ok,
         cases, bad, stop, lost);
  for (int o = 0; o < 256; o++) if (perOp[o]) printf(" %02X %d/%d", o, perOp[o] - perOpBad[o], perOp[o]);
  printf("; BA/BE filled a window line in %d cases", drew);
  if (seed) printf("  (replay of D1/%04X slot %02X from the seed)", seedSite, seedX);
  printf("\n");
  CtOracleDestroy(s); free(rom); free(seed);
  return (bad || lost || stop || ok == 0) ? 1 : 0;
}
// --sweepbganim: the field's BG animation machines (disasm/notes/field_bg_anim.md) micro-executed against the port:
//   (1) FD/DE98 (tileanim.c CtTileAnimLoad) and FD/E292 (objslot.c CtObjSlotLoad) for every location, over junk-filled
//       records: compared $05B0..$05EB, $7F:0400..$7F:05FF and $0520..$05AF;
//   (2) FD/E022 (CtTileAnimRun) on seeded states -- half on a real location's loaded tables, half on random ones:
//       compared $051D, $05B0..$05EB and the whole of VRAM (the port's DMAs applied to the same starting VRAM);
//   (3) FD/E39C (CtObjSlotService with colourModes) on seeded records of modes 0/1/2/3/4/5/8+ (4/5 on sub-mode 0, the
//       ported one, on a range that ends inside the page; 6/7 are not ported and not seeded): compared $0520..$05AF
//       and $7E:2000..$25FF.
// Not compared: the DP scratch the three keep at $0500..$051A. Entry states are the callers' (C0/0112, C0/0116, C0/ED08,
// C0/00CD): M 8-bit, X/Y 16-bit; D = $0100 for FD/E39C (its DB is D's low byte); FD/E022 under the IRQ's forced blank.
// The return address sits at $1FF1 (FD/DE98 reads $01FE, the location record's offset).
#include "tileanim.h"
#include "objslot.h"
typedef struct { uint8_t* w; uint16_t* vram; int n; } SweepBgDma;
static void sweepBgDmaCb(void* ctx, int vramWord, int bank, int src, int bytes) {
  SweepBgDma* c = (SweepBgDma*)ctx;
  long base = (bank == 0x7F) ? 0x10000 : (bank == 0x7E) ? 0 : -1;
  if (base < 0) return;
  for (int i = 0; i < bytes / 2; i++) {
    int a = (src + 2 * i) & 0xFFFF, b = (src + 2 * i + 1) & 0xFFFF;
    c->vram[(vramWord + i) & 0x7FFF] = (uint16_t)(c->w[base + a] | (c->w[base + b] << 8));
  }
  c->n++;
}
static int sweepBgCall(Snes* s, uint8_t bank, uint16_t pc, int dp) {
  uint8_t* r = s->ram;
  s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
  s->cpu->dp = (uint16_t)dp; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
  s->cpu->waiting = false; s->cpu->stopped = false;
  s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
  s->cpu->sp = 0x1FF0; r[0x1FF1] = 0xFD; r[0x1FF2] = 0xFF; r[0x1FF3] = 0xFD;       // RTL -> FD:FFFE
  s->cpu->k = bank; s->cpu->pc = pc;
  return CtOracleRunToPC(s, 0xFD, 0xFFFE, 2000000) < 0 ? 0 : 1;
}
int runSweepBgAnim(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  static uint16_t pv[0x8000];
  uint8_t* r = s->ram;
  uint32_t rng = 0x13579BDF;
  // Preserve MSVC's pinned paired draws without unsequenced writes to rng.
  #define NEXT() (rng = rng * 1103515245u + 12345u, (int)((rng >> 16) & 0xFF))
  int ok[3] = { 0 }, bad[3] = { 0 }, lost[3] = { 0 }, shown = 0;
  int locAnims = 0, fcSeen[3] = { 0 }, palSeen[4] = { 0 }, dmas = 0, carries = 0, applies[9] = { 0 }, subSeen[8] = { 0 };
  // (1) the two loaders, every location
  for (int loc = 0; loc < 512; loc++) {
    for (int i = 0x0500; i < 0x05F0; i++) r[i] = (uint8_t)NEXT();
    for (int i = 0x10400; i < 0x10600; i++) r[i] = (uint8_t)NEXT();
    r[0x01FE] = (uint8_t)(loc * 14); r[0x01FF] = (uint8_t)((loc * 14) >> 8);
    memcpy(work, r, 0x20000);
    CtTileAnimLoad(work, rom, len, loc);
    CtObjSlotLoad(work, rom, len, loc);
    if (!sweepBgCall(s, 0xFD, 0xDE98, 0x0100) || !sweepBgCall(s, 0xFD, 0xE292, 0x0100)) { lost[0]++; continue; }
    static const int RG[][2] = { { 0x05B0, 60 }, { 0x10400, 0x200 }, { 0x0520, 0x90 } };
    int diff = -1;
    for (int g = 0; g < 3 && diff < 0; g++)
      for (int i = 0; i < RG[g][1]; i++) if (work[RG[g][0] + i] != r[RG[g][0] + i]) { diff = RG[g][0] + i; break; }
    if (diff < 0) ok[0]++;
    else { bad[0]++; if (shown++ < 10) printf("  loader loc %03X: first diff $%05X rom=%02X port=%02X\n", loc, diff, r[diff], work[diff]); }
    int any = 0;
    for (int k = 0; k < 12; k++) {
      const uint8_t* q = r + 0x05B0 + k * 5;
      if (q[3] & 0x80) continue;
      any = 1;
    }
    locAnims += any;
    for (int k = 0; k < 6; k++) { int m = r[0x0520 + k * 12] & 0xF0; palSeen[m == 0x10 ? 0 : m == 0x20 ? 1 : m == 0x30 ? 2 : m == 0x80 ? 3 : 0] += (m != 0); }
  }
  for (int ts = 0; ts < 64; ts++) {                                                // which frame counts the table holds
    long X = rom[0x3DF290 + ts * 2] | (rom[0x3DF291 + ts * 2] << 8);
    int fc = rom[0x3DF310 + X];
    if (fc != 0x80) fcSeen[fc == 2 ? 0 : fc == 4 ? 1 : 2]++;
  }
  // (2) the runner
  for (int c = 0; c < 3000; c++) {
    NEXT(); int byte = NEXT();
    int loc = byte | ((byte & 1) << 8);
    for (int i = 0x10000; i < 0x20000; i++) r[i] = (uint8_t)NEXT();
    if (c & 1) { CtTileAnimLoad(r, rom, len, loc); }                               // a real location's tables
    else for (int k = 0; k < 12; k++) {                                            // or random ones (steps up to $3FC)
      uint8_t* q = r + 0x05B0 + k * 5;
      q[2] = (uint8_t)NEXT(); q[3] = (uint8_t)((NEXT() % 5 == 0) ? 0x80 | NEXT() : NEXT() & 0x7F); q[4] = (NEXT() & 1) ? 0x7F : 0x7E;
      for (int j = 0; j < 8; j++) { int st = (NEXT() & 0xFF) << 2; r[0x10400 + k * 0x20 + j * 2] = (uint8_t)st; r[0x10401 + k * 0x20 + j * 2] = (uint8_t)(st >> 8); }
    }
    for (int k = 0; k < 12; k++) { r[0x05B0 + k * 5] = (uint8_t)NEXT(); r[0x05B1 + k * 5] = (uint8_t)NEXT(); }
    r[0x051D] = (uint8_t)NEXT();
    for (int i = 0; i < 0x8000; i++) { NEXT(); int byte = NEXT(); s->ppu->vram[i] = (uint16_t)(byte | (byte << 8)); }
    memcpy(work, r, 0x20000); memcpy(pv, s->ppu->vram, sizeof pv);
    int acc0[12]; for (int k = 0; k < 12; k++) acc0[k] = r[0x05B0 + k * 5] | (r[0x05B1 + k * 5] << 8);
    SweepBgDma dc = { work, pv, 0 };
    CtTileAnimRun(work, sweepBgDmaCb, &dc);
    s->ppu->forcedBlank = true;
    if (!sweepBgCall(s, 0xFD, 0xE022, 0x0000)) { lost[1]++; continue; }
    int diff = -1;
    if (work[0x051D] != r[0x051D]) diff = 0x051D;
    for (int i = 0; i < 60 && diff < 0; i++) if (work[0x05B0 + i] != r[0x05B0 + i]) diff = 0x05B0 + i;
    for (int i = 0; i < 0x8000 && diff < 0; i++) if (pv[i] != s->ppu->vram[i]) diff = 0x100000 + i;
    dmas += dc.n;
    for (int k = 0; k < 12; k++) {
      int a1 = r[0x05B0 + k * 5] | (r[0x05B1 + k * 5] << 8);
      if (a1 != acc0[k] && ((a1 ^ acc0[k]) & 0x0E00) && (a1 & 0x01FF)) carries++;   // a slot change that kept a remainder
    }
    if (diff < 0) ok[1]++;
    else { bad[1]++; if (shown++ < 10) printf("  runner case %d: first diff %s$%04X\n", c, diff >= 0x100000 ? "VRAM " : "", diff & 0xFFFF); }
  }
  // (3) the colour service
  for (int c = 0; c < 6000; c++) {
    NEXT(); int byte = NEXT();
    int loc = byte | ((byte & 1) << 8);
    for (int i = 0x2000; i < 0x2600; i++) r[i] = (uint8_t)NEXT();
    for (int i = 0x0520; i < 0x05B0; i++) r[i] = (uint8_t)NEXT();
    if (c & 1) CtObjSlotLoad(r, rom, len, loc);
    for (int k = 0; k < 12; k++) {
      uint8_t* q = r + 0x0520 + k * 12;
      if ((c & 1) && k < 6 && (q[0] & 0xF0)) { q[5] = (uint8_t)(1 + (NEXT() & 7)); q[4] = (uint8_t)(NEXT() % q[5]); continue; }
      static const uint8_t M[8] = { 0x00, 0x10, 0x20, 0x30, 0x40, 0x50, 0x80, 0x90 };
      NEXT(); int byte = NEXT();
      int m = M[byte & 7] | (byte & 0x0F);
      q[0] = (uint8_t)m; q[1] = (uint8_t)NEXT(); q[2] = (uint8_t)(1 + (NEXT() % 15));
      q[5] = (uint8_t)(1 + (NEXT() & 7)); q[4] = (uint8_t)(NEXT() % q[5]);
      q[3] = (uint8_t)(NEXT() % ((m & 0x0F) + 1));
      if ((m & 0xF0) == 0x40 || (m & 0xF0) == 0x50) {                             // mode 4: sub-mode 0, the ported arm; mode 5:
        q[6] = ((m & 0xF0) == 0x50) ? (uint8_t)(NEXT() & 7) : 0;                   //   every arm of FD/E5ED (0-6, 7 = E708 too),
        if (q[1] + q[2] > 0x100) q[1] = (uint8_t)(0x100 - q[2]);                   //   on a range inside the page (objslotPalRange
        if ((m & 0xF0) == 0x50 && (m & 0x0F) != 0) subSeen[q[6]]++;                //   stops at colour 256; the ROM runs on)
      }
      else { q[6] = (uint8_t)NEXT(); q[7] = (uint8_t)NEXT(); q[8] = 0xF6; }
      q[9] = (uint8_t)NEXT(); q[10] = (uint8_t)(0xE0 | (NEXT() & 0x1F)); q[11] = 0xFD;
    }
    memcpy(work, r, 0x20000);
    for (int k = 0; k < 12; k++) { const uint8_t* q = r + 0x0520 + k * 12; if ((uint8_t)(q[4] + 1) == q[5]) applies[q[0] >> 4 > 8 ? 8 : q[0] >> 4]++; }
    CtObjSlotIo io = { work, NULL, NULL, NULL, 0, 1, rom, len };
    CtObjSlotService(&io);
    if (!sweepBgCall(s, 0xFD, 0xE39C, 0x0100)) { lost[2]++; continue; }
    int diff = -1;
    for (int i = 0x0520; i < 0x05B0 && diff < 0; i++) if (work[i] != r[i]) diff = i;
    for (int i = 0x2000; i < 0x2600 && diff < 0; i++) if (work[i] != r[i]) diff = i;
    if (diff < 0) ok[2]++;
    else { bad[2]++; if (shown++ < 10) printf("  service case %d: first diff $%04X rom=%02X port=%02X\n", c, diff, r[diff], work[diff]); }
  }
  // (4) FD/E82C's sub-modes (mode 4, toward white: 0 = E8D7, 1 E962, 2 E98F, 3 EA5C, 4 E935, 5 E9CA, 6+ EA11), on its own
  // seed: records of mode 4x with a random sub-mode 0-9, acc, limit, step and period, on a range inside the page; the
  // rest of the table off. Compared as (3).
  int wOk = 0, wBad = 0, wLost = 0, wSub[8] = { 0 }, wApplied = 0;
  { uint32_t rng2 = 0x0BADF00D;
    #define NEXT2() (rng2 = rng2 * 1103515245u + 12345u, (int)((rng2 >> 16) & 0xFF))
    for (int c = 0; c < 4000; c++) {
      for (int i = 0x2000; i < 0x2600; i++) r[i] = (uint8_t)NEXT2();
      for (int i = 0x0520; i < 0x05B0; i++) r[i] = (uint8_t)NEXT2();
      for (int k = 0; k < 12; k++) {
        uint8_t* q = r + 0x0520 + k * 12;
        if (NEXT2() & 1) { q[0] = 0; continue; }
        q[0] = (uint8_t)(0x40 | (NEXT2() & 0x0F)); q[2] = (uint8_t)(1 + (NEXT2() % 0x40)); q[1] = (uint8_t)NEXT2();
        if (q[1] + q[2] > 0x100) q[1] = (uint8_t)(0x100 - q[2]);
        q[5] = (uint8_t)((NEXT2() % 7 == 0) ? (0x80 | NEXT2()) : 1 + (NEXT2() & 3));
        q[4] = (uint8_t)((NEXT2() & 3) ? q[5] - 1 : NEXT2());       // mostly on the tick that applies
        q[6] = (uint8_t)(NEXT2() % 10);
        if ((uint8_t)(q[4] + 1) == q[5]) { wApplied++; wSub[q[6] > 7 ? 7 : q[6]]++; }
      }
      memcpy(work, r, 0x20000);
      CtObjSlotIo io = { work, NULL, NULL, NULL, 0, 1, rom, len };
      CtObjSlotService(&io);
      if (!sweepBgCall(s, 0xFD, 0xE39C, 0x0100)) { wLost++; continue; }
      int diff = -1;
      for (int i = 0x0520; i < 0x05B0 && diff < 0; i++) if (work[i] != r[i]) diff = i;
      for (int i = 0x2000; i < 0x2600 && diff < 0; i++) if (work[i] != r[i]) diff = i;
      if (diff < 0) wOk++;
      else { wBad++; if (shown++ < 10) printf("  white case %d: first diff $%04X rom=%02X port=%02X\n", c, diff, r[diff], work[diff]); }
    }
    #undef NEXT2
  }
  #undef NEXT
  printf("sweepbganim: FD/DE98 + FD/E292 vs CtTileAnimLoad + CtObjSlotLoad -> %d/512 locations byte-exact (%d mismatched, %d lost); "
         "FD/E022 vs CtTileAnimRun -> %d/3000 (%d, %d); FD/E39C vs CtObjSlotService -> %d/6000 (%d, %d); "
         "liveness: %d locations animate tiles, tilesets with 2/4/8 frames %d/%d/%d, colour records 1x/2x/3x/8x %d/%d/%d/%d, "
         "%d DMAs, %d carried steps, applies of modes 1/2/3/8 %d/%d/%d/%d, mode-5 records of sub-modes 0-7 %d/%d/%d/%d/%d/%d/%d/%d\n",
         ok[0], bad[0], lost[0], ok[1], bad[1], lost[1], ok[2], bad[2], lost[2], locAnims, fcSeen[0], fcSeen[1], fcSeen[2],
         palSeen[0], palSeen[1], palSeen[2], palSeen[3], dmas, carries, applies[1], applies[2], applies[3], applies[8],
         subSeen[0], subSeen[1], subSeen[2], subSeen[3], subSeen[4], subSeen[5], subSeen[6], subSeen[7]);
  printf("sweepbganim-white: FD/E39C mode 4 (FD/E82C) vs CtObjSlotService -> %d/4000 byte-exact (%d mismatched, %d lost); "
         "liveness: %d records applied, of sub-modes 0-6/7+ %d/%d/%d/%d/%d/%d/%d/%d\n", wOk, wBad, wLost, wApplied,
         wSub[0], wSub[1], wSub[2], wSub[3], wSub[4], wSub[5], wSub[6], wSub[7]);
  CtOracleDestroy(s); free(rom);
  return (bad[0] || bad[1] || bad[2] || lost[0] || lost[1] || lost[2] || wBad || wLost) ? 1 : 0;
}
// --sweepshake: the battle NMI's CD/0929-092C pair, CD/06B4 (the three BG layers' per-line scroll records, four variants by
// $CA92) and CD/0B51 (the screen shake's two axes, $CCC0's hand-out, CD/0C48's record commit), against battle.c's
// battleScrollFill + battleFxPalCommit on seeded states. Entry state: the NMI's at CD/0929 (M 8-bit, X/Y 16-bit, B = 0 for
// the 16-bit TAX/TAY, DB = $7E, DP = 0); CD/0B51 runs with the widths CD/06B4 returns (`TDC / SEP #20 / REP #10`). The
// inputs reach every re-roll and amplitude branch, every $CCC0 mask, all four fill variants with the wave flags on and off,
// and $CCE5's two copies (the bit-7 one is 12 bytes: `LDA #000B`).
// Compared: $CCA4..$CCF0, the records $BC80..$BE8F, $0580..$05B7, $7C/$7D. Not compared: the DP locals ($1A-$1F, $45-$50).
int runSweepShake(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  if (!CtBattleLoadRom(romPath)) { printf("FAIL: battle ROM load\n"); free(rom); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  uint32_t rng = 0x2468ACE1;
  #define NEXT() (rng = rng * 1103515245u + 12345u, (int)((rng >> 16) & 0xFF))
  int ok = 0, bad = 0, lost = 0, shown = 0, cases = 0;
  int live[8] = { 0 };   // re-roll X, step down X, axis X off, step up X, re-roll Y, variant 2/3 wave, $CCE5 bit 7, bit 0
  for (int c = 0; c < 6000; c++) {
    uint8_t* r = s->ram;
    for (int i = 0; i < 0x210; i++) r[0xBC80 + i] = (uint8_t)(0x96 ^ (i * 7));
    for (int i = 0; i < 0x4D; i++) r[BR_SHAKE_OFFSET + i] = (uint8_t)NEXT();
    for (int i = 0; i < 0x38; i++) r[0x0580 + i] = (uint8_t)(0x3C ^ i);
    for (int i = 0; i < 12; i++) r[0x2C70 + i] = (uint8_t)NEXT();
    for (int i = 0; i < 4; i++) r[0xBB01 + i] = (c % 3) ? 0 : (uint8_t)NEXT();
    for (int i = 0; i < 8; i++) r[BR_FX_PROG_ANCHOR_X + i] = (uint8_t)NEXT();
    for (int i = 0; i < 6; i++) r[BR_FX_LINE_WAVE_LAYER + i] = ((c >> (i / 2)) & 1) ? (uint8_t)NEXT() : 0;
    for (int i = 0; i < 0x100; i++) r[0x0A00 + i] = (uint8_t)NEXT();
    r[BR_SCROLL_REFILL_MODE] = (uint8_t)(c % 4);
    for (int ax = 0; ax < 2; ax++) {                                // the two axes' counters, aimed at their branches
      int o = ax ? 0xCCB8 : 0xCCB0, k = (c >> (2 + ax * 3)) & 7;
      r[o] = (uint8_t)((k == 7) ? NEXT() : (k % 4));
      r[o + 3] = (uint8_t)(1 + (NEXT() & 3)); r[o + 2] = (uint8_t)((k & 1) ? r[o + 3] - 1 : NEXT() & 1);
      r[o + 5] = (uint8_t)(NEXT() & 3);       r[o + 4] = (uint8_t)((k & 2) ? r[o + 5] : 0);
      int rel = NEXT() % 4;
      r[o + 7] = (uint8_t)(NEXT() & 0x0F);
      r[o + 6] = (uint8_t)(rel == 0 ? r[o + 7] : rel == 1 ? (r[o + 7] + 1 + (NEXT() & 3)) & 0x1F : rel == 2 ? 1 : NEXT() & 0x0F);
      if (rel == 2) r[o + 7] = 0;
    }
    r[BR_SHAKE_LAYER_MASK] = (uint8_t)NEXT();
    { static const uint8_t E[5] = { 0x00, 0x01, 0x80, 0x81, 0x40 }; r[BR_PAL_RECORD_COMMIT] = E[c % 5]; }
    r[0x007C] = (uint8_t)NEXT(); r[0x007D] = (uint8_t)NEXT();
    memcpy(work, r, 0x20000);
    CtBattleShakeNmiMem(work);
    cases++;
    int in0 = r[BR_SHAKE_X_ON], in6 = r[0xCCB6], in8 = r[BR_SHAKE_Y_ON], inE = r[0xCCBE];
    int fail = 0;
    for (int pass = 0; pass < 2 && !fail; pass++) {
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xCD; s->cpu->pc = pass ? 0x0B51 : 0x06B4;
      if (CtOracleRunToPC(s, 0xCD, 0xFFFE, 400000) < 0) fail = 1;
    }
    if (fail) { lost++; continue; }
    static const int RANGES[][2] = { { 0xCCA4, 0x4D }, { 0xBC80, 0x210 }, { 0x0580, 0x38 }, { 0x007C, 2 } };
    int diff = 0, firstDiff = -1;
    for (int g = 0; g < 4 && !diff; g++)
      for (int i = 0; i < RANGES[g][1]; i++)
        if (work[RANGES[g][0] + i] != r[RANGES[g][0] + i]) { diff = 1; firstDiff = RANGES[g][0] + i; break; }
    if (r[0xCCB2] == 0 && in0) live[0]++;
    if (in0 && r[0xCCB6] < in6) live[1]++;
    if ((in0 && !r[BR_SHAKE_X_ON]) || (in8 && !r[BR_SHAKE_Y_ON])) live[2]++;
    if ((in0 && r[0xCCB6] > in6) || (in8 && r[0xCCBE] > inE)) live[3]++;
    if (r[0xCCBA] == 0 && in8) live[4]++;
    if ((c % 4) >= 2 && (r[BR_FX_LINE_WAVE_LAYER] | r[0xCC92] | r[0xCC95] | r[0xCC96])) live[5]++;
    if ((c % 5) == 2 || (c % 5) == 3) live[(c % 5) == 2 ? 6 : 7]++;
    if (!diff) ok++;
    else {
      bad++;
      if (shown < 10) { shown++;
        printf("  case %d var=%d: first diff $%04X rom=%02X port=%02X  rom CCA4..AF", c, c % 4, firstDiff, r[firstDiff], work[firstDiff]);
        for (int i = 0; i < 12; i++) printf(" %02X", r[BR_SHAKE_OFFSET + i]);
        printf("  port"); for (int i = 0; i < 12; i++) printf(" %02X", work[BR_SHAKE_OFFSET + i]);
        printf("\n");
      }
    }
  }
  #undef NEXT
  printf("sweepshake: CD/06B4 + CD/0B51 vs battleScrollFill + battleFxPalCommit -> %d/%d byte-exact (%d mismatched, %d lost); "
         "liveness: %d re-rolls X, %d steps down, %d steps up, %d axes turned off, %d re-rolls Y, %d waved fills, %d bit-7 / %d bit-0 commits\n",
         ok, cases, bad, lost, live[0], live[1], live[3], live[2], live[4], live[5], live[6], live[7]);
  CtOracleDestroy(s); free(rom);
  return (bad || lost || ok == 0) ? 1 : 0;
}
// --sweeparenascroll <state> <f0> <f1> -- the battle arena's BG1/BG2 scroll per scanline (battle_fx_lines.c CtBattleLinesFill:
// HDMA channels 1/2 over the records CD/06B4 fills, minus the staged $2C70..$2C76) against the oracle's PPU. For each frame F:
// the frame is stepped instruction by instruction and, on each new vPos v, the PPU's BG1/BG2 hScroll/vScroll are sampled (the
// values line v renders with: the transfers of lines 0..v-1); then the frame is run again from its saved start and the
// end-of-frame WRAM (the records this frame displayed: only the NMI writes them) goes through the port's function. Row v-1 of
// the port is line v. Prints how many rows agree per register and how many of them carried a shift at all (liveness).
int runSweepArenaScroll(const char* romPath, const char* statePath, int f0, int f1) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  static uint8_t w[0x20000];
  static CtFrameFight lines;
  int reg[225][4];
  long rows = 0, same[4] = { 0, 0, 0, 0 }, shifted = 0; int shown = 0;
  for (int f = 0; f < f0; f++) CtOracleRunFrame(s);
  for (int F = f0; F <= f1; F++) {
    StateHandler* sv = sh_init(true, NULL, 0); snes_handleState(s, sv);
    for (int v = 0; v < 225; v++) reg[v][0] = reg[v][1] = reg[v][2] = reg[v][3] = -1;
    { int prevV = s->vPos;                                          // to the top of the frame (as --hdma does)
      for (int guard = 0; guard < 4000000; guard++) { CtOracleStep(s); if (s->vPos < prevV) break; prevV = s->vPos; } }
    { int lastV = -1;
      for (int guard = 0; guard < 4000000; guard++) {
        int v = s->vPos;
        if (v >= 225) break;
        CtOracleStep(s);
        if (v == lastV) continue;
        lastV = v;
        reg[v][0] = s->ppu->bgLayer[0].hScroll & 0x3FF; reg[v][1] = s->ppu->bgLayer[0].vScroll & 0x3FF;
        reg[v][2] = s->ppu->bgLayer[1].hScroll & 0x3FF; reg[v][3] = s->ppu->bgLayer[1].vScroll & 0x3FF;
      } }
    { StateHandler* ld = sh_init(false, sv->data, sv->offset); snes_handleState(s, ld); sh_free(ld); }
    sh_free(sv);
    CtOracleRunFrame(s);
    memcpy(w, s->ram, 0x20000);
    CtBattleLinesFill(&lines, w, CtBattleArenaFillWords(w), NULL);
    const int16_t* d = lines.scroll[0];
    int base[4] = { (w[0x2C70] | (w[0x2C71] << 8)) & 0x3FF, (w[0x2C72] | (w[0x2C73] << 8)) & 0x3FF,
                    (w[0x2C74] | (w[0x2C75] << 8)) & 0x3FF, (w[0x2C76] | (w[0x2C77] << 8)) & 0x3FF };
    for (int y = 0; y < 224; y++) {
      int v = y + 1;
      if (reg[v][0] < 0) continue;
      rows++;
      int any = 0, bad = 0;
      for (int k = 0; k < 4; k++) {
        int port = (base[k] + d[y * 4 + k]) & 0x3FF;
        if (port == reg[v][k]) same[k]++; else bad = 1;
        if (d[y * 4 + k]) any = 1;
      }
      if (any) shifted++;
      if (bad && shown < 12) { shown++;
        printf("  f%d row %d: oracle bg1=(%d,%d) bg2=(%d,%d)  port bg1=(%d,%d) bg2=(%d,%d)\n", F, y,
               reg[v][0], reg[v][1], reg[v][2], reg[v][3], (base[0] + d[y * 4]) & 0x3FF, (base[1] + d[y * 4 + 1]) & 0x3FF,
               (base[2] + d[y * 4 + 2]) & 0x3FF, (base[3] + d[y * 4 + 3]) & 0x3FF); }
    }
  }
  printf("sweeparenascroll: f%d..f%d, %ld rows -> bg1 H %ld, V %ld, bg2 H %ld, V %ld identical; liveness: %ld rows shifted\n",
         f0, f1, rows, same[0], same[1], same[2], same[3], shifted);
  free(rom);
  return (same[0] == rows && same[1] == rows && same[2] == rows && same[3] == rows && rows) ? 0 : 1;
}
// --sweepfxcompose <state> <f0> <f1>: the battle effect layer's compositor (battle.c CtBattleFxLayerCompose) against the
// oracle's frames. For each frame F: render it with g_ppuFxBase (main screen without BG3 and OBJ, no clip, no math: the
// arena composite), then for real, then with only OBJ (g_ppuIsoBg = 4) to find the sprite pixels. The compositor runs on
// the base with the oracle's inputs (WRAM's HDMA tables, VRAM's $7C00 map / $5000 sheets, the window-select registers)
// and every non-sprite pixel is compared. `$7C` after F's NMI is one past the parity CD/0AEE used.
int runSweepFxCompose(const char* romPath, const char* statePath, int f0, int f1) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  if (!CtBattleLoadRom(romPath)) { printf("FAIL: battle ROM load\n"); return 2; }
  extern int g_ppuFxBase; extern int g_ppuIsoBg;
  extern int g_ppuMainPixOn; extern uint16_t g_ppuMainPix[240 * 256];
  static uint8_t fbBase[512 * 480 * 4], fbTrue[512 * 480 * 4], fbObj[512 * 480 * 4];
  static uint8_t rgb[256 * 224 * 3];
  static CtBattleHost hh;
  long totalBad = 0, totalPx = 0, fxPx = 0; int badFrames = 0;
  // The sprites' share (CtBattleFxObjMath), reported on its own line: the real frame's layer and CGRAM index per pixel
  // (g_ppuMainPix) give the OBJ pixels and their palettes; that OBJ colour is pasted raw on the compositor's output in place
  // of the sprite pass, CtBattleFxFrontApply and CtBattleFxObjMath run as in the host, and every OBJ pixel of a modelled row
  // must match. That line also grades the non-sprite pixels without the V-IRQ's forced-blank rows (the host blanks them).
  long oBad = 0, oPx = 0, oMath = 0, oPal4 = 0, oNsBad = 0, oNsPx = 0; int oBadFrames = 0, oNsBadFrames = 0;
  int cN = 0, cBad = 0, cOn = 0;                                   // frames whose fixed colour the last one's lines left
  long oRegRows = 0, oRegBad = 0;                                  // drawn rows, and those whose registers the PPU met otherwise
  for (int f = 0; f < f0; f++) CtOracleRunFrame(s);
  for (int F = f0; F <= f1; F++) {
    StateHandler* sv = sh_init(true, NULL, 0); snes_handleState(s, sv);
    extern uint8_t g_ppuFxCov[240 * 256]; static uint8_t covWin[256 * 224];
    g_ppuFxBase = 1; CtOracleRunFrame(s); g_ppuFxBase = 0; snes_setPixels(s, fbBase); memcpy(covWin, g_ppuFxCov, sizeof covWin);
    { StateHandler* ld = sh_init(false, sv->data, sv->offset); snes_handleState(s, ld); sh_free(ld); }
    g_ppuIsoBg = 4; CtOracleRunFrame(s); g_ppuIsoBg = -1; snes_setPixels(s, fbObj);
    { StateHandler* ld = sh_init(false, sv->data, sv->offset); snes_handleState(s, ld); sh_free(ld); }
    memset(g_ppuMainPix, 0xFF, 240 * 256 * sizeof(uint16_t));
    extern uint8_t g_ctLineCutRam[4][0x10000]; extern int g_ctLineCutAt[4], g_ctLineCutN; extern long g_ctLineCutSeq;
    long lcs = g_ctLineCutSeq;
    { extern int gBattleFxFixCarry;                           // COLDATA as the frame begins (the carry, battle_fx_lines.c):
      const int fix = s->ppu->fixedColorR | (s->ppu->fixedColorG << 5) | (s->ppu->fixedColorB << 10);   // the PPU's, and what the
      if (F > f0) { cN++; cOn += fix != 0; if (gBattleFxFixCarry != fix) { cBad++;                       // last frame's lines left
        if (getenv("FXCOMPOSE_LINES")) printf("  f%d: the port leaves the fixed colour %04X, the ppu has %04X\n", F, gBattleFxFixCarry, fix); } }
      gBattleFxFixCarry = fix; }
    g_ppuMainPixOn = 1; CtOracleRunFrame(s); g_ppuMainPixOn = 0; snes_setPixels(s, fbTrue);
    { extern const uint8_t* gBattleFxCutSnap[4]; extern int gBattleFxCutLine[4], gBattleFxCutN;   // the line cuts: the
      gBattleFxCutN = g_ctLineCutSeq != lcs ? g_ctLineCutN : 0;                                    //   frame's NMI held
      for (int k = 0; k < gBattleFxCutN; k++) { gBattleFxCutSnap[k] = g_ctLineCutRam[k]; gBattleFxCutLine[k] = g_ctLineCutAt[k]; }
      if (getenv("CT_BATTLE_LINECUT")) for (int k = 0; k < gBattleFxCutN; k++) fprintf(stderr, "linecut f%d line %d (oracle)\n", F, gBattleFxCutLine[k]); }
    sh_free(sv);
    // A line drawn in forced blank records no main pixel (ppu_handlePixel skips ppu_getPixel): the battle's V-IRQ D1/FE97
    // (VTIME $D3, D1/F29A) sets INIDISP = 80 at line 211's hblank for its uploads, so lines 212.. are black; the host blacks
    // those rows after the compose.
    static uint8_t rowBlank[224];
    for (int y = 0; y < 224; y++) { rowBlank[y] = 1; for (int x = 0; x < 256; x++) if (g_ppuMainPix[y * 256 + x] != 0xFFFF) { rowBlank[y] = 0; break; } }
    memset(&hh, 0, sizeof hh);
    hh.mem = s->ram; hh.mvInited = 1; hh.frames = F;
    for (int i = 0; i < 0x400; i++) { uint16_t w = s->ppu->vram[0x7C00 + i]; hh.fxBg3Map[i * 2] = (uint8_t)w; hh.fxBg3Map[i * 2 + 1] = (uint8_t)(w >> 8); }
    for (int i = 0; i < 0x800; i++) { uint16_t w = s->ppu->vram[0x5000 + i]; hh.fxBg3Chr[i * 2] = (uint8_t)w; hh.fxBg3Chr[i * 2 + 1] = (uint8_t)(w >> 8); }
    for (int k = 0; k < 3; k++) {                                  // $2123 $2124 $2125 back from the PPU's flags
      int v = 0;
      for (int j = 0; j < 2; j++) {
        const WindowLayer* wl = &s->ppu->windowLayer[k * 2 + j];
        v |= ((wl->window1inversed ? 1 : 0) | (wl->window1enabled ? 2 : 0) | (wl->window2inversed ? 4 : 0) | (wl->window2enabled ? 8 : 0)) << (4 * j);
      }
      hh.fxWinSel[k] = (uint8_t)v;
    }
    hh.fxWinSel[3] = (uint8_t)(s->ppu->windowLayer[0].maskLogic | (s->ppu->windowLayer[1].maskLogic << 2) |
                               (s->ppu->windowLayer[2].maskLogic << 4) | (s->ppu->windowLayer[3].maskLogic << 6));
    hh.fxWinSel[4] = (uint8_t)(s->ppu->windowLayer[4].maskLogic | (s->ppu->windowLayer[5].maskLogic << 2));
    hh.fxWinTbl = ((s->ram[0x7C] - 1) & 1) ? 0xC9CF : 0xC9A2;
    for (int i = 0; i < 0x100; i++) { hh.fxCgram[i * 2] = (uint8_t)s->ppu->cgram[i]; hh.fxCgram[i * 2 + 1] = (uint8_t)(s->ppu->cgram[i] >> 8); }
    #define PXR(buf, x, y, c) (buf)[(((y) + 8) * 2 * 512 + (x) * 2) * 4 + 3 - (c)]
    for (int y = 0; y < 224; y++)
      for (int x = 0; x < 256; x++)
        for (int c = 0; c < 3; c++) rgb[(y * 256 + x) * 3 + c] = PXR(fbBase, x, y, c);
    { extern uint8_t gBattleFxRowModelled[256]; memset(gBattleFxRowModelled, 0, 256); }
    static CtFrameFight lines;
    CtBattleLinesFill(&lines, s->ram, CtBattleArenaFillWords(s->ram), &hh);
    CtBattleFxLayerCompose(rgb, 256, 224, covWin, &lines, &hh);
    { extern int gBattleFxCutN; gBattleFxCutN = 0; }
    static uint8_t atc[256 * 224 * 3], rgbO[256 * 224 * 3], objPal[256 * 224];
    memcpy(atc, rgb, sizeof atc);
    { memcpy(rgbO, atc, sizeof rgbO); memset(objPal, 0xFF, sizeof objPal);   // the sprite pass: the OBJ layer, raw
      for (int i = 0; i < 256 * 224; i++) {
        int lay = g_ppuMainPix[i] >> 8, ci = g_ppuMainPix[i] & 0xFF;
        if (lay != 4 && lay != 6) continue;
        uint16_t w = s->ppu->cgram[ci];
        int r5 = w & 31, g5 = (w >> 5) & 31, b5 = (w >> 10) & 31;
        rgbO[i * 3] = (uint8_t)((r5 << 3) | (r5 >> 2)); rgbO[i * 3 + 1] = (uint8_t)((g5 << 3) | (g5 >> 2));
        rgbO[i * 3 + 2] = (uint8_t)((b5 << 3) | (b5 >> 2));
        objPal[i] = (uint8_t)((ci >> 4) & 7);
      }
      CtBattleFxFrontApply(rgbO, 256, 224, atc, covWin, objPal);
      CtBattleFxObjMath(rgbO, 256, 224, objPal, &hh); }
    CtBattleFxFrontApply(rgb, 256, 224, atc, covWin, NULL);            // no sprites here: a front pixel's sub screen is
                                                                       //   the arena base (sprite pixels are not graded)
    extern uint8_t gBattleFxRowModelled[256];
    { extern uint8_t g_ppuLineCgwsel[240], g_ppuLineCgadsub[240]; extern uint16_t g_ppuLineFix[240];
      for (int y = 0; y < 224; y++) {                                  // the colour registers each drawn row met, the
        uint8_t cw = 0, ca = 0; uint16_t fx = 0;                       //   PPU's against the compositor's HDMA evaluation
        if (rowBlank[y] || !CtBattleFxRowRegs(y, &cw, &ca, &fx)) continue;
        oRegRows++;
        if (cw == g_ppuLineCgwsel[y] && ca == g_ppuLineCgadsub[y] && fx == g_ppuLineFix[y]) continue;
        oRegBad++;
        if (getenv("FXCOMPOSE_LINES"))
          printf("  f%d row %d: port CGWSEL %02X CGADSUB %02X fix %04X | ppu %02X %02X %04X\n", F, y, cw, ca, fx,
                 g_ppuLineCgwsel[y], g_ppuLineCgadsub[y], g_ppuLineFix[y]);
      } }
    { long ob = 0; int ofy = -1, ofx = -1;                             // the sprite pixels of the modelled rows
      for (int y = 0; y < 224; y++) {
        if (!gBattleFxRowModelled[y] || rowBlank[y]) continue;     // rowBlank: no pixel of the row was drawn
        for (int x = 0; x < 256; x++) {
          int i = y * 256 + x, lay = g_ppuMainPix[i] >> 8;
          if (lay != 4 && lay != 6) continue;
          oPx++; if (lay == 4) oPal4++;
          int d = 0, m = 0;
          for (int c = 0; c < 3; c++) {
            if (rgbO[i * 3 + c] != PXR(fbTrue, x, y, c)) d = 1;
            uint16_t w = s->ppu->cgram[g_ppuMainPix[i] & 0xFF];
            int c5 = c == 0 ? (w & 31) : c == 1 ? ((w >> 5) & 31) : ((w >> 10) & 31);
            if (((c5 << 3) | (c5 >> 2)) != PXR(fbTrue, x, y, c)) m = 1;
          }
          oMath += m;
          if (d) { ob++; if (ofy < 0) { ofy = y; ofx = x; } }
        }
      }
      oBad += ob; if (ob) oBadFrames++;
      if (ob) { int i = ofy * 256 + ofx;
        printf("  f%d: %ld sprite px differ, first (%d,%d) layer %d cgram %02X port=%02X%02X%02X oracle=%02X%02X%02X\n", F, ob,
               ofx, ofy, g_ppuMainPix[i] >> 8, g_ppuMainPix[i] & 0xFF, rgbO[i * 3], rgbO[i * 3 + 1], rgbO[i * 3 + 2],
               PXR(fbTrue, ofx, ofy, 0), PXR(fbTrue, ofx, ofy, 1), PXR(fbTrue, ofx, ofy, 2)); } }
    long bad = 0, px = 0, fx = 0, bad2 = 0; int fy = -1, fxx = -1;
    for (int y = 0; y < 224; y++)
      for (int x = 0; x < 256; x++) {
        if (!gBattleFxRowModelled[y]) continue;                    // a line whose math this compositor does not model
        if (PXR(fbObj, x, y, 0) | PXR(fbObj, x, y, 1) | PXR(fbObj, x, y, 2)) continue;   // a sprite pixel
        px++; if (!rowBlank[y]) oNsPx++;
        int d = 0, e = 0;
        for (int c = 0; c < 3; c++) {
          if (rgb[(y * 256 + x) * 3 + c] != PXR(fbTrue, x, y, c)) d = 1;
          if (PXR(fbBase, x, y, c) != PXR(fbTrue, x, y, c)) e = 1;
        }
        fx += e; if (d) { bad++; if (!rowBlank[y]) bad2++; if (fy < 0) { fy = y; fxx = x; } }
      }
    oNsBad += bad2; if (bad2) oNsBadFrames++;
    { const char* bx = getenv("FXCOMPOSE_BOX");                    // "x0,y0,x1,y1": base / port / oracle pixels in a box
      int x0, y0, x1, y1;
      if (bx && sscanf(bx, "%d,%d,%d,%d", &x0, &y0, &x1, &y1) == 4)
        for (int y = y0; y <= y1 && y < 224; y++) {
          printf("  f%d row %3d%s:", F, y, gBattleFxRowModelled[y] ? "" : " (unmodelled)");
          for (int x = x0; x <= x1 && x < 256; x++)
            printf(" %02X%02X%02X/%02X%02X%02X/%02X%02X%02X[%d:%02X]", PXR(fbBase, x, y, 0), PXR(fbBase, x, y, 1), PXR(fbBase, x, y, 2),
                   rgb[(y * 256 + x) * 3], rgb[(y * 256 + x) * 3 + 1], rgb[(y * 256 + x) * 3 + 2],
                   PXR(fbTrue, x, y, 0), PXR(fbTrue, x, y, 1), PXR(fbTrue, x, y, 2),
                   g_ppuMainPix[y * 256 + x] >> 8, g_ppuMainPix[y * 256 + x] & 0xFF);   // the real frame's layer:index
          printf("\n");
        } }
    totalBad += bad; totalPx += px; fxPx += fx;
    if (bad) badFrames++;
    if (bad2 || getenv("FXCOMPOSE_ALL"))                           // (a difference only in the V-IRQ's blank rows is not listed)
      printf("  f%d: %ld/%ld non-sprite px differ (the effect changes %ld)%s", F, bad, px, fx, bad ? "" : "\n");
    if (bad && (bad2 || getenv("FXCOMPOSE_ALL"))) printf(" first (%d,%d) base=%02X%02X%02X port=%02X%02X%02X oracle=%02X%02X%02X\n", fxx, fy,
                    PXR(fbBase, fxx, fy, 0), PXR(fbBase, fxx, fy, 1), PXR(fbBase, fxx, fy, 2),
                    rgb[(fy * 256 + fxx) * 3], rgb[(fy * 256 + fxx) * 3 + 1], rgb[(fy * 256 + fxx) * 3 + 2],
                    PXR(fbTrue, fxx, fy, 0), PXR(fbTrue, fxx, fy, 1), PXR(fbTrue, fxx, fy, 2));
    #undef PXR
  }
  printf("sweepfxcompose-carry: f%d..f%d -> %d of %d frame(s) begin with another fixed colour than the last one's lines left (%d with one)\n",
         f0 + 1, f1, cBad, cN, cOn);
  printf("sweepfxcompose: f%d..f%d -> %d frame(s) differ, %ld/%ld non-sprite px differ; the effect itself changed %ld px\n",
         f0, f1, badFrames, totalBad, totalPx, fxPx);
  printf("sweepfxcompose-obj: f%d..f%d -> %d frame(s) differ, %ld/%ld sprite px differ (%ld of palettes 4-7); the clip and "
         "the math changed %ld of them; outside the V-IRQ blank %d frame(s), %ld/%ld non-sprite px differ; %ld/%ld drawn "
         "rows' CGWSEL/CGADSUB/COLDATA differ\n", f0, f1, oBadFrames, oBad, oPx, oPal4, oMath, oNsBadFrames, oNsBad, oNsPx,
         oRegBad, oRegRows);
  CtOracleDestroy(s); free(rom);
  return (badFrames || oBadFrames || fxPx == 0) ? 1 : 0;
}
// --sweepfxscatter: every effect (D1:6240, 00-8A) loaded as a fight loads it, and those the widescreen scatters past the
// screen (battle_fxscatter.h): what was read of each, and how its own drawing of the pages compares with the game's.
int runSweepFxScatter(const char* romPath) {
  static uint8_t ram[0x20000]; static CtBattleHost h; int n = 0;
  if (!CtBattleLoadRom(romPath)) { printf("FAIL: battle ROM load\n"); return 2; }
  for (int fx = 0; fx <= 0x8A; fx++) {
    memset(ram, 0, sizeof ram); memset(&h, 0, sizeof h); h.mem = ram; h.mvInited = 1;
    battleFxProgramArm(&h, fx);
    n += CtBattleFxScatterTell(&h, stdout);
  }
  printf("sweepfxscatter: %d of 139 effects are scatters\n", n);
  return 0;
}
// (the battle logic sweeps (--sweepaitarget ... --sweepdeadflagpc): AI targeting and eval, tech passes, rolls, stats, RNG, redirect, mul/div, dead flags: harness_sweep_battle_ai.c)

// --sweepdraw: CtAnimDrawPass (C0/B271, the draw pass) micro-executed on a synthetic draw list.
// C0/B309's body is `JSR C0/B701 / BCC / RTS`: the carry is the draw gate. B701 refuses (SEC) only while
// ($1B00,X & 0x7F) < T with bit 7 clear, an object caught mid-staging. In a scenario every object reaches the
// draw pass fully staged ($1B00 = 0x80), so only seeded inputs reach the refusal arm.
// Compared: $016D/$016E, the six per-group OAM cursors ($0181-$018C high, $01DB-$01E0 main), the high-water
// marks $017B-$0180, C0/B788's $01C3-$01C6 and $01D9-$01DA, the arena owners $0BC0-$0BC7, each object's $1B00,
// and the emitter records in $7F:4B40 and $7F:4F00. Not compared: $01C9 and the OAM bytes $7E0700-$7E091F
// (stage 2, see --sweepstage2), except where nothing was drawn and any difference is the B2C4 hide tail's.
int runSweepDraw(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  // Four objects: two chained in one bucket (so $0E81 is followed and $6D re-read after the JSR, as B2B2
  // does), one in a lower bucket and one in the first bucket visited, so the high-to-low order shows.
  static const int OB[4] = { 0x02, 0x04, 0x06, 0x08 };
  static const int BUCKET[4] = { 0x40, -1, 0x20, 0x7E };   // -1 = chained behind the previous object
  // The n selector: 0 = the refusal arm (not staged, bit 7 clear), 1 = reposition-emit, 2 = instantiate.
  // Interleaved patterns put a refusal between two draws, so a cursor advanced on a refusal shows in the
  // next object's placement.
  static const int NPAT[6][4] = { {0,0,0,0}, {1,1,1,1}, {2,2,2,2}, {0,1,0,2}, {1,0,2,0}, {2,0,1,1} };
  // Class 3 grades the 1/2/3/6 entry count: its draw arm C0/B5CB writes six high bytes and advances the main
  // cursor by $60. Its gate (C0/C73A) ignores $1B00, so the `n` selector is inert for it.
  static const int CLSPAT[5][4] = { {0,0,0,0}, {0,1,0,2}, {1,2,1,0}, {3,0,3,1}, {2,3,0,3} };
  static const int PRIOPAT[3][4] = { {0x00,0x00,0x00,0x00}, {0x00,0x04,0x08,0x0C}, {0x08,0x0C,0x00,0x04} };
  // The previous frame's high-water marks: equal to the init constants (the tail writes nothing), above
  // them (the tail blanks a range), and mixed.
  static const int MARKS[3][3] = { {0x0770,0x08A0,0x0710}, {0x0800,0x08F0,0x0760}, {0x0780,0x08A0,0x0730} };
  int ok = 0, bad = 0, shown = 0, lost = 0;
  int armSec = 0, armRep = 0, armInst = 0, oamCmp = 0;
  for (int np = 0; np < 6; np++)
   for (int cp = 0; cp < 5; cp++)
    for (int pp = 0; pp < 3; pp++)
     for (int mk = 0; mk < 3; mk++) {
      uint8_t* r = s->ram;
      for (int k = 0; k < 0x100; k++) r[0x0E00 + k] = 0x80;      // C0/B204's fill: every head/flag/link
      for (int i = 0; i < 4; i++) {
        int o = OB[i], cls = CLSPAT[cp][i], T = cls + 1;
        int n = NPAT[np][i] == 0 ? (T - 1) : NPAT[np][i] == 1 ? (0x80 | (T - 1)) : T;
        r[0x1201 + o] = (uint8_t)cls;
        r[0x1B00 + o] = (uint8_t)n;
        r[0x0F80 + o] = (uint8_t)PRIOPAT[pp][i];
        r[0x1700 + o] = (uint8_t)(i * 0x20); r[0x1701 + o] = 0x00;
        r[0x0A00 + o] = (uint8_t)(0x30 + i * 0x11); r[0x0A01 + o] = (uint8_t)(i & 1);
        r[0x0A80 + o] = (uint8_t)(0x20 + i * 0x40); r[0x0A81 + o] = (uint8_t)(i & 1);
        if (BUCKET[i] >= 0) r[0x0E00 + BUCKET[i]] = (uint8_t)o;
        else r[0x0E81 + OB[i - 1]] = (uint8_t)o;                 // chain behind the previous one
      }
      // Distinct junk in both emitter buffers (as in --sweepdrain): the reposition emitter reads the live
      // record and the instantiate one the staged record, and a shared value would hide a swap.
      for (int k = 0; k < 0x200; k++) { r[0x14802 + k] = (uint8_t)((k * 0x35) & 0xFF);
                                        r[0x14BC0 + k] = (uint8_t)((0xE3 - k * 0x17) & 0xFF); }
      for (int k = 0; k < 0x180; k++) r[0x14B40 + k] = (uint8_t)((0xE3 - k * 0x17) & 0xFF);
      for (int k = 0; k < 8; k++) r[0x14F00 + k] = (uint8_t)(0x5A ^ (k * 0x11));
      for (int k = 0; k < 16; k++) r[0x14F80 + k] = (uint8_t)(0x3C ^ (k * 0x11));   // class 3's 5th/6th
      for (int k = 0; k < 8; k++) r[0x0BC0 + k] = (uint8_t)((k & 1) ? 0x80 : OB[k >> 1]);
      static const int MADDR[3] = { 0x017B, 0x017D, 0x017F };
      for (int g = 0; g < 3; g++) { r[MADDR[g]] = (uint8_t)MARKS[mk][g];
                                    r[MADDR[g] + 1] = (uint8_t)(MARKS[mk][g] >> 8); }
      for (int k = 0; k < 0x220; k++) r[0x0700 + k] = (uint8_t)(k * 0x2B);   // OAM buffer: junk, so a
      r[0x016D] = 0; r[0x016E] = 0;                                          // hide write is visible
      memcpy(work, r, 0x20000);
      int unres = 0;
      int drawn = CtAnimDrawPass(work, &unres);
      for (int i = 0; i < 4; i++) {   // tally the arms so this sweep cannot go silently blind
        if (NPAT[np][i] == 0) armSec++; else if (NPAT[np][i] == 1) armRep++; else armInst++;
      }
      // Entry per C0/00D9 `REP #10` then the BRL: X/Y 16-bit, M 8-bit, DP = $0100, DB = $00.
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xC0; s->cpu->pc = 0xB271;
      if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 400000) < 0) { lost++; continue; }
      int diff = 0;
      static const int CMP[][2] = { {0x016D,2}, {0x0181,12}, {0x017B,6}, {0x01C3,4}, {0x01D9,2},
                                    {0x01DB,6}, {0x0BC0,8} };
      for (int c = 0; c < (int)(sizeof CMP / sizeof CMP[0]); c++)
        for (int k = 0; k < CMP[c][1]; k++)
          if (work[CMP[c][0] + k] != r[CMP[c][0] + k]) diff = 1;
      for (int i = 0; i < 4; i++) if (work[0x1B00 + OB[i]] != r[0x1B00 + OB[i]]) diff = 1;
      // 0x1C0: a class-3 object at record base $60 runs 24 records, so its last one's +1 lands at $4CE1.
      for (int k = 0; k < 0x1C0; k++) if (work[0x14B40 + k] != r[0x14B40 + k]) diff = 1;
      for (int k = 0; k < 8; k++) if (work[0x14F00 + k] != r[0x14F00 + k]) diff = 1;
      for (int k = 0; k < 16; k++) if (work[0x14F80 + k] != r[0x14F80 + k]) diff = 1;
      // The hide tail, graded where nothing was drawn: stage 2 never ran, so the OAM region is the tail's alone.
      if (drawn == 0) { oamCmp++;
        for (int k = 0; k < 0x220; k++) if (work[0x0700 + k] != r[0x0700 + k]) diff = 1; }
      if (!diff) ok++;
      else {
        bad++;
        if (shown < 8) { shown++;
          printf("  B271 mism np%d cp%d pp%d mk%d drawn=%d unres=%d sec=%d:\n"
                 "        C  DB=%02X%02X DD=%02X%02X DF=%02X%02X 81=%02X%02X 85=%02X%02X 89=%02X%02X 7B=%02X%02X\n"
                 "        RO DB=%02X%02X DD=%02X%02X DF=%02X%02X 81=%02X%02X 85=%02X%02X 89=%02X%02X 7B=%02X%02X\n",
                 np, cp, pp, mk, drawn, unres, gCtDrawSkipped,
                 work[0x01DC],work[0x01DB], work[0x01DE],work[0x01DD], work[0x01E0],work[0x01DF],
                 work[0x0182],work[0x0181], work[0x0186],work[0x0185], work[0x018A],work[0x0189],
                 work[0x017C],work[0x017B],
                 r[0x01DC],r[0x01DB], r[0x01DE],r[0x01DD], r[0x01E0],r[0x01DF],
                 r[0x0182],r[0x0181], r[0x0186],r[0x0185], r[0x018A],r[0x0189],
                 r[0x017C],r[0x017B]); }
      }
     }
  printf("sweepdraw: CtAnimDrawPass vs micro-executed C0/B271 -> %d/%d byte-exact (%d mismatch, %d lost);"
         " gate arms seeded: %d refuse / %d reposition / %d instantiate; hide-tail OAM compared on %d case(s)\n",
         ok, ok + bad, bad, lost, armSec, armRep, armInst, oamCmp);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --sweepstage2: CtBuildFieldOAM (C0/B309's stage 2, the OAM byte emission) micro-executed through the real
// C0/B271 over a synthetic draw list; compares the OAM shadow ($7E0700-$08FF main, $7E0900-$091F high).
// Unlike --checkoam, which copies the oracle's live records (all class 0 in its scenario), this seeds the
// records with per-byte distinct junk and sweeps the class, so it grades the addressing: which piece lands at
// which OAM byte, which high byte at which slot, and how far each group's cursor moves.
// The port runs all the B701s (CtAnimDrawPass) and then all the copies; the ROM interleaves them per object.
// That is inert here: B701 writes only $7F:4BC0 + $1700,X and the high byte at $4F00/$4F01/$4B40 + $6D,
// windows disjoint for distinct $1700.
int runSweepStage2(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  static const int OB[3] = { 0x02, 0x04, 0x06 };
  static const int BUCKET[3] = { 0x40, -1, 0x20 };          // -1 = chained behind the previous object
  // Bases 0xC0 apart, so a class-3 record window (24 pieces * 8 bytes) cannot overlap the next object's, and
  // 0x20-aligned so the builder's live-sprite gate admits them.
  static const int BASE[3] = { 0x000, 0x0C0, 0x180 };
  // Not seeded: class 3, so `GRP[3] = 6` (24 pieces, B5AF `LDA #18`) is ungraded here. Seeding it gives
  // mismatches that come from this harness's release-then-copy order, not from the port:
  // disasm/notes/oam.md "--sweepstage2 and class 3".
  static const int CLSPAT[4][3] = { {0,0,0}, {1,1,1}, {2,2,2}, {0,2,1} };
  // The fourth row sets priority bit 1 in all three objects, so `$0F80 & 0x0C` is told from `& 0x0E`.
  static const int PRIOPAT[4][3] = { {0x00,0x00,0x00}, {0x00,0x04,0x08}, {0x0C,0x00,0x04},
                                     {0x02,0x06,0x0A} };
  // The staging counter picks B701's arm: reposition (bit7 set) leaves the record's +6/+7 as the seeded
  // junk, which is what makes a mis-addressed tile/attr byte visible; instantiate rewrites them from
  // the staged template, so both are swept.
  static const int NSEL[2] = { 1, 2 };
  int ok = 0, bad = 0, shown = 0, lost = 0, cmpBytes = 0, armRep = 0, armInst = 0;
  for (int cp = 0; cp < 4; cp++)
   for (int pp = 0; pp < 4; pp++)
    for (int ns = 0; ns < 2; ns++)
     for (int sh = 0; sh < 2; sh++) {
      uint8_t* r = s->ram;
      for (int k = 0; k < 0x100; k++) r[0x0E00 + k] = 0x80;      // C0/B204's fill
      for (int i = 0; i < 3; i++) {
        // T = the piece-group count, 1/2/3/6 (class 3 is six groups of four).
        static const int TCNT[4] = { 1, 2, 3, 6 };
        int o = OB[i], cls = CLSPAT[cp][i], T = TCNT[cls];
        r[0x1201 + o] = (uint8_t)cls;
        r[0x1B00 + o] = (uint8_t)(NSEL[ns] == 1 ? (0x80 | (T - 1)) : T);
        if (NSEL[ns] == 1) armRep++; else armInst++;
        r[0x0F80 + o] = (uint8_t)PRIOPAT[pp][i];
        r[0x1700 + o] = (uint8_t)BASE[i]; r[0x1701 + o] = (uint8_t)(BASE[i] >> 8);
        r[0x0A00 + o] = (uint8_t)(0x30 + i * 0x11); r[0x0A01 + o] = (uint8_t)(i & 1);
        r[0x0A80 + o] = (uint8_t)(0x20 + i * 0x50 + sh * 0x60); r[0x0A81 + o] = (uint8_t)(i & 1);
        if (BUCKET[i] >= 0) r[0x0E00 + BUCKET[i]] = (uint8_t)o;
        else r[0x0E81 + OB[i - 1]] = (uint8_t)o;
      }
      // Distinct junk in both record buffers: every byte of the window differs from its neighbours, so a copy
      // that reads +2 where it should read +6 cannot match.
      for (int k = 0; k < 0x280; k++) { r[0x14802 + k] = (uint8_t)((k * 0x35) & 0xFF);
                                        r[0x14BC0 + k] = (uint8_t)((0xE3 - k * 0x17) & 0xFF); }
      for (int k = 0; k < 0x180; k++) r[0x14B40 + k] = (uint8_t)((0xE3 - k * 0x17) & 0xFF);
      // $4F00..$4F8F: class 3's high-table destinations reach $4F80/$4F81 (C0/B5CB), not just $4F00.
      for (int k = 0; k < 0x90; k++) r[0x14F00 + k] = (uint8_t)(0x5A ^ (k * 0x11));
      for (int k = 0; k < 8; k++) r[0x0BC0 + k] = (uint8_t)((k & 1) ? 0x80 : OB[(k >> 1) % 3]);
      // High-water marks equal to the init constants, so C0/B2C4's hide tail writes nothing and every OAM
      // difference is stage 2's (--sweepdraw grades the tail).
      r[0x017B] = 0x70; r[0x017C] = 0x07; r[0x017D] = 0xA0; r[0x017E] = 0x08;
      r[0x017F] = 0x10; r[0x0180] = 0x07;
      for (int k = 0; k < 0x220; k++) r[0x0700 + k] = (uint8_t)(k * 0x2B);   // junk, so an unwritten
      r[0x016D] = 0; r[0x016E] = 0;                                          // byte still compares
      memcpy(work, r, 0x20000);
      CtAnimDrawPass(work, NULL);                       // the B701s: they fill the records stage 2 copies
      CtBuildFieldOAM(work, work + 0x0700, work + 0x0900, NULL, NULL);
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xC0; s->cpu->pc = 0xB271;
      if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 400000) < 0) { lost++; continue; }
      int diff = 0, first = -1;
      for (int k = 0; k < 0x220; k++) {
        cmpBytes++;
        if (work[0x0700 + k] != r[0x0700 + k]) { diff = 1; if (first < 0) first = k; }
      }
      if (!diff) ok++;
      else {
        bad++;
        if (shown < 6) { shown++;
          printf("  B271/stage2 mism cp%d pp%d n%d sh%d: first at $%04X C=%02X RO=%02X\n",
                 cp, pp, NSEL[ns], sh, 0x0700 + first, work[0x0700 + first], r[0x0700 + first]); }
      }
     }
  printf("sweepstage2: CtBuildFieldOAM vs micro-executed C0/B309 stage 2 -> %d/%d byte-exact "
         "(%d mismatch, %d lost); %d OAM bytes compared, arms seeded: %d reposition / %d instantiate\n",
         ok, ok + bad, bad, lost, cmpBytes, armRep, armInst);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --sweepcollide: CtCollisionShapeDecode against the ROM's C0/9AD3, micro-executed on synthetic inputs (the
// walk-based --checkcollide reaches only the shapes in Crono's room). For each (shape, byte1, byte2, subX, subY)
// the inputs go into WRAM, the oracle's CPU runs 9AD3 (DP = $1D00, A/X 8-bit) to an RTS sentinel, and the
// outputs ($1D5E/$60/$6A/$6C/$6E/$6F and the conveyor's $1D30) are diffed against the port. All 64 shape ids
// are swept, slopes (2..0x17) and the conveyor (0x1E) included.
int runSweepCollide(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);            // let the system init (ROM/WRAM mapped)
  static uint8_t work[0x20000];
  static const int OUT[7] = { 0x1D5E, 0x1D60, 0x1D6A, 0x1D6C, 0x1D6E, 0x1D6F, 0x1D30 };
  static const char* OUTN[7] = { "5E", "60", "6A", "6C", "6E", "6F", "30" };
  static const uint8_t B1[] = { 0x00, 0xFF, 0x44 };
  static const uint8_t B2[] = { 0x00, 0x3F, 0xFF, 0x1B };
  static const uint8_t SX[] = { 0x00, 0x08, 0x40, 0x7F, 0x80, 0xC0, 0xFF };
  static const uint8_t SY[] = { 0x00, 0x40, 0x80, 0xFF };
  int calls = 0, ok = 0, bad = 0, shown = 0, notret = 0;
  int shapeCalls[64], shapeBad[64];
  for (int i = 0; i < 64; i++) { shapeCalls[i] = 0; shapeBad[i] = 0; }
  for (int sh = 0; sh < 0x40; sh++)
    for (int i1 = 0; i1 < (int)(sizeof B1); i1++)
      for (int i2 = 0; i2 < (int)(sizeof B2); i2++)
        for (int ix = 0; ix < (int)(sizeof SX); ix++)
          for (int iy = 0; iy < (int)(sizeof SY); iy++) {
            uint8_t* r = s->ram;
            // --- inputs (DP $1D00) ---
            r[0x1D58] = (uint8_t)(sh << 2); r[0x1D5A] = B1[i1]; r[0x1D5C] = B2[i2];
            r[0x1D66] = SX[ix]; r[0x1D67] = 0; r[0x1D68] = SY[iy]; r[0x1D69] = 0;
            r[0x1D30] = SX[ix]; r[0x1D31] = 0;                 // $30 (only the conveyor shape touches it)
            // --- set up the 65816 micro-call ---
            s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
            s->cpu->dp = 0x1D00; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
            s->cpu->waiting = false; s->cpu->stopped = false;
            s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
            s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;   // RTS -> $C0:FFFE sentinel
            s->cpu->k = 0xC0; s->cpu->pc = 0x9AD3;
            int ops = CtOracleRunToPC(s, 0xC0, 0xFFFE, 4000);
            if (ops < 0) { notret++; continue; }
            calls++; shapeCalls[sh]++;
            // --- C port on the same inputs (rebuild from the post-call RAM; restore the $30 input) ---
            memcpy(work, s->ram, 0x20000);
            work[0x1D58] = (uint8_t)(sh << 2); work[0x1D5A] = B1[i1]; work[0x1D5C] = B2[i2];
            work[0x1D66] = SX[ix]; work[0x1D68] = SY[iy]; work[0x1D30] = SX[ix];
            CtCollisionShapeDecode(work);
            int mism = 0;
            for (int i = 0; i < 7; i++) if (work[OUT[i]] != s->ram[OUT[i]]) mism = 1;
            if (!mism) ok++;
            else {
              bad++; shapeBad[sh]++;
              if (shown < 16) {
                shown++;
                printf("  MISMATCH shape=%d b1=%02X b2=%02X $66=%02X $68=%02X:",
                       sh, B1[i1], B2[i2], SX[ix], SY[iy]);
                for (int i = 0; i < 7; i++)
                  if (work[OUT[i]] != s->ram[OUT[i]]) printf(" $%s C=%02X ora=%02X", OUTN[i], work[OUT[i]], s->ram[OUT[i]]);
                printf("\n");
              }
            }
          }
  printf("sweepcollide: CtCollisionShapeDecode vs micro-executed C0/9AD3 -> %d/%d byte-exact (%d mismatch, %d no-return)\n",
         ok, calls, bad, notret);
  int badShapes = 0; for (int i = 0; i < 64; i++) if (shapeBad[i]) badShapes++;
  printf("  shapes swept: 0..63 (slopes 2..23, one-way 24..30, conveyor 30); %d shape ids with any mismatch\n", badShapes);
  CtOracleDestroy(s); free(rom);
  return (bad || notret) ? 1 : 0;
}

// --sweepclamp: CtPlayerCollide (the C0/8A6D dispatch and its eight directional handlers) against the ROM,
// micro-executed over a grid of player positions x velocity vectors from a settled field scene (the walk-based
// --checkclamp reaches only what its trajectory hits). Each combo diffs the clamped velocity $1D2E-$1D31, the
// committed position ($1800,X/$1880,X via 9C5C), the plane $0155, the touch latch $01EB (9923) and the feeler
// scratch $1D62/$64/$66/$68. Counts are reported per arm, so an arm never reached is visible.
int runSweepClamp(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }   // settle the scene
  static uint8_t base[0x20000], work[0x20000];
  memcpy(base, s->ram, 0x20000);
  int idx = base[0x0197];                                   // the player's actor slot ($0197)
  int px0 = base[0x1800 + idx] | (base[0x1801 + idx] << 8);
  int py0 = base[0x1880 + idx] | (base[0x1881 + idx] << 8);
  // Velocity values: both signs at three magnitudes + zero -> all 8 dispatch arms (and the 0,0 no-op).
  static const int VV[7] = { -0x7F, -0x10, -0x01, 0x00, 0x01, 0x10, 0x7F };
  static const char* ARMN[9] = { "none", "E", "W", "N", "S", "NE", "NW", "SE", "SW" };
  int armCalls[9], armOk[9];
  for (int i = 0; i < 9; i++) { armCalls[i] = 0; armOk[i] = 0; }
  int calls = 0, ok = 0, bad = 0, shown = 0, notret = 0;
  // 13x13 position grid on an 8 px step (a 96 px box around the spawn): open floor, walls, furniture and the
  // room's edges, so every handler meets walkable, z-solid and off-map probes.
  int carryOk[2] = { 0, 0 }, carryCalls[2] = { 0, 0 };
  for (int cf = 0; cf < 2; cf++)
   for (int gy = -6; gy <= 6; gy++)
    for (int gx = -6; gx <= 6; gx++)
      for (int iy = 0; iy < 7; iy++)
        for (int ix = 0; ix < 7; ix++) {
          int vx = VV[ix], vy = VV[iy];
          int arm = (vy == 0) ? (vx == 0 ? 0 : (vx < 0 ? 2 : 1))
                  : (vy < 0)  ? (vx == 0 ? 3 : (vx < 0 ? 6 : 5))
                              : (vx == 0 ? 4 : (vx < 0 ? 8 : 7));
          uint8_t* r = s->ram;
          memcpy(r, base, 0x20000);                          // pristine scene for every combo
          int px = (px0 + gx * 8) & 0xFFFF, py = (py0 + gy * 8) & 0xFFFF;
          r[0x1800 + idx] = (uint8_t)px; r[0x1801 + idx] = (uint8_t)(px >> 8);
          r[0x1880 + idx] = (uint8_t)py; r[0x1881 + idx] = (uint8_t)(py >> 8);
          r[0x1D2E] = (uint8_t)vx; r[0x1D2F] = (uint8_t)(vx < 0 ? 0xFF : 0x00);
          r[0x1D30] = (uint8_t)vy; r[0x1D31] = (uint8_t)(vy < 0 ? 0xFF : 0x00);
          memcpy(work, r, 0x20000);                          // the C port runs on the same pre-state
          s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
          s->cpu->dp = 0x1D00; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
          // The arithmetic flags are an input too: pin them (the previous combo's values made the sweep
          // non-deterministic), and sweep the carry explicitly so an entry-carry dependency shows as a split.
          s->cpu->c = (cf != 0); s->cpu->n = false; s->cpu->v = false; s->cpu->z = false;
          s->cpu->waiting = false; s->cpu->stopped = false;
          s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
          s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;   // RTS -> $C0:FFFE sentinel
          s->cpu->k = 0xC0; s->cpu->pc = 0x8A6D;
          // Run to the sentinel with interrupts suppressed. LakeSnes advances the PPU through the CPU's memory
          // accesses, so an NMI could fire mid-routine (depending on the phase the previous combo left) and run
          // the ROM's frame handler over WRAM ($01EB, for one).
          int ops = -1;
          for (int guard = 40000; guard > 0; guard--) {
            if (s->cpu->k == 0xC0 && s->cpu->pc == 0xFFFE) { ops = 40000 - guard; break; }
            s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = false;
            CtOracleStep(s);
          }
          if (ops < 0) { notret++; continue; }
          CtPlayerCollide(work);
          calls++; armCalls[arm]++;
          int OUT[13] = { 0x1D2E, 0x1D2F, 0x1D30, 0x1D31, 0x0155, 0x01EB,
                          0x1800 + idx, 0x1801 + idx, 0x1880 + idx, 0x1881 + idx,
                          0x1D66, 0x1D67, 0x1D68 };
          static const char* OUTN[13] = { "2E", "2F", "30", "31", "0155", "01EB",
                                          "pxL", "pxH", "pyL", "pyH", "66", "67", "68" };
          carryCalls[cf]++;
          int mism = 0;
          for (int i = 0; i < 13; i++) if (work[OUT[i]] != s->ram[OUT[i]]) mism = 1;
          if (!mism) { ok++; armOk[arm]++; carryOk[cf]++; }
          else {
            bad++;
            if (shown < 16) {
              shown++;
              printf("  MISMATCH arm=%s pos=(%04X,%04X) v=(%+d,%+d):", ARMN[arm], px, py, vx, vy);
              for (int i = 0; i < 13; i++)
                if (work[OUT[i]] != s->ram[OUT[i]])
                  printf(" $%s C=%02X ora=%02X", OUTN[i], work[OUT[i]], s->ram[OUT[i]]);
              printf("\n");
            }
          }
        }
  printf("sweepclamp: CtPlayerCollide vs micro-executed C0/8A6D -> %d/%d byte-exact (%d mismatch, %d no-return)\n",
         ok, calls, bad, notret);
  printf("  per arm:");
  for (int i = 1; i < 9; i++) printf(" %s %d/%d", ARMN[i], armOk[i], armCalls[i]);
  printf(" | entry carry clc %d/%d sec %d/%d", carryOk[0], carryCalls[0], carryOk[1], carryCalls[1]);
  printf(" (velocity+position+plane+touch-latch+feelers compared)\n");
  CtOracleDestroy(s); free(rom);
  return (bad || notret) ? 1 : 0;
}


// --battleoamrom --from STATE [--input S | --btnscript S | --frames N]: the port of the fight's OAM compose (battle_oam.c
// CtBattleOamBuild, CE/F066 + CF/E83A) graded on the cartridge's own state, so the port's state is out of the question.
// The oracle steps one opcode at a time (as snes_runFrame); at each CF/E83A (the compose's entry, from CF/E778) its
// $7E plane and its mirror $0700-$091F are kept, and at the return CF/E77B the mirror the ROM built is laid against the
// one CtBattleOamBuild builds from the kept plane (h = NULL: the ROM's own bytes for the shadow, the numbers and the two
// countdowns) over the kept mirror. Graded: $0710-$08FF and $0901-$091F, every byte (entries 0-3 and $0900 are the
// main loop's). Prints `battleoamrom: f<N> <k> bytes differ: $addr cartridge=.. port=..` for the first differing frames
// and `battleoamrom: <n> composes graded over <F> frames (<v> entries on the picture), <d> differ` at the end. disasm/notes/battle_oam_build.md.
int runBattleOamRom(const char* romPath, const char* statePath, const char* script, int frames) {
  if (!statePath) { printf("FAIL: --battleoamrom needs --from <savestate>\n"); return 2; }
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  if (!CtBattleLoadRom(romPath)) { printf("FAIL: battle ROM load\n"); CtOracleDestroy(s); free(rom); return 2; }
  static uint8_t snap[0x10000], img[0x220];
  int armed = 0, graded = 0, bad = 0, shown = 0, fno = 0; long vis = 0;
  CtBtnScript bs = { script };
  uint16_t btn = 0; int nrep = 0;
  for (;;) {
    if (script && *script) { if (!ctBtnNext(&bs, &btn, &nrep)) break; }
    else { if (fno >= frames) break; btn = 0; nrep = 1; }
    for (int k = 0; k < nrep; k++, fno++) {
      s->input1->currentState = btn;
      for (int phase = 0; phase < 2; phase++) {
        uint32_t fr = s->frames;
        for (;;) {
          if (phase == 0) { if (!s->inVblank) break; }
          else            { if (s->inVblank || fr != s->frames) break; }
          const Cpu* c = s->cpu;
          if (c->k == 0xCF && c->pc == 0xE83A) {                  // CF/E83A: the compose's entry
            memcpy(snap, s->ram, sizeof snap); memcpy(img, s->ram + BR_OAM_MIRROR, sizeof img); armed = 1;
          } else if (armed && c->k == 0xCF && c->pc == 0xE77B) {  // CF/E778 JSR CF/E83A returned
            armed = 0; graded++;
            CtBattleOamBuild(snap, NULL, img);
            int nd = 0, first = -1;
            for (int e = 4; e < 128; e++) vis += s->ram[BR_OAM_MIRROR + 4 * e + 1] != 0xF0;   // (not a vacuous grade)
            for (int a = 0x10; a < 0x220; a++) {
              if (a == 0x200) continue;
              if (img[a] != s->ram[BR_OAM_MIRROR + a]) { nd++; if (first < 0) first = a; }
            }
            if (nd) {
              bad++;
              if (shown++ < 12) {
                printf("battleoamrom: f%d %d bytes differ:", fno, nd);
                for (int a = first, m = 0; a < 0x220 && m < 8; a++)
                  if (a != 0x200 && img[a] != s->ram[BR_OAM_MIRROR + a]) {
                    printf(" $%04X cartridge=%02X port=%02X", BR_OAM_MIRROR + a, s->ram[BR_OAM_MIRROR + a], img[a]); m++; }
                printf("\n");
              }
            }
          }
          cpu_runOpcode(s->cpu);
        }
      }
    }
  }
  printf("battleoamrom: %d composes graded over %d frames (%ld entries on the picture), %d differ\n", graded, fno, vis, bad);
  { const long* st = CtBattleOamBuildStats();
    printf("battleoamrom: laid %ld cells, %ld status icons, %ld number rows, %ld effect objects in front / %ld behind, "
           "%ld shadows, %ld afterimages, %ld front entries\n", st[CT_BOAM_CELLS], st[CT_BOAM_ICONS], st[CT_BOAM_NUMBERS],
           st[CT_BOAM_FX_FRONT], st[CT_BOAM_FX_BEHIND], st[CT_BOAM_SHADOWS], st[CT_BOAM_TRAILS], st[CT_BOAM_FRONT]); }
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --sweepfxtri: the effect program's ops DD (CD/191E), AD (CD/21C0) and AE (CD/2173) in a row, as program 13 runs them,
// micro-executed against battleFleeProgOp on random triangles. Compared: the two objects' block $CAD4-$CAFD after each op,
// and all of $C000-$CC64 (the window buffers and the pair) after the fill. The operand is a byte of bank D1 that is 0 or 1.
int runSweepFxTri(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  if (!CtBattleLoadRom(romPath)) { printf("FAIL: battle ROM load\n"); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  enum { CASES = 6000 };
  static uint8_t work[0x20000]; static CtBattleHost hh;
  static const struct { int op; uint32_t addr; } OPS[3] = { { FXOP_TRIANGLE_FROM_POINTS_2, 0xCD191E },
      { FXOP_TRIANGLE_CENTRE, 0xCD21C0 }, { FXOP_TRIANGLE_FILL_SCALED, 0xCD2173 } };
  int at[2] = { -1, -1 };
  for (int p = 0; p < 0x10000 && (at[0] < 0 || at[1] < 0); p++) { int v = rom[0x110000 + p]; if (v < 2 && at[v] < 0) at[v] = p; }
  int ok[3] = { 0 }, bad = 0, lost = 0, shown = 0, dirs[4] = { 0 };
  uint32_t seed = 0x1A2B3C4D;
  uint8_t* r = s->ram;
  for (int n = 0; n < CASES; n++) {
    int o = n & 1;
    uint8_t v[6];
    for (int i = 0; i < 6; i++) { seed = seed * 1664525u + 1013904223u; v[i] = (uint8_t)(seed >> 24); }
    for (int i = 0; i < 3; i++) v[2 * i + 1] = (uint8_t)(v[2 * i + 1] % 0xD0);   // a line of the picture
    if (n % 8 == 2) v[5] = v[3];                                   // flat edges, and points on one column
    if (n % 8 == 3) v[3] = v[1];
    if (n % 8 == 4) v[2] = v[0];
    if (n % 8 == 5) v[4] = v[2];
    dirs[(v[0] >= v[2]) * 2 + (v[1] >= v[3])]++;
    for (int i = 0; i < 6; i++) r[BR_ASC_STORE + 0x20 + i] = v[i];
    memset(r + BR_FX3D_X, 0, 0x2A);
    memset(r + 0xC000, 0, 0xC65);
    r[0x7C] = (uint8_t)((n >> 1) & 1);
    r[0x40] = (uint8_t)at[o]; r[0x41] = (uint8_t)(at[o] >> 8); r[0x42] = 0xD1;
    memcpy(work, r, 0x20000);
    hh.mem = work;
    for (int k = 0; k < 3; k++) {
      int p = at[o];
      battleFleeProgOp(&hh, 0, OPS[k].op, &p);
      CtCallSetup in = { OPS[k].addr, 0, 0, 0, 0x0000, 0x7E, 1, 0, 0, 0, 400000, 1 };
      CtCallResult out;
      if (!CtOracleCallRoutine(s, &in, &out)) { lost++; break; }
      int from = k == 2 ? 0xC000 : BR_FX3D_X, to = k == 2 ? 0xCC65 : BR_FX3D_X + 0x2A, d = -1;
      for (int a = from; a < to && d < 0; a++) if (work[a] != r[a]) d = a;
      if (d < 0) { ok[k]++; continue; }
      bad++;
      if (shown < 10) { shown++;
        printf("  op %02X case %d object %d (%02X,%02X) (%02X,%02X) (%02X,%02X): first $%04X C=%02X ROM=%02X\n", OPS[k].op, n, o,
               v[0], v[1], v[2], v[3], v[4], v[5], d, work[d], r[d]); }
      break;
    }
  }
  int armsOk = dirs[0] && dirs[1] && dirs[2] && dirs[3];
  printf("sweepfxtri: ops DD / AD / AE vs micro-executed CD/191E, CD/21C0, CD/2173 -> %d/%d/%d of %d triangles exact (%d mismatch, "
         "%d lost); the first edge's four directions: %d %d %d %d\n", ok[0], ok[1], ok[2], (int)CASES, bad, lost, dirs[0], dirs[1], dirs[2], dirs[3]);
  CtOracleDestroy(s); free(rom);
  return (bad || lost || !armsOk) ? 1 : 0;
}
