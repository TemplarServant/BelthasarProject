// battle_victory.c - what a won fight pays: the level-up, the tech pass C1/F205, the drops, the rewards and the results message machine CD/01B3.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include "rom_tables.h"
#include "battle_ram.h"
#include "bank7f_ram.h"
#include "field_ram.h"
#include "romview.h"
#include "battle.h"
#include "battle_module.h"

// XP level-up and stat growth for one PC battle block, C1/F623 (F7B9 threshold, F871 HP/MP growth, the F633 core-stat
// recompute; battle_victory_rewards.md). All writes are block-relative ($5E2D+seat*0x80), so the battle-end
// block -> sheet writeback carries them to $2600. apply == 0 = read-only prediction (the "level up!" message);
// apply != 0 = write the block. Returns the number of levels gained.
int CtBattleLevelUp(uint8_t* mem, const uint8_t* rom, long romLen,
                    uint32_t b, int id, int xpEarned, int apply) {
  if (!mem || id < 0 || id >= 8) return 0;
  if (mem[b + 0x1D] & 0x80) return 0;                    // dead PC -> no reward/level-up (C1/F7C1 block+0x1D bit7)
  if (!rom || romLen < (long)(ROM_XP_THRESH + 100 * 2)) return 0;   // ROM growth tables required
  // the 6 grown core stats: {base offset (block+0x2F..), growth-rate index (CC/25FA), current offset (+0x0B..)}.
  // Speed (+0x0D, rate index 2) is absent: its rate is 0 for every char, so the ROM never changes it.
  static const uint8_t SG[6][3] = {
    {0x2F,0,0x0B},{0x30,1,0x0C},{0x32,3,0x0F},{0x33,4,0x10},{0x34,5,0x0E},{0x35,6,0x11} };
  int lvl  = mem[b + 0x12];
  int next = mem[b + 0x2B] | (mem[b + 0x2C] << 8);
  int earned = xpEarned, gained = 0;
  while (earned > 0 && lvl < 99) {                        // C1/F950 re-calls F623 while earned XP ($B28C) remains
    if (earned >= next) {                                 // C1/F7F5: earned >= NEXT -> level up
      earned -= next; lvl++;                              // C1/F80E earned -= NEXT ; C1/F814 level++
      next = CtRomByte(rom, 0x400000L, (long)(ROM_XP_THRESH + lvl * 2)) | (CtRomByte(rom, 0x400000L, (long)(ROM_XP_THRESH + lvl * 2 + 1)) << 8);   // C1/F83D reload NEXT
      if (apply) {
        mem[b + 0x12] = (uint8_t)lvl;                     // C1/F818 level
        int mhp = mem[b + 0x5] | (mem[b + 0x6] << 8);     // maxHP += first-matching pair gain (C1/F871), clamp 999
        for (int k = 0; k < 8; k += 2) if (CtRomByte(rom, 0x400000L, (long)(ROM_HP_GROW + id * 8 + k)) >= lvl) { mhp += CtRomByte(rom, 0x400000L, (long)(ROM_HP_GROW + id * 8 + k + 1)); break; }
        if (mhp > 999) mhp = 999; mem[b + 0x5] = (uint8_t)mhp; mem[b + 0x6] = (uint8_t)(mhp >> 8);
        int mmp = mem[b + 0x9] | (mem[b + 0xA] << 8);     // maxMP += pair gain (C1/F8C0), clamp 99
        for (int k = 0; k < 8; k += 2) if (CtRomByte(rom, 0x400000L, (long)(ROM_MP_GROW + id * 8 + k)) >= lvl) { mmp += CtRomByte(rom, 0x400000L, (long)(ROM_MP_GROW + id * 8 + k + 1)); break; }
        if (mmp > 99) mmp = 99; mem[b + 0x9] = (uint8_t)mmp; mem[b + 0xA] = (uint8_t)(mmp >> 8);
        for (int j = 0; j < 6; j++) {                     // core stat = base + rate*(level-1)/100 (C1/F633), clamp 99
          int v = mem[b + SG[j][0]] + CtRomByte(rom, 0x400000L, (long)(ROM_STAT_RATE + id * 7 + SG[j][1])) * (lvl - 1) / 100;
          mem[b + SG[j][2]] = (uint8_t)(v > 99 ? 99 : v);
        }
      }
      gained++;
      if (lvl >= 99) { next = 0; break; }                 // C1/F85F: reaching level 99 zeroes NEXT
    } else {                                              // C1/F84F: earned < NEXT -> NEXT -= earned, sequence done
      next -= earned; earned = 0;
    }
  }
  if (apply) { mem[b + 0x2B] = (uint8_t)next; mem[b + 0x2C] = (uint8_t)(next >> 8); }
  return gained;
}
// ---- C1/F205: the victory's tech pass (single techs, then the dual and triple techs), on WRAM ----
// Called from C1/F9E3 after the level-ups, with $B2DB-$B2DD = the TP earned (FD/ABF6 sums each enemy's CC/5E06;
// FD/B758 clears it at the boot). The routines and the two odd ROM readings (F45F's pass past a char's last tech;
// C1/F533 marks the seat $B1F4 the loop left): disasm/notes/battle_tech_learn.md parts 1 and 7; `ct --sweeptechpass`
// checks it. $7F01E0 is passed in (the port's $7F page is the field's); every direct-page word the ROM writes is
// written.
static uint16_t tpW(const uint8_t* s, int a) { return (uint16_t)(s[a] | (s[a + 1] << 8)); }
static void tpWs(uint8_t* s, int a, int v) { s[a] = (uint8_t)v; s[a + 1] = (uint8_t)(v >> 8); }
static uint8_t tpCC(const uint8_t* rom, int x) { return CtRomByte(rom, 0x400000L, (long)(ROM_BANK_CC + (x & 0xFFFF))); }
// C1/F45F
static void techF45F(uint8_t* s, const uint8_t* rom, uint8_t m7f) {
  int id = s[BR_TECHPASS_CHAR_ID];
  s[0x3B] = tpCC(rom, 0x276A + ((id << 1) & 0xFF));                // F460 ASL (8-bit) / LDA $CC276A,X
  int t = (s[BR_TECH_LEARN_COUNT + id] + s[0x3B]);                             // F46F LDA $2830,X / CLC / ADC $3B
  int cy = t > 0xFF;
  tpWs(s, 0x28, t & 0xFF); tpWs(s, 0x2A, 0x000B);                 // F475 TAX / STX $28 ; LDX #000B / STX $2A
  battleMul16(s, cy);                                             // F47D JSR C1/C90B
  int tid11 = tpW(s, 0x2C);
  if (tpCC(rom, 0x1BEB + tid11) & 0x80) {                         // F482 LDA $CC1BEB,X / AND #80
    int m = (1 << id) & 0xFF;                                     // F48F LDA #01 / ASL x id
    if (!(m & m7f)) return;                                       // F49A AND $7F01E0 / BNE / BRA ->F4DE
  }
  s[BR_RESULT_LINE_FLAGS] |= 0x10;                                              // F4A2
  int x = tpW(s, 0x00);
  int cd = tpW(s, BR_COMBATANT_BLOCK + 0x2D + x), pool = tpW(s, BR_TP_POOL);   // F4AF LDA $5E5A,X / CMP $B2DB
  if (cd <= pool) {                                               // BEQ / BCS
    s[BR_TECHPASS_LEARN_LATCH] = 0;                                                // F4BC
    tpWs(s, BR_COMBATANT_BLOCK + 0x2D + x, (pool - cd) & 0xFFFF);   // F4C3-F4CC
  } else tpWs(s, BR_COMBATANT_BLOCK + 0x2D + x, (cd - pool) & 0xFFFF);   // F4D1-F4D8
}
// C1/F4DF
static void techF4DF(uint8_t* s, const uint8_t* rom) {
  int p = tpW(s, 0x02);                                           // $2830 + id
  int c = s[p];
  s[0x0A] = 0x80;
  for (int a = c; a != 0; a = (a - 1) & 0xFF) s[0x0A] >>= 1;      // F4E3-F4ED
  s[(p + 7) & 0xFFFF] |= s[0x0A];                                 // F4EF LDA $0007,X / ORA $0A / STA
  s[BR_RESULT_SEAT_TECHS + tpW(s, BR_ATTACKER_BLOCK_OFS)] |= 0x08;                             // F4F9-F501
  int id = s[BR_TECHPASS_CHAR_ID];
  s[BR_LEARNED_SINGLE_TECHS + tpW(s, BR_LEARNED_TECH_CURSOR)] = (uint8_t)(s[BR_TECH_LEARN_COUNT + id] + s[0x3B]);   // F504-F511
  s[BR_LEARNED_TECH_CURSOR]++;                                                    // F514 INC $B3CC (8-bit)
  c = (s[p] + 1) & 0xFF; s[p] = (uint8_t)c;                       // F517-F51D
  if (c >= tpCC(rom, tpW(s, 0x04) + 1)) s[BR_COMBATANT_BLOCK + 2 + tpW(s, 0x00)] |= 0x10;   // F520-F52F
}
// C1/F39A
static void techF39A(uint8_t* s, const uint8_t* rom, uint8_t m7f) {
  tpWs(s, 0x30, tpW(s, BR_TP_POOL));                              // F39A LDX $B2DB / STX $30
  for (int guard = 0; guard < 64; guard++) {
    s[BR_TECHPASS_LEARN_LATCH] = 0xFF;                                             // F39F
    techF45F(s, rom, m7f);
    if (s[BR_TECHPASS_LEARN_LATCH] == 0xFF) break;                                 // F3AB -> F419
    int id = s[BR_TECHPASS_CHAR_ID];
    tpWs(s, 0x02, 0x2830 + id);                                   // F3AF-F3B8
    tpWs(s, 0x04, 0x276A + ((id << 1) & 0xFF));                   // F3BD-F3C7
    if (s[BR_COMBATANT_BLOCK + 2 + tpW(s, 0x00)] & 0x10) break;                   // F3CC-F3D3
    techF4DF(s, rom);
    tpWs(s, 0x0A, (id << 4) & 0xFFFF);                            // F3D9-F3E2 (16-bit ASL x4)
    int x = ((s[tpW(s, 0x02)] << 1) & 0xFF) + tpW(s, 0x0A);       // F3E7 LDA $0000,X / ASL (8) / ADC $0A (16)
    int th = CtRomByte(rom, 0x400000L, (long)(ROM_BANK_CC + ((0x26FA + x) & 0xFFFF))) | (CtRomByte(rom, 0x400000L, (long)(ROM_BANK_CC + ((0x26FB + x) & 0xFFFF))) << 8);   // LDA $CC26FA,X
    int b = tpW(s, 0x00), cd = tpW(s, BR_COMBATANT_BLOCK + 0x2D + b);
    if (th < cd) {                                                // F3F9 CMP $5E5A,X / BCS
      tpWs(s, 0x28, th);                                          // F3FE STA $28
      tpWs(s, BR_TP_POOL, cd);                                    // F400-F403
      tpWs(s, BR_COMBATANT_BLOCK + 0x2D + b, th);                 // F406-F408
    } else tpWs(s, BR_COMBATANT_BLOCK + 0x2D + b, (th - cd) & 0xFFFF);   // F40D-F411
  }
  tpWs(s, BR_TP_POOL, tpW(s, 0x30));                              // F419 LDX $30 / STX $B2DB
  int b = tpW(s, 0x00);
  int sum = tpW(s, BR_TP_POOL) + tpW(s, BR_COMBATANT_BLOCK + 0x16 + b);   // F421-F42A
  tpWs(s, BR_COMBATANT_BLOCK + 0x16 + b, sum & 0xFFFF);
  if (sum > 0xFFFF) s[BR_COMBATANT_BLOCK + 0x18 + b]++;                              // F42D-F431
  if (tpW(s, BR_COMBATANT_BLOCK + 0x16 + b) >= 0x967F && s[BR_COMBATANT_BLOCK + 0x18 + b] >= 0x98) {   // F43B-F44A
    s[BR_COMBATANT_BLOCK + 0x16 + b] = 0x7F; s[BR_COMBATANT_BLOCK + 0x17 + b] = 0x96; s[BR_COMBATANT_BLOCK + 0x18 + b] = 0x98;
  }
}
// C1/F2DB
static void techF2DB(uint8_t* s) {
  s[BR_TECHPASS_MEMBER_BITS] = 0; s[BR_TECHPASS_MEMBER_BITS + 1] = 0; s[BR_TECHPASS_MEMBER_BITS + 2] = 0;
  for (int i = 0; i < 3; i++) {                                   // F2E5-F32D, one arm per seat
    s[0x0A] = 0x80;
    int a = s[BR_ROSTER_ID + i];
    if (a == 0xFF) continue;
    for (; a != 0; a = (a - 1) & 0xFF) s[0x0A] >>= 1;
    s[BR_TECHPASS_MEMBER_BITS + i] = s[0x0A];
  }
  #define TPSWAP(p, q) do { if (!(s[p] < s[q])) { uint8_t t_ = s[p]; s[p] = s[q]; s[q] = t_; } } while (0)
  TPSWAP(BR_TECHPASS_MEMBER_BITS, BR_TECHPASS_MEMBER_BITS + 1); TPSWAP(BR_TECHPASS_MEMBER_BITS, BR_TECHPASS_MEMBER_BITS + 2); TPSWAP(BR_TECHPASS_MEMBER_BITS + 1, BR_TECHPASS_MEMBER_BITS + 2);   // F330-F36F (CMP / BCC: swap when >=)
  #undef TPSWAP
  s[BR_TECHPASS_COMBO_MASK] = s[BR_TECHPASS_MEMBER_BITS] | s[BR_TECHPASS_MEMBER_BITS + 1]; s[BR_TECHPASS_COMBO_MASK + 1] = s[BR_TECHPASS_MEMBER_BITS] | s[BR_TECHPASS_MEMBER_BITS + 2];
  s[BR_TECHPASS_COMBO_MASK + 2] = s[BR_TECHPASS_MEMBER_BITS + 1] | s[BR_TECHPASS_MEMBER_BITS + 2]; s[BR_TECHPASS_COMBO_MASK + 3] = s[BR_TECHPASS_MEMBER_BITS] | s[BR_TECHPASS_MEMBER_BITS + 1] | s[BR_TECHPASS_MEMBER_BITS + 2];
}
// C1/F533
static void techF533(uint8_t* s, const uint8_t* rom) {
  tpWs(s, 0x10, 0); tpWs(s, 0x12, 0);                             // F533-F537
  s[0x0C] = s[BR_TECHPASS_ROW_MASK];
  do {                                                            // F53E-F557
    int c = s[0x0C] & 0x80; s[0x0C] <<= 1;
    if (c) { s[BR_TECHPASS_MEMBER_LEVELS + tpW(s, 0x10)] = s[BR_TECH_LEARN_COUNT + tpW(s, 0x12)]; s[0x10]++; }
    s[0x12]++;
  } while (s[0x12] < 7);
  s[BR_TECHPASS_MEMBER_LEVELS + tpW(s, 0x10)] = 0xFF;                                // F559-F55D
  s[BR_TECHPASS_COMBO_BIT] = 0x80;
  for (int guard = 0; guard < 256; guard++) {                     // F565
    if (!(s[tpW(s, 0x00)] & s[BR_TECHPASS_COMBO_BIT])) {                         // F565-F56D
      tpWs(s, 0x0E, 0); tpWs(s, 0x10, 0);                         // F572-F576
      s[BR_TECHPASS_REQ_FAIL] = 0;
      int ok = 1;
      for (;;) {                                                  // F57D
        int lv = s[BR_TECHPASS_MEMBER_LEVELS + tpW(s, 0x10)];
        if (lv == 0xFF) break;
        s[0x0E] = (uint8_t)lv;
        if (lv < tpCC(rom, tpW(s, 0x04) + tpW(s, 0x10))) { s[BR_TECHPASS_REQ_FAIL] = 0xFF; ok = 0; break; }   // F593-F59D
        s[0x10]++;                                                // F5A2 INC $10
      }
      if (ok) {                                                   // F5A6
        tpWs(s, 0x28, s[BR_TECHPASS_COMBO_TECH]); tpWs(s, 0x2A, 0x000B);
        battleMul16(s, 1);                                        // (carry: F582's `CMP #FF` that ended the list: set)
        if (!(tpCC(rom, 0x1BEB + tpW(s, 0x2C)) & 0x80)) {         // F5B7-F5BD
          s[tpW(s, 0x00)] |= s[BR_TECHPASS_COMBO_BIT];                           // F5BF-F5C7
          if (s[0x10] == 2) {
            s[BR_LEARNED_DUAL_TECHS + s[BR_LEARNED_DUAL_CURSOR]] = s[BR_TECHPASS_COMBO_TECH]; s[BR_LEARNED_DUAL_CURSOR]++;       // F5D0-F5DA
            s[BR_RESULT_SEAT_TECHS + tpW(s, BR_ATTACKER_BLOCK_OFS)] |= 0x04;
          } else if (s[0x10] == 3) {
            s[BR_LEARNED_TRIPLE_TECH] = s[BR_TECHPASS_COMBO_TECH];
            s[BR_RESULT_SEAT_TECHS + tpW(s, BR_ATTACKER_BLOCK_OFS)] |= 0x02;
          }
        }
      }
    }
    s[BR_TECHPASS_COMBO_TECH]++;                                                  // F601
    tpWs(s, 0x04, (tpW(s, 0x04) + 3) & 0xFFFF);                   // F604-F60A (three 16-bit INCs)
    s[BR_TECHPASS_COMBO_BIT] >>= 1;
    s[BR_TECHPASS_COMBO_LEFT]--;
    if (s[BR_TECHPASS_COMBO_LEFT] == 0) break;                                    // F618-F61F
  }
}
// C1/F205
static void battleTechPass(uint8_t* s, const uint8_t* rom, uint8_t m7f) {
  for (int x = 0; x < 0x0A; x++) s[BR_LEARNED_DUAL_TECHS + x] = 0xFF;            // F205-F210
  s[BR_LEARNED_TRIPLE_TECH] = 0xFF; s[BR_LEARNED_DUAL_CURSOR] = 0;
  s[BR_ACTION_LOOP_COUNT] = 0;
  do {                                                            // F21C
    int k = s[BR_ACTION_LOOP_COUNT];
    if (s[BR_ROSTER_ID + k] != 0xFF) {
      tpWs(s, BR_LEARNED_TECH_CURSOR, (k << 3) & 0xFF);           // F224-F22B (8-bit ASLs, STX)
      tpWs(s, BR_ATTACKER_BLOCK_OFS, k);                                         // F231 REP / STA $B1F4
      tpWs(s, 0x00, (k << 7) & 0xFFFF);                           // F236 XBA / LSR / STA $00
      if (!(s[BR_COMBATANT_BLOCK + 2 + tpW(s, 0x00)] & 0x10)) {
        s[BR_TECHPASS_CHAR_ID] = s[BR_COMBATANT_BLOCK + tpW(s, 0x00)];                     // F245-F248
        techF39A(s, rom, m7f);
      }
    }
    s[BR_ACTION_LOOP_COUNT]++;
  } while (s[BR_ACTION_LOOP_COUNT] < 3);
  techF2DB(s);
  s[BR_ACTION_LOOP_COUNT] = 0;
  do {                                                            // F25F
    tpWs(s, 0x02, 0x2778); s[BR_TECHPASS_COMBO_ROW] = 0;
    for (;;) {                                                    // F268
      int x = tpW(s, 0x02), m = tpCC(rom, x);
      if (m == 0xFF) break;
      s[0x08] = (uint8_t)m;
      if (m == s[BR_TECHPASS_COMBO_MASK + s[BR_ACTION_LOOP_COUNT]]) {                          // F277-F27D
        if (tpCC(rom, x + 1) != 0xFF) {                           // F28D
          tpWs(s, 0x00, 0x283E + s[BR_TECHPASS_COMBO_ROW]);                      // F295-F29F
          s[BR_TECHPASS_ROW_MASK] = s[BR_TECHPASS_COMBO_MASK + s[BR_ACTION_LOOP_COUNT]];
          s[BR_TECHPASS_COMBO_TECH] = tpCC(rom, x + 1); s[BR_TECHPASS_COMBO_LEFT] = tpCC(rom, x + 2);
          tpWs(s, 0x04, tpCC(rom, x + 3) | (tpCC(rom, x + 4) << 8));
          techF533(s, rom);
        }
        break;
      }
      tpWs(s, 0x02, (x + 5) & 0xFFFF); s[BR_TECHPASS_COMBO_ROW]++;              // F27F-F286
    }
    s[BR_ACTION_LOOP_COUNT]++;
  } while (s[BR_ACTION_LOOP_COUNT] < 4);
}
void CtBattleTechPass(uint8_t* mem, const uint8_t* rom, uint8_t m7f01e0) { battleTechPass(mem, rom, m7f01e0); }
// The victory's call: the pool $B2DB-$B2DD = the TP the battle earned (FD/ABF6's per-kill sum = the port's rewTp), then
// C1/F205 (C1/F9E3, after the level-ups).
void CtBattleVictoryTechPass(uint8_t* mem, const uint8_t* rom, int tp, uint8_t m7f01e0) {
  mem[BR_TP_POOL] = (uint8_t)tp; mem[BR_TP_POOL + 1] = (uint8_t)(tp >> 8); mem[BR_TP_POOL + 2] = (uint8_t)(tp >> 16);
  battleTechPass(mem, rom, m7f01e0);
}

// Resolve the per-death drop candidates (h->dropPend[], in death order) into h->rewDrops[] (battle_drop_charm.md).
// FD/AC08: per candidate a rand(0..99) on the $26 stream (C1/FDCB = AF22), taken iff < 0x5A (90); identical ids
// deduplicated (FD/AC32). Called once at victory entry (battleBuildResults).
// Note: the port draws at victory, not at each death as the ROM does, so the draws sit elsewhere on the $26 stream.
void battleRollDrop(CtBattleHost* h, int id) {
  long rl = 0; const uint8_t* rr = CtBattleRom(&rl);
  int roll = battleRng(h->mem, rr, 99);                       // FD/AC1F-AC23 `LDA #64 / JSL C1/FDCB` -- rand(0..99)
  int took = (roll < 0x5A);                                   // FD/AC27 CMP #5A / BCS skip
  if (took) {
    int seen = 0;
    for (int di = 0; di < h->rewDropN; di++) if (h->rewDrops[di] == id) seen = 1;    // dedup (FD/AC2D-AC32)
    if (!seen && h->rewDropN < 3) h->rewDrops[h->rewDropN++] = id;
  }
  const char* tr = getenv("CT_BATTLE_TRACE");
  if (tr && *tr) fprintf(stderr, "battle-drop f%d drop%02X roll=%d(<90) took=%d dropN=%d\n", h->frames, id, roll, took, h->rewDropN);
}
static void battleResolveDrops(CtBattleHost* h) {
  long rl = 0; const uint8_t* rr = CtBattleRom(&rl);
  const char* tr = getenv("CT_BATTLE_TRACE");
  for (int k = 0; k < h->dropPendN; k++) {
    int id = h->dropPend[k];
    int roll = battleRng(h->mem, rr, 99);                     // rand(0..99) via C1/FDCB=AF22 -- one draw / eligible death
    int took = (roll < 0x5A);                                 // < 90 -> the drop lands (FD/AC27 CMP #5A / BCS skip)
    if (took) {
      int seen = 0;
      for (int di = 0; di < h->rewDropN; di++) if (h->rewDrops[di] == id) seen = 1;    // dedup (FD/AC32)
      if (!seen && h->rewDropN < 3) h->rewDrops[h->rewDropN++] = id;
    }
    if (tr && *tr) fprintf(stderr, "battle-drop k%d drop%02X roll=%d(<90) took=%d dropN=%d\n", k, id, roll, took, h->rewDropN);
  }
  h->dropPendN = 0;                                           // consumed (single-shot)
  // The guaranteed (drop == charm) half -- $B2AA[0..2], FD/AC4D: no roll, dedup within this half only
  // (FD/AC4F scans $B2AA,Y for Y=0..2; a rolled Tonic and a charm Tonic can both grant). Appended after
  // the rolled half, as the ROM's grant walk consumes the one 6-slot array in order.
  { int rolledN = h->rewDropN;
    for (int k = 0; k < h->charmPendN; k++) {
      int id = h->charmPend[k], seen = 0;
      for (int di = rolledN; di < h->rewDropN; di++) if (h->rewDrops[di] == id) seen = 1;
      if (!seen && h->rewDropN < rolledN + 3 && h->rewDropN < 6) h->rewDrops[h->rewDropN++] = id;
      if (tr && *tr) fprintf(stderr, "battle-drop charm%d drop%02X GUARANTEED dropN=%d\n", k, id, h->rewDropN);
    }
    h->charmPendN = 0; }
}

// Build the victory results line sequence from the accumulated totals (battle_results_window.md sec. V2), in the
// ROM's template order (XP -> TP -> Gold -> item(s) -> level-up(s)), skipping zero/absent lines. Called once when
// victory is entered; battleResultsTick then walks the sequence on the ROM's own cadence (CD/01B3): the lines
// auto-advance, they do not wait for A.
void battleBuildResults(CtBattleHost* h) {
  battleResolveDrops(h);                                      // battle_drop_charm.md: roll the pending drops first
  h->resultN = 0; h->resultLine = -1; h->resultPhase = -1; h->resultPhaseT = 0;
  // The tech pass, read-only: C1/F205 on a copy of the WRAM -- what this victory will learn, single, dual and triple
  // (fieldBattleFinish applies it on the real one, from the same blocks and $2830.., untouched in between). It runs
  // first because it is also what decides the TP line (below).
  long rl = 0; const uint8_t* rr = CtBattleRom(&rl);
  static uint8_t tpv[0x10000];
  memcpy(tpv, h->mem, sizeof tpv);
  if (rr) CtBattleVictoryTechPass(tpv, rr, h->rewTp, h->glb ? h->glb[B7_MAGIC_LEARNED_CHARS] : 0);
  if (h->rewXp > 0) { h->resultKind[h->resultN] = 0; h->resultVal[h->resultN] = h->rewXp; h->resultN++; }  // XP
  // The TP line is FD/AD32's: `LDA $B2AF / BIT #10 / BEQ` before the total's own test (AD39-AD41), and bit 4 has one
  // writer, C1/F4A2 -- in the tech pass's C1/F45F, past `CC/1BEB[tech*11] bit 7 -> AND $7F01E0 / BNE` for each present
  // seat's next tech. A party whose next techs are all gated ($7F01E0 = 0 before Spekkio) earns the TP and shows no
  // line.
  if (h->rewTp > 0 && (tpv[BR_RESULT_LINE_FLAGS] & 0x10)) { h->resultKind[h->resultN] = 1; h->resultVal[h->resultN] = h->rewTp; h->resultN++; }
  if (h->rewGp > 0) { h->resultKind[h->resultN] = 2; h->resultVal[h->resultN] = h->rewGp; h->resultN++; }  // Gold
  for (int d = 0; d < h->rewDropN && h->resultN < CT_BATTLE_RESULT_MAX; d++) {                             // items
    h->resultKind[h->resultN] = 3; h->resultVal[h->resultN] = h->rewDrops[d]; h->resultN++;
  }
  // The seats' lines, FD/AD8C-AE4E, seat 0 to 2 (`$AEFF,X = FF` skips a seat, FD/AD96), levels before techs: AD99 id 4
  // a level (`$B2B0,X` bit 7, `DEC $B311,X`), ADBF id 5 a tech of `$B3CE[seat*8 ..]` (`$B2B3,X` bit 3), AE05 / AE2D
  // ids 6 / 7 (bits 2 / 1, C1/F2DB's lists $B305 and $B310).
  // The predictions are read-only (apply=0): fieldBattleFinish applies the blocks from the same block+0x12 / +0x2B /
  // +0x2D and $2830 / $2837, untouched in between. glb = the $7F page for the magic-unlock gate.
  {
    for (int seat = 0; seat < 3; seat++) {
      uint8_t id = h->mem[BR_ROSTER_ID + seat];                                        // FD/AD96 `LDA $AEFF,X / CMP #FF`
      if ((id & 0x80) || id >= 8) { h->rewLevels[seat] = 0; continue; }
      int g = CtBattleLevelUp(h->mem, rr, rl, kPcBlock[seat], id, h->rewXp, 0);   // predict (apply=0) = $B311,seat
      h->rewLevels[seat] = g;
      for (int k = 0; k < g && h->resultN < CT_BATTLE_RESULT_MAX; k++) {
        h->resultKind[h->resultN] = 4; h->resultVal[h->resultN] = id; h->resultN++;
      }
      if (id >= 7) continue;
      // Message 5 (FD/ADBF, `$B2B3,X` bit 3): the seat's techs, C1/F4DF's list $B3CE[seat*8 ..] -- the tech levels
      // the pass raised ($2830[id], each entry `base + the level before it`).
      int base = rr ? CtRomByte(rr, 0x400000L, (long)((int)ROM_TECH_LEARN_RANGE + ((id << 1) & 0xFF))) : 0;
      for (int t = h->mem[BR_TECH_LEARN_COUNT + id]; t < tpv[BR_TECH_LEARN_COUNT + id] && h->resultN < CT_BATTLE_RESULT_MAX; t++) {
        h->resultKind[h->resultN] = 5; h->resultVal[h->resultN] = (id << 8) | ((base + t) & 0xFF); h->resultN++;
      }
      // Messages 6 and 7 (FD/AE05 / AE2D): the dual techs $B305[..] and the triple $B310, under the seat C1/F533 marked
      // (`$B2B3,X` bits 2 / 1 -- the last present seat, the $B1F4 its seat loop left).
      if (tpv[BR_RESULT_SEAT_TECHS + seat] & 0x04)
        for (int i = 0; i < 10 && tpv[BR_LEARNED_DUAL_TECHS + i] != 0xFF && h->resultN < CT_BATTLE_RESULT_MAX; i++) {
          h->resultKind[h->resultN] = 6; h->resultVal[h->resultN] = tpv[BR_LEARNED_DUAL_TECHS + i]; h->resultN++;
        }
      if ((tpv[BR_RESULT_SEAT_TECHS + seat] & 0x02) && h->resultN < CT_BATTLE_RESULT_MAX) {
        h->resultKind[h->resultN] = 7; h->resultVal[h->resultN] = tpv[BR_LEARNED_TRIPLE_TECH]; h->resultN++;
      }
    }
  }
  { const char* t = getenv("CT_BATTLE_TRACE");   // results-box line sequence built at victory (kinds; 5=tech-learn)
    if (t && *t && h->resultN > 0) {
      fprintf(stderr, "battle-results seq=");
      for (int i = 0; i < h->resultN; i++) fprintf(stderr, "%s%d:%X", i?",":"", h->resultKind[i], h->resultVal[i]);
      fprintf(stderr, "\n");
    } }
  if (h->resultN > 0) h->resultLine = 0;                                                                   // first line
}

// ---- Results message machine (CD/01B3; disasm/notes/battle_results_box_timing.md 1.4) ----
// A phase counter per line: build + open (CD/01D2, $CCEC = 0x10), phase 0 = 16 frames, box up (CD/020A), phase 1 = the
// dwell CD/019D[($2991>>3)&7] (CD/01EE; A only cuts it, and a held A still costs a frame), close (CD/01FD), phase 2 =
// 16 frames, box down, phase 3 = the next line's build. Real-frame paced (CD/3E75 spins on $CA20, not on $993A).
// CF/FBE5-FCE9, the module's exit after its records: the FCB5 loop (`STZ $E5` / CF/FCFB / `INC $E5` / CF/FCFB) runs
// until `$A4` reads 3 (the NMI's CF/E477 steps it), then `LDA #FF / STA $0900`, CF/FCCF-FCE4 and FCE9 `JSL CD/0006` ->
// CD/03B4.
void battleFbe5Begin(CtBattleHost* h) {
  h->mem[BR_GROUP_UPLOAD_REQ] = 0;                                             // FCB5 STZ $E5 (then the first wait)
  h->fbe5St = 1; h->handoffLeft = 1;                               // (handoffLeft: "in the exit", for the gates above)
}
// CF/FCCF-FCE4: `REP #20 / LDY #000C / TYX / LDA $CCFC1E,X / TAX / LDA $2603,X / BNE / INC $2603,X / DEY / DEY / BPL` --
// CC/FC1E = the seven sheets' offsets (0000 0050 .. 01E0): a character whose curHP word is 0 leaves the fight with 1.
void battleFbe5HpFloor(CtBattleHost* h) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  if (!rom) return;
  for (int y = 0x0C; y >= 0; y -= 2) {
    int a = 0x2603 + (CtRomByte(rom, 0x400000L, (long)(ROM_CHAR_SHEET_X80 + y)) | (CtRomByte(rom, 0x400000L, (long)(ROM_CHAR_SHEET_X80 + y + 1)) << 8));
    if (!(s[a] | (s[a + 1] << 8))) {
      s[a] = 1;                                                   // INC $2603,X (16 bits, from 0)
      if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battle-hpfloor f%d $%04X 0 -> 1 (CF/FCDF)\n", h->frames, a);
    }
  }
}
// One frame of CF/FBE5's waits, after this frame's NMI (battleUploadService). Returns 1 on the frame CF/FCCF runs.
int battleFbe5Step(CtBattleHost* h) {
  uint8_t* s = h->mem;
  switch (h->fbe5St) {
    case 1: s[BR_GROUP_UPLOAD_REQ]++; h->fbe5St = 2; return 0;                 // FCBA INC $E5 / FCBC JSR CF/FCFB
    case 2:
      if (s[BR_SCHED_GROUP] != 3) { s[BR_GROUP_UPLOAD_REQ] = 0; h->fbe5St = 1; return 0; }   // FCBF-FCC3 BNE ->FCB5: STZ $E5, wait
      // FCC9's `STA $0900` sets the X-high bit of OAM entries 0-3, so the bracket or the target hand is off screen from
      // the next NMI on (the entries' latches, shipped by battleNmiHead). MEASURED on the rule's cartridge, playthrough
      // leg 157: `$0900 = FF by CF/FCCC` on f21230 (the bracket) and f8904 (the hand), gone from the picture two later.
      s[BR_GROUP_UPLOAD_REQ] = 0; s[BR_OAM_HIGH_TABLE] = 0xFF; h->brkOn = 0; h->handVis = 0; h->fbe5St = 3; return 0;   // FCC5-FCC9, FCCC JSR CF/FCFB
    case 3: battleFbe5HpFloor(h); h->fbe5St = 0; return 1;        // FCCF-FCE4, FCE9 JSL CD/0006
  }
  return 0;
}
void CtBattleVictoryRewards(CtBattleHost* h);   // C1/83D2-83F2 (with the module's end tails, below)
// One results line's text: FD/AD17 stages the line's arguments at $0200-$0202 (ids 0-7: AD26, AD43, AD5B, AD75, ADA6,
// ADE1 / ADEC, AE14, AE37) and `JSL CD/0021` (CD/01B3) builds it. The line's kind is the ROM's id. The window's band
// request, CD/028C `$CCEC := 10 / INC $CA24`, follows CD/027F's two waits (battleResultsTick, two frames after this
// post). battle_message_window.md.
static void battleResultLinePost(CtBattleHost* h, int line) {
  uint8_t* s = h->mem;
  if (line < 0 || line >= h->resultN) return;
  int kind = h->resultKind[line]; unsigned val = (unsigned)h->resultVal[line];
  switch (kind) {
    case 0: case 2: s[FR_TEXT_ARGS] = (uint8_t)val; s[FR_TEXT_ARGS + 1] = (uint8_t)(val >> 8); s[FR_TEXT_ARGS + 2] = 0; break;
    case 1: s[FR_TEXT_ARGS] = (uint8_t)val; s[FR_TEXT_ARGS + 1] = (uint8_t)(val >> 8); s[FR_TEXT_ARGS + 2] = (uint8_t)(val >> 16); break;
    case 3: g_btMsg7F[B7_TEXT_ARGS] = (uint8_t)val; break;
    case 5: s[FR_TEXT_ARGS] = (uint8_t)(val >> 8); s[FR_TEXT_ARGS + 1] = (uint8_t)val; break;
    case 4: case 6: case 7: s[FR_TEXT_ARGS] = (uint8_t)val; break;
    default: return;
  }
  s[BR_MSG_TABLE_PTR] = 0x11; s[BR_MSG_TABLE_PTR + 1] = 0xEF; s[BR_MSG_TABLE_PTR + 2] = 0xCE;          // CD/01B6-01BE
  battleMsgPostTail(h, (uint8_t)kind);                           // CD/01D2 JSR CD/025E
  battleMsgVwfRun(h, 0x40);                                      // CD/01D5 JSR CD/027F
}
void CtBattleResultLineText(CtBattleHost* h, int line) { if (h && h->mem) battleResultLinePost(h, line); }
// CD/01C1-01CE, ahead of every line's build (the first one's as well): `PLA / TAX / LDA D1:EE99,X / CMP #FF / BEQ` and
// `LDX #0080 / JSR CD/3B71` -- the message's sound (ids 4-7: level up 89, learns / dual / triple 88), cmd 18, pan 80.
static void battleResultLineSfx(CtBattleHost* h, int line) {
  if (line < 0 || line >= h->resultN) return;
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  int id = h->resultKind[line];
  int snd = (rom && id >= 0 && rl > (long)(ROM_MSG_SND_TBL + id)) ? CtRomByte(rom, 0x400000L, (long)(ROM_MSG_SND_TBL + id)) : 0xFF;
  if (snd == 0xFF) return;
  battleSfxPost(h, 0x18, (uint8_t)snd, 0x80);                                  // CD/01CB LDX #0080 / JSR CD/3B71
  if (getenv("CT_BATTLE_TRACE"))
    fprintf(stderr, "battlesfx f%d result-line msg=%d cmd=18 id=%02X pan=80 (CD/01CB)\n", h->frames, id, snd);
}
void battleResultsTick(CtBattleHost* h, int aHeld) {
  uint8_t* s = h->mem;
  // the 3+64+7 hold -- without the 64 when C1/35A9 returned early ($2989 bit 0: no celebration)
  int hold = (s[BR_BATTLE_FLAGS] & 0x01) ? CT_BATTLE_VICTORY_CELEBRATE - CT_BATTLE_VICTORY_LADDER : CT_BATTLE_VICTORY_CELEBRATE;
  // The stager returns four frames before the box: V+3 when C1/35A9 skipped the celebration, the hold's end otherwise; the
  // box's +4 is CD/01B3's own (`$CCEC = 10` two frames after `$5DC9 = 00`, the glyphs two after that). C1/83D2-83F2 apply
  // the rewards on that frame, and a victory with no reward line opens no box: FD/AD17 returns at once and C1/83F9 runs
  // there too. tools/battle_module_tail_cmp.py compares this tail with the ROM.
  if (!h->handoffLeft && h->resultPhase < 0 && h->victoryHold >= hold - 4 && h->victoryHold < hold - 2) {
    CtBattleVictoryRewards(h);                                   // C1/83D2-83F2 (once)
    if (h->resultN <= 0 || h->resultLine < 0) { h->resultPhase = 3; h->resultPhaseT = 0;
      battleTrace(h, "victory-dismiss"); battleModuleTail(h, 0); battleFbe5Begin(h); return; }
    // CD/01B3 on that frame: CD/01D2 `JSR CD/025E` and CD/027F's render, the line's text in the strip two waits before
    // the window is asked for (below).
    if (h->victoryHold == hold - 4) {
      battleResultLineSfx(h, h->resultLine);                     // CD/01C3-01CE: the first line's sound too
      battleResultLinePost(h, h->resultLine);
    }
  }
  // The first line's dwell takes a held A from post + 19, as every later line's does (CD/01B3: the post on frame 0, the box
  // on 2, CD/020A on 3-18): the model below counts 17 frames from the box's frame to the first A test, so the first box is
  // hold - 2's (the stager returned, and the post went out, at hold - 4).
  if (h->victoryHold < hold - 2 || h->handoffLeft > 0) return;
  CtBattleVictoryRewards(h);                                     // C1/83D2-83F2, then 83F5 JSL FD/AD17 (once)
  if (h->resultN <= 0 || h->resultLine < 0) {                    // no reward line at all -> straight to the handoff
    if (h->resultPhase < 0) { h->resultPhase = 3; h->resultPhaseT = 0;
      battleTrace(h, "victory-dismiss"); battleModuleTail(h, 0); battleFbe5Begin(h); }
    return;
  }
  if (h->resultPhase < 0) { h->resultPhase = 0; h->resultPhaseT = 0;
                            s[BR_MSG_WINDOW_PRESET] = 0x10; s[BR_TILEMAP_UPLOAD_REQ]++; return; }   // CD/028C-0291: this frame the box is asked for
  // Every frame of a line from here on is a CD/3E75 wait (CD/020A; the dwell CD/01EF): `JSR CD/3E7D` then `JSL
  // C1/0012` = C1/10E3, the menu pass on `$993A`. Not on the next line's build (resultPhase 3): CD/027F's waits
  // CD/0286 / CD/0289 are `JSR CD/3E7D`, the step without the pass; a request raised there waits for CD/020D (the
  // frame after `$CCEC = 10`).
  if (h->resultPhase != 3 && s[BR_MENU_PASS_REQ]) { s[BR_MENU_PASS_REQ] = 0; s[BR_GROUP_UPLOAD_REQ] = 0; battleMenuPass(h, 0, "frozen"); }
  h->resultPhaseT++;
  switch (h->resultPhase) {
    case 0:                                                                          // 16f post-open hold
      if (h->resultPhaseT >= CT_BATTLE_RESULT_RAMP) { h->resultPhase = 1; h->resultPhaseT = 0; }
      break;
    case 1: {                                                                        // the dwell
      long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
      int idx = (s[BR_CONFIG_CURSOR_MEMORY] >> 3) & 7;                                                 // CD/01A5, Message Speed
      int dwell = (rom && rl > (long)(ROM_MSG_DWELL_TBL + idx)) ? CtRomByte(rom, 0x400000L, (long)(ROM_MSG_DWELL_TBL + idx)) : 0xA0;
      if (aHeld || h->resultPhaseT >= dwell) {
        h->resultPhase = 2; h->resultPhaseT = 0;
        s[BR_MSG_WINDOW_PRESET] = 0; s[BR_MSG_DWELL_ON] = 0; s[BR_TILEMAP_UPLOAD_REQ]++;                                    // CD/01FD-0203: the window down
        if (getenv("CT_BATTLE_TRACE"))
          fprintf(stderr, "results f%d line%d dwell ends (%s)\n", h->frames, h->resultLine, aHeld ? "A held" : "timeout");
      }
      break; }
    case 2:                                                                          // 16f post-close hold
      if (h->resultPhaseT >= CT_BATTLE_RESULT_RAMP) {
        h->resultPhaseT = 0;
        if (h->resultLine < h->resultN - 1) {                                        // another line: build it
          h->resultPhase = 3;
          // CD/0209 RTL -> FD/AD17's next `JSL CD/0021` -> CD/01B3, in the frame CD/020A's 16th wait returned: the
          // line's sound goes out first (CD/01C3-01CE), ahead of CD/025E's build and CD/027F's open: 16 frames after the
          // previous line's `STZ $CCEC`.
          battleResultLineSfx(h, h->resultLine + 1);                                 // CD/01C3-01CE
          battleResultLinePost(h, h->resultLine + 1);                                // CD/01D2 JSR CD/025E, CD/027F's render
        }
        else { h->resultPhase = 3;                                                    // the last line: hand off
               battleTrace(h, "victory-dismiss"); battleModuleTail(h, 0); battleFbe5Begin(h); }   // FD/AD17 returns: C1/83F9
      }
      break;
    default:                                                                         // the next line's build
      if (h->resultPhaseT >= CT_BATTLE_RESULT_BUILD) {
        h->resultLine++; h->resultPhase = 0; h->resultPhaseT = 0; battleTrace(h, "results-advance");
        s[BR_MSG_WINDOW_PRESET] = 0x10; s[BR_TILEMAP_UPLOAD_REQ]++;                                              // CD/028C-0291, after CD/027F's two waits
      }
      break;
  }
}

// C1/F908: the record's XP +$13 (three bytes) += the 16-bit award, then the cap: +$15 >= $98 -> +$15 = $98, and with
// it the low word >= $9680 -> $967F (9,999,999 at most).
static void battleXpAddF908(uint8_t* s, uint32_t b, int add) {
  int lo = (s[b + 0x13] | (s[b + 0x14] << 8)) + (add & 0xFFFF);  // F90A-F911 (16-bit)
  s[b + 0x13] = (uint8_t)lo; s[b + 0x14] = (uint8_t)(lo >> 8);
  if (lo > 0xFFFF) s[b + 0x15]++;                                 // F914-F918
  if (s[b + 0x15] >= 0x98) {                                      // F91E-F923
    s[b + 0x15] = 0x98;
    if ((s[b + 0x13] | (s[b + 0x14] << 8)) >= 0x9680) { s[b + 0x13] = 0x7F; s[b + 0x14] = 0x96; }   // F92A-F937
  }
}
// C1/F9EB, after the tech pass (C1/F9E6): each recruited character ($29AF, bit 7 = character 0) who is not in the fight
// (`$B1BE,X` bit 7) gets three quarters of the award on the sheet itself -- `$B28C * 15` (C1/C90B) `/ 20` (C1/C92A),
// the quotient's low word -- through C1/F908 and ONE C1/F623 step (the seats re-call it while `$B28C` lasts; here a
// level-up drops what is left over, as the ROM does).
static void battleReserveRewardsF9EB(CtBattleHost* h, const uint8_t* rr, long rl) {
  uint8_t* s = h->mem;
  uint8_t m = s[BR_RECRUITED_CHARS_MASK];                                          // F9F8-F9FB $AE79
  for (int id = 0; id < 7; id++, m = (uint8_t)(m << 1)) {         // FA51-FA5E
    if (!(m & 0x80) || !(s[BR_CHAR_SEAT + id] & 0x80)) continue;        // F9FE-FA08
    uint32_t b = 0x2600 + (uint32_t)id * 0x50;                    // FA0A-FA1C (C1/C90B: id * $50)
    s[0x28] = (uint8_t)h->rewXp; s[0x29] = (uint8_t)(h->rewXp >> 8); s[0x2A] = 0x0F; s[0x2B] = 0;   // FA22-FA2B
    battleMul16(s, 0);                                            // FA2D
    s[0x28] = s[0x2C]; s[0x29] = s[0x2D]; s[0x2A] = 0x14; s[0x2B] = 0;   // FA30-FA37
    battleDiv32(s, 0);                                            // FA39
    int xp = s[0x2C] | (s[0x2D] << 8);                            // FA3C-FA3E $B28C
    battleXpAddF908(s, b, xp);                                    // FA44
    if (rr && xp) {                                               // FA47 JSR C1/F623 -- one step
      int next = s[b + 0x2B] | (s[b + 0x2C] << 8);
      CtBattleLevelUp(s, rr, rl, b, id, xp >= next ? next : xp, 1);
    }
  }
}
void CtBattleVictoryRewards(CtBattleHost* h) {      // C1/83D2-83F2
  uint8_t* s = h->mem;
  if (h->rewardsApplied) return;
  h->rewardsApplied = 1;
  battleMaxHpRestore(s);                             // C1/83BB-83CF, before the rewards' level-ups
  // ---- Victory rewards (battle_results_window.md P3.3, sec. S3; ROM C1/F950) ----
  // Applies the accumulated per-kill rewards (h->rewXp/Tp/Gp/Drops, from CC/5E00) to each surviving PC block, the
  // gold ($2C53) and the inventory ($2400/$2500) before the block -> sheet writeback, so the block's XP (+0x13) and
  // TP-to-next (+0x2D) reach the sheet (P3.4). Every survivor gets the full total. Level-up (C1/F623) and tech-learn
  // (C1/F205) also apply to the block and the persistent globals.
  int techLearned[3][8], techLearnedN[3] = {0,0,0};   // battle_tech_learn.md: learned tech ids per seat (for the trace)
  // A flee leaves $7F01EC = 0 as a victory does (C1/81F8), but its chain C1/8212-821E never calls the reward routine
  // (endReason 3, battleFleeStageTick). A demo battle (C1/83D2, $2989 bit 5) takes no reward, and $2880 != 0 (C1/83D9)
  // skips the items, gold, XP, TP and techs. No gate on the rewards themselves: C1/83E0-83F2 (`JSL FD/B201 / ... / JSR
  // C1/F93E`) runs whatever they are, so a fight with no reward still makes its tech pass. battle_module_tail.md.
  if (h->glb[B7_BATTLE_OUTCOME] == 0 && h->endReason != 3 && !(s[BR_BATTLE_FLAGS] & 0x20) && s[BR_REWARDS_OFF] == 0) {
    long rl = 0; const uint8_t* rr = CtBattleRom(&rl);   // ROM growth tables for the level-up (CC bank)
    for (int seat = 0; seat < 3; seat++) {
      // C1/F945 / F97B / F9B1 `LDA $AEFF,seat / BMI`: the seated characters only -- an empty seat, or one C1/FB06 left
      // out of the fight ($A09B), takes no XP (and, being in $B1BE, no reserve share either).
      uint8_t id = s[BR_ROSTER_ID + seat];
      if ((id & 0x80) || id >= 8) continue;
      uint32_t b = 0x5E2D + (uint32_t)seat * 0x80;
      if (s[b + 0x1D] & 0x80) continue;                // a dead PC gets no reward (block+0x1D bit 7, P3.3)
      battleXpAddF908(s, b, h->rewXp);                 // XP block+0x13 (3B) += total (C1/F908)
      // XP level-up and stat growth on the block (battle_victory_rewards.md; C1/F623 -> F7B9/F871/F633), here so the
      // writeback carries the new level and stats to $2600. Reads CC/2632 (thresholds), CC/258A HP, CC/25C2 MP and
      // CC/25FA stat rates; a no-op while earned XP < NEXT.
      CtBattleLevelUp(s, rr, rl, b, id, h->rewXp, 1);
    }
    // C1/F9E3 `JSR C1/F205`, after the level-ups: the tech pass for every present seat at once ($AEFF), dual and triple
    // techs included (battleTechPass, --sweeptechpass). The trace lists the tech levels it raised (C1/F4DF's
    // `base + the level before`).
    { uint8_t lc0[7]; memcpy(lc0, s + BR_TECH_LEARN_COUNT, 7);
      const uint8_t* g7f = h->glb;
      if (rr) CtBattleVictoryTechPass(s, rr, h->rewTp, g7f ? g7f[B7_MAGIC_LEARNED_CHARS] : 0);
      for (int seat = 0; seat < 3; seat++) {
        uint8_t id = s[BR_PARTY_CHAR_ID + seat];
        if (id >= 7) continue;
        int base = rr ? CtRomByte(rr, 0x400000L, (long)((int)ROM_TECH_LEARN_RANGE + ((id << 1) & 0xFF))) : 0;
        for (int t = lc0[id]; t < s[BR_TECH_LEARN_COUNT + id] && techLearnedN[seat] < 8; t++)
          techLearned[seat][techLearnedN[seat]++] = base + t;
      } }
    battleReserveRewardsF9EB(h, rr, rl);                                       // C1/F9E6 JSR C1/F9EB
    uint32_t g = s[BR_GOLD] | (s[BR_GOLD + 1]<<8) | ((uint32_t)s[BR_GOLD + 2]<<16);       // gold $2C53 (24-bit) += total (C1:D0B6)
    g += (uint32_t)h->rewGp; if ((g >> 16) > 0x98) g = 0x98FFFFu;              //   clamp $2C55 <= 0x98
    s[BR_GOLD]=(uint8_t)g; s[BR_GOLD + 1]=(uint8_t)(g>>8); s[BR_GOLD + 2]=(uint8_t)(g>>16);
    { const char* t = getenv("CT_BATTLE_TRACE");                 // reward-apply evidence (gold/XP/TP/items)
      if (t && *t) {
        uint32_t gold = s[BR_GOLD] | (s[BR_GOLD + 1]<<8) | ((uint32_t)s[BR_GOLD + 2]<<16);
        fprintf(stderr, "battle-reward xp=%d tp=%d gold+%d(now %u) drops=%d", h->rewXp, h->rewTp, h->rewGp, gold, h->rewDropN);
        for (int d = 0; d < h->rewDropN; d++) fprintf(stderr, " item%02X", h->rewDrops[d]);
        for (int seat = 0; seat < 3; seat++) { uint8_t id = s[BR_PARTY_CHAR_ID+seat]; if (id==0xFF||id>=8) continue;
          uint32_t sb = 0x5E2D + (uint32_t)seat*0x80;
          fprintf(stderr, " pc%d(xp=%u tpnext=%u)", seat,
                  (unsigned)(s[sb+0x13]|(s[sb+0x14]<<8)|((uint32_t)s[sb+0x15]<<16)), (unsigned)(s[sb+0x2D]|(s[sb+0x2E]<<8)));
        }
        fprintf(stderr, "\n");
      } }
    { const char* t = getenv("CT_BATTLE_TRACE");                 // battle_victory_rewards.md: level-up evidence
      if (t && *t && (h->rewLevels[0] || h->rewLevels[1] || h->rewLevels[2])) {   // only when a PC actually leveled
        fprintf(stderr, "battle-levelup");
        for (int seat = 0; seat < 3; seat++) { uint8_t id = s[BR_PARTY_CHAR_ID+seat]; if (id==0xFF||id>=8) continue;
          uint32_t sb = 0x5E2D + (uint32_t)seat*0x80;                              // post-apply block
          fprintf(stderr, " pc%d(g=%d L=%d hp=%d mp=%d next=%d st=%02X%02X%02X%02X%02X%02X%02X)", seat,
                  h->rewLevels[seat], s[sb+0x12], s[sb+0x5]|(s[sb+0x6]<<8), s[sb+0x9]|(s[sb+0xA]<<8),
                  s[sb+0x2B]|(s[sb+0x2C]<<8),
                  s[sb+0x0B],s[sb+0x0C],s[sb+0x0D],s[sb+0x0E],s[sb+0x0F],s[sb+0x10],s[sb+0x11]);
        }
        fprintf(stderr, "\n");
      } }
    { const char* t = getenv("CT_BATTLE_TRACE");                 // battle_tech_learn.md: tech-learn evidence
      if (t && *t && (techLearnedN[0] || techLearnedN[1] || techLearnedN[2])) {   // only when a PC learned a tech
        // Replays the battle tech-list staging scan (battleTechBuildList: `bits & (0x80>>k)`, tid = C2/BD40[cid]+k) on
        // the post-learn $2837+cid, so `list` is what the next battle's Tech submenu stages. Uses the raw seed (no
        // menu FF/F850 in-progress add).
        long ml = 0; const uint8_t* mr = CtBattleRom(&ml);
        fprintf(stderr, "battle-techlearn");
        for (int seat = 0; seat < 3; seat++) { uint8_t id = s[BR_PARTY_CHAR_ID+seat]; if (id==0xFF||id>=8) continue;
          uint32_t sb = 0x5E2D + (uint32_t)seat*0x80;                              // post-apply
          fprintf(stderr, " pc%d(n=%d bits=%02X lc=%d next=%d tid=", seat,
                  techLearnedN[seat], s[BR_TECH_LEARNED_BITS+id], s[BR_TECH_LEARN_COUNT+id], s[sb+0x2D]|(s[sb+0x2E]<<8));
          for (int k=0;k<techLearnedN[seat];k++) fprintf(stderr, "%s%02X", k?",":"", techLearned[seat][k]);
          int bits = s[BR_TECH_LEARNED_BITS+id], start = mr?CtRomByte(mr, 0x400000L, (long)((int)ROM_TECH_RANGE_TBL+id)):0, endr = mr?CtRomByte(mr, 0x400000L, (long)((int)ROM_TECH_RANGE_TBL+id+1)):0, first=1;
          fprintf(stderr, " list=");
          for (int k=0; mr && (start+k)<endr && k<8; k++) if (bits & (0x80>>k)) {   // == battleTechBuildList scan
            fprintf(stderr, "%s%02X", first?"":",", start+k); first=0; }
          fprintf(stderr, ")"); }
        fprintf(stderr, "\n");
      } }
  }
}
