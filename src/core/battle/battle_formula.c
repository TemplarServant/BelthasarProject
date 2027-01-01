// battle_formula.c - the enemy battlefield movement (the mode machine C1/3714 and its classes).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include "rom_tables.h"
#include "ai_ops.h"
#include "battle_ram.h"
#include "bank7f_ram.h"
#include "romview.h"
#include "battle.h"
#include "battle_module.h"

// C1/C92A, 32-step restoring divide, $28 (with $2E above it) / $2A -> quotient $2C, remainder $32.
// Note: $2E is not cleared (in C1/DC64 it holds the multiply's high half). A zero dividend or divisor returns with
// $2C = 0. `PHP` / `PLP` restore the caller's carry, so the divide leaks no flag.
void battleDiv32(uint8_t* s, int c) {
  int a28 = s[0x28] | (s[0x29] << 8);
  int a2A = s[0x2A] | (s[0x2B] << 8);
  int a2E = s[0x2E] | (s[0x2F] << 8);                         // carried in, not cleared
  int a2C = 0, a32 = 0;                                       // C92D / C92F
  s[0x2C] = 0; s[0x2D] = 0; s[0x32] = 0; s[0x33] = 0;
  if (a28 == 0 || a2A == 0) return;                           // C931 / C935 -> C957
  for (int i = 0; i < 32; i++) {                              // C939 LDX #0020
    { int b = (a28 >> 15) & 1; a28 = ((a28 << 1) | c) & 0xFFFF; c = b; }   // C93C ROL $28
    { int b = (a2E >> 15) & 1; a2E = ((a2E << 1) | c) & 0xFFFF; c = b; }   // C93E ROL $2E
    { int b = (a32 >> 15) & 1; a32 = ((a32 << 1) | c) & 0xFFFF; c = b; }   // C940 ROL $32
    int diff = a32 - a2A;                                     // C942 SEC / LDA $32 / SBC $2A
    a32 = diff & 0xFFFF; c = (diff >= 0) ? 1 : 0;             // carry SET = no borrow
    if (!c) { a32 = (a32 + a2A) & 0xFFFF; c = 0; }            // C94B restore / C951 CLC
    { int b = (a2C >> 15) & 1; a2C = ((a2C << 1) | c) & 0xFFFF; c = b; }   // C952 ROL $2C
  }
  s[0x28] = (uint8_t)a28; s[0x29] = (uint8_t)(a28 >> 8);
  s[0x2C] = (uint8_t)a2C; s[0x2D] = (uint8_t)(a2C >> 8);
  s[0x2E] = (uint8_t)a2E; s[0x2F] = (uint8_t)(a2E >> 8);
  s[0x32] = (uint8_t)a32; s[0x33] = (uint8_t)(a32 >> 8);
}
int CtBattleMul16Probe(uint8_t* mem, int carryIn) { return battleMul16(mem, carryIn); }
void CtBattleDiv32Probe(uint8_t* mem, int carryIn) { battleDiv32(mem, carryIn); }
int CtBattleRngBaseProbe(uint8_t* mem, const uint8_t* rom, int maxv, int base) {
  return battleRngBase(mem, rom, maxv, base);
}

// C1/DC64 with the ROM's interface: hit in $16, evade in $18; returns the verdict in $16, the roll in $18 and zero in
// $AE4F. The carry DC64's compare leaves is what C1/C90B's first `ROR $2A` shifts in.
// Note: $17 keeps the quotient's high byte (DC8E's store is 16-bit, the verdict 8-bit); `--sweephitroll` compares it.
// The divide never sees a zero divisor here: evade 0 always takes the clamp. Trace: disasm/notes/battle_miss_evade.md.
static int battleHitCore(uint8_t* s, const uint8_t* rom, int* pctOut, int* rollOut) {
  int hit = s[0x16], evade = s[0x18];
  int c = (hit >= evade) ? 1 : 0;                            // DC66 CMP $18 leaves this carry
  if (c) {                                                   // DC68 BCC ->DC72 (taken when hit < evade)
    hit = 0x63; s[0x16] = 0x63;                              // DC6A / DC6C
    evade = 0x64; s[0x18] = 0x64;                            // DC6E / DC70
  }
  s[0x28] = (uint8_t)hit; s[0x29] = 0x00;                    // DC72-DC76 STX $28 (16-bit)
  s[0x2A] = 0x64; s[0x2B] = 0x00;                            // DC78 LDX #0064 / DC7B STX $2A
  c = battleMul16(s, c);                                     // DC7D JSR C1/C90B -- the carry rides in
  s[0x28] = s[0x2C]; s[0x29] = s[0x2D];                      // DC80 LDX $2C / DC82 STX $28
  s[0x2A] = (uint8_t)evade; s[0x2B] = 0x00;                  // DC84 LDA $18 / TAX / DC87 STX $2A
  battleDiv32(s, c);                                         // DC89 JSR C1/C92A
  s[0x16] = s[0x2C]; s[0x17] = s[0x2D];                      // DC8C LDX $2C / DC8E STX $16 (16-bit)
  int pct = s[0x16];
  int roll = battleRng(s, rom, 99);                          // DC92 LDA #64 / DC94 JSR C1/AF22
  s[0x18] = (uint8_t)roll;                                   // DC97 STA $18
  int hitv = (pct >= roll) ? 1 : 0;                          // DC99 LDA $16 / CMP $18 / DC9D BCC = MISS
  s[0x16] = (uint8_t)hitv;                                   // DC9F LDA #01 / STA $16  |  DCA5 TDC / STA $16
  s[0xAE4F] = 0;                                             // DCA8 TDC / DCA9 STA $AE4F
  if (pctOut) *pctOut = pct;
  if (rollOut) *rollOut = roll;
  return hitv;
}
int CtBattleHitCoreProbe(uint8_t* mem, const uint8_t* rom, int* pct, int* roll) {
  return battleHitCore(mem, rom, pct, roll);                 // the sweep's entry point
}
// C1/E9A8 / C1/E9C5, the staged block bases: `$2A = index, $28 = 80, JSR C1/C90B`, the product in $B1F4 (attacker) /
// $B1F6 (target), so `$5E2D + base` is battleBlock(idx). This helper takes the index the caller has; E9B8's own
// lookup of the target in `$AD8E[$AD8D - 1]` is battleSelTargetE9B8 (below). disasm/notes/battle_miss_evade.md.
static void battleStageBase(uint8_t* s, int idx, int dst) {
  s[0x2A] = (uint8_t)(idx & 0xFF); s[0x2B] = (uint8_t)((idx >> 8) & 0xFF);  // E9A8 STX $2A
  s[0x28] = 0x80; s[0x29] = 0x00;                                          // E9AA LDA #80 / TAX / STX $28
  battleMul16(s, 0);                                                       // E9AF JSR C1/C90B
  s[dst] = s[0x2C]; s[dst + 1] = s[0x2D];                                  // E9B2 LDX $2C / E9B4 STX
}
// C1/D174 -- fetch the two stats the to-hit roll compares, through the staged bases: $16 = $5E2D[$AEE9 + $B1F4],
// $18 = $5E2D[$AEEA + $B1F6], both zeroed 16-bit first. A zero offset reads the block's +0 like any other.
static void battleStatFetch(uint8_t* s) {
  s[0x16] = 0; s[0x17] = 0; s[0x18] = 0; s[0x19] = 0;          // D176 STX $16 / D178 STX $18
  int b4 = s[BR_ATTACKER_BLOCK_OFS] | (s[BR_ATTACKER_BLOCK_OFS + 1] << 8);
  int b6 = s[BR_TARGET_BLOCK_OFS] | (s[BR_TARGET_BLOCK_OFS + 1] << 8);
  s[0x16] = s[(BR_COMBATANT_BLOCK + s[BR_ATTACK_HEADER + 3] + b4) & 0xFFFF];             // D17A-D18A
  s[0x18] = s[(BR_COMBATANT_BLOCK + s[BR_ATTACK_HEADER + 4] + b6) & 0xFFFF];             // D18D-D19D
}
// C1/DE9E and C1/DEF0 -- the status terms of the physical hit roll, between C1/D174 and C1/DC64, on $16 (hit) and $18
// (evade). Each `x * n / 20 + 1` is C1/C90B then C1/C92A by 0x14, the divide entered with the multiply's carry.
// Full case list: disasm/notes/battle_miss_evade.md, "The status terms of the hit roll".
static int battleHitScale(uint8_t* s, int v, int n) {
  s[0x28] = (uint8_t)v; s[0x29] = 0; s[0x2A] = (uint8_t)n; s[0x2B] = 0;
  int c = battleMul16(s, 0);                                       // JSR C1/C90B
  s[0x28] = s[0x2C]; s[0x29] = s[0x2D]; s[0x2A] = 0x14; s[0x2B] = 0;
  battleDiv32(s, c);                                               // JSR C1/C92A
  return ((s[0x2C] | (s[0x2D] << 8)) + 1) & 0xFFFF;                // LDX $2C / INX
}
static void battleHitModsDE9E(uint8_t* s) {
  int ab = s[BR_ATTACKER_BLOCK_OFS] | (s[BR_ATTACKER_BLOCK_OFS + 1] << 8);
  uint8_t st = s[(BR_COMBATANT_STATUS + 1 + ab) & 0xFFFF];                          // DE9E-DEA1
  if (st & 0x05) { int v = battleHitScale(s, s[0x16], 5); s[0x16] = (uint8_t)v; s[0x17] = (uint8_t)(v >> 8); }   // DEA4-DEC7
  else if (st & 0x40) { int v = battleHitScale(s, s[0x16], 0x0F); s[0x16] = (uint8_t)v; s[0x17] = (uint8_t)(v >> 8); }   // DEC9-DEED
}
static void battleEvadeModsDEF0(uint8_t* s) {
  int tb = s[BR_TARGET_BLOCK_OFS] | (s[BR_TARGET_BLOCK_OFS + 1] << 8), ab = s[BR_ATTACKER_BLOCK_OFS] | (s[BR_ATTACKER_BLOCK_OFS + 1] << 8);
  uint8_t buff = s[(BR_COMBATANT_STATUS + 3 + tb) & 0xFFFF] | s[(BR_COMBATANT_STATUS + 8 + tb) & 0xFFFF];   // DEF0-DEF6
  if (buff & 0x40) {                                               // DEF9-DF1B
    s[0x28] = s[0x18]; s[0x29] = s[0x19]; s[0x2A] = 5; s[0x2B] = 0;
    battleMul16(s, 0);
    int v = (s[0x2C] | (s[0x2D] << 8)) >> 1; if (v >= 0xFF) v = 0xFF;
    s[0x18] = (uint8_t)v; s[0x19] = (uint8_t)(v >> 8);
  } else if (buff & 0x01) {                                        // DF1E-DF32
    s[0x28] = s[0x18]; s[0x29] = s[0x19]; s[0x2A] = 2; s[0x2B] = 0;
    battleMul16(s, 0);
    s[0x18] = s[0x2C]; s[0x19] = s[0x2D];
  } else {
    uint8_t st = s[(BR_COMBATANT_STATUS + 1 + tb) & 0xFFFF];                        // DF35-DF3B (and `STA $0E`)
    s[0x0E] = st;
    int v = -1;
    if (st & 0x82) v = battleHitScale(s, s[0x18], 4);              // DF3D-DF60
    else if (st & 0x05) v = battleHitScale(s, s[0x18], 0x0A);      // DF62-DF87
    else {
      if (st & 0x20) { v = battleHitScale(s, s[0x18], 0x0F); s[0x18] = (uint8_t)v; s[0x19] = (uint8_t)(v >> 8); v = -1; }   // DF89-DFAC
      if (st & 0x40) v = battleHitScale(s, s[0x18], 0x0A);         // DFAE-DFD1
    }
    if (v >= 0) { s[0x18] = (uint8_t)v; s[0x19] = (uint8_t)(v >> 8); }
  }
  int al = s[(BR_COMBATANT_LEVEL + ab) & 0xFFFF], tl = s[(BR_COMBATANT_LEVEL + tb) & 0xFFFF];   // DFD3-DFDC
  if (al >= tl) {                                                  // DFDF BCC ->E005
    s[0x28] = (uint8_t)(al - tl); s[0x29] = 0; s[0x2A] = 0x14; s[0x2B] = 0;   // DFE1-DFEB (SEC / SBC: carry set)
    battleDiv32(s, 1);                                             // DFED JSR C1/C92A
    s[0x28] = s[0x2C]; s[0x29] = s[0x2D];                          // DFF0-DFF2 ($2A still 14)
    battleDiv32(s, 1);                                             // DFF4-DFF7 LDX #0002 (unused) / JSR C1/C92A (PLP: carry set)
    if (s[0x2C] + s[0x18] > 0xFF) s[0x18] = 0xFF;                  // DFFA-E003: only a carry stores (FF)
  }
}
void CtBattleStageBaseProbe(uint8_t* mem, int idx, int which) {
  battleStageBase(mem, idx, which ? 0xB1F6 : 0xB1F4);          // the sweep's entry point
}
void CtBattleStatFetchProbe(uint8_t* mem) { battleStatFetch(mem); }
void CtBattleRedirectInitProbe(uint8_t* mem) { battleRedirectInit(mem); }
int CtBattleRedirectProbe(const uint8_t* mem, int seat) { return battleTargetRedirect(mem, seat); }
int CtBattleRevalidateProbe(uint8_t* mem, const uint8_t* rom) {
  return battleTargetRevalidate(mem, rom);
}

static int battleRollHit(CtBattleHost* h, int atk, int tgt) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  // C1/D174 takes both stat offsets from the staged header ($AEE9 / $AEEA), not from literals.
  int hoff = s[BR_ATTACK_HEADER + 3], eoff = s[BR_ATTACK_HEADER + 4];
  int hit = s[battleBlock(atk) + hoff], evade = s[battleBlock(tgt) + eoff];   // for the trace only
  // C1/E9A8 and C1/E9C5 stage the block bases, C1/D174 fetches the stats through them, the status terms scale them,
  // and C1/DC64 rolls, all on the ROM's own words.
  battleStageBase(s, atk, 0xB1F4);                              // C1/E9A3 -> E9A8
  battleStageBase(s, tgt, 0xB1F6);                              // C1/E9B8 -> E9C5 (see the note above)
  battleStatFetch(s);                                           // C1/D174
  battleHitModsDE9E(s);                                         // C1/D310 JSR C1/DE9E: the attacker's blind / chaos / poison
  battleEvadeModsDEF0(s);                                       // C1/D313 JSR C1/DEF0: the target's buffs and ailments, levels
  (void)hit; (void)evade;
  int hitPct = 0, roll = 0;
  int hitv = battleHitCore(s, rom, &hitPct, &roll);
  if (getenv("CT_BATTLE_TRACE"))
    fprintf(stderr, "hitroll f%d atk=%d tgt=%d AE4D=%02X hoff=%02X eoff=%02X hit=%d ev=%d pct=%d roll=%d -> %s\n",
            h->frames, atk, tgt, s[BR_ATTACKER_HDR_FLAGS], hoff, eoff, hit, evade, hitPct, roll, hitv ? "HIT" : "MISS");
  return hitv;
}

// C1/D63F's verdict for the command being staged (battleTargetRevalidate: 1 published, 0 skipped, -1 no enemy left).
static int g_btRevalid;

// ---- The 12-byte attack header ($AEE6..$AEF1) and the $AE4D it feeds ----
// Two stagers, a plain 12-byte copy: C1/D5EF from CC/213F (the PC record), C1/D945 from CC/89C6 (the enemy record).
// C1/EB0E mirrors +7 into $AE4D and the PC path ORs in $B2CA (C1/D629). Bytes used here: +3 the attacker stat offset
// (hit), +4 the target stat offset (evade), +7 the executor flag, +9 the attack power. battle_status_pipeline.md.
static void battleStageAtkHeader(CtBattleHost* h, int atk) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  if (!rom) return;
  unsigned tbl, idx;
  if (battleIsPc(atk)) {
    // C1/D523 on the PC's action CC/2583[charId] (techs 75-7B): the header CC/213F[record+5] (D5C0-D5FB), $B2CC =
    // record+8 (D612-D623), C1/EB0E and `$AE4D |= $B2CA` (D626-D62F), $B18E-$B191 (D691-D6AB).
    // battle_status_pipeline.md, "Source notes".
    tbl = ROM_PC_ATK_REC;
    idx = (unsigned)battlePcAtkRecord(s, rom, atk, NULL, NULL);
    int cid = s[BR_ROSTER_ID + atk];
    memset(s + BR_DELTA_SLOT_VALUE, 0, 0x84);                                // D523 JSL FD/ACFD
    s[BR_MULTI_HIT_SUM] = 0; s[BR_MULTI_HIT_SUM + 1] = 0; s[BR_STEAL_MARKER] = 0;                // D527-D52C
    if (cid < 8) {
      unsigned act = CtRomByte(rom, 0x400000L, (long)(ROM_PC_ACTION_SEL + cid)), rec = ROM_PC_ACT_REC + act * 11u;
      s[BR_ACTION_REC_INDEX] = (uint8_t)act;
      s[BR_ACTION_REC_OFS] = (uint8_t)(act * 11); s[BR_ACTION_REC_OFS + 1] = (uint8_t)((act * 11) >> 8);
      s[BR_EFFECT_INDEX] = 0; s[BR_EFFECT_INDEX_TWIN] = 0; s[BR_ACTION_HDR_OR] = 0; s[BR_POPUP_SET] = 0;
      if (CtRomByte(rom, 0x400000L, (long)(rec + 1)) & 0x40) s[BR_ACTION_HDR_OR] |= 0x20;
      if (CtRomByte(rom, 0x400000L, (long)(rec + 1)) & 0x20) s[BR_ACTION_HDR_OR] |= 0x10;
      s[BR_EFFECT_REC_ID] = (uint8_t)idx;
      s[BR_EXTRA_EFFECT_SEL] = CtRomByte(rom, 0x400000L, (long)(rec + 8));
      s[BR_HIT_BY_STAGE] = (uint8_t)(CtRomByte(rom, 0x400000L, (long)(rec + 2)) | atk); s[BR_HIT_BY_STAGE + 1] = (uint8_t)act; s[BR_HIT_BY_STAGE + 2] = CtRomByte(rom, 0x400000L, (long)(rec + 3)); s[BR_HIT_BY_STAGE + 3] = 0;
    }
  } else {
    // C1/8E03-8E15: `STA $AE4D / STA $AE4E` with A = 0, then `LDA $AEE3 / CMP #02`: 2 -> C1/D7C4 (CC/6FCA -> CC/7AC9,
    // an enemy tech), else C1/D8D1 (CC/88CA -> CC/89C6): the same routine over their own tables. Not ported: a second
    // id (a second effect); CT_BATTLE_TRACE reports one. battle_status_pipeline.md S7.2 and "Source notes".
    s[BR_ATTACKER_HDR_FLAGS] = 0; s[BR_ATTACKER_HDR_BYTE8] = 0;
    memset(s + BR_DELTA_SLOT_VALUE, 0, 0x84);                                           // D7C4 / D8D1 JSL FD/ACFD
    s[BR_MULTI_HIT_SUM] = 0; s[BR_MULTI_HIT_SUM + 1] = 0;                                          // D7C8-D7CA
    int ab = battleBlock(atk);
    int cls2 = (s[BR_ENEMY_TURN_OP] == AIT_TECH);
    unsigned act = cls2 ? s[BR_ENEMY_TURN_P1] : ((s[BR_ENEMY_TURN_P1] == 1) ? s[ab + 0x1B] : 0);
    unsigned actBase = cls2 ? ROM_CLS2_ACT_REC : ROM_ENEMY_ACT_REC;
    unsigned rec = actBase + act * 11;
    tbl = cls2 ? ROM_CLS2_ATK_REC : ROM_ENEMY_ATK_REC;
    s[BR_ACTION_REC_INDEX] = (uint8_t)act;
    s[BR_ACTION_REC_OFS] = (uint8_t)(act * 11); s[BR_ACTION_REC_OFS + 1] = (uint8_t)((act * 11) >> 8);
    s[BR_EFFECT_INDEX] = 0; s[BR_EFFECT_INDEX_TWIN] = 0; s[BR_POPUP_SET] = 0;
    s[BR_ACTION_HDR_OR] = (CtRomByte(rom, 0x400000L, (long)(rec)) & 0x40) ? 0x40 : 0;
    unsigned r = CtRomByte(rom, 0x400000L, (long)(rec + 4));
    s[BR_EFFECT_REC_ID] = (uint8_t)r;
    if (r == 0xFF) return;
    idx = r;
    for (int i = 0; i < 12; i++) s[BR_ATTACK_HEADER + i] = CtRomByte(rom, 0x400000L, (long)(tbl + idx * 12 + i));
    s[BR_EXTRA_EFFECT_SEL] = CtRomByte(rom, 0x400000L, (long)(rec + 7));
    s[BR_ATTACKER_HDR_FLAGS] = s[BR_ATTACK_HEADER + 7]; s[BR_ATTACKER_HDR_BYTE8] = s[BR_ATTACK_HEADER + 8];                          // C1/EB0E
    if (s[BR_ACTION_HDR_OR] & 0xC0) { s[BR_ATTACKER_HDR_FLAGS] |= 0x20; s[BR_ACTION_HDR_OR] &= 0x7F; }       // C1/D85D-D871 / C1/D96A-D97E
    // ($B2C7 / $B2C9 step at D8AA-D8AD, after the kind: battleEnemyExecute)
    if (CtRomByte(rom, 0x400000L, (long)(rec + 5)) != 0xFF && getenv("CT_BATTLE_TRACE"))
      fprintf(stderr, "battle-effect2 f%d atk=%d class%d act=%02X second id %02X NOT RUN\n",
              h->frames, atk, cls2 ? 2 : 1, act, CtRomByte(rom, 0x400000L, (long)(rec + 5)));
    return;
  }
  for (int i = 0; i < 12; i++) s[BR_ATTACK_HEADER + i] = CtRomByte(rom, 0x400000L, (long)(tbl + idx * 12 + i));   // C1/D5EF / C1/D945
  s[BR_ATTACKER_HDR_FLAGS] = s[BR_ATTACK_HEADER + 7]; s[BR_ATTACKER_HDR_BYTE8] = s[BR_ATTACK_HEADER + 8];                           // C1/EB0E
  s[BR_ATTACKER_HDR_FLAGS] |= s[BR_ACTION_HDR_OR];                                                 // D629-D62F
  // C1/D63F-D68E, between D629 and the $B18E stores (D691): the command's target in $AECC is re-validated. A seat that
  // died since the confirm hops through $AE6D and, if still absent, a random living enemy seat is rolled (D677,
  // battleTargetRevalidate).
  if (battleIsPc(atk)) g_btRevalid = battleTargetRevalidate(s, rom);
  // C1/D6AE-D6BC, after the $B18E-$B191 stores: `LDA $AE92 / CMP #02 / BEQ` -- a command that is not a tech (the physical,
  // $AE92 = 1) zeroes $B18F and puts the header's +5 less one in $AE93 (`LDA $AEEB / DEC A / STA $AE93`): Crono's record
  // 3A (+5 = 01) leaves 00, Marle's 3B (+5 = 02) 01.
  if (battleIsPc(atk) && s[BR_ACTION_KIND] != 2) {
    s[BR_HIT_BY_STAGE + 1] = 0;                                                        // D6B5 STZ $B18F
    s[BR_ACTION_ID] = (uint8_t)(s[BR_ATTACK_HEADER + 5] - 1);                                 // D6B8-D6BC
  }
}
// ---- Formula stages every damage formula shares ----
// C1/E0F5's ladder: types 0/1/2/4/5/6 open with C1/E63B, all nine end in `JMP C1/E575`, then C1/D332 JSR C1/E65F and
// C1/D335 JSR C1/DCAD. C1/E63B -- a sleep-class target wakes: `LDX $B1F6 / LDA $5E4B,X / BIT #06 / BEQ`, else `AND
// #F9 / STA`, `$B03A,X = 1` and the reload (`LDA $B158,X / STA $AFAB,X / JSR C1/BD6F`). Returns the +0x1E it found.
static int battleFormulaWake(CtBattleHost* h, int tgt) {
  uint8_t* s = h->mem; int tb = battleBlock(tgt), before = s[tb + 0x1E];
  if (before & 0x06) {
    s[tb + 0x1E] &= 0xF9;
    s[BR_ATB_FLAG + tgt] = 0x01;
    battleAtbLoad(s, tgt);
  }
  return before;
}
// C1/E575 -- the attacker's multipliers on $2C (the formula's base; the bonus $B2BE is added later, by DCAD), through
// C1/C90B / C1/C92A. Not ported: the $2E the previous helper call left is taken as 0 for the `/ 2 * 3`, `/ 4 * 5` and
// `/ 4` divides (CT_BATTLE_TRACE reports it). battle_status_pipeline.md, "Source notes".
static unsigned battleE575(CtBattleHost* h, int atk, unsigned v) {
  const uint8_t* s = h->mem;
  int ab = battleBlock(atk);
  int st = s[ab + 0x21] | s[ab + 0x26];
  v &= 0xFFFF;
  if (st & 0x80) return (v + (v >> 1)) & 0xFFFF;
  if (st & 0x0A || (s[ab + 0x1E] & 0x04))
    if (getenv("CT_BATTLE_TRACE"))
      fprintf(stderr, "battle-e575 f%d atk=%d +21|26=%02X +1E=%02X: a divide on a leftover $2E, taken as 0\n",
              h->frames, atk, st, s[ab + 0x1E]);
  if (st & 0x08)      v = ((v / 2) * 3) & 0xFFFF;
  else if (st & 0x02) v = ((v / 4) * 5) & 0xFFFF;
  if (s[ab + 0x1E] & 0x40) v = ((v * 8) / 10) & 0xFFFF;
  if (s[ab + 0x1E] & 0x20) v = ((v * 8) / 10) & 0xFFFF;
  if (s[ab + 0x1E] & 0x04) v = v / 4;
  return v;
}
// C1/E65F -- the defence, from the header's +6 ($18): 3E -> the target's block+0x3E; 3C -> block+0x3C * 5 / 2
// (E691-E6A2); any other value is kept as the defence (E678 BNE -> E6A9).
static unsigned battleDefenceE65F(const uint8_t* s, int tgt, int defsel) {
  int tb = battleBlock(tgt);
  if (defsel == 0x3E) return s[tb + 0x3E];
  if (defsel == 0x3C) return ((unsigned)s[tb + 0x3C] * 5u) / 2u;
  return (unsigned)defsel;
}
// ...and the rest of C1/E65F, which the tech path runs whole: the target's status scales the defence (E6A9-E73F), the
// header's $AE4E & 3 -> x n / 4 (E741-E75C), and the clamp to 0xFF (E75F-E76B). Each scaling multiplies the defence's
// low byte only (E6B5). battle_status_pipeline.md, "Source notes".
static unsigned battleDefenceE65Fx(const uint8_t* s, int tgt, int defsel) {
  int tb = battleBlock(tgt);
  unsigned d = battleDefenceE65F(s, tgt, defsel) & 0xFFFF;
  int st = s[tb + 0x1E];
  if (st & 0x82) d = ((d & 0xFF) * 16u) / 20u;                  // E6B1-E6D3
  else {
    if (st & 0x40) d = ((d & 0xFF) * 18u) / 20u;                // E6D5-E6F7
    if (st & 0x05) d = ((d & 0xFF) * 18u) / 20u;                // E6F9-E71B
    if (st & 0x20) d = ((d & 0xFF) * 18u) / 20u;                // E71D-E73F
  }
  if (s[BR_ATTACKER_HDR_BYTE8] & 3) d = (((d & 0xFF) * (unsigned)(s[BR_ATTACKER_HDR_BYTE8] & 3)) >> 2) & 0xFFFF;   // E741-E75C
  if (d >= 0xFF) d = 0xFF;                                       // E75F-E76B (BMI or >= 00FF -> 00FF)
  return d;
}
// C1/DCAD -- the target's `+0x1E &= F9` (DCB1-DCB6), then `(0x100 - $18) * $16 / 0x100` in C1/C90B's 16 x 16 and
// C1/C92A's 32 / 16 (the difference wraps in 16 bits), + $B2BE & FF, and 0 -> 1 (DCF0-DCF6).
// C1/DCEA `STA $AD89` and DCF0-DCF6 `LDX $AD89 / BNE / INX / STX $AD89`: every damage that leaves C1/DCAD is in the
// work word `$AD89` (C1/EA6F's extras, the crit and C1/EBF8's staging go on from it).
static int battleDcadStore(uint8_t* s, int dmg) {
  dmg = battleDamageFloor(dmg);
  battlePutW16(s, BR_STAGE_AMOUNT, dmg);
  return dmg;
}
static int battleDcad(CtBattleHost* h, int tgt, unsigned base, unsigned def, int bonus) {
  uint8_t* s = h->mem;
  s[battleBlock(tgt) + 0x1E] &= 0xF9;
  unsigned m = (0x100u - def) & 0xFFFF;
  unsigned q = (unsigned)((((unsigned long long)(base & 0xFFFF) * m) >> 8) & 0xFFFF);
  q = (q + ((unsigned)bonus & 0xFF)) & 0xFFFF;
  return battleDcadStore(s, (int)q);
}
// C1/E42F -- the ladder's default: every $16 that is not 1..8 (C1/E428 `CMP #08 / BNE`), type 0 in the tables (GATO's
// song, 70 class-2 records), after E63B: $2C = $AEEF * 1 * $30 / 18 (E479-E49B) and the bonus $B2BE (E49E-E4B1).
// battle_status_pipeline.md, "Source notes".
static unsigned battleFormulaE42F(CtBattleHost* h, int atk, int* bonus) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  int ab = battleBlock(atk);
  unsigned f = s[ab + 1] | (s[ab + 2] << 8);
  int off = (f & 0x80) ? 0x3F : (f & 0x40) ? 0x40 : (f & 0x20) ? 0x41 : 0x42;
  unsigned w = s[ab + off] | (s[ab + off + 1] << 8);
  unsigned x = (w + (s[BR_FORMULA_INDEX_ADD] | (s[BR_FORMULA_INDEX_ADD + 1] << 8))) & 0xFFFF;
  unsigned r30 = s[BR_COMBATANT_BLOCK + 0x43 + x];
  unsigned base = (((unsigned)s[BR_ATTACK_HEADER + 9] * r30) & 0xFFFF) / 18u;
  *bonus = battleRng(s, rom, (s[ab + 0x36] * 77) >> 8);
  return base;
}
static void battleStatusRider(CtBattleHost* h, int tgt, int acc, int mask);   // (the rider, below)
static int g_btStatusTimedUnported;
// The shared physical-attack pipeline (battle_loop.md sec. 5 and addendum sec. A), split into compute (at dispatch)
// and apply (at the strike frame) for the action window (battle_actionfx.md item 1). dmg = base * (256 - def) / 256 +
// bonus; compute stages base, defence, the RNG bonus ($26 advances at dispatch) and $B328,Y, and returns the damage.
static int battleD2DE(CtBattleHost* h, int atk, int tgt);
static int battleDcfdTail(CtBattleHost* h, int atk, int tgt, int dmg, int* staged);   // C1/DCFD (below)
static void battleLastHitD508(uint8_t* s, int tgt);            // C1/D508 (below)
static void battleMissE8E2(CtBattleHost* h, int tgt, int v1A, int v1C);   // C1/E8E2 (below)
static void battleSelAttackerE9A3(uint8_t* s);
int battleComputeDamage(CtBattleHost* h, int atk, int* tgt) {
  g_btRevalid = 0;
  battleStageAtkHeader(h, atk);                                   // C1/D5EF (a PC) / C1/D7C4 / C1/D8D1 (an enemy)
  if (g_btRevalid == 1) *tgt = h->mem[BR_TARGET_LIST];                    // D687 STA $AECC: the target the effect strikes
  else if (g_btRevalid < 0) return 0;                             // D656: no enemy left -> JMP D742, no effect
  return battleD2DE(h, atk, *tgt);
}
// C1/D2DE -- the damage kind (C1/D9D7[03]) on one target, the header already staged at $AEE6. It opens `JSR C1/E9A3 /
// JSR C1/E9B8`: $B1F4 = $B18B * 80 and $B1F6 = the target * 80 through C1/C90B, $B1FD = the target -- read by the
// hit roll's C1/D174 and by the extra effect's routine 11 (C1/F10D), which an attack that cannot miss reaches with no
// roll between.
static int battleD2DE(CtBattleHost* h, int atk, int tgt) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  int ab = battleBlock(atk), tb = battleBlock(tgt);
  s[BR_CURRENT_ACTOR] = (uint8_t)atk;                                      // (the turn's attacker: C1/8CF9 / C1/D632)
  battleSelAttackerE9A3(s);                                      // D2DE JSR C1/E9A3
  s[BR_FORMULA_TARGET] = (uint8_t)tgt;                                      // D2E1 JSR C1/E9B8, the one target
  s[0x2A] = (uint8_t)tgt; s[0x2B] = 0; s[0x28] = 0x80; s[0x29] = 0;
  battleMul16(s, 0);
  s[BR_TARGET_BLOCK_OFS] = s[0x2C]; s[BR_TARGET_BLOCK_OFS + 1] = s[0x2D];
  // The to-hit roll (C1/DC64) runs before the damage compute (battle_miss_evade.md sec. 1); a miss skips the whole
  // pipeline. Its gate is $AE4D bit 5, "cannot miss" (C1/D306 `LDA $AE4D / AND #20 / BNE`). C1/E0F5's ladder on $16 =
  // the header's +5 (C1/D1A4): ported for an enemy are 3 (C1/E203), 4 (C1/E27A) and the default (C1/E42F). Not ported
  // (traced): an enemy tech ($AEE3 = 2) of another type deals 1, no draw; another attack type takes the type-4 sum.
  int etype = battleIsPc(atk) ? -1 : s[BR_ATTACK_HEADER + 5];
  int eported = etype == 4 || etype == 3 || etype == 0 || etype > 8;
  if (!battleIsPc(atk) && s[BR_EFFECT_REC_ID] == 0xFF) eported = 0;          // D81D / D92A: no id -> no header staged
  if (!battleIsPc(atk) && s[BR_ENEMY_TURN_OP] == AIT_TECH && !eported) {
    if (getenv("CT_BATTLE_TRACE"))
      fprintf(stderr, "battle-formula f%d atk=%d class2 act=%02X type=%d NOT PORTED -> 1\n", h->frames, atk, s[BR_ACTION_REC_INDEX], etype);
    h->actMiss = 0;
    int ym = tgt * 4; s[BR_DELTA_SLOT_VALUE + ym] = 1; s[BR_DELTA_SLOT_VALUE + 1 + ym] = 0;
    return 1;
  }
  if (!(s[BR_ATTACKER_HDR_FLAGS] & 0x10) && tgt >= 3 && (s[BR_ATTACK_HEADER + 0xA] & s[tb + 0x19])) {   // D2E4-D304: C1/D160 + C1/DE87, the class
    h->actMiss = 1;                                                       //   gate -> C1/E8E2 with $1C = 1
    battleMissE8E2(h, tgt, s[BR_ATTACK_HEADER + 0xB], 1); s[BR_HIT_RESULT] = 0x80;
    battleLastHitD508(s, tgt);                                            // D354
    return 0;
  }
  if (!(s[BR_ATTACKER_HDR_FLAGS] & 0x20) && !battleRollHit(h, atk, tgt)) {
    h->actMiss = 1;
    battleMissE8E2(h, tgt, s[BR_ATTACK_HEADER + 0xB], 0); s[BR_HIT_RESULT] = 0x80;       // D31D-D327: C1/D1B5, `STZ $1C`, C1/E8E2 (kind 5, flag 20)
    battleLastHitD508(s, tgt);                                    // D354
    return 0;
  }
  h->actMiss = 0;
  int base;
  int pcType = 1, pcPow = 8, pcRec = 0x3A;
  int bonus = 0, woke = 0;
  if (battleIsPc(atk)) {
    // C1/E0F5 `LDA $16 / CMP #01 / BEQ (type 1) / JMP C1/E184`, then C1/E184's own type ladder: type 1 MELEE (1E106),
    // type 2 RANGED (1E18F), type 5 AYLA (1E2E1). battle_pc_damage_formulas.md has the three disassembled.
    pcRec = battlePcAtkRecord(s, rom, atk, &pcType, &pcPow);
    if (pcType == 2)                                                    // Marle, Lucca
      base = pcPow * (s[ab + 0x3A] * 8 + s[ab + 0x43] * 8) / 18;
    else if (pcType == 5)                                               // Ayla (no fixture yet)
      base = pcPow * (s[ab + 0x36] * 16 + (s[ab + 0x12] * s[ab + 0x12]) / 5) / 20;
    else                                                                // Crono, Robo, Frog, Magus
      base = pcPow * (s[ab + 0x36] * 12 + s[ab + 0x43] * 5) / 18;
    if (getenv("CT_BATTLE_TRACE"))     // the resolved record, per action (a check reads this line)
      fprintf(stderr, "atkform f%d seat=%d cid=%02X rec=%02X type=%d pow=%d pw=%d hit=%d wep=%d base=%d\n",
              h->frames, atk, s[BR_ROSTER_ID + atk], pcRec, pcType, pcPow,
              s[ab + 0x36], s[ab + 0x3A], s[ab + 0x43], base);
    woke = battleFormulaWake(h, tgt);                              // E0FF / E188 / E2DA JSR C1/E63B
  } else if (etype == 3) {                                        // C1/E203 -- the magic formula, the PCs' own (no C1/E63B)
    // `$0A = +0x12 (level) * 12 + +0x39 (magic) * 12`, `$2C = 1 * $AEEF (the header's power) * $0A / 15` (C1/C90B x3,
    // C1/C92A), then C1/C063 on the magic and `ADC #01 / JSR C1/AF22` -> $B2BE, and JMP C1/E575 -- one routine for every
    // attacker, enemy blocks included ($B1F4 = combatant * 0x80).
    base = s[BR_ATTACK_HEADER + 9] * 12 * (s[ab + 0x12] + s[ab + 0x39]) / 15;   //   E203-E259
    bonus = battleRng(s, rom, (s[ab + 0x39] * 77) >> 8);          //   E25C-E270: C1/C063 + AF22 -> $B2BE
  } else if (etype == 4) {                                        // C1/E27A
    woke = battleFormulaWake(h, tgt);                              //   E27A JSR C1/E63B
    base = s[BR_ATTACK_HEADER + 9] * (s[ab + 0x3D] * 2) / 18;                    //   E27D-E2B6 (the power is the header's +9)
    bonus = battleRng(s, rom, battleEnemyBonusScale(s[ab + 0x3D]) + 1);   //   E2B9-E2CA
  } else if (eported) {                                           // C1/E42F, the ladder's default
    woke = battleFormulaWake(h, tgt);                              //   E42F JSR C1/E63B
    base = (int)battleFormulaE42F(h, atk, &bonus);
  } else {
    // The enemy attack record, resolved as the ROM does from $B2C8 (not $AE93, which PC techs and items overwrite;
    // battle_status_pipeline.md sec. S7). $B18C (C1/99BE / 199FE / 19A11) is 0, or the attacker's block+0x1B when the
    // executed entry's operand1 is 1; it selects an 11-byte action record whose attack-id list starts at +4, and
    // $AEE3 == 2 picks the other class's tables (C0/18E09 `LDA $AEE3 / CMP #02 / BEQ`).
    unsigned act2 = (s[BR_ENEMY_TURN_P1] == 1) ? s[ab + 0x1B] : 0;           // $B18C (C1/99BE; +0x1B staged above)
    int cls2 = (s[BR_ENEMY_TURN_OP] == AIT_TECH);                            // C0/18E09: the class selector
    unsigned actBase = cls2 ? ROM_CLS2_ACT_REC : ROM_ENEMY_ACT_REC;
    unsigned atkBase = cls2 ? ROM_CLS2_ATK_REC : ROM_ENEMY_ATK_REC;
    unsigned recIdx = rom ? CtRomByte(rom, 0x400000L, (long)(actBase + act2 * 11 + 4)) : 0;      // = $B2C8; bit7 = list terminator
    int coef = (rom && !(recIdx & 0x80)) ? CtRomByte(rom, 0x400000L, (long)(atkBase + recIdx * 12 + 9)) : 18;   // +9 POW ; base C1/E27B
    base = coef * (s[ab + 0x3D] * 2) / 18;
    if (getenv("CT_BATTLE_TRACE"))
      fprintf(stderr, "battle-formula f%d atk=%d class1 act=%02X type=%d NOT PORTED -> the type-4 sum\n",
              h->frames, atk, s[BR_ACTION_REC_INDEX], etype);
  }
  int legacy = !battleIsPc(atk) && !eported;
  int def, dmg;
  if (legacy) {                                                  // the pre-ladder enemy arithmetic, unchanged
    def = s[tb + 0x3E];
    dmg = (base * (256 - def)) >> 8;
  } else {
    // JMP C1/E575 (the attacker's multipliers), C1/D332 JSR C1/E65F (the defence by the header's +6), then
    // C1/D335 JSR C1/DCAD -- the target's `+0x1E &= F9`, the cut, + $B2BE, 0 -> 1.
    int defsel = battleIsPc(atk) ? (rom ? CtRomByte(rom, 0x400000L, (long)(ROM_PC_ATK_REC + pcRec * 12 + 6)) : 0x3E) : s[BR_ATTACK_HEADER + 6];
    base = (int)battleE575(h, atk, (unsigned)base);
    // D332 JSR C1/E65F runs whole here too: every arm falls into E6A9, the target's status scaling, and E741's $AE4E & 3
    // (leg 92: an enemy's magic on two seats with +0x1E bit 82 -- the cartridge's cut uses 41 x16/20 = 32, 52 -> 41).
    def = (int)battleDefenceE65Fx(s, tgt, defsel);
  }
  // The bonus range is per pipeline and per formula: PC tails C1/E15E (type 1), C1/E1E3 (type 2), C1/E34D (type 5);
  // enemy C1/E2B9. battleRng(n) is rand(0..n), the ROM's divisor n+1. An enemy's block+0x36 is not staged, so the PC
  // tail must never serve an enemy. battle_pc_damage_formulas.md, "Source notes".
  if (battleIsPc(atk)) {
    if (pcType == 2)      bonus = battleRng(s, rom, (s[ab + 0x3A] * 77) >> 8);   // C1/E1E3
    else if (pcType == 5) bonus = battleRng(s, rom, s[ab + 0x12] / 3);           // C1/E34D
    else                  bonus = battleRng(s, rom, s[ab + 0x36] / 3);           // C1/E15E
  } else if (legacy) {
    bonus = battleRng(s, rom, battleEnemyBonusScale(s[ab + 0x3D]) + 1);  // C1/E2C8 (ADC #02)
  }
  if (legacy) {
    dmg += bonus;
    if (dmg < 0) dmg = 0;
    dmg = battleDcadStore(s, dmg);                                // C1/DCF0-DCF9 min-1 floor
  } else {
    dmg = battleDcad(h, tgt, (unsigned)base, (unsigned)def, bonus);   // C1/DCAD
  }
  {
    // C1/DCFD, the same tail a tech runs (battleDcfdTail): the extra effect, the action record's +7 ($B2CC) through
    // CC:2A05 (C1/EA6F-EA7A) -- for a PC's physical $B2CC 01 is the critical (C1/ED89), elsewhere e.g. the element
    // routine C1/EF39 on the record's +2 ($B190); the weapon's own with $AE4E bit 7; then the target's Protect / Magic
    // Wall, the 9999 cap, the absorb, a fallen target's nothing, the slot (C1/EBF8) and the record (kind 3).
    int staged = 0;
    dmg = battleDcfdTail(h, atk, tgt, dmg, &staged);
  }
  if ((woke & 0x06) && getenv("CT_BATTLE_TRACE")) {            // +1E bit 1 (sleep) or bit 2 (chaos) cleared (C1/E63B)
    static int wokeTr = 0; if (!wokeTr) { wokeTr = 1;
      fprintf(stderr, "battle-status-wake f%d tgt%d +0x1E %02X->%02X (dmg%d hit clears sleep/chaos, C1/E63B)\n",
              h->frames, tgt, woke, s[tb + 0x1E], dmg); }
  }
  // The status rider, where the ROM runs it: C1/D338 `LDA $AE4D / AND #04 / BEQ`, C1/D33F JSR C1/D14F ($AEE7 -> $16
  // accuracy, $AEE8 -> $18 mask), C1/D342 JSR C1/E976 -- inside the dispatch, after C1/DCAD, in the same frame as the
  // hit roll and the bonus. The trace's `fire` is the decision, not the byte. CT_BATTLE_STATUSTEST forces it
  // (accuracy given, mask 04) on every landed physical, not on an enemy tech.
  {
    const char* st = getenv("CT_BATTLE_STATUSTEST");
    if (st && !battleIsPc(atk) && s[BR_ENEMY_TURN_OP] == AIT_TECH) st = NULL;
    int gate = st ? 1 : (s[BR_ATTACKER_HDR_FLAGS] & 0x04) != 0;                   // 1D338 LDA $AE4D / AND #04
    int acc  = st ? atoi(st) : s[BR_ATTACK_HEADER + 1];                          // 1D155 LDA $AEE7 / STA $16
    int mask = st ? 0x04     : s[BR_ATTACK_HEADER + 2];                          // 1D15A LDA $AEE8 / STA $18
    // Note: no `&& mask` here. E976 draws first (`1E978 LDA #64 / JSR C1/AF22`) whenever the gate is set; a zero mask
    // ORs nothing.
    if (getenv("CT_BATTLE_TRACE"))
      fprintf(stderr, "status-gate AE4D=%02X fire=%d acc=%02X mask=%02X src=%s timed-unported=%d\n",
              s[BR_ATTACKER_HDR_FLAGS], gate, s[BR_ATTACK_HEADER + 1], s[BR_ATTACK_HEADER + 2], st ? "forced" : "header", g_btStatusTimedUnported);
    if (gate) battleStatusRider(h, tgt, acc, mask);
  }
  // (The crit is C1/DCFD's extra effect 00 -- battleExtraEffect, C1/ED89 -- inside battleDcfdTail above: drawn on the
  //  crit stream $B3E6, before the rider's draw on $26.)
  if (getenv("CT_BATTLE_TRACE"))     // the whole physical, one line: base, the variance draw, the cut, the crit
    fprintf(stderr, "atkdmg f%d seat=%d type=%d base=%d bonus=%d def=%d crit=%d dmg=%d\n",
            h->frames, atk, battleIsPc(atk) ? pcType : etype, base, bonus, def, h->actCrit, dmg);
  // C1/D345 `LDA $AE4D / AND #02 / BEQ / JSR C1/E9D5`, the charm arm: no header a physical can stage sets $AE4D bit 1
  // (tools/charm_arm_census.py: the PCs' three and the enemies' 16 + 109 kind-03 headers, $B2CA included), so the arm
  // is never taken here. A tech's is (battleTechHitD2DE). battle_status_gate.md sec. 4.
  s[BR_HIT_RESULT] = 0;                                                 // D34F-D351
  battleLastHitD508(s, tgt);                                     // D354
  return dmg;
}
// Tech damage (battle_tech_slice.md sec. 4, sec. T4), by the formula type at CC/213F[techId] + 5: 1 the physical
// pipeline with the tech's own power (+9), 3 the magic C1/E203 (the magic defence x5/2, C1/E678), 6 and 5 below; any
// other type has base 0, so the min-1 floor (C1/DCF0-DCF9) makes it 1 (traced as not ported).
static int battleComputeTechDamage(CtBattleHost* h, int atk, int tgt, int techId) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  int dmg;
  int type = (rom && techId > 0) ? CtRomByte(rom, 0x400000L, (long)(ROM_PC_ATK_REC + techId * 12 + 5)) : -1;   // CC/213F[techId] +5 formula type
  int pow  = (rom && techId > 0) ? CtRomByte(rom, 0x400000L, (long)(ROM_PC_ATK_REC + techId * 12 + 9)) : 0;    //                +9 attack power
  if (battleIsPc(atk) && type == 1 && pow > 0) {                 // (a) PC physical tech -- the physical pipeline
    int ab = battleBlock(atk), tb = battleBlock(tgt);
    battleFormulaWake(h, tgt);                                     // C1/E0FF JSR C1/E63B
    // C1/E102-E181 run on the direct page: four C1/C90B and two C1/C92A. The bonus AF22 divides with the $2E the last
    // one (the /3) leaves -- its entry carry << 15, the carry C1/E0F8's `CMP #01` started the chain with. Plain C
    // arithmetic would give the same base but a different draw.
    #define W2C (s[0x2C] | (s[0x2D] << 8))
    s[0x28] = s[ab + 0x36]; s[0x29] = 0; s[0x2A] = 0x0C; s[0x2B] = 0;
    int c = battleMul16(s, 1);                                     // E106-E111: +0x36 * 12
    int a0A = W2C;                                                 // E114 STX $0A
    s[0x28] = s[ab + 0x43]; s[0x29] = 0; s[0x2A] = 0x05; s[0x2B] = 0;
    c = battleMul16(s, c);                                         // E11B-E126: +0x43 * 5
    int sum = W2C + a0A; c = sum > 0xFFFF; int a30 = sum & 0xFFFF; // E129-E130 CLC / ADC $0A / STA $30
    s[0x28] = (uint8_t)pow; s[0x29] = 0; s[0x2A] = 0x01; s[0x2B] = 0;
    c = battleMul16(s, c);                                         // E135-E140: POW * 1
    { int t = W2C; s[0x28] = (uint8_t)t; s[0x29] = (uint8_t)(t >> 8); }
    s[0x2A] = (uint8_t)a30; s[0x2B] = (uint8_t)(a30 >> 8);
    c = battleMul16(s, c);                                         // E143-E14B: * $30
    { int t = W2C; s[0x28] = (uint8_t)t; s[0x29] = (uint8_t)(t >> 8); }
    s[0x2A] = 0x12; s[0x2B] = 0;
    battleDiv32(s, c);                                             // E14E-E157: / 18
    int base = W2C;                                                // E15A STX $30
    s[0x28] = s[ab + 0x36]; s[0x29] = 0; s[0x2A] = 0x03; s[0x2B] = 0;
    battleDiv32(s, c);                                             // E15E-E16D: +0x36 / 3 (PLP kept the carry)
    int bonus = battleRng(s, rom, ((s[0x2C] + 1) & 0xFF) - 1);     // E170-E17A: AF22, count = that + 1 -> $B2BE
    s[0x2C] = (uint8_t)base; s[0x2D] = (uint8_t)(base >> 8);       // E17D-E17F
    #undef W2C
    base = (int)battleE575(h, atk, (unsigned)base);                // C1/E181 JMP C1/E575
    // the defence by the header's +6 (0x3E for every physical tech header), through C1/E65F whole: the target's
    // status scaling and the FF clamp (battleDefenceE65Fx) -- the raw +0x3E for a target with neither
    int def  = (int)battleDefenceE65Fx(s, tgt, CtRomByte(rom, 0x400000L, (long)(ROM_PC_ATK_REC + techId * 12 + 6)));
    (void)tb;
    dmg = (base * (256 - def)) >> 8;                              // variance wrapper C1/DCB9 (/256 floor)
    dmg += bonus;                                                  // + $B2BE (C1/DCE0)
    if (dmg < 0) dmg = 0;
    dmg = battleDcadStore(s, dmg);                                 // min-1 floor (C1/DCF0-DCF9)
    // No crit roll: Cyclone's damage is not doubled (battle_tech_slice.md T5), and a roll would advance $B3E6.
  } else if (battleIsPc(atk) && type == 3 && pow > 0) {          // (a2) PC magic tech -- the type-3 magic pipeline
    int ab = battleBlock(atk), tb = battleBlock(tgt);
    int lvl = s[ab + 0x12], mag = s[ab + 0x39];                   // C1/E207 level (block+0x12), C1/E21D magic (+0x39)
    int base = pow * 12 * (lvl + mag) / 15;                       // C1/E203..E259: techPow * 12 * (level+magic) / 15
    base = (int)battleE575(h, atk, (unsigned)base);               // C1/E273 JMP C1/E575 (type 3 has no C1/E63B)
    // Elemental affinity (C1/E575): a neutral target is x1. Not ported: the weak/resist multipliers
    // (x1.5/x1.25/x0.8/x0.25, read from E575) -- no non-neutral-target capture validates them (T4b).
    int defsel = CtRomByte(rom, 0x400000L, (long)(ROM_PC_ATK_REC + techId * 12 + 6));          // CC/213F[id]+6 defsel: 0x3C magic / 0x3E physical
    // C1/E678: magic-def x5/2 (physical defsel raw), then the status scaling and the FF clamp (battleDefenceE65Fx):
    // a magic defence of 102 or more is x5/2 >= 255 -> 0xFF, where the unclamped cut went to zero or negative
    int def_eff = (int)battleDefenceE65Fx(s, tgt, defsel);
    (void)tb;
    dmg = (base * (256 - def_eff)) >> 8;                         // top-level (256-def_eff)/256 floor
    dmg += battleRng(s, rom, mag * 77 / 256);                    // C1/C063 variance range floor(magic*77/256) + AF22
    if (dmg < 0) dmg = 0;
    dmg = battleDcadStore(s, dmg);                                // min-1 floor (C1/DCF0-DCF9)
    // No crit roll: magic techs do not roll the crit stream ($B3E6 untouched).
  } else if (battleIsPc(atk) && type == 6) {                     // (a3) C1/E369-E3CA: the HP-deficit formula (Frog Squash)
    int ab = battleBlock(atk), tb = battleBlock(tgt);
    battleFormulaWake(h, tgt);                                     // C1/E36D JSR C1/E63B (B = 0 on every exit: BD6F's TDC)
    // $2C = block+37 * 1 * $AEEF (C1/E370-E38B, two C1/C90B), then * (maxHP - curHP) (E392-E3A5, `$5E32,X - $5E30,X`
    // in 16 bits, kept in $0A) -- a 32-bit product -- / 140 (E3AC-E3B1, C1/C92A: 32-bit dividend, 16-bit quotient).
    // Run as the ROM runs it, on the direct page: the multiplies and the divide leave $28-$33, and C1/C1B2 leaves $08
    // and $30 -- the $0008 the field's seed C3/02DD reads after the battle (the attract's call 217: C1/C1D3's 00).
    unsigned deficit = (unsigned)(((s[ab + 0x05] | (s[ab + 0x06] << 8)) - (s[ab + 0x03] | (s[ab + 0x04] << 8))) & 0xFFFF);
    int cy = ((s[ab + 0x05] | (s[ab + 0x06] << 8)) >= (s[ab + 0x03] | (s[ab + 0x04] << 8)));   // E39A SEC / SBC: no borrow
    s[0x28] = s[ab + 0x37]; s[0x29] = 0x00;                        // E370-E377 LDX $B1F4 / LDA $5E64,X / TAX / STX $28
    s[0x2A] = 0x01; s[0x2B] = 0x00;                                // E379 LDX #0001 / STX $2A
    battleMul16(s, 0);                                             // E37E JSR C1/C90B
    s[0x28] = s[0x2C]; s[0x29] = s[0x2D];                          // E381 LDX $2C / STX $28
    s[0x2A] = (uint8_t)pow; s[0x2B] = 0x00;                        // E385 LDA $AEEF / TAX / STX $2A -- $AEEF is the
                                                                   //   record's +9; this path does not stage the
                                                                   //   tech's header in WRAM, so read it there
    battleMul16(s, 0);                                             // E38B JSR C1/C90B
    s[0x2A] = s[0x2C]; s[0x2B] = s[0x2D];                          // E38E LDX $2C / STX $2A
    s[0x28] = (uint8_t)deficit; s[0x29] = (uint8_t)(deficit >> 8); // E39E STA $28
    s[0x0A] = (uint8_t)deficit; s[0x0B] = (uint8_t)(deficit >> 8); // E3A0 STA $0A
    int c90 = battleMul16(s, cy);                                  // E3A5 JSR C1/C90B
    s[0x28] = s[0x2C]; s[0x29] = s[0x2D];                          // E3A8 LDX $2C / STX $28 ($2E: the product's high)
    s[0x2A] = 0x8C; s[0x2B] = 0x00;                                // E3AC LDX #008C / STX $2A
    battleDiv32(s, c90);                                           // E3B1 JSR C1/C92A (the carry C90B left)
    int base = s[0x2C] | (s[0x2D] << 8);
    // C1/C1B2 on the deficit ($0A): $30 = d/8 - d/64 - d/128 - d/1024 (each term from the previous shift, the last in
    // $08), then E3BD-E3C7 `TDC / TAX / LDA $30 / CLC / ADC #01 / JSR C1/AF22 / STA $B2BE` -- an 8-bit count, base 0 --
    // the bonus the finisher adds.
    unsigned d8 = deficit >> 3, d64 = d8 >> 3, d128 = d64 >> 1, d1024 = d128 >> 3;
    int r30 = (int)((d8 - d64 - d128 - d1024) & 0xFFFF);
    s[0x08] = (uint8_t)d1024; s[0x09] = (uint8_t)(d1024 >> 8);    // C1BB / C1C5 / C1D1 STA $08: d64, d128, d1024
    s[0x30] = (uint8_t)r30; s[0x31] = (uint8_t)(r30 >> 8);        // C1D7 STA $30 (sixteen bits)
    int cnt = ((r30 & 0xFF) + 1) & 0xFF;
    int bonus = battleRng(s, rom, cnt - 1);
    s[BR_DAMAGE_BONUS] = (uint8_t)bonus;                                    // E3C7 STA $B2BE
    base = (int)battleE575(h, atk, (unsigned)base);               // C1/E3CA JMP C1/E575
    // JMP C1/E575: the attacker's status multipliers ($5E4E|$5E53, $5E4B -- none on the ported fights), then $16 = $2C;
    // the defence ($18 from CC/213F[id]+6: 3E physical, raw) and C1/DCAD: $16 * (0x100 - $18) / 0x100 + $B2BE.
    int defsel = CtRomByte(rom, 0x400000L, (long)(ROM_PC_ATK_REC + techId * 12 + 6));
    int def_eff = (int)battleDefenceE65Fx(s, tgt, defsel);       // C1/E65F whole (x5/2, status scaling, FF clamp)
    (void)tb;
    dmg = (int)((((unsigned)base * (unsigned)((0x100 - def_eff) & 0xFFFF)) >> 8) & 0xFFFF);
    dmg = (dmg + (bonus & 0xFF)) & 0xFFFF;                         // C1/DCE0 `LDA $B2BE / AND #00FF / ADC $AD89`
    dmg = battleDcadStore(s, dmg);                                  // min-1 floor (C1/DCF0-DCF9)
  } else if (battleIsPc(atk) && type == 5 && pow > 0) {          // (a4) C1/E2DA-E368, the type-5 formula (Ayla's kicks)
    // The formula the PC physical path runs for Ayla's weapon (battleComputeDamage), with the tech's power:
    // $0A = +0x36 * 16 (E2E1), $30 = (+0x12)^2 / 5 (E2F7), (* POW) / 20 (E31A-E337), bonus rand(0 .. +0x12 / 3) (E34D).
    // battle_tech_effects_census.md sec. 8 has a worked case (Rollo Kick).
    int ab = battleBlock(atk);
    battleFormulaWake(h, tgt);                                     // E2DA JSR C1/E63B
    int base = pow * (s[ab + 0x36] * 16 + (s[ab + 0x12] * s[ab + 0x12]) / 5) / 20;
    base = (int)battleE575(h, atk, (unsigned)base);               // JMP C1/E575
    int bonus = battleRng(s, rom, s[ab + 0x12] / 3);              // C1/E34D (in the formula, before the cut)
    int def = (int)battleDefenceE65Fx(s, tgt, CtRomByte(rom, 0x400000L, (long)(ROM_PC_ATK_REC + techId * 12 + 6)));
    dmg = battleDcad(h, tgt, (unsigned)base, (unsigned)def, bonus);   // C1/DCAD: the cut, + $B2BE, 0 -> 1
  } else {
    // (b) a formula type this path does not run: base 0 -> the floor -> 1, and named
    if (getenv("CT_BATTLE_TRACE"))
      fprintf(stderr, "techfx UNPORTED formula type %d (header %02X, C1/E0F5) -> 1\n", type, techId);
    dmg = battleDamageFloor(0);
  }
  s[battleBlock(tgt) + 0x1E] &= 0xF9;                            // C1/DCAD's DCB1-DCB6, at dispatch
  return dmg;                                                    // (staged by the DCAD tail, battleTechDcadTail)
}
// ---- A tech is up to three effects, one per participant (C1/D523-D72B) ----
// The record is CC/1BEB[tech*11]: +0 & 7F the participant group (CC:249F[n*3 .. +2], C1/D543-D570), +3 the element
// bits ($B190, C1/D6A4), +5..+7 effect k's CC/213F index (bit 7 ends), +8..+10 its extra-effect selector $B2CC
// (C1/D61F). A single tech is the one-effect case. battle_tech_effects_census.md, "Source notes".
static int battleTechRec(const uint8_t* rom, int techId, int off) {
  return rom ? CtRomByte(rom, 0x400000L, (long)(ROM_TECH_META + (unsigned)techId * 11 + (unsigned)off)) : 0xFF;
}
int battleTechParticipantSeat(const uint8_t* s, const uint8_t* rom, int techId, int k) {
  int grp = battleTechRec(rom, techId, 0) & 0x7F;
  int ch = rom ? CtRomByte(rom, 0x400000L, (long)(ROM_TECH_PARTICIPANTS + grp * 3 + k)) : 0xFF;                    // CC:249F[n*3+k] ($B2EA..$B2EC)
  if (ch == 0xFF || ch >= 7) return -1;
  int seat = s[BR_CHAR_SEAT + ch];                                              // C1/D605 / C1/CC76
  return (seat < 3) ? seat : -1;
}
// The tech's co-actors $AE97/$AE98 -- C1/C759-C77F in the target setup (reached through C1/C1DD at C1/C59A):
//     LDA $B2EB / CMP #FF / BEQ +4 / TAX / LDA $B1BE,X / STA $02 / STA $AE97     (and $B2EC -> $AE98 the same)
// so each is participant k's seat, or FF when the group names no participant k. The executor's C1/D6C0-D6DF
// (the same frame) stores the same pair again. CC/F156 makes them the script's roles 1 and 2.
void battleTechCoActors(CtBattleHost* h, int techId) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  if (!rom) return;
  int grp = battleTechRec(rom, techId, 0) & 0x7F;
  for (int k = 1; k <= 2; k++) {
    int ch = CtRomByte(rom, 0x400000L, (long)(ROM_TECH_PARTICIPANTS + grp * 3 + k));                                 // $B2EB / $B2EC
    s[BR_COACTOR_SEAT - 1 + k] = (ch == 0xFF) ? 0xFF : s[BR_CHAR_SEAT + (ch & 0x7F)];        // C1/C762-C77F
  }
}
// C1/CB48/CB61/CB7A + C1/CC71: participant k pays CC/253B[ effect k's index & 7F ] (the single tech whose
// effect it is), scaled by C1/CBF6 on that seat's accessory ($B3BA,seat): $A2 = `LSR / ADC #00` (half, rounded
// up), $A3 = the same twice; then `LDA $5E34,seat / SEC / SBC` in 16 bits (no floor).
void battleTechSpendMp(CtBattleHost* h, int techId) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  if (!rom) return;
  for (int k = 0; k < 3; k++) {
    int grp = battleTechRec(rom, techId, 0) & 0x7F;
    if (CtRomByte(rom, 0x400000L, (long)(ROM_TECH_PARTICIPANTS + grp * 3 + k)) == 0xFF) continue;                   // C1/CC71 CMP #FF
    int seat = battleTechParticipantSeat(s, rom, techId, k);
    if (seat < 0) continue;
    int cost = CtRomByte(rom, 0x400000L, (long)(ROM_TECH_MP_TBL + (battleTechRec(rom, techId, 5 + k) & 0x7F)));   // C1/CB55-CB5C
    int acc = s[BR_SEAT_ACCESSORY + seat];
    if (acc == 0xA2)      cost = (cost >> 1) + (cost & 1);                           // C1/CBF6-CBFC
    else if (acc == 0xA3) { cost = (cost >> 1) + (cost & 1); cost = (cost >> 1) + (cost & 1); }   // C1/CBFE-CC07
    int mb = battleBlock(seat);
    int mp16 = ((s[mb + 0x07] | (s[mb + 0x08] << 8)) - cost) & 0xFFFF;              // C1/CC86-CC8C
    s[mb + 0x07] = (uint8_t)mp16; s[mb + 0x08] = (uint8_t)(mp16 >> 8);
  }
}
// C1/EA6F -> C1/EB1C: an effect whose $B2CC is non-zero runs CC:2A05[$B2CC*3] = (routine, $1C, $1E) through the table
// C1/FA61 on the damage already in $AD89 (the element from $B190). Not ported: any routine not handled here (traced,
// damage left as computed). battle_tech_damage_type6.md, "Source notes".
static int battleExtraEffect(CtBattleHost* h, int b2cc, int el, int tgt, int dmg);
void CtMenuClockTick(uint8_t* mem);                     // player.c: C2/85AE (routine 5's C2/8002)
static int battleStatusInflict(CtBattleHost* h, int tgt, int cat, int mask);   // (C1/DBAA, below)
// `$AD89 * mul / div` as C1/EDBA and C1/EF39 write it: C1/C90B, its low word alone moved to `$28` (`LDX $2C / STX $28`),
// C1/C92A -- whose dividend is `$2E:$28`, so the product's high word, still in `$2E`, counts. A low word of 0 or a zero
// divisor gives 0 (C92A's early exits C931, C935). `c` = the carry the multiply is entered with.
static int battleMulDivWide(uint8_t* s, int dmg, int mul, int div, int c) {
  s[0x28] = (uint8_t)dmg; s[0x29] = (uint8_t)(dmg >> 8);
  s[0x2A] = (uint8_t)mul; s[0x2B] = 0;
  c = battleMul16(s, c);
  s[0x28] = s[0x2C]; s[0x29] = s[0x2D];
  s[0x2A] = (uint8_t)div; s[0x2B] = 0;
  battleDiv32(s, c);
  return s[0x2C] | (s[0x2D] << 8);
}
static int battleExtraEffect(CtBattleHost* h, int b2cc, int el, int tgt, int dmg) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  if (!rom || !b2cc) return dmg;                                          // C1/EA75 BEQ
  const uint8_t* e = CtRomPtr(rom, 0x400000L, ROM_EXTRA_EFFECT_TBL + (long)b2cc * 3, 3);
  int routine = e[0], m1c = e[1], m1e = e[2];
  if (routine == 11) {                                                    // C1/EFBC `JSR C1/EDBA / JSR C1/EF39`: the
    dmg = battleMulDivWide(s, dmg, m1c, m1e, 0);                          //   scale, then the element -- the Ice Sword
    routine = 10;                                                         //   (CC:2A05[08] = 0B 05 04)
  }
  if (routine == 0x00) {                                                  // C1/ED89: the critical
    // `LDX $B1F4 / LDA $5E72,X / STA $1C` (the attacker's +0x45), `LDA #64 / JSR C1/AF79` -- a 0..99 roll on the crit
    // stream $B3E6 -- and at or below the rate `$AD89 = $AD89 * $1E` (C1/C90B, the low word) and `$AE9B |= 80`. The
    // PCs' physical attack, actions 75-7B (`$B2CC` 01 = `00 00 02`); no other action's table entry names it.
    int ab = s[BR_ATTACKER_BLOCK_OFS] | (s[BR_ATTACKER_BLOCK_OFS + 1] << 8);
    int rate = s[(BR_COMBATANT_CRIT_RATE + ab) & 0xFFFF];
    s[0x1C] = (uint8_t)rate;                                              // ED89-ED8F
    int roll = battleRngCrit(s, rom, 99);                                 // ED91-ED95
    // Note: no check covers the `<=` (ED98 CMP / BEQ / BCS): no pinned draw equals a rate.
    if (roll > rate) return dmg;
    s[BR_ACTION_CRIT] |= 0x80;                                                    // EDB0-EDB5
    h->actCrit = 1;
    return (int)(((unsigned)(dmg & 0xFFFF) * (unsigned)m1e) & 0xFFFF);    // ED9E-EDAD
  }
  if (routine == 0x08) {                                                  // C1/EEF7: a status by a roll
    // `$16 = $18 = 0` (16 bits), `LDA #64 / JSR C1/AF22 / CMP $1C / BEQ / BCS`: a roll of 0..99 at or below $1C -> `$16 = 1`,
    // `$18 = $1E`, C1/DBAA (category 1, the mask $1E). The damage stands. (Triple 73's third effect: `08 50 04`.)
    s[0x16] = 0; s[0x17] = 0; s[0x18] = 0; s[0x19] = 0;                   // EEF7-EEFB
    if (tgt < 0 || tgt >= 11) return dmg;
    int roll = battleRng(s, rom, 99);                                     // EEFD-EEFF
    if (roll > m1c) return dmg;                                           // EF02-EF06
    s[0x16] = 1; s[0x18] = (uint8_t)m1e;                                  // EF08-EF0E
    battleStatusInflict(h, tgt, 1, m1e);                                  // EF10 JSR C1/DBAA
    return dmg;
  }
  if (routine == 0x0C) {                                                  // C1/EFC3: a flag by a roll
    // `STZ $1A`, `LDA #64 / JSR C1/AF22 / CMP $1C / BCS`: below $1C -> `INC $1A`. Nothing else (the charm records that
    // name it -- Ayla's 2D, combo 51 -- run kind 06, whose C1/D3BF never reaches C1/DCFD).
    s[0x1A] = 0;                                                          // EFC3
    int roll = battleRng(s, rom, 99);                                     // EFC5-EFC9
    if (roll < m1c) s[0x1A] = 1;                                          // EFCC-EFD0
    return dmg;
  }
  if (routine == 0x12) {                                                  // C1/F132: instant death
    // The target's +0x19 bit 7 clear and a 0..99 roll at or below $1C -> `STZ $5E30,X / STZ $5E31,X` (its curHP 0, the
    // damage stands). Otherwise (F156-F186) the target leaves the action's masks -- `$AE58 = $AE95 | $AE99`, both
    // `&= ~(8000 >> $B1FD)` -- and `$AD89 = 0`. Then (F18B-F1C6) an empty $AE95 takes $AE99's highest bit, and with both
    // empty `$AE94 |= 40`. (Magus's Black Hole, tech 37: `12 28 00`.)
    if (tgt < 0 || tgt >= 11) return dmg;
    int tb = battleBlock(tgt), killed = 0;
    if (!(s[tb + 0x19] & 0x80)) {                                         // F133-F13B
      int roll = battleRng(s, rom, 99);                                   // F13D-F141
      if (roll <= m1c) { s[tb + 3] = 0; s[tb + 4] = 0; killed = 1; }      // F144-F151
    }
    if (!killed) {
      unsigned m95 = s[BR_PRIMARY_TARGET_MASK] | (s[BR_PRIMARY_TARGET_MASK + 1] << 8), m99 = s[BR_OTHER_TARGETS_MASK] | (s[BR_OTHER_TARGETS_MASK + 1] << 8);
      unsigned m58 = m95 | m99;
      s[BR_TARGET_MASKS_BEFORE_DROP] = (uint8_t)m58; s[BR_TARGET_MASKS_BEFORE_DROP + 1] = (uint8_t)(m58 >> 8);          // F15C-F162
      unsigned inv = (~(0x8000u >> (s[BR_FORMULA_TARGET] & 0x0F))) & 0xFFFF;         // F165-F171 (LSR $B1FD times, EOR FFFF)
      if (s[BR_FORMULA_TARGET] > 15) inv = 0xFFFF;
      s[0x2C] = (uint8_t)inv; s[0x2D] = (uint8_t)(inv >> 8);              // F174
      m95 &= inv; m99 &= inv;                                             // F176-F181
      s[BR_PRIMARY_TARGET_MASK] = (uint8_t)m95; s[BR_PRIMARY_TARGET_MASK + 1] = (uint8_t)(m95 >> 8);
      s[BR_OTHER_TARGETS_MASK] = (uint8_t)m99; s[BR_OTHER_TARGETS_MASK + 1] = (uint8_t)(m99 >> 8);
      dmg = 0;                                                            // F184-F186 `STX $AD89` (0)
    }
    unsigned m95 = s[BR_PRIMARY_TARGET_MASK] | (s[BR_PRIMARY_TARGET_MASK + 1] << 8), m99 = s[BR_OTHER_TARGETS_MASK] | (s[BR_OTHER_TARGETS_MASK + 1] << 8);
    if (!m95) {                                                           // F18B-F191
      unsigned b = 0x8000;
      while (b && !(m99 & b)) b >>= 1;                                    // F19B-F1A9
      if (m99 && b) {                                                     // F1AD-F1B3
        s[BR_PRIMARY_TARGET_MASK] = (uint8_t)b; s[BR_PRIMARY_TARGET_MASK + 1] = (uint8_t)(b >> 8);
        m99 ^= b; s[BR_OTHER_TARGETS_MASK] = (uint8_t)m99; s[BR_OTHER_TARGETS_MASK + 1] = (uint8_t)(m99 >> 8);
      } else s[BR_ACTION_HDR_FLAGS] |= 0x40;                                           // F1B8-F1C0
    }
    return dmg;
  }
  if (routine == 0x09) {                                                  // C1/EF14: down to one HP
    // `LDA #64 / JSR C1/AF22 / CMP $1C / BEQ / BCS`: a roll of 0..99 at or below $1C -> `$AD89 = curHP - 1` (DEC A,
    // 16 bits) and `$B1FC |= 01`.
    if (tgt < 0 || tgt >= 11) return dmg;
    int tb = battleBlock(tgt);
    int roll = battleRng(s, rom, 99);                                     // EF14-EF18
    if (roll > m1c) return dmg;                                           // EF1B-EF1F
    s[BR_FORMULA_FLAGS] |= 0x01;                                                    // EF30-EF35
    return ((s[tb + 3] | (s[tb + 4] << 8)) - 1) & 0xFFFF;                 // EF21-EF2A
  }
  if (routine == 0x06) {                                                  // C1/EE9F: a random status
    // `$1A = 64 / JSR C1/E76E` (C1/AF22 with A = $1A + 1: a roll of 0..100), then the mask by the roll: < 28 -> 04,
    // < 41 -> 80, < 5A -> 02, < 64 -> 40, else the roll itself (64); `$16 = 1` and C1/DBAA on the target. The damage
    // stands.
    if (tgt < 0 || tgt >= 11) return dmg;
    int r = battleRng(s, rom, 100);                                       // EE9F-EEA3
    int mask = r < 0x28 ? 0x04 : r < 0x41 ? 0x80 : r < 0x5A ? 0x02 : r < 0x64 ? 0x40 : r;   // EEAA-EEC8
    battleStatusInflict(h, tgt, 1, mask);                                 // EECA-EECC
    return dmg;
  }
  if (routine == 0x0F) {                                                  // C1/F0BD: clear bits of a target byte
    // `$1E ^= FF`, then `$5E2D + $B1F6 + $1C &= $1E`: the target's block byte +$1C loses the bits of $1E. The damage
    // stands.
    if (tgt < 0 || tgt >= 11) return dmg;
    s[(battleBlock(tgt) + m1c) & 0xFFFF] &= (uint8_t)~m1e;                // F0BD-F0D5
    return dmg;
  }
  if (routine == 0x0E) {                                                  // C1/F095: half the target's HP
    // `LDX $B1F6 / LDA $5E46,X / AND #80 / BNE` (the target's +0x19 bit 7: immune -> the damage stands); else
    // `LDA #64 / JSR C1/AF22 / CMP $1C / BEQ / BCS` -- a roll of 0..99 at or below $1C -> `$AD89 = curHP LSR`.
    if (tgt < 0 || tgt >= 11) return dmg;
    int tb = battleBlock(tgt);
    if (s[tb + 0x19] & 0x80) return dmg;                                  // F099-F09E
    int roll = battleRng(s, rom, 99);                                     // F0A0-F0A4
    if (roll > m1c) return dmg;                                           // F0A7-F0AB
    return (s[tb + 3] | (s[tb + 4] << 8)) >> 1;                           // F0AD-F0B6
  }
  if (routine == 0x11) {                                                  // C1/F10D: `LDA $1E / BNE`
    // $1E == 0 -> X = $B1F4 (the attacker); else X = $B1F6 (the target) and `$AEB0 + (X*2 >> 8) = 1`, `$AEB2 = 1`;
    // then `STA $5E31,X / STA $5E30,X` with A = 0: that combatant's curHP is 0 at once (the turn's frame). The
    // self-destruct: tech 7F's `$B2CC` 25 = CC:2A05[25] = `11 00 01` (enemies 38, 6F, 97, 98).
    int x = m1e ? (s[BR_TARGET_BLOCK_OFS] | (s[BR_TARGET_BLOCK_OFS + 1] << 8)) : (s[BR_ATTACKER_BLOCK_OFS] | (s[BR_ATTACKER_BLOCK_OFS + 1] << 8));
    if (m1e) { int y = ((x * 2) >> 8) & 0xFF; s[BR_DYING_MARK + y] = 1; s[BR_DEATH_SCAN_REQ] = 1; }
    if (x + 0x5E31 < 0x10000) { s[BR_CUR_HP + x] = 0; s[BR_CUR_HP + 1 + x] = 0; }
    return dmg;
  }
  if (routine == 3) {                                                     // C1/EDDA: more damage to a kind of target
    // `LDX $B1F6 / LDA $5E47,X / AND $1C / BEQ ->RTS`: the target's block byte +$1A sharing a bit with $1C -> $28 = $AD89,
    // $2A = $1E, C1/C90B ($2C = $28 * $2A), `REP #20 / LDA $2C / LSR A / STA $AD89`: the damage * $1E / 2 (16 bits).
    // (CC:2A05[0C] = `03 08 03`: x1.5 on the bit-3 kind -- leg 117's Crono, f1332 in loc 196.)
    if (tgt < 0 || tgt >= 11) return dmg;
    if (!(s[battleBlock(tgt) + 0x1A] & m1c)) return dmg;                  // EDDA-EDE2
    s[0x28] = (uint8_t)dmg; s[0x29] = (uint8_t)(dmg >> 8);               // EDE4-EDE7 LDX $AD89 / STX $28
    s[0x2A] = (uint8_t)m1e; s[0x2B] = 0;                                  // EDE9-EDEC LDA $1E / TAX / STX $2A
    battleMul16(s, 0);                                                    // EDEE JSR C1/C90B
    return (s[0x2C] | (s[0x2D] << 8)) >> 1;                               // EDF1-EDF6 REP #20 / LDA $2C / LSR A
  }
  if (routine == 1) return dmg;                                           // C1/EDB9: RTS
  if (routine == 5) {                                                     // C1/EE27: by the play clock's seconds (Wondershot)
    // `JSL C2/8002` = C2/84D2: the pad latch (not kept by this host's battle) and C2/85AE, the play clock, one tick
    // more. Then `$28` = the seconds `$0401`, `$2A = 10`, C1/C92A, and the remainder `$32` picks the scale (EE27-EE6C).
    // battle_tech_damage_type6.md, "Source notes".
    CtMenuClockTick(s);                                                   // EE27 JSL C2/8002 -> C2/85AE
    s[0x28] = s[BR_PLAY_CLOCK_SECONDS]; s[0x29] = 0;                                     // EE2B-EE2F
    s[0x2A] = 0x0A; s[0x2B] = 0;                                          // EE31-EE34
    battleDiv32(s, 0);                                                    // EE36 JSR C1/C92A
    int rem = s[0x32], d = dmg & 0xFFFF;                                  // EE39 LDA $32 (8-bit)
    if (rem == 0) {                                                       // EE3B BNE -> EE3D-EE49: C1/C1B2
      int y = d >> 3, t = y >> 3;                                         // C1B4-C1BB
      y = (y - t) & 0xFFFF; t >>= 1;                                      // C1BD-C1C5
      y = (y - t) & 0xFFFF; t >>= 3;                                      // C1C7-C1D1
      s[0x08] = (uint8_t)t; s[0x09] = (uint8_t)(t >> 8);                 // C1D1 STA $08
      y = (y - t) & 0xFFFF;                                               // C1D3-C1D5
      s[0x30] = (uint8_t)y; s[0x31] = (uint8_t)(y >> 8);                 // C1D7 STA $30
      return y;                                                           // EE47-EE49 LDX $30 / STX $AD89
    }
    if (rem < 3) return d >> 1;                                           // EE4E-EE58
    if (rem < 5) return d;                                                // EE60-EE64
    if (rem < 7) return (((s[0x00] | (s[0x01] << 8)) >> 1) + d) & 0xFFFF; // EE66-EE74
    if (rem < 9) return (d << 1) & 0xFFFF;                                // EE7C-EE86
    return (d * 3) & 0xFFFF;                                              // EE8E-EE98
  }
  if (routine == 4) {                                                     // C1/EDFD: more damage per empty seat
    // `$AD9A` = the seats 0-2 whose `$AEFF,X` is FF; `$28 = $AD9A + 1`, `$2A = $AD89`, C1/C90B, `$AD89 = $2C`.
    int n = 0;
    for (int x = 0; x < 3; x++) if (s[BR_ROSTER_ID + x] == 0xFF) n++;           // EDFD-EE10
    s[BR_EMPTY_SEAT_COUNT] = (uint8_t)n;
    s[0x28] = (uint8_t)(n + 1); s[0x29] = 0;                              // EE12-EE17
    s[0x2A] = (uint8_t)dmg; s[0x2B] = (uint8_t)(dmg >> 8);               // EE19-EE1C
    battleMul16(s, 0);                                                    // EE1E JSR C1/C90B
    return s[0x2C] | (s[0x2D] << 8);                                      // EE21-EE23
  }
  if (routine == 7) {                                                     // C1/EED0: a status on a kind of target
    // `$16 = $18 = 0` (16 bits), `LDA #64 / JSR C1/AF22 / CMP #50 / BEQ / BCS`: a roll of 0..99 at or below 80, then the
    // target's block byte +$1A sharing a bit with $1C -> `$16 = 1`, `$18 = $1E`, C1/DBAA. The damage stands.
    s[0x16] = 0; s[0x17] = 0; s[0x18] = 0; s[0x19] = 0;                   // EED0-EED4
    if (tgt < 0 || tgt >= 11) return dmg;
    int roll = battleRng(s, rom, 99);                                     // EED6-EED8
    if (roll > 0x50) return dmg;                                          // EEDB-EEDF
    if (!(s[battleBlock(tgt) + 0x1A] & m1c)) return dmg;                  // EEE1-EEE9
    s[0x16] = 1; s[0x18] = (uint8_t)m1e;                                  // EEEB-EEF1
    battleStatusInflict(h, tgt, 1, m1e);                                  // EEF3 JSR C1/DBAA
    return dmg;
  }
  if (routine == 0x13) {                                                  // C1/F1C7: more on a critical
    // `LDA $AE9B / BIT #80 / BEQ`: the hit is a critical (C1/ED89's flag) -> $1E == 1 ? `$AD89 = 270F` : the damage * 2
    // (C1/C90B, `$2A = 2`).
    if (!(s[BR_ACTION_CRIT] & 0x80)) return dmg;                                  // F1C7-F1CC
    if (m1e == 1) return 0x270F;                                          // F1CE-F1D2 -> F1E8
    s[0x28] = (uint8_t)dmg; s[0x29] = (uint8_t)(dmg >> 8);               // F1D4-F1D7
    s[0x2A] = 2; s[0x2B] = 0;                                             // F1D9-F1DC
    battleMul16(s, 0);                                                    // F1DE JSR C1/C90B
    return s[0x2C] | (s[0x2D] << 8);                                      // F1E1-F1E3
  }
  if (routine == 0x10) {                                                  // C1/F0D9: by the attacker's HP
    // `$28` = the attacker's curHP (`LDX $B1F4 / LDA $5E30,X`), `$2A = 10`, C1/C92A; `$28` = its remainder `$32`,
    // `$2A = $AD89`, C1/C90B; `$28 = $2C`, `$2A = $1E`, C1/C92A; `$AD89 = $2C`.
    int x = s[BR_ATTACKER_BLOCK_OFS] | (s[BR_ATTACKER_BLOCK_OFS + 1] << 8);
    if (x + 0x5E31 >= 0x10000) return dmg;
    s[0x28] = s[BR_CUR_HP + x]; s[0x29] = s[BR_CUR_HP + 1 + x];                    // F0DA-F0E2
    s[0x2A] = 0x0A; s[0x2B] = 0;                                          // F0E7-F0EA
    battleDiv32(s, 0);                                                    // F0EC JSR C1/C92A
    s[0x28] = s[0x32]; s[0x29] = s[0x33];                                 // F0EF-F0F1 LDX $32 / STX $28
    s[0x2A] = (uint8_t)dmg; s[0x2B] = (uint8_t)(dmg >> 8);               // F0F3-F0F6
    battleMul16(s, 0);                                                    // F0F8 JSR C1/C90B
    s[0x28] = s[0x2C]; s[0x29] = s[0x2D];                                 // F0FB-F0FD
    s[0x2A] = (uint8_t)m1e; s[0x2B] = 0;                                  // F0FF-F102
    battleDiv32(s, 0);                                                    // F104 JSR C1/C92A
    return s[0x2C] | (s[0x2D] << 8);                                      // F107-F109
  }
  if (routine == 0x0D && !(m1c & 0x80)) {                                 // C1/F036 without its bit-7 arm (below: traced)
    // `LDA $1C / BIT #40 / BEQ`: the target's block bytes +$1D &= C0, +$1E = 0, +$1F &= C2 (statuses cleared). The
    // damage stands.
    if (!(m1c & 0x40) || tgt < 0 || tgt >= 11) return dmg;               // F073-F077
    int tb = battleBlock(tgt);
    s[tb + 0x1D] &= 0xC0; s[tb + 0x1E] = 0; s[tb + 0x1F] &= 0xC2;         // F079-F091
    return dmg;
  }
  if (routine == 2) {                                                     // C1/EDBA
    return battleMulDivWide(s, dmg, m1c, m1e, 0);                         // EDBA-EDD9 (the carry: C1/EB43's ASL, clear)
  }
  if (routine == 10) {                                                    // C1/EF39
                                                                          // $B190 (el): the tech's or the action's
    int k = (el & 0x80) ? 0 : (el & 0x40) ? 1 : (el & 0x20) ? 2 : (el & 0x10) ? 3 : -1;
    if (k < 0 || tgt < 0 || tgt >= 11) return dmg;                       // C1/EF58 BEQ -> RTS
    int r = s[battleBlock(tgt) + 0x3F + k];                               // C1/EF71 LDA $5E6C,X
    if (r & 0x80) s[BR_FORMULA_FLAGS] |= 0x40;                                      // C1/EF77-EF80
    int div = r & 0x3F;
    if (r & 0x40) div = (div - 2) & 0xFF;                                 // C1/EF8B-EF98
    // A resistance of 0 nulls the hit (C1/C92A's zero divisor; battle_tech_effects_census.md sec. 8). The multiply is
    // `STA $2A` alone, 8 bits: `$2B` is 0 there, left so by C1/EB28's multiply or C1/EDD1's divide.
    return battleMulDivWide(s, dmg, 4, div, (r & 0x40) && (r & 0x3F) >= 2);   // C1/EF9B-EFB8 ($B2CF = 4; the carry: EF96's SBC)
  }
  if (getenv("CT_BATTLE_TRACE"))
    fprintf(stderr, "techfx UNPORTED extra-effect b2cc=%02X routine=%d (C1/FA61) -- damage left as computed\n", b2cc, routine);
  return dmg;
}
// C1/D7C4 (an enemy tech, CC/6FCA -> CC/7AC9) / C1/D8D1 (an attack, CC/88CA -> CC/89C6) -- the enemy's command run
// through the effect kinds (D874-D893, `JSR ($D9D7,X)`, the PCs' own table), one id (D816), then D896-D8C1 and D8C4
// `$B18E..$B191 = 0`. battle_status_pipeline.md, "Source notes".
static void battleCombineEB68(uint8_t* s, int n);
static int battleKindRun(CtBattleHost* h, int kind, int seat, int magic, const char* tag, int id, int k, int eff);
static void battleShowRecordPut(uint8_t* s, int cmb, int value, int kind);   // C1/E89F's record (below)
void battleEnemyExecute(CtBattleHost* h, int atk, int n, const int* list) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  battleStageAtkHeader(h, atk);                                   // C1/D7C4 / C1/D8D1 up to the kind dispatch
  if (n < 1) n = 1; if (n > 8) n = 8;
  h->actTgtN = n;
  for (int vi = 0; vi < 8; vi++) { h->actTgtList[vi] = vi < n ? list[vi] : 0; h->actTgtVal[vi] = 0; h->actTgtApply[vi] = 0; }
  for (int vi = 0; vi < n; vi++) s[BR_RESOLVED_TARGETS + vi] = (uint8_t)list[vi];   // the victim list the kinds walk
  s[BR_RESOLVED_TARGET_COUNT] = (uint8_t)n; s[BR_RESOLVED_TARGET_COUNT_SAVED] = (uint8_t)n;                 // (D7FC-D806)
  int tgt = list[0];
  h->actValue = 0;
  if (!rom || s[BR_EFFECT_REC_ID] == 0xFF) return;                          // D81D / D92A: no id -> no effect
  int cls2 = (s[BR_ENEMY_TURN_OP] == AIT_TECH);
  unsigned rec = (cls2 ? ROM_CLS2_ACT_REC : ROM_ENEMY_ACT_REC) + s[BR_ACTION_REC_INDEX] * 11u;
  s[BR_ENEMY_ACTION_REC_BYTE2] = CtRomByte(rom, 0x400000L, (long)(rec + 2));                                       // D874-D878
  s[0xAE4F] = 0;                                                  // D87D
  for (int i = 0; i < 11; i++) s[BR_WEAPON_EFFECT_STRUCK + i] = 0;                 // D880-D886
  int kind = s[BR_ATTACK_HEADER];
  if (kind == 3) {                                                // C1/D2DE, last victim first (E9B8 / `DEC $AD8D`)
    int anyHit = 0;
    for (int vi = n - 1; vi >= 0; vi--) {
      int t = list[vi];
      h->actMiss = 0;
      int d = battleD2DE(h, atk, t);
      h->actTgtVal[vi] = d; h->actTgtApply[vi] = !h->actMiss;
      if (!h->actMiss) anyHit = 1;                                // (the records: C1/E904 / C1/DE6A, staged inside)
      if (s[BR_FORMULA_FLAGS] & 0x02) break;                                // D357-D35D
    }
    h->actMiss = !anyHit;
    if (n == 1) h->actTgtApply[0] = 1;                            // (one victim: the miss is actMiss)
    h->actValue = h->actTgtVal[0];
  } else {
    s[BR_CURRENT_ACTOR] = (uint8_t)atk;
    h->actMiss = 0;
    if (!battleKindRun(h, kind, atk, s[battleBlock(atk) + 0x39], "enemyfx act", s[BR_ACTION_REC_INDEX], 0, s[BR_EFFECT_REC_ID])) {
      if (getenv("CT_BATTLE_TRACE"))
        fprintf(stderr, "enemyfx f%d atk=%d act=%02X kind %d NOT PORTED (C1/D9D7)\n", h->frames, atk, s[BR_ACTION_REC_INDEX], kind);
    }
    h->actValue = h->actTgtVal[0];
  }
  if (!((s[BR_HIT_RESULT] & 0x80) && (CtRomByte(rom, 0x400000L, (long)(rec)) & 0x80))) {               // D896-D8A8
    s[BR_EFFECT_INDEX]++; s[BR_EFFECT_INDEX_TWIN]++;                                     // D8AA-D8AD
    int c = CtRomByte(rom, 0x400000L, (long)(rec)) & 7;                                         // D8B1-D8C1
    if (c) battleCombineEB68(s, c);
  }
  s[BR_HIT_BY_STAGE] = s[BR_HIT_BY_STAGE + 1] = s[BR_HIT_BY_STAGE + 2] = s[BR_HIT_BY_STAGE + 3] = 0;              // D8C4-D8CD
}
// The demo's command is decoded and run in the same call (C1/8588 -> C1/B725 -> C1/8592 -> C1/85C2 -> C1/B967, see
// battleDemoTurn), so it does not wait out the menu path's latency (CT_BATTLE_DISPATCH_LAT): it opens as C1/4058 does.
// Under the rule C1/BA33's staging costs no frame, so the cursor find -> `$A013 = 1` is the two waits (C1/405F,
// C1/40A0). disasm/notes/battle_boot_turns.md.
#define CT_DEMO_STAGING_SPILL 1   // C1/B967's staging spill in the real-time model, used only without the rule
void battleCommitDemoTech(CtBattleHost* h, int seat, int techId, int tgt) {
  if (h->schedN < 3) {
    h->schedAtk[h->schedN] = seat; h->schedTgtSlot[h->schedN] = (tgt >= 3) ? tgt - 3 : -1;
    h->schedTech[h->schedN] = techId; h->schedItem[h->schedN] = 0; h->schedItemTgt[h->schedN] = -1;
    h->schedVoid[h->schedN] = 0; h->schedN++;
  }
  h->demoOpenAt = h->frames + (battleRuleNmiOnHold() ? 0 : CT_DEMO_STAGING_SPILL);   // C1/4058 -> C1/405B JSL CC/F06B
  h->demoDispatchAt = h->demoOpenAt + 2;                            // C1/40A6 INC $A013, after C1/405F's and C1/40A0's waits
  battleTrace(h, "demo-commit-tech");
  battleTechTrace(h, "demo-commit-tech", seat);
}
// Item restore delta (battle_items_nonhp.md sec. 1/2): the HP heal and the MP restore share one pipeline -- a negative
// delta staged into $B328 (writer C1/EC2F) and applied at the span end.
// The ShowDamage records drawn by ops 0x50-0x55: one 4-byte record per combatant at C1/E89F's index `$B1FD * 4 +
// $AD9B * 0x2C`; FD/ACEE zeroes $AD9B and all 0xB0 bytes at every command's dispatch and when the action closes.
void battleShowRecordsClear(uint8_t* s) {                  // FD/ACEE
  s[BR_POPUP_SET] = 0; memset(s + BR_POPUP_REC_VALUE, 0, 0xB0);
}
static void battleShowRecordPut(uint8_t* s, int cmb, int value, int kind) {   // C1/E89F + the kind/value stores
  if (cmb < 0 || cmb >= 11) return;
  int x = cmb * 4 + s[BR_POPUP_SET] * 0x2C;
  if (x + 2 >= 0xB0) return;
  s[BR_POPUP_REC_VALUE + x] = (uint8_t)value; s[BR_POPUP_REC_VALUE + 1 + x] = (uint8_t)(value >> 8); s[BR_POPUP_REC_KIND + x] = (uint8_t)kind;
}
// The records of an attack or a tech, victim by victim, from the values the dispatch computed: a miss is kind 5 with
// value 0 (C1/E904-E90D), a restore kind 1 (C1/DD9E, the heal delta is negative in this engine), damage kind 3
// (C1/DE6A, the value $AD89).
void battleShowRecordsHits(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (h->actMiss) { battleShowRecordPut(s, h->actTgtList[0], 0, 5); return; }   // (actTarget is set after this)
  for (int vi = 0; vi < h->actTgtN && vi < 8; vi++) {
    int v = h->actTgtVal[vi];
    battleShowRecordPut(s, h->actTgtList[vi], v < 0 ? -v : v, v < 0 ? 1 : 3);
  }
}
static void battleRestoreDA37(CtBattleHost* h, int tgt, int v16, int v18, int v1A, int* hp, int* mp);   // (the executor's)
static void battleCureDB5E(CtBattleHost* h, int tgt, int v16);
static int battleStatusInflict(CtBattleHost* h, int tgt, int cat, int mask);
// C1/BF46, the item's effect, chosen by CC/05CC[$B18C*4] byte 0 (C1/BF46-BF76): bit 7 C1/D490 restore, bit 2 C1/D4AD
// cure, bit 6 C1/D4D6 status, each looping the victim list $AD8E / $AD8D (C1/C1DD), last victim first. Per victim:
// actTgtVal = the HP change (negative = restored), actTgtMp = the MP restored. battle_items_nonhp.md, "Source notes".
static void battleLastHitD508(uint8_t* s, int tgt);                // (the executor's, below)
static void battleSelAttackerE9A3(uint8_t* s);
static int battleSelTargetE9B8(uint8_t* s);
int battleComputeItemEffect(CtBattleHost* h, int tgt, int itemId) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  int n = h->actTgtN;
  if (n < 1) { n = 1; h->actTgtList[0] = tgt; }
  if (n > 8) n = 8;
  for (int vi = 0; vi < 8; vi++) { h->actTgtVal[vi] = 0; h->actTgtMp[vi] = 0; h->actTgtApply[vi] = 0; }
  h->actItemMp = 0; h->actItemMpAmt = 0;
  int sub = (itemId >= 0xBC) ? itemId - 0xBC : 0;
  if (!rom || sub <= 0 || tgt < 0 || tgt >= 11) return 0;
  const uint8_t* r = CtRomPtr(rom, 0x400000L, ROM_ITEM_AMOUNT_TBL + (long)sub * 4, 4);
  s[BR_ACTION_REC_INDEX] = (uint8_t)sub;                                      // C1/BAAA-BAB0 `SBC #BC / STA $B18C`
  for (int vi = 0; vi < n; vi++) s[BR_RESOLVED_TARGETS + vi] = (uint8_t)h->actTgtList[vi];   // C1/C1DD's list
  s[BR_RESOLVED_TARGET_COUNT] = (uint8_t)n;
  battleSelAttackerE9A3(s);                                      // D490 / D4AD / D4D6 JSR C1/E9A3
  for (; s[BR_RESOLVED_TARGET_COUNT] > 0; s[BR_RESOLVED_TARGET_COUNT]--) {
    int vi = s[BR_RESOLVED_TARGET_COUNT] - 1, t = battleSelTargetE9B8(s);          // JSR C1/E9B8
    int hp = 0, mp = 0;
    if (r[0] & 0x80) {                                           // C1/D490: restore
      battleRestoreDA37(h, t, r[3] & 0x3F, r[2] & 0x0F, r[1], &hp, &mp);
    } else if (r[0] & 0x04) {                                    // C1/D4AD: cure / revive
      battleCureDB5E(h, t, r[3]);                                //   D4B3-D4B6 (C1/D1F9 $16 = +3)
      if (r[3] & 0x40) battleRestoreDA37(h, t, r[3] & 0x3F, r[2] & 0x0F, r[1], &hp, &mp);   // D4B9-D4C2
    } else if (r[0] & 0x40) {                                    // C1/D4D6: status
      battleStatusInflict(h, t, r[1], r[2]);                     //   D4DC-D4DF (C1/D20A + C1/DBAA)
      s[BR_HIT_RESULT] = 0;                                             //   D4E2-D4E4
    }
    battleLastHitD508(s, t);                                     // JSR C1/D508
    h->actTgtVal[vi] = hp; h->actTgtMp[vi] = mp; h->actTgtApply[vi] = 1;
  }
  s[BR_HIT_RESULT] = 0;                                                 // D4A7 / D4D0
  // The single victim's lanes as the span end and the traces read them: an HP restore is the delta (with the MP half
  // beside it -- the Elixir), a pure MP restore the MP lane.
  int hp0 = h->actTgtVal[0], mp0 = h->actTgtMp[0], delta = 0;
  if (hp0) { h->actItemMp = 0; delta = hp0; h->actItemMpAmt = mp0; }
  else if (mp0) { h->actItemMp = 1; delta = -mp0; }
  return delta;                                                  // apply span-end: curRes -= delta = +amount, clamp
}

// The counter path's arm, as the ROM decides it (C1/8626-8704; the turn it then runs is battleOpenAction's reactive
// dispatch): $B2C0, the demo and chaos vetoes (C1/8640, C1/8657), then the victims' block-2 conditions (C1/8671-8704,
// C1/8749) and C1/8780 JSR C1/8CF9. So a miss can provoke a counter. disasm/notes/battle_counter_gating.md.
void battleCounterArmROM(CtBattleHost* h, int n, const int* list) {
  uint8_t* s = h->mem; long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  int a = h->actAttacker;
  if (!rom || n <= 0 || a < 0 || a >= 11) return;
  int first = list[0] & 0xFF;
  int b2c0;
  if (battleIsPc(a)) b2c0 = first >= 3;                                  // C1/BB2D / BC4A / C011
  else {
    b2c0 = first >= 3 && first != 0xFF && !(s[BR_ENEMY_ACTION_REC_BYTE2] & 0x08);          // C1/8E8C-8E9C
    if (b2c0) s[BR_ENEMY_ACTION_REC_BYTE2] = 0;                                             // C1/8EA3
  }
  // ($B2C0 lives through the loop only: every way out goes through C1/881C, whose 881F STZ $B2C0 precedes the eval.
  //  The port defers each counter's walk, which sets it for itself -- battleCounterTurn.)
  s[BR_COUNTER_ARMED] = 0;
  if ((s[BR_BATTLE_FLAGS] & 0x20) || !b2c0) return;                               // C1/8640-8654
  if (a >= 3 && (s[battleBlock(a) + 0x1E] & 0x04)) return;               // C1/8657-866E
  h->ctrLoopDue = 1;                                                     // (the loop runs, whoever is on its list: C1/8809)
  // The victims are the ROM's list, $AD8E copied into $B3AC (C1/8629-8635), not the action's own: an enemy's turn on a
  // header (C1/8E47 -> C1/AC57 with $AECC's bit-7 form, C1/AC2A) skips the $AD8E copy, so its list stays FF and nobody
  // counters (e.g. a guard calling a second guard, header 04 02 7D).
  for (int k = 0; k < 8; k++) {                                          // C1/8671-8814
    int v = s[BR_RESOLVED_TARGETS + k];
    if (v < 3 || v == 0xFF || v >= 11) continue;                         // C1/8685-8690
    int slot = v - 3;
    // (The loop's per-victim gates -- a fallen one only for its block 2's condition 20, C1/8694-86C6, and C1/86FF's
    //  status byte -- come after the handler's sweep C1/8626, which the port's close runs after this arm: they are
    //  battleCounterDecode's, at the victim's turn in the loop.)
    h->enCounterDelay[slot] = CT_BATTLE_COUNTER_DELAY;                   // its block 2 runs (battleReactiveCounterTick)
    h->enCounterBy[slot] = a; h->enCounterK[slot] = k;                   // $B3B7, $B315
    h->enCounterWait[slot] = 0;                                          // decoded on the close's frame, after a PC's hit
                                                                         //   too (gato_press_action, the rule: c551)
  }
}
// The HP write itself (C1/EC99-ED17 for one combatant) with the deaths it causes: curHP -= dmg, then death or the maxHP
// clamp. Called by C1/EC7F (battleApplySlotsEC7F) for every slot it writes -- an action's span end, a status action's
// close (poison, the 1-HP drain); the when-hit counter is armed apart (battleCounterArm).
void battleApplyHpED1A(CtBattleHost* h, int tgt, int dmg) {
  uint8_t* s = h->mem; int tb = battleBlock(tgt);
  int curHP = s[tb + 3] | (s[tb + 4] << 8), maxHP = s[tb + 5] | (s[tb + 6] << 8);
  curHP -= dmg;                                                  // apply $5E30,X -= $B328,Y (C1/EC99)
  if (curHP <= 0) {                                              // death (C1/ECC7-ED6B)
    curHP = 0;
    s[tb + 0x1D] |= 0x80;                                        // dead flag block+0x1D bit7 (C1/ED04 ORA #80)
    if (battleIsPc(tgt)) {
      // (No pose here: C1/ECDB-ED15 sets the dead flag and nothing else. The fallen pose D1:5F42[cid * 4 + facing] has
      //  three readers, C1/4163 / 4184 / 41A5 -- the action close's walk of the doomed seats, C1/414E-41AC.)
      // (The fallen PC's gauge goes empty in the dead-flag sweep's PC arm, C1/B392 `$9F22 = $99DD = $AFAB = $B158` --
      //  battleDeadFlagOne; a lifeline revive takes that arm's place.) battle_pc_pose_ladder.md, "Source notes".
    } else {
      s[BR_ENEMY_ALIVE_ID + (tgt - 3)] = 0xFF;          // enemy: clear the alive list (C1/B2C3 / FD/ABA2) -- the delist
                                              //   timing (targeting, AI and victory all read $AF02).
      // battle_results_window.md P3.1: accumulate this kill's reward record CC/5E00+id*7 into the running
      // fight totals (FD/ABD2, reached via JSL FD/ABA2 from the death path). XP/Gold/TP add; the drop (rec+4)
      // rolls into a deduped 3-slot list ($B2A7), granted to the inventory at victory (fieldBattleFinish).
      { long rl = 0; const uint8_t* rr = CtBattleRom(&rl);
        uint8_t eid = s[tb + 0];
        if (rr && rl >= (long)(ROM_REWARD_TBL + 256 * 7)) {
          const uint8_t* rec = CtRomPtr(rr, rl, ROM_REWARD_TBL + (long)eid * 7, 7);
          h->rewXp += rec[0] | (rec[1] << 8);                 // +0..1 XP (u16) -> $B28C
          h->rewGp += rec[2] | (rec[3] << 8);                 // +2..3 Gold (u16) -> $B2A5
          h->rewTp += rec[6];                                 // +6 TP (u8) -> $B2DB
          // The drop (battle_drop_charm.md; FD/AC08-AC4B) is granted when: (a) rec+4 != 0 (FD/AC0C); (b) rec+4 != rec+5,
          // else the guaranteed arm below (FD/AC10-14); (c) $AE5D[slot] bit 6, the "has drop" flag the boot sets
          // (FD/AC16-AC1D); (d) rand(0..99) < 0x5A on the main $26 stream (FD/AC21), rolled before the dedup (FD/AC2D).
          if (rec[4] != 0 && rec[4] != rec[5] && (s[BR_ENEMY_LOOT_FLAGS + ((tgt - 3) & 7)] & 0x40))   // (a)+(b)+(c)
            battleRollDrop(h, rec[4]);
          // Drop == charm (and nonzero): the guaranteed list. FD/AC10 `CMP $CC5E05,X / BEQ ->FD/AC4D`; FD/AC4D-AC6A
          // walks $B2AA[0..2] with a dedup and stores with no $AE5D gate and no roll. $B2AA is $B2A7+3: one 6-slot
          // array (rolled half, then guaranteed half) that the victory grant loop (C1/8408, X = 0..5) walks whole.
          else if (rec[4] != 0 && rec[4] == rec[5] &&
                   h->charmPendN < (int)(sizeof h->charmPend / sizeof h->charmPend[0]))
            h->charmPend[h->charmPendN++] = rec[4];
        } }
      // The death is a nameable moment (CT_BATTLESHOT_ON anchors), fired before the stand-vs-dissolve branch so
      // "death#N" counts deaths (a tech can kill several enemies in one strike, or none).
      battleTrace(h, "death");
      // The death sound (disasm/notes/battle_enemy_anim_script.md 8.5): CD/0043 waits until $CCEA == 0, then posts
      // `LDA #95 / JSR CD/3B71`. Armed here, fired by battleDeathSfxTick. Not in a demo battle: the post-action death
      // scan C1/AC75 skips it on $2989 bit 5; the HP, the dead flag, the delist and the rewards above stay.
      if (s[BR_BATTLE_FLAGS] & 0x20) { if (tgt >= 3 && tgt < 11) h->deadNoCmd[tgt - 3] = 1; }
      else {
      // The death routine is gated by CF/FE20 itself. The scan runs CD/0024 (CD/0043: the #95 death sound, the recolor,
      // the dissolve) only when CF/FE28 `LDA $9FF7,X / BNE`, CF/FE36 `LDA $99B5,X / BEQ` and CF/FE48 `LDA $29C6,Y /
      // AND #40 / BNE` (Y = slot * 12: the staged record's byte +7) all let it through. The first two jump to FE7B
      // `STZ $96F5,X` (presence cleared: gone), the third to FE7E (nothing: the corpse stands, e.g. GATO, +7 = 0x42).
      int dslot = tgt - 3;
      int scanRuns = !s[BR_HIDDEN + tgt] && s[BR_OBJ_PRIORITY + tgt] && !(s[BR_ENEMY_STAGE_REC + 7 + dslot * 12] & 0x40);
      int scanStands = !s[BR_HIDDEN + tgt] && s[BR_OBJ_PRIORITY + tgt] && (s[BR_ENEMY_STAGE_REC + 7 + dslot * 12] & 0x40);
      if (tgt >= 3 && tgt < 11) h->idleDeathPose[tgt - 3] = BT_IDLEPUB(h, tgt - 3);   // the pose on screen at death
      if (getenv("CT_BATTLE_TRACE") && tgt >= 3 && tgt < 11)
        fprintf(stderr, "battledeath f%d slot=%d rec7=%02X 9FF7=%02X 99B5=%02X scan=%s sfx=%d\n", h->frames, dslot,
                s[BR_ENEMY_STAGE_REC + 7 + dslot * 12], s[BR_HIDDEN + tgt], s[BR_OBJ_PRIORITY + tgt],
                scanRuns ? "runs (CD/0024)" : scanStands ? "stands (FE7E)" : "cleared (FE7B)", h->deathSfxDue[dslot]);
      // CF/FE2D-FE33 for a death with no routine: CF/FE20 runs from C1/AC75, behind C1/881C, i.e. after the close's counter
      // loop (C1/8686) -- whose condition 20 (C1/97AB, a fallen enemy's block 2) reads the death byte `$AEB3,slot` these
      // stores clear. Masa & Mune's fallen counter 7F (leg 67) needs it still set. Run once the counters' actions are
      // over (battleTickBody, battleCounterPhase).
      if (tgt >= 3 && tgt < 11 && !scanRuns) gDeathScanPend[tgt] = 1;   // (a routine's: at its start, battleDeathRoutineStart)
      if (!scanRuns && !scanStands) s[BR_PRESENT + tgt] = 0;   // FE7B STZ $96F5,X: the presence cleared -- no routine, no corpse
      else if (scanStands) {                  // FE7E: no routine -> the corpse stands undissolved (GATO, X5)
        h->deadStanding[tgt - 3] = 1;
        h->deadStandFrame[tgt - 3] = (uint32_t)CtBattleRenderClock(h);   // battle_gato_idle_victory.md D.2: latch the idle
      } else {                                              //   clock on the death-frame pose (render freezes it)
        h->dissolveActive[tgt - 3] = 1;       // standard dither-dissolve, every such death incl. the fight-ender
        h->dissolveStep[tgt - 3] = 0;         // queued: drawn intact until its routine starts (battleDeathRoutineStart)
      }
      }                                                  // (the demo gate)
    }
  } else if (curHP > maxHP) curHP = maxHP;                       // else clamp to maxHP (C1/ED17)
  s[tb + 3] = (uint8_t)curHP; s[tb + 4] = (uint8_t)(curHP >> 8);
}

// The charm roll C1/E9D5 (battle_drop_charm.md), reached from the D306 hit tail (1D34C) when $AE4D bit 1 is set; only
// Ayla's Charm sets it. CT_BATTLE_CHARMTEST forces it. Grants through C1/D005 add-item. Not ported: an id >= 0xBC,
// which the ROM routes to FD/B655. $B3BF: 0xFE missed, 0xFF no item, else incremented per granted item.
int battleCharmRoll(CtBattleHost* h, int atk, int tgt, int chance) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rr = CtBattleRom(&rl);
  s[BR_STEAL_MARKER] = 0;                                                 // 1E9D5 STZ $B3BF (roll marker = 0)
  // Note: no check covers this line; the only charm check attacks with Crono. It needs a fixture with Ayla attacking.
  if (s[battleBlock(atk) + 0x2A] == 0xA5) chance *= 3;          // Ayla's Charm signature -> triple the chance (1E9E2)
  int roll = battleRng(s, rr, 99);                              // rand(0..99), $26 stream (1E9F0 C1/AF22)
  int eid = (!battleIsPc(tgt)) ? s[battleBlock(tgt) + 0] : -1;  // enemy id (AF0A[tgt] = block+0) -> reward record
  int itemId = 0, slot = tgt - 3;
  if (roll > chance) {                                          // miss: roll > chance (1E9F9 $B3BF = 0xFE, BRA end)
    s[BR_STEAL_MARKER] = 0xFE;
  } else if (battleIsPc(tgt) || slot < 0 || slot >= 8) {        // charm targets enemies (PC target -> no item)
    s[BR_STEAL_MARKER] = 0xFF;
  } else {                                                       // success: pick and grant the target's charm/drop item
    const uint8_t* rec = (rr && rl >= (long)(ROM_REWARD_TBL + 256 * 7)) ? CtRomPtr(rr, rl, ROM_REWARD_TBL + (long)eid * 7, 7) : 0;
    if (rec) {
      if (rec[5] != 0 && !(h->charmTaken[slot] & 1)) { h->charmTaken[slot] |= 1; itemId = rec[5]; }        // bit7: charm rec+5
      else if (rec[4] != 0 && !(h->charmTaken[slot] & 2)) { h->charmTaken[slot] |= 2; itemId = rec[4]; }   // bit6: drop rec+4
    }
    if (itemId == 0) { s[BR_STEAL_MARKER] = 0xFF; }                      // rolled ok but no available item (1EA67 $B3BF=0xFF)
    else {                                                       // C1/D005 add-item: match-or-append into $2400/$2500, cap 99
      int free = -1, match = -1;
      for (int i = 0; i < 0xF2; i++) { if (s[BR_INVENTORY_ID + i] == itemId) { match = i; break; } if (s[BR_INVENTORY_ID + i] == 0 && free < 0) free = i; }
      int i = (match >= 0) ? match : free;
      if (i >= 0) { int cnt = (match >= 0) ? s[BR_INVENTORY_COUNT + i] : 0; if (cnt < 99) cnt++;
                    s[BR_INVENTORY_ID + i] = (uint8_t)itemId; s[BR_INVENTORY_COUNT + i] = (uint8_t)cnt; }
      s[BR_STEAL_MARKER]++;                                              // granted (1EA35 / 1EA4B INC $B3BF)
    }
  }
  if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battle-charm atk%d tgt%d eid%02X roll=%d<=%d item%02X B3BF=%02X\n",
                                         atk, tgt, eid & 0xFF, roll, chance, itemId, s[BR_STEAL_MARKER]);
  return s[BR_STEAL_MARKER];
}

// The physical status rider (battle_status_pipeline.md O1), from the D306 hit tail: C1/D338 `LDA $AE4D / AND #04`,
// C1/D33F JSR C1/D14F, C1/D342 JSR C1/E976 (rand(0..99) on $26, category 1 forced, JSR C1/DBAA).
// C1/E006 -- a landed status's timer, per category and mask bit (X = the target, Y = its block); the ticker is
// battleTimerPass (C1/8231), each expiry battleStatusHandler (C1/B92D). Table: the note's "Source notes".
static void battleStatusTimerE006(uint8_t* s, int tgt, int cat, int mask) {
  if (tgt < 0 || tgt >= 11) return;
  int x = tgt, tb = battleBlock(tgt);
  if (cat == 1) {
    if      (mask & 0x80) { s[BR_COUNTDOWN_TIMER + x] = s[BR_COUNTDOWN_RELOAD + x]; s[BR_COUNTDOWN_FLAG + x] = 1; }
    else if (mask & 0x40) { s[BR_COUNTDOWN_TIMER + 0xB + x] = (uint8_t)(s[BR_COUNTDOWN_RELOAD + 0xB + x] + s[tb + 0x37]); s[BR_COUNTDOWN_FLAG + 0xB + x] = 1; }
    else if (mask & 0x20) { s[BR_COUNTDOWN_TIMER + 0x16 + x] = s[BR_COUNTDOWN_RELOAD + 0x16 + x]; s[BR_COUNTDOWN_FLAG + 0x16 + x] = 1; }
    else if (mask & 0x10) { s[BR_COUNTDOWN_TIMER + 0x58 + x] = s[BR_COUNTDOWN_RELOAD + 0x58 + x]; s[BR_COUNTDOWN_FLAG + 0x58 + x] = 1; }
  } else if (cat == 3) {
    if      (mask & 0x80) { s[BR_COUNTDOWN_TIMER + 0x21 + x] = s[BR_COUNTDOWN_RELOAD + 0x21 + x]; s[BR_COUNTDOWN_FLAG + 0x21 + x] = 1; }
    else if (mask & 0x40) { s[BR_COUNTDOWN_TIMER + 0x2C + x] = s[BR_COUNTDOWN_RELOAD + 0x2C + x]; s[BR_COUNTDOWN_FLAG + 0x2C + x] = 1; }
  } else if (cat == 4) {
    if      (mask & 0x40) { s[BR_COUNTDOWN_TIMER + 0x37 + x] = s[BR_COUNTDOWN_RELOAD + 0x37 + x]; s[BR_COUNTDOWN_FLAG + 0x37 + x] = 1; }
    else if (mask & 0x20) { s[BR_COUNTDOWN_TIMER + 0x63 + x] = s[BR_COUNTDOWN_RELOAD + 0x63 + x]; s[BR_COUNTDOWN_FLAG + 0x63 + x] = 1; }
  }
}
// C1/DBAA -- inflict: category $16 (block +0x1D + cat), mask $18. Returns the $16 it leaves: 0 when inflicted or
// blocked, 1 on a category-1 immunity (which also sets $40 = 80, C1/DC5F), FF passed through untouched.
// Per-category arms DBC0-DC57: battle_status_pipeline.md, "Source notes".
static int battleStatusInflict(CtBattleHost* h, int tgt, int cat, int mask) {
  uint8_t* s = h->mem;
  if (cat == 0xFF) return 0xFF;                                   // DBAD CMP #FF -> DC63
  if (tgt < 0 || tgt >= 11) return 0;
  int tb = battleBlock(tgt);
  if (cat <= 2) {
    if (s[tb + 0x22 + cat] & mask) {                              // DBCC-DBD1: immune
      if (cat == 1) { s[0x40] = 0x80; return 1; }                 // DBD3-DBD9 -> DC5F
      return 0;                                                   // -> DC0A -> DC5A
    }
    s[tb + 0x1D + cat] |= (uint8_t)mask;                          // DBDC-DBE1
    battleStatusTimerE006(s, tgt, cat, mask);                     // DBE4
    if ((s[tb + 0x1E] & 0x20) && !(s[tb + 0x25] & 0x80)) s[tb + 0x20] &= 0x7F;   // DBEA-DBFD
    else s[tb + 0x1E] &= 0xDF;                                    // DC02-DC07
    return 0;
  }
  if (cat == 3 || cat == 4) {
    if (cat == 3 && (mask & 0x80)) s[tb + 0x1E] &= 0xDF;          // DC17-DC25
    s[tb + 0x1D + cat] |= (uint8_t)mask;                          // DC28-DC39
    battleStatusTimerE006(s, tgt, cat, mask);                     // DC3C
    return 0;
  }
  if (cat == 5) s[tb + 0x1D + 5] |= (uint8_t)mask;                // DC42-DC57
  return 0;                                                       // DC5A STA $16 (TDC)
}
static void battleStatusRider(CtBattleHost* h, int tgt, int acc, int mask) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  const int cat = 1;                                             // 1E985 LDA #01 / STA $16
  int roll = battleRng(s, rom, 99);                             // C1/E976 1E978: rand(0..99) on the $26 stream (AF22)
  int landed = (acc >= roll);                                   // 1E981 CMP/BCC: inflict iff accuracy >= roll (skip if <)
  int tb = battleBlock(tgt);
  int imm = s[tb + 0x22 + cat];                                 // DBAA 1DBCC: immunity = block[0x22+cat] ($5E4F,X)
  int blocked = (imm & mask) != 0;                              // immune iff (immunity & mask) != 0
  if (landed) {
    // C1/DBAA whole (battleStatusInflict): block[0x1D+cat] |= mask unless immune -- an immune cat-1 target gets $40
    // = 80 instead -- then C1/E006's timer arm (1E01B `LDA $18 / BIT #F0`: a mask with no bit in $F0 arms none)
    // and the +0x1E bit-5 rule.
    battleStatusInflict(h, tgt, cat, mask);
    // (battleTimerPass and the handlers C1/B92D tick the timers C1/E006 arms, so g_btStatusTimedUnported, the trace's
    // `timed-unported=`, stays 0.)
  }
  if (getenv("CT_BATTLE_TRACE"))
    fprintf(stderr, "battle-status tgt%d cat%d mask%02X roll=%d acc=%d imm=%02X landed=%d blocked=%d +0x1E=%02X\n",
            tgt, cat, mask, roll, acc, imm, landed, blocked, s[tb + 0x1E]);
}

// Item effects (battle_items_nonhp.md sec. 3/5b): the cure and un-dead run at the dispatch (battleComputeItemEffect ->
// battleCureDB5E, C1/DB5E); only the HP/MP restore lands at the span end (battleApplyDamage, the C1/ED1D/ED55 MP
// branch). The item-effect trace after the span end's C1/EC7F.
void battleItemFxTrace(CtBattleHost* h, int tgt, int itemId) {
  uint8_t* s = h->mem;
  int tb = battleBlock(tgt);
  // battle_items_nonhp.md: the item-effect trace (CT_BATTLE_TRACE -> stderr), separate from itemtrace. Prints the
  // target block's state the Ether/Heal/Revive checks read: curHP/maxHP, curMP/maxMP (block +3/+5/+7/+9), status
  // +0x1D/+0x1E/+0x1F and the dead bit.
  { static int on = -1; if (on < 0) { const char* t = getenv("CT_BATTLE_TRACE"); on = (t && *t) ? 1 : 0; }
    if (on) fprintf(stderr, "itemfx f%d id=%02X tgt=%d curHP=%d/%d curMP=%d/%d st=%02X/%02X/%02X dead=%d\n",
                    h->frames, itemId, tgt, s[tb+3]|(s[tb+4]<<8), s[tb+5]|(s[tb+6]<<8),
                    s[tb+7]|(s[tb+8]<<8), s[tb+9]|(s[tb+10]<<8), s[tb+0x1D], s[tb+0x1E], s[tb+0x1F],
                    (s[tb+0x1D] & 0x80) ? 1 : 0); }
}

// ---- Tech executor: C1/D523-D74E, one call per PC tech action (disasm/notes/battle_tech_effects_census.md) ----
// Up to three effects, one per participant, each running its kind (`C1/D6FA JSR ($D9D7,X)`) over the whole target
// list, last victim first. The port keeps each victim's HP sum in actTgtVal (a restore is negative), actTgtApply =
// any slot staged without the no-apply flag; the span end writes it. The step table: the note's "Source notes".
// C1/EBF8 -- stage the delta: $B202 bit 7 negates $AD89 (a restore), then the word goes to $B328 + $B2C7*$2C + tgt*4
// and the flag byte to $B32B there.
static void battleStageEBF8(uint8_t* s, int tgt, int value, int flag) {
  if (tgt < 0 || tgt >= 11) return;
  if (flag & 0x80) value = -value;
  int y = s[BR_EFFECT_INDEX] * 0x2C + tgt * 4;
  if (y + 3 >= 0x84) return;
  s[BR_DELTA_SLOT_VALUE + y] = (uint8_t)value; s[BR_DELTA_SLOT_VALUE + 1 + y] = (uint8_t)(value >> 8); s[BR_DELTA_SLOT_FLAGS + y] = (uint8_t)flag;
  battlePutW16(s, BR_STAGE_AMOUNT, value & 0xFFFF);                         // (EC0C `STA $AD89`: the word the slot took stays there)
}
// C1/D508 -- the target's "last hit by" record: $B192 + tgt*4 := $B18E..$B191.
static void battleLastHitD508(uint8_t* s, int tgt) {
  if (tgt < 0 || tgt >= 11) return;
  for (int i = 0; i < 4; i++) s[BR_HIT_BY + tgt * 4 + i] = s[BR_HIT_BY_STAGE + i];
}
// C1/E8E2 -- a miss: $1A (the header's +11, C1/D1B5) is masked by $1C (1 -> & 40, else & 80); every branch stages
// the kind-5 record (the "MISS" number) with value 0 and a no-apply slot (flag 20); a nonzero masked $1A also
// raises $AE94 bit 6.
static void battleMissE8E2(CtBattleHost* h, int tgt, int v1A, int v1C) {
  uint8_t* s = h->mem;
  int a = (v1C == 1) ? (v1A & 0x40) : (v1A & 0x80);               // E8E2-E8F5
  battleShowRecordPut(s, tgt, 0, 5);                               // E8FE-E90D / E92D-E93C / E956-E965
  // (E910-E91A stages `$AD89` as it stands -- the routine loads no value -- under the no-apply flag 20; the port's slot
  //  takes 0, and the work word is left as it was.)
  int ad89 = battleW16(s, BR_STAGE_AMOUNT);
  battleStageEBF8(s, tgt, 0, 0x20);                                // E910-E91A
  battlePutW16(s, BR_STAGE_AMOUNT, ad89);
  if (a) s[BR_ACTION_HDR_FLAGS] |= 0x40;                                        // E91D-E922 / E94C-E951
}
// C1/DB5E -- the cure: $16 bit 7 un-deads (`+0x1D &= 7F`), then +0x1D &= C0, +0x1E := 0, +0x1F &= C2, and a PC
// target's timers and counters ($AFB6 $B02F $AFC1 $AFCC $B00E := 0, $AE51 := 0 when below 3) -- C1/DB88-DBA6.
static void battleCureDB5E(CtBattleHost* h, int tgt, int v16) {
  uint8_t* s = h->mem;
  if (tgt < 0 || tgt >= 11) return;
  int tb = battleBlock(tgt);
  if (v16 & 0x80) s[tb + 0x1D] &= 0x7F;                            // DB64-DB6D
  s[tb + 0x1D] &= 0xC0;                                            // DB70-DB75
  s[tb + 0x1E] = 0;                                                // DB78-DB7D (AND #00)
  s[tb + 0x1F] &= 0xC2;                                            // DB80-DB85
  if (tgt < 3) {
    s[BR_COUNTDOWN_FLAG + tgt] = 0; s[BR_COUNTDOWN_FLAG + 0x79 + tgt] = 0; s[BR_COUNTDOWN_FLAG + 0xB + tgt] = 0; s[BR_COUNTDOWN_FLAG + 0x16 + tgt] = 0; s[BR_COUNTDOWN_FLAG + 0x58 + tgt] = 0;
    if (s[0xAE51 + tgt] < 3) s[0xAE51 + tgt] = 0;
  }
}
// C1/DA37 -- the restore, with the loader's $16/$18/$1A (a tech: C1/D132; an item: C1/D1D3): the HP part ($1A bit 7)
// then the MP part (bit 6) in the next slot, through battleMul16 / battleDiv32 so the direct page is left as the ROM
// leaves it. Returns the HP change (negative) through *hp and the MP through *mp. battle_items_nonhp.md.
static void battleRestoreDA37(CtBattleHost* h, int tgt, int v16, int v18, int v1A, int* hp, int* mp) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  if (tgt < 0 || tgt >= 11) return;
  int tb = battleBlock(tgt);
  s[BR_FORMULA_TARGET] = (uint8_t)tgt;
  if (v1A & 0x80) {
    unsigned amt;
    if ((v18 & 0xFF) == 0x0F) amt = s[tb + 5] | (s[tb + 6] << 8);   // DA57-DA5F
    else {
      s[0x28] = (uint8_t)v16; s[0x29] = 0; s[0x2A] = (uint8_t)v18; s[0x2B] = 0;
      int c = battleMul16(s, (v18 & 0xFF) >= 0x0F);                // DA46-DA4E (the carry DA42's CMP #0F left)
      amt = s[0x2C] | (s[0x2D] << 8);                              // DA51 LDX $2C / STX $00
      s[0x28] = (uint8_t)amt; s[0x29] = (uint8_t)(amt >> 8); s[0x2A] = 0x32; s[0x2B] = 0;
      battleDiv32(s, c);                                           // DA66-DA6F: mod 50
      if (s[0x32]) amt = (amt + (unsigned)battleRng(s, rom, v16 - 1)) & 0xFFFF;   // DA72-DA87
    }
    if (tgt < 3 && amt >= 0x3E7) amt = 0x3E7;                      // DA96-DAA7
    battleStageEBF8(s, tgt, (int)amt, 0x80);                       // DAAC-DAB4
    battleShowRecordPut(s, tgt, (int)amt, 1);                      // DAB7-DAC9
    s[BR_POPUP_SET] = 1;                                                 // DACC-DACE
    if (hp) *hp -= (int)amt;
  }
  s[BR_EFFECT_INDEX]++;                                                     // DAD1
  if (v1A & 0x40) {
    unsigned amt;
    if ((v18 & 0xFF) == 0x0F) amt = s[tb + 9] | (s[tb + 10] << 8); // DAF5-DAFD
    else {
      s[0x28] = 0x0A; s[0x29] = 0; s[0x2A] = (uint8_t)v18; s[0x2B] = 0;
      int c = battleMul16(s, 0);                                   // DAE3-DAEC
      amt = s[0x2C] | (s[0x2D] << 8);
      s[0x28] = (uint8_t)amt; s[0x29] = (uint8_t)(amt >> 8); s[0x2A] = 0x0A; s[0x2B] = 0;
      battleDiv32(s, c);                                           // DB04-DB0D: mod 10
      if (s[0x32]) amt = (amt + (unsigned)battleRng(s, rom, v16 - 1)) & 0xFFFF;   // DB10-DB25
    }
    battleStageEBF8(s, tgt, (int)amt, 0xC0);                       // DB35-DB3F
    battleShowRecordPut(s, tgt, (int)amt, 2);                      // DB42-DB54
    if (mp) *mp += (int)amt;
  }
  s[BR_POPUP_SET] = 0; s[BR_EFFECT_INDEX]--;                                      // DB57-DB5A
}
// C1/DCFD -- one tail for every C1/D2DE, after C1/DCAD's cut: the extra effects (C1/EA6F), the target's Protect /
// Magic Wall (DD00-DD70), the 9999 cap (DD75-DD80), the absorb (DD83-DDBC), a target at 0 HP takes nothing
// (DDC7-DDCC), else the kind-3 record and the slot (DE6F-DE7D). Returns the HP change; *staged = 0 when no slot was
// staged. battle_tech_effects_census.md, "Source notes".
static int battleDcfdTail(CtBattleHost* h, int atk, int tgt, int dmg, int* staged) {
  uint8_t* s = h->mem;
  *staged = 0;
  int saved = s[BR_EXTRA_EFFECT_SEL];
  s[BR_EXTRA_EFFECT_SEL_WEAPON_SAVED] = (uint8_t)saved;                                      // EA6F-EA72
  if (saved) dmg = battleExtraEffect(h, saved, s[BR_HIT_BY_STAGE + 2], tgt, dmg);   // EA75-EA7A ($B190: the action's element)
  if (s[BR_ATTACKER_HDR_BYTE8] & 0x80) {                                          // EA7D-EA92: the weapon's own effect
    int ab = battleBlock(atk);
    s[BR_EXTRA_EFFECT_SEL] = s[ab + 0x46];
    if (s[ab + 0x47] & 0x01) dmg = battleExtraEffect(h, s[ab + 0x46], s[BR_HIT_BY_STAGE + 2], tgt, dmg);
  }
  s[BR_EXTRA_EFFECT_SEL] = s[BR_EXTRA_EFFECT_SEL_WEAPON_SAVED];                                           // EA95-EA98
  dmg &= 0xFFFF;
  int tb = battleBlock(tgt);
  int st = s[tb + 0x21] | s[tb + 0x26];                            // DD01-DD0A
  if (!(s[BR_FORMULA_FLAGS] & 0x01)) {                                       // DD0E-DD15
    if (!(s[BR_ATTACKER_HDR_FLAGS] & 0x40) && (st & 0x04)) dmg = (dmg / 10) * 7;  // DD18-DD43 (Protect)
    else if (!(s[BR_ATTACKER_HDR_FLAGS] & 0x80) && (st & 0x40)) dmg = (dmg / 10) * 7;   // DD45-DD70 (Magic Wall)
  }
  if (dmg >= 0x270F) dmg = 0x270F;                                 // DD75-DD80
  if (s[BR_FORMULA_FLAGS] & 0x40) {                                          // DD83-DDBC: the absorb
    // C1/EBF8 with $B202 = 80 negates $AD89 for the HP slot (EC03-EC0C: the slot restores), then DDAD-DDB6 `EOR #FFFF /
    // INC` negates it back and `JMP C1/DE6F` stores it: the record $AD9C,X and the sum $AE7B take +dmg, the kind 01
    // (DD9E) drawing it green. MEASURED, playthrough leg 100 (the Volcano absorbing a hit): the cartridge's record reads
    // 02A4 (676), the port's FD5C (its popup printed 64860).
    battleStageEBF8(s, tgt, dmg, 0x80);
    battleShowRecordPut(s, tgt, dmg, 1);                           // DE71-DE76
    s[BR_FORMULA_FLAGS] &= (uint8_t)~0x40;
    int t = (s[BR_MULTI_HIT_SUM] | (s[BR_MULTI_HIT_SUM + 1] << 8)) + dmg;                  // DE79-DE7D
    s[BR_MULTI_HIT_SUM] = (uint8_t)t; s[BR_MULTI_HIT_SUM + 1] = (uint8_t)(t >> 8);
    *staged = 1;
    return -dmg;
  }
  int cur = s[tb + 3] | (s[tb + 4] << 8);
  if (cur == 0) return 0;                                          // DDCC -> DE83: a fallen target, nothing
  battleStageEBF8(s, tgt, dmg, 0x00);                              // DE3C-DE58 / DDE1-DDF4 (DDDF's skip needs dmg 0 >= cur > 0)
  if (cur <= dmg) {                                                // DDCF-DDD6: a hit that meets the HP, at the compute
    // DDF7-DE07: an enemy victim marks its death byte and the battle-wide one, and its requested move mode `$5E0A,X`
    // goes to 0; DE0A-DE1D: its ATB flag `$B03A,X` stops; a PC victim also clears every enemy's remembered target
    // `$B242,Y` that names it (`$5E15,Y`, DE20-DE33); DE35 `$AECB = 1`. This happens at the compute, not the span end:
    // the mode machine commits the request later (e.g. after the Guardian revives a Bit).
    if (tgt >= 3) { s[BR_DEATH_SCAN_REQ] = 1; s[BR_DYING_MARK + tgt] = 1; s[BR_MOVE_REQ_BY_COMBATANT + tgt] = 0; }   // ($5E0A + cmb = BT_MVREQ's $5E0D + slot)
    s[BR_ATB_FLAG + tgt] = 0;
    if (tgt < 3) for (int y = 0; y < 8; y++) if (s[BR_ENEMY_TARGET_REQ + y] == tgt) s[BR_AI_REEVAL_MARK + y] = 0xFF;
    s[BR_TARGET_COUNT] = 1;
  }
  battleShowRecordPut(s, tgt, dmg, 3);                             // DE5B-DE76
  int t = (s[BR_MULTI_HIT_SUM] | (s[BR_MULTI_HIT_SUM + 1] << 8)) + dmg;                    // DE79-DE7D
  s[BR_MULTI_HIT_SUM] = (uint8_t)t; s[BR_MULTI_HIT_SUM + 1] = (uint8_t)(t >> 8);
  *staged = 1;
  return dmg;
}
// C1/D2DE -- one target of the damage kind: the class gate (unless $AE4D bit 4: C1/D160 + C1/DE87, an enemy whose
// +0x19 shares a bit with the header's +10 -> miss with $1C = 1), the hit roll (unless $AE4D bit 5: C1/D174 ..
// C1/DC64 -> miss with $1C = 0), the formula + defence + DCAD (battleComputeTechDamage) and its tail, then the rider
// ($AE4D bit 2: C1/D14F + C1/E976) and the charm ($AE4D bit 1: C1/E9D5); $B200 = 0 on a hit, 80 on a miss; D508.
static int battleTechCharmE9D5(CtBattleHost* h, int atk, int tgt, int chance);
// C1/E9A3 / C1/E9B8 -- the attacker ($B18B) and the current target ($AD8E[$AD8D-1] -> $B1FD) and their block offsets
// $B1F4 / $B1F6 = index * $80 through C1/C90B, run as the ROM runs them: the multiply leaves $28/$2A/$2C/$2E, and the
// next C1/C92A (an AF22 draw among them) divides with the $2E it finds.
static void battleSelAttackerE9A3(uint8_t* s) {
  s[0x2A] = s[BR_CURRENT_ACTOR]; s[0x2B] = 0; s[0x28] = 0x80; s[0x29] = 0;  // E9A4-E9AD
  battleMul16(s, 0);                                               // E9AF
  s[BR_ATTACKER_BLOCK_OFS] = s[0x2C]; s[BR_ATTACKER_BLOCK_OFS + 1] = s[0x2D];                        // E9B2-E9B4
}
static int battleSelTargetE9B8(uint8_t* s) {
  int t = s[BR_RESOLVED_TARGETS + ((s[BR_RESOLVED_TARGET_COUNT] - 1) & 0xFF)];                   // E9B9-E9BE
  s[BR_FORMULA_TARGET] = (uint8_t)t;                                          // E9C1
  s[0x2A] = (uint8_t)t; s[0x2B] = 0; s[0x28] = 0x80; s[0x29] = 0;  // E9C4-E9CA
  battleMul16(s, 0);                                               // E9CC
  s[BR_TARGET_BLOCK_OFS] = s[0x2C]; s[BR_TARGET_BLOCK_OFS + 1] = s[0x2D];                        // E9CF-E9D1
  return t;
}
static void battleTechHitD2DE(CtBattleHost* h, int techId, int eff, int seat, int vi, int tgt) {
  uint8_t* s = h->mem;
  int tb = battleBlock(tgt);
  if (!(s[BR_ATTACKER_HDR_FLAGS] & 0x10) && tgt >= 3 && (s[BR_ATTACK_HEADER + 0xA] & s[tb + 0x19])) {   // D2E4-D2F3 (C1/DE87)
    battleMissE8E2(h, tgt, s[BR_ATTACK_HEADER + 0xB], 1);
    s[BR_HIT_RESULT] = 0x80;
    if (getenv("CT_BATTLE_TRACE"))
      fprintf(stderr, "techfx tech=%02X effect rec=%02X seat=%d tgt=%d CLASS-MISS (+0x19=%02X & %02X)\n",
              techId, eff, seat, tgt, s[tb + 0x19], s[BR_ATTACK_HEADER + 0xA]);
  } else if (!(s[BR_ATTACKER_HDR_FLAGS] & 0x20) && !battleRollHit(h, seat, tgt)) {       // D306-D31B
    battleMissE8E2(h, tgt, s[BR_ATTACK_HEADER + 0xB], 0);
    s[BR_HIT_RESULT] = 0x80;
    if (getenv("CT_BATTLE_TRACE"))
      fprintf(stderr, "techfx tech=%02X effect rec=%02X seat=%d tgt=%d MISS\n", techId, eff, seat, tgt);
  } else {
    int d = battleComputeTechDamage(h, seat, tgt, eff);           // D32C-D335
    int staged = 0;
    d = battleDcfdTail(h, seat, tgt, d, &staged);
    if (staged) { h->actTgtVal[vi] += d; h->actTgtApply[vi] = 1; }
    if (getenv("CT_BATTLE_TRACE"))
      fprintf(stderr, "techfx tech=%02X effect%d rec=%02X seat=%d tgt=%d dmg=%d\n", techId, s[BR_EFFECT_INDEX], eff, seat, tgt, d);
    if (s[BR_ATTACKER_HDR_FLAGS] & 0x04) battleStatusRider(h, tgt, s[BR_ATTACK_HEADER + 1], s[BR_ATTACK_HEADER + 2]);   // D338-D342
    if (s[BR_ATTACKER_HDR_FLAGS] & 0x02) battleTechCharmE9D5(h, seat, tgt, s[BR_ATTACK_HEADER + 1]);     // D345-D34C
    s[BR_HIT_RESULT] = 0;                                                // D34F-D351
  }
  battleLastHitD508(s, tgt);                                      // D354
}
// C1/E9D5 -- the charm roll: chance $16 (x3 when the attacker's +0x2A is A5), rand(0..99) > chance -> $16 = $B3BF = FE;
// else the tech's $B2CC routine (C1/EB1C -- routine 12 C1/EFC3) picks the charm item ($AE5A bit 7, CC/5E05[id*7]) or
// the drop (bit 6, CC/5E04); nothing to take -> $16 = $B3BF = FF. Returns $16. battle_drop_charm.md.
static int battleTechCharmE9D5(CtBattleHost* h, int atk, int tgt, int chance) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  s[BR_STEAL_MARKER] = 0;                                                  // E9D5
  if (s[battleBlock(atk) + 0x2A] == 0xA5) chance = (chance * 3) & 0xFF;   // E9D8-E9E8
  int roll = battleRng(s, rom, 99);                               // E9EC-E9F0
  if (roll > chance) { s[BR_STEAL_MARKER] = 0xFE; return 0xFE; }           // E9F3-EA00
  int slot = tgt - 3;
  int pick = 0;                                                   // $1A
  const uint8_t* e = rom ? CtRomPtr(rom, 0x400000L, ROM_EXTRA_EFFECT_TBL + (long)s[BR_EXTRA_EFFECT_SEL] * 3, 3) : NULL;
  if (e && e[0] == 12) pick = (battleRng(s, rom, 99) < e[1]);     // EA1B-EA20 -> C1/EFC3
  int itemId = 0;
  if (!battleIsPc(tgt) && slot >= 0 && slot < 8 && rom) {
    int eid = s[battleBlock(tgt) + 0];
    const uint8_t* rec = (rl >= (long)(ROM_REWARD_TBL + 256 * 7)) ? CtRomPtr(rom, rl, ROM_REWARD_TBL + (long)eid * 7, 7) : NULL;
    if (rec) {
      if (pick && rec[5] && !(h->charmTaken[slot] & 1)) { h->charmTaken[slot] |= 1; s[BR_STEAL_MARKER]++; itemId = rec[5]; }
      else if (rec[4] && !(h->charmTaken[slot] & 2))   { h->charmTaken[slot] |= 2; s[BR_STEAL_MARKER]++; itemId = rec[4]; }
    }
  }
  if (!itemId) { s[BR_STEAL_MARKER] = 0xFF; return 0xFF; }                 // EA67-EA6B
  s[0x06] = (uint8_t)itemId;                                      // EA5B STA $06 (C1/BC28 reads it for the message)
  // EA5D JSL FD/B655: an item the battle's bag can hold (id >= BC with CC:0ABC[(id - BC) * 3] bit 7) is left as a
  // 5-byte record at $A0B8 + $B18B * 8 -- the id, CC:1BB5[id - BC], the flags & 7F, a count of 1 -- for the menu pass's
  // CF/FAE2 (battleBagMergeFAE2), with `$B3BF |= 02`; any other goes to the inventory at once (C1/FDC3). `$AF23` is its
  // scratch flag, 0 on the way out.
  int x4 = (s[BR_CURRENT_ACTOR] * 8) & 0xFFFF, k = itemId - 0xBC;  // B661-B672 (C1/FDBF: $28 x $2A)
  int fl = (itemId >= 0xBC && rom) ? CtRomByte(rom, 0x400000L, (long)ROM_ITEM_BATTLE_TBL + k * 3) : 0;   // B6CB-B6E2
  if (fl & 0x80) {
    s[BR_LOOT_REC + x4] = (uint8_t)itemId;                              // B6EA-B6EE
    s[BR_LOOT_REC + 1 + x4] = CtRomByte(rom, 0x400000L, (long)ROM_ITEM_TGTGRP_TBL + k);     // B6F1-B6F9
    s[BR_LOOT_REC + 2 + x4] = (uint8_t)(fl & 0x7F);                         // B6FC-B706
    s[BR_LOOT_REC + 3 + x4] = 1;                                            // B709-B70D
    s[BR_STEAL_MARKER] |= 0x02;                                             // B710-B715
  } else {                                                         // B71A INC $AF23 -> B727 `LDA $06 / TAY / JSL C1/FDC3`
    int free = -1, match = -1;
    for (int i = 0; i < 0xF2; i++) { if (s[BR_INVENTORY_ID + i] == itemId) { match = i; break; } if (s[BR_INVENTORY_ID + i] == 0 && free < 0) free = i; }
    int i = (match >= 0) ? match : free;
    if (i >= 0) { int cnt = (match >= 0) ? s[BR_INVENTORY_COUNT + i] : 0; if (cnt < 99) cnt++;
                  s[BR_INVENTORY_ID + i] = (uint8_t)itemId; s[BR_INVENTORY_COUNT + i] = (uint8_t)cnt; }
  }
  s[BR_ACTION_NO_TARGET] = 0;                                      // B674 / B71F / B72E STZ $AF23
  if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "techfx charm atk%d tgt%d roll=%d<=%d pick=%d item%02X B3BF=%02X\n",
                                         atk, tgt, roll, chance, pick, itemId, s[BR_STEAL_MARKER]);
  return 0;
}
// C1/EB68 -- after the effects, record +1 & 7 = n: sets n..1 are summed into set 0 for the enemies (cmb 3-10), a kind
// carried down unless it is a miss meeting a miss, and set 0 capped at 9999 -- one number for a combo.
static void battleCombineEB68(uint8_t* s, int n) {
  for (int off = 0x0C; off < 0x2C; off += 4)
    for (int k = n; k >= 1; k--) {
      int x = 0xAD9C + k * 0x2C + off, y = x - 0x2C;
      int v = (s[x] | (s[x + 1] << 8)) + (s[y] | (s[y + 1] << 8));
      s[y] = (uint8_t)v; s[y + 1] = (uint8_t)(v >> 8);             // EB8C-EB93
      int kx = s[x + 2] | (s[x + 3] << 8), ky = s[y + 2] | (s[y + 3] << 8);
      if (kx != 0) {                                               // EB96-EBB1
        if (kx == 5) { s[y + 2] = 5; s[y + 3] = 0; }
        else if (ky != 5) { s[y + 2] = (uint8_t)kx; s[y + 3] = (uint8_t)(kx >> 8); }
      }
    }
  for (int off = 0x0C; off < 0x2C; off += 4) {                    // EBCF-EBF5
    int x = 0xAD9C + off, v = s[x] | (s[x + 1] << 8);
    if (v >= 0x270F) { s[x] = 0x0F; s[x + 1] = 0x27; }
  }
}
// C1/BDB3's participants past the first (the actor's own reload is the caller's): each of $B2EB / $B2EC gets `$B188 =
// 0`, `$AFAB = $B158` + C1/BD6F, then `$AFAB += $AFAB * f / 10` (f = CC/2BDC[id] & 0F, CC/2BEB[id] & 0F), mirrored to
// $9F22. Run at a tech's close and when C1/BBDC drops the tech (C1/BC5A). battle_dual_triple_techs.md sec. 8.
void battleTechCoReloadBDB3(CtBattleHost* h, int techId) {
  uint8_t* s = h->mem; const uint8_t* rr = CtBattleRom(NULL);
  if (!rr) return;
  int grp = CtRomByte(rr, 0x400000L, (long)(ROM_TECH_META + (unsigned)techId * 11)) & 0x7F;
  // Participant 0's record and latch (C1/BDB4-BDE3), whoever confirmed; his timer is the caller's.
  { int p0 = s[BR_CHAR_SEAT + (CtRomByte(rr, 0x400000L, (long)(ROM_TECH_PARTICIPANTS + grp * 3)) & 0x7F)];
    if (p0 < 3) { uint8_t* r = s + BR_CMD_RECORD + p0 * 7;
      r[0] = r[1] = r[2] = r[3] = r[6] = 0; s[BR_CMD_PENDING + p0] = 0; } }
  for (int k = 1; k < 3; k++) {
    int ch = CtRomByte(rr, 0x400000L, (long)(ROM_TECH_PARTICIPANTS + grp * 3 + k));
    if (ch == 0xFF) break;                                      // C1/BE4B-BE52 / the k=2 twin: FF ends the list
    int ps = s[BR_CHAR_SEAT + (ch & 0x7F)];
    if (ps > 2) continue;
    s[BR_CMD_PENDING + ps] = 0;                                         // C1/BE5A-BE5F (LDA #01 / STA, then STZ)
    battleAtbLoad(s, ps);                                       // C1/BE62-BE68 $AFAB = $B158, C1/BD6F
    int f = (k == 1) ? (CtRomByte(rr, 0x400000L, (long)(ROM_TECH_RELOAD_TENTHS_2ND + techId)) & 0x0F) : (CtRomByte(rr, 0x400000L, (long)(ROM_TECH_RELOAD_TENTHS_3RD + techId)) & 0x0F);
    if (s[BR_ATB_TIMER + ps] != 0xFF) {
      int v = s[BR_ATB_TIMER + ps] + (s[BR_ATB_TIMER + ps] * f) / 10;       // C1/C90B * f, C1/C92A / 10, CLC / ADC
      s[BR_ATB_TIMER + ps] = (uint8_t)(v > 0xFF ? 0xFF : v);         //   BCC / LDA #FF
    }
    s[BR_ATB_BAR_MAX + ps] = s[BR_ATB_TIMER + ps]; s[BR_ATB_GAUGE_TIMER + ps] = s[BR_ATB_TIMER + ps];
    if (s[BR_ATB_FLAG + ps]) s[BR_CMD_RECORD + ps * 7] = 0;                 // C1/BEAA-BEC5: on the flag's arm, the record's first byte
    battleAtbRearm(s, ps);
  }
}
// C1/D74F, from C1/D573 inside the formula C1/D523: for each participant $B2EA[k] at seat $B1BE[char], the lock latch
// $A0D1 (D764), the MP cost against curMP (D769-D78F) and +1E bit 3 (D7A4). $B3C8 = FF on a failure (D7B8), 0 when all
// pass (D7BF); a failure makes C1/BBDC drop the tech. Returns 1 on a failure. battle_status_pipeline.md.
int battleTechFeasibleD74F(CtBattleHost* h, int techId) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  if (!rom) return 0;
  memset(s + BR_DELTA_SLOT_VALUE, 0, 0x84);                                    // D523 JSL FD/ACFD
  s[BR_MULTI_HIT_SUM] = 0; s[BR_MULTI_HIT_SUM + 1] = 0; s[BR_STEAL_MARKER] = 0;                    // D527-D52C
  s[BR_ACTION_REC_INDEX] = (uint8_t)techId;
  { int b2c3 = techId * 11; s[BR_ACTION_REC_OFS] = (uint8_t)b2c3; s[BR_ACTION_REC_OFS + 1] = (uint8_t)(b2c3 >> 8); }   // D52F-D53F
  battleTechParticipants(s, rom, techId);                          // D543-D570
  int fail = 0;
  for (int k = 0; k < 3 && !fail; k++) {                           // D74F-D7B4
    s[BR_ACTION_LOOP_COUNT] = (uint8_t)k;
    int ch = s[BR_TECH_PARTICIPANTS + k];
    if (ch == 0xFF) continue;                                      // D75B-D75D
    int x = s[BR_CHAR_SEAT + ch];                                        // D75F-D763
    if (s[(BR_SEAT_LOCKED + x) & 0xFFFF]) { fail = 1; break; }             // D764-D767
    s[0x2A] = (uint8_t)x; s[0x2B] = 0; s[0x32] = (uint8_t)x; s[0x33] = 0;   // D769-D76B
    s[0x28] = 0x80; s[0x29] = 0;                                   // D76D-D770
    battleMul16(s, 0);                                             // D772 JSR C1/C90B
    int blk = s[0x2C] | (s[0x2D] << 8);                            // D775-D777 $AE5B
    s[0x28] = (uint8_t)techId; s[0x29] = 0; s[0x2A] = 0x0B; s[0x2B] = 0;   // D783 JSR ($DA31,X): C1/CB48's `STX $28 / STX $2A`
    battleMul16(s, 0);                                             //   and its C1/C90B (id * 11)
    int cost = battleTechCostScale(s[(BR_SEAT_ACCESSORY + x) & 0xFFFF], battleTechCostK(rom, techId, k));   // D786-D78C
    int mp = s[(BR_CUR_MP + blk) & 0xFFFF] | (s[(BR_CUR_MP + 1 + blk) & 0xFFFF] << 8);   // D78F-D797
    s[BR_TECH_CHECK_BLOCK_MP] = (uint8_t)mp; s[BR_TECH_CHECK_BLOCK_MP + 1] = (uint8_t)(mp >> 8);
    if (cost > mp) { fail = 1; break; }                            // D79D-D7A2 BEQ ok / BCS fail
    if (s[(BR_COMBATANT_STATUS + 1 + blk) & 0xFFFF] & 0x08) { fail = 1; break; }   // D7A4-D7A9
  }
  s[BR_TECH_CHECK_FAIL] = fail ? 0xFF : 0x00;                                  // D7B8 / D7BF
  return fail;
}
// The effect kinds C1/D9D7[...] over the staged target list ($AD8E / $AD8D), one table for every attacker: a PC's tech
// dispatches it at C1/D6FB (battleTechExecute), an enemy's command at C1/D893 (battleEnemyExecute). 00 heal (C1/D221),
// 01 cure (C1/D23E), 02 status (C1/D267), 05 drain (C1/D371), 06 charm (C1/D3BF), 07 heal + own HP (C1/D3F4).
// Returns 0 for any other kind.
// C1/E77B -- one resource drained from the target ($B1F6, $B1FD) to the attacker ($B18B): $1A = 3 (HP) or 7 (MP).
// Both sides are slots: the span end's C1/EC7F writes them. Steps E77B-E890: battle_tech_effects_census.md,
// "Source notes".
static void battleDrainE77B(CtBattleHost* h, int v1A) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  s[0x1A] = (uint8_t)v1A;
  int tbo = s[BR_TARGET_BLOCK_OFS] | (s[BR_TARGET_BLOCK_OFS + 1] << 8);
  int a16 = (tbo + (s[0x1A] | (s[0x1B] << 8))) & 0xFFFF;          // E77F-E782 (CLC / ADC $1A, sixteen bits)
  int mx = battleW16(s, (BR_COMBATANT_BLOCK + 2 + a16) & 0xFFFF);                 // E785
  s[0x28] = (uint8_t)mx; s[0x29] = (uint8_t)(mx >> 8);            // E788
  s[0x2A] = s[0x18]; s[0x2B] = 0;                                 // E78D-E790
  int c = battleMul16(s, (tbo + (s[0x1A] | (s[0x1B] << 8))) > 0xFFFF);   // E792 (the ADC's carry)
  s[0x28] = s[0x2C]; s[0x29] = s[0x2D]; s[0x2A] = 0x14; s[0x2B] = 0;   // E795-E79C
  battleDiv32(s, c);                                              // E79E
  s[0x30] = s[0x2C]; s[0x31] = s[0x2D];                           // E7A1-E7A3
  s[0x28] = s[0x2C]; s[0x29] = s[0x2D]; s[0x2A] = 0x0A; s[0x2B] = 0;   // E7A5-E7AE
  battleDiv32(s, c);                                              // E7B0
  int cnt = (s[0x2C] + 3) & 0xFF;                                 // E7B3-E7B6
  int amt = (battleRng(s, rom, cnt - 1) + (s[0x30] | (s[0x31] << 8))) & 0xFFFF;   // E7B8-E7C1
  if (!amt) amt = 1;                                              // E7C3-E7C8
  if (v1A == 7) {                                                 // E7CE-E7EA
    s[BR_DELTA_STAGE_FLAGS] = 0xC0;
    int cur = battleW16(s, (BR_CUR_MP + tbo) & 0xFFFF); if (cur < amt) amt = cur;
  } else if (v1A == 3) {                                          // E7EC-E804
    s[BR_DELTA_STAGE_FLAGS] = 0x80;
    int cur = battleW16(s, (BR_CUR_HP + tbo) & 0xFFFF); if (cur < amt) amt = cur;
  }
  if (getenv("CT_BATTLE_TRACE"))
    fprintf(stderr, "drain f%d kind %d stat $%04X=%d x%d -> %d (tbo %04X $1B %02X)\n", h->frames, v1A,
            (BR_COMBATANT_BLOCK + 2 + a16) & 0xFFFF, mx, s[0x18], amt, tbo, s[0x1B]);
  s[0x00] = (uint8_t)amt; s[0x01] = (uint8_t)(amt >> 8);          // E7C9 STA $00
  s[0x10] = 0; s[0x11] = 0; s[0x10] = (uint8_t)(s[BR_CURRENT_ACTOR] << 2);  // E806 JSR C1/E8C0: E8C0-E8C9
  s[0x28] = s[BR_POPUP_SET]; s[0x29] = 0; s[0x2A] = 0x2C; s[0x2B] = 0;  //   E8CB-E8D4
  battleMul16(s, 0);                                              //   E8D6
  s[0x10] = (uint8_t)(s[0x2C] + s[0x10]);                         //   E8D9-E8DE
  int x10 = s[0x10];
  battlePutW16(s, BR_POPUP_REC_VALUE + x10, amt);                             // E809-E810
  battlePutW16(s, BR_STAGE_AMOUNT, amt);                                   // E816-E81C
  battleStatusStageEBF8(s, s[BR_CURRENT_ACTOR]);                            // E81F: the attacker's slot (restored: negated)
  int x0E = battleRecIndexE89F(s, s[BR_FORMULA_TARGET]);                     // E822
  battlePutW16(s, BR_POPUP_REC_VALUE + x0E, amt);                             // E825-E82C
  s[BR_DELTA_STAGE_FLAGS] = (v1A == 3) ? 0x00 : 0x40;                           // E832-E843
  battlePutW16(s, BR_STAGE_AMOUNT, amt);                                   // E846-E848
  battleStatusStageEBF8(s, s[BR_FORMULA_TARGET]);                            // E84B: the target's
  battlePutW16(s, BR_POPUP_REC_KIND + x0E, v1A == 3 ? 3 : 4);                // E84E-E86D
  battlePutW16(s, BR_POPUP_REC_KIND + x10, v1A == 3 ? 1 : 2);                // E86F-E88D
  battleFormulaWake(h, s[BR_FORMULA_TARGET]);                                // E890 JSR C1/E63B
  if (getenv("CT_BATTLE_TRACE"))
    fprintf(stderr, "drainfx f%d atk=%d tgt=%d %s %d ($1B=%02X)\n", h->frames, s[BR_CURRENT_ACTOR], s[BR_FORMULA_TARGET], v1A == 3 ? "HP" : "MP",
            amt, s[0x1B]);
}
static int battleKindRun(CtBattleHost* h, int kind, int seat, int magic, const char* tag, int id, int k, int eff) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  const int tr = getenv("CT_BATTLE_TRACE") != NULL;
  switch (kind) {
    case 0:                                                     // C1/D221 heal
      battleSelAttackerE9A3(s);
      for (; s[BR_RESOLVED_TARGET_COUNT] > 0; s[BR_RESOLVED_TARGET_COUNT]--) {
        int vi = s[BR_RESOLVED_TARGET_COUNT] - 1, tgt = battleSelTargetE9B8(s);
        battleRestoreDA37(h, tgt, magic, s[BR_ATTACK_HEADER + 1] & 0x1F, s[BR_ATTACK_HEADER + 2], &h->actTgtVal[vi], NULL);
        if (s[BR_ATTACK_HEADER + 2] & 0x80) h->actTgtApply[vi] = 1;
        battleLastHitD508(s, tgt);
        if (tr) fprintf(stderr, "%s=%02X effect%d rec=%02X seat=%d tgt=%d HEAL %d\n", tag, id, k, eff, seat, tgt, -h->actTgtVal[vi]);
      }
      s[BR_HIT_RESULT] = 0;
      break;
    case 1:                                                     // C1/D23E cure / revive
      battleSelAttackerE9A3(s);
      for (; s[BR_RESOLVED_TARGET_COUNT] > 0; s[BR_RESOLVED_TARGET_COUNT]--) {
        int vi = s[BR_RESOLVED_TARGET_COUNT] - 1, tgt = battleSelTargetE9B8(s);
        int v16 = s[BR_ATTACK_HEADER + 1];                                    // D244 C1/D14F
        battleCureDB5E(h, tgt, v16);                            // D247
        if (v16 & 0x40) {                                       // D24A-D253: and the heal
          battleRestoreDA37(h, tgt, magic, s[BR_ATTACK_HEADER + 1] & 0x1F, s[BR_ATTACK_HEADER + 2], &h->actTgtVal[vi], NULL);
          if (s[BR_ATTACK_HEADER + 2] & 0x80) h->actTgtApply[vi] = 1;
        }
        battleLastHitD508(s, tgt);
        if (tr) fprintf(stderr, "%s=%02X effect%d rec=%02X seat=%d tgt=%d CURE %02X heal %d\n", tag, id, k, eff, seat, tgt, v16, -h->actTgtVal[vi]);
      }
      s[BR_HIT_RESULT] = 0;
      break;
    case 2: {                                                   // C1/D267 status
      battleSelAttackerE9A3(s);
      int v1C = s[0x1C] | (s[0x1D] << 8);                       // (a stale $1C when the roll is skipped)
      for (; s[BR_RESOLVED_TARGET_COUNT] > 0; s[BR_RESOLVED_TARGET_COUNT]--) {
        int tgt = battleSelTargetE9B8(s);
        int miss = 0;
        if (!(s[BR_ATTACKER_HDR_FLAGS] & 0x20)) {                              // D26D-D2A5
          int base = s[BR_ATTACK_HEADER + 5], div = s[BR_ATTACK_HEADER + 6];                // C1/D1A4 -> $1A = +5, $1C = +6
          v1C = div;
          s[0x28] = (uint8_t)magic; s[0x29] = 0;                // D27F-D287
          s[0x2A] = (uint8_t)div;                               // D28A-D28D (an 8-bit STA: $2B is left as it is)
          battleDiv32(s, 0);                                    // D290 C1/C92A: magic / +6 (a zero divisor -> 0)
          int acc = (s[0x2C] + base) & 0xFF;                    // D293-D298 (8-bit ADC)
          int roll = battleRng(s, rom, 99);                     // D29A-D29E
          if (roll > acc) miss = 1;                             // D2A1-D2A5
          if (tr) fprintf(stderr, "%s=%02X effect%d rec=%02X seat=%d tgt=%d STATUS roll=%d acc=%d\n", tag, id, k, eff, seat, tgt, roll, acc);
        }
        if (!miss) {
          int r16 = battleStatusInflict(h, tgt, s[BR_ATTACK_HEADER + 1], s[BR_ATTACK_HEADER + 2]);   // D2B4-D2B7 (C1/D14F + C1/DBAA)
          if (r16 == 0x80) miss = 1;                            // D2BA-D2BE (sec. 10 #2: DBAA never returns 80)
          if (tr) fprintf(stderr, "%s=%02X effect%d tgt=%d INFLICT cat%d mask%02X -> %02X\n", tag, id, k, tgt, s[BR_ATTACK_HEADER + 1], s[BR_ATTACK_HEADER + 2], r16);
        }
        if (miss) { battleMissE8E2(h, tgt, s[BR_ATTACK_HEADER + 0xB], v1C); s[BR_HIT_RESULT] = 0x80; }   // D2A7-D2B2 / D2C0-D2C8
        else s[BR_HIT_RESULT] = 0;                                     // D2CD-D2CF
        battleLastHitD508(s, tgt);
      }
      break; }
    case 6: {                                                   // C1/D3BF charm -- one target, the list's last (no loop)
      battleSelAttackerE9A3(s);
      int tgt = battleSelTargetE9B8(s);
      int r16 = battleTechCharmE9D5(h, seat, tgt, s[BR_ATTACK_HEADER + 1]);  // D3C5-D3C8 (C1/D14F: $16 = +1)
      if (r16 == 0xFE) { battleMissE8E2(h, tgt, s[BR_ATTACK_HEADER + 0xB], 0); s[BR_HIT_RESULT] = 0x80; }   // D3CB-D3DC
      else if (r16 == 0xFF) s[BR_HIT_RESULT] = 0x80;                   // D3E0-D3E6
      battleLastHitD508(s, tgt);
      s[BR_HIT_RESULT] = 0;                                            // D3EE-D3F0
      break; }
    case 5: {                                                     // C1/D371 drain
      s[0x16] = s[BR_ATTACK_HEADER + 1]; s[0x17] = 0; s[0x18] = s[BR_ATTACK_HEADER + 2]; s[0x19] = 0;   // D371 JSR C1/D14F
      s[0x20] = s[0x16];                                          // D374-D376
      battleSelAttackerE9A3(s);                                   // D378
      for (; s[BR_RESOLVED_TARGET_COUNT] > 0; s[BR_RESOLVED_TARGET_COUNT]--) {                        // D3B1-D3B7 `DEC $AD8D / BNE`
        int vi = s[BR_RESOLVED_TARGET_COUNT] - 1, tgt = battleSelTargetE9B8(s);    // D37B
        s[0x16] = s[BR_ATTACK_HEADER + 1]; s[0x17] = 0; s[0x18] = s[BR_ATTACK_HEADER + 2]; s[0x19] = 0;   // D37E JSR C1/D14F
        s[0x1E] = s[0x16];                                        // D381-D383
        s[BR_POPUP_SET] = 0;                                            // D385-D386
        if (s[0x1E] & 0x80) { battleDrainE77B(h, 3); s[BR_POPUP_SET]++; }   // D389-D39A
        if (s[0x1E] & 0x40) { s[0x16] = 0x14; battleDrainE77B(h, 7); }   // D39D-D3AB
        battleLastHitD508(s, tgt);                                // D3AE
        (void)vi;
      }
      s[BR_HIT_RESULT] = 0;                                              // D3B9-D3BB
      break; }
    case 7: {                                                     // C1/D3F4: the heal, then the attacker's own HP
      battleKindRun(h, 0, seat, magic, tag, id, k, eff);          // D3F4 JSR C1/D221
      int ab = s[BR_ATTACKER_BLOCK_OFS] | (s[BR_ATTACKER_BLOCK_OFS + 1] << 8);
      battlePutW16(s, BR_STAGE_AMOUNT, battleW16(s, (BR_CUR_HP + ab) & 0xFFFF));   // D3F7-D3FF: its curHP
      s[BR_DELTA_STAGE_FLAGS] = 0;                                              // D405-D40B
      battleStatusStageEBF8(s, s[BR_CURRENT_ACTOR]);                        // D40E: staged against itself (C1/EC7F: 0 HP)
      s[BR_POPUP_SET] = 0;                                              // D411
      int x = battleRecIndexE89F(s, s[BR_FORMULA_TARGET]);                   // D414
      s[BR_POPUP_REC_VALUE + x] = s[BR_STAGE_AMOUNT]; s[BR_POPUP_REC_VALUE + 1 + x] = s[BR_STAGE_AMOUNT + 1];       // D417-D423
      s[BR_POPUP_REC_KIND + x] = 1;                                          // D426-D428
      s[BR_HIT_RESULT] = 0;                                              // D42B-D42D
      if (tr) fprintf(stderr, "%s=%02X kind 7: the attacker %d stages its own %d HP\n", tag, id, s[BR_CURRENT_ACTOR], s[BR_STAGE_AMOUNT] | (s[BR_STAGE_AMOUNT + 1] << 8));
      break; }
    default: return 0;
  }
  (void)rom; (void)tr; (void)eff;
  return 1;
}
void battleTechExecute(CtBattleHost* h, int techId) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  int n = h->actTgtN; if (n < 1) n = 1; if (n > 8) n = 8;
  for (int vi = 0; vi < 8; vi++) { h->actTgtVal[vi] = 0; h->actTgtApply[vi] = 0; }
  if (!rom) return;
  const int tr = getenv("CT_BATTLE_TRACE") != NULL;
  memset(s + BR_DELTA_SLOT_VALUE, 0, 0x84);                                    // D523 JSL FD/ACFD
  s[BR_MULTI_HIT_SUM] = 0; s[BR_MULTI_HIT_SUM + 1] = 0; s[BR_STEAL_MARKER] = 0;                    // D527-D52C
  s[BR_ACTION_REC_INDEX] = (uint8_t)techId;
  int b2c3 = techId * 11;                                         // D52F-D53F
  s[BR_ACTION_REC_OFS] = (uint8_t)b2c3; s[BR_ACTION_REC_OFS + 1] = (uint8_t)(b2c3 >> 8);
  int grp = battleTechRec(rom, techId, 0) & 0x7F;                 // D543-D570
  for (int k = 0; k < 3; k++) s[BR_TECH_PARTICIPANTS + k] = CtRomByte(rom, 0x400000L, (long)(ROM_TECH_PARTICIPANTS + grp * 3 + k));
  s[BR_EFFECT_INDEX] = 0; s[BR_EFFECT_INDEX_TWIN] = 0; s[BR_ACTION_HDR_OR] = 0; s[BR_POPUP_SET] = 0;     // D584-D58D
  int r1 = battleTechRec(rom, techId, 1);
  if (r1 & 0x40) s[BR_ACTION_HDR_OR] |= 0x20;                               // D590-D5A0
  if (r1 & 0x20) s[BR_ACTION_HDR_OR] |= 0x10;                               // D5A3-D5B0
  for (int vi = 0; vi < n; vi++) s[BR_RESOLVED_TARGETS + vi] = (uint8_t)h->actTgtList[vi];   // the target list ($AD8E, C1/C600)
  s[BR_RESOLVED_TARGET_COUNT] = (uint8_t)n; s[BR_RESOLVED_TARGET_COUNT_SAVED] = (uint8_t)n;                 // D5B3
  // The loop counter is $B2C7 itself (D5C0, D71E-D72B): the multi-hit kind zeroes it (D43C) and the restore kind
  // steps it up and back (DAD1 / DB5A), and the loop reads whatever they leave.
  while (s[BR_EFFECT_INDEX] < 3) {
    int k = s[BR_EFFECT_INDEX];
    s[BR_RESOLVED_TARGET_COUNT] = s[BR_RESOLVED_TARGET_COUNT_SAVED];                                        // D5B9-D5BD
    int eff = battleTechRec(rom, techId, 5 + k);                  // D5C0-D5CD
    s[BR_EFFECT_REC_ID] = (uint8_t)eff;
    if (eff & 0x80) { s[BR_EFFECT_INDEX]++; s[BR_EFFECT_INDEX_TWIN]++; continue; }       // D5D4 -> D71E: a skip (its MP was paid)
    for (int i = 0; i < 12; i++) s[BR_ATTACK_HEADER + i] = CtRomByte(rom, 0x400000L, (long)(ROM_PC_ATK_REC + eff * 12 + i));   // D5DB-D5FB
    int ch = s[BR_TECH_PARTICIPANTS + k];
    int seat = (ch == 0xFF) ? 0xFF : s[BR_CHAR_SEAT + (ch & 0x7F)];     // D5FD-D605
    if (seat == 0xFF || seat >= 3) {                              // D608-D60C -> D742
      if (tr) fprintf(stderr, "techfx tech=%02X effect%d: participant %02X has no seat -- the rest aborted (D742)\n", techId, k, ch);
      break;
    }
    s[BR_EFFECT_ACTOR_SEAT] = (uint8_t)seat;
    s[BR_EXTRA_EFFECT_SEL] = (uint8_t)battleTechRec(rom, techId, 8 + k);       // D612-D623
    s[BR_ATTACKER_HDR_FLAGS] = s[BR_ATTACK_HEADER + 7]; s[BR_ATTACKER_HDR_BYTE8] = s[BR_ATTACK_HEADER + 8];                 // D626 C1/EB0E
    s[BR_ATTACKER_HDR_FLAGS] |= s[BR_ACTION_HDR_OR];                                       // D629-D62F
    s[BR_CURRENT_ACTOR] = (uint8_t)seat;                                    // D632-D635
    s[BR_HIT_BY_STAGE] = (uint8_t)(battleTechRec(rom, techId, 2) | seat);  // D691-D69B
    s[BR_HIT_BY_STAGE + 1] = (uint8_t)techId;                                  // D69E-D6A1
    s[BR_HIT_BY_STAGE + 2] = (uint8_t)battleTechRec(rom, techId, 3);           // D6A4-D6A8
    s[BR_HIT_BY_STAGE + 3] = 0;                                                // D6AB
    battleTechCoActors(h, techId);                                // D6C0-D6DF
    s[0xAE4F] = 0;                                                // D6E4
    for (int i = 0; i < 11; i++) s[BR_WEAPON_EFFECT_STRUCK + i] = 0;               // D6E7-D6EE
    for (int i = 0; i < 9; i++) s[BR_DEATH_SCAN_REQ + i] = 0;                // D6F0-D6F8
    int kind = s[BR_ATTACK_HEADER];
    int magic = s[battleBlock(seat) + 0x39];                      // C1/D132's $16 (the attacker's magic)
    switch (kind) {
      case 0: case 1: case 2: case 6:                             // C1/D221 / D23E / D267 / D3BF
        battleKindRun(h, kind, seat, magic, "techfx tech", techId, k, eff);
        break;
      case 3:                                                     // C1/D2DE damage
        battleSelAttackerE9A3(s);
        for (; s[BR_RESOLVED_TARGET_COUNT] > 0; s[BR_RESOLVED_TARGET_COUNT]--) {
          int vi = s[BR_RESOLVED_TARGET_COUNT] - 1, tgt = battleSelTargetE9B8(s);
          battleTechHitD2DE(h, techId, eff, seat, vi, tgt);
          if (s[BR_FORMULA_FLAGS] & 0x02) { s[BR_RESOLVED_TARGET_COUNT] = 0; break; }        // D357-D35D
        }
        break;
      case 8: {                                                   // C1/D431 multi-hit
        int hits = s[BR_ATTACK_HEADER + 1];                                     // D431-D436 $B2D0
        s[BR_POPUP_SET] = 0; s[BR_EFFECT_INDEX] = 0; s[BR_HIT_RESULT] = 0x80;           // D439-D441
        s[BR_RESOLVED_TARGET_COUNT_SAVED] = s[BR_RESOLVED_TARGET_COUNT];                                    // D444-D447
        int lastHit[8] = { 0 };
        for (; hits > 0; hits--) {
          if (s[BR_HIT_RESULT] == 0) s[BR_ATTACKER_HDR_FLAGS] = 0x20;                   // D44A-D453: after a landed hit -- no roll, no gates
          s[BR_RESOLVED_TARGET_COUNT] = s[BR_RESOLVED_TARGET_COUNT_SAVED];                                  // D456-D459
          s[BR_EXTRA_EFFECT_SEL_HIT_SAVED] = s[BR_EXTRA_EFFECT_SEL];                                  // D45C-D45F
          int keep[8]; for (int vi = 0; vi < 8; vi++) { keep[vi] = h->actTgtVal[vi]; h->actTgtVal[vi] = 0; }
          battleSelAttackerE9A3(s);                               // D462 JSR C1/D2DE
          for (; s[BR_RESOLVED_TARGET_COUNT] > 0; s[BR_RESOLVED_TARGET_COUNT]--) {
            int vi = s[BR_RESOLVED_TARGET_COUNT] - 1, tgt = battleSelTargetE9B8(s);
            battleTechHitD2DE(h, techId, eff, seat, vi, tgt);
            if (s[BR_FORMULA_FLAGS] & 0x02) { s[BR_RESOLVED_TARGET_COUNT] = 0; break; }
          }
          for (int vi = 0; vi < 8; vi++) {                        // each hit's slot overwrites the last (slot $B2C7 = 0)
            if (h->actTgtApply[vi]) lastHit[vi] = h->actTgtVal[vi];
            h->actTgtVal[vi] = keep[vi];
          }
          s[BR_EXTRA_EFFECT_SEL] = s[BR_EXTRA_EFFECT_SEL_HIT_SAVED];                                  // D465-D468
          s[BR_POPUP_SET]++;                                            // D46B
        }
        // D478-D48B: the running sum $AE7B, staged whole to $B1FD -- the last target processed -- whose HP takes the
        // sum; any other target keeps its last hit's slot. The per-hit numbers stay in their sets (50/51/52/53).
        int sum = s[BR_MULTI_HIT_SUM] | (s[BR_MULTI_HIT_SUM + 1] << 8), last = s[BR_FORMULA_TARGET];
        for (int vi = 0; vi < n; vi++) h->actTgtVal[vi] = lastHit[vi];
        if (last < 11) {
          battleStageEBF8(s, last, sum, 0x00);
          for (int vi = 0; vi < n; vi++) if (s[BR_RESOLVED_TARGETS + vi] == last) { h->actTgtVal[vi] = sum; h->actTgtApply[vi] = 1; }
          battleLastHitD508(s, last);
        }
        if (tr) fprintf(stderr, "techfx tech=%02X MULTI %d hits sum=%d -> tgt=%d\n", techId, s[BR_ATTACK_HEADER + 1], sum, last);
        break; }
      default:
        if (tr) fprintf(stderr, "techfx tech=%02X effect%d rec=%02X kind %d NOT PORTED (C1/D9D7)\n", techId, k, eff, kind);
        break;
    }
    s[BR_POPUP_SET]++;                                                  // D707
    if ((s[BR_ATTACKER_BLOCK_OFS + 1 + b2c3] & 0x80) && (s[BR_HIT_RESULT] & 0x80)) {        // D70A-D71C
      if (tr) fprintf(stderr, "techfx tech=%02X effect%d: $B1F5+%X bit7 and a miss -- the rest aborted (D70D)\n", techId, k, b2c3);
      break;
    }
    s[BR_EFFECT_INDEX]++; s[BR_EFFECT_INDEX_TWIN]++;                                     // D71E-D721
  }
  { int c = battleTechRec(rom, techId, 1) & 7; if (c) battleCombineEB68(s, c); }   // D72E-D73F
  s[BR_HIT_BY_STAGE] = s[BR_HIT_BY_STAGE + 1] = s[BR_HIT_BY_STAGE + 2] = s[BR_HIT_BY_STAGE + 3] = 0;              // D742-D74B
}

// Advance the running dissolve one render frame (battle_dissolve.md part 2), paced by real frames, independent of the
// ATB tick gate. Deaths are serialized, one corpse at a time, by descending combatant index; a waiting corpse stays
// drawn undissolved. One routine (CD/0043) takes the delist + 43 frames. disasm/notes/battle_death_dissolve_order.md.
static void battleDeathRoutineStart(CtBattleHost* h, int slot) {   // CF/FE20's pass for this corpse, then CD/0043's entry
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  h->dissolveRunning = slot;
  if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "deathroutine f%d slot=%d cmb=%d A013=%d\n", h->frames, slot, 3 + slot, h->mem[BR_ACTION_ACTIVE]);
  battleDeathScanStores(h, 3 + slot);                             // CF/FE2D-FE33
  h->mem[BR_DEATH_COMBATANT] = (uint8_t)(3 + slot);                           // CD/0043 `STA $CD00` (the corpse; program op 80 0F reads it)
  battleDeathPalCopy(h, slot);                                    // CF/FE4F-FE72
  h->deathSfxDue[slot] = 1;                                       // CD/0046-0050: the $CCEA wait (battleDeathSfxTick)
  h->dissolveStep[slot] = -((rom && rl > ROM_DISSOLVE_WAIT_IMM) ? CtRomByte(rom, 0x400000L, (long)(ROM_DISSOLVE_WAIT_IMM)) : 0x0A);   // CD/00BF LDA #0A: CD/3E3B's waits
  h->dissolvePkt[slot] = 0; h->deathFxAfter[slot] = 0;
}
// A dither level is CD/3ED2's upload. CD/00D0-00F8: `LDA $967C,X` (the corpse's cell-layout type, X = $CD00) indexes
// the word table CE:F156 (`0400 0400 0800 1000 1000 0800 0400 0400`) for the size, and CD/3ED2 ships it in packets of
// $400 (`$CE0F` clear, CD/3F47-3F6D: `INC $CA26` and a frame until the NMI's DMA clears it) or $1000 (`$CE0F` set,
// CD/3EFD-3F23), one a frame -- so a type-2 or type-5 corpse takes two frames a level.
int battleDissolvePackets(const CtBattleHost* h, int slot) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  int type = h->mem[BR_CELL_LAYOUT + 3 + slot] & 0xFF;
  if (!rom || rl <= ROM_DISSOLVE_MIRROR_OFS) return 1;
  int size = CtRomByte(rom, 0x400000L, (long)(ROM_DISSOLVE_BYTES + (type & 7) * 2)) | (CtRomByte(rom, 0x400000L, (long)(0x0EF157 + (type & 7) * 2)) << 8);   // CD/00D4-00DF (8-bit A, ASL)
  int chunk = h->mem[BR_VRAM_POST_WIDE] ? 0x1000 : 0x400;                    // CD/3EF8 `LDA $CE0F / BEQ`
  int n = (size + chunk - 1) / chunk;
  return n > 0 ? n : 1;
}
// CD/0E05, the boss's death effect (D008E `LDA #38 / JMP CD/0E05`, and D0073 `LDA #40 / JSL CD0E05` after the
// dissolve): CD/0DFA waits out a running program, CD/0EBD loads the effect, CD/0D33 arms the two program slots,
// `INC $5D9B` runs them, CD/0E14-0E20 waits for the end. Returns 1 while it runs. battle_boss_death_0e05.md.
void battleRolesAtOpen(uint8_t* s) {                      // CC/F156-F1C9, in the action's open
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  int actor = s[BR_ACTION_ACTOR];
  s[BR_ACTION_ROLES] = (uint8_t)actor; s[BR_ACTION_ROLES + 1] = s[BR_COACTOR_SEAT]; s[BR_ACTION_ROLES + 2] = s[BR_COACTOR_SEAT + 1];
  if (actor < 3 && rom) {                                        // CF16C: a party actor's negative co-actors, from CC/FBC8
    if (s[BR_ACTION_ROLES + 1] & 0x80) s[BR_ACTION_ROLES + 1] = CtRomByte(rom, 0x400000L, (long)(ROM_ROLE_COACTOR_TBL + actor * 2));
    if (s[BR_ACTION_ROLES + 2] & 0x80) s[BR_ACTION_ROLES + 2] = CtRomByte(rom, 0x400000L, (long)(ROM_ROLE_COACTOR_TBL + actor * 2 + 1));
  }
  battleRoleVictims(s);
}
static int battleDeathFxFrame(CtBattleHost* h) {
  uint8_t* s = h->mem;
  int fx = h->deathFxId;
  if (h->deathFxT == 0) {
    if (s[BR_FX_PROGRAM_RUNNING]) return 1;                                      // CD/0DFA-0E02
    int gfx = battleFxHasGraphics(battleFxLoadRemap(s, fx));      // CD/0EF8 JSR CD/0E9D
    h->deathFxW = !gfx ? 0 : (s[BR_BATTLE_FLAGS_3] & 0x01) ? 31 : ((s[BR_FIELD_TM] | s[BR_FIELD_TM + 1]) & 0x04) ? 15 : 0;   // CD/0EFD-0F25
    h->deathFxT = 1;
    if (getenv("CT_BATTLE_TRACE"))
      fprintf(stderr, "battle-death-fx f%d slot=%d CD/0E05 fx=%02X w=%d\n", h->frames, h->deathFxSlot, fx, h->deathFxW);
  }
  int f = h->deathFxT++ - 1, w = h->deathFxW;
  if (!battleFxHasGraphics(battleFxLoadRemap(s, fx))) {
    if (f == 0) { battleFxLoadBegin(h, fx); battleFxLoadHead(h, fx); battleFxArmSlots(h, fx); s[BR_FX_PROGRAM_RUNNING]++; return 1; }
  } else if (f <= w + 8) {
    if (f == 0) { battleFxLoadBegin(h, fx); if (w) battleFxLoadPalArm(s); }   // CD/0EDD-0EF5, CD/0F04 / CD/0F20
    if (f == w) battleFxLoadRegs(h);
    if (f == w + 1) battleFxLoadRegs2(h);
    if (f == w + 2) battleFxLoadHead(h, fx);
    if (f >= w + 2 && f <= w + 5) battleFxLoadSheet(h, f - w - 2);
    if (f == w + 6) battleFxLoadFill(h);
    if (f == w + 7) battleFxLoadMap2(h);
    if (f == w + 8) { battleFxLoadEnd(h); battleFxArmSlots(h, fx); s[BR_FX_PROGRAM_RUNNING]++; }   // CD/0E0E JSR CD/0D33, CD/0E11
    return 1;
  }
  // The loop's `JSL CD04AA` comes right after the CD/3E75 whose NMI ran the programs' last frame, so CD/0453 starts on
  // that frame (a frame before the main loop's own CD/0009 would reach it), and its last frame's CD/3E75 (CD/04A2) is
  // one more before the RTL.
  if (h->fxTeardownT) { h->deathFxTd = 1; return 1; }
  if (battleFxTeardownDue(h)) { battleFxTeardown(h); h->deathFxTd = 1; return 1; }
  if (h->deathFxTd == 1) { h->deathFxTd = 2; return 1; }          // CD/0453's RTS this frame: CD/04A2's wait
  return s[BR_FX_PROGRAM_RUNNING] ? 1 : 0;                                       // CD/0E14-0E17
}
static void battleDeathScanNext(CtBattleHost* h);              // (below: C1/881C -> C1/AC5E)
int gTailPend = 0;                                       // C1/881C's tail waits for its scan's routines
int gDissolveOwe;                                        // a dissolve level's D00FB CD/04DB step, for the next frame
void battleAdvanceDissolves(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (h->dissolveRunning >= 0 && !h->dissolveActive[h->dissolveRunning]) h->dissolveRunning = -1;
  int slot = h->dissolveRunning;
  if (slot >= 0) {
    // Every frame of a routine returns from a CD/3E75 -- the $CCEA loop's, CD/3E3B's ten, CD/3ED2's `INC $CA26 / JSR
    // CD/3E75` per level -- whose `JSL C1/0012` is C1/10E3, the menu pass on the frame service's `$993A`.
    if (s[BR_MENU_PASS_REQ]) { s[BR_MENU_PASS_REQ] = 0; s[BR_GROUP_UPLOAD_REQ] = 0; battleMenuPass(h, 0, "frozen"); }
    if (gDissolveOwe) { gDissolveOwe = 0; if (s[BR_MSG_DRAW_STATE]) battleTypewriterStep(h); }   // (after the pass: D00FB's CD/04AA)
    if (h->deathSfxDue[slot] > 0) return;                         // its routine still waits on $CCEA (battleDeathSfxTick)
    if (h->deathFxSlot == slot) {                                 // inside CD/0E05
      if (battleDeathFxFrame(h)) return;
      if (h->deathFxId == 0x40 && h->glb) h->glb[B7_FIELD_HDMA_TM] = (uint8_t)(s[BR_PPU_STAGE_TM] & 0xFE);   // D0079-D007E
      h->deathFxSlot = -1;
      if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battle-death-fx f%d slot=%d CD/0E05 returns\n", h->frames, slot);
    } else {
      int st = h->dissolveStep[slot];
      if (st >= 0 && st < BT_DISSOLVE_LEVELS && ++h->dissolvePkt[slot] < battleDissolvePackets(h, slot)) return;   // CD/3ED2
      h->dissolvePkt[slot] = 0;
      // D00FB `JSL CD04AA`, after the level's upload: CD/0009's service, whose CD/04DB `JSR CD/04DF` types one more
      // character on the frame -- the box steps twice then. The step is owed to the next frame (gDissolveOwe, at the
      // top). battle_death_dissolve_order.md, "Source notes".
      if (st >= 0 && st < BT_DISSOLVE_LEVELS) gDissolveOwe = 1;
      if (++h->dissolveStep[slot] <= BT_DISSOLVE_LEVELS) return;   // CD/00CA-0107: one level per upload
      // The 32 levels dithered the corpse's own mirror in place (CD/010A on CE:F166[cmb]) and shipped it (CD/3ED2 to
      // CE:F17C[cmb], CE:F156[type] bytes): its VRAM and its mirror are blank until a gather builds them again.
      if (g_ctBattleObjUploadHook) g_ctBattleObjUploadHook(s, -2, 3 + slot);
      if (h->deathFxAfter[slot]) {                                // CD/00A0's RTL into D0073 `LDA #40 / JSL CD0E05`
        h->deathFxSlot = slot; h->deathFxId = h->deathFxAfter[slot]; h->deathFxT = 0; h->deathFxTd = 0; h->deathFxAfter[slot] = 0;
        if (battleDeathFxFrame(h)) return;
        h->deathFxSlot = -1;
      }
    }
    h->dissolveActive[slot] = 0; h->dissolveRunning = -1;         // CD/0109 RTL: the corpse is gone
    h->mem[BR_PRESENT + 3 + slot] = 0;                                // CF/FE7B STZ $96F5,X once CD/0024 returns (writer CF:FE7E)
  }
  battleDeathScanNext(h);
  if (gTailPend && h->dissolveRunning < 0) battleTail881C(h);     // C1/AC5E returned: C1/881F-8832 (or it queues again)
}
// The scan waits for the counters: the post-action death scan C1/AC5E is called from C1/881C, the end of the counter
// loop C1/8671-8819. Except C1/863D `JSR C1/B762`: a fallen victim whose block 2 does NOT open with condition 20
// (C1/B488) is scanned right there (C1/B7D5), before the counter loop. disasm/notes/battle_death_dissolve_order.md.
int gEarlyDeath[8], gEarlyScan, gCtrStashed;
static int gCtrStash[4][8];
void battleEarlyDeathB762(CtBattleHost* h) {
  uint8_t* s = h->mem; long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  int any = 0;
  for (int k = 0; k < 8; k++) {                                          // C1/B776-B7C7 over $B3AC
    int v = s[BR_RESOLVED_TARGETS + k];
    if (v < 3 || v == 0xFF || v >= 11) continue;                         // B780-B786
    int slot = v - 3;
    if (s[BR_DEATH_LATCHED + v]) continue;                                         // B78B
    if (s[BR_ROSTER_ID + v] != 0xFF || !h->dissolveActive[slot]) continue;     // B790 (fallen, with a routine to run)
    if (s[BR_HIDDEN_FLAGS_BY_COMBATANT + v] & 0x80) continue;                                  // B797-B79C
    if (rom) {                                                           // B79E-B7AD: block 2's first condition
      int fid = s[BR_STAGED_ID + v];
      long p = aiFlat(CtRomByte(rom, 0x400000L, (long)(ROM_AI_PTR_TABLE + fid * 2)) | (CtRomByte(rom, 0x400000L, (long)(ROM_AI_PTR_TABLE + fid * 2 + 1)) << 8));
      for (int g = 0; g < 0x2000 && p < romLen && CtRomByte(rom, 0x400000L, (long)(p)) != 0xFF; p++, g++) {}
      if (p + 1 < romLen && CtRomByte(rom, 0x400000L, (long)(p + 1)) == AIC_SELF_DYING) continue;
    }
    s[BR_DYING_MARK + v] = 1; s[BR_DEATH_LATCHED + v] = 1; s[BR_DEATH_SCAN_REQ] = 1; s[BR_DYING_MARK_HELD_BY_COMBATANT + v] = 0;   // B7AF-B7BC
    gEarlyDeath[slot] = 1; any = 1;
  }
  if (!any || (s[BR_BATTLE_FLAGS] & 0x20)) { for (int k = 0; k < 8; k++) gEarlyDeath[k] = 0; return; }   // B7C9-B7D3
  // B7D5: the scan, now. The counters the action armed wait for it (C1/8640 comes after the JSR returns).)
  gEarlyScan = 1;
  for (int k = 0; k < 8; k++) {
    gCtrStash[0][k] = h->enCounterDelay[k]; gCtrStash[1][k] = h->enCounterBy[k];
    gCtrStash[2][k] = h->enCounterK[k]; gCtrStash[3][k] = h->enCounterWait[k]; h->enCounterDelay[k] = 0;
  }
  // (A corpse C1/B762 scans has no counter to give: the loop passes a fallen victim without condition 20 at once,
  //  C1/8694-86C8 -> C1/8809. The port armed one for every enemy victim and refused it at the decode, after its delay.)
  for (int k = 0; k < 8; k++) if (gEarlyDeath[k]) gCtrStash[0][k] = 0;
  gCtrStashed = 1;
  if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "earlydeath f%d C1/B762: the scan before the counters\n", h->frames);
}
int battleCounterPhase(const CtBattleHost* h) {
  if (h->actCounter || h->ctrPendSlot >= 0 || h->ctrMsgHold > 0) return 1;
  for (int k = 0; k < 8; k++) if (h->enCounterDelay[k] > 0) return 1;
  return 0;
}
static void battleDeathScanNext(CtBattleHost* h) {
  if (h->dissolveRunning >= 0) return;
  if (gEarlyScan) {                                               // C1/B762's scan: its marked corpses only, counters held
    int left = 0;
    for (int k = 0; k < 8; k++) if (gEarlyDeath[k] && h->dissolveActive[k]) left = 1;
    if (!left) {                                                  // B7DA: back into C1/8640 -- the counters go on
      gEarlyScan = 0; for (int k = 0; k < 8; k++) gEarlyDeath[k] = 0;
      h->mem[BR_DEATH_SCAN_REQ] = 0;                                         // B7DC STZ $AEB2
      if (gCtrStashed) {
        for (int k = 0; k < 8; k++) {
          h->enCounterDelay[k] = gCtrStash[0][k]; h->enCounterBy[k] = gCtrStash[1][k];
          h->enCounterK[k] = gCtrStash[2][k]; h->enCounterWait[k] = gCtrStash[3][k];
        }
        gCtrStashed = 0;
        // C1/B762 returns into C1/8640 on this very frame: the counter loop runs now (its decode, C1/881C), not on the
        // next frame's pass -- the frame's own pass ran before this routine ended (battleDeathHold).
        int armed = 0;
        for (int k = 0; k < 8; k++) if (h->enCounterDelay[k] > 0) armed = 1;
        battleReactiveCounterTick(h, 1);
        if (!armed) battleTail881C(h);                             // no victim to walk: C1/881C's tail at once
      }
      // ...and with no counter left to play, C1/881C's own scan (below) returns into the loop: the action's head.
      if (!battleCounterPhase(h)) h->headPend = 1;
    }
  }
  if (!gEarlyScan && battleCounterPhase(h)) return;               // C1/881C not reached yet
  uint8_t* s = h->mem;
  for (int slot = 7; slot >= 0; slot--) {                         // CF/FE20's loop goes on: highest combatant index first,
    if (!h->dissolveActive[slot]) continue;                       //   the next routine on this frame
    if (gEarlyScan && !gEarlyDeath[slot]) continue;               // (C1/B762's scan: the marked ones only)
    // The gates are read as the scan reaches the corpse, after the counters: a fallen enemy's own block-2 counter can
    // set `$9FF7,X` (leg 113: the Bantam Imp's 7C, $9FFA = 81 at f1395) and then the corpse has no routine at all.
    int cmb = 3 + slot;
    if (s[BR_HIDDEN + cmb]) {                                        // CF/FE28 `LDA $9FF7,X / BNE ->FE7B`
      battleKilledLatchAC5E(s);
      h->dissolveActive[slot] = 0; s[BR_PRESENT + cmb] = 0;           // FE7B STZ $96F5,X
      continue;
    }
    if (!s[BR_OBJ_PRIORITY + cmb]) {                                       // CF/FE36 `LDA $99B5,X / BEQ ->FE7B`, after FE2D-FE33
      battleDeathScanStores(h, cmb);
      h->dissolveActive[slot] = 0; s[BR_PRESENT + cmb] = 0;
      continue;
    }
    if (s[BR_ENEMY_STAGE_REC + 7 + slot * 12] & 0x40) {                           // CF/FE48 `LDA $29C6,Y / AND #40 / BNE ->FE7E`
      battleDeathScanStores(h, cmb);
      h->dissolveActive[slot] = 0; h->deadStanding[slot] = 1;
      h->deadStandFrame[slot] = (uint32_t)CtBattleRenderClock(h);
      continue;
    }
    battleDeathRoutineStart(h, slot); return;
  }
  if (gEarlyScan) return;                                         // (the early scan returns into C1/8640, not the head)
  if (h->headPend) {                                              // the scan returns into the loop: C1/8120's head
    h->headPend = 0; h->deathHeadF = h->frames;                   //   (`$A0FD = 00` and `$0027`++ on the frame of the
    battleIterHead(h);                                            //   last `$96F5` clear)
  }
}
