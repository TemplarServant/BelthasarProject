// battle_status.c - the timer machine C1/8120-8345 of a fight: the staging, the status timers and their handlers C1/B92D, Lifeline, the disabled PC's turn.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include "rom_tables.h"
#include "battle_ram.h"
#include "romview.h"
#include "battle.h"
#include "battle_module.h"
#include "field_ram.h"
#include "menu_ram.h"

// ---- One iteration of the battle main loop's turn machinery (C1/8120-8345) ----
// The head `C1/8120 TDC / INC $0027 / STA $B2C7 / LDA #03 / JSR C1/0003` (the idle tick C1/106E: one iteration is the
// port's logic tick), C1/8130 JSR C1/B223, the end tests, the Wait gate C1/81CA, the timer pass C1/8231 (143 timers
// $AF27, flags $AFB6, bases C1/B947) and, on an odd $0027 only, the cursor pass C1/82A2 ($B179,Y over $B163 -> $B186)
// and the dispatch C1/8313 `JSR ($B92D,X)`. Array 12 is the ATB (handler C1/8461), arrays 0..11 the status timers.
// battle_status_pipeline.md, "THE TIMER MACHINE".
#define ROM_TIMER_FLAG_BASES 0x01B947u   /* C1/B947: the thirteen flag arrays' bases $AFB6 .. $B03A (C1/82C5) */
uint16_t battleW16(const uint8_t* s, int a) { return (uint16_t)(s[a & 0xFFFF] | (s[(a + 1) & 0xFFFF] << 8)); }
void battlePutW16(uint8_t* s, int a, int v) { s[a & 0xFFFF] = (uint8_t)v; s[(a + 1) & 0xFFFF] = (uint8_t)(v >> 8); }
// FD/B555 (C1/FD0A, the staging tail after FD/B7EB): `$AEE6..$AEF6` and `$B19E..$B1BD` zeroed (the page FD/A982
// already cleared; `$5E0D..$5E2C` too, which the port's own walk staging owns -- left to it); then, per seat, the Hero
// Medal: an accessory ($B3BA,seat, FD/AE9F) of B3 runs FD/B3EB -- a weapon (block +0x29) of 3D or 42, the Masamune,
// gets the crit rate +0x45 = 32 (leg 94: Frog's 50% crit, the cartridge's 09 slash where the port played the 08);
// then each seat's two equipment status grants, armor +0x4A == 1 with the index +0x49 and helmet +0x72 == 1 with
// +0x71: X = index * 3, block[CC/2A05[X]] |= CC/2A06[X] (FD/B598-B653, seat 0, 1, 2 for the armor, then the helmet).
void battleBootB555(uint8_t* s) {
  for (int x = 0; x < 0x11; x++) s[BR_ATTACK_HEADER + x] = 0;                // B555-B55E
  for (int x = 0; x < 0x20; x++) s[BR_ENEMY_HIT_BY + x] = 0;                // B560-B56C (and $5E0D,X: see above)
  for (int seat = 0; seat < 3; seat++) {                           // B56E-B594
    if (s[BR_SEAT_ACCESSORY + seat] != 0xB3) continue;
    unsigned b = 0x5E2D + (unsigned)seat * 0x80;
    if (s[b + 0x29] == 0x3D || s[b + 0x29] == 0x42) s[b + 0x45] = 0x32;   // FD/B3EB-B3F8
  }
  const uint8_t* rom = CtBattleRom(NULL);
  if (!rom) return;
  static const int grant[2][2] = { { 0x4A, 0x49 }, { 0x72, 0x71 } };   // armor, then helmet
  for (int g = 0; g < 2; g++)
    for (int seat = 0; seat < 3; seat++) {
      unsigned b = 0x5E2D + (unsigned)seat * 0x80;
      if (s[b + grant[g][0]] != 0x01) continue;                    // `LDA $5E77 / CMP #01 / BNE`
      int x = s[b + grant[g][1]] * 3;                              // `LDA $5E76 / ASL / ADC $5E76 / TAX` (8-bit)
      int y = CtRomByte(rom, 0x400000L, (long)(ROM_EXTRA_EFFECT_TBL + (x & 0xFF)));
      s[(b + y) & 0xFFFF] |= CtRomByte(rom, 0x400000L, (long)(ROM_EXTRA_EFFECT_TBL + 1 + (x & 0xFF)));   // `LDA $5E2D,Y / ORA / STA`
    }
}
// C1/FD27-FD38: the three seats' max HP words (block +$05) kept in $B316/$B318/$B31A -- C1/83BB (the victory) and C1/8425
// (the common exit) put them back -- then C1/FD3E-FD52 `LDY #seat / JSL FD/B363` for seats 0, 1, 2. FD/B363, a seated
// character only (`LDA $AEFF,Y / CMP #FF / BEQ`): the accessory's status grant -- block +$4C bit 7: block[+$1D + +$4D] |=
// +$4E (B37D-B39E; Magus's FF into +$23, the status immunity) -- then the accessory (+$2A) A0 / A1: max HP + 1/4 / + 1/2,
// at most 999 (B3AA-B3E4). The direct page $00-$05 is its scratch: zeroed (B365-B369), $02 = the block offset, $00 / $04 =
// the grant's mask and index.
void battleBootFD27(uint8_t* s) {
  for (int seat = 0; seat < 3; seat++) {                           // FD27-FD38 (16-bit)
    s[BR_SEAT_MAX_HP_SAVED + seat * 2] = s[BR_COMBATANT_BLOCK + 5 + seat * 0x80]; s[BR_SEAT_MAX_HP_SAVED + 1 + seat * 2] = s[BR_COMBATANT_BLOCK + 6 + seat * 0x80];
  }
  for (int seat = 0; seat < 3; seat++) {
    for (int k = 0; k < 6; k++) s[k] = 0;                          // B363 TDC / TAX / STX $00 / STX $02 / STX $04
    if (s[BR_ROSTER_ID + seat] == 0xFF) continue;                        // B36B-B370 -> RTL
    unsigned b = 0x5E2D + (unsigned)seat * 0x80;
    s[0x02] = (uint8_t)(seat * 0x80); s[0x03] = (uint8_t)((seat * 0x80) >> 8);   // B374-B378 TYA / XBA / LSR / STA $02
    if (s[b + 0x4C] & 0x80) {                                      // B37D LDA $5E79,X / BIT #80
      s[0x00] = s[b + 0x4E]; s[0x04] = s[b + 0x4D];                // B385 / B38A
      s[(b + 0x1D + s[b + 0x4D]) & 0xFFFF] |= s[b + 0x4E];         // B38F-B39E LDA $5E4A,X / ORA $00 / STA
    }
    int acc = s[b + 0x2A], hp = s[b + 0x05] | (s[b + 0x06] << 8);  // B3AA LDA $5E57,X / B3B3 LDA $5E32,X
    if (acc == 0xA0) hp += hp >> 2;                                // B3AD CMP #A0 / LSR / LSR / ADC
    else if (acc == 0xA1) hp += hp >> 1;                           // B3CE CMP #A1 / LSR / ADC
    else continue;
    if (hp >= 0x03E7) hp = 0x03E7;                                 // B3BC / B3DC CMP #03E7 / BCC
    s[b + 0x05] = (uint8_t)hp; s[b + 0x06] = (uint8_t)(hp >> 8);   // B3C4 / B3E4 STA $5E32,X
  }
}
// C1/83BB-83CF / C1/8425-8434: the max HPs C1/FD27 kept go back into the blocks.
void battleMaxHpRestore(uint8_t* s) {
  for (int seat = 0; seat < 3; seat++) {
    s[BR_COMBATANT_BLOCK + 5 + seat * 0x80] = s[BR_SEAT_MAX_HP_SAVED + seat * 2]; s[BR_COMBATANT_BLOCK + 6 + seat * 0x80] = s[BR_SEAT_MAX_HP_SAVED + 1 + seat * 2];
  }
}
// ---- The staging, C1/FCFE-FD24: FD/B0D5's first two loops, FD/B4E7, and C1/B093 for the three seats ----
//   FD/B0D5  TDC / TAX / STA $AFB6,X / INX / CPX #008F / BNE      every flag := 0 (arrays 0-12)
//   FD/B0E0  LDA #0A / STA $B045,X / INX / CPX #008F / BCC       every count := 10
//   FD/B4E7  for X = 0..10: `LDA #v / STA <base>,X / STA <timer>,X`, in this order -- array 0 3C, $B158 := 69 (the ATB
//            reload's default, before FD/B7EB), array 1 96, 2 5A, 6 3C, 7 3C, 8 1E, 4 5A, 9 19, 3 6E, 5 3C, 10 3C, 11 78
static void battleLowHpB093(uint8_t* s, int x);
void battleStatusTimerStage(uint8_t* s) {
  for (int x = 0; x < 0x8F; x++) s[BR_COUNTDOWN_FLAG + x] = 0;                // FD/B0D5-B0DE
  for (int x = 0; x < 0x8F; x++) s[BR_COUNTDOWN_EXPIRIES_LEFT + x] = 0x0A;             // FD/B0E0-B0EB
  static const struct { uint16_t base, timer; uint8_t v; } k[] = {  // FD/B4E9-B54B, in the ROM's order
    { BR_COUNTDOWN_RELOAD, BR_COUNTDOWN_TIMER, 0x3C }, { BR_ATB_RELOAD, 0x0000, 0x69 }, { BR_COUNTDOWN_RELOAD + 11 * 1, BR_COUNTDOWN_TIMER + 11 * 1, 0x96 }, { BR_COUNTDOWN_RELOAD + 11 * 2, BR_COUNTDOWN_TIMER + 11 * 2, 0x5A },
    { BR_COUNTDOWN_RELOAD + 11 * 6, BR_COUNTDOWN_TIMER + 11 * 6, 0x3C }, { BR_COUNTDOWN_RELOAD + 11 * 7, BR_COUNTDOWN_TIMER + 11 * 7, 0x3C }, { BR_COUNTDOWN_RELOAD + 11 * 8, BR_COUNTDOWN_TIMER + 11 * 8, 0x1E }, { BR_COUNTDOWN_RELOAD + 11 * 4, BR_COUNTDOWN_TIMER + 11 * 4, 0x5A },
    { BR_COUNTDOWN_RELOAD + 11 * 9, BR_COUNTDOWN_TIMER + 11 * 9, 0x19 }, { BR_COUNTDOWN_RELOAD + 11 * 3, BR_COUNTDOWN_TIMER + 11 * 3, 0x6E }, { BR_COUNTDOWN_RELOAD + 11 * 5, BR_COUNTDOWN_TIMER + 11 * 5, 0x3C }, { BR_COUNTDOWN_RELOAD + 11 * 10, BR_COUNTDOWN_TIMER + 11 * 10, 0x3C },
    { BR_COUNTDOWN_RELOAD + 11 * 11, BR_COUNTDOWN_TIMER + 11 * 11, 0x78 } };
  for (int x = 0; x < 11; x++)                                      // FD/B54E INX / CPX #000B
    for (size_t i = 0; i < sizeof k / sizeof k[0]; i++) {
      s[k[i].base + x] = k[i].v;
      if (k[i].timer) s[k[i].timer + x] = k[i].v;
    }
  for (int seat = 0; seat < 3; seat++) battleLowHpB093(s, seat * 0x80);   // C1/FD16-FD24 (X = 0, 80, 100)
}
// ---- Status timers (disasm/notes/battle_status_pipeline.md sec. S9) ----
// C1/B093: the low-HP bit (block +$02 bit 0), set when curHP <= maxHP / 8, for the three seats every iteration
// (C1/8195-81B3) and at the boot. The status scan's end (C1/302C) reads it: no status record matched and the bit
// set -> pose class $12 (the kneel).
static void battleLowHpB093(uint8_t* s, int x) {
  s[(BR_COMBATANT_FLAGS + x) & 0xFFFF] &= 0xFE;                     // B093-B098
  int maxHp = battleW16(s, BR_MAX_HP + x), curHp = battleW16(s, BR_CUR_HP + x);
  if ((maxHp >> 3) >= curHp) s[(BR_COMBATANT_FLAGS + x) & 0xFFFF] |= 0x01; // B09D-B0AF (BCC = maxHP/8 < curHP)
}
// C1/B0B6, per combatant Y (X = Y*$80), every iteration (C1/8198-81C5): skipped when dead (+1D bit 7); SLEEP (+1E bit 1)
// zeroes the ATB flag $B03A,Y (C1/B279 sets bit 0 again on the next sweep) and an enemy's move request; each status
// flag's bit 0 follows its block bit (table below; bit 7 is left alone). A seat's LOCK latch $A0D1,Y follows +1E bit 3;
// a changed CHAOS bit (+1E bit 2, latch $AE7A,Y) sets $B268,Y = FF so the AI re-runs the enemy's eval; STOP (+1E bit 7)
// sets the move request $5E0A,Y = 04 (stand).
static void battleStatusFlagsB0B6(CtBattleHost* h, int y) {
  uint8_t* s = h->mem;
  int x = (y << 7) & 0xFFFF;
  const int b1D = BR_COMBATANT_STATUS + x, b1E = BR_COMBATANT_STATUS + 1 + x, b20 = BR_COMBATANT_STATUS + 3 + x, b21 = BR_COMBATANT_STATUS + 4 + x, b25 = BR_COMBATANT_STATUS + 8 + x, b26 = BR_COMBATANT_STATUS + 9 + x;
  #define SB(a) s[(a) & 0xFFFF]
  if (!(SB(b1D) & 0x80)) {                                          // B0B6-B0BD
    if (SB(b1E) & 0x02) {                                           // B0C0-B0C5
      SB(BR_ATB_FLAG + y) = 0;                                      // B0C7-B0C9
      if (y >= 3) { SB(BR_MOVE_REQ_BY_COMBATANT + y) = 0; if (y < 11) BT_MVREQ(h, y - 3) = 0; } // B0CC-B0D2 ($5E0D + slot, the port's mvReq)
    }
    static const struct { uint16_t flag, a, b; uint8_t bit; } r[] = {
      { BR_COUNTDOWN_FLAG + 11 * 10, BR_COMBATANT_STATUS + 4, BR_COMBATANT_STATUS + 9, 0x04 }, { BR_COUNTDOWN_FLAG + 11 * 1, BR_COMBATANT_STATUS + 1, 0,      0x40 }, { BR_COUNTDOWN_FLAG + 11 * 8, BR_COMBATANT_STATUS + 1, 0,      0x10 },
      { BR_COUNTDOWN_FLAG + 11 * 9, BR_COMBATANT_STATUS + 4, BR_COMBATANT_STATUS + 9, 0x20 }, { BR_COUNTDOWN_FLAG + 11 * 11, BR_COMBATANT_STATUS + 3, BR_COMBATANT_STATUS + 8, 0x02 }, { BR_COUNTDOWN_FLAG + 11 * 2, BR_COMBATANT_STATUS + 1, 0,      0x20 },
      { BR_COUNTDOWN_FLAG + 11 * 5, BR_COMBATANT_STATUS + 4, BR_COMBATANT_STATUS + 9, 0x40 }, { BR_COUNTDOWN_FLAG + 11 * 3, BR_COMBATANT_STATUS + 3, BR_COMBATANT_STATUS + 8, 0x80 }, { BR_COUNTDOWN_FLAG + 11 * 4, BR_COMBATANT_STATUS + 3, BR_COMBATANT_STATUS + 8, 0x40 },
      { BR_COUNTDOWN_FLAG, BR_COMBATANT_STATUS + 1, 0,      0x80 } }; // B0D5-B1CA, in the ROM's order
    for (size_t i = 0; i < sizeof r / sizeof r[0]; i++) {
      SB(r[i].flag + y) &= 0xFE;
      uint8_t v = SB(r[i].a + x); if (r[i].b) v |= SB(r[i].b + x);
      if (v & r[i].bit) SB(r[i].flag + y) |= 0x01;
    }
  }
  if (y < 3) {                                                      // B1CD CPY #0003 / BCS
    SB(BR_SEAT_LOCKED + y) = 0;                                     // B1D2-B1D4
    if (!(SB(b1D) & 0x80) && (SB(b1E) & 0x08)) { SB(BR_SEAT_LOCKED + y) = 1; return; } // B1D7-B1EA -> B222
  }
  uint8_t chaos = SB(b1E) & 0x04;                                   // B1EC-B1F1
  if (chaos) {
    if (chaos != SB(BR_CHAOS_SEEN + y)) { SB(BR_CHAOS_SEEN + y) = chaos; SB(BR_AI_SECTION_BY_COMBATANT + y) = 0xFF; } // B1F3-B1FD
  } else if ((SB(b1E) ^ SB(BR_CHAOS_SEEN + y)) & 0x04) { SB(BR_AI_SECTION_BY_COMBATANT + y) = 0xFF; SB(BR_CHAOS_SEEN + y) = 0; } // B202-B213
  if (SB(b1E) & 0x80) { SB(BR_MOVE_REQ_BY_COMBATANT + y) = 0x04; if (y >= 3 && y < 11) BT_MVREQ(h, y - 3) = 0x04; } // B216-B21F
  (void)b20; (void)b21; (void)b25; (void)b26;
  #undef SB
}
// C1/8195-81C8: Y = 0..2 -> C1/B093 + C1/B0B6 (X = Y * $80); Y = 3..10 -> C1/B0B6 alone.
void battleStatusFlagsPass(CtBattleHost* h) {
  for (int y = 0; y < 3; y++) { battleLowHpB093(h->mem, y * 0x80); battleStatusFlagsB0B6(h, y); }
  for (int y = 3; y < 11; y++) battleStatusFlagsB0B6(h, y);
}
// C1/8231-828E: the timer pass over all 143 timers. X = $B3C4 walks 0..8E and $B3C0 = X mod 11 is the combatant.
// An active, unexpired flag ($AFB6,X) counts its timer $AF27,X down (0 or reaching 0 -> bit 7, expired), except
// while array 0's flag (STOP) is up for that combatant: then every active timer of the combatant counts the stop
// timer $AF27,c instead, so the ATB stands still. The ROM leaves $B3C0 = 0 and $B3C4 = $008F.
void battleTimerPass(uint8_t* s) {                          // C1/8231-828E
  s[BR_COUNTDOWN_PASS_COMBATANT] = 0; s[BR_COUNTDOWN_PASS_COMBATANT + 1] = 0; s[BR_COUNTDOWN_PASS_INDEX] = 0; s[BR_COUNTDOWN_PASS_INDEX + 1] = 0;      // C1/8233-8239 TDC / TAX / TAY / STY / STY
  for (int x = 0; x < 0x8F; x++) {
    int c = s[BR_COUNTDOWN_PASS_COMBATANT];
    uint8_t f = s[BR_COUNTDOWN_FLAG + x];                                     // C1/823C-823F
    if (f != 0 && !(f & 0x80)) {                                   // C1/8242 BEQ / 8244 BMI
      if (s[BR_COUNTDOWN_FLAG + c]) {                                         // C1/8246-824E
        uint8_t v = (uint8_t)(s[BR_COUNTDOWN_TIMER + c] - 1);                  // C1/8250-8254
        s[BR_COUNTDOWN_TIMER + c] = v;
        if (v == 0) s[BR_COUNTDOWN_FLAG + c] |= 0x80;                         // C1/8257-825B -> 826F (X = $B3C0)
      } else {
        int expired = 1;
        if (s[BR_COUNTDOWN_TIMER + x]) {                                       // C1/825D-8265
          s[BR_COUNTDOWN_TIMER + x]--;                                         // C1/8267-826B
          expired = (s[BR_COUNTDOWN_TIMER + x] == 0);                          // C1/826D
        }
        if (expired) s[BR_COUNTDOWN_FLAG + x] |= 0x80;                        // C1/826F-8274
      }
    }
    s[BR_COUNTDOWN_PASS_COMBATANT]++; if (s[BR_COUNTDOWN_PASS_COMBATANT] >= 0x0B) s[BR_COUNTDOWN_PASS_COMBATANT] = 0;             // C1/8277-8281
    s[BR_COUNTDOWN_PASS_INDEX] = (uint8_t)(x + 1);                                  // C1/8284-8288
  }
}
// C1/82A2-8311 (odd $0027 only): the cursor pass, for the thirteen arrays Y = 0..12, $AEC3 = $1000 >> Y. Each cursor
// $B179,Y walks the turn order $B163; the first combatant whose flag (C1/B947[Y] + cmb, 16-bit) has bit 7 sets the
// array's $B186 bit. Note: an FF entry is read, not skipped (battle_status_pipeline.md, "The cursor pass reads the FF
// turn-order entry").
void battleCursorPass(uint8_t* s) {                         // C1/82A9-8311
  const uint8_t* rom = CtBattleRom(NULL);
  for (int y = 0; y < 13; y++) {                                   // C1/830D CMP #0D
    uint16_t base = rom ? (uint16_t)(CtRomByte(rom, 0x400000L, (long)(ROM_TIMER_FLAG_BASES + 2 * y)) | (CtRomByte(rom, 0x400000L, (long)(ROM_TIMER_FLAG_BASES + 2 * y + 1)) << 8))
                        : (uint16_t)(BR_COUNTDOWN_FLAG + 11 * y);  // (the table is $AFB6 + 11Y, so no ROM gives the same)
    for (;;) {
      int cur = s[BR_COUNTDOWN_CURSOR + y];                                     // C1/82B4-82B9
      int cmb = s[(BR_TURN_ORDER + cur) & 0xFFFF];                 // C1/82BA LDA $B163,X
      if (s[(base + cmb) & 0xFFFF] & 0x80) {                       // C1/82C5-82D5
        battlePutW16(s, BR_COUNTDOWN_DUE_MASK, battleW16(s, BR_COUNTDOWN_DUE_MASK) | (0x1000 >> y)); // C1/82D7-82DF
        s[BR_COUNTDOWN_CURSOR + y] = (uint8_t)(cur + 1);                        // C1/82E5-82EE
        break;
      }
      s[BR_COUNTDOWN_CURSOR + y] = (uint8_t)(cur + 1);                          // C1/82F0-82F6
      if (s[BR_COUNTDOWN_CURSOR + y] >= 0x0B) { s[BR_COUNTDOWN_CURSOR + y] = 0; break; }     // C1/82F9-82FE
    }
  }
  s[BR_COUNTDOWN_ARRAY_BIT] = 0; s[BR_COUNTDOWN_ARRAY_BIT + 1] = 0;                                    // C1/8307 LSR $AEC3 x13: $1000 -> 0
}
// ---- Status handlers, C1/B92D[k] (dispatched by C1/8318-8340 in array order, the ATB's C1/8461 last) ----
// Every handler opens with the combatant the cursor pass just found (the cursor already stepped past it; a cursor at 0
// means it wrapped: $AEC7).
static int battleStatusHandlerCmb(const uint8_t* s, int k) {
  int cur = s[BR_COUNTDOWN_CURSOR + k];
  if (!cur) cur = s[BR_TURN_ORDER_COUNT];
  return s[(BR_TURN_ORDER + ((cur - 1) & 0xFF)) & 0xFFFF];
}
// C1/E89F: $0E = $B1FD * 4 + $AD9B * $2C (the multiply through C1/C90B, whose $28/$2A/$2C/$2E it leaves).
int battleRecIndexE89F(uint8_t* s, int y) {
  s[0x0E] = 0; s[0x0F] = 0;                                        // E89F-E8A1 TDC / TAX / STX $0E
  s[0x0E] = (uint8_t)(y << 2);                                     // E8A3-E8A8
  s[0x2A] = s[BR_POPUP_SET]; s[0x2B] = 0; s[0x28] = 0x2C; s[0x29] = 0;   // E8AA-E8B3
  battleMul16(s, 0);                                               // E8B5 JSR C1/C90B
  s[0x0E] = (uint8_t)(s[0x2C] + s[0x0E]);                          // E8B8-E8BD (8-bit)
  return s[0x0E];
}
// C1/EBF8: $B203 := $B202; bit 7 negates $AD89 (a restore); the slot $B328 + $B2C7 * $2C + Y * 4 := $AD89, its flag byte
// $B32B := $B203 (bit 6 = the MP lane, bit 5 = no apply).
void battleStatusStageEBF8(uint8_t* s, int y) {
  s[BR_DELTA_STAGE_FLAGS_COPY] = s[BR_DELTA_STAGE_FLAGS];                                           // EBF8-EBFC
  if (s[BR_DELTA_STAGE_FLAGS] & 0x80) battlePutW16(s, BR_STAGE_AMOUNT, (0x10000 - battleW16(s, BR_STAGE_AMOUNT)) & 0xFFFF); // EC03-EC0C
  s[0x28] = s[BR_EFFECT_INDEX]; s[0x29] = 0; s[0x2A] = 0x2C; s[0x2B] = 0;   // EC12-EC1B
  battleMul16(s, 0);                                               // EC1D JSR C1/C90B
  int slot = (uint8_t)((y << 2) + s[0x2C]);                        // EC20-EC26 (8-bit)
  battlePutW16(s, BR_DELTA_SLOT_VALUE + slot, battleW16(s, BR_STAGE_AMOUNT)); // EC27-EC2C
  s[BR_DELTA_SLOT_FLAGS + slot] = s[BR_DELTA_STAGE_FLAGS_COPY];                                    // EC32-EC35
}
// C1/EC7F (from C1/AC85 after a status action, and from C1/8B0C directly): applies every staged slot of all three sets.
// A set whose flag byte has bit 5 is zeroed first (EC39). Set 0's bit 6 selects the MP lane alone (ED1D, clamped to
// [0, maxMP]); otherwise curHP -= each set without bit 6 (ECC7: <= 0 -> dead unless already dead or off the roster;
// > maxHP -> maxHP). ED84 clears $B328..$B3AB. Deaths go through battleApplyHpED1A (what C1/ED04 + FD/ABA2 do),
// without battleApplyDamage's when-hit counter: EC7F arms none.
void battleApplySlotsEC7F(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int c = 0; c < 11; c++) {                                   // EC39-EC7E
    int y = c * 4;
    if ((s[BR_DELTA_SLOT_FLAGS + y] | s[BR_DELTA_SLOT_FLAGS + 0x2C + y] | s[BR_DELTA_SLOT_FLAGS + 0x58 + y]) & 0x20) {
      battlePutW16(s, BR_DELTA_SLOT_VALUE + y, 0); battlePutW16(s, BR_DELTA_SLOT_VALUE + 0x2C + y, 0); battlePutW16(s, BR_DELTA_SLOT_VALUE + 0x58 + y, 0);
      if (c >= 3) { s[BR_DEATH_SCAN_REQ] = 0; s[BR_DYING_MARK + c] = 0; s[BR_DEATH_LATCHED + c] = 0; }
    }
  }
  for (int c = 0; c < 11; c++) {                                   // EC82-ED81
    int y = c * 4, tb = battleBlock(c), deadPath = 0;
    if (!(s[BR_DELTA_SLOT_FLAGS + y] & 0x40)) {                                 // EC85-EC8C
      int d = 0;
      for (int k = 0; k < 3; k++) {
        int yy = y + k * 0x2C;
        if (!(s[BR_DELTA_SLOT_FLAGS + yy] & 0x40)) d += (int16_t)battleW16(s, BR_DELTA_SLOT_VALUE + yy); // EC8F-ECC4
      }
      int hp = (battleW16(s, tb + 3) - d) & 0xFFFF;
      if ((hp & 0x8000) || hp == 0) {                             // ECC7-ECCF
        deadPath = 1;
        if ((s[tb + 0x1D] & 0x80) || s[BR_ROSTER_ID + c] == 0xFF) battlePutW16(s, tb + 3, 0);   // ECDE-ECF0 -> ED0C
        else battleApplyHpED1A(h, c, d);                           // ECF2-ED12: FD/ABA2 (an enemy), +1D |= 80, HP 0
      } else battleApplyHpED1A(h, c, d);                           // ECD1-ED17 (the maxHP clamp inside)
      // ...for EVERY combatant, staged or not: ECD1 `CMP $5E32,X / BCC / LDA $5E32,X` follows the three subtractions
      // whatever they took, so a curHP above its maximum comes down at the next action's close. battle_status_pipeline.md.
    }
    if (!deadPath) {                                               // ED1D-ED65
      int mp = battleW16(s, tb + 7);
      for (int k = 0; k < 3; k++) {
        int yy = y + k * 0x2C;
        if (s[BR_DELTA_SLOT_FLAGS + yy] & 0x40) mp = (mp - battleW16(s, BR_DELTA_SLOT_VALUE + yy)) & 0xFFFF;
      }
      if (mp & 0x8000) mp = 0; else if (mp >= battleW16(s, tb + 9)) mp = battleW16(s, tb + 9);
      battlePutW16(s, tb + 7, mp);
    }
  }
  memset(s + BR_DELTA_SLOT_VALUE, 0, 0x84);                        // ED84 JSL FD/ACFD
}
// C1/895B with A = 7F (C1/8943 / C1/8BAF): stages $AE91-$AE96, then C1/AC57 -> C1/BFA4 -> the action state C1/4058:
// `INC $A0FD / JSL CC/F06B` this frame, `STZ $E5 / JSL CC/F102` the next, `INC $A013` + CC/F156 + C1/4310 the one
// after (battleStatusActOpen). The script (CE/8288: `50 | 2E | 01`) shows the staged numbers; the close's C1/AC85
// applies them (battleStatusActClose).
static void battleStatusActStage(CtBattleHost* h, int handler) {
  uint8_t* s = h->mem;
  s[BR_ACTION_ID] = 0x7F; s[BR_ACTION_ACTOR] = 0; s[BR_ACTION_KIND] = 2;                  // C1/895B-8966
  s[BR_ACTION_HDR_FLAGS] = 0; s[BR_PRIMARY_TARGET_MASK] = 0; s[BR_PRIMARY_TARGET_MASK + 1] = 0x80;                  // C1/8966-8970
  s[BR_WALKERS_HELD]++;                                                     // C1/4058 INC $A0FD
  CtBattlePcLadderWipe(h);                                         // C1/405B JSL CC/F06B
  h->stActOpenAt = h->frames + 2; h->stActHandler = handler;
  if (getenv("CT_BATTLE_TRACE"))
    fprintf(stderr, "status-act f%d handler=%d AE93=7F tgt=%d AD9C=%02X%02X kind=%02X B202=%02X\n", h->frames, handler,
            s[BR_FORMULA_TARGET], s[BR_POPUP_REC_VALUE + 1 + s[0x0E]], s[BR_POPUP_REC_VALUE + s[0x0E]], s[BR_POPUP_REC_KIND + s[0x0E]], s[BR_DELTA_STAGE_FLAGS]);
}
// The poison (C1/88C5) and MP (C1/8B86) handlers' shared tail up to the action: $B1FD = Y, C1/E89F, the record
// ($AD9C,X := $AD89, $AD9E,X := kind), $B202 := flag, C1/EBF8, C1/895B.
static void battleStatusActFromHandler(CtBattleHost* h, int y, int kind, int flag, int handler) {
  uint8_t* s = h->mem;
  s[BR_FORMULA_TARGET] = (uint8_t)y;                                          // TYA / STA $B1FD
  int x = battleRecIndexE89F(s, y);                                // JSR C1/E89F
  battlePutW16(s, BR_POPUP_REC_VALUE + x, battleW16(s, BR_STAGE_AMOUNT)); // $AD9C,X := $AD89
  s[BR_POPUP_REC_KIND + x] = (uint8_t)kind;                                   // $AD9E,X := 3 (damage) / 2 (MP)
  s[BR_DELTA_STAGE_FLAGS] = (uint8_t)flag;                                       // $B202 := 00 / C0
  battleStatusStageEBF8(s, y);                                     // JSR C1/EBF8
  battleStatusActStage(h, handler);                                // LDA #7F / JSR C1/895B
}
static uint16_t battleStatusB186(const uint8_t* s) { return battleW16(s, BR_COUNTDOWN_DUE_MASK); }
static void battleStatusB186And(uint8_t* s, uint16_t m) { battlePutW16(s, BR_COUNTDOWN_DUE_MASK, battleStatusB186(s) & m); }
// The twelve status handlers (C1/B92D[0..11]); Y = the combatant, X = Y * $80 (its block). Each re-arms its flag and
// timer, clears its own $B186 bit and counts the expiries down from 10 (the tenth ends the status). Per-handler table:
// disasm/notes/battle_status_pipeline.md, "The twelve status handlers (C1/B92D)".
static void battleStatusHandler(CtBattleHost* h, int k) {
  uint8_t* s = h->mem;
  #define SB(a) s[(a) & 0xFFFF]
  int y = battleStatusHandlerCmb(s, k), x = (y << 7) & 0xFFFF;
  int tr = getenv("CT_BATTLE_TRACE") != NULL;
  if (tr) fprintf(stderr, "status-expire f%d array=%d cmb=%d timer=%02X count=%02X st=%02X/%02X/%02X/%02X\n", h->frames, k, y,
                  SB(BR_COUNTDOWN_TIMER + 11 * k + y), SB(BR_COUNTDOWN_EXPIRIES_LEFT + 11 * k + y), SB(BR_COMBATANT_STATUS + 1 + x), SB(BR_COMBATANT_STATUS + 3 + x), SB(BR_COMBATANT_STATUS + 4 + x), SB(BR_COMBATANT_STATUS + 5 + x));
  switch (k) {
    case 0:                                                        // C1/8876
      SB(BR_COUNTDOWN_FLAG + y) = 1; SB(BR_COUNTDOWN_TIMER + y) = SB(BR_COUNTDOWN_RELOAD + y); // 8888-8890
      battleStatusB186And(s, 0x0FFF);                              // 8893-889B
      if (--SB(BR_COUNTDOWN_EXPIRIES_LEFT + y) == 0) {             // 88A1-88A8
        SB(BR_COUNTDOWN_EXPIRIES_LEFT + y) = 0x0A;                 // 88AA-88AC
        SB(BR_COMBATANT_STATUS + 1 + x) &= 0x7F;                   // 88B8-88BD: STOP ends
        SB(BR_COUNTDOWN_FLAG + y) = 0;                             // 88C0-88C1
      }
      break;
    case 1:                                                        // C1/88C5
      if (!(SB(BR_COMBATANT_STATUS + x) & 0x80) && (SB(BR_COMBATANT_STATUS + 1 + x) & 0x40)) { // 88E1-88F2
        SB(BR_COUNTDOWN_FLAG + 11 * 1 + y) = 1;                    // 88F5-88F7
        SB(BR_COUNTDOWN_TIMER + 11 * 1 + y) = (uint8_t)(SB(BR_COUNTDOWN_RELOAD + 11 * 1 + y) + SB(BR_COMBATANT_STAMINA + x)); // 88FA-8901 (+37, 8-bit)
        s[0x2A] = (uint8_t)((SB(BR_COMBATANT_STAMINA + x) >> 1) + 8); // 8904-890C: `STA $2A` 8-bit, $2B kept
        s[0x28] = SB(BR_MAX_HP + x); s[0x29] = SB(BR_MAX_HP + 1 + x); // 890E-8916: maxHP
        battleDiv32(s, 0);                                         // 8918 JSR C1/C92A (ADC #08 left the carry clear)
        s[BR_STAGE_AMOUNT] = s[0x2C]; s[BR_STAGE_AMOUNT + 1] = s[0x2D];                  // 891B-891D
        battleStatusActFromHandler(h, y, 3, 0x00, 1);              // 8920-8945 (the $B186 clear waits for the close)
        return;
      }
      battleStatusB186And(s, 0x17FF);                              // 894C-8954
      break;
    case 2: case 3: case 4: case 5: case 10: {
      static const struct { uint16_t flag, timer, base, count, blk; uint8_t keep; uint16_t mask; } t[11] = {
        [2]  = { BR_COUNTDOWN_FLAG + 11 * 2, BR_COUNTDOWN_TIMER + 11 * 2, BR_COUNTDOWN_RELOAD + 11 * 2, BR_COUNTDOWN_EXPIRIES_LEFT + 11 * 2, 0x0000, 0x00, 0x1BFF }, // C1/8975 (no block write)
        [3]  = { BR_COUNTDOWN_FLAG + 11 * 3, BR_COUNTDOWN_TIMER + 11 * 3, BR_COUNTDOWN_RELOAD + 11 * 3, BR_COUNTDOWN_EXPIRIES_LEFT + 11 * 3, BR_COMBATANT_STATUS + 3, 0x7F, 0x1DFF }, // C1/89B9
        [4]  = { BR_COUNTDOWN_FLAG + 11 * 4, BR_COUNTDOWN_TIMER + 11 * 4, BR_COUNTDOWN_RELOAD + 11 * 4, BR_COUNTDOWN_EXPIRIES_LEFT + 11 * 4, BR_COMBATANT_STATUS + 3, 0xBF, 0x1EFF }, // C1/8A05
        [5]  = { BR_COUNTDOWN_FLAG + 11 * 5, BR_COUNTDOWN_TIMER + 11 * 5, BR_COUNTDOWN_RELOAD + 11 * 5, BR_COUNTDOWN_EXPIRIES_LEFT + 11 * 5, BR_COMBATANT_STATUS + 4, 0xBF, 0x1F7F }, // C1/8A51
        [10] = { BR_COUNTDOWN_FLAG + 11 * 10, BR_COUNTDOWN_TIMER + 11 * 10, BR_COUNTDOWN_RELOAD + 11 * 10, BR_COUNTDOWN_EXPIRIES_LEFT + 11 * 10, BR_COMBATANT_STATUS + 4, 0xFB, 0x1FFB } }; // C1/8BB9
      SB(t[k].flag + y) = 1; SB(t[k].timer + y) = SB(t[k].base + y);       // the re-arm
      battleStatusB186And(s, t[k].mask);                                   // the handler's own bit
      if (--SB(t[k].count + y) == 0) {                                     // the tenth expiry
        SB(t[k].count + y) = 0x0A;
        if (t[k].blk) SB(t[k].blk + x) &= t[k].keep;                       // the status bit (Slow keeps its own)
        SB(t[k].flag + y) = 0;
      }
      break; }
    case 8: {                                                      // C1/8A9F
      SB(BR_COUNTDOWN_FLAG + 11 * 8 + y) = 1; SB(BR_COUNTDOWN_TIMER + 11 * 8 + y) = SB(BR_COUNTDOWN_RELOAD + 11 * 8 + y); // 8ABB-8AC3
      if ((SB(BR_COMBATANT_STATUS + 3 + x) | SB(BR_COMBATANT_STATUS + 8 + x)) & 0x80) SB(BR_COUNTDOWN_TIMER + 11 * 8 + y) = SB(BR_COUNTDOWN_RELOAD + 11 * 8 + y) >> 1; // 8AC6-8AD4
      if (SB(BR_COMBATANT_STATUS + 1 + x) & 0x20) SB(BR_COUNTDOWN_TIMER + 11 * 8 + y) = (uint8_t)(SB(BR_COUNTDOWN_RELOAD + 11 * 8 + y) << 1); // 8AD7-8AE2
      battleStatusB186And(s, 0x1FEF);                              // 8AE5-8AED
      if (SB(BR_COMBATANT_STATUS + 1 + x) & 0x10) {                // 8AF3-8AF8
        battlePutW16(s, BR_STAGE_AMOUNT, 1);                       // 8AFA-8AFD
        s[BR_FORMULA_TARGET] = (uint8_t)y; s[BR_DELTA_STAGE_FLAGS] = 0;                     // 8B00-8B06
        battleStatusStageEBF8(s, y);                               // 8B09 JSR C1/EBF8
        battleApplySlotsEC7F(h);                                   // 8B0C JSR C1/EC7F
      }
      break; }
    case 9: {                                                      // C1/8B10
      SB(BR_COUNTDOWN_FLAG + 11 * 9 + y) = 1; SB(BR_COUNTDOWN_TIMER + 11 * 9 + y) = SB(BR_COUNTDOWN_RELOAD + 11 * 9 + y); // 8B2C-8B34
      if (SB(BR_COMBATANT_STATUS + 8 + x) & 0x80) SB(BR_COUNTDOWN_TIMER + 11 * 9 + y) = SB(BR_COUNTDOWN_RELOAD + 11 * 9 + y) >> 1; // 8B37-8B45 (the +20 load is overwritten)
      if (SB(BR_COMBATANT_STATUS + 1 + x) & 0x20) SB(BR_COUNTDOWN_TIMER + 11 * 9 + y) = (uint8_t)(SB(BR_COUNTDOWN_RELOAD + 11 * 9 + y) << 1); // 8B48-8B53
      battleStatusB186And(s, 0x1FF7);                              // 8B56-8B5E
      if (--SB(BR_COUNTDOWN_EXPIRIES_LEFT + 11 * 9 + y) != 0) break; // 8B64-8B6B
      SB(BR_COUNTDOWN_EXPIRIES_LEFT + 11 * 9 + y) = 0x0A;          // 8B6D-8B6F
      if (SB(BR_COMBATANT_STATUS + x) & 0x80) break;               // 8B72-8B79
      if (!((SB(BR_COMBATANT_STATUS + 4 + x) | SB(BR_COMBATANT_STATUS + 9 + x)) & 0x20)) break; // 8B7C-8B84
      battlePutW16(s, BR_STAGE_AMOUNT, 5);                         // 8B86-8B89
      battleStatusActFromHandler(h, y, 2, 0xC0, 9);                // 8B8C-8BB1
      return; }
    default: break;                                                // 6 C1/8A9D, 7 C1/8A9E, 11 C1/8C08: RTS
  }
  #undef SB
}
// ---- Lifeline, run inside the dead-flag sweep (battle_status_pipeline.md sec. S9.5.1) ----
// battleDeadFlagOne's arm 4 staged everything up to C1/AC57; C1/B376 JSR C1/AC57 -> C1/4058 with $AE93 = 7A runs the
// status timers' action machinery (battleStatusActOpen; config CD/45A6[7A], script CE/81E0). Its close applies the
// staged heal (C1/AC85 -> C1/EC7F) and posts the message (battleLifelineMsgPost); the message's last frame resumes the
// sweep at the next seat and then its caller (battleLifelineResume).
void battleLifelineStage(CtBattleHost* h, int y, int cont) {
  uint8_t* s = h->mem;
  s[BR_WALKERS_HELD]++;                                                     // C1/4058 INC $A0FD
  CtBattlePcLadderWipe(h);                                         // C1/405B JSL CC/F06B
  h->stActOpenAt = h->frames + 2; h->stActHandler = BATTLE_LL_HANDLER; h->stActKind = 0;
  h->llSeat = y; h->llCont = cont; h->llMsgT = -1;
  if (getenv("CT_BATTLE_TRACE"))
    fprintf(stderr, "lifeline f%d seat%d stage AD89=%02X%02X B328=%02X%02X AE95=%02X%02X cont=%d (C1/B30F -> C1/AC57)\n",
            h->frames, y, s[BR_STAGE_AMOUNT + 1], s[BR_STAGE_AMOUNT], s[BR_DELTA_SLOT_VALUE + 1 + 4 * y], s[BR_DELTA_SLOT_VALUE + 4 * y], s[BR_PRIMARY_TARGET_MASK + 1], s[BR_PRIMARY_TARGET_MASK], cont);
}
// CD/0021 -> CD/01B3, the results message machine with A = the id over table CE:EF11: the table's sound (D1:EE99[id],
// FF = none), CD/025E's bytes and the render. Its frames are battleMsg01B3Frame's.
void battleMsg01B3Post(CtBattleHost* h, int id) {
  uint8_t* s = h->mem;
  s[BR_MSG_TABLE_PTR] = 0x11; s[BR_MSG_TABLE_PTR + 1] = 0xEF; s[BR_MSG_TABLE_PTR + 2] = 0xCE;            // CD/01B6-01BE
  { long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    int snd = (rom && rl > (long)(ROM_MSG_SND_TBL + id)) ? CtRomByte(rom, 0x400000L, (long)(ROM_MSG_SND_TBL + id)) : 0xFF;
    if (snd != 0xFF) battleSfxPost(h, 0x18, (uint8_t)snd, 0x80); }  // CD/01C3-01CE
  s[BR_MSG_ID] = (uint8_t)id; s[BR_MSG_DWELL_ON] = 0; s[FR_TEXT_NUMBER_HEX] = 0;           // CD/025E-0264
  s[BR_MSG_DEST_PTR] = 0x00; s[BR_MSG_DEST_PTR + 1] = 0xB4; s[BR_MSG_DEST_PTR + 2] = 0x7E; s[MR_VWF_MODE] = 0;   // CD/0267-0272
  memset(s + BR_MSG_STRIP, 0, 0x400);                              // CD/0275 JSR CD/0239
  battleMsgVwfBegin(h);                                            // CD/0278 JSL C2/0003
  battleMsgVwfRun(h, 0x40);                                        // CD/027C-0282: `LDA #40 / STA $0213 / JSL C2/0009`
}
// CD/01B3's frames after the post, one call a frame (*t counts them): the box at frame 2, the dwell from frame 19 (cut
// by a held A), the close and 16 more frames to the RTL -- returns 1 on that frame. Frame by frame:
// battle_status_pipeline.md, "The lifeline's message timing (CD/01B3)".
int battleMsg01B3Frame(CtBattleHost* h, int* tp, int* closep, int aHeld) {
  uint8_t* s = h->mem;
  int t = ++*tp;
  if (t == 2) { s[BR_MSG_WINDOW_PRESET] = 0x10; s[BR_TILEMAP_UPLOAD_REQ]++; }                   // CD/028C-0291
  if (t >= 3 && s[BR_MENU_PASS_REQ]) { s[BR_MENU_PASS_REQ] = 0; s[BR_GROUP_UPLOAD_REQ] = 0; battleMenuPass(h, 0, "frozen"); }   // CD/3E78 JSL C1/0012 -> C1/10E3
  if (*closep < 0 && t >= 19) {                                    // CD/01DB-01FB: the dwell
    long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    int idx = (s[BR_CONFIG_CURSOR_MEMORY] >> 3) & 7;                                // CD/01A5
    int dwell = (rom && rl > (long)(ROM_MSG_DWELL_TBL + idx)) ? CtRomByte(rom, 0x400000L, (long)(ROM_MSG_DWELL_TBL + idx)) : 0xA0;
    if (aHeld || t >= 18 + dwell) {
      s[BR_MSG_WINDOW_PRESET] = 0; s[BR_MSG_DWELL_ON] = 0; s[BR_TILEMAP_UPLOAD_REQ]++;                   // CD/01FD-0203
      *closep = t;
      if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "msg01B3 f%d close id=%02X\n", h->frames, s[BR_MSG_ID]);
    }
    return 0;
  }
  return *closep >= 0 && t >= *closep + 16;                        // CD/0206 JSR CD/020A, CD/0209 RTL
}
// C1/B379-B386: `$0200 = $AF0A,$B1FD` (the revived PC's char id), `LDA #09 / JSL CD/0021` -> CD/01B3 with id 9
// (CE:EF11[9] = "<name> got up!"; D1:EE99[9] = FF, no sound).
static void battleLifelineMsgPost(CtBattleHost* h) {
  uint8_t* s = h->mem;
  s[FR_TEXT_ARGS] = s[BR_STAGED_ID + s[BR_FORMULA_TARGET]];                               // B379-B381
  battleMsg01B3Post(h, 0x09);
  h->llMsgT = 0; h->llMsgClose = -1;
  if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "lifeline f%d msg-post id=09 char=%02X (CD/0021)\n", h->frames, s[FR_TEXT_ARGS]);
}
// The sweep goes on after the revive (C1/B38A JSL FD/ACEE, STZ $24, RTS into C1/B237 for the next Y); when it ends,
// control returns to its caller: 1 = the iteration's C1/8133 on, 2 = the ATB handler's tail after an action (C1/8629 ->
// C1/881C), 3 = the dispatch's end. Returns 2 for the iteration's continuation, 1 when another revive stopped the
// sweep again, else 0.
static int battleLifelineResume(CtBattleHost* h) {
  uint8_t* s = h->mem;
  battleShowRecordsClear(s);                                       // B38A JSL FD/ACEE
  s[0x24] = 0;                                                     // B38E STZ $24
  int y = h->llSeat, cont = h->llCont;
  h->llSeat = -1; h->llCont = 0; h->llMsgT = -1;
  if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "lifeline f%d resume sweep at %d cont=%d\n", h->frames, y + 1, cont);
  if (battleDeadFlagSweep(h, y + 1, cont)) return 1;               // the next fallen PC with a lifeline
  if (cont == LL_CONT_ITER) return 2;
  { int k = h->llSlot; h->llSlot = -1; battleH12TailRest(h, k); }  // C1/8629 .. C1/881C (the step of the turn, the eval)
  s[BR_COUNTDOWN_ARRAY_BIT] = 0; s[BR_COUNTDOWN_ARRAY_BIT + 1] = 0;                                    // C1/8339: the dispatch loop's end
  h->iterPh = 0; s[BR_GROUP_UPLOAD_REQ] = 0;                                    // (C1/4062's STZ $E5 still stands)
  battleIterHead(h);                                               // C1/8345 .. C1/83AE JMP C1/8120: the next head
  return 0;
}
// The lifeline's message, a frame of CD/01B3 (battleMsg01B3Frame); its last frame resumes the sweep.
int battleLifelineMsgTick(CtBattleHost* h, int aHeld) {
  if (!battleMsg01B3Frame(h, &h->llMsgT, &h->llMsgClose, aHeld)) return 0;
  return battleLifelineResume(h);
}
// The close of a status action (C1/41BA's return into C1/AC57): C1/AC85 -> C1/EC7F applies the staged slot, then the
// handler's own tail (its FD/ACEE is the close's battleShowRecordsClear; its $B186 bit). The dispatch resumes at the
// next array (battleStatusResume). The revive's action 7A returns into the sweep instead (C1/B379): its message.
void battleStatusActClose(CtBattleHost* h) {
  battleApplySlotsEC7F(h);                                         // C1/AC85 JSR C1/EC7F
  if (h->stActHandler == BATTLE_LL_HANDLER) { h->stActHandler = -1; battleLifelineMsgPost(h); return; }
  if (h->stActHandler == 1) battleStatusB186And(h->mem, 0x17FF);   // C1/8948 JSL FD/ACEE, C1/894C-8954
  h->stResumeX = h->stActHandler + 1;                              // back into C1/8339 INX
  h->stActHandler = -1;
}
// C1/8313-8340 (odd $0027): X = 0..12, `LDA $AEC3 / BIT $B186 / BEQ` with $AEC3 = $1000 >> X, `JSR ($B92D,X)`. A status
// action suspends the loop inside its handler (the ROM runs the action there); battleStatusResume picks it up again.
void battleStatusDispatch(CtBattleHost* h, int from) {
  uint8_t* s = h->mem;
  for (int x = from; x < 13; x++) {
    if (!(battleStatusB186(s) & (0x1000 >> x))) {                 // C1/8324-832A
      // The ROM keeps the ATB's bit set while any PC turn is pending ($B188, C1/860D), so C1/8461 and its exit's
      // C1/883D run on every odd pass then. Not every exit of the port's handler passes through C1/860D's test, so a
      // pass that finds the bit clear with a command or a turn pending runs the handler here.
      if (x == 12 && h->schedN > 0) { battleTurnHandler12(h); if (h->stActOpenAt >= 0) { h->stResumeX = -1; return; } continue; }
      // ...and it is the WHOLE handler that runs then, its entry check included: C1/847E reads the combatant at the cursor
      // - 1 again (`$AEC7 - 1` once the cursor pass has walked off the end), so an enemy that sat ready behind the arrival
      // gate C1/84B8 takes its turn on the first odd pass after its walk's C1/3833 set `$9826,X`. battle_menu_pass.md.
      if (x == 12 && (s[BR_CMD_PENDING] | s[BR_CMD_PENDING + 1] | s[BR_CMD_PENDING + 2])) {
        battleTurnHandler12(h); if (h->stActOpenAt >= 0) { h->stResumeX = -1; return; }
      }
      continue;
    }
    if (x == 12) battleTurnHandler12(h);                           // C1/B92D[12] = C1/8461
    else battleStatusHandler(h, x);
    if (h->stActOpenAt >= 0) { h->stResumeX = -1; return; }       // inside C1/4058: the rest waits for the close
  }
  s[BR_COUNTDOWN_ARRAY_BIT] = 0; s[BR_COUNTDOWN_ARRAY_BIT + 1] = 0;                                    // C1/8339 LSR $AEC3: $1000 >> 13
}
void battleStatusResume(CtBattleHost* h) {
  int from = h->stResumeX; h->stResumeX = -1;
  if (from >= 0) battleStatusDispatch(h, from);
}
// ---- A disabled PC loses its pending turn (C1/883D, from C1/8461's exit C1/860A on every odd pass) ----
// FD/A8A5 -> FD/A8B0, the one predicate: dead (+1D bit 7), BERSERK ((+21|+26) bit 7), or +1E & 86 (STOP, SLEEP, CHAOS).
int battleDisabledA8B0(const uint8_t* s, int seat) {
  int x = (seat << 7) & 0xFFFF;                                    // FD/A8A8-A8AC XBA / LSR
  if (s[(BR_COMBATANT_STATUS + x) & 0xFFFF] & 0x80) return 1;      // A8B0-A8B5
  if ((s[(BR_COMBATANT_STATUS + 4 + x) & 0xFFFF] | s[(BR_COMBATANT_STATUS + 9 + x) & 0xFFFF]) & 0x80) return 1; // A8B7-A8BF
  return (s[(BR_COMBATANT_STATUS + 1 + x) & 0xFFFF] & 0x86) != 0;  // A8C1-A8C6
}
// C1/B6D1 (JSL C1/FDCF): an item command's item goes back (`$93EF,X & 40` -> `INC $1583,X` on the $1580 entry holding
// $93F4,X). The port keeps the committed command in its sched FIFO (battleCommitPcAction), so the item is that entry's.
static void battleRefundItemB6D1(CtBattleHost* h, int itemId) {
  uint8_t* s = h->mem;
  if (itemId <= 0) return;
  for (int slot = 0; slot < 0x100; slot++)                         // B6F0-B702: the first of the 256 records with the id
    if (s[BR_ITEM_STAGE + slot * 5] == (uint8_t)itemId) { s[BR_ITEM_STAGE + 3 + slot * 5]++; return; }   // B704-B708
}
// C1/BCF8-BD6B, the close of a PC's turn (C1/BCE1 after the reload, C1/BC5A after C1/BDB3): the decoded seat's ($B3F4,
// C1/B9C1) command record FD/A849[seat] has its bytes +1 / +2 / +3 / +6 zeroed -- the flags with the item marker bit 6,
// the target, the item id -- then each co-actor the +5 nibbles name (0F none) gets +1 = 0 and +5 = FF, the actor's own
// +5 = FF, and `STZ $AF22`. Byte 0 stays. So an item used is no longer queued when the battle's end C1/B6D1 looks.
void battleCloseRecordsBCF8(CtBattleHost* h, int seat) {
  uint8_t* s = h->mem;
  if (seat < 0 || seat > 2) return;
  const uint8_t* rr = CtBattleRom(NULL);
  #define BCF8_REC(k) (rr ? (CtRomByte(rr, 0x400000L, (long)(ROM_CMD_REC_TBL + 2 * (k))) | \
                             (CtRomByte(rr, 0x400000L, (long)(ROM_CMD_REC_TBL + 2 * (k) + 1)) << 8)) : 0x93EE + 7 * (k))
  int r = BCF8_REC(seat);                                           // BCF9-BD09 (X = FD/A849[$B3F4 * 2])
  s[r + 1] = s[r + 2] = s[r + 3] = s[r + 6] = 0;                    // BD0B-BD14
  int co = s[r + 5];                                                // BD17 `LDA $0005,X / CMP #FF / BEQ`
  if (co != 0xFF) {
    if ((co & 0x0F) != 0x0F) { int c = BCF8_REC(co & 0x0F); s[c + 1] = 0; s[c + 5] = 0xFF; }          // BD1E-BD33
    if (((co >> 4) & 0x0F) != 0x0F) { int c = BCF8_REC((co >> 4) & 0x0F); s[c + 1] = 0; s[c + 5] = 0xFF; }   // BD36-BD53
  }
  s[BR_CURRENT_ACTOR] = (uint8_t)seat;                              // BCFC STA $B18B (= $B3F4)
  s[r + 5] = 0xFF;                                                  // BD56-BD68 ($B18B's record)
  #undef BCF8_REC
  s[BR_PC_ACTION_OPEN] = 0;                                                    // BD6B
}
// The pending turn's teardown shared by FD/A8CE (the executor's, C1/BA2C) and FD/A8FE (the sweep's, which first tests
// `LDA $B188,X / BEQ`): the item back (C1/FDCF), $93EE = $93EF = 0, $93F3 = FF,
// the ATB from full ($AFAB = $99DD = $9F22 = $B158), $B188 = $B03A = 0; FD/A8FE alone then dequeues (C1/B961 ->
// C1/1BAA: the command window closes).
void battleTurnCancelEx(CtBattleHost* h, int k, int dequeue, int poppedItem) {
  uint8_t* s = h->mem;
  int item = poppedItem;
  for (int i = 0; i < h->schedN; i++)                              // the committed command's record is zeroed ($93EE below);
    if (h->schedAtk[i] == k && !h->schedVoid[i]) {                 //   its seat stays in the FIFO $99D4 for the executor to
      if (!item) item = h->schedItem[i];                           //   pop with nothing to run (battleDispatchScheduled)
      h->schedVoid[i] = 1;
    }
  battleRefundItemB6D1(h, item);                                   // JSL C1/FDCF
  s[BR_CMD_RECORD + k * 7] = 0; s[BR_CMD_RECORD + 1 + k * 7] = 0; s[BR_CMD_RECORD + 5 + k * 7] = 0xFF;
  s[BR_ATB_TIMER + k] = s[BR_ATB_GAUGE_TIMER + k] = s[BR_ATB_BAR_MAX + k] = s[BR_ATB_RELOAD + k];
  s[BR_CMD_PENDING + k] = 0; s[BR_ATB_FLAG + k] = 0;
  if (dequeue) battleQueueRemoveTeardown(h, k);                    // JSL C1/B961
  if (getenv("CT_BATTLE_TRACE"))
    fprintf(stderr, "status-cancel f%d seat%d +1D=%02X +1E=%02X AFAB=%02X item=%02X (%s)\n", h->frames, k,
            s[battleBlock(k) + 0x1D], s[battleBlock(k) + 0x1E], s[BR_ATB_TIMER + k], item, dequeue ? "FD/A8FE" : "FD/A8CE");
}
// C1/B575 + FD/A95F: each seat's command is a group (the seat, and the co-actors a dual/triple tech's record names in the
// nibbles of $93F3 / $93FA / $9401 -- FF, none, for every single command; FD/B7E1 stages the FF), and a group with any
// disabled member marks every member's $B3E7..$B3E9; FD/A95F then runs FD/A8FE for each marked seat.
void battleDisabledSweepB575(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int i = 0; i < 9; i++) s[BR_CMD_GROUP_SEATS + i] = 0xFF;                // B575-B580
  s[BR_CMD_GROUP_SEATS] = 0; s[BR_CMD_GROUP_SEATS + 3] = 1; s[BR_CMD_GROUP_SEATS + 6] = 2;                     // B582-B58B
  s[BR_CMD_PARTICIPANT_MARK] = s[BR_CMD_PARTICIPANT_MARK + 1] = s[BR_CMD_PARTICIPANT_MARK + 2] = 0;                           // B58E-B594
  static const struct { uint16_t rec; uint8_t v1; uint16_t a1; uint8_t v2; uint16_t a2; } nib[3] = {
    { 0x93F3, 1, 0xB3EC, 2, 0xB3ED },                              // B597-B5AD / B5E2-B5FC
    { 0x93FA, 0, 0xB3F0, 2, 0xB3EF },                              // B5B0-B5C6 / B5FF-B619
    { 0x9401, 0, 0xB3F2, 1, 0xB3F3 } };                            // B5C9-B5DF / B61C-B636
  for (int g = 0; g < 3; g++)                                      // the low nibbles, then the high ones: one pattern
    for (int hi = 0; hi < 2; hi++) {
      int n = hi ? (s[nib[g].rec] >> 4) & 0x0F : s[nib[g].rec] & 0x0F;
      if (n == 0x0F) continue;
      if (n == nib[g].v1) s[nib[g].a1] = (uint8_t)n; else if (n == nib[g].v2) s[nib[g].a2] = (uint8_t)n;
    }
  for (int g = 0; g < 3; g++) {                                    // B639-B6C9
    int hit = 0;
    for (int m = 0; m < 3 && !hit; m++) {
      uint8_t e = s[BR_CMD_GROUP_SEATS + g * 3 + m];
      if (!(e & 0x80) && battleDisabledA8B0(s, e)) hit = 1;        // BMI skip / JSL FD/A8A5
    }
    if (!hit) continue;
    for (int m = 0; m < 3; m++) {                                  // the group's own seat, then its co-actors
      uint8_t e = s[BR_CMD_GROUP_SEATS + g * 3 + m];
      if (!(e & 0x80) && e < 3) s[BR_CMD_PARTICIPANT_MARK + e] = 1;
    }
  }
  for (int k = 0; k < 3; k++)                                      // FD/A95F-A97E
    if (s[BR_CMD_PARTICIPANT_MARK + k] && s[BR_CMD_PENDING + k]) battleTurnCancel(h, k, 1);   // FD/A8FE's `LDA $B188,X`
}
// ---- FD/AB30: a PC that cannot choose (C1/8526, the ATB handler's ready-PC path, before the enqueue) ----
// BERSERK ((+21|+26) bit 7): an enemy seat only raises $AF23; a PC draws rand [3, 11) until it names a combatant
// (a random living enemy). CHAOS (+1E bit 2): rand [0, 11) until it is neither itself nor off the roster (any
// combatant, the party included). Then $AD8E = the target, $B3C9 = 80, $B18B = Y and C1/BFAA runs the physical on the
// spot (header, hit roll, damage, action, FD/ACEE), then INC $AF23. Back in C1/8461, $AF23 != 0 -> C1/B575, C1/BCE1
// (the ATB reload), C1/860A: no command window opens.
static void battleForcedPhysicalStage(CtBattleHost* h, int y, int t);
int battleCantActAB30(CtBattleHost* h, int y) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  s[0xAE4C] = 0; s[BR_ACTION_NO_TARGET] = 0;                                    // AB30-AB33
  int x = (y << 7) & 0xFFFF, t = -1;
  if ((s[(BR_COMBATANT_STATUS + 4 + x) & 0xFFFF] | s[(BR_COMBATANT_STATUS + 9 + x) & 0xFFFF]) & 0x80) { // AB36-AB3E
    if (y >= 3) { s[BR_ACTION_NO_TARGET]++; return 1; }                         // AB49-AB4E -> AB72
    for (int guard = 0; guard < 4096 && t < 0; guard++) {          // AB50-AB5F (the ROM spins until one is found)
      int r = battleRngBase(s, rom, 0x0A, 3);
      if (s[BR_ROSTER_ID + r] != 0xFF) t = r;
    }
  } else if (s[(BR_COMBATANT_STATUS + 1 + x) & 0xFFFF] & 0x04) {   // AB40-AB45
    for (int guard = 0; guard < 4096 && t < 0; guard++) {          // AB77-AB8B
      int r = battleRngBase(s, rom, 0x0A, 0);
      if (r != y && s[BR_ROSTER_ID + r] != 0xFF) t = r;
    }
  } else return 0;                                                 // AB47 -> ABA1
  if (t < 0) { s[BR_ACTION_NO_TARGET]++; return 1; }                            // (no candidate: the ROM would spin forever)
  s[BR_RESOLVED_TARGETS] = (uint8_t)t; s[BR_CMD_CLASS] = 0x80; s[BR_CURRENT_ACTOR] = (uint8_t)y;   // AB61-AB6B / AB8D-AB97
  battleForcedPhysicalStage(h, y, t);                              // AB6E / AB9A JSL C1/FDC7 -> C1/BFAA
  return 1;                                                        // (AB72 / AB9E INC $AF23: after the action, at its close)
}
// C1/BFAA up to C1/AC57: the command bytes, $B18C = CC/2583[charId], C1/BF79 -> C1/D523 (the port's battleComputeDamage:
// header, roll, damage, rider), then C1/AC57 -> C1/4058: the wipe now, the clobber next frame, the open ($A013) the
// frame after (battleForcedPhysicalOpen).
static void battleForcedPhysicalStage(CtBattleHost* h, int y, int t) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  s[BR_FORMULA_FLAGS] |= 0x02;                                               // BFAB-BFB0
  s[BR_ACTION_ID] = s[BR_ACTION_HDR_FLAGS] = s[BR_PRIMARY_TARGET_MASK] = s[BR_PRIMARY_TARGET_MASK + 1] = 0;               // BFB3-BFBC
  s[BR_OTHER_TARGETS_MASK] = s[BR_OTHER_TARGETS_MASK + 1] = s[BR_ACTION_CRIT] = 0;                           // BFBF-BFC5
  s[BR_COACTOR_SEAT] = s[BR_COACTOR_SEAT + 1] = 0xFF;                                    // BFC8-BFCD
  s[BR_ACTION_HDR_BYTE0] = 0; s[BR_ACTION_ACTOR] = (uint8_t)y; s[BR_ACTION_KIND] = 1;            // BFD0-BFDC
  s[BR_TARGET_LIST] = (uint8_t)t; s[BR_RESOLVED_TARGET_COUNT] = 1; s[BR_TARGET_COUNT] = 1;            // BFDF-BFEA
  battleTargetMask(s);                                             // BFED JSR C1/AD09
  s[BR_ACTION_HDR_FLAGS] = 0;                                                   // BFF0 STA $AE94 (AD09's TDC: 0)
  if (s[BR_ROSTER_ID + y] != 0xFF && rom) s[BR_ACTION_REC_INDEX] = CtRomByte(rom, 0x400000L, (long)(ROM_PC_ACTION_SEL + s[BR_ROSTER_ID + y]));   // BFF3-C003
  battleShowRecordsClear(s);                                       // (C1/D523's FD/ACFD + the command's FD/ACEE)
  h->actCrit = 0; h->actMiss = 0;
  h->actTechId = 0; h->actItemId = 0; h->actTgtN = 1;
  h->actValue = battleComputeDamage(h, y, &t);                     // C1/BF79 -> C1/D523 (D306: DE9E, DEF0, DC64, ...)
  h->actTgtList[0] = t; h->actTgtVal[0] = h->actValue; h->actTgtApply[0] = 1;
  battleShowRecordsHits(h);                                        // its ShowDamage record (C1/DE6A / C1/E904)
  s[BR_WALKERS_HELD]++;                                                     // C1/4058 INC $A0FD
  CtBattlePcLadderWipe(h);                                         // C1/405B JSL CC/F06B
  h->stActOpenAt = h->frames + 2; h->stActKind = 1; h->stForcedAtk = y; h->stForcedTgt = t;
  if (getenv("CT_BATTLE_TRACE"))
    fprintf(stderr, "cantact f%d seat%d +1E=%02X +21|26=%02X -> tgt=%d dmg=%d miss=%d (FD/AB30 -> C1/BFAA)\n", h->frames, y,
            s[(BR_COMBATANT_STATUS + 1 + (y << 7)) & 0xFFFF], s[(BR_COMBATANT_STATUS + 4 + (y << 7)) & 0xFFFF] | s[(BR_COMBATANT_STATUS + 9 + (y << 7)) & 0xFFFF], t,
            h->actValue, h->actMiss);
}
// C1/40A6 for it: the PC physical's open (the same lines as battleDispatchScheduled's physical), its script on the
// interpreter walking to the drawn target -- an ally as readily as an enemy (op 18's role 3).
void battleForcedPhysicalOpen(CtBattleHost* h) {
  uint8_t* s = h->mem;
  int y = h->stForcedAtk, t = h->stForcedTgt;
  battleOpenPass40A3(h);                                           // C1/40A3 JSR C1/10FA
  s[BR_ACTION_ACTOR] = (uint8_t)y; s[BR_ACTION_KIND] = 1;
  h->actActive = 1; h->actAttacker = y; h->actTarget = t;
  h->actTgtN = 1; h->actTgtList[0] = t; h->actTgtVal[0] = h->actValue; h->actTgtApply[0] = 1;
  battlePcAtkArm(h);                                               // the physical's own script (actPhysScript)
  h->sfxAtkPosted = 0; h->actStart = h->frames; h->actApplied = 0; h->popupSpawned = 0;
  h->ascLoaded = 0; h->actScriptEnd = 0;
  h->actSpan = battleActionSpan(h, y, 0);
  battleFxStageCfg(h);                                             // C1/4693: $987A..$9886
  s[BR_ACTION_ACTIVE] = 1;                                                   // C1/40A6
  battleRolesAtOpen(s);                                            // CC/F156
  h->stForcedAtk = h->stForcedTgt = -1; h->actForced = 1;
  battleTrace(h, "cantact-open");
}
// C1/883D: for every present seat X ($AF0A,X != FF): C1/B575, then C1/B3F9 (the same predicate asked of X alone, whose
// teardown finds nothing once B575's has run).
void battleDisabledSweep883D(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int x = 0; x < 3; x++) {
    if (s[BR_STAGED_ID + x] == 0xFF) continue;                           // 18842-18847
    battleDisabledSweepB575(h);                                    // 1884B JSR C1/B575
    if (battleDisabledA8B0(s, x) && s[BR_CMD_PENDING + x]) {   // 18853 JSR C1/B3F9 (B402-B41F)
      s[BR_CMD_PENDING + x] = 0; s[BR_ATB_FLAG + x] = 0; s[BR_CMD_RECORD + x * 7] = 0;          // B421-B436
      battleQueueRemoveTeardown(h, x);                             // B439 LDA #02 / JSR C1/0003
    }
  }
}
