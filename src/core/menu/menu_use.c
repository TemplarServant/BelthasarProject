// menu_use.c -- what using an item or a tech from the menu does: whom it may reach, what it restores, what it costs.
#include "tables/menu_chrome.h"  // BG2 chrome: marble desktop + dark-blue window panels + ribbon box
#include "tables/menu_itemuse.h" // baked item-menu Use/Organize data ($7700 props + $CC effect tables)
#include "tables/menu_techrom.h" // baked tech data: the 37-group boundary/mask tables + the MP index page
#include "menu_priv.h"   // the helpers menu.c shares with the menu_*.c files
#include "menu_ram.h"
#include "bank7f_ram.h"
#include "battle_ram.h"

// ---- Item screen Use / Move / Organize ----
// The usable gate (C2/AB14): $7E7700[id] bit 1. C2/9969, the last step of C2/9875's $7700 build: off a save point
// ($0D34 != 0) the Shelter (C8) loses the bit (`LDA #02 / TRB $77C8`); ctItemProp holds the table before that step, so
// it is applied here. menu2_item_rest.md.
static int g_mItemShelterGate = 0;                       // 1 = $0D34 == 0 at the last menu open
void CtMenuItemOpenGate(const uint8_t* mem, const uint8_t* glb) {
  if (!mem) { g_mItemShelterGate = 0; return; }
  int loc = mem[MR_FIELD_LOCATION] | (mem[MR_FIELD_LOCATION + 1] << 8);            // C2/98A1-98B2, as CtMenuSaveCanOpen
  int savePt = glb ? (glb[B7_MENU_RULES] & 0x80) : 0;
  g_mItemShelterGate = (loc >= 0x01F0 || savePt) ? 1 : 0;
}
int CtMenuItemUsable(int id) {
  if (id < ITFX_BASE || id > 0xF2) return 0;
  int p = ctItemProp[id];
  if (id == 0xC8 && !g_mItemShelterGate) p &= ~0x02;    // C2/996E LDA #02 / TRB $77C8
  return (p & 0x02) ? 1 : 0;
}
// What a consumable does: the baked record, or the Power Meal's last roll.
typedef struct { int kind, amt, all, pool, nib; } ItemFx;
static ItemFx mItemFx(const uint8_t* mem, int idx) {
  ItemFx fx = { ctItemFxKind[idx], ctItemFxAmt[idx], ctItemFxAll[idx], ctItemFxPool[idx], ctItemFxNib[idx] };
  if (idx + ITFX_BASE == ITEM_POWER_MEAL) {                            // read as C2/8E2D and C2/8ECC read them
    int what = mem[MR_RESTORE_WHAT];
    fx.nib = mem[MR_RESTORE_MULTIPLIER];
    fx.all = (what >> 3) & 1; fx.pool = ((what & 0x80) ? 1 : 0) | ((what & 0x40) ? 2 : 0);
    fx.kind = !fx.pool ? ITFX_NONE : (fx.nib & 0x40) ? ITFX_FULL : (fx.pool & 1) ? ITFX_HP : ITFX_MP;
    fx.amt = (mem[MR_RESTORE_AMOUNT_SRC] & 0x7F) * (fx.nib & 0x0F);
  }
  return fx;
}
// C2/B10D, the Power Meal's roll: 100 x C0/FE00[$0D00] >> 8 against C2:B13D (05 14 32 64) picks an arm of C2:B141. The
// list opens on a roll (C2/B107) and every use rolls for the next one (C2/B32E). menu2_item_rest.md.
void mPowerMealRoll(uint8_t* mem) {
  static const struct { uint8_t below, what, mult, src; } kArm[4] = {
    {   5, 0xC2, 0x40, 0 },                                            // C2/B149: HP and MP to the full
    {  20, 0x82, 0x40, 0 },                                            // C2/B154: HP to the full
    {  50, 0x41, 0x03, 0x8A },                                         // C2/B15F: 30 MP
    { 100, 0x80, 0x01, 0xB2 },                                         // C2/B16F: 50 HP
  };
  int roll = (100 * ctTechRng[mem[MR_NMI_FRAME_COUNT]]) >> 8, arm = 0;
  while (arm < 3 && roll >= kArm[arm].below) arm++;
  mem[MR_RESTORE_WHAT] = kArm[arm].what;
  mem[MR_RESTORE_MULTIPLIER] = kArm[arm].mult;
  if (kArm[arm].src) mem[MR_RESTORE_AMOUNT_SRC] = kArm[arm].src;
}

// Apply a consumable's field effect to one char sheet ($7E2600 + charId*0x50), as the heal paths C2/8E82 (HP) and
// C2/8EAB (MP): the amount (HP: capped at 999) is added to the current pool and clamped to the max (+0x3F effective
// max HP / +0x09 max MP); full restores set the pool to its max. A Tab is C2/B200's own loop (CtMenuItemTabApply = C2/B2E0). The caller
// consumes the count separately (C2/87D5).
static void mItemApplyOne(uint8_t* mem, ItemFx fx, int charId) {
  uint8_t* sh = mem + BR_CHAR_SHEET + (size_t)(charId & 7) * 0x50;
  int kind = fx.kind, amt = fx.amt, pool = fx.pool;
  if (kind == ITFX_HP || (kind == ITFX_FULL && (pool & 1))) {          // HP pool
    int cur = sh[3] | (sh[4] << 8), mx = sh[0x3F] | (sh[0x40] << 8);   // +3 curHP, +0x3F eff maxHP
    int nv = (kind == ITFX_FULL) ? mx : cur + (amt > 999 ? 999 : amt);
    if (nv > mx) nv = mx;
    sh[3] = nv & 0xFF; sh[4] = (nv >> 8) & 0xFF;
  }
  if (kind == ITFX_MP || (kind == ITFX_FULL && (pool & 2))) {          // MP pool
    // +7 curMP, capped at +0x09 (C2/8EBF/C2/8EC4). The MP arm has no 999 clamp: C2/8EAB has no `CMP #03E7`, unlike
    // the HP applier C2/8E82 (disasm/notes/menu2_tech_effect.md sec. 5.3).
    int cur = sh[7] | (sh[8] << 8), mx = sh[9] | (sh[10] << 8);
    int nv = (kind == ITFX_FULL) ? mx : cur + amt;
    if (nv > mx) nv = mx;
    sh[7] = nv & 0xFF; sh[8] = (nv >> 8) & 0xFF;
  }
}
static void mRestoreAmountsDp(uint8_t* mem, int amtSrc, int nib, unsigned cur, int* out6);   // C2/8ECC, below

// C2/8E2D, the effect half of a use (C2/8F55 runs it on the A; C2/B31C consumes 42+ frames later). `popAmt[k]` = the
// numbers C2/9016 floats over party slot k: [0] HP = the item's amount capped at 999 (C2/8E82 `CMP #03E7`) or the max
// when it restores to full ($0DBF bit 6) -- not the HP actually gained --, [1] MP = its amount or the max (C2/8EAB);
// -1 = none. Returns $0F5D: bit 0 = an HP number, bit 1 = an MP number.
int CtMenuItemApply(uint8_t* mem, int absSlot, int targetSlot, int popAmt[3][2]) {
  for (int k = 0; k < 3; k++) popAmt[k][0] = popAmt[k][1] = -1;
  if (!mem || absSlot < 0 || absSlot >= 0xF2) return 0;
  int id = mem[BR_INVENTORY_ID + absSlot];
  if (!CtMenuItemUsable(id)) return 0;
  int idx = id - ITFX_BASE;
  if (idx < 0 || idx >= ITFX_N || ctItemFxKind[idx] == ITFX_NONE || ctItemFxKind[idx] == ITFX_TAB) return 0;
  ItemFx fx = mItemFx(mem, idx);
  int kind = fx.kind, amt = fx.amt, pool = fx.pool, bits = 0;
  mRestoreAmountsDp(mem, mem[MR_RESTORE_AMOUNT_SRC], fx.nib, mem[MR_NMI_FRAME_COUNT], NULL);   // C2/8E2D's JSR C2/8ECC: the six words
  for (int m = 0; m < 3; m++) {
    if (!fx.all && m != (targetSlot & 3)) continue;
    int pid = mem[BR_PARTY_CHAR_ID + m];
    if (pid & 0x80) continue;
    const uint8_t* sh = mem + BR_CHAR_SHEET + (size_t)(pid & 7) * 0x50;
    if (kind == ITFX_HP || (kind == ITFX_FULL && (pool & 1))) {
      popAmt[m][0] = (kind == ITFX_FULL) ? (sh[0x3F] | (sh[0x40] << 8)) : amt;
      if (popAmt[m][0] > 999) popAmt[m][0] = 999;
      bits |= 1;
    }
    if (kind == ITFX_MP || (kind == ITFX_FULL && (pool & 2))) {
      popAmt[m][1] = (kind == ITFX_FULL) ? (sh[9] | (sh[10] << 8)) : amt;
      bits |= 2;
    }
    mItemApplyOne(mem, fx, pid & 7);
  }
  return bits;
}
// C2/B31C: the Power Meal's next roll, then C2/87D5, one unit of the used slot, the id zeroed in place at 0.
void CtMenuItemConsume(uint8_t* mem, int absSlot) {
  if (!mem || absSlot < 0 || absSlot >= 0xF2) return;
  if (mem[BR_INVENTORY_ID + absSlot] == ITEM_POWER_MEAL) mPowerMealRoll(mem);   // C2/B32A-B32E
  int c = mem[BR_INVENTORY_COUNT + absSlot];
  if (c > 0) c--;
  mem[BR_INVENTORY_COUNT + absSlot] = c & 0xFF;
  if (c == 0) mem[BR_INVENTORY_ID + absSlot] = 0;
}
// Use a consumable from the item menu: apply its effect to `targetSlot` (party slot 0..2) or the whole party
// (all-party items), then decrement the source slot and zero it in place at 0. `absSlot` = the inventory slot holding
// the item ($0F00). Returns 1 if consumed. Heal C2/8E82 + consume C2/87D5.
int CtMenuItemUse(uint8_t* mem, int absSlot, int targetSlot) {
  if (!mem || absSlot < 0 || absSlot >= 0xF2) return 0;
  int id = mem[BR_INVENTORY_ID + absSlot];
  if (!CtMenuItemUsable(id)) return 0;
  int idx = id - ITFX_BASE;
  if (idx < 0 || idx >= ITFX_N || ctItemFxKind[idx] == ITFX_NONE) return 0;
  if (CtMenuItemTabIndex(id)) return 0;                                // a Tab: C2/B2E0 needs the ROM (CtMenuItemTabApply)
  ItemFx fx = mItemFx(mem, idx);
  if (fx.all) {                                                        // all-party (scope bit3, $0DBD)
    for (int m = 0; m < 3; m++) { int pid = mem[BR_PARTY_CHAR_ID + m]; if (pid & 0x80) continue; mItemApplyOne(mem, fx, pid & 7); }
  } else {
    int pid = mem[BR_PARTY_CHAR_ID + (targetSlot & 3)];
    if (pid & 0x80) return 0;                                         // empty target slot: no-op
    mItemApplyOne(mem, fx, pid & 7);
  }
  int c = mem[BR_INVENTORY_COUNT + absSlot];                                      // consume 1 (C2/87D5, $04CB=1)
  if (c > 0) c--;
  mem[BR_INVENTORY_COUNT + absSlot] = c & 0xFF;
  if (c == 0) mem[BR_INVENTORY_ID + absSlot] = 0;                              // count 0 -> zero the id slot in place
  return 1;
}

// $0DBD bit 3 (the item's scope, $CC:1BB5): an all-party item. C2/B19B `LDA $0DBD / AND #08 / BEQ / JSR C2/8AD5`.
int CtMenuItemAllParty(const uint8_t* mem, int absSlot) {
  if (!mem || absSlot < 0 || absSlot >= 0xF2) return 0;
  int idx = mem[BR_INVENTORY_ID + absSlot] - ITFX_BASE;
  return (idx >= 0 && idx < ITFX_N) ? mItemFx(mem, idx).all : 0;
}
// C2/B870: $7E:0DBC, the target validity mask: bit 1 = this target's HP can be restored (16-bit, +3 against the
// effective max +0x3F), bit 0 = its MP can (8-bit, +7 against +9). A with the mask zero is refused (C2/B1B5 -> the buzz
// C2/EACC). The item's bits are mItemFx's (the ROM's $0DBD). menu2_item_rest.md.
int CtMenuItemTargetMask(const uint8_t* mem, int absSlot, int tgtSlot) {
  if (!mem || absSlot < 0 || absSlot >= 0xF2) return 0;
  int id = mem[BR_INVENTORY_ID + absSlot];
  int idx = id - ITFX_BASE;
  if (idx < 0 || idx >= ITFX_N || ctItemFxKind[idx] == ITFX_NONE) return 0;
  ItemFx fx = mItemFx(mem, idx);
  int kind = fx.kind, pool = fx.pool;
  int doHp = (kind == ITFX_HP) || (kind == ITFX_FULL && (pool & 1));       // $0DBD bit7
  int doMp = (kind == ITFX_MP) || (kind == ITFX_FULL && (pool & 2));       // $0DBD bit6
  if (!doHp && !doMp) return 0;                                            // a Tab / status item: C2/B870
                                                                           //   leaves the mask at 0
  int all = fx.all;                                                        // $0DBD bit3
  int n = 1, i = tgtSlot;
  if (all) { n = 0; for (int k = 0; k < 3; k++) if (!(mem[BR_PARTY_CHAR_ID + k] & 0x80)) n++; i = 0; }
  for (; n-- > 0; i++) {
    if (i < 0 || i > 2) break;
    int pid = mem[BR_PARTY_CHAR_ID + i];
    if (pid & 0x80) continue;                                              // an empty slot restores nothing
    const uint8_t* sh = mem + BR_CHAR_SHEET + (size_t)(pid & 7) * 0x50;
    int m = 0;
    if (doHp && (sh[3] | (sh[4] << 8)) < (sh[0x3F] | (sh[0x40] << 8))) m = 1;   // C2/B8AC, 16-bit
    m <<= 1;                                                                    // C2/B8B9 ASL
    if (doMp && sh[7] < sh[9]) m |= 1;                                          // C2/B8C3, 8-bit
    if (m) return m;                                                            // C2/B8CE
  }
  return 0;
}

// ---- The field restore, C2/8F55, shared by a tech cast and an item use (disasm/notes/menu2_tech_effect.md) ----
// C2/8F55 has two callers, C2/B1BF (the Item screen) and C2/B4FC (the Tech screen); inside it only $0DBF differs.

// C2/8ECC, the amount: six words ($22/$24/$26 = HP for party index 0/1/2, $28/$2A/$2C = MP). $0DBF bit 7 set (an item):
// flat, ($0DBF & 0x7F) * ($0DC0 & 0x0F). Clear (a tech, $0DBF = the caster's Magic): ((($0DBF + 1) & 0xFF) * rnd[cur +
// (5 - k)]) >> 8 + $0DBF * ($0DC0 & 0x1F), rnd = C0/FE00 at cursor $7E:0D00, the index not masked. $0DC0 bit 7 negates
// (the damage arm, never reached here). menu2_tech_effect.md.
void CtMenuRestoreAmounts(int amtSrc, int nib, unsigned cur, int* out6) {
  if (!out6) return;
  if (amtSrc & 0x80) {                                        // C2/8EDA, the flat arm
    int v = (amtSrc & 0x7F) * (nib & 0x0F);
    for (int i = 0; i < 6; i++) out6[i] = v;
  } else {                                                    // C2/8EF9, the magic + RNG arm
    int base = amtSrc * (nib & 0x1F);
    for (int k = 0; k < 6; k++) {
      unsigned ix = cur + (unsigned)(5 - k);                  // no & 0xFF: the over-read is the ROM's
      int r = ctTechRng[ix < sizeof ctTechRng ? ix : (ix % sizeof ctTechRng)];
      out6[k] = ((((amtSrc + 1) & 0xFF) * r) >> 8) + base;
    }
  }
  if (nib & 0x80) for (int i = 0; i < 6; i++) out6[i] = (-out6[i]) & 0xFFFF;   // C2/8F41
}
// C2/8ECC with its store: the six words land on the menu's direct page (`STA $0022,Y`) and outlive the menu. $0027 is
// the battle main loop's iteration count (C1/8121 `INC $0027`, never initialised). Not modelled: $0022-$0025 after the
// pass (the menu's draw scratch). menu2_tech_effect.md.
static void mRestoreAmountsDp(uint8_t* mem, int amtSrc, int nib, unsigned cur, int* out6) {
  int a6[6]; if (!out6) out6 = a6;
  CtMenuRestoreAmounts(amtSrc, nib, cur, out6);
  for (int k = 0; k < 6; k++) { mem[MR_RESTORE_AMOUNTS + 2 * k] = (uint8_t)(out6[k] & 0xFF);
                                mem[MR_RESTORE_AMOUNTS + 1 + 2 * k] = (uint8_t)((out6[k] >> 8) & 0xFF); }
}

// C2/8E82 (HP) / C2/8EAB (MP), one pool of one character. `full` = $0DC0 bit 6 -> the amount is the max. The two
// differ in two places: the HP one clamps the shown amount to 999 (`CMP #03E7`) and the MP one does not, and the MP
// maximum is the sheet's +0x09/+0x0A. Returns what is displayed (before the clamp to the max).
static int mPoolApply(uint8_t* mem, int charId, int mp, int amount, int full) {
  uint8_t* sh = mem + BR_CHAR_SHEET + (size_t)(charId & 7) * 0x50;
  int curO = mp ? 7 : 3, maxO = mp ? 9 : 0x3F;
  int cur = sh[curO] | (sh[curO + 1] << 8), mx = sh[maxO] | (sh[maxO + 1] << 8);
  int shown = full ? mx : amount;
  if (!mp && shown > 999) shown = 999;                        // C2/8E97, HP only
  int nv = cur + shown;
  if (nv > mx) nv = mx;
  if (nv < 0) nv = 0;
  sh[curO] = (uint8_t)(nv & 0xFF); sh[curO + 1] = (uint8_t)((nv >> 8) & 0xFF);
  return shown;
}

// The nine ids FF/F82E marks usable outside battle -- 09 0C 0F 1A 1D 21 24 27 29, all single techs, so no double or
// triple is field-castable (C2/B401 `LDA $7700,X / BMI`). Note: FF/F876's "next tech to learn" marker writes
// (prop & 0x1E) | 0x40 over the same byte, i.e. bit 7 clear, so a tech the character has not learned yet is listed
// (dim) and refused.
int CtMenuTechFieldUsable(const uint8_t* mem, int charId, int techId) {
  static const int kNine[9] = { 0x09, 0x0C, 0x0F, 0x1A, 0x1D, 0x21, 0x24, 0x27, 0x29 };
  int ok = 0;
  for (int i = 0; i < 9; i++) if (kNine[i] == techId) { ok = 1; break; }
  if (!ok) return 0;
  uint8_t bits[37], nxt[7];
  CtMenuTechBits(mem, bits, nxt);                             // FF/F876's preview marker clears bit7
  return nxt[charId & 7] != (uint8_t)techId;
}

// $C2:B519[charId]: the caster pose the cast arms in $19E1. Seven entries, one per character (Ayla, charId 5, owns
// the field-usable tech $29).
int ctTechCastPoseByte(int charId) { return ctTechCastPose[charId & 7]; }

// C2/B870 for a tech: the same two-bit validity mask over the same pools, with the HP/MP bits from the tech's $0DBD
// (ctTechFx), plus C2/B839's rule (the item path has none): once the caster's MP is below the cost, $0DBC is STZ'd and
// every further A buzzes.
int CtMenuTechTargetMask(const uint8_t* mem, int casterCharId, int techId, int tab, int tgtSlot) {
  if (!mem || techId < 0 || techId >= 0x75) return 0;
  const uint8_t* csh = mem + BR_CHAR_SHEET + (size_t)(casterCharId & 7) * 0x50;
  if (csh[7] < CtMenuTechMp(casterCharId, techId, tab, csh[0x2A])) return 0;   // C2/B839
  int fx = ctTechFx[techId];
  int n = 1, i = tgtSlot;
  if (fx & 0x08) { n = 0; for (int k = 0; k < 3; k++) if (!(mem[BR_PARTY_CHAR_ID + k] & 0x80)) n++; i = 0; }
  for (; n-- > 0; i++) {
    if (i < 0 || i > 2) break;
    int pid = mem[BR_PARTY_CHAR_ID + i];
    if (pid & 0x80) continue;
    const uint8_t* sh = mem + BR_CHAR_SHEET + (size_t)(pid & 7) * 0x50;
    int m = 0;
    if ((fx & 0x80) && (sh[3] | (sh[4] << 8)) < (sh[0x3F] | (sh[0x40] << 8))) m = 1;   // C2/B8AC
    m <<= 1;
    if ((fx & 0x40) && sh[7] < sh[9]) m |= 1;                                          // C2/B8C3
    if (m) return m;
  }
  return 0;
}

// C2/B3E6's gate ladder + C2/8F55's effect. Returns 1 when the tech was cast (the caller then plays the 10-frame
// pre-roll, the chime cmd $19 id $06/$07 and the popup), 0 when it is refused (the caller plays buzz id $01). shown6
// receives what the popup floats: [0..2] HP per party index, [3..5] MP. `rngCur` is $7E:0D00, which the menu advances
// once per frame (the whole menu, not just this screen).
int CtMenuTechUse(uint8_t* mem, int casterCharId, int techId, int tab, int tgtSlot,
                  unsigned rngCur, int* shown6) {
  if (shown6) for (int i = 0; i < 6; i++) shown6[i] = -1;
  if (!mem || techId < 0 || techId >= 0x75) return 0;
  if (!CtMenuTechFieldUsable(mem, casterCharId, techId)) return 0;     // C2/B401
  uint8_t* csh = mem + BR_CHAR_SHEET + (size_t)(casterCharId & 7) * 0x50;
  int cost = CtMenuTechMp(casterCharId, techId, tab, csh[0x2A]);       // C2/B427 -> C2/BC22
  if (csh[7] < cost) return 0;                                         // C2/B42D, an 8-bit compare
  int fx = ctTechFx[techId], nib = ctTechNib[techId];                  // $0DBD / $0DC0
  int amt[6]; mRestoreAmountsDp(mem, csh[0x39], nib, rngCur, amt);     // $0DBF = the derived Magic
  int start = (fx & 0x08) ? 0 : tgtSlot, count = 1;                    // C2/8E2D: bit 3 = all party
  if (fx & 0x08) { count = 0; for (int k = 0; k < 3; k++) if (!(mem[BR_PARTY_CHAR_ID + k] & 0x80)) count++; }
  for (int i = 0; i < count; i++) {
    int slot = start + i;
    if (slot < 0 || slot > 2) break;
    int pid = mem[BR_PARTY_CHAR_ID + slot];
    if (pid & 0x80) continue;
    if (fx & 0x80) { int s = mPoolApply(mem, pid & 7, 0, amt[slot], nib & 0x40); if (shown6) shown6[slot] = s; }
    if (fx & 0x40) { int s = mPoolApply(mem, pid & 7, 1, amt[3 + slot], nib & 0x40); if (shown6) shown6[3 + slot] = s; }
  }
  return 1;                                                            // (the MP is C2/B50C's, after the popup)
}
// C2/B502-B516, after C2/8F55 has returned (the popup over): `LDA $0007,X / SEC / SBC $0F4F / STA $0007,X` on the
// caster's live sheet, 8-bit, no borrow.
void CtMenuTechPay(uint8_t* mem, int casterCharId, int techId, int tab) {
  if (!mem || techId < 0) return;
  uint8_t* csh = mem + BR_CHAR_SHEET + (size_t)(casterCharId & 7) * 0x50;
  csh[7] = (uint8_t)((csh[7] - CtMenuTechMp(casterCharId, techId, tab, csh[0x2A])) & 0xFF);
}
