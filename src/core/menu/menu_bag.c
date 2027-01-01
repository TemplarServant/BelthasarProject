// menu_bag.c -- the bag and what the party wears: the inventory's order, the gear a member may take, the sheets worked out
// again.
#include "rom_tables.h"
#include "romview.h"
#include "tables/menu_chrome.h"  // BG2 chrome: marble desktop + dark-blue window panels + ribbon box
#include "tables/menu_itemuse.h" // baked item-menu Use/Organize data ($7700 props + $CC effect tables)
#include "tables/menu_equip.h"   // baked equip data: the $7A00/$7B00/$7C00 item pages + the bonus/stat tables
#include "menu_priv.h"   // the helpers menu.c shares with the menu_*.c files
#include "menu_ram.h"
#include "bank7f_ram.h"
#include "battle_ram.h"

// ---- The Tabs (C2/B200 -> C2/B228's loop -> C2/B2A7 -> C2/B2E0 -> C2/B31C) ----
// C2/B200, the sixth entry of C2/B0E9's dispatch: $0DBD = 1 for id CD (Power Tab), 6 for CE (Magic Tab), 2 for the rest
// (CF, Speed Tab). Returns that X, 0 = not a Tab. menu2_item_rest.md.
int CtMenuItemTabIndex(int id) {
  int idx = id - ITFX_BASE;
  if (idx < 0 || idx >= ITFX_N || ctItemFxKind[idx] != ITFX_TAB) return 0;
  return id == 0xCD ? 1 : id == 0xCE ? 6 : 2;                          // C2/B202-B213
}
// C2/B275, every loop frame: `$0DBC` = 2 while the target's stat is below the Tab's cap, else 0 (the A buzzes, C2/B23D).
// C2/8820 copies the target's sheet to $9A90; the stat is `$9A9B + FF:CF2B[X]` = sheet + 0x0B + FF:CF2B[X] and the cap
// FF:CF32[X] (X 1 = Power 0x63, 2 = Speed 0x10, 6 = Magic 0x63). `$0DBD` = 0 (the slot used up: C2/B341) -> 0.
int CtMenuItemTabMask(const uint8_t* rom, long romLen, const uint8_t* mem, int absSlot, int tgtSlot) {
  if (!rom || romLen < (ROM_STAT_CAPS + 7) || !mem || absSlot < 0 || absSlot >= 0xF2 || tgtSlot < 0 || tgtSlot > 2) return 0;
  int x = CtMenuItemTabIndex(mem[BR_INVENTORY_ID + absSlot]);
  if (!x || !mem[BR_INVENTORY_COUNT + absSlot]) return 0;
  int pid = mem[BR_PARTY_CHAR_ID + tgtSlot];
  if (pid & 0x80) return 0;
  const uint8_t* sh = mem + BR_CHAR_SHEET + (size_t)(pid & 7) * 0x50;
  return sh[0x0B + CtRomByte(rom, 0x400000L, (long)(ROM_TAB_STAT_OFS + x))] < CtRomByte(rom, 0x400000L, (long)(ROM_TAB_STAT_CAPS + x)) ? 2 : 0;    // C2/B293-B2A3
}
// C2/9137 on a sheet whose working copy C2/8820 just re-took: C2/916E's eleven derived bytes to +0x36..+0x40 and its
// clamped current HP to +3 (no C2/813C: the HP bar's scale is not this routine's).
void CtMenuSheetRecalc(uint8_t* sh) {
  uint8_t d[11]; CtMenuRecalcDerived(sh, d);
  for (int i = 0; i < 7; i++) sh[0x36 + i] = d[i];
  sh[0x3D] = d[7]; sh[0x3E] = d[8]; sh[0x3F] = d[9]; sh[0x40] = d[10];
  int cur = sh[3] | (sh[4] << 8), mx = d[9] | (d[10] << 8);
  if (cur > mx) { sh[3] = (uint8_t)(mx & 0xFF); sh[4] = (uint8_t)(mx >> 8); }
}
// C2/B2E0, after C2/8F6C's pop-up (C2/B2D6 returns only when C2/9016 is over): with M = 16 `INC $000B,X` -- the word at
// sheet + 0x0B + FF:CF2B[X], the stat the recompute starts from -- then the byte at sheet + 0x2F + C2:B315[X] (60 00 02
// 01 03 04 05: Power 0x2F, Speed 0x31, Magic 0x34) + 1 unless it is already 0x63, then C2/8820 + C2/9137. It lands 42
// frames after the A, with the count's C2/87D5, like the restores.
void CtMenuItemTabApply(const uint8_t* rom, long romLen, uint8_t* mem, int tgtSlot, int x) {
  if (!rom || romLen < (ROM_STAT_CAPS + 7) || !mem || x < 1 || x > 6 || tgtSlot < 0 || tgtSlot > 2) return;
  int pid = mem[BR_PARTY_CHAR_ID + tgtSlot];
  if (pid & 0x80) return;
  uint8_t* sh = mem + BR_CHAR_SHEET + (size_t)(pid & 7) * 0x50;
  int o = 0x0B + CtRomByte(rom, 0x400000L, (long)(ROM_TAB_STAT_OFS + x));
  int w = (sh[o] | (sh[o + 1] << 8)) + 1;                              // C2/B2FC INC $000B,X (16-bit)
  sh[o] = (uint8_t)(w & 0xFF); sh[o + 1] = (uint8_t)((w >> 8) & 0xFF);
  int b = 0x2F + CtRomByte(rom, 0x400000L, (long)(ROM_TAB_BATTLE_STAT_OFS + x));
  if (sh[b] < 0x63) sh[b]++;                                           // C2/B303-B30B
  CtMenuSheetRecalc(sh);                                                      // C2/B30E JSR C2/8820 / C2/B311 JSR C2/9137
}

// The pick's store of $0DBF, C2/8ECC's first operand: C2/B17F stores B2 for an HP item and 8A without, the Power Meal's
// C2/B107 rolls and jumps there, and the Shelter's C2/B1F8 enters past the store (`JMP C2/B18B`), so it runs on what the last
// pick left. The Tabs' C2/B200 never reaches C2/8ECC. menu2_item_rest.md.
void CtMenuItemPick(uint8_t* mem, int id) {
  int idx = id - ITFX_BASE;
  if (!mem || idx < 0 || idx >= ITFX_N) return;
  if (id == ITEM_POWER_MEAL) {
    mPowerMealRoll(mem);
    mem[MR_RESTORE_AMOUNT_SRC] = (mem[MR_RESTORE_WHAT] & 0x80) ? 0xB2 : 0x8A;
    return;
  }
  if (ctItemFxDbf[idx]) mem[MR_RESTORE_AMOUNT_SRC] = ctItemFxDbf[idx];
}

// ---- Equip change (screen 1, substate 3; disasm/notes/menu2_equip_change.md) ----
// C2/9C29 = { C2/9C31 build, C2/9C39 char select, C2/9C70 gear-slot select, C2/9CA5 candidate list }. A on a gear
// row enters the list when the candidate count $0FC6 is non-zero and buzzes (id $01, C2/9C8D JMP C2/EACC) when it is
// zero.

// C2/87FA: find the slot holding `id` with a non-zero count (X is 8-bit: all 256 slots, not the bag's $F2). The found
// arm records it: $04C7 = the slot, $04C8 = 0. Returns the slot or -1. menu2_equip_change.md.
static int mInvFind(uint8_t* mem, int id) {
  for (int x = 0; x < 0x100; x++)
    if (mem[BR_INVENTORY_ID + x] == (uint8_t)id && mem[BR_INVENTORY_COUNT + x]) { mem[MR_ITEM_FOUND_SLOT] = (uint8_t)x; mem[MR_ITEM_FOUND_SLOT + 1] = 0; return x; }
  return -1;
}

int CtMenuInvAdd(uint8_t* mem, int id, int qty) {            // C2/8791
  if (!mem || !id) return 0;                                 // C2/8795: id 0 -> nothing, A = 0
  if (id == 0x5A || id == 0x7B || id == 0x94) return id;     // C2/879A/879E/87A2: the three "none" sentinels
                                                             // are never added -- the engine's whole unequip
                                                             // rule. A keeps the id.
  int x = mInvFind(mem, id);                                 // C2/87A6
  if (x < 0) {                                               // C2/87AB: first slot with id 0, from X = 0 (87FA's
    for (x = 0; x < 0x100 && mem[BR_INVENTORY_ID + x]; x++) {}        //   loop wrapped there) to the 8-bit X's wrap
    if (x >= 0x100) return 0xFF;                             // C2/87B3 inventory full
    mem[BR_INVENTORY_ID + x] = (uint8_t)id; mem[BR_INVENTORY_COUNT + x] = 0;      // C2/87B7
  }
  int n = (mem[BR_INVENTORY_COUNT + x] + qty) & 0xFF;                    // C2/87C0 LDA / CLC / ADC $04CB, 8-bit
  mem[BR_INVENTORY_COUNT + x] = (uint8_t)(n >= 0x63 ? 0x63 : n);         // C2/87C7 CMP #63 / BCC: the stack cap is 99
  return 0;
}

int CtMenuInvRemove(uint8_t* mem, int id, int qty) {         // C2/87D5
  if (!mem || !id) return 0;
  int x = mInvFind(mem, id);
  if (x < 0) return 0xFF;                                    // not held
  int n = mem[BR_INVENTORY_COUNT + x] - qty;
  if (n < 0) return 0xFE;                                    // C2/87E5 borrow -> not enough, no write
  mem[BR_INVENTORY_COUNT + x] = (uint8_t)n;
  if (n == 0) mem[BR_INVENTORY_ID + x] = 0;                           // C2/87EE STZ $2400,X
  return 0;
}

int CtMenuEquipCandidates(const uint8_t* mem, int gearSlot, int charId, uint8_t* cand, uint8_t* cnt) {
  if (!mem || !cand || !cnt || gearSlot < 0 || gearSlot > 3) return 0;
  int lo = ctEqRange[gearSlot * 2], hi = ctEqRange[gearSlot * 2 + 1];   // C2/89DC, interleaved [lo,hi)
  int bit = 0x80 >> (charId & 7);                                       // FF/F9BB
  int n = 0;
  for (int i = 0; i < 0xF2; i++) {                                      // C2/8953: walk the whole bag
    int id = mem[BR_INVENTORY_ID + i];
    if (!id || id < lo || id >= hi) continue;
    if (!(ctEqMask[id] & bit)) continue;                                // C2/93AF: equippable by this char
    cand[n] = (uint8_t)id; cnt[n] = mem[BR_INVENTORY_COUNT + i]; n++;
  }
  cand[n] = 0;
  // C2/899C's selection sort (289A2-289B7): each pass leaves the tail's largest $7C00 key at the front, so the order is
  // descending. $7C00 is built for ids 0x00..0x93 only (C2/88D8 stops at #94): an accessory's key is 0, the inner scan
  // stops at once and accessory rows keep bag order. menu2_equip_change.md.
  for (int a = 0; a < n; a++) {
    if (!cand[a]) break;
    int key = (cand[a] < 0x94) ? ctEqPower[cand[a]] : 0;
    for (int b = a + 1; b <= n; b++) {
      int k2 = (b < n && cand[b] && cand[b] < 0x94) ? ctEqPower[cand[b]] : 0;
      if (!k2) break;                                  // C2/89B1: the zero-key terminator
      if (k2 < key) continue;                          // C2/89B5 BCC
      key = k2;
      { uint8_t t = cand[a]; cand[a] = cand[b]; cand[b] = t;
        t = cnt[a]; cnt[a] = cnt[b]; cnt[b] = t; }
    }
  }
  return n;
}

// $7C00,X and $7B00,X: C2/98B7-9967 builds them for the ids there are ($7C00 to 93, $7B00 to F1). Past those the pages hold
// the menu open's zeros, which a sheet of a slot no save was ever in can ask for.
static int eqPower(int id) { return id < 0x94 ? ctEqPower[id] : 0; }
static int eqBonus(int id) { return id < 0xF2 ? ctEqBonusIdx[id] : 0; }
void CtMenuRecalcDerived(const uint8_t* sheet, uint8_t* out11) {        // C2/916E + the C2/9137 tail
  if (!sheet || !out11) return;
  uint8_t bon[7] = { 0, 0, 0, 0, 0, 0, 0 }, defSum = 0;                 // $0DAE,Y / $0DB6: byte sums, their carry dropped
  int wpnPow = 0;
  int curHP = sheet[3] | (sheet[4] << 8);
  int hpMax = sheet[5] | (sheet[6] << 8);
  for (int pass = 3; pass >= 0; pass--) {                               // accessory, helm, armor, weapon (C2/9261)
    int off = (pass == 3) ? 0x2A : (pass == 2) ? 0x27 : (pass == 1) ? 0x28 : 0x29;
    int id = sheet[off];
    if (pass == 3) {                                                    // C2/9295: the accessory scales maxHP
      int add = (id == 0xA1) ? (hpMax >> 1) : (id == 0xA0) ? (hpMax >> 2) : 0;
      hpMax = (hpMax + add) & 0xFFFF; if (hpMax > 999) hpMax = 999;
      if (curHP > hpMax) curHP = hpMax;
    } else if (pass == 0) wpnPow = eqPower(id);                         // C2/9276
    else                  defSum += eqPower(id);                        // C2/9281 / C2/9286
    int b = eqBonus(id);                                                // C2/92C4: the bonus-set index
    if (b) {
      unsigned w = ctEqBonusSet[b] & 0xFFFE;
      int mask = w & 0xFF, amt = (int)(w >> 8);
      for (int k = 0; mask; k++) {                                      // walked from bit7 downward
        if (mask & 0x80) bon[ctEqStatOff[k] & 7] += amt;
        mask = (mask << 1) & 0xFF;
      }
    }
  }
  for (int k = 6; k >= 0; k--) {                                        // 7 capped stats
    int y = ctEqStatOff[k] & 7;
    int v = (uint8_t)(sheet[0x0B + y] + bon[y]);                        // C2/9196-919D
    if (v > ctEqStatCap[k]) v = ctEqStatCap[k];                         // Note: the cap is indexed by k
    out11[y] = (uint8_t)v;
  }
  int atk;                                                              // C2/91DB, per character class
  switch (sheet[0] & 7) {
    case 1: case 2: atk = (2 * (out11[4] + wpnPow)) / 3;                              break;  // Marle, Lucca
    case 5:         atk = ((16 * out11[0] + ctEqAyla[sheet[0x12] & 0x7F]) & 0xFFFF) / 9; break;  // Ayla (C2/924C, 9254: 8 and 16 bits)
    default:        atk = (5 * wpnPow + 12 * out11[0]) / 9;                           break;  // Crono/Robo/Frog/Magus
  }
  out11[7] = (uint8_t)(atk > 255 ? 255 : atk);                          // +0x3D Attack
  { int df = out11[1] + defSum; out11[8] = (uint8_t)(df > 255 ? 255 : df); }   // +0x3E Defence
  if (sheet[0x2A] == 0xA8) out11[5] = (uint8_t)(out11[5] << 1);         // C2/9142: the Third Eye doubles Evade,
                                                                        // in the caller, i.e. after the cap
  out11[9] = (uint8_t)(hpMax & 0xFF); out11[10] = (uint8_t)(hpMax >> 8);
  (void)curHP;
}

// Write the 11 derived bytes back where C2/9137 puts them: the 7 stats at +0x36..+0x3C, Attack +0x3D, Defence +0x3E,
// the effective max HP word +0x3F/+0x40 -- and clamp curHP (+0x03) to it.
void CtMenuEquipWriteBack(uint8_t* mem, int charId) {
  if (!mem) return;
  uint8_t* sh = mem + BR_CHAR_SHEET + (size_t)(charId & 7) * 0x50;
  uint8_t d[11]; CtMenuRecalcDerived(sh, d);
  for (int i = 0; i < 7; i++) sh[0x36 + i] = d[i];
  sh[0x3D] = d[7]; sh[0x3E] = d[8]; sh[0x3F] = d[9]; sh[0x40] = d[10];
  int cur = sh[3] | (sh[4] << 8), mx = d[9] | (d[10] << 8);
  if (cur > mx) { sh[3] = (uint8_t)(mx & 0xFF); sh[4] = (uint8_t)(mx >> 8); }
  mem[MR_HP_BAR_SCALE + (charId & 7) * 2] = (uint8_t)(mx / 10);                  // C2/813C: the HP-bar scale
  mem[MR_HP_BAR_SCALE + 1 + (charId & 7) * 2] = 0;
}

// The menu open's bag and sheet pass (C2/8139 `JSR C2/9875`): C2/9988 zeroes every bag slot that is empty, a "none"
// sentinel ($5A, $7B, $94) or >= $F2; C2/99B2 recomputes each sheet's derived block (C2/8816 + C2/9137), the effective
// max HP +$3F/+$40 included. C2/9895-98B2 sets $0D32 / $0D34 / $0D36. menu_open_items.md.
void CtMenuOpenFlags(uint8_t* mem, const uint8_t* glb) {
  if (!mem) return;
  // C2/987B-9892: `STZ $0D7C / STZ $0D7E`, then with $7F00BA bit 0 `DEC $0D7C` and, bit 1 clear, `DEC $0D7E` -- FFFF: the
  // items confiscated (the Blackbird), which hides the bag in the Equip and Item screens (C2/90FC, the host).
  mem[MR_EXCHANGE_REFUSED] = mem[MR_EXCHANGE_REFUSED + 1] = 0; mem[MR_BAG_CONFISCATED] = mem[MR_BAG_CONFISCATED + 1] = 0;
  if (glb && (glb[B7_STOLEN_FLAGS] & 0x01)) {
    mem[MR_EXCHANGE_REFUSED] = mem[MR_EXCHANGE_REFUSED + 1] = 0xFF;
    if (!(glb[B7_STOLEN_FLAGS] & 0x02)) mem[MR_BAG_CONFISCATED] = mem[MR_BAG_CONFISCATED + 1] = 0xFF;
  }
  mem[MR_OPENED_ON_FIELD_MAP] = mem[MR_OPENED_ON_FIELD_MAP + 1] = 0; mem[MR_SAVE_REFUSED] = mem[MR_SAVE_REFUSED + 1] = 0;      // 29895 / 29898
  mem[MR_FORM_RESERVE_OFF] = mem[MR_FORM_RESERVE_OFF + 1] = 0xFF;                                 // 2989B-2989E
  if (((mem[MR_FIELD_LOCATION] | (mem[MR_FIELD_LOCATION + 1] << 8)) & 0xFFFF) < 0x01F0) {    // 298A1-298A7
    mem[MR_OPENED_ON_FIELD_MAP] = mem[MR_OPENED_ON_FIELD_MAP + 1] = 0xFF;                               // 298A9 DEC $0D32
    if (!(glb && (glb[B7_MENU_RULES] & 0x80))) mem[MR_SAVE_REFUSED] = mem[MR_SAVE_REFUSED + 1] = 0xFF;   // 298AC-298B2
  }
}
void CtMenuOpenSheets(uint8_t* mem) {
  if (!mem) return;
  for (int x = 0; x < 0x100; x++) {                                    // C2/9988, X 8-bit: the whole 256-slot page
    int id = mem[BR_INVENTORY_ID + x];
    if (!mem[BR_INVENTORY_COUNT + x] || !id || id == 0x5A || id == 0x7B || id == 0x94 || id >= 0xF2) {
      mem[BR_INVENTORY_ID + x] = 0; mem[BR_INVENTORY_COUNT + x] = 0;
    }
  }
  for (int c = 0; c < 7; c++) CtMenuEquipWriteBack(mem, c);            // C2/99B2 -> C2/8816 + C2/9137
}

int CtMenuEquipApply(uint8_t* mem, uint8_t* glb, int charId, int gearSlot, int newId) {  // C2/9CC1
  if (!mem || gearSlot < 0 || gearSlot > 3) return 0;
  uint8_t* sh = mem + BR_CHAR_SHEET + (size_t)(charId & 7) * 0x50;
  int off = ctEqSheetOff[gearSlot];                                     // C2/A4AB
  int old = sh[off];
  CtMenuInvAdd(mem, old, 1);           // C2/9CCE: the "full" return is ignored, as in the ROM
  sh[off] = (uint8_t)newId;
  CtMenuInvRemove(mem, newId, 1);      // C2/9CD9
  if (gearSlot == 0 && glb && (charId & 7) < 6) glb[B7_EQUIP_STOLEN + (charId & 7)] = 0;   // C2/9CFC: a weapon change
  CtMenuEquipWriteBack(mem, charId);   // the tail: recompute + rewrite +0x03/+0x36..+0x40 + the HP scale
  return 1;
}

// Move: swap two inventory slots (ids and counts), C2/AAE3. a = $0F00 (lifted), b = $0D26 (destination). Empty slots
// take part normally (a 0 is left behind; the list is not compacted).
void CtMenuItemSwap(uint8_t* mem, int a, int b) {
  if (!mem || a < 0 || a >= 0xF2 || b < 0 || b >= 0xF2 || a == b) return;
  uint8_t ti = mem[BR_INVENTORY_ID + a]; mem[BR_INVENTORY_ID + a] = mem[BR_INVENTORY_ID + b]; mem[BR_INVENTORY_ID + b] = ti;  // swap ids  (C2/AAE3)
  uint8_t tc = mem[BR_INVENTORY_COUNT + a]; mem[BR_INVENTORY_COUNT + a] = mem[BR_INVENTORY_COUNT + b]; mem[BR_INVENTORY_COUNT + b] = tc;  // swap counts (C2/AAF1)
}

// Organize: rebuild $2400/$2500 in the ROM's order, merging duplicate stacks (cap 99) and compacting out empties
// (C2/AB62): accumulate presence/count per id, then emit consumables (BC..CF, non-key) -> key items (bit 3,
// ascending) -> weapons (00-59) -> helmets (5A-7A) -> armor (7B-93) -> accessories (94-BB), ascending id within each
// range; zero-fill the tail.
static void mOrgEmit(uint8_t* mem, int* present, int* cnt, int* py, int gstart, int glen) {
  for (int id = gstart; id < gstart + glen && id <= 0xF2; id++) {
    if (!present[id] || (ctItemProp[id] & 0x08)) continue;            // skip absent and key items (bit 3)
    if (*py < 0xF2) { mem[BR_INVENTORY_ID + *py] = (uint8_t)id; mem[BR_INVENTORY_COUNT + *py] = (uint8_t)cnt[id]; (*py)++; }
    present[id] = 0;
  }
}
void CtMenuItemOrganize(uint8_t* mem) {
  if (!mem) return;
  int present[0x100] = { 0 }, cnt[0x100] = { 0 };
  for (int i = 0; i < 0xF2; i++) {                                    // accumulate (C2/AB87): merge stacks, cap 99
    int id = mem[BR_INVENTORY_ID + i]; if (!id) continue;
    present[id] = 1; cnt[id] += mem[BR_INVENTORY_COUNT + i]; if (cnt[id] > 99) cnt[id] = 99;
  }
  int y = 0;
  mOrgEmit(mem, present, cnt, &y, ctOrgStart[0], ctOrgLen[0]);        // group0 consumables (non-key)
  for (int id = 0; id <= 0xF1; id++)                                  // key-item pass (bit 3 set), ascending
    if (present[id] && (ctItemProp[id] & 0x08)) {
      if (y < 0xF2) { mem[BR_INVENTORY_ID + y] = (uint8_t)id; mem[BR_INVENTORY_COUNT + y] = (uint8_t)cnt[id]; y++; }
      present[id] = 0;
    }
  for (int g = 1; g < 5; g++) mOrgEmit(mem, present, cnt, &y, ctOrgStart[g], ctOrgLen[g]);  // weapons/helm/armor/acc
  for (; y < 0xF2; y++) { mem[BR_INVENTORY_ID + y] = 0; mem[BR_INVENTORY_COUNT + y] = 0; } // zero-fill the tail
}
