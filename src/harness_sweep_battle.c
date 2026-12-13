// The overworld's and the battle engine's micro-execution sweeps, moved out of main.c unchanged (docs/ROADMAP.md D8;
// the modes are listed in docs/DEBUG_SURFACE.md). Each grades a port routine against the ROM's by micro-execution.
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
#include "harness_sweep_battle.h"
#include "harness_util.h"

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
  // bank seeded in the pointer tables. Not graded: the drain's SEC branch (see src/move.c); --sweepcad9 covers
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
    r[0xCD08] = 0x5A; r[0xCC64] = 0x5A;
    for (int i = 0; i < 0x11; i++) r[0xCD0D + i] = (uint8_t)(0x3C ^ i);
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
      for (int i = 0; i < 0x700; i += 4) if (r[0xC161 + i] != (uint8_t)(0x96 ^ ((i + 0x61) * 7))) lines++;
      if (lines) modeSeen[0]++;
      if (lines > 20) modeSeen[1]++;
      if (r[0x5DA0 + k * 4] != x1 || r[0x5DA1 + k * 4] != y1 || r[0x5DA2 + k * 4] != x2 || r[0x5DA3 + k * 4] != y2) modeSeen[2]++; }
    if (!diff) ok++;
    else {
      bad++;
      if (shown < 10) { shown++;
        printf("  D9 n=%d k=%d $7C=%d seg (%02X,%02X)->(%02X,%02X) w=%02X: first diff $%04X rom=%02X port=%02X  "
               "rom CD08=%02X corners", n, k, par, x1, y1, x2, y2, w, firstDiff, r[firstDiff], work[firstDiff], r[0xCD08]);
        for (int i = 0; i < 16; i += 2) printf(" %02X", r[0xCD0D + n + i]);
        printf("  port CD08=%02X corners", work[0xCD08]);
        for (int i = 0; i < 16; i += 2) printf(" %02X", work[0xCD0D + n + i]);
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
  static const int OPS[4] = { 0x8A, 0x89, 0xAB, 0x8B };
  static const uint16_t ENTRY[4] = { 0x2FED, 0x2FBC, 0x24F3, 0x2FB7 };
  for (int c = 0; c < 8000; c++) {
    uint8_t* r = s->ram;
    int oi = (c % 10 < 7) ? 3 : (c % 10 - 7);                      // 70 % op 8B, 10 % each of 8A / 89 / AB
    int op = OPS[oi], par = (c >> 1) & 1;
    uint8_t b[4] = { (uint8_t)NEXT(), (uint8_t)NEXT(), (uint8_t)NEXT(), (uint8_t)NEXT() };
    for (int i = 0; i < 0x400; i++) r[0xB800 + i] = (uint8_t)(0x5C ^ (i * 13) ^ c);   // the tables and the $2180 stream
    for (int i = 0; i < 0x1100; i++) r[0xC100 + i] = (uint8_t)(0x96 ^ (i * 7) ^ (c >> 3));   // both window buffers and around
    for (int i = 0; i < 8; i++) r[0xCAA4 + i] = (uint8_t)NEXT();   // $CAA4..$CAAB: both records, $CAAA
    r[0xCAD1] = (uint8_t)NEXT(); r[0xCAD2] = (uint8_t)NEXT(); r[0xCAD3] = (uint8_t)NEXT(); r[0xCAD4] = (uint8_t)NEXT();
    for (int i = 0; i < 4; i++) r[0x5DA0 + i] = (uint8_t)NEXT();
    if (op == 0x8B) {
      int k = (c % 23 == 5) ? (NEXT() & 3) : (NEXT() & 1);         // the records programs name (0/1), a few beyond
      b[0] = (uint8_t)k;
      int shape = NEXT() % 6, rr = NEXT(), sel = NEXT() % 10;
      if (sel < 6) rr = 1 + (rr % 0x7F);                           // the programs' range: 1..7F
      else if (sel == 6) rr = (rr & 1) ? 0x00 : 0x80;               // r & 7F = 0: nothing is drawn
      r[0xCAD1 + k] = (uint8_t)shape;
      r[0xCAA4 + k] = (uint8_t)rr;
      int cy = NEXT(); if (c % 3 == 0) cy = 8 + (cy % 0xCC);       // mostly on screen (AB clamps y to 08..D4)
      if (c % 97 == 7) { cy = 0; r[0xCAD1 + k] = 2; }              // shape 2 with cy = 0: the column's X runs round
      r[0xCAA8 + k] = (uint8_t)cy;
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
    if (op == 0x8B && !diff) {
      int k = b[0], changed = 0;
      for (int i = 0; i < 0x700; i++) if (r[0xC161 + i] != (uint8_t)(0x96 ^ ((i + 0x61) * 7) ^ (c >> 3))) { changed = 1; break; }
      if ((r[0xCAA4 + k] & 0x7F) == 0) nodraw++;
      else if (changed && r[0xCAD1 + k] < 6) drew[r[0xCAD1 + k]]++;
      if (r[0xCAD1 + k] == 2 && r[0xCAA8 + k] == 0 && (r[0xCAA4 + k] & 0x7F)) runaway++;   // the column's X ran round
    }
    if (!diff) { ok++; opsOk[oi]++; }
    else {
      bad++;
      if (shown < 10) { shown++;
        printf("  %02X %02X %02X %02X %02X $7C=%d: first diff $%05X rom=%02X port=%02X  (shape rec: CAA4=%02X%02X CAA6=%02X%02X "
               "CAA8=%02X%02X CAD1=%02X%02X)\n", op, b[0], b[1], b[2], b[3], par, firstDiff,
               firstDiff >= 0 ? r[firstDiff] : 0, firstDiff >= 0 ? work[firstDiff] : 0, r[0xCAA4], r[0xCAA5], r[0xCAA6],
               r[0xCAA7], r[0xCAA8], r[0xCAA9], r[0xCAD1], r[0xCAD2]);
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
  static const uint8_t OPS[] = { 0x85, 0x86, 0xA1, 0xA3, 0xA4, 0xAC, 0xBD, 0xC3, 0xD2, 0xDA, 0xE0 };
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
    for (int i = 0; i < 0x6E; i++) r[0xCA32 + i] = (uint8_t)NEXT();   // the slot records, $CA95/96 and the 3-D objects
    for (int i = 0; i < 0x25; i++) r[0xCAD1 + i] = (uint8_t)NEXT();   //   ($CAD1..$CAF5)
    if (q % 6 == 1) { r[0xCAF0] = r[0xCAEC]; r[0xCAF1] = r[0xCAED]; }   // flat tops / bottoms / points on one line
    if (q % 6 == 2) { r[0xCAF4] = r[0xCAF0]; r[0xCAF5] = r[0xCAF1]; }
    if (q % 6 == 3) { r[0xCAF4] = r[0xCAEC]; r[0xCAEE] = r[0xCAEA]; }
    for (int i = 0; i < 0x11; i++) r[0xCD0D + i] = (uint8_t)NEXT();
    r[0xCD08] = (uint8_t)NEXT(); r[0xCC64] = (uint8_t)NEXT(); r[0xCD2D] = (uint8_t)NEXT();
    int X = (q & 1) ? 0x10 : 0x00;
    if (op == 0x86 && (q % 4 == 0)) r[0xCA74 + X] = 1;             // the loop's last pass (the exit arm)
    r[0x007C] = (uint8_t)NEXT(); r[0x007D] = (uint8_t)NEXT();      // which buffer is drawn ($7C & 1)
    uint8_t b[8];
    for (int i = 0; i < 8; i++) b[i] = (uint8_t)NEXT();
    if (op == 0xAC || op == 0xDA) { b[0] = (uint8_t)(b[0] & 3); b[1] = (uint8_t)(b[1] % 3); }   // quad n, pair k (programs: 00 00)
    if (op == 0xA1 || op == 0xA3 || op == 0xA4) b[0] = (uint8_t)(b[0] & 1);   // the object (programs: 0 / 1)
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
      if (op == 0xA1 || op == 0xAC || op == 0xDA) {                //   drew (a buffer byte off its poison); for D2, a
        for (int i = 0xC161; i < 0xC861 && !changed; i++)          //   palette word written; else always counted
          if (r[i] != (uint8_t)((i & 1) ? (0x3C ^ ((i - 1) >> 3)) : (0x96 ^ (i * 7)))) changed = 1;
      } else if (op == 0xD2) changed = r[0x5D8A] != 0xFF;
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
        if (op == 0xB8 || op == 0xA1) {
          int k = o & 0xFF;
          if (q == 1) r[0xCAF0 + k] = r[0xCAEC + k];               // y0 = y1
          if (q == 2) r[((c >> 3) & 1) ? 0xCAF0 + k : 0xCAEC + k] = 0;   // an apex on line 0
          if (q == 3) r[0xCAEE + k] = r[0xCAEA + k];               // x0 = x1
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
          if (op == 0xD5) r[0xCAA4 + b0] = 0;
          if (op == 0xD6) r[0xCAA4 + b0] = r[0x5D8E];
          if (op == 0xE8) r[0xCD38] = (uint8_t)(NEXT() % 0x60);
          if (op == 0xEE) { r[0x5DA1] = (uint8_t)(8 + NEXT() % 0xCD); r[0xCD3A] = (uint8_t)(NEXT() % 9); r[0xCD3B] = (uint8_t)(NEXT() % 10); }
          if (op == 0xD3) r[0x5D8E] = (uint8_t)(NEXT() & 0x3F);
          if (op == 0xD4) r[0x5D89] = (uint8_t)(NEXT() & 0x0F);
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
        if (op == 0xF4 && i <= 0x2A) continue;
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
        if (c & 2) { r[0xCAFC] = 0xFF; r[0xCAFD] = 0xFF; }        // half the cases at A7's full scale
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
      if (op == 0xBA || op == 0xBE) {                               // liveness: a window line the ROM filled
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
    for (int i = 0; i < 0x4D; i++) r[0xCCA4 + i] = (uint8_t)NEXT();
    for (int i = 0; i < 0x38; i++) r[0x0580 + i] = (uint8_t)(0x3C ^ i);
    for (int i = 0; i < 12; i++) r[0x2C70 + i] = (uint8_t)NEXT();
    for (int i = 0; i < 4; i++) r[0xBB01 + i] = (c % 3) ? 0 : (uint8_t)NEXT();
    for (int i = 0; i < 8; i++) r[0xCA5A + i] = (uint8_t)NEXT();
    for (int i = 0; i < 6; i++) r[0xCC91 + i] = ((c >> (i / 2)) & 1) ? (uint8_t)NEXT() : 0;
    for (int i = 0; i < 0x100; i++) r[0x0A00 + i] = (uint8_t)NEXT();
    r[0xCA92] = (uint8_t)(c % 4);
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
    r[0xCCC0] = (uint8_t)NEXT();
    { static const uint8_t E[5] = { 0x00, 0x01, 0x80, 0x81, 0x40 }; r[0xCCE5] = E[c % 5]; }
    r[0x007C] = (uint8_t)NEXT(); r[0x007D] = (uint8_t)NEXT();
    memcpy(work, r, 0x20000);
    CtBattleShakeNmiMem(work);
    cases++;
    int in0 = r[0xCCB0], in6 = r[0xCCB6], in8 = r[0xCCB8], inE = r[0xCCBE];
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
    if ((in0 && !r[0xCCB0]) || (in8 && !r[0xCCB8])) live[2]++;
    if ((in0 && r[0xCCB6] > in6) || (in8 && r[0xCCBE] > inE)) live[3]++;
    if (r[0xCCBA] == 0 && in8) live[4]++;
    if ((c % 4) >= 2 && (r[0xCC91] | r[0xCC92] | r[0xCC95] | r[0xCC96])) live[5]++;
    if ((c % 5) == 2 || (c % 5) == 3) live[(c % 5) == 2 ? 6 : 7]++;
    if (!diff) ok++;
    else {
      bad++;
      if (shown < 10) { shown++;
        printf("  case %d var=%d: first diff $%04X rom=%02X port=%02X  rom CCA4..AF", c, c % 4, firstDiff, r[firstDiff], work[firstDiff]);
        for (int i = 0; i < 12; i++) printf(" %02X", r[0xCCA4 + i]);
        printf("  port"); for (int i = 0; i < 12; i++) printf(" %02X", work[0xCCA4 + i]);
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
// --sweeparenascroll <state> <f0> <f1> -- the battle arena's BG1/BG2 scroll per scanline (battle.c CtBattleArenaScrollDelta:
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
  int16_t d[224 * 4];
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
    CtBattleArenaScrollDelta(w, 224, d, NULL);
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
  // of the sprite pass, CtBattleFxFrontApply and CtBattleFxObjMath run as in field.c, and every OBJ pixel of a modelled row
  // must match. That line also grades the non-sprite pixels without the V-IRQ's forced-blank rows (field.c blanks them).
  long oBad = 0, oPx = 0, oMath = 0, oPal4 = 0, oNsBad = 0, oNsPx = 0; int oBadFrames = 0, oNsBadFrames = 0;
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
    { extern int gBattleFxFixCarry;                           // COLDATA as the frame begins (the carry, battle.c)
      gBattleFxFixCarry = s->ppu->fixedColorR | (s->ppu->fixedColorG << 5) | (s->ppu->fixedColorB << 10); }
    g_ppuMainPixOn = 1; CtOracleRunFrame(s); g_ppuMainPixOn = 0; snes_setPixels(s, fbTrue);
    { extern const uint8_t* gBattleFxCutSnap[4]; extern int gBattleFxCutLine[4], gBattleFxCutN;   // the line cuts: the
      gBattleFxCutN = g_ctLineCutSeq != lcs ? g_ctLineCutN : 0;                                    //   frame's NMI held
      for (int k = 0; k < gBattleFxCutN; k++) { gBattleFxCutSnap[k] = g_ctLineCutRam[k]; gBattleFxCutLine[k] = g_ctLineCutAt[k]; }
      if (getenv("CT_BATTLE_LINECUT")) for (int k = 0; k < gBattleFxCutN; k++) fprintf(stderr, "linecut f%d line %d (oracle)\n", F, gBattleFxCutLine[k]); }
    sh_free(sv);
    // A line drawn in forced blank records no main pixel (ppu_handlePixel skips ppu_getPixel): the battle's V-IRQ D1/FE97
    // (VTIME $D3, D1/F29A) sets INIDISP = 80 at line 211's hblank for its uploads, so lines 212.. are black; field.c blacks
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
    CtBattleFxLayerCompose(rgb, 256, 224, covWin, s->ram, &hh);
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
  printf("sweepfxcompose: f%d..f%d -> %d frame(s) differ, %ld/%ld non-sprite px differ; the effect itself changed %ld px\n",
         f0, f1, badFrames, totalBad, totalPx, fxPx);
  printf("sweepfxcompose-obj: f%d..f%d -> %d frame(s) differ, %ld/%ld sprite px differ (%ld of palettes 4-7); the clip and "
         "the math changed %ld of them; outside the V-IRQ blank %d frame(s), %ld/%ld non-sprite px differ; %ld/%ld drawn "
         "rows' CGWSEL/CGADSUB/COLDATA differ\n", f0, f1, oBadFrames, oBad, oPx, oPal4, oMath, oNsBadFrames, oNsBad, oNsPx,
         oRegBad, oRegRows);
  CtOracleDestroy(s); free(rom);
  return (badFrames || oBadFrames || fxPx == 0) ? 1 : 0;
}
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
      for (int k = 0; k < 11; k++) r[0xAEFF + k] = SEAT[si][k];
      for (int seat = 0; seat < 3; seat++) {
        int base = 0x5E2D + seat * 0x80;                    // = FD/A80B's own words, checked below
        r[base + 0x1D] = BLK[bi][seat][0];
        r[base + 0x1E] = BLK[bi][seat][1]; r[base + 0x1F] = BLK[bi][seat][2];
        r[base + 0x20] = BLK[bi][seat][3]; r[base + 0x21] = BLK[bi][seat][4];
      }
      for (int k = 0; k < 8; k++) r[0xB23A + k] = RING[ri][k];
      r[0xB252] = (uint8_t)(si * 2 + 1);                    // the acting enemy's own slot (values 03/04)
      for (int k = 0; k < 0x20; k++) r[0xB19E + k] = (uint8_t)(0x51 + k * 0x13);   // value 04's table
      for (int k = 0; k < (int)(sizeof OUT / sizeof OUT[0]); k++) r[OUT[k]] = 0x5A;
      for (int k = 0; k <= 0x10; k++) r[0xAECC + k] = (uint8_t)(0x5A ^ (k * 0x11));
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
        if (work[0xAECC + k] != r[0xAECC + k]) diff = 1;
      if (!diff) { ok++; if (excused) skipA4E0++; seenCount[r[0xAECB] > 16 ? 16 : r[0xAECB]]++; }
      else {
        bad++;
        if (shown < 8) { shown++;
          printf("  B8BB mism val%02X seat%d blk%d ring%d:\n"
                 "        C  AECB=%02X list=%02X %02X %02X %02X  AF1E=%02X AF1F=%02X AF20=%02X AF21=%02X "
                 "AEC9=%02X%02X 0A=%02X 0B=%02X 0C=%02X 0D=%02X\n"
                 "        RO AECB=%02X list=%02X %02X %02X %02X  AF1E=%02X AF1F=%02X AF20=%02X AF21=%02X "
                 "AEC9=%02X%02X 0A=%02X 0B=%02X 0C=%02X 0D=%02X\n",
                 value, si, bi, ri,
                 work[0xAECB], work[0xAECC], work[0xAECD], work[0xAECE], work[0xAECF],
                 work[0xAF1E], work[0xAF1F], work[0xAF20], work[0xAF21], work[0xAECA], work[0xAEC9],
                 work[0x0A], work[0x0B], work[0x0C], work[0x0D],
                 r[0xAECB], r[0xAECC], r[0xAECD], r[0xAECE], r[0xAECF],
                 r[0xAF1E], r[0xAF1F], r[0xAF20], r[0xAF21], r[0xAECA], r[0xAEC9],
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
      for (int k = 0; k < 11; k++) r[0xAEFF + k] = SEAT[si][k];
      for (int seat = 0; seat < 3; seat++) {
        int base = 0x5E2D + seat * 0x80;
        r[base + 0x1D] = BLK[bi][seat][0];
        r[base + 0x1E] = BLK[bi][seat][1]; r[base + 0x1F] = BLK[bi][seat][2];
        r[base + 0x20] = BLK[bi][seat][3]; r[base + 0x21] = BLK[bi][seat][4];
      }
      for (int k = 0; k < 8; k++) r[0xB23A + k] = RING[ri][k];
      r[0xB252] = (uint8_t)(si * 2 + 1);
      for (int k = 0; k < 0x20; k++) r[0xB19E + k] = (uint8_t)(0x51 + k * 0x13);
      r[0xAED8] = (uint8_t)(0x30 + si * 3 + bi);                  // varies, so a port that took the
      r[0xB1D2] = (uint8_t)tcur[vi];                              //   literal from a constant fails
      r[0xB1D3] = (uint8_t)(tcur[vi] >> 8);
      for (int k = 0; k < (int)(sizeof TOUT / sizeof TOUT[0]); k++) r[TOUT[k]] = 0x5A;
      r[0xB1D2] = (uint8_t)tcur[vi]; r[0xB1D3] = (uint8_t)(tcur[vi] >> 8);   // (re-seed: TOUT poisons it)
      for (int k = 0; k <= 0x10; k++) r[0xAECC + k] = (uint8_t)(0x5A ^ (k * 0x11));
      for (int k = 0; k <= 0x10; k++) r[0xAD8E + k] = (uint8_t)(0xA5 ^ (k * 0x11));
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
        if (work[0xAECC + k] != r[0xAECC + k]) diff = 1;
        if (work[0xAD8E + k] != r[0xAD8E + k]) diff = 1;
      }
      if (!diff) { tok++;
        if (TVAL[vi] & 0x80) tliteral++;                          // the BRA-past-the-copy arm
        if (r[0xB2AE] == 0xFF) tempty++;                          // the "no target is $FF" arm
      } else {
        tbad++;
        if (tshown < 6) { tshown++;
          printf("  AC14 mism val%02X seat%d blk%d ring%d:\n"
                 "        C  B2AE=%02X cur=%02X%02X AECB=%02X AECC=%02X %02X %02X AD8E=%02X %02X %02X\n"
                 "        RO B2AE=%02X cur=%02X%02X AECB=%02X AECC=%02X %02X %02X AD8E=%02X %02X %02X\n",
                 TVAL[vi], si, bi, ri,
                 work[0xB2AE], work[0xB1D3], work[0xB1D2], work[0xAECB],
                 work[0xAECC], work[0xAECD], work[0xAECE], work[0xAD8E], work[0xAD8F], work[0xAD90],
                 r[0xB2AE], r[0xB1D3], r[0xB1D2], r[0xAECB],
                 r[0xAECC], r[0xAECD], r[0xAECE], r[0xAD8E], r[0xAD8F], r[0xAD90]); }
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
  for (int i = 0; i < 11; i++) { FUZZ(0xAEFF + i); if ((NEXT() & 7) == 0) r[0xAEFF + i] = 0xFF; }
  for (int i = 0; i < 8; i++) { FUZZ(0xAF02 + i); FUZZ(0xAF0D + i); FUZZ(0xAF15 + i); FUZZ(0xAEB3 + i); FUZZ(0xB23A + i);
                                FUZZ(0xB320 + i); }
  for (int i = 0; i < 3; i++) FUZZ(0xAF0A + i);
  for (int i = 0; i < 11; i++) { FUZZ(0xB158 + i); FUZZ(0xB163 + i); }
  for (int i = 0; i < 0x20; i++) FUZZ(0xB19E + i);
  FUZZ(0xAEC6); if ((NEXT() & 3) == 0) r[0xAEC6] = (uint8_t)(NEXT() & 7);
  FUZZ(0x96F1); FUZZ(0x96F2); FUZZ(0x96F3); FUZZ(0xAED8); FUZZ(0x0026); FUZZ(0x000B);
  if (NEXT() & 1) r[0x2989] ^= 0x20;
  { uint32_t pr = *rng ^ 0x9E3779B9u;                              // the feet, on their own stream (*rng untouched,
                                                                   //   so the other bytes' draws do not move)
    for (int i = 0; i < 11; i++) {
      pr = pr * 1103515245u + 12345u; if ((pr >> 16) & 1) r[0x1D0C + i] = (uint8_t)(pr >> 20);
      pr = pr * 1103515245u + 12345u; if ((pr >> 16) & 1) r[0x1D23 + i] = (uint8_t)(pr >> 20);
      pr = pr * 1103515245u + 12345u; if (((pr >> 16) & 3) == 0) r[0xA039 + i] = (uint8_t)(pr >> 20);
      pr = pr * 1103515245u + 12345u; if (((pr >> 16) & 3) == 0) r[0xA050 + i] = (uint8_t)(pr >> 20);
    } }
  for (int seat = 0; seat < 11; seat++)
    for (int o = 0; o < 0x80; o++)
      if ((NEXT() & 7) == 0) r[0x5E2D + seat * 0x80 + o] = (uint8_t)NEXT();
  #undef FUZZ
  #undef NEXT
}
// C1/0003 with A = 5 (C1/2986) and a sub-mode $986E the port has (battle.c aiPos2986): the ROM runs it.
static int aiEval2986Ported(const Snes* s) {
  int sub = s->ram[0x986E];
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
        r[0xAF23] = c1ddOut[0]; r[0xAD8D] = c1ddOut[1];
        for (int k = 0; k < 0x0B; k++) r[0xAD8E + k] = c1ddOut[2 + k];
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
    r[0xB252] = (uint8_t)k;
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
  for (int op = 0; op <= 0x28; op++) {
    if (op == 0x0F) continue;                                       // C1/2C02's path test: unported
    int pos[4096], np = 0;
    for (int p = 1; p < 0xFFF0 && np < 4096; p++) if (rom[0x0C0000 + p] == op) pos[np++] = p;
    int step = np > 40 ? np / 40 : 1;
    uint16_t hand = (uint16_t)(rom[0x01B80D + op * 2] | (rom[0x01B80D + op * 2 + 1] << 8));
    for (int i = 0; i < np; i += step)
      for (int bi = 0; bi < nb; bi++) {
        uint8_t* r = s->ram;
        memcpy(r, base[bi], 0x20000);
        int k = NEXT() & 7;
        r[0xB252] = (uint8_t)k;
        aiEvalFuzz(r, &rng);
        r[0xB1D2] = (uint8_t)pos[i]; r[0xB1D3] = (uint8_t)(pos[i] >> 8);
        { static const uint8_t CF[3] = { 0x00, 0x01, 0x80 }; r[0xB1CF] = CF[NEXT() % 3]; }
        r[0xAF24] = 0; r[0xB239] = (uint8_t)op;                        // the walker's AFE6 / B001
        s->cpu->a = (uint16_t)(op << 1);                               // `ASL A / TAX / JSR ($B80D,X)`
        r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
        memcpy(work, r, 0x20000);
        int unp = 0, my = CtBattleAiCondSweep(work, rom, op, &unp);
        int stop = (my < 0) ? -1 : aiEvalRunRom(s, hand, 1, NULL);
        if (stop >= 0 && stop != 2) handSeen[op]++;
        snprintf(tag, sizeof tag, "cond%02X at CC:%04X slot%d st%d B1CF=%02X", op, pos[i], k, bi, work[0xB1CF]);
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
    r[0xB252] = (uint8_t)k;
    aiEvalFuzz(r, &rng);
    r[0xB1D2] = (uint8_t)cur; r[0xB1D3] = (uint8_t)(cur >> 8);
    r[0xB1CF] = (NEXT() & 7) == 0 ? 0x80 : ((NEXT() & 3) == 0 ? 0x01 : 0x00);
    r[0xB2C0] = (NEXT() & 7) == 0 ? 1 : 0;
    r[0xB263 + k] = (uint8_t)(NEXT() & 3);
    r[0xB26B + k] = (NEXT() & 1) ? r[0xB263 + k] : (uint8_t)NEXT();
    { int pe = ents[NEXT() % ne]; r[0xB1D4 + k * 2] = (uint8_t)pe; r[0xB1D5 + k * 2] = (uint8_t)(pe >> 8); }
    r[0xB239] = (uint8_t)NEXT();
    s->cpu->a = 0;
    r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
    memcpy(work, r, 0x20000);
    int unp = 0, my = CtBattleAiCommitSweep(work, rom, &unp);
    int stop = (my < 0) ? -1 : aiEvalRunRom(s, 0x8C3E, 0, NULL);
    if (my >= 0 && stop == 0 && !(r[0xAEE3] & 0x80) && r[0xAEE3] < 0x20) opSeen[r[0xAEE3]]++;
    snprintf(tag, sizeof tag, "commit id%02X sec CC:%04X cur %04X slot%d st%d", id, sec, cur, k, bi);
    aiEvalGrade(&t3, tag, work, r, my, stop);
  }
  // ---- phase 4: C1/AC14 with every C1/B8BB value 00-38 (disasm/notes/battle_ai_interp.md sec. 23) ----
  // The cursor $B1D2 one byte before a bank-$CC byte holding the value (C1/AC17 INX first), 24 occurrences per value
  // spread over the bank, each from every state, the inputs fuzzed and $B18B (the actor resolvers 1A-26 leave out) drawn.
  AiEvalTally t4; memset(&t4, 0, sizeof t4);
  int valSeen[0x39]; memset(valSeen, 0, sizeof valSeen);
  for (int v = 0; v <= 0x38; v++) {
    int pos[4096], np = 0;
    for (int p = 1; p < 0xFFE0 && np < 4096; p++) if (rom[0x0C0000 + p] == v) pos[np++] = p - 1;
    int step = np > 24 ? np / 24 : 1;
    for (int i = 0; i < np; i += step)
      for (int bi = 0; bi < nb; bi++) {
        uint8_t* r = s->ram;
        memcpy(r, base[bi], 0x20000);
        int k = NEXT() & 7;
        r[0xB252] = (uint8_t)k;
        aiEvalFuzz(r, &rng);
        if (NEXT() & 1) r[0xB18B] = (uint8_t)(3 + (NEXT() & 7));
        r[0xB1D2] = (uint8_t)pos[i]; r[0xB1D3] = (uint8_t)(pos[i] >> 8);
        s->cpu->a = 0;
        r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
        memcpy(work, r, 0x20000);
        int unp = 0, my = CtBattleAiAC14Sweep(work, rom, &unp);
        int stop = (my < 0) ? -1 : aiEvalRunRom(s, 0xAC14, 0, NULL);
        if (my >= 0 && stop == 0) valSeen[v]++;
        snprintf(tag, sizeof tag, "AC14 val%02X at CC:%04X slot%d B18B=%02X st%d", v, pos[i] + 1, k, work[0xB18B], bi);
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
  for (int op = 0; op <= 0x16; op++) {
    static int ent[4096]; int ne = 0;
    for (int id = 0; id < 0x102 && ne < 4096; id++) {             // 100 / 101: CC/8D08 and CC/8D1E (C1/B4AA)
      int q = id < 0x100 ? (rom[0x0C8B08 + id * 2] | (rom[0x0C8B08 + id * 2 + 1] << 8)) : (id == 0x100 ? 0x8D08 : 0x8D1E);
      for (int blk = 0; blk < 2; blk++) {
        for (int g = 0; g < 40 && rom[0x0C0000 + q] != 0xFF; g++) {
          while (rom[0x0C0000 + q] != 0xFE) q = (q + 1) & 0xFFFF;   // the condition area, to its FE (C1/8C53's scan)
          q = (q + 1) & 0xFFFF;
          for (int m = 0; m < 40 && rom[0x0C0000 + q] != 0xFE; m++) {
            int o = rom[0x0C0000 + q], len = (o <= 0x16) ? rom[0x3DBA4A + o] : 0;
            if (o == 0x04) { q = (q + 1) & 0xFFFF; continue; }   // the random branch's own byte
            if (o > 0x16 || len == 0 || len >= 0x80) break;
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
        r[0xAEC8] = r[0xB252] = (uint8_t)k; r[0xB18B] = (uint8_t)(k + 3);
        r[0xB1D2] = (uint8_t)ent[i]; r[0xB1D3] = (uint8_t)(ent[i] >> 8);
        r[0xAEE3] = (uint8_t)op; r[0xAF24] = 0;
        if (NEXT() & 1) r[0xB3B8] = (uint8_t)NEXT();
        if (NEXT() & 1) r[0xB16E + k] = (uint8_t)(NEXT() % 12);
        if (NEXT() & 1) r[0x5E15 + k] = (uint8_t)(NEXT() % 12);
        uint8_t c1ddOut[13];                                       // what the stubbed C1/C1DD leaves: $AF23 (1 in 1 of 4:
        c1ddOut[0] = (NEXT() & 3) == 0 ? 1 : 0;                    //   C1/9B3B), the victim count and list, written at its
        c1ddOut[1] = (uint8_t)(1 + NEXT() % 4);                    //   JSR on both sides
        for (int q = 0; q < 0x0B; q++) c1ddOut[2 + q] = (NEXT() & 7) == 0 ? 0xFF : (uint8_t)(NEXT() % 11);
        if (op == 0x0C && (NEXT() & 1)) {                          // half of 0C's: its block byte high, so a subtract can
          int x = ((r[0xB18B] << 7) + rom[0x0C0000 + ((ent[i] + 1) & 0xFFFF)]) & 0xFFFF;   //   leave bit 7 set
          r[(0x5E2D + x) & 0x1FFFF] = (uint8_t)(NEXT() | 0x80);
        }
        if (op == 0x07 && (NEXT() & 1)) {                          // half of 07's cases: a hidden seat of the formation
          int x = 3 + (NEXT() & 7), id = rom[0x0C0000 + ((ent[i] + 1) & 0xFFFF)];   //   with the id it becomes, so the
          r[0xAF0A + x] = (uint8_t)id; r[0xAF12 + x] |= 0x80;      //   arrival (C1/9BE3 on) is graded, not only the miss
          if (NEXT() & 1) r[0xAE6D + x] = (uint8_t)x;
          if (r[0xAEFF + x] == id) r[0xAEFF + x] = 0xFF;
        }
        s->cpu->a = (uint16_t)(op << 1); s->cpu->x = (uint16_t)(op << 1);   // C1/8D86 ASL A / TAX (B = 0, C1/8D74 TDC)
        r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
        memcpy(work, r, 0x20000);
        int unp = 0, myMsg = 0, romMsg = 0, my = CtBattleAiTurnSweep(work, rom, op, c1ddOut, &unp, &myMsg);
        int stop = (my < 0) ? -1 : aiTurnRunRom(s, hand, c1ddOut, &romMsg);
        if (my >= 0 && stop >= 0 && stop != 2) {
          turnSeen[op]++;
          if (romMsg) msgSeen++;
          if (op == 0x07 && !r[0xAF24]) arrivals++;                // 07 found its seat (C1/9BE3 on), FD/B438 or the HP copy
          if ((op == 0x10 || op == 0x16) && r[0x000C]) revives++;  // the revive loop brought a slot back (FD/B438 each)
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
  for (int v = 0; v <= 0x38; v++) {
    printf(" %02X:%d", v, valSeen[v]);
    if (!valSeen[v] && !(v == 0x06 || v == 0x07 || v == 0x17 || v == 0x18)) valMissing++;
  }
  printf("\n");
  printf("sweepaieval: C1/B88D turn handlers vs micro-executed -> %d/%d byte-exact (%d mismatch, %d lost); %d past a "
         "stubbed C1/C1DD, %d returned without; %d excused; %d reached C1/0003 unflagged; CD/0033 posted %d, its A %d wrong\n",
         t5.ok, t5.ok + t5.bad, t5.bad, t5.lost, t5.commits, t5.returns, t5.excused, t5.rogue, msgSeen, msgBad);
  int turnMissing = 0;
  printf("sweepaieval: turn handlers graded:");
  for (int op = 0; op <= 0x16; op++) {
    printf(" %02X:%d", op, turnSeen[op]);
    if (!turnSeen[op] && op != 0x05) turnMissing++;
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
    r[0x9604] = (uint8_t)side; r[0x9605] = (uint8_t)a; r[0x9606] = (uint8_t)t;
    r[0x9607] = (uint8_t)(1 + NEXT() % 4); r[0x9608] = (uint8_t)far;
    for (int k = 0; k < 11; k++) {
      r[0x96F5 + k] = (NEXT() & 7) ? 1 : 0;
      r[0x9FF7 + k] = (uint8_t)((NEXT() & 7) ? (NEXT() & 0x7F) : (NEXT() | 0x80));
      r[0xA0A8 + k] = (NEXT() & 7) ? 0 : (uint8_t)(NEXT() | 1);
      r[0xA09B + k] = (NEXT() & 7) ? 0 : (uint8_t)(NEXT() | 1);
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
      if (r[0x99C0] != 0xFF && r[0x99C1] != 0xFF) multi[side != 0][far != 0]++;
      continue;
    }
    bad++;
    if (shown < 10) { shown++;
      printf("  case %d st%d side %02X a %d t %d w %d far %02X: %d byte(s) differ:", c, c % nb, side, a, t, r[0x9607], far, nd);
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
      r[0xAEFF + k] = (NEXT() & 7) == 0 ? 0xFF : (uint8_t)(NEXT() % 7);
      int b = 0x5E2D + k * 0x80;
      r[b + 0x00] = (NEXT() & 7) == 0 ? (uint8_t)(NEXT() % 7) : r[0xAEFF + k];
      r[b + 0x02] = (uint8_t)((r[b + 0x02] & ~0x10) | ((NEXT() & 3) == 0 ? 0x10 : 0));
      int cd = NEXT() | ((NEXT() & 3) << 8); r[b + 0x2D] = (uint8_t)cd; r[b + 0x2E] = (uint8_t)(cd >> 8);
      if ((NEXT() & 7) == 0) { r[b + 0x16] = (uint8_t)(0x70 + (NEXT() & 0x1F)); r[b + 0x17] = 0x96; r[b + 0x18] = 0x98; }
      else { r[b + 0x16] = (uint8_t)NEXT(); r[b + 0x17] = (uint8_t)NEXT(); r[b + 0x18] = (uint8_t)(NEXT() & 3); }
    }
    for (int i = 0; i < 7; i++) { r[0x2830 + i] = (uint8_t)(NEXT() % 9); r[0x2837 + i] = (uint8_t)NEXT(); }
    for (int i = 0; i < 0x30; i++) r[0x283E + i] = (NEXT() & 1) ? 0 : (uint8_t)NEXT();
    int pool = NEXT() | ((NEXT() & 7) << 8);
    r[0xB2DB] = (uint8_t)pool; r[0xB2DC] = (uint8_t)(pool >> 8); r[0xB2DD] = (uint8_t)(NEXT() & 1);
    r[0xB2AF] = (uint8_t)NEXT(); r[0xB2B3] = (uint8_t)NEXT(); r[0xB2B4] = (uint8_t)NEXT(); r[0xB2B5] = (uint8_t)NEXT();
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
      if (r[0xB310] != 0xFF) triples++;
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
  int px = r[0xA039 + c], py = r[0xA050 + c], ex = r[0x971E + c], ey = r[0x9729 + c], v;
  v = (px - ex) & 0xFF;  if (!(px & 0x80) && (v & 0x80)) v = 0;              // 1285B-12869 -> $975A
  r[0x975A + c] = (uint8_t)v;
  v = (px + ex) & 0xFF;  if ((px & 0x80) && !(v & 0x80)) v = 0xFF;           // 1286F-1287D -> $9770
  r[0x9770 + c] = (uint8_t)v;
  v = (py - ey) & 0xFF;  if (!(py & 0x80) && (v & 0x80)) v = 0;              // 12884-12892 -> $9765
  r[0x9765 + c] = (uint8_t)v;
  r[0x977B + c] = (uint8_t)((r[0x2989] & 0x04) ? py : ((py + 8) & 0xFF));    // 12897-128AC -> $977B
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
      r[0xA2B5] = (uint8_t)mode;                            // C1/373B's store: the mode being dispatched
      for (int c = 0; c < 11; c++) {
        r[0x1D0C + c] = 0x10; r[0x1D23 + c] = 0x10;         // parked well away from the actor
        r[0xA039 + c] = 0x10; r[0xA050 + c] = 0x10;
        r[0x971E + c] = 8;    r[0x9729 + c] = 8;            // the C1/285A half-extents
        r[0x96F5 + c] = 0;                                  // absent (the ROM's gate)
        if (c < 3) r[0x2980 + c] = 0x80;                    // absent (the port's PC stand-in)
        r[0x9FF7 + c] = 0; r[0xA5CD + c] = 0;
      }
      for (int k = 0; k < 8; k++) r[0x29BF + k * 12 + 6] = 0x80;   // absent (the port's enemy stand-in)
      r[0x1D0C + CMB] = (uint8_t)POS[pi][0]; r[0x1D23 + CMB] = (uint8_t)POS[pi][1];
      r[0xA039 + CMB] = (uint8_t)POS[pi][0]; r[0xA050 + CMB] = (uint8_t)POS[pi][1];
      r[0x1D0C + 0]   = (uint8_t)POS[pi][2]; r[0x1D23 + 0]   = (uint8_t)POS[pi][3];
      r[0xA039 + 0]   = (uint8_t)POS[pi][2]; r[0xA050 + 0]   = (uint8_t)POS[pi][3];
      r[0x9752 + SLOT] = 0;                                 // the move-target is PC seat 0
      r[0x2989] = (uint8_t)((pi & 1) ? 0x04 : 0x00);        // C1/2897's box-bottom rule, both ways
      // the actor is present on both sides' readings
      r[0x96F5 + CMB] = 1; r[0x29BF + SLOT * 12 + 6] = 0x00;
      if (NBODY[bi] >= 0) {                                 // one more body, present on both readings
        int c = NBODY[bi];
        r[0x96F5 + c] = 1;
        if (c < 3) r[0x2980 + c] = 0x00; else r[0x29BF + (c - 3) * 12 + 6] = 0x00;
        int bx = (bi == 1) ? POS[pi][0] : 0x20, by = (bi == 1) ? POS[pi][1] : 0x20;
        r[0x1D0C + c] = (uint8_t)bx; r[0x1D23 + c] = (uint8_t)by;
        r[0xA039 + c] = (uint8_t)bx; r[0xA050 + c] = (uint8_t)by;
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
      r[0xA5FD + SLOT] = 0x5A; r[0x9875] = 0x5A;
      r[0x9791 + SLOT] = 0;                                 // not a class-1 run: the stored-bearing latch is clear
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

      if (r[0x98A7 + SLOT]) clearSeen++; else blockedSeen++;
      int diff = 0;
      for (int k = 0; k < (int)(sizeof OUT / sizeof OUT[0]); k++)
        if (work[OUT[k] + SLOT] != r[OUT[k] + SLOT]) diff = 1;
      if (work[0xA5FD + SLOT] != r[0xA5FD + SLOT]) diff = 1;
      if (work[0x9875] != r[0x9875]) diff = 1;
      if (work[0xA039 + CMB] != r[0xA039 + CMB]) diff = 1;
      if (work[0xA050 + CMB] != r[0xA050 + CMB]) diff = 1;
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
                 work[0x9786+SLOT], work[0x96DE + SLOT], work[0x98AF+SLOT], work[0x98B7+SLOT],
                 work[0x98A7+SLOT], work[0x9829+SLOT], work[0x5E1D+SLOT], work[0x9831+SLOT],
                 work[0x9839+SLOT], work[0xA039+CMB], work[0xA050+CMB], work[0xA5FD+SLOT], work[0x9875],
                 r[0x9786+SLOT], r[0x96DE + SLOT], r[0x98AF+SLOT], r[0x98B7+SLOT],
                 r[0x98A7+SLOT], r[0x9829+SLOT], r[0x5E1D+SLOT], r[0x9831+SLOT],
                 r[0x9839+SLOT], r[0xA039+CMB], r[0xA050+CMB], r[0xA5FD+SLOT], r[0x9875]); }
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
       if (phase == 0) { r[0xB1F4] = 0x5A; r[0xB1F5] = 0x5A; r[0xB1F6] = 0x5A; r[0xB1F7] = 0x5A; }
       else {                                                   // D174 reads the bases
         r[0xB1F4] = (uint8_t)(IDX[ai] * 0x80); r[0xB1F5] = (uint8_t)((IDX[ai] * 0x80) >> 8);
         r[0xB1F6] = (uint8_t)(IDX[bi] * 0x80); r[0xB1F7] = (uint8_t)((IDX[bi] * 0x80) >> 8);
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
                  work[0x16], work[0x18], work[0xB1F5], work[0xB1F4], work[0xB1F7], work[0xB1F6],
                  r[0x16], r[0x18], r[0xB1F5], r[0xB1F4], r[0xB1F7], r[0xB1F6]); }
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
           r[0xAEFF + k] = (uint8_t)(PRES[pi][k] ? 0xFF : 0x00);
           r[0xAE6D + k] = TAB[ti][k];
         }
         r[0xAE92] = (uint8_t)MODE[mi];
         r[0xAECB] = (uint8_t)CNT[ci];
         r[0xAECC] = (uint8_t)TGT[gi];
         r[0xAD8E] = 0x5A; r[0xAF23] = 0x40;
         r[0xAE95] = 0x5A; r[0xAE96] = 0x5A;                       // poison the mask
         r[0x00] = 0x5A; r[0x01] = 0x5A;                           // and AD09's scratch word
         r[0x26] = (uint8_t)IDX[ii];
         r[0x2E] = (uint8_t)E2[ei]; r[0x2F] = (uint8_t)(E2[ei] >> 8);
         r[0x25] = 0x5A; r[0x28] = 0x5A; r[0x29] = 0x5A; r[0x2A] = 0x5A; r[0x2B] = 0x5A;
         r[0x32] = 0x5A; r[0x33] = 0x5A; r[0xB31E] = 0x5A;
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
                         work[0xAECC], work[0xAD8E], work[0xAE96], work[0xAE95], work[0xAF23],
                         r[0xAECC], r[0xAD8E], r[0xAE96], r[0xAE95], r[0xAF23]);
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
       r[0x25] = 0x5A; r[0xB31E] = 0x5A;               // poison the two bytes AF24/AF35 stamp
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
        r[0xAE6D + k] = (phase == 0) ? 0x5A : TAB[ti][k];        // poison, or the seeded permutation
        r[0xAEFF + k] = (uint8_t)(pi == 0 ? 0x00 : pi == 1 ? 0xFF
                                  : pi == 2 ? ((k & 1) ? 0xFF : 0x00)
                                  : (k == 5 ? 0xFF : 0x00));
      }
      for (int k = 0x0B; k < 0x30; k++) r[0xAE6D + k] = 0x5A;    // past the eleven, so an over-long
      for (int k = 0x0B; k < 0x30; k++) r[0xAEFF + k] = 0xA5;    // loop or index cannot hide
      memcpy(work, r, 0x20000);
      int cOut = -1;
      if (phase == 0) { CtBattleRedirectInitProbe(work); nInit++; }
      else {
        cOut = CtBattleRedirectProbe(work, SEAT[si]);
        nHop++;
        if (SEAT[si] == 0xFF) nPassFF++;
        else if (r[0xAEFF + SEAT[si]] == 0xFF) {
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
                 work[0xAE6D], work[0xAE6E], work[0xAE6F],
                 work[0xAEFF], work[0xAF00], work[0xAF01]);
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
       r[0xAF0A + cmb] = ROSTER[ri];
       r[0xAF12 + cmb] = HID[hi];
       r[blk + 0x03] = (uint8_t)HP[hp]; r[blk + 0x04] = (uint8_t)(HP[hp] >> 8);
       r[blk + 0x1D] = FLAG[fi];
       r[0xB03A + cmb] = FLAG[fi];
       r[0x0024] = 0x5A;                                         // poison: the living path zeroes it
       r[0xAEFF + cmb] = 0x5A;                                   // poison: the living path republishes it
       // C1/B3A0's own three bytes. $AE82 rides the FLAG index rather than costing an axis of its own:
       // the $FF row carries "already flagged", which is B3A3's `BNE ->B3B7` skip, and the other two
       // rows carry 0, so both arms of that branch are reached at every enemy seat.
       r[0xAE82 + cmb] = (uint8_t)((fi == 2) ? 0x01 : 0x00);
       r[0xAEB0 + cmb] = 0x5A; r[0xAEB2] = 0x5A;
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
       else { nDeadEnemy++; if (work[0xAEB2] == 0x5A) nSkipMark++; else nMark++; }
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
          r[0xAF0A + cmb] = ROSTER[ri];
          r[blk + 0x03] = (uint8_t)HP[hp]; r[blk + 0x04] = 0;
          r[blk + 0x1D] = 0x80; r[0xB03A + cmb] = 0x81;
          r[blk + 0x22] = LL[li];
          r[rec + 1] = REC[rc];
          r[blk + 0x39] = MAG[mg];
          r[0xAD9B] = (uint8_t)ab; r[0xAECB] = (uint8_t)cb;
          r[0xB158 + cmb] = 0x48; r[0x9F22 + cmb] = r[0x99DD + cmb] = r[0xAFAB + cmb] = 0x5A;   // poisoned outputs
          r[0xB18B] = 0x5A; r[0x0006] = r[0x0007] = 0x5A; r[0xB1FD] = 0x5A; r[0xAD89] = r[0xAD8A] = 0x5A;
          r[0xB2C7] = 0x5A; r[0xB202] = r[0xB203] = 0x5A; r[0xAECC] = 0x5A;
          for (int k = 0; k < 7; k++) r[0xAE91 + k] = 0x5A;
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

