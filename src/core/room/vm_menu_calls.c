// vm_menu_calls.c - what the script asks of the menu's bank: the sound and item calls of C1 and C2, their lists in the
// work RAM.
#include "rom_tables.h"
#include "romview.h"     // the ROM's small tables from ct_assets.dat (CT_ASSET_TABLE)
#include "field_vm.h"   // the field's work-RAM bytes by name (P1)
#include "battle_ram.h"
#include "field_ram.h"
#include "menu_ram.h"
#include "lz.h"          // ct_lz_decompress = the ported JSL C3/0002 the object loader calls
#include "move_priv.h"

// $C7:0004 sound-mailbox post, closed-gate case only: with $1E05 bit 7 clear (70157 LDA $05 / BPL) only the epilogue's
// 70194 STZ $00 runs, so $1E00 is cleared and $1E01-$1E03 stay. The open gate ($C7:061C) is not ported: it returns 0
// and the caller traps (the driver itself is src/audio/audio.c). audio_commands.md.
int ctVmSoundPost(uint8_t* r) {
  if (r[FR_SOUND_DRIVER_READY] & 0x80) return 0;                 // 70157 LDA $05 / 70159 BPL -- gate open
  r[BR_SOUND_CMD] = 0x00;                               // 70194 STZ $00, 8-bit: the command byte only
  return 1;
}

// ---- The $C1 call gate, C1/CFC2 ($C1:8003 = JMP C1/CFC2) ----
// A prologue (DB = $7E, DP = $0000, A = 0, Y the argument), an indexed JSR through the six-entry table at $C1:D126 and
// an epilogue; PHP/PLP bracket the call, so only A reaches the caller. field_item_gold_family.md.
int ctVmC1Gate(uint8_t* r, int leaf, int y) {          // declared in move.h; ct_vm.c calls this body too
  int i;
  r[FV_C1_GATE_ARG] = (uint8_t)y; r[FV_C1_GATE_ARG + 1] = (uint8_t)(y >> 8);   // STY $AEF7 (16-bit), each leaf's first
  if (y == 0) {                                            // instruction, so y == 0 commits it too
    // Each leaf's CPY #0000 / BEQ arm returns at once: leaves 0-2 (items) with A = 0 (D002/D053/D083),
    // leaves 3-5 (gold) with A = $FF (D09F/D0E5/D123). Leaf 5's result is not observable: its only
    // caller, op 0xCE, discards A (C0/387E).
    return (leaf >= 3) ? 0xFF : 0x00;                      // even the rejected calls commit $AEF7
  }
  switch (leaf) {
    case 0:   // C1/CFE9 HasItem -- returns the matched id (never 0 here), or 0 if absent
      for (i = 0; i < 0x100; i++)
        if (r[BR_INVENTORY_ID + i] == r[FV_C1_GATE_ARG]) return r[BR_INVENTORY_ID + i];   // CFF7 CMP $AEF7 is 8-bit, so
      return 0x00;                                              // only Y's low byte is compared
    case 1: {  // C1/D005 AddItem
      int free = 0, got = 0;                                // D010 STX $AEF9 = 0 / D013 STZ $AEFB
      r[FV_ADD_ITEM_FREE_SLOT] = 0x00; r[FV_ADD_ITEM_FREE_SLOT + 1] = 0x00; r[FV_ADD_ITEM_FREE_FOUND] = 0x00;
      for (i = 0; i < 0x100; i++) {
        if (r[BR_INVENTORY_ID + i] == 0 && !got) {                   // D016/D019/D01B/D01E: capture the
          free = i; got = 1;                                //   first free slot, once
          r[FV_ADD_ITEM_FREE_SLOT] = (uint8_t)i; r[FV_ADD_ITEM_FREE_SLOT + 1] = (uint8_t)(i >> 8);   // D020 STX $AEF9 (16-bit)
          r[FV_ADD_ITEM_FREE_FOUND] = 0x01;                                 // D023 INC $AEFB
        }
        if (r[BR_INVENTORY_ID + i] == r[FV_C1_GATE_ARG]) {                   // D029 -- already held
          if (r[BR_INVENTORY_COUNT + i] >= 0x63) return 0x00;           // D049 CMP #63 / BCS -- 99 is the cap
          r[BR_INVENTORY_COUNT + i] = (uint8_t)(r[BR_INVENTORY_COUNT + i] + 1);     // D04D INC A / D04E
          return r[BR_INVENTORY_COUNT + i];
        }
      }
      // ROM quirk, kept: $AEF9 is 0 from D010 and is re-stored only when a free slot is found, so on a full
      // inventory D034 LDX $AEF9 reloads 0 and the new item overwrites slot 0.
      (void)got;
      r[BR_INVENTORY_ID + free] = r[FV_C1_GATE_ARG];                         // D037/D03A
      r[BR_INVENTORY_COUNT + free] = (uint8_t)(r[BR_INVENTORY_COUNT + free] + 1);   // D03D-D041
      return r[BR_INVENTORY_COUNT + free];
    }
    case 2:   // C1/D056 RemoveItem
      for (i = 0; i < 0x100; i++) {
        if (r[BR_INVENTORY_ID + i] != r[FV_C1_GATE_ARG]) continue;
        if (r[BR_INVENTORY_COUNT + i] == 0) return 0x00;                // D074 BEQ -- nothing to take
        r[BR_INVENTORY_COUNT + i] = (uint8_t)(r[BR_INVENTORY_COUNT + i] - 1);       // D076/D077
        if (r[BR_INVENTORY_COUNT + i] != 0) return r[BR_INVENTORY_COUNT + i];       // D07A BNE
        r[BR_INVENTORY_ID + i] = 0x00;                               // D07C STA $2400,X with A == 0: the
        return 0xFF;                                        //   slot is freed, not just emptied
      }
      return 0x00;                                          // D06F BRA -- absent
    case 3: {  // C1/D086 HasGold -- read-only apart from the $AEF7 spill above
      int g = r[BR_GOLD] | (r[BR_GOLD + 1] << 8);                 // D08E LDX $2C53 (16-bit)
      if (g >= y) return 0xFF;                              // D091 CPX $AEF7 / BCS
      if (r[BR_GOLD + 2] != 0) return 0xFF;                      // D096/D099 -- the high byte covers it
      return 0x00;                                          // D09B -- cannot afford
    }
    case 4: {  // C1/D0A2 AddGold
      int g = (r[BR_GOLD] | (r[BR_GOLD + 1] << 8)) + y;           // D0AC-D0B0 (16-bit ADC)
      r[BR_GOLD] = (uint8_t)g; r[BR_GOLD + 1] = (uint8_t)(g >> 8);
      if (g > 0xFFFF) r[BR_GOLD + 2] = (uint8_t)(r[BR_GOLD + 2] + 1); // D0B6 BCC / D0BD INC $2C55
      if (r[BR_GOLD + 2] < 0x98) return 0xFF;                    // D0C5 CMP #98 / BCC
      // The clamp is two-stage, not min(gold, 9999999): $2C55 is forced to $98 even when it was larger, then
      // $2C53 is tested, so $99:0000 clamps to $98:0000 = 9,961,472.
      r[BR_GOLD + 2] = 0x98;                                     // D0C9/D0CB -- unconditional
      if ((r[BR_GOLD] | (r[BR_GOLD + 1] << 8)) < 0x9680) return 0xFF;   // D0D3 CMP #9680 / BCC
      r[BR_GOLD] = 0x7F; r[BR_GOLD + 1] = 0x96;                   // D0D8/D0DB LDA #967F
      return 0x00;                                          // D0DE LDA #0000 / D0E3 BRA -> RTS
    }
    default: { // C1/D0ED SubGold
      int g = ((r[BR_GOLD] | (r[BR_GOLD + 1] << 8)) - y) & 0xFFFF;      // D0F7-D0FB (16-bit SBC)
      r[FV_SUB_GOLD_LOW_LEFT] = (uint8_t)g; r[FV_SUB_GOLD_LOW_LEFT + 1] = (uint8_t)(g >> 8);   // D0FE STA $AEF9 -- always
      if ((r[BR_GOLD] | (r[BR_GOLD + 1] << 8)) < y) {                   // D101 BCS -- a borrow happened
        if (r[BR_GOLD + 2] == 0) return 0x00;                          // D10B BEQ -- broke, no change
        r[BR_GOLD + 2] = (uint8_t)(r[BR_GOLD + 2] - 1);                     // D10D DEC $2C55
      }
      r[BR_GOLD] = (uint8_t)g; r[BR_GOLD + 1] = (uint8_t)(g >> 8);      // D118/D11B
      return 0xFF;
    }
  }
}

// ---- The $C2 party gate, C2/8C36 ($C2:8004 = BRA -> JSR C2/8C36) ----
// DB = $7E, DP = $0400 ($C0 = $7E:04C0), A/X/Y 8-bit (STY $C0 / STX $C9 truncate). PHP (8C38) / PLP (8C57) bracket the
// call, so no leaf's carry reaches the caller; X is not preserved. field_party_gate_family.md.

// C2/8CBE -- the reserve insert loop, shared by leaves 1 and 2. Pushes `a` into slot 3 and walks the
// displaced value down slots 4..8, stopping as soon as the value it displaced was itself empty.
// Returns the A the ROM leaves behind, which the gate stores to $04C1.
static int ctVmC2Insert(uint8_t* r, int a) {
  for (int y = 3; y < 9; y++) {                          // 8CBE LDY #03 / 8CCA CPY #09 / BCC
    int x = r[BR_PARTY_CHAR_ID + y];                               // 8CC0 LDX $2980,Y
    r[BR_PARTY_CHAR_ID + y] = (uint8_t)a;                          // 8CC3 STA $2980,Y
    a = x;                                               // 8CC6 TXA
    if (a & 0x80) break;                                 // 8CC7 BMI -> RTS
  }
  return a & 0xFF;
}

// C2/8CCF (limit 9, the roster) and C2/8C75 (limit 3, the active party) are one routine: 8C75 is LDA #03 /
// BRA ->8CD1. Returns 0 when the id in $04C0 is found, $FF when not, with the index in Y.
// Note: 8CD1 STA $C2 writes the limit to $7E:04C2 on every call, and slot 0 is always read (do-while).
static int ctVmC2Find(uint8_t* r, int limit, int* yOut) {
  r[FV_C2_FIND_LIMIT] = (uint8_t)limit;                  // 8CD1 STA $C2
  int y = 0;                                             // 8CD3 LDY #00 / 8CD5 TYX (X = 0)
  for (;;) {
    if (r[BR_PARTY_CHAR_ID + y] == r[FV_C2_GATE_ARG_Y]) { *yOut = y; return 0x00; }   // 8CD9 CMP $C0 / 8CDB BEQ -> TXA
    y++;                                                 // 8CDD INY
    if (y >= limit) break;                               // 8CDE CPY $C2 / 8CE0 BCC
  }
  *yOut = y;
  return 0xFF;                                           // 8CE2 DEX / 8CE3 TXA
}

// C2/8C93: the shared place tail: OR the PC's bit into $7E:29AF and store the id in slot Y. $FF:F9BB is the bit
// table 80 40 20 10 08 04 02 01; LDX $C0 is 8-bit, so an id above 7 reads past it, as in the ROM.
static int ctVmC2Place(uint8_t* r, const uint8_t* rom, int y) {
  r[BR_RECRUITED_CHARS_MASK] = (uint8_t)(r[BR_RECRUITED_CHARS_MASK] | (rom ? MR(ROM_BIT_MASKS_MSB + r[FV_C2_GATE_ARG_Y]) : 0));   // 8C95 LDA $FFF9BB,X / 8C99 TSB (no-ROM run: none)
  r[BR_PARTY_CHAR_ID + y] = r[FV_C2_GATE_ARG_Y];                             // 8C9C LDA $C0 / 8C9E STA $2980,Y
  return r[FV_C2_GATE_ARG_Y];
}

// C2/8CF7 (leaf 5): mark the PC's roster slot empty (bit 7), if it is in the roster.
static int ctVmC2Leaf5(uint8_t* r) {
  int y, f = ctVmC2Find(r, 9, &y);
  if (f != 0) return f;                                  // 8CFA BNE -> RTS with A = $FF
  int a = r[BR_PARTY_CHAR_ID + y] | 0x80;                          // 8CFC/8CFF ORA #80
  r[BR_PARTY_CHAR_ID + y] = (uint8_t)a;                            // 8D01
  return a;
}

// C2/8C79 (leaf 1): add to the active party. Drops the PC from the roster first, then takes the first empty
// active slot; if all three are full it evicts slot 2 and pushes the evicted id into the reserve.
static int ctVmC2Leaf1(uint8_t* r, const uint8_t* rom) {
  ctVmC2Leaf5(r);                                        // 8C79 JSR C2/8CF7
  for (int y = 0; y < 3; y++)                            // 8C7C LDY #00 / 8C84 CPY #03
    if (r[BR_PARTY_CHAR_ID + y] & 0x80) return ctVmC2Place(r, rom, y);       // 8C81 BMI ->8C93
  int old = r[BR_PARTY_CHAR_ID + 2];                                   // 8C88 LDX $2982
  r[BR_PARTY_CHAR_ID + 2] = r[FV_C2_GATE_ARG_Y];                                 // 8C8B/8C8D
  return ctVmC2Insert(r, old);                           // 8C90 TXA / 8C91 BRA ->8CBE
}

// C2/8CA2 (leaf 2): remove from the active party: shift the later members up, mark slot 2 empty, then push the
// removed id back into the reserve.
static int ctVmC2Leaf2(uint8_t* r) {
  int y, f = ctVmC2Find(r, 3, &y);
  if (f != 0) return f;                                  // 8CA5 BNE ->8CCE with A = $FF
  while (y != 2) { r[BR_PARTY_CHAR_ID + y] = r[BR_PARTY_CHAR_ID + 1 + y]; y++; } // 8CA7 CPY #02 / 8CAB-8CB2
  r[BR_PARTY_CHAR_ID + 2] = (uint8_t)(r[BR_PARTY_CHAR_ID + 2] | 0x80);               // 8CB4-8CB9
  return ctVmC2Insert(r, r[FV_C2_GATE_ARG_Y]);                     // 8CBC LDA $C0 -> the insert loop
}

// C2/8CE5 (leaf 4): add to the reserve, only if the PC is not in the roster already.
static int ctVmC2Leaf4(uint8_t* r, const uint8_t* rom) {
  int y, a = 0;
  if (ctVmC2Find(r, 9, &y) == 0) return 0x00;            // 8CE8 BEQ ->8CF6
  for (y = 3; y < 9; y++) {                              // 8CEA LDY #03 / 8CF2 CPY #09
    a = r[BR_PARTY_CHAR_ID + y];                                   // 8CEC LDA $2980,Y
    if (a & 0x80) return ctVmC2Place(r, rom, y);         // 8CEF BMI ->8C93
  }
  return a;                                              // no empty slot: A = the last one read
}

// C2/8D1C: one PC record. +$05 = base max HP (16-bit), +$2A = the accessory, +$03 = effective max HP. Accessory
// $A1 adds 50%, $A0 adds 25%, anything else nothing (the ROM zeroes A and still runs both LSRs). The 999 clamp's
// >= and > give the same result (at equality A already holds $03E7).
static void ctVmC28D1C(uint8_t* r, int y) {
  int acc = r[y + 0x2A];                                 // 8D1C LDA $002A,Y / 8D1F AND #00FF
  int base = r[y + 5] | (r[y + 6] << 8);                 // 8D23 LDA $0005,Y, 16-bit
  int bonus = (acc == 0xA1) ? (base >> 1)                // 8D26 CPX #00A1 / BEQ ->8D34 (one LSR)
            : (acc == 0xA0) ? (base >> 2)                // 8D2B CPX #00A0 / BEQ ->8D33 (two LSRs)
            : 0;                                         // 8D30 LDA #0000, then both LSRs
  int v = (bonus + base) & 0xFFFF;                       // 8D35 CLC / 8D36 ADC $0005,Y
  if (v >= 0x03E7) v = 0x03E7;                           // 8D39 CMP #03E7 / 8D3C BCC
  r[y + 3] = (uint8_t)v; r[y + 4] = (uint8_t)(v >> 8);   // 8D41 STA $0003,Y, 16-bit
}

// C2/8D05 (leaf 6): recompute max HP on all seven PC records at $7E:2600, stride $50, and
// C2/8D45 (leaf 7) -- restore current MP (+$07) from max MP (+$09) on the same seven.
static void ctVmC2Leaf6(uint8_t* r) {
  for (int rec = 0x2600; rec < 0x2830; rec += 0x50) ctVmC28D1C(r, rec);   // 8D13 CPY #2830 / BCC
}
static void ctVmC2Leaf7(uint8_t* r) {
  for (int rec = 0x2600; rec < 0x2830; rec += 0x50) r[rec + 7] = r[rec + 9];   // 8D4C/8D4F, 8-bit
}

// C2/8E1E (leaf 12): the count held of item $04C9. C2/87FA walks the $7E:2400 ids / $7E:2500 counts and returns
// carry clear with the slot in $04C7. A slot whose id matches but whose count is 0 is skipped (8804 BNE).
static int ctVmC2Leaf12(uint8_t* r) {
  int id = r[FV_C2_ITEM_ID], x = 0;                             // 8E1E LDA $C9 / 87FA LDX #00
  do {
    if (r[BR_INVENTORY_ID + x] == id && r[BR_INVENTORY_COUNT + x] != 0) {     // 87FC CMP / 8801 LDA $2500,X / 8804 BNE
      r[MR_ITEM_FOUND_SLOT] = (uint8_t)x; r[MR_ITEM_FOUND_SLOT + 1] = 0x00;          // 880E STX $04C7 / 8811 STZ $04C8
      return r[BR_INVENTORY_COUNT + x];                              // 8E27 LDX $C7 / 8E29 LDA $2500,X
    }
    x = (x + 1) & 0xFF;                                  // 8809 INX / 880A BNE -- X is 8-bit
  } while (x != 0);
  return 0x00;                                           // 880C SEC -> 8E23 LDA #00 / 8E25 BCS
}

// C2/87FA: the bag slot of item `id` -- the first $2400 id that matches with a non-zero $2500 count (carry clear,
// `STX $04C7 / STZ $04C8`); none -> -1 (8809 INX wraps X to 0, 880C SEC).
static int ctVmC2_87FA(uint8_t* r, int id) {
  int x = 0;                                             // 87FA LDX #00
  do {
    if (r[BR_INVENTORY_ID + x] == id && r[BR_INVENTORY_COUNT + x] != 0) {     // 87FC CMP $2400,X / 8801 LDA $2500,X / 8804 BNE
      r[MR_ITEM_FOUND_SLOT] = (uint8_t)x; r[MR_ITEM_FOUND_SLOT + 1] = 0x00;          // 880E STX $04C7 / 8811 STZ $04C8
      return x;
    }
    x = (x + 1) & 0xFF;                                  // 8809 INX / 880A BNE
  } while (x != 0);
  return -1;
}

// C2/8791: put $04CB of item $04C9 into the bag -- not the four empty-slot ids 00/5A/7B/94; a new id takes the
// first $2400 slot holding 00 (none: A = FF, nothing stored); the count stops at 99 (87C7 CMP #63 / BCC).
static void ctVmC2_8791(uint8_t* r) {
  int id = r[FV_C2_ITEM_ID];                                    // 8795 LDA $04C9
  if (id == 0x00 || id == 0x5A || id == 0x7B || id == 0x94) return;   // 8798-87A4 BEQ ->87D2
  int x = ctVmC2_87FA(r, id);                            // 87A6 JSR C2/87FA / 87A9 BCC ->87C0
  if (x < 0) {
    for (x = 0; r[BR_INVENTORY_ID + x] != 0; ) {                  // 87AB LDA $2400,X / 87AE BEQ ->87B7
      x = (x + 1) & 0xFF;                                // 87B0 INX / 87B1 BNE
      if (x == 0) return;                                // 87B3 LDA #FF
    }
    r[BR_INVENTORY_ID + x] = (uint8_t)id;                         // 87B7 LDA $04C9 / 87BA STA $2400,X
    r[BR_INVENTORY_COUNT + x] = 0x00;                                // 87BD STZ $2500,X
  }
  int n = (r[BR_INVENTORY_COUNT + x] + r[FV_C2_ITEM_QTY]) & 0xFF;            // 87C0 LDA $2500,X / 87C3 CLC / 87C4 ADC $04CB
  r[BR_INVENTORY_COUNT + x] = (uint8_t)(n < 0x63 ? n : 0x63);        // 87C7 CMP #63 / 87C9 BCC / 87CB LDA #63 / 87CD STA
}

// C2/87D5: take $04CB of item $04C9 out of the bag; the slot's id goes to 00 when the count reaches 0. Not held, or
// fewer than $04CB held (87EC BCC -> A = FE): nothing changes.
static void ctVmC2_87D5(uint8_t* r) {
  int id = r[FV_C2_ITEM_ID];                                    // 87D9 LDA $04C9 / 87DC BEQ ->87F7
  if (id == 0) return;
  int x = ctVmC2_87FA(r, id);                            // 87DE JSR C2/87FA / 87E3 BCS ->87F7
  if (x < 0) return;
  int n = r[BR_INVENTORY_COUNT + x] - r[FV_C2_ITEM_QTY];                     // 87E5 LDA $2500,X / 87E8 SEC / 87E9 SBC $04CB
  if (n < 0) return;                                     // 87EC BCC ->87F5
  if (n == 0) r[BR_INVENTORY_ID + x] = 0x00;                      // 87EE BNE ->87CD / 87F0 STZ $2400,X
  r[BR_INVENTORY_COUNT + x] = (uint8_t)n;                            // 87CD STA $2500,X
}

// C2:894F, the sheet offset of each class (weapon, armor, helmet, accessory), and C2:8DDF, the empty id of each. In the
// source, as the shop's 894F is: ct_assets.dat holds neither, and with no dump beside it they read 0.
static const uint8_t kC2EquipSheetOff[4] = { 0x29, 0x28, 0x27, 0x2A };
static const uint8_t kC2EquipEmptyId[4]  = { 0x00, 0x5A, 0x7B, 0x94 };

// C2/8D8F (leaf 10, op 0xD5 `D5 pc item`): equip. Item 0 empties the PC's four slots (C2:8DDF; Ayla keeps her weapon,
// 8DB3); any other item goes to the slot C2/8881 finds, the old one into the bag (C2/8791), the new one out (C2/87D5).
// Both arms end in C2/8D1C with REP #30 left on, so the gate's STA $C1 is 16-bit: `wide`. field_party_gate_family.md.
static int ctVmC2Leaf10(uint8_t* r, const uint8_t* rom, int romLen) {
  int pc = r[FV_C2_GATE_ARG_Y], item = r[FV_C2_ITEM_ID];
  int rec = (0x2600 + pc * 0x50) & 0xFFFF;               // 8D91 $4202 = $C0 / 8D97 $4203 = 50 -> 8DA9 $4216 + 2600
  r[FV_C2_ITEM_QTY] = 0x01;                                      // 8D9B LDA #01 / 8D9D STA $CB
  r[FV_C2_EQUIP_NEW_ITEM] = (uint8_t)item;                             // 8D9F LDA $C9 / 8DA1 STA $C5
  int ok = (size_t)romLen > ROM_EMPTY_GEAR_IDS + 3;
  if (item == 0) {                                       // 8DA5 BNE ->8DE3
    int k = (rec == 0x2790) ? 1 : 0;                     // 8DA7 STZ $CC / 8DB3 CMP #2790 / 8DB8 INC $CC
    r[FV_C2_EQUIP_SHEET_PTR] = (uint8_t)rec; r[FV_C2_EQUIP_SHEET_PTR + 1] = (uint8_t)(rec >> 8);       // 8DB1 STA $C3
    for (; k < 4; k++)                                   // 8DBA-8DD8
      r[(rec + kC2EquipSheetOff[k]) & 0xFFFF] = kC2EquipEmptyId[k];   // 8DBC / 8DC9 / 8DCD STA $0000,Y
    r[FV_C2_ITEM_CLASS] = 0x04; r[FV_C2_ITEM_CLASS + 1] = 0x00;
    ctVmC28D1C(r, rec);                                  // 8DDA LDY $C3 / 8DDC JMP C2/8D1C
    return r[rec + 3] | (r[rec + 4] << 8);
  }
  int x = 0;                                             // 8DE3 JSR C2/8881
  while (x < 4 && item >= (ok ? MR(ROM_ITEM_CLASS_STARTS + 1 + x) : 0xFF)) x++;     // 8887 CMP $C288A8,X / BCC / INX / CPX #04
  r[FV_C2_ITEM_CLASS_INDEX] = (uint8_t)(item - (ok ? MR(0x288A7 + x) : 0)); r[FV_C2_ITEM_CLASS_INDEX + 1] = 0x00;   // 8892 SEC / SBC $C288A7,X
  r[FV_C2_ITEM_CLASS] = (uint8_t)x; r[FV_C2_ITEM_CLASS + 1] = 0x00;              // 889D TXA / STA $04CC / STZ $04CD
  if (x >= 4) return 0x0004;                             // 8DE6 LDX $CC / CPX #0004 / BCS ->8E1D (A = 8881's TXA)
  r[FV_C2_EQUIP_SHEET_PTR] = (uint8_t)rec; r[FV_C2_EQUIP_SHEET_PTR + 1] = (uint8_t)(rec >> 8);         // 8DF5 STA $C3
  int slot = (rec + kC2EquipSheetOff[x]) & 0xFFFF;       // 8DF7 LDA $C2894F,X / ADC $C3 / TAX
  r[FV_C2_ITEM_ID] = r[slot];                                   // 8E04 LDA $0000,X / 8E07 STA $C9
  ctVmC2_8791(r);                                        // 8E09 JSR C2/8791
  r[FV_C2_ITEM_ID] = r[FV_C2_EQUIP_NEW_ITEM];                                 // 8E0C LDA $C5 / 8E0E STA $C9
  r[slot] = r[FV_C2_EQUIP_NEW_ITEM];                                   // 8E10 STA $0000,X
  ctVmC2_87D5(r);                                        // 8E13 JSR C2/87D5
  ctVmC28D1C(r, rec);                                    // 8E18 LDY $C3 / 8E1A JSR C2/8D1C
  return r[rec + 3] | (r[rec + 4] << 8);
}

// C2/F5ED -- map a PC id to its equipped weapon's three-colour palette block in bank $D1. The
// hardware multiplier does pc*$50; $7E:2629 + that is the weapon slot of the record.
static int ctVmC2F5ED(uint8_t* r, const uint8_t* rom, int romLen, int pc) {
  int w = r[(BR_CHAR_SHEET + 0x29 + pc * 0x50) & 0xFFFF];              // F601 $4216 / F606 LDA $2629,X / AND #00FF
  r[FV_C2_WEAPON_ID_SPILL] = (uint8_t)w; r[FV_C2_WEAPON_ID_SPILL + 1] = 0x00;              // F60C STA $041B -- 16-bit
  int v = ((size_t)(ROM_WEAPON_COLOUR_INDEX + w) < (size_t)romLen) ? MR(ROM_WEAPON_COLOUR_INDEX + w) : 0;   // F610 LDA $CD6CEC,X
  return ROM_WEAPON_COLOURS + v * 6;                               // F617-F61F: v*2 + v*4 + $4B00, bank $D1
}

// $FF:F958: the five triple-tech availability flags; no hardware, three ROM tables, owns $7E:04A0-$04A8
// ($04A1/$04A2 included: they are written whenever a combination's member mask is satisfied).
static void ctVmC2F958(uint8_t* r, const uint8_t* rom) {
  int have = 0xFE;                                       // F960 LDA #FE / F962 STA $A3
  for (int y = 8; y >= 0; y--) {                         // F964 LDY #08 / F971 DEY / F972 BPL
    int pc = r[BR_PARTY_CHAR_ID + y];                              // F966 LDX $2980,Y
    if (pc & 0x80) continue;                             // F969 BMI
    have &= ~MR(ROM_BIT_MASKS_MSB + pc);                         // F96B LDA $FFF9BB,X / F96F TRB $A3
  }
  r[FV_ROCK_ABSENT_MASK] = (uint8_t)have;
  r[FV_ROCK_SCAN_COMBO] = 0x00;                                      // F974 STZ $A0
  do {
    int i = r[FV_ROCK_SCAN_COMBO];                                   // F976 LDX $A0
    r[FV_ROCK_TRIPLE_READY + i] = 0x00;                                // F978 STZ $A4,X -- before any test
    if (!(MR((int)ROM_TRIPLE_TECH_MEMBERS + i) & have)) {                    // F97A LDA $CC2983,X / AND $A3 / F980 BNE
      int x = i * 3, ok = 0;                             // F982 ASL A / ADC $A0 -> i*3
      r[FV_ROCK_SCAN_PREREQ_LEFT] = 0x03;                                  // F988 LDA #03 / F98A STA $A1
      for (;;) {
        int t = (MR(ROM_TRIPLE_TECH_PREREQS + x) - 1) & 0xFF;           // F98C LDA $CC2953,X / F990 DEC A
        r[FV_ROCK_SCAN_TECH_BIT] = (uint8_t)t;                          // F991 STA $A2
        if (!(MR(ROM_BIT_MASKS_MSB + (t & 7)) & r[BR_TECH_LEARNED_BITS + (t >> 3)])) break;   // F99D / F9A2 / F9A5 BEQ
        x++;                                             // F9A7 INX
        r[FV_ROCK_SCAN_PREREQ_LEFT] = (uint8_t)(r[FV_ROCK_SCAN_PREREQ_LEFT] - 1);            // F9A8 DEC $A1
        if (r[FV_ROCK_SCAN_PREREQ_LEFT] == 0) { ok = 1; break; }           // F9AA BNE ->F98C
      }
      if (ok) r[FV_ROCK_TRIPLE_READY + i] = (uint8_t)(r[FV_ROCK_TRIPLE_READY + i] + 1);           // F9AC LDX $A0 / F9AE INC
    }
    r[FV_ROCK_SCAN_COMBO] = (uint8_t)(r[FV_ROCK_SCAN_COMBO] + 1);                // F9B0 INC $A0
  } while (r[FV_ROCK_SCAN_COMBO] < 5);                               // F9B4 CMP #05 / F9B6 BCC
}

// C2/82E1 -- clear $7E:2857-$285B, then flag every PC whose accessory (+$2A) falls in $AE..$B2 and
// whose $7E:03F6 entry is nonzero. Its terminal X = $2830 is what op 0xF8's second $04C9 records.
// Returns its terminal Y, which the gate does not restore (see ctVmC2Gate).
static int ctVmC2_82E1(uint8_t* r) {
  r[BR_TECH_LEARNED_BITS + 32] = 0x00; r[BR_TECH_LEARNED_BITS + 33] = 0x00;                    // 82E4 STZ $2857 -- 16-bit
  for (int k = 0; k < 3; k++) r[BR_TECH_LEARNED_BITS + 34 + k] = r[BR_TECH_LEARNED_BITS + 32 + k];   // 82F0 MVN $7E,$7E with C = 2
  int y = 0x285C;                                        // where the MVN leaves Y
  for (int rec = 0x2600; rec < 0x2830; rec += 0x50) {
    int a = r[rec + 0x2A];                               // 82FB LDA $002A,X
    if (a < 0xAE || a >= 0xB3) continue;                 // 82FE CMP #AE / BCC ; 8302 CMP #B3 / BCS
    y = a;                                               // 8306 TAY -- and it outlives the routine
    if (r[FV_ROCK_READY_BY_ACCESSORY + a] == 0) continue;                    // 8307 LDA $03F6,Y / 830A BEQ
    r[BR_TECH_LEARNED_BITS + 32 - 0xAE + a] = 0x80;      // 830C LDA #80 / 830E STA $27A9,Y
  }
  return y;
}

// C2/834D: the epilogue, run after every leaf (op 0xD2's pure queries too). It repaints three OBJ palette rows
// from bank $D1, rebuilds the five triple-tech flags and rescans the seven PC records. An empty party slot is
// skipped without advancing the destination, so a one-member party paints only row $21BA.
static int ctVmC2Epilogue(uint8_t* r, const uint8_t* rom, int romLen) {
  int y = 0x21BA;                                        // 8358 LDY #21BA
  for (int x = 0; x < 3; x++) {                          // 835B LDX #0000 / 8376 CPX #0003
    if (r[BR_PARTY_CHAR_ID + x] & 0x80) continue;                  // 8363 BMI ->8375
    int src = ctVmC2F5ED(r, rom, romLen, r[BR_PARTY_CHAR_ID + x]); // 8366 JSR C2/F5ED -> X, and A = 5
    for (int k = 0; k < 6; k++)                          // 8369 MVN $7E,$D1 with C = 5 -> six bytes
      r[(y + k) & 0xFFFF] = ((size_t)(src + k) < (size_t)romLen) ? MR(src + k) : 0;
    y = (y + 6 + 0x1A) & 0xFFFF;                         // MVN leaves Y past the block; 8371 ADC #1A
  }
  if ((size_t)romLen > 0x3FF9C3) ctVmC2F958(r, rom);  // 837B JSL $FF:F958 (its $FF:F9BB / $CC:29xx reads; a no-ROM run has none)
  return ctVmC2_82E1(r);                                 // 837F JSR C2/82E1
}
// The live VM's entry to the epilogue: its op 0xD2/0xD3/0xD4 arms edit the party in place and never reach
// C2/8C36, so it calls this to paint the three weapon rows ($7E:21BA/$21DA/$21FA, colours 13-15 of OBJ slots 5-7).
void CtVmC2Epilogue(uint8_t* r, const uint8_t* rom, int romLen) { (void)ctVmC2Epilogue(r, rom, romLen); }
// The location load's tail, C0/56CB-56D3: TDC / XBA / LDA #0B / JSL C2/8004 after the slot-1 runner C0/56C8.
// Leaf 11 (C2/8C5A) is a bare RTS, so this runs the gate for its epilogue: every load repaints the weapon rows.
// `x` = C0/595C's exit X (the slot-1 pointer word $7F:2003 when the runner dispatched nothing) -> $04C9; `y` =
// the init runner's last TXY (C0/5906) -> $04C0. The next gate call overwrites both before anything reads them.
void CtVmC2LoadTail(uint8_t* r, const uint8_t* rom, int romLen, int x, int y) {
  (void)ctVmC2Gate(r, rom, romLen, 11, y, x, NULL);     // 56CD LDA #0B -> 8004 -> 8C36
}

// C2/8C36. `x` is X at the JSL, which each op leaves differently (0xD7: the item id; 0xF8: opcode*2; 0xD4: its
// last TAX); it lands in $04C9, which leaf 12 reads. 8C36 PHB / PHD / PHP saves only bank, DP and flags, so X
// and Y are not preserved. `exitY` gets the Y left by C2/82E1's 8306 TAY: $285C when no PC wears a triple-tech
// relic, else that relic's id. Only op 0xF8 (two gate calls) sees it.
int ctVmC2Gate(uint8_t* r, const uint8_t* rom, int romLen, int leaf, int y, int x,
                      int* exitY) {
  r[FV_C2_GATE_ARG_Y] = (uint8_t)y;                                // 8C44 STY $C0 -- SEP #30, 8-bit
  r[FV_C2_ITEM_ID] = (uint8_t)x;                                // 8C46 STX $C9 -- 8-bit
  int a = 0, yy = 0, wide = 0;
  switch (leaf) {                                        // 8C48 ASL A / TAX / 8C4A JSR ($8C5B,X)
    case 0:  a = ctVmC2Find(r, 3, &yy); break;           // 8C75
    case 1:  a = ctVmC2Leaf1(r, rom); break;             // 8C79
    case 2:  a = ctVmC2Leaf2(r); break;                  // 8CA2
    case 3:  a = ctVmC2Find(r, 9, &yy); break;           // 8CCF
    case 4:  a = ctVmC2Leaf4(r, rom); break;             // 8CE5
    case 5:  a = ctVmC2Leaf5(r); break;                  // 8CF7
    case 6:  ctVmC2Leaf6(r); a = 0; wide = 1; break;     // 8D05
    case 7:  ctVmC2Leaf7(r); a = 0; wide = 1; break;     // 8D45
    case 8:  a = 0xFF; break;                            // 8D63 LDA #FF -- 8D65's STA $30:7FE2 is the caller's
                                                       //   (op FF 9F's hook: SRAM is not in this RAM)
    case 10: a = ctVmC2Leaf10(r, rom, romLen); wide = 1; break;   // 8D8F
    case 11: a = (leaf << 1) & 0xFF; break;             // 8C5A: a bare RTS -- A is still the 8-bit `ASL A` of the
                                                       //   leaf (8C48), so $04C1 = $16; only the epilogue runs
    default: a = ctVmC2Leaf12(r); break;                 // 8E1E (leaf 12). Not ported: leaf 9 (8D6A)
  }
  r[FV_C2_GATE_RESULT] = (uint8_t)a;                                // 8C4D STA $C1
  // Leaves 6, 7 and 10 open with REP #30 and return without restoring it, so the gate's STA $C1 runs 16-bit and also
  // zeroes $04C2 (the scan limit of leaves 0 and 3).
  if (wide) r[FV_C2_GATE_RESULT + 1] = (uint8_t)(a >> 8);
  int ey = ctVmC2Epilogue(r, rom, romLen);               // 8C4F JSR C2/834D
  if (exitY) *exitY = ey;
  return a & 0xFF;                                       // 8C52 LDA #00 / XBA / 8C55 LDA $C1
}

// The bit masks ops 63-66 index: C0:FF20 sets a bit, C0:FF28 clears it. Both are in the source: ct_assets.dat holds the first
// alone, and a clear mask read as 0 wipes the whole byte. An index past them (the ROM does not stop it) reads on in the ROM.
int ctVmBitMask(const uint8_t* rom, int romLen, int off) {
  static const uint8_t kMask[16] = { 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80,
                                     0xFE, 0xFD, 0xFB, 0xF7, 0xEF, 0xDF, 0xBF, 0x7F };
  if (off >= 0xFF20 && off < 0xFF30) return kMask[off - 0xFF20];
  return off < romLen ? MR(off) : 0;
}

int CtVmC2Command(uint8_t* r, const uint8_t* rom, int romLen, int leaf, int y, int x) {
  int ey = 0;
  (void)ctVmC2Gate(r, rom, romLen, leaf, y, x, &ey);
  return ey;
}

// C0/39E1 and C0/39F4 -- the two OBJ palette-row shifts op 0xD4 runs when it compacts the party.
// $20 bytes each: row $21C0 -> $21A0, then row $21E0 -> $21C0.
void ctVm39E1(uint8_t* r) { for (int k = 0; k < 0x20; k++) r[BR_CGRAM_BASE + 0x1A0 + k] = r[BR_CGRAM_BASE + 0x1C0 + k]; }
void ctVm39F4(uint8_t* r) { for (int k = 0; k < 0x20; k++) r[BR_CGRAM_BASE + 0x1C0 + k] = r[BR_CGRAM_BASE + 0x1E0 + k]; }
