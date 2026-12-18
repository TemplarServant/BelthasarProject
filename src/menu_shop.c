// menu_shop.c -- the shop: menu mode 2, screen $0C, out of menu.c (D8).
#include <string.h>
#include "romview.h"
#include <stdio.h>
#include <stdlib.h>   // atoi (config number-strip values)
#include "menu.h"
#include "lz.h"            // ct_lz_decompress_bounded: the exchange's BG3 characters (FF/F677's C3/0002)
#include "scene.h"         // CT_SPR_OX / CT_SPR_OY: the sprite composer's canvas origin (the exchange's figure)
#include "vwf.h"           // CtVwfBegin / CtVwfRun: C2/57DF / C2/5823, the exchange prompt's proportional text
#include "tables/menu_icons.h"   // captured OBJ ribbon icons (6 base + 6 selected-highlight, 16x16 RGBA)
#include "tables/menu_chrome.h"  // BG2 chrome: marble desktop + dark-blue window panels + ribbon box
#include "tables/menu_shop.h"    // the SHOP screen ($0C): its BG2 chrome, narrow digits and text palettes (captured)
#include "tables/menu_loader.h"  // the LOAD screen (mode 0 / screen 0x0E): its BG2 plane + the two ROM
#include "tables/menu_wingrad.h"  // the ROM's window-gradient lists ($FF:BBF2), run through C2/86DD below
#include "tables/menu_desc.h"   // the ROM's stored item/equip description strings (CC/2EB1, C2/F2F3)
#include "tables/menu_arrow.h"   // the ribbon selection cursor arrow (OBJ tile 0x22, 16x16, pal7)
#include "tables/menu_saveform.h" // Save-screen (opt5) BG palette: the slot buttons' grey-marble CGRAM
#include "tables/menu_opt0.h"     // opt0 Equip/Status detail: element plaques + 48x48 portrait + equip icons
#include "tables/menu_configgrid.h" // Config screen icon grid: 10 setting icons + checkboxes + speed faces (RGBA)
#include "tables/menu_itemoverlay.h" // the Item target overlay's BG2 window cells ($FF:C0A6, captured from VRAM)
#include "tables/menu_itemdetail.h" // Item screen: the grey selection hand cursor (OBJ tile 0x20, pal0, RGBA)
#include "tables/menu_tech.h"     // Tech screen Single/Dual/Triple category tabs (BG1 tiles 0x164-0x16F)
#include "tables/menu_romdata.h" // baked menu ROM data (item/tech names, tech tables, config, categories)
#include "tables/menu_itemuse.h" // baked item-menu Use/Organize data ($7700 props + $CC effect tables)
#include "tables/menu_equip.h"   // baked equip data: the $7A00/$7B00/$7C00 item pages + the bonus/stat tables
#include "tables/menu_techrom.h" // baked tech data: the 37-group boundary/mask tables + the MP index page
#include "ct_vm.h"   // CtGetName (the engine's $7E2C23 name-buffer analogue)
#include "menu_priv.h"
#include "menu_ram.h"
#include "battle_ram.h"

// ---- The shop: menu mode 2, screen $0C (disasm/notes/shop_screen.md) ----
// Opened by event op 0xC8 $80-$BF (C0/0D09: $71 = the shop number). Substates C2/D519 = { D52B build, D546 Buy/Sell,
// D58B buy list, D645 sell list, D690 sell qty, D618 buy qty, D6C3/D715/D778 the equip sub-mode }. The item data of
// C2/98B7 ($7700 flags, $7800 price, $7A00 equip mask) is read from the record it copies (C2/88AD).
static const uint8_t kShopClassLim[4]   = { 0x5A, 0x7B, 0x94, 0xBC };           // C2/88A8
static const uint8_t kShopClassStart[5] = { 0x00, 0x5A, 0x7B, 0x94, 0xBC };     // C2/88A7
// C2/894F / C2/DE1D: the sheet offset of an item's class (weapon/armor/helm/accessory). The ROM indexes it with the
// class byte $04CC, and class 4 (consumables and key items) reads one byte past the four-entry table -- the `08` that
// is C2/8953's PHP -- so a consumable is compared against sheet +8 (current MP, high byte).
static const uint8_t kShopSheetOff[5]   = { 0x29, 0x28, 0x27, 0x2A, 0x08 };
static int mShopClass(int id, int* idx) {                                        // C2/8881
  int c = 0;
  while (c < 4 && (id & 0xFF) >= kShopClassLim[c]) c++;                          // 28887 CMP / BCC
  if (idx) *idx = ((id & 0xFF) - kShopClassStart[c]) & 0xFF;                     // 28892 SBC $C288A7,X
  return c;
}
// C2/88AD: the record = $CC:( FF/CF0E[class] + index * FF/CF18[class] ). -1 without a ROM.
static long mShopItemRec(const uint8_t* rom, long romLen, int id) {
  if (!rom || romLen < 0x400000) return -1;
  int idx, c = mShopClass(id, &idx);
  long base = CtRomByte(rom, 0x400000L, (long)(0x3FCF0E + c * 2)) | (CtRomByte(rom, 0x400000L, (long)(0x3FCF0E + c * 2 + 1)) << 8);        // 288CA LDA $FFCF0E,X
  long stride = CtRomByte(rom, 0x400000L, (long)(0x3FCF18 + c));                                               // 288BD LDA $FFCF18,X
  return 0x0C0000L + ((base + idx * stride) & 0xFFFF);                           // 288CE ADC $4216
}
static int mShopRawPrice(const uint8_t* rom, long romLen, int id) {             // $7800[id*2] (C2/98DD)
  long a = mShopItemRec(rom, romLen, id);
  return a < 0 ? 0 : (CtRomByte(rom, 0x400000L, (long)(a + 1)) | (CtRomByte(rom, 0x400000L, (long)(a + 2)) << 8));
}
static int mShopFlags(const uint8_t* rom, long romLen, int id) {                // $7700[id] (C2/98C0 AND #1E)
  long a = mShopItemRec(rom, romLen, id);
  return a < 0 ? 0 : (CtRomByte(rom, 0x400000L, (long)(a)) & 0x1E);
}
static int mShopEqMask(const uint8_t* rom, long romLen, int id) {               // $7A00[id] (C2/98C9 +3)
  if ((id & 0xFF) >= 0xBC) return 0;                                             // C2/9906 STZ $7ABC + a 0x34-byte
  long a = mShopItemRec(rom, romLen, id);                                        //  MVN: ids BC..F1 equip no one
  return a < 0 ? 0 : CtRomByte(rom, 0x400000L, (long)(a + 3));                                                 //  (measured: Tonic, $1811 stays 0)
}
// C2/DB9F: price = ceil(P * M / 256) with M = word $7F:01CD (0x0100 in every game state), >= 1, and 65000 when
// the product reaches 2^24. `INC $3F` is a 16-bit INC, so ceil() of 0xFFFF.xx wraps to 0, and then becomes 1.
int CtMenuShopBuyPrice(const uint8_t* rom, long romLen, const uint8_t* glb, int id) {
  uint32_t p = (uint32_t)mShopRawPrice(rom, romLen, id);
  uint32_t m = glb ? (uint32_t)(glb[0x1CD] | (glb[0x1CE] << 8)) : 0x100u;       // C2/DBA2 LDA $7F01CD
  uint32_t q = p * m;                                                            // C2/FD58 -> $3E..$41
  if ((q >> 24) & 0xFF) return 65000;                                            // C2/DBC5 LDA $41 / BNE -> $FDE8
  uint32_t r = (q >> 8) & 0xFFFF;
  if (q & 0xFF) r = (r + 1) & 0xFFFF;                                            // C2/DBD0 INC $3F (16-bit)
  if (!r) r = 1;                                                                 // C2/DBDC BNE / INC A
  return (int)r;
}
int CtMenuShopSellPrice(const uint8_t* rom, long romLen, int id) {              // C2/DF51 LSR / ADC $51
  int p = mShopRawPrice(rom, romLen, id);                                        //   (the raw price: no $01CD)
  return ((p >> 1) + (p & 1)) & 0xFFFF;
}
static uint32_t mShopGold(const uint8_t* mem) {
  return (uint32_t)mem[BR_GOLD] | ((uint32_t)mem[BR_GOLD + 1] << 8) | ((uint32_t)mem[BR_GOLD + 2] << 16);
}
static void mShopGoldClamp(uint8_t* mem) {                                       // C2/FDDF: gold <= 9,999,999
  int hi = mem[BR_GOLD + 2], lo = mem[BR_GOLD] | (mem[BR_GOLD + 1] << 8);
  if (hi < 0x98) return;                                                         // 2FDED BCS / PLP
  if (hi == 0x98 && lo < 0x967F) return;                                         // 2FDF4 CMP #967F / BCC
  mem[BR_GOLD] = 0x7F; mem[BR_GOLD + 1] = 0x96; mem[BR_GOLD + 2] = 0x98;                    // 2FDF9
}
static void mShopGoldSub(uint8_t* mem, uint32_t t) {                             // C2/FDBB
  int lo = (mem[BR_GOLD] | (mem[BR_GOLD + 1] << 8)) - (int)(t & 0xFFFF);
  int borrow = lo < 0; lo &= 0xFFFF;
  int hi = mem[BR_GOLD + 2] - (int)((t >> 16) & 0xFF) - borrow;                     // 2FDCD SBC $1046
  mem[BR_GOLD] = (uint8_t)lo; mem[BR_GOLD + 1] = (uint8_t)(lo >> 8); mem[BR_GOLD + 2] = (uint8_t)hi;
  if (hi < 0) mem[BR_GOLD + 2] = 0x98;                                                // 2FDD3 BCS / LDA #98
  mShopGoldClamp(mem);
}
static void mShopGoldAdd(uint8_t* mem, uint32_t t) {                             // C2/FD97
  int lo = (mem[BR_GOLD] | (mem[BR_GOLD + 1] << 8)) + (int)(t & 0xFFFF);
  int carry = lo > 0xFFFF; lo &= 0xFFFF;
  int hi = mem[BR_GOLD + 2] + (int)((t >> 16) & 0xFF) + carry;                      // 2FDA9 ADC $1046
  mem[BR_GOLD] = (uint8_t)lo; mem[BR_GOLD + 1] = (uint8_t)(lo >> 8); mem[BR_GOLD + 2] = (uint8_t)hi;
  if (hi > 0xFF) mem[BR_GOLD + 2] = 0x98;                                             // 2FDAF BCC / LDA #98
  mShopGoldClamp(mem);
}
static void mShopSfx(CtMenuShopOut* o, int id) { if (o && o->nSfx < 4) o->sfx[o->nSfx++] = (uint8_t)id; }

// ---- The text buffers (CtMenuShop.b1 / b3) and what reaches VRAM ------------------------------------------------
// The ROM writes BG1 into $7E:2E00 and BG3 into $7E:4E00 and shows a write only after a C2/8385 record queued its rows;
// the NMI (C2/85D6) runs the queue. Records (C2:xxxx = VRAM word, source, size): FBCE $5800 <- $2E00 $0C00 (rows 0-47),
// FBE3 $5840 <- $2E80 $0640 (rows 2-26), FBF1 $5B00 <- $3400 $0600 (rows 24-47), FC1B $6800 <- $4E00 $0680 (BG3 0-25).
enum { SHOP_UP_FBE3 = 1, SHOP_UP_FBF1 = 2, SHOP_UP_FC1B = 4, SHOP_UP_FBCE = 8 };
static void mShopB1(CtMenuShop* s, int row, int col, int word) {
  if (row >= 0 && row < CT_SHOP_BG1_ROWS && col >= 0 && col < 32) s->b1[row][col] = (uint16_t)word;
}
static void mShopB1Attr(CtMenuShop* s, int row, int col, int attr) {           // the attr byte alone (STA $0001,X)
  if (row >= 0 && row < CT_SHOP_BG1_ROWS && col >= 0 && col < 32)
    s->b1[row][col] = (uint16_t)((s->b1[row][col] & 0x00FF) | ((attr & 0xFF) << 8));
}
static void mShopNmi(CtMenuShop* s) {
  if (s->upQ & SHOP_UP_FBCE) memcpy(s->v1, s->b1, sizeof s->v1);
  if (s->upQ & SHOP_UP_FBE3) memcpy(s->v1[2], s->b1[2], 25 * sizeof s->v1[0]);
  if (s->upQ & (SHOP_UP_FBCE | SHOP_UP_FBE3)) {         // the list rows (5-20) go up with them: C2/DD02 redraws them in
    s->shownBuyScroll = s->buyScroll;                    //   the buffer on a page and C2/D7E7 yields; the upload is the
    s->shownSellScroll = s->sellScroll;                  //   next frame's C2/D7F1
  }
  if (s->upQ & SHOP_UP_FBF1) memcpy(s->v1[24], s->b1[24], 24 * sizeof s->v1[0]);
  if (s->upQ & SHOP_UP_FC1B) memcpy(s->v3, s->b3, sizeof s->v3);
  s->upQ = 0;
}
// C2/E058 -> C2/EC93: `n` cells of rows 24/25 from roster member `k`'s column ($3404 + 8k): attr = (attr & 0x0F) | hi;
// hi 0x10 dims a member (palette | 4, priority off), hi 0 keeps the palette's low bits and clears the priority.
static void mShopMask(CtMenuShop* s, int k, int n, int hi) {
  for (int r = 24; r <= 25; r++)
    for (int i = 0; i < n; i++) {
      int col = 2 + 4 * k + i;
      if (col < 32) mShopB1Attr(s, r, col, ((s->b1[r][col] >> 8) & 0x0F) | hi);
    }
}
// C2/DE21 + C2/DE56: the panel cells of roster member `k`. The "E" over it (tile 38, the tile byte alone) when
// $1056[$71] is set, then per row the attr 21 equal / 3D lower / 29 higher on both cells, the tens cell 0x6E + v/10 and
// the second cell v%100 (v >= 10) or 0x64 + v; attr bit 0 makes both tile numbers 0x100 higher. $4204/$4205 keep the
// dividend between the two divides, so v%100 is the remainder of the same v.
static void mShopPanel(CtMenuShop* s, int k, int eqFlag, int newAtk, int oldAtk, int newDef, int oldDef) {
  int col = 2 + 4 * k;
  if (eqFlag) mShopB1(s, 2, col, (s->b1[2][col] & 0xFF00) | 0x38);             // 2DE2D STA $2E84,Y
  for (int rr = 0; rr < 2; rr++) {
    int nv = (rr ? newDef : newAtk) & 0xFF, ov = (rr ? oldDef : oldAtk) & 0xFF;
    int attr = (nv == ov) ? 0x21 : (nv < ov) ? 0x3D : 0x29;                       // 2DE62..2DE6E
    int q = nv / 10;                                                             // $4214
    mShopB1(s, 24 + rr, col + 1, (attr << 8) | ((0x6E + q) & 0xFF));             // 2DE85 STA $3406,Y
    mShopB1(s, 24 + rr, col + 2, (attr << 8) | ((q >= 1 ? nv % 100 : 0x64 + nv) & 0xFF));   // 2DE94 STA $3408,Y
  }
}
// FF/F628: a member's sprite palette, colours 1-12 copied from bank $E4 ($02 high byte 0) or halved per channel
// ((c >> 1) & 0x3DEF, $02 high byte != 0). The port's sprite art carries the palette applied; sprDim selects the halving.
static void mShopSprPal(CtMenuShop* s, int charId, int dim) { s->sprDim[charId & 7] = (uint8_t)(dim ? 1 : 0); }
// C2/F2F3: the description line of item `id`, redrawn only when the id differs from the last one ($0D77) or a redraw is
// forced ($0D78 bit 7). C2/FA49 clears the line and starts the string task (task slot 8, C2/FA9F): its C2/0009 step runs
// later in the same frame and once per frame after, one decoded character each (a dictionary code costs one frame per
// character it expands to), and it ends on the step that reads the terminator ($0215 = 0).
static void mShopDesc(CtMenuShop* s, int id) {
  if (!(s->descForce & 0x80) && id == s->descCur) return;                        // 2F2F8 BIT $0D78 / CMP $0D77
  s->descCur = id; s->descForce = 0;                                             // STA $0D77 / STZ $0D78
  s->descN = 0; s->descRun = 1;                                                  // JSR C2/FA49
}
static void mShopDescTick(CtMenuShop* s) {
  if (!s->descRun) return;
  char d[48]; int n = mItemDesc(s->descCur, d, sizeof d) ? (int)strlen(d) : 0;
  if (s->descN < n) s->descN++;                                                  // one C2/0009 step
  else s->descRun = 0;                                                           // the terminator: $0215 = 0
}
// C2/F5A7's second loop: for charId 0..6, colours 13-15 of OBJ palette charId+1 = three words at $D1:(4B00 +
// 6 * CD6CEC[weapon]) through C2/F5ED, the weapon being the sheet's +0x29 at that moment.
static void mShopWeaponPal(CtMenuShop* s, const uint8_t* mem, const uint8_t* rom, long romLen) {
  for (int c = 0; c < 7; c++) {
    int wpn = mem[BR_CHAR_SHEET + c * 0x50 + 0x29];
    long a = (rom && romLen > 0x0D6CEC + 0x100) ? 0x110000L + 0x4B00 + 6L * CtRomByte(rom, 0x400000L, (long)(0x0D6CEC + wpn)) : -1;   // $D1:xxxx
    for (int k = 0; k < 3; k++) s->wpnPal[c][k] = (a > 0 && a + 2 * k + 1 < romLen) ? (uint16_t)(CtRomByte(rom, 0x400000L, (long)(a + 2 * k)) | (CtRomByte(rom, 0x400000L, (long)(a + 2 * k + 1)) << 8)) : 0;
  }
  s->wpnOn = 1;
}
// C2/E072: the party members 0..$85-1 (`nParty`): the panel cells masked with `hi` and the palette dimmed, except the
// member $71 (`keep`), which gets hi 0 and its own palette.
static void mShopDimParty(CtMenuShop* s, int keep, int hi) {
  for (int k = 0; k < s->nParty && k < s->nRoster; k++) {
    int h = (k == keep) ? 0 : hi;                                                // 2E07F CMP $71 / STZ $03
    mShopMask(s, k, 4, h);                                                       // JSR C2/E058
    mShopSprPal(s, s->roster[k], h);                                             // JSL FF/F628
  }
}

// C2/DCDA: the Owned count of every listed id. A hit whose count is 0 continues the scan, but with A now holding that
// 0, so it goes on matching empty slots instead of the id.
static void mShopOwned(CtMenuShop* s, const uint8_t* mem) {
  for (int y = 0; y < 32 && s->list[y]; y++) {                                   // 2DCE0 LDA $1000,Y / BEQ
    int a = s->list[y], x = 0;
    for (;;) {
      int hit = 0;
      for (;;) {                                                                 // 2DCE7 CMP $2400,X / BEQ
        if (mem[BR_INVENTORY_ID + x] == a) { hit = 1; break; }
        x = (x + 1) & 0xFF; if (!x) break;                                       // 2DCEC INX / BNE
      }
      if (!hit) { s->owned[y] = 0; break; }                                      // 2DCEF LDA #00 / STA
      int c = mem[BR_INVENTORY_COUNT + x];                                                   // 2DCF6 LDA $2500,X
      if (c) { s->owned[y] = (uint8_t)c; break; }                                // 2DCFB STA $1020,Y
      a = 0;                                                                     // 2DCF9 BEQ ->2DCEC, A = 0
      x = (x + 1) & 0xFF; if (!x) { s->owned[y] = 0; break; }
    }
  }
}
// C2/8900: # Equipped, every roster member (up to 7) whose sheet byte at the class offset is the item.
static void mShopEquipped(CtMenuShop* s, const uint8_t* mem) {
  int off = kShopSheetOff[s->cls];                                               // 28906 LDA $C2894F,X
  s->equipped = 0;                                                               // 2890E STZ $0D82
  for (int k = 0; k < 7; k++) {                                                  // 28948 CPX #0007
    if (k >= s->nRoster) break;                                                  // 28925 BMI (the FF end)
    s->eqBy[k] = 0;                                                              // 2892B STZ $1056,X
    int c = s->roster[k] & 7;
    if (mem[BR_CHAR_SHEET + c * 0x50 + off] == (uint8_t)s->curId) { s->eqBy[k] = 1; s->equipped++; }
  }
}
// C2/DD7C: the Owned/Equipped box and the party panel for the item $04C9. Per roster member: the current Attack/Defense
// ($9ACD/$9ACE -> $9B23/$9B24), anim 0; if the item is equippable by that member (C2/93A8: $7A00[id] &
// FF/F9BB[charId]) anim 0x0B, the item placed at the class offset of a copy of the sheet and C2/916E recomputes the
// pair.
static void mShopBox(CtMenuShop* s, const uint8_t* mem, const uint8_t* rom, long romLen) {
  for (int c = 2; c < 30; c++) mShopB1(s, 2, c, 0x2000);                         // 2DD7F $2E84..$2EBB = 2000
  s->boxOwned = s->curMax1 & 0xFF;                                               // what 2DDC1 prints ($04CA now)
  s->cls = mShopClass(s->curId, NULL);                                           // 2DDA3 JSR C2/8881
  mShopEquipped(s, mem);                                                         // 2DDA6 JSR C2/8900
  int off = kShopSheetOff[s->cls];                                               // 2DDB0 LDA $C2DE1D,X
  int mask = mShopEqMask(rom, romLen, s->curId);
  for (int k = 0; k < s->nRoster; k++) {                                         // 2DDDA LDA $104D,X / BMI
    int c = s->roster[k] & 7;
    const uint8_t* sh = mem + 0x2600 + c * 0x50;                                 // 2DDDF JSR C2/8816
    s->atkOld[k] = s->atkNew[k] = sh[0x3D];                                      // 2DDE2 LDX $9ACD / STX $9B23
    s->defOld[k] = s->defNew[k] = sh[0x3E];
    s->anim[c] = 0;                                                              // 2DDEE STA $1811,Y
    if (mask & (0x80 >> c)) {                                                    // 2DDF4 JSR C2/93A8
      uint8_t tmp[0x50]; memcpy(tmp, sh, sizeof tmp);
      s->anim[c] = 0x0B;                                                         // 2DDFB LDA #0B
      tmp[off] = (uint8_t)s->curId;                                              // 2DE05 STA $9A90,X
      uint8_t d[11]; CtMenuRecalcDerived(tmp, d);                                // 2DE08 JSR C2/916E
      s->atkNew[k] = d[7]; s->defNew[k] = d[8];
    }
    CtMenuSprRequest(c, s->anim[c]);
    mShopPanel(s, k, s->eqBy[k], s->atkNew[k], s->atkOld[k], s->defNew[k], s->defOld[k]);   // 2DE0D JSR C2/DE21
  }
}
// C2/DD40 via C2/EA81: the page params of the list on screen: 8 rows, the last live cell, the scroll range.
static void mShopPageFrom(CtMenuShop* s, int n, int first) {                    // C2/EA81, $00 = 8 rows
  int m = n < 8 ? n : 8;                                                         // 2EA93 BCS / STY $00: min(n, 8)
  s->firstCell = first;                                                          // $0DDB
  s->lastCell = (first + (m ? m - 1 : 0)) & 0xFF;                                // 2EA9B BEQ / DEC A / ADC $0DDB
  s->scrollMax = n > 8 ? n - 8 : 0;                                              // $0DDA (= $57)
}
static void mShopPage(CtMenuShop* s, int n) { mShopPageFrom(s, n, 0); }          // C2/DD40: STZ $0DDB
// C2/DF10-DF2C, C2/DECC's tail: C2/DD40's window over the sell list, the cursor and the scroll clamped into it, and
// $0DD9 = $0D95 = $1043 (the scrollbar's place).
static void mShopSellWindow(CtMenuShop* s, uint8_t* mem) {
  mem[MR_LIST_FIRST_CELL] = 0; CtMenuListWindow(mem, 8, s->nSell, 0x5400);                 // 2DF10 JSR C2/DD40
  if (s->cell > s->lastCell) s->cell = s->lastCell;                              // 2DF13 $0DDC / CMP $54
  if (s->sellScroll > s->scrollMax) s->sellScroll = s->scrollMax;               // 2DF1C $57 / CMP $1043
  mem[MR_LIST_PAGE_SCROLL] = mem[MR_SCROLLBAR_POS] = (uint8_t)s->sellScroll;                          // 2DF26
}
// C2/DECC: the sell list. The bag in slot order, skipping id 0, ids >= $F2 and every id whose $7700 has bit 2
// (accessories, key items and a few others). $5700,Y is stored before the skip test, as the ROM does.
static void mShopSellList(CtMenuShop* s, const uint8_t* mem, const uint8_t* rom, long romLen) {
  memset(s->sellId, 0, 6);
  int y = 0;
  for (int x = 0; x < 256; x++) {
    s->sellCnt[y] = mem[BR_INVENTORY_COUNT + x];
    int id = mem[BR_INVENTORY_ID + x];
    if (!id || id >= 0xF2 || (mShopFlags(rom, romLen, id) & 0x04)) continue;
    s->sellId[y++] = (uint8_t)id;
  }
  s->nSell = y; s->sellId[y] = 0;
}

static void mShopNavLoad(CtMenuShop* s, const uint8_t* rom, long romLen, long rec);   // (below, with the graph step)
void CtMenuShopOpen(CtMenuShop* s, const uint8_t* mem, const uint8_t* glb, const uint8_t* rom, long romLen, int shopNo) {
  if (!s) return;
  memset(s, 0, sizeof *s);
  s->shopNo = shopNo & 0x3F;
  s->sub = 1;                                                                    // D541 INC $68 (after the build)
  s->cell = 8;                                                                   // C2/DAD1 $54 = 8 (Buy)
  s->prevCell = 8;
  s->hiIdx = 0xFF;
  // C2/DBE8: the roster = the non-negative entries of $0D5F, which C2/816A packs from $2980..$2988.
  int nActive = 0;                                                               // C2/816A: $73 counts $2980..$2982
  for (int x = 0; x < 9 && mem; x++) {
    int e = mem[BR_PARTY_CHAR_ID + x];
    if (!(e & 0x80)) { s->roster[s->nRoster++] = (uint8_t)e; if (x < 3) nActive++; }
  }
  s->roster[s->nRoster] = 0xFF;
  // FF/F813: $85 = $73, or $75 (every member) once $7F0000 >= $49 and $7F00BA bit0 is clear.
  s->nParty = (glb && glb[0x0000] >= 0x49 && !(glb[0x00BA] & 1)) ? s->nRoster : nActive;
  // $FF:C213's `0E` copy puts the graph $FF:B63D in $9380; C2/DBE8 wraps the party row at $85 (cell 12's Left =
  // the last member, the last member's Right = cell 12); C2/DACA backs the first 0x48 bytes up at $9990.
  mShopNavLoad(s, rom, romLen, 0x3FB63DL);
  if (s->nParty >= 1) {
    s->nav[12][4] = (uint8_t)(s->nParty - 1 + 0x0C);                             // 2DC0C STA $93CC
    if (s->nParty - 1 + 12 < 19) s->nav[12 + s->nParty - 1][5] = 0x0C;          // 2DC19 STA $93CD,X
  }
  memcpy(s->navBak, s->nav, sizeof s->navBak);                                   // MVN $9380 -> $9990, 0x48 bytes
  s->partyCell = 0x0C;                                                           // C2/DACA: $79 = 0C
  // C2/DC1E: per member, row 24 = the weapon icon (sheet +0 | 20, attr 20), row 25 = the shield (tile byte 2E).
  for (int k = 0; k < s->nRoster && k < 7; k++) {
    mShopB1(s, 24, 2 + 4 * k, 0x2000 | (0x20 | (s->roster[k] & 7)));
    mShopB1(s, 25, 2 + 4 * k, 0x002E);
  }
  // C2/DAF5: the list = 32 bytes from $CC:[$CC:2C6D + 2*shop] to $7E:1000; C2/DCBE counts to the first 0.
  if (rom && romLen >= 0x400000) {
    long t = 0x0C2C6DL + s->shopNo * 2;
    long a = 0x0C0000L + (CtRomByte(rom, 0x400000L, (long)(t)) | (CtRomByte(rom, 0x400000L, (long)(t + 1)) << 8));
    for (int k = 0; k < 32; k++) s->list[k] = CtRomByte(rom, 0x400000L, (long)(a + k));
  }
  while (s->nList < 32 && s->list[s->nList]) s->nList++;
  for (int k = s->nList; k < 32; k++) s->list[k] = 0;                            // C2/DCBE zeroes the tail
  for (int k = 0; k < s->nList; k++)                                           // C2/DB9F: $6E00[id*2], only
    s->price[s->list[k]] = (uint16_t)CtMenuShopBuyPrice(rom, romLen, glb, s->list[k]);   //  for the listed ids
  s->curId = 0;                                                                  // C2/DB33 STZ $04C9
  if (mem) mShopBox(s, mem, rom, romLen);                                        //  JSR C2/DD7C
  s->curMax1 = 0;                                                                // STZ $04CA
  s->arrowRun = 1;                                                               // C2/8A98's task, $E0 = 2
  s->arrowOn = 0; s->arrowCtr = 0;                                               // $0DA0 = $0DA3 = 0
  s->d0b = 0xFF;                                                                 // on the open: $0D0A/$0D0B = FFFF
  s->upQ |= SHOP_UP_FBCE;                                                        // C2/DB7F LDX #FBCE / JSR C2/8385
  mShopNmi(s);
}

// C2/8B69: the blink, run by the down-arrow task while $E0 != 0: 8 frames per phase, drawn when $0DA0 bit 0 = 0.
static void mShopArrowTick(CtMenuShop* s) {
  if (!s->arrowRun) return;
  s->arrowCtr = (s->arrowCtr & 7) - 1;                                           // TRB $0DA3 (F8) / DEC
  if (s->arrowCtr < 0) { s->arrowCtr = 0xFF; s->arrowOn ^= 1; }                  // BPL / EOR #01
  // arrowOn holds $0DA0 bit 0: 1 = hidden (the task skips its OAM write on BCS)
}
// C2/E9E2 (inside C2/E984): $81 = $54, then one step over the node graph $9380 (s->nav, 6 bytes a cell: x, y, up, dn,
// lf, rt) by the lowest set bit of the new presses; $54 = the byte & 0x7F, bit 7 = an edge ($5A bit 7). Graphs: the
// shop's $FF:B63E, the equip sub-mode's $FF:B6B1. Returns 1 on an edge. shop_screen.md.
static int mShopGraphStep(CtMenuShop* s, const CtMenuShopIn* in) {
  s->prevCell = s->cell;                                                         // 2E9E7 STA $81
  int b = in->right ? 5 : in->left ? 4 : in->down ? 3 : in->up ? 2 : -1;        // 2E9F4 LSR / BCS: the lowest bit
  if (b < 0 || s->cell < 0 || s->cell >= 19) return 0;
  int v = s->nav[s->cell][b];                                                    // 2EA36.. LDA $9382+b,Y
  s->cell = v & 0x7F;                                                            // 2EA48 STA $54 / TRB $54
  return (v & 0x80) ? 1 : 0;                                                     // 2EA4C TSB $5A
}
// $FF:B63D / $FF:B6B0, a node-graph record: a byte count, then the cells (C2/ED31's `0E` copy, C2/F364: `DEC A / MVN`
// = that many bytes over $9380: 0x72 = 19 cells, 0x48 = 12 cells, the rest of $9380 untouched).
static void mShopNavLoad(CtMenuShop* s, const uint8_t* rom, long romLen, long rec) {
  if (!rom || romLen <= rec + 1) return;
  int n = CtRomByte(rom, 0x400000L, (long)(rec));
  for (int i = 0; i < n && i < (int)sizeof s->nav; i++) ((uint8_t*)s->nav)[i] = CtRomByte(rom, 0x400000L, (long)(rec + 1 + i));
}
// C2/EA53 on a list: with no scroll range an edge wraps (Down -> $0DDB, Up -> $0DDC) and a cell past the last item
// returns to $0DDB; with a scroll range the edge is reported (the caller scrolls by one row).
static int mShopListWrap(CtMenuShop* s, const CtMenuShopIn* in, int edge) {
  if (!s->scrollMax) {                                                           // 2EA53 LDA $57 / BEQ
    if (edge) s->cell = in->down ? s->firstCell : s->lastCell;                   // 2EA6A AND #04
    if (s->lastCell < s->cell) s->cell = s->firstCell;                           // 2EA78 CMP / BCC -> $0DDB
    return 0;
  }
  return edge;                                                                   // 2EA61 LDA $5A / BPL
}
// C2/93BF: L = one page on, R = one page back; a page that cannot move puts the cursor on the end cell.
static int mShopPageKey(CtMenuShop* s, const CtMenuShopIn* in, int* scroll) {
  if (!in->l && !in->r) return 0;
  int a;
  if (in->r) {                                                                   // bit1 (R)
    a = (*scroll - 8) & 0xFF;                                                    // 293D1 SBC $0DD8
    if (!(a < s->scrollMax)) { s->cell = s->firstCell; a = 0; }                  // 293D9 $54 = $0DDB
  } else {                                                                       // bit0 (L)
    a = *scroll + 8;                                                             // 293E6 ADC $0DD8
    if (a > 0xFF || !(a < s->scrollMax)) { s->cell = s->lastCell; a = s->scrollMax; }   // 293F0 $54 = $0DDC
  }
  if (a == *scroll) return 0;                                                    // 293F8 CMP / BEQ
  *scroll = a; s->prevCell = 0xFF;                                               // 293FD .. $81 = FF
  return 1;
}
// C2/D7F1 / C2/D8D4: the row under the cursor becomes $04C9/$04CA; a new row re-runs C2/DD7C; a moved cursor blips.
static void mShopRowUpdate(CtMenuShop* s, const uint8_t* mem, const uint8_t* rom, long romLen, CtMenuShopOut* o, int sell) {
  int x = (s->cell + (sell ? s->sellScroll : s->buyScroll)) & 0xFF;
  if (sell) { s->sellRow = s->cell; s->curMax1 = s->sellCnt[x]; s->curId = s->sellId[x]; }
  else      { s->buyRow  = s->cell; s->curMax1 = x < 32 ? s->owned[x] : 0; s->curId = x < 32 ? s->list[x] : 0; }
  mShopDesc(s, s->curId);                                                        // 2D80D / 2D8F0 JSR C2/F2F3
  if (x != s->hiIdx) { s->hiIdx = x; mShopBox(s, mem, rom, romLen); }           // 2D813 CMP $83 / BEQ
  if (s->cell != s->prevCell) mShopSfx(o, 0x00);                                 // 2D81E CMP $81 / JSR C2/EAC2
  s->upQ |= SHOP_UP_FBE3;                                                        // 2D825 / 2D908 C2:FBE3
}
// C2/D82B / C2/D90E: a scroll by one row past an edge, when there is a row beyond it.
static void mShopEdgeScroll(CtMenuShop* s, const CtMenuShopIn* in, CtMenuShopOut* o, int sell) {
  int n = sell ? s->nSell : s->nList;
  int* sc = sell ? &s->sellScroll : &s->buyScroll;
  int lim = (n - 2) & 0xFF;
  if (((s->cell + *sc - 1) & 0xFF) >= lim) return;                              // 2D83A CMP $00 / BCS
  if (in->down) (*sc)++; else (*sc)--;                                           // 2D852 $5A & 04
  s->sbPos = *sc;                                                                // 2D863 / 2D946 STA $0D95
  mShopSfx(o, 0x00);                                                             // 2D878 JSR C2/EAC2
}
// C2/DA01: the quantity picker (table C2/DA35 = Right, Left, Down, Up). bound = $04CA = max + 1.
static void mShopPicker(CtMenuShop* s, const CtMenuShopIn* in, CtMenuShopOut* o) {
  int q0 = s->qty, q = s->qty, b = s->curMax1;
  if (in->right)     { if (q + 1 < b) q = q + 1; }                               // DA3D
  else if (in->left) { if (q - 1 != 0 && q - 1 < b) q = q - 1; }                 // DA50
  else if (in->down) { int t = (q - 10) & 0xFF; q = (t >= 1 && t < b) ? t : 1; } // DA83
  else if (in->up)   { q = (q + 10 < b) ? q + 10 : b - 1; }                      // DA64
  else return;
  s->total = (s->total + (uint32_t)((q - q0) * s->unit)) & 0xFFFFFF;            // C2/FD68: the running sum
  s->qty = q;
  if (q != q0) mShopSfx(o, 0x00);                                                // C2/DA1E: $04CB != $83
}

// ---- The equip sub-mode (substates 6-8) ----
// The string writer C2/EF65 -> C2/EF97 into the BG1 buffer: glyph + the attr byte $7E; an FF glyph (a blank) also goes
// to the cell above while $88 bit 7 is clear. $7E is 0 on every path here (A59A's $7D = 2000 is undone by its own STZ
// $7D), so these rows carry attr 0 and the palette code 06 sets.
static void mShopGlyph(CtMenuShop* s, int* pos, int c, int attr, int flag88) {
  int row = *pos / 32, col = *pos % 32;
  if (!(flag88 & 0x80) && c == 0xFF) mShopB1(s, row - 1, col, (attr << 8) | 0xFF);   // 2EFA5 STA $7DFFC0,X
  mShopB1(s, row, col, (attr << 8) | (c & 0xFF));                                // 2EFB0 STA $7E0000,X
  (*pos)++;
}
// C2/F114 -> C2/F1DA -> C2/F20B (a digit's cell): `digits` decimal digits of v (tile D4 + d), leading zeros FF, the last digit always printed.
static void mShopDigits(CtMenuShop* s, int* pos, unsigned v, int digits, int attr) {
  int d[8];
  for (int i = digits - 1; i >= 0; i--) { d[i] = (int)(v % 10); v /= 10; }
  int lead = 1;
  for (int i = 0; i < digits; i++) {
    if (d[i] || i == digits - 1) lead = 0;
    mShopB1(s, *pos / 32, *pos % 32, (attr << 8) | (lead ? 0xFF : 0xD4 + d[i]));
    (*pos)++;
  }
}
// The RAM a shop string reads: $0D4D.. (C2/E18A's compares) and the sheet copy $9A90.., else the $7E page.
static int mShopRam(const CtMenuShop* s, const uint8_t* mem, int addr) {
  if (addr >= 0x0D4D && addr < 0x0D4D + 7) return s->cmp7[addr - 0x0D4D];
  if (addr >= 0x9A90 && addr < 0x9A90 + 0x50) return s->copy[addr - 0x9A90];
  return mem ? mem[addr & 0xFFFF] : 0;
}
// C2/ED31's `06` string command -> C2/EF48 -> C2/EF7E: string `id` of $FF:C457 at (x, y) from the base $61, the codes
// the equip sub-mode's two strings use: 00 end, 01 next line ($65 += 0x80, or 0x40 once $88 bit7 is set), 02 goto
// ($61 + word), 06 palette from RAM (attr bits 2-4 = byte & 1C), 08 n blanks, 09 $88 = byte, 0A attr = byte, 0C a stat
// [cap index, addr16] in 2 digits, or tile 2F twice at its FF/CF33 cap.
static void mShopStr(CtMenuShop* s, const uint8_t* mem, const uint8_t* rom, long romLen, int id, int base, int x, int y) {
  if (!rom || romLen < 0x400000) return;
  long t = 0x3FC457L + id * 2;
  long a = 0x3F0000L + (CtRomByte(rom, 0x400000L, (long)(t)) | (CtRomByte(rom, 0x400000L, (long)(t + 1)) << 8));
  int pos = base + y * 32 + x, line = pos, attr = 0, f88 = 0;                     // C2/ED90; $7E = 0 (see mShopGlyph)
  for (int guard = 0; guard < 256 && a < romLen; guard++) {
    int c = CtRomByte(rom, 0x400000L, (long)(a++));
    if (c == 0x00) return;
    if (c >= 0x10) { mShopGlyph(s, &pos, c, attr, f88); continue; }
    switch (c) {
      case 0x01: line += (f88 & 0x80) ? 32 : 64; pos = line; break;             // 2EFF4 (words: 0x40 / 0x80 bytes)
      case 0x02: line = pos = base + (CtRomByte(rom, 0x400000L, (long)(a)) | (CtRomByte(rom, 0x400000L, (long)(a + 1)) << 8)) / 2; a += 2; break;
      case 0x06: attr = (attr & ~0x1C) | (mShopRam(s, mem, CtRomByte(rom, 0x400000L, (long)(a)) | (CtRomByte(rom, 0x400000L, (long)(a + 1)) << 8)) & 0x1C); a += 2; break;
      case 0x08: { int n = CtRomByte(rom, 0x400000L, (long)(a++)); while (n--) mShopGlyph(s, &pos, 0xFF, attr, f88); } break;
      case 0x09: f88 = CtRomByte(rom, 0x400000L, (long)(a++)); break;
      case 0x0A: attr = CtRomByte(rom, 0x400000L, (long)(a++)); break;
      case 0x0C: {                                                               // C2/F0D1
        int ci = CtRomByte(rom, 0x400000L, (long)(a)), ad = CtRomByte(rom, 0x400000L, (long)(a + 1)) | (CtRomByte(rom, 0x400000L, (long)(a + 2)) << 8); a += 3;
        int v = mShopRam(s, mem, ad);
        if (v >= CtRomByte(rom, 0x400000L, (long)(0x3FCF33L + ci))) {                                          // 2F0E9 CMP $FFCF33,X / BCS
          mShopB1(s, pos / 32, pos % 32, (attr << 8) | 0x2F); pos++;
          mShopB1(s, pos / 32, pos % 32, (attr << 8) | 0x2F); pos++;
        } else mShopDigits(s, &pos, (unsigned)v, 2, attr);                       // F114 fmt 11
      } break;
      default: return;                                                           // (codes these strings never use)
    }
  }
}
#define SHOP_EQ_BASE ((0x33C2 - 0x2E00) / 2)                                     // C2:C309/C318 `08 C2 33`
// C2/A6F0 X=3664: the member's four gear bytes from the copy (weapon +29, helm +27, armor +28, accessory +2A), each
// an 11-byte name record (the type icon first, C2/F2DC) at rows 33/35/37/39 from column 18.
static void mShopGearRows(CtMenuShop* s, const uint8_t* rom, long romLen) {
  static const uint8_t kGear[4] = { 0x29, 0x27, 0x28, 0x2A };
  for (int i = 0; i < 4; i++) {
    int pos = (0x3664 - 0x2E00) / 2 + i * 64;
    long rec = 0x0C0B5EL + 11L * s->copy[kGear[i]];
    for (int k = 0; k < 11; k++) mShopGlyph(s, &pos, (rom && rec + k < romLen) ? CtRomByte(rom, 0x400000L, (long)(rec + k)) : 0xFF, 0, 0x0B);
  }
}
// C2/A3ED X=3624: rows 32+2i / 33+2i, eleven cells from column 18; attr 00 on the gear row $0077, 1C on the others.
static void mShopGearHi(CtMenuShop* s) {
  for (int i = 0; i < 4; i++)
    for (int r = 0; r < 2; r++)
      for (int k = 0; k < 11; k++) mShopB1Attr(s, 32 + 2 * i + r, 18 + k, i == s->slot ? 0x00 : 0x1C);
}
// C2/8820 -> C2/8839: the sheet of $0D5F[$71] into $9A90.
static void mShopCopyLoad(CtMenuShop* s, const uint8_t* mem) {
  memcpy(s->copy, mem + 0x2600 + (size_t)(s->roster[s->member] & 7) * 0x50, 0x50);
}
// C2/A569: eight list rows into the BG3 buffer at $4FC6 + 0x80r (row 7 + 2r, column 3), from $0F00[$0FC8]; a 0 id ends
// the list (the rest read the same 0). C2/A59A: attr $7E = 20, the name's 10 characters after its icon, or 10 FFs.
static void mShopEqRows(CtMenuShop* s, const uint8_t* rom, long romLen) {
  int y = s->eqScroll;
  for (int r = 0; r < 8; r++) {
    int id = (y < 0xF3) ? s->eqCand[y] : 0;
    if (id) y++;                                                                 // 2A583 BEQ / INY
    int row = 7 + 2 * r;
    for (int k = 0; k < 10; k++) {
      int c = id ? ((rom && 0x0C0B5EL + 11L * id + 1 + k < romLen) ? CtRomByte(rom, 0x400000L, (long)(0x0C0B5EL + 11L * id + 1 + k)) : 0xFF) : 0xFF;
      if (c == 0xFF) s->b3[row - 1][3 + k] = 0x20FF;                            // EF97's FF: the cell above too
      s->b3[row][3 + k] = (uint16_t)(0x2000 | c);
    }
  }
}
// C2/A463 (via C2/E0F1): the candidates for gear row $0077 (C2/8953), $0FC8 = 0, $0D26 = C2/A4AB[$0077], the page from
// cell 4, the rows (C2/A569) and C2:FC1B.
static void mShopEqList(CtMenuShop* s, uint8_t* mem, const uint8_t* rom, long romLen) {
  static const uint8_t kSheetOff[4] = { 0x29, 0x27, 0x28, 0x2A };             // C2/A4AB
  s->slot = s->cell & 3;                                                         // C2/E150: $0077 = $54
  mShopGearHi(s);                                                                //   JSR C2/A3ED
  s->eqCount = CtMenuEquipCandidates(mem, s->slot, s->roster[s->member] & 7, s->eqCand, s->eqCnt);
  s->eqScroll = 0;                                                               // 2A478 STZ $0FC8
  s->sheetOff = kSheetOff[s->slot];                                              // 2A485 STA $0D26
  mShopPageFrom(s, s->eqCount, 4);                                               // $0DDB = 4 / C2/EA81
  if (mem) {                                                                     // 2E0F7 LDA #2A68 / STA $0D92, then
    mem[MR_SCROLLBAR_X] = 0x68; mem[MR_SCROLLBAR_Y_BASE] = 0x2A;                                      //   C2/A463's window: $0FC8 = 0,
    mem[MR_EQUIP_LIST_SCROLL] = 0; mem[MR_LIST_FIRST_CELL] = 4;                                            //   first cell 4, 1500 over the
    CtMenuListWindow(mem, 8, s->eqCount, 0x1500);                                //   count - 8, $0D94 x 4 (quarter
    mem[MR_SCROLLBAR_MAX] = (uint8_t)(mem[MR_SCROLLBAR_MAX] * 4); mem[MR_SCROLLBAR_POS] = 0;                   //   rows), $0D95 = 0, the task
    s->sbTask = 1; mem[MR_SCROLLBAR_HIDE] = 0;                                              //   (C2/8B93)
  }
  mShopEqRows(s, rom, romLen);
  s->upQ |= SHOP_UP_FC1B | SHOP_UP_FBF1;                                         // C2:FC1B in A463, C2:FBF1 in E0F1
}
// C2/E18A: C2/916E on the copy (the Third Eye doubles Evade), the seven stat rows compared through C2/E1DC =
// 36 38 3B 39 37 3A 3C (00 equal / 08 higher / 1C lower, the new value written into the copy), the member's panel cells
// (C2/DE21: Attack/Defense new vs the copy's +3D/+3E), the stat numbers (C2:C318 = string $05) and the description.
static void mShopCompare(CtMenuShop* s, const uint8_t* mem, const uint8_t* rom, long romLen) {
  static const uint8_t kRow[7] = { 0x36, 0x38, 0x3B, 0x39, 0x37, 0x3A, 0x3C };
  uint8_t d[11]; CtMenuRecalcDerived(s->copy, d);
  for (int i = 0; i < 7; i++) {
    int old = s->copy[kRow[i]], nw = d[kRow[i] - 0x36];
    s->copy[kRow[i]] = (uint8_t)nw;                                              // 2E1AA STA $9A90,X
    s->cmp7[i] = (uint8_t)(nw == old ? 0x00 : nw >= old ? 0x08 : 0x1C);           // 2E1B0 CPX $00 / BCS
  }
  mShopPanel(s, s->member, s->eqBy[s->member], d[7], s->copy[0x3D], d[8], s->copy[0x3E]);   // C2/DE21, Y = 8*$71
  mShopStr(s, mem, rom, romLen, 0x05, SHOP_EQ_BASE, 22, 6);                      // C2:C318
  mShopDesc(s, s->curId);                                                        // JSR C2/F2F3 ($04C9)
}
// C2:C309 = the stat labels (string $03 at (15,18)), the gear-mode node graph $FF:B6B0, then C2:C318.
static void mShopEqPanels(CtMenuShop* s, const uint8_t* mem, const uint8_t* rom, long romLen) {
  mShopStr(s, mem, rom, romLen, 0x03, SHOP_EQ_BASE, 15, 18);
  mShopNavLoad(s, rom, romLen, 0x3FB6B0L);
  mShopStr(s, mem, rom, romLen, 0x05, SHOP_EQ_BASE, 22, 6);
}
// C2/E017 (Up/Down on Buy/Sell): $80 = $54, substate 6, the cursor on the party row ($79); the members past $85 dimmed.
static void mShopEquipEnter(CtMenuShop* s) {
  s->retCell = s->cell; s->sub = 6; s->cell = s->partyCell;
  for (int k = s->nParty; k < s->nRoster; k++) {                                 // 2E02F LDA $104D,X / BMI
    mShopSprPal(s, s->roster[k], 1);                                             //   JSL FF/F628, $02 = 1004
    mShopMask(s, k, 4, 0x10);                                                    //   JSR C2/E058
  }
  s->upQ |= SHOP_UP_FBE3;                                                        // C2:C2D5 (" Equip   "), C2:FBE3
}
// C2/E0A5 up to its yield (C2/821E): the compares cleared, $71, the copy, C2:C309, the gear rows. The rest is next frame.
static void mShopEquipOpen1(CtMenuShop* s, const uint8_t* mem, const uint8_t* rom, long romLen) {
  memset(s->cmp7, 0, sizeof s->cmp7);                                            // STZ $0D4D + MVN
  s->member = s->cell - 0x0C;                                                    // $71 = $54 - 0C
  mShopCopyLoad(s, mem);                                                         // C2/8820
  mShopEqPanels(s, mem, rom, romLen);                                            // C2:C309
  mShopGearRows(s, rom, romLen);                                                 // C2/A6F0 X=3664
}
static void mShopEquipOpen2(CtMenuShop* s, const uint8_t* mem, const uint8_t* rom, long romLen) {
  s->cell = 0;                                                                   // STZ $54
  mShopEqList(s, mem, rom, romLen);                                              // C2/E0F1
  s->equipHdma = 1;                                                              // $0D13 = 55
  s->d0b = 0;                                                                    // STZ $0D0B: BG2 V 255
  s->descForce = (s->descForce - 1) & 0xFF;                                      // DEC $0D78
  mShopDesc(s, 0);                                                               // LDA #00 / JSR C2/F2F3
  mShopDimParty(s, s->member, 0x10);                                             // C2/E072, $02 = 1004
  s->sub = 7;                                                                    // D6E3 INC $68
}
// The commit C2/D792 = the equip screen's C2/9CC1 without C2/9CFC: the old piece back to the bag (C2/8791, the "none"
// ids never), the copy's byte into the sheet and out of the bag (C2/87D5), SFX B5, C2/9137 (the recomputed block into
// the sheet +03 / +36..+40 and into the copy) and the gear rows (C2/A6F0).
static void mShopEquipCommit(CtMenuShop* s, uint8_t* mem, const uint8_t* rom, long romLen, CtMenuShopOut* o) {
  uint8_t* sh = mem + 0x2600 + (size_t)(s->roster[s->member] & 7) * 0x50;
  CtMenuInvAdd(mem, sh[s->sheetOff], 1);                                         // 2D79F JSR C2/8791
  sh[s->sheetOff] = s->copy[s->sheetOff];                                        // 2D7A8 STA ($6F),Y
  CtMenuInvRemove(mem, s->copy[s->sheetOff], 1);                                 // 2D7AA JSR C2/87D5
  mShopSfx(o, 0xB5);                                                             // LDA #B5 / JSR C2/EABA
  uint8_t d[11]; CtMenuRecalcDerived(s->copy, d);                                // C2/9137 -> C2/916E
  int mx = d[9] | (d[10] << 8), cur = s->copy[3] | (s->copy[4] << 8);
  if (cur > mx) cur = mx;                                                        //   ($9A93: C2/9295's clamp)
  sh[3] = (uint8_t)cur; sh[4] = (uint8_t)(cur >> 8);                             // 29149 STA $0003,Y
  for (int i = 0; i < 11; i++) sh[0x36 + i] = s->copy[0x36 + i] = d[i];          // $9B1C -> +36..+40, -> $9AC6
  mShopGearRows(s, rom, romLen);                                                 // C2/A6F0 X=3664
}
// C2/D7BB, the way back from the list (B, or after the commit): blip, the copy reloaded, $04C9 = 0, C2/E18A,
// substate 7 on gear row $0077. No upload is queued here: the next substate-7 frame's C2:FBF1 carries it.
static void mShopEquipBack8(CtMenuShop* s, const uint8_t* mem, const uint8_t* rom, long romLen, CtMenuShopOut* o) {
  mShopSfx(o, 0x00);
  mShopCopyLoad(s, mem);
  s->curId = 0;
  mShopCompare(s, mem, rom, romLen);
  s->sub = 7; s->cell = s->slot;
}
// C2/9F05, the list cursor: L/R pages (C2/93BF), a wrap or a scroll by one row past an edge (C2/EA53), refused at the
// first row and past the last candidate, with C2/EB9B's one-row slide (shop_screen.md sec. 15; the loop is in
// CtMenuShopFrame).
static int mShopPageKey(CtMenuShop* s, const CtMenuShopIn* in, int* scroll);
// C2/A59A into slot 8 ($53C6: BG3 row 23): the row coming in during a slide, candidate `i`.
static void mShopEqRow8(CtMenuShop* s, const uint8_t* rom, long romLen, int i) {
  int id = (i >= 0 && i < 0xF3) ? s->eqCand[i] : 0;
  for (int k = 0; k < 10; k++) {
    int c = id ? ((rom && 0x0C0B5EL + 11L * id + 1 + k < romLen) ? CtRomByte(rom, 0x400000L, (long)(0x0C0B5EL + 11L * id + 1 + k)) : 0xFF) : 0xFF;
    if (c == 0xFF) s->b3[22][3 + k] = 0x20FF;
    s->b3[23][3 + k] = (uint16_t)(0x2000 | c);
  }
}
static int mShopEqCursor(CtMenuShop* s, uint8_t* mem, const CtMenuShopIn* in, int edge, const uint8_t* rom,
                         long romLen, CtMenuShopOut* o) {
  if (mShopPageKey(s, in, &s->eqScroll)) {                                       // 29F0D JSR C2/93BF
    mShopEqRows(s, rom, romLen); mShopSfx(o, 0x00); s->upQ |= SHOP_UP_FC1B;      // C2/A569, EAC2, C2:FC1B
    if (mem) { mem[MR_EQUIP_LIST_SCROLL] = (uint8_t)s->eqScroll; mem[MR_SCROLLBAR_POS] = (uint8_t)(s->eqScroll * 4); }   // 29F14
    return 0;
  }
  if (mem && s->scrollMax && (mem[MR_PAD_HELD] & 1)) mem[MR_FAST_SCROLL_REQ]--;                  // C2/EA53's head (START held)
  if (!mShopListWrap(s, in, edge)) return 0;                                     // 29F2F JSR C2/EA53 / BMI
  int abs = (s->cell - 4) + s->eqScroll;
  if (abs == 0 || abs + 1 >= s->eqCount) return 0;                               // 29F41 BEQ / 29F47 BCC
  int dir = in->down ? 1 : -1, was = s->eqScroll;
  s->eqScroll += dir;                                                            // 29F5E $5A & 04
  mShopSfx(o, 0x00);                                                             // 29F8D JSR C2/EAC2
  if (mem) { mem[MR_EQUIP_LIST_SCROLL] = (uint8_t)s->eqScroll; mem[MR_SLIDE_STEP] = (uint8_t)(3 * dir); }
  if (mem && !(mem[MR_FAST_SCROLL_REQ] & 0x80)) {                                            // 29F90: the loop, its first step
    mShopEqRow8(s, rom, romLen, dir > 0 ? was + 8 : was - 1);                    //   now (the rows still the old
    s->upQ |= SHOP_UP_FC1B;                                                      //   window, the new one in slot 8)
    s->eqSlideStep = 1; s->eqSlideO = 3 * dir;
    mem[0x0DAB] = (uint8_t)s->eqSlideO; mem[MR_SLIDE_COUNTER] = 3;
    mem[MR_SCROLLBAR_POS] = (uint8_t)(was * 4 + dir);
    return 1;                                                                    // (C2/9F05 has not returned)
  }
  mShopEqRows(s, rom, romLen); s->upQ |= SHOP_UP_FC1B;                           // 29F84 A59A, C2:FC1B
  if (mem) mem[MR_SCROLLBAR_POS] = (uint8_t)(s->eqScroll * 4);
  return 0;
}
// C2/E162: the copy reloaded, the candidate under the cursor ($0F00[$0FC8 + $54 - 4]) patched in at $0D26, C2/E18A,
// C2:FBF1.
static void mShopPreview(CtMenuShop* s, const uint8_t* mem, const uint8_t* rom, long romLen) {
  mShopCopyLoad(s, mem);
  int i = s->eqScroll + s->cell - 4;
  s->curId = (i >= 0 && i < 0xF3) ? s->eqCand[i] : 0;                            // $04C9
  s->copy[s->sheetOff] = (uint8_t)s->curId;                                      // 2E17C STA $9A90,X
  mShopCompare(s, mem, rom, romLen);
  s->upQ |= SHOP_UP_FBF1;
}
// C2/E108: L/R cycles $71 over the party (wrapping); a new member: blip, the copy, C2:C309, the gear rows, C2/E072,
// the gear highlight (C2/E150), then a yield. Returns 1 when it yielded.
static int mShopMemberSwitch(CtMenuShop* s, const CtMenuShopIn* in, const uint8_t* mem, const uint8_t* rom, long romLen,
                             CtMenuShopOut* o) {
  if (!in->l && !in->r) return 0;                                                // 2E110 AND #03 / BEQ
  int x = s->member;
  if (in->r) { x++; if (x >= s->nParty) x = 0; }                                 // 2E11F INX / CPX $85
  else { x--; if (x < 0) x = s->nParty - 1; }                                    // 2E118 DEX / BPL / LDX $85, DEX
  if (x == s->member) return 0;
  s->member = x;
  mShopSfx(o, 0x00);                                                             // 2E12E JSR C2/EAC2
  mShopCopyLoad(s, mem);
  mShopEqPanels(s, mem, rom, romLen);                                            // C2:C309
  mShopGearRows(s, rom, romLen);                                                 // C2/A6F0
  mShopDimParty(s, s->member, 0x10);                                             // C2/E072, $02 = 1004
  s->slot = s->cell & 3; mShopGearHi(s);                                         // C2/E150
  return 1;                                                                      // C2/821E
}

static void mShopFrameSub(CtMenuShop* s, uint8_t* mem, const uint8_t* rom, long romLen, const CtMenuShopIn* in,
                          CtMenuShopOut* o);
void CtMenuShopFrame(CtMenuShop* s, uint8_t* mem, const uint8_t* glb, const uint8_t* rom, long romLen,
                     const CtMenuShopIn* inRaw, CtMenuShopOut* o) {
  (void)glb;
  if (!s || !mem || !inRaw || !o) return;
  o->nSfx = 0; o->close = 0;
  // A handler that yielded (C2/821E) resumes where it stopped: no C2/E984 this frame.
  if (s->resume) {
    int r = s->resume; s->resume = 0;
    if (r == 1) mShopEquipOpen2(s, mem, rom, romLen);                            // the rest of C2/E0A5
    else if (r == 3) mShopRowUpdate(s, mem, rom, romLen, o, s->sub == 3);         // after a page's yield: C2/D7F1
    else {                                                                       // after C2/E108: D722 JSR C2/E0F1
      mShopEqList(s, mem, rom, romLen);
      if (s->cell != s->prevCell) mShopSfx(o, 0x00);
    }
    mShopArrowTick(s);                                                           // task slot 6, after slot 1
    mShopDescTick(s);                                                            // task slot 8
    mShopNmi(s);
    return;
  }
  // C2/D82B's loop (C2/D880): one C2/EB1F step a frame and a yield, no input; the fourth step leaves it (C2/D995 shifts
  // the buffer a slot, $9694 = $9710) and the handler goes on into C2/D7F1: the row, the description, the box.
  if (s->eqSlideStep > 0) {                                                      // C2/9F90's loop in the equip list
    int dir = s->eqSlideO > 0 ? 1 : -1;
    if (s->eqSlideStep < 3) { s->eqSlideStep++; s->eqSlideO = 3 * dir * s->eqSlideStep;
                              mem[0x0DAB] = (uint8_t)s->eqSlideO; mem[MR_SLIDE_COUNTER] = (uint8_t)(4 - s->eqSlideStep);
                              mem[MR_SCROLLBAR_POS] = (uint8_t)(mem[MR_SCROLLBAR_POS] + dir); }
    else { s->eqSlideStep = 0; s->eqSlideO = 0; mem[0x0DAB] = 0x0C; mem[MR_SLIDE_COUNTER] = 0; mem[MR_SLIDE_STEP] = 0;
           mem[MR_SCROLLBAR_POS] = (uint8_t)(s->eqScroll * 4);                            // 29FB9 $0FC8 x 4
           mShopEqRows(s, rom, romLen); s->upQ |= SHOP_UP_FC1B;                  // C2/9FDE's shift, 29FD8 FC1B
           mShopPreview(s, mem, rom, romLen);                                     // C2/D778 goes on: C2/E162
           if (s->cell != s->prevCell) mShopSfx(o, 0x00); }
    mShopArrowTick(s);
    mShopDescTick(s);
    mShopNmi(s);
    return;
  }
  if (s->slideStep > 0) {
    int dir = s->slideO > 0 ? 1 : -1;
    if (s->slideStep < 3) { s->slideStep++; s->slideO = 3 * dir * s->slideStep;
                            mem[0x0DAB] = (uint8_t)s->slideO; mem[MR_SLIDE_COUNTER] = (uint8_t)(4 - s->slideStep); }
    else { s->slideStep = 0; s->slideO = 0; mem[0x0DAB] = 0x0C; mem[MR_SLIDE_COUNTER] = 0; mem[MR_SLIDE_STEP] = 0;
           mShopRowUpdate(s, mem, rom, romLen, o, s->sub == 3); }
    mShopArrowTick(s);
    mShopDescTick(s);
    mShopNmi(s);
    return;
  }
  // C2/E984: A, B, L and R are read only in a substate the previous call also ran in ($0D17).
  CtMenuShopIn inv = *inRaw; const CtMenuShopIn* in = &inv;
  if (s->sub != s->d17) { inv.a = inv.b = inv.l = inv.r = 0; }
  s->d17 = s->sub;
  mShopFrameSub(s, mem, rom, romLen, in, o);
  // B on Buy/Sell (o->close): C2/D553 BVS -> C2/D588 JMP C2/82B2 -> `LDA #FF / JSR C2/8255`, which zeroes the status
  // byte $B0,X of all eight slots before the scan (C2/81CF-81E1) reaches the ones after slot 1, so the blink and the
  // string task do not step on the B frame.
  if (!o->close) {
    mShopArrowTick(s);                                                           // task slot 6 runs after slot 1:
    mShopDescTick(s);                                                            //   a STZ $E0 this frame stops it now;
  }
  mShopNmi(s);                                                                   // task slot 8
}
// The frame C2/D52B spawns the down-arrow task (C2/8A98, just before C2/83B2 spawns the fade-in = the shell's P): the
// scheduler reaches slot 6 after slot 1 in that same frame, so the blink's first step is P's, a frame before the first
// handler call.
void CtMenuShopSpawnFrame(CtMenuShop* s) {
  if (s) mShopArrowTick(s);
}

static void mShopFrameSub(CtMenuShop* s, uint8_t* mem, const uint8_t* rom, long romLen, const CtMenuShopIn* in,
                          CtMenuShopOut* o) {
  switch (s->sub) {
    case 1: {                                                                    // C2/D546: Buy / Sell
      mem[MR_SPRITE_ADVANCE_BUDGET] = 1;                                                           // 2D546 LDA #01 / STA $0D75
      mShopGraphStep(s, in);                                                     // C2/E984 -> C2/E9E2 (L/R: 8 <-> 9)
      if (in->a) {                                                               // 2D551 BMI
        s->arrowRun = 0;                                                         // STZ $E0
        s->hiIdx = 0xFF; mShopSfx(o, 0x00);                                      // $83 = FF / JSR C2/EAC2
        if (s->cell == 8) {                                                      // 2D573 SBC #08 / BNE
          s->sub = 2;                                                            // C2/DC7B
          s->descForce = 0xFF;                                                   // 2DC7E LDA #FF / STA $0D78
          mem[MR_SCROLLBAR_X] = 0xF0; mem[MR_SCROLLBAR_Y_BASE] = 0x2A;                                // 2DC85 LDX #2AF0 / STX $0D92
          if (!mem[MR_CFG_WORK + 2]) { s->buyRow = 0; s->buyScroll = 0; }                 // config "Save Menu Cursor" off
          s->cell = s->buyRow;
          mem[MR_SCROLLBAR_POS] = (uint8_t)s->buyScroll;                                   // 2DCA1 LDA $1041 / STA $0D95
          mShopPage(s, s->nList);                                                // C2/DD40
          mem[MR_LIST_FIRST_CELL] = 0; CtMenuListWindow(mem, 8, s->nList, 0x5400);           //   ($0DDB 0, 8 a page, $4204 5400)
          mShopOwned(s, mem);                                                    // C2/DCDA
          s->sbTask = 1; mem[MR_SCROLLBAR_HIDE] = 0;                                        // 2DCB3 JSR C2/8B93
        } else {
          s->sub = 3;                                                            // C2/DE98
          mem[MR_SCROLLBAR_X] = 0xF0; mem[MR_SCROLLBAR_Y_BASE] = 0x2A;                                // 2DE9B LDX #2AF0 / STX $0D92
          if (!mem[MR_CFG_WORK + 2]) { s->sellRow = 0; s->sellScroll = 0; }
          s->cell = s->sellRow;
          mShopSellList(s, mem, rom, romLen);                                    // C2/DECC
          mShopPage(s, s->nSell);                                                // C2/DF31
          mShopSellWindow(s, mem);                                               //   (C2/DF10-DF2C, C2/DECC's tail)
          s->sbTask = 1; mem[MR_SCROLLBAR_HIDE] = 0;                                        // 2DEC2 JSR C2/8B93
        }
        return;
      }
      if (in->b) { o->close = 1; return; }                                       // 2D553 BVS -> C2/82B2, silent
      if (in->up || in->down) {                                                  // 2D555 LDA $5A / AND #0C
        s->arrowRun = 0;                                                         // STZ $E0
        mShopEquipEnter(s);                                                      // JSR C2/E017
      }
      if (s->cell != s->prevCell) mShopSfx(o, 0x00);                             // 2D560 CMP $54 / JSR C2/EAC2
      return;
    }
    case 2: case 3: {                                                            // C2/D58B buy list / C2/D645 sell list
      int sell = (s->sub == 3);
      int edge = mShopGraphStep(s, in);                                          // C2/E984 -> C2/E9E2
      if (in->a) {
        if (!sell) {                                                             // C2/D598
          s->cell = s->buyRow;
          int room = 0x62 - (s->curMax1 + s->equipped);                          // 2D5A6 LDA #62 / SBC $00
          if (room < 0) { mShopSfx(o, 0x01); return; }                           // BCC -> C2/EACC (buzz)
          s->curMax1 = room + 1;
          s->qty = 1; s->unit = s->price[s->curId & 0xFF];                       // C2/FCB2 ($1047 = $6E00[id*2])
          s->total = (uint32_t)s->unit;
          uint32_t g = mShopGold(mem);
          uint32_t qt = s->unit ? g / (uint32_t)s->unit : 0x1000000u;            // C2/FD1D, 24/16 -> $36..$38
          if (qt < 256) {
            if (qt == 0) { mShopSfx(o, 0x01); return; }                          // 2D5BC BEQ -> buzz
            if ((int)qt < s->curMax1) s->curMax1 = (int)qt;                      // 2D5BE CMP / BCS
          }
          mShopSfx(o, 0x00); s->curMax1++;                                       // 2D5C6 blip / INC $04CA
          mem[MR_SCROLLBAR_HIDE]--;                                                         // 2D5CC DEC $0D9A (the arrows off)
          s->sub = 5; s->cell = 0x0A;                                            // C2/DF76: $7F = $54, $54 = $0A
        } else {                                                                 // C2/D652
          s->cell = s->sellRow;
          if (!s->curId || !s->curMax1) { mShopSfx(o, 0x01); return; }
          s->qty = 1; s->unit = CtMenuShopSellPrice(rom, romLen, s->curId);       // C2/FCE1
          s->total = (uint32_t)s->unit;
          int32_t room = 0x98967F - (int32_t)mShopGold(mem);                     // 9,999,999 - gold
          if (room >= 0) {                                                        // borrow -> the divide is skipped
            uint32_t qt = s->unit ? (uint32_t)room / (uint32_t)s->unit : 0x1000000u;
            if (qt < 256) {
              if (qt == 0) { mShopSfx(o, 0x01); return; }
              if ((int)qt < s->curMax1) s->curMax1 = (int)qt;
            }
          }
          mShopSfx(o, 0x00); s->curMax1++;
          mem[MR_SCROLLBAR_HIDE]--;                                                         // 2D67C DEC $0D9A
          s->sub = 4; s->cell = 0x0A;
        }
        return;
      }
      if (in->b) {                                                               // C2/D5D9 / D69? -> back to Buy/Sell
        s->cell = sell ? 9 : 8;
        s->curId = 0; mShopBox(s, mem, rom, romLen);                             // STZ $04C9 / JSR C2/DD7C
        s->upQ |= SHOP_UP_FBE3;                                                  // 2D5F2 C2:FBE3
        mShopSfx(o, 0x00);
        for (int c = 0; c < 7; c++) { s->anim[c] = 0; CtMenuSprRequest(c, 0); }  // C2/D605: $1811 = 0, ids 0..6
        s->sbTask = 0;                                                           // 2D5F5 LDA #10 / JSR C2/8255
        s->arrowRun = 1;                                                         // $E0 = 2
        s->sub = 1;
        mShopDesc(s, 0);                                                         // 2D602 JMP C2/E012
        return;
      }
      int* sc = sell ? &s->sellScroll : &s->buyScroll;
      if (mShopPageKey(s, in, sc)) { mem[MR_LIST_PAGE_SCROLL] = mem[MR_SCROLLBAR_POS] = (uint8_t)*sc;   // 293FD STA $0DD9 / $0D95
                                     s->resume = 3; return; }                    // C2/DD02's rows, then C2/D7E7's yield:
                                                                                 //   C2/D7F1 runs the next frame
      s->sbPos = -1;
      if (s->scrollMax && (mem[MR_PAD_HELD] & 1)) mem[MR_FAST_SCROLL_REQ]--;                      // C2/EA53's head: START held
      if (mShopListWrap(s, in, edge)) mShopEdgeScroll(s, in, o, sell);         // C2/EA53 BMI -> C2/D82B
      if (s->sbPos >= 0) {
        mem[MR_SCROLLBAR_POS] = (uint8_t)s->sbPos;
        int dir = in->down ? 1 : -1;                                            // C2/EB9B: $0D22 +-3, $0D24 4
        mem[MR_SLIDE_STEP] = (uint8_t)(3 * dir);
        if (!(mem[MR_FAST_SCROLL_REQ] & 0x80)) {                                            // 2D87B LDA $0D18 / BMI: the loop,
          s->slideStep = 1; s->slideO = 3 * dir;                                //   its first step this frame
          mem[0x0DAB] = (uint8_t)s->slideO; mem[MR_SLIDE_COUNTER] = 3;
          return;                                                                // (C2/D7F1 after the loop)
        }
      }
      mShopRowUpdate(s, mem, rom, romLen, o, sell);
      return;
    }
    case 4: case 5: {                                                            // C2/D690 sell qty / C2/D618 buy qty
      int sell = (s->sub == 4);
      if (in->a) {
        if (!sell) {                                                             // C2/D62A
          CtMenuInvAdd(mem, s->curId, s->qty);                                   // C2/8791 (the "full" return is ignored)
          mShopGoldSub(mem, s->total);                                           // C2/FDBB
          mShopOwned(s, mem);                                                    // C2/DCDA
        } else {                                                                 // C2/D6A2
          CtMenuInvRemove(mem, s->curId, s->qty);                                // C2/87D5
          mShopGoldAdd(mem, s->total);                                           // C2/FD97
        }
        mShopSfx(o, 0x55);                                                       // LDA #55 / JSR C2/EABA
      } else if (!in->b) { mShopPicker(s, in, o); return; }                      // JMP C2/DA01
      // C2/D6AD `STZ $0D97` -- the sell tail only (the buy tail C2/D638 has none): the scrollbar's blink restarts in its
      // off phase, its counter $0D96 running on. MEASURED, the rule's cartridge, playthrough leg 154 (the Black Omen's
      // shop): a sale's close on f34565 zeroes $0D97 with $0D96 = 03, and the arrows' phase follows from it (f35100).
      if (sell) mem[MR_SCROLLBAR_BLINK_PHASE] = 0;
      mShopSfx(o, 0x00);                                                         // the tail's JSR C2/EAC2
      mem[MR_SCROLLBAR_HIDE] = 0;                                                           // 2D63B / 2D6B7 STZ $0D9A
      s->hiIdx = 0xFF;                                                           // C2/DFCF: $83 = FF
      if (!sell) { s->sub = 2; s->cell = s->buyRow; }
      else {
        s->sub = 3; s->cell = s->sellRow;
        mShopSellList(s, mem, rom, romLen); mShopPage(s, s->nSell);             // C2/DECC
        mShopSellWindow(s, mem);                                                 //  $54 <= $0DDC, $1043 <= $57
      }
      return;
    }
    case 6: {                                                                    // C2/D6C3: the party row
      mShopGraphStep(s, in);                                                     // L/R along cells 12.. (wrap at $85)
      if (in->a) {                                                               // 2D6DD
        mShopSfx(o, 0x00);
        mShopEquipOpen1(s, mem, rom, romLen);                                    // JSR C2/E0A5 ... C2/821E
        s->resume = 1;
        return;
      }
      if (in->b || in->up || in->down) {                                         // 2D6CB BVS / $5A & 0C -> C2/D6E6
        mShopSfx(o, 0x00);
        memset(s->sprDim, 0, sizeof s->sprDim);                                  // C2/F5A7: every palette back,
        mShopWeaponPal(s, mem, rom, romLen);                                     //   and the weapon colours loaded
        mShopMask(s, 0, 0x1C, 0x00);                                             // E058, $00 = 0, $02 = 001C
        s->partyCell = s->cell;                                                  // $79 = $54
        s->cell = s->retCell;                                                    // $54 = $80
        s->arrowRun = 1;                                                         // $E0 = 2
        s->sub = 1;
        s->upQ |= SHOP_UP_FBE3;                                                  // C2:C2B0, C2:FBE3
        return;
      }
      if (s->cell != s->prevCell) mShopSfx(o, 0x00);                             // 2D6D3 CMP $54 / JSR C2/EAC2
      return;
    }
    case 7: {                                                                    // C2/D715: the gear rows
      mShopGraphStep(s, in);
      if (in->a) {                                                               // 2D72F
        s->cell = s->prevCell;                                                   // $54 = $81
        if (!s->eqCount) { mShopSfx(o, 0x01); return; }                          // $0FC6 == 0 -> C2/EACC
        mShopSfx(o, 0x00);
        s->cell = 4; s->sub = 8;                                                 // $54 = 4 / INC $68
        return;
      }
      if (in->b) {                                                               // 2D745
        mShopSfx(o, 0x00);
        memcpy(s->nav, s->navBak, sizeof s->navBak);                             // MVN $9990 -> $9380, 0x48 bytes
        mShopDimParty(s, s->member, 0x00);                                       // C2/E072, $02 = 0004
        s->cell = s->member + 0x0C;                                              // $54 = $71 + 0C
        s->sub = 6;                                                              // DEC $68
        s->equipHdma = 0;                                                        // $0D13 = 2F
        s->d0b = (s->d0b + 1) & 0xFF;                                            // INC $0D0B: BG2 V 511 (= -1)
        s->sbTask = 0;                                                           // 2D76D LDA #50 / JSR C2/8255: slots 4, 6
        s->upQ |= SHOP_UP_FBE3;                                                  // C2:FBE3
        return;
      }
      if (mShopMemberSwitch(s, in, mem, rom, romLen, o)) { s->resume = 2; return; }   // JSR C2/E108 (a yield)
      mShopEqList(s, mem, rom, romLen);                                          // JSR C2/E0F1
      if (s->cell != s->prevCell) mShopSfx(o, 0x00);
      return;
    }
    case 8: {                                                                    // C2/D778: the candidate list
      int edge = mShopGraphStep(s, in);
      if (in->a) {                                                               // 2D792: the commit, then C2/D7BB
        mShopEquipCommit(s, mem, rom, romLen, o);
        mShopEquipBack8(s, mem, rom, romLen, o);
        return;
      }
      if (in->b) { mShopEquipBack8(s, mem, rom, romLen, o); return; }           // 2D780 BVS -> C2/D7BB
      if (mShopEqCursor(s, mem, in, edge, rom, romLen, o)) return;              // JSR C2/9F05 (a slide: no preview yet)
      mShopPreview(s, mem, rom, romLen);                                         // JSR C2/E162
      if (s->cell != s->prevCell) mShopSfx(o, 0x00);
      return;
    }
    default: return;
  }
}

// ---- The shop's picture (disasm/notes/shop_screen.md) ----
// BG2 = the captured chrome (menu_shop.h) under the gradient list FF/BC53. BG1 = the ROM's text buffer $7E:2E00,
// composed line by line (row y = scanline L - 1) under the HDMA tables C2:C213 installs: BG1 V ch1 $FF:B8A4 / ch4
// $FF:B9CA, BG1 H ch2, BG3 V ch3 $FF:B8CA / ch6 $FF:B9F0, mode 2 on L41-152 (ch5 $FF:BB33). $0D13 = $2F, or $55 in the
// equip sub-mode (C2/E0D7).
#define SHOP_DESC_X 24
#define SHOP_DESC_Y 20
#define SHOP_HDMA_BG1V_MAIN  0x3FB8A4L
#define SHOP_HDMA_BG1V_EQUIP 0x3FB9CAL
#define SHOP_HDMA_BG3V_MAIN  0x3FB8CAL
#define SHOP_HDMA_BG3V_EQUIP 0x3FB9F0L
#define SHOP_HDMA_MODE_MAIN  0x3FBB33L
// One HDMA table (the count byte first): the value line L (1-based) receives. Entries [n, value] (1 byte, mode 0) or
// [n, lo, hi] (2 bytes, mode 2) cover n lines each (n <= 0x80, no repeat entries here); 0 ends it and the last value holds.
static int shopHdma(const CtMenuHost* h, long rec, int bytes, int L) {
  if (!h->rom || h->romLen <= rec + 2) return 0;
  long a = rec + 1; int line = 1, v = 0;
  for (int g = 0; g < 40 && a + bytes < h->romLen; g++) {
    int n = CtRomByte(h->rom, 0x400000L, (long)(a));
    if (!n) break;
    v = (bytes == 2) ? (CtRomByte(h->rom, 0x400000L, (long)(a + 1)) | (CtRomByte(h->rom, 0x400000L, (long)(a + 2)) << 8)) : CtRomByte(h->rom, 0x400000L, (long)(a + 1));
    if (L < line + n) return v;
    line += n; a += 1 + bytes;
  }
  return v;
}
typedef struct { uint16_t w[64][32]; } ShopBg1;
static void sbPut(ShopBg1* b, int col, int row, int word) {
  if (col >= 0 && col < 32 && row >= 0 && row < 64) b->w[row][col] = (uint16_t)word;
}
static void sbCodes(ShopBg1* b, int col, int row, const uint8_t* codes, int n, int attr) {
  for (int i = 0; i < n; i++) sbPut(b, col + i, row, (attr << 8) | codes[i]);
}
// C2/F114: `digits` cells, right-aligned, leading zeros blank (the fmt's bit 7 is clear in every shop call).
static void sbNum(ShopBg1* b, int col, int row, uint32_t v, int digits, int attr) {
  int d[10], n = 0;
  do { d[n++] = (int)(v % 10); v /= 10; } while (v && n < 10);
  for (int i = 0; i < digits; i++) {
    int k = digits - 1 - i;                                                      // digit index from the right
    sbPut(b, col + i, row, (attr << 8) | (k < n ? 0xD4 + d[k] : 0xEF));
  }
}
// C2/F2DC: the 11-byte name record $CC:0B5E + 11*id (its first byte is the category icon glyph).
static void sbItemName(ShopBg1* b, const CtMenuHost* h, int col, int row, int id, int attr) {
  if (!h->rom || h->romLen < 0x0C0B5EL + 11L * 256) return;
  sbCodes(b, col, row, CtRomPtr(h->rom, h->romLen, 0x0C0B5EL + 11L * (id & 0xFF), 11), 11, attr);
}
// The menu's string interpreter as the shop uses it (C2/ED31's `06` string command -> the $FF:C457 table, ids
// $33-$3C): 00 end, 02 goto [word, relative to $2E00], 03 number [addr16, fmt, bank] (C2/F114), 04 include
// [addr16, bank], 08 blanks [n], anything else a glyph code at the cursor. The numbers the shop's strings name
// are read from where this port keeps them: $2C53 the gold (WRAM), $04CB / $1044 / $0D4D the picker's state.
static uint32_t sbRomNumVal(const CtMenuHost* h, const CtMenuShop* s, int addr) {
  switch (addr) {
    case 0x2C53: return h->mem ? (uint32_t)(h->mem[BR_GOLD] | (h->mem[BR_GOLD + 1] << 8) | (h->mem[BR_GOLD + 2] << 16)) : 0;
    case 0x04CB: return (uint32_t)s->qty;
    case 0x1044: return s->total;
    case 0x0D4D: return (s->curId < 148) ? ctEqPower[s->curId] : 0;         // C2/DF7C: $7C00[id]
    default:     return 0;
  }
}
static void sbRomStr(ShopBg1* b, const CtMenuHost* h, const CtMenuShop* s, long a, int col, int row, int depth) {
  if (!h->rom || depth > 3) return;
  int pos = row * 32 + col;
  for (int guard = 0; guard < 96 && a > 0 && a < h->romLen; guard++) {
    int c = CtRomByte(h->rom, 0x400000L, (long)(a++));
    if (c == 0x00) return;
    if (c == 0x02) { pos = (CtRomByte(h->rom, 0x400000L, (long)(a)) | (CtRomByte(h->rom, 0x400000L, (long)(a + 1)) << 8)) / 2; a += 2; continue; }
    if (c == 0x03) {
      int addr = CtRomByte(h->rom, 0x400000L, (long)(a)) | (CtRomByte(h->rom, 0x400000L, (long)(a + 1)) << 8), fmt = CtRomByte(h->rom, 0x400000L, (long)(a + 2)); a += 4;
      int digits = (((fmt ^ 0x80) >> 4) & 7) + 1;
      sbNum(b, pos % 32, pos / 32, sbRomNumVal(h, s, addr), digits, 0x20);
      pos += digits; continue;
    }
    if (c == 0x04) {
      long inc = ((long)CtRomByte(h->rom, 0x400000L, (long)(a + 2)) - 0xC0) * 0x10000L + (CtRomByte(h->rom, 0x400000L, (long)(a)) | (CtRomByte(h->rom, 0x400000L, (long)(a + 1)) << 8)); a += 3;
      sbRomStr(b, h, s, inc, pos % 32, pos / 32, depth + 1);
      while (inc < h->romLen && CtRomByte(h->rom, 0x400000L, (long)(inc))) inc++;                               // (the include's cursor is
      continue;                                                                    //  not carried: its callers goto)
    }
    if (c == 0x08) { int n = CtRomByte(h->rom, 0x400000L, (long)(a++)); for (int k = 0; k < n; k++) sbPut(b, (pos + k) % 32, (pos + k) / 32, 0x20FF); pos += n; continue; }
    sbPut(b, pos % 32, pos / 32, (0x20 << 8) | c); pos++;
  }
}
static long sbRomStrAddr(const CtMenuHost* h, int id) {                        // $FF:C457 word table
  long t = 0x3FC457L + id * 2;
  if (!h->rom || h->romLen <= t + 1) return -1;
  return 0x3F0000L + (CtRomByte(h->rom, 0x400000L, (long)(t)) | (CtRomByte(h->rom, 0x400000L, (long)(t + 1)) << 8));
}
static int shopBg1V(const CtMenuHost* h, const CtMenuShop* s, int L, int col, int qtyOpen) {
  if (!s->equipHdma && shopHdma(h, SHOP_HDMA_MODE_MAIN, 1, L) == 0x02 && col >= 1) {   // mode 2: entry col-1
    int e = col - 1;
    if (e >= 1 && e <= 11) return 0x1FF;
    if (qtyOpen && e >= 13 && e <= 28) return 0x16F;                          // C2/DF8F STA $5D5A + MVN 30 B
  }
  // C2/EB1F's live table over the list's bands (lines 48-143: 9 lines at +3, bands of 12, 3 lines of a ninth band at
  // the bottom): row space u = y - 48 + $0DAB; band k shows slot k's line u - 12k, and the band past either end is slot
  // 8 (C2/EB9B's extra entries: V7 + 4 below, V0 + 16n - 4 above, the same buffer lines)
  if (s->slideO && !s->equipHdma && L - 1 >= 48 && L - 1 < 144) {
    int u = L - 1 - 48 + s->slideO, k = u >= 0 ? u / 12 : -1, t = u - 12 * k;
    if (k < 0 || k > 7) k = 8;
    int vk = shopHdma(h, SHOP_HDMA_BG1V_MAIN, 2, 48 + 12 * (k > 7 ? 7 : k) + 1) + (k > 7 ? 4 : 0);
    return (48 + 12 * k + t + vk - (L - 1)) & 0x1FF;
  }
  return shopHdma(h, s->equipHdma ? SHOP_HDMA_BG1V_EQUIP : SHOP_HDMA_BG1V_MAIN, 2, L);
}
// One 2bpp text cell of a line: glyph = the menu font (tiles < 0x100) or the narrow digits (0x100-0x187), in BG
// palette p's colours 0-3 (a 2bpp glyph in a 4bpp BG1 tile, or BG3's own 2bpp palette 0 -- the same four colours).
static void shopCellLine(const CtMenuHost* h, uint8_t* fb, int y, int x0, uint16_t w, int gy) {
  int tile = w & 0x3FF, pl = (w >> 10) & 7;
  if (tile == 0 || tile == 0xEF || tile == 0xFF) return;                        // blank cells
  const uint8_t* g = (tile < 0x100) ? h->menuFont2bpp + tile * 16
                   : (tile < 0x188) ? ctShopNarrowTiles[tile - 0x100] : NULL;
  if (!g) return;
  const uint8_t (*P)[3] = ctShopTextPal[pl];
  int b0 = g[gy * 2], b1 = g[gy * 2 + 1];
  for (int xx = 0; xx < 8; xx++) {
    int bit = 7 - xx, v = ((b0 >> bit) & 1) | (((b1 >> bit) & 1) << 1);
    if (!v) continue;
    int x = (x0 + xx) & 0xFF;
    if (x >= MW) continue;
    uint8_t* d = fb + ((size_t)y * MW + x) * 3;
    d[0] = P[v][0]; d[1] = P[v][1]; d[2] = P[v][2];
  }
}
// prio = the tilemap word's priority bit (bit 13) to draw: mode 1 stacks OBJ prio 2 between BG1 prio 0 and prio 1.
static void shopDrawBg1(const CtMenuHost* h, uint8_t* fb, const CtMenuShop* s, const ShopBg1* b, int qtyOpen, int prio) {
  if (!h->menuFont2bpp) return;
  for (int y = 0; y < MH; y++) {
    int L = y + 1, H = (L >= 193) ? 252 : 0;                                     // ch2 (both sets)
    for (int col = 0; col < 32; col++) {
      int line = (L + shopBg1V(h, s, L, col, qtyOpen)) & 0x1FF;
      uint16_t w = b->w[(line >> 3) & 63][col];
      if (((w >> 13) & 1) != prio) continue;
      shopCellLine(h, fb, y, col * 8 - H, w, line & 7);
    }
  }
}
// BG3 (mode 1 with $2105 bit3: its priority-1 tiles over everything): the candidate list rows the equip sub-mode keeps
// in $4E00 (s->v3), through ch3 or ch6. Mode 2's lines show no BG3 (it is the offset-per-tile data there).
static void shopDrawBg3(const CtMenuHost* h, uint8_t* fb, const CtMenuShop* s) {
  if (!h->menuFont2bpp) return;
  for (int y = 0; y < MH; y++) {
    int L = y + 1;
    if (!s->equipHdma && shopHdma(h, SHOP_HDMA_MODE_MAIN, 1, L) == 0x02) continue;
    int line = (L + shopHdma(h, s->equipHdma ? SHOP_HDMA_BG3V_EQUIP : SHOP_HDMA_BG3V_MAIN, 2, L)) & 0x1FF;
    if (s->eqSlideO && s->equipHdma && y >= 48 && y < 144) {                    // C2/EB1F's table over the list's
      int u = y - 48 + s->eqSlideO, k = u >= 0 ? u / 12 : -1, t = u - 12 * k;   //   bands (9 lines at 006 .. 3 at
      if (k < 0 || k > 7) k = 8;                                                //   026 before line 144)
      int vk = shopHdma(h, SHOP_HDMA_BG3V_EQUIP, 2, 48 + 12 * (k > 7 ? 7 : k) + 1) + (k > 7 ? 4 : 0);
      line = (48 + 12 * k + t + 1 + vk) & 0x1FF;
    }
    int row = line >> 3;
    if (row >= CT_SHOP_BG3_ROWS) continue;
    for (int col = 0; col < 32; col++) shopCellLine(h, fb, y, col * 8, s->v3[row][col], line & 7);
  }
}
// The hand rides the live node graph $9380 (s->nav: $FF:B63E, or $FF:B6B1 in the gear rows and the list) and is drawn
// at the node's (x, y), as on the Item screen.
static void shopNode(const CtMenuShop* s, int cell, int* x, int* y) {
  *x = (cell >= 0 && cell < 19) ? s->nav[cell][0] : 0;
  *y = (cell >= 0 && cell < 19) ? s->nav[cell][1] : 0;
}

void CtMenuRenderShop(const CtMenuHost* h, uint8_t* fb, const CtMenuShop* s) {
  if (!h || !fb || !s) return;
  // The backdrop first (CGRAM 0, black): the chrome's map leaves columns 31-32 transparent, and the PPU shows the
  // backdrop there (where the list's scrollbar arrow reaches x 252 on its off frames).
  memset(fb, 0, (size_t)MW * MH * 3);
  int bg2v = (0xFF | (s->d0b << 8)) & 0x1FF;                                     // C2/85D6: $0D0A/$0D0B -> $2110
  mChromeTMPal2(fb, bg2v == 0xFF ? ctMenuChromeShopEquipTM : ctMenuChromeShopTM, 2, ctMenuChromePal,
                mWinGrad(CT_MENU_WINLIST_SHOP));                                 // (line y + 256: map rows 32-59)
  static ShopBg1 b; memset(&b, 0, sizeof b);
  // C2/DACA's display list $FF:C213 draws string $3C at (3,6): it includes $36 "Buy  Sell" there, then goes to (3,9)
  // for the gold {$2C53 fmt 63} + "G", (2,13) "# Owned" and (2,16) "# Equipped". The label is then rewritten by the
  // list entries: $34 "  Buy    " (C2C1), $35 "  Sell   " (C2CB), $33 " Equip   " (C2D5, the equip sub-mode), back to
  // $36 (C2B0), all at (3,6).
  sbRomStr(&b, h, s, sbRomStrAddr(h, 0x3C), 3, 6, 0);
  if (s->sub == 2 || s->sub == 5) sbRomStr(&b, h, s, sbRomStrAddr(h, 0x34), 3, 6, 0);
  if (s->sub == 3 || s->sub == 4) sbRomStr(&b, h, s, sbRomStrAddr(h, 0x35), 3, 6, 0);
  if (s->sub >= 6) sbRomStr(&b, h, s, sbRomStrAddr(h, 0x33), 3, 6, 0);
  if (s->curId && s->sub <= 5) {                                                 // C2/DDB7: only for a real item
    sbNum(&b, 9, 14, (uint32_t)(s->boxOwned & 0xFF), 2, 0x20);                   // {$04CA fmt11}, as C2/DD7C drew it
    sbNum(&b, 10, 17, (uint32_t)s->equipped, 1, 0x20);                           // {$0D82 fmt01}
  }
  // The list rows (C2/DD02 buy / C2/DF31 sell): row r at buffer (14, 5+2r) = name then the price, 5 digits.
  // They stay in the buffer under the quantity window, which is how the ROM keeps them.
  int showSell = (s->sub == 3 || s->sub == 4);
  if (s->sub >= 2 && s->sub <= 5) {
    // during C2/D82B's slide the buffer still holds the old window, and the incoming row sits in slot 8 ($335C, C2/DD20)
    int sdir = s->slideO > 0 ? 1 : s->slideO < 0 ? -1 : 0;
    for (int r = 0; r < (sdir ? 9 : 8); r++) {
      int x = r + (sdir ? (showSell ? s->sellScroll : s->buyScroll) : (showSell ? s->shownSellScroll : s->shownBuyScroll)) - sdir;
      if (r == 8) x = (showSell ? s->sellScroll : s->buyScroll) + (sdir > 0 ? 7 : 0);
      if (x < 0) continue;
      int id = showSell ? (x < 257 ? s->sellId[x] : 0) : (x < 32 ? s->list[x] : 0);
      if (!id) continue;                                                         // C2/DD56: 16 blanks
      sbItemName(&b, h, 14, 5 + 2 * r, id, 0x20);
      int pr = showSell ? CtMenuShopSellPrice(h->rom, h->romLen, id) : s->price[id];
      sbNum(&b, 25, 5 + 2 * r, (uint32_t)pr, 5, 0x20);                           // F114 fmt $42
    }
  }
  // The quantity window (C2/DF76): name (15,55), qty (27,55) 2 digits, total (21,58) 7 digits + G, stat row 61.
  int qtyOpen = (s->sub == 4 || s->sub == 5);
  if (qtyOpen) {
    sbItemName(&b, h, 15, 55, s->curId, 0x20);
    sbRomStr(&b, h, s, sbRomStrAddr(h, 0x37), 0, 0, 0);                           // C2/E001 -> $FF:C2DE: $37 @(0,0)
    int cls = mShopClass(s->curId, NULL);                                        // C2/DFC5: C2E8 C2F5 C2F5 C302 C302
    if (cls <= 2) {
      sbRomStr(&b, h, s, sbRomStrAddr(h, cls == 0 ? 0x39 : 0x3A), 17, 61, 0);    // "Attack: " / "Defense:"
      sbRomStr(&b, h, s, sbRomStrAddr(h, 0x3B), 26, 61, 0);                      // {$0D4D fmt 21}
    } else sbRomStr(&b, h, s, sbRomStrAddr(h, 0x38), 14, 61, 0);                 // 16 blanks
  }
  // The rows the ROM writes once and reads back, as VRAM holds them (CtMenuShop.v1): row 2 (the "E" markers) and rows
  // 24/25 (the party panel: C2/DC1E's icons, C2/DE21's numbers, C2/EC93's dims), rows 32-47 (the equip sub-mode's gear
  // and stat rows, shown only by the equip set's bands).
  for (int c = 0; c < 32; c++) { b.w[2][c] = s->v1[2][c]; b.w[24][c] = s->v1[24][c]; b.w[25][c] = s->v1[25][c]; }
  for (int r = 32; r < CT_SHOP_BG1_ROWS; r++) for (int c = 0; c < 32; c++) b.w[r][c] = s->v1[r][c];
  shopDrawBg1(h, fb, s, &b, qtyOpen, 0);                                         // BG1 prio 0 (the shield cells)
  // The description (C2/F2F3 -> C2/FA49 into the BG3 buffer $4E84; mShopDesc / mShopDescTick): the ROM's stored line
  // ($CC:2EB1) in the BG3 menu text palette, as many characters as the string task has typed.
  if (s->descCur && s->descN > 0) {
    char desc[48];
    if (mItemDesc(s->descCur, desc, sizeof desc)) {
      if (s->descN < (int)strlen(desc)) desc[s->descN] = 0;                     // the characters typed so far
      if (h->vwfDraw) h->vwfDraw(fb, desc, SHOP_DESC_X, SHOP_DESC_Y, ctLoaderVwfTone);   // C2/FA49 is a VWF render
      else { mDim = 4; mText(h, fb, desc, SHOP_DESC_X, SHOP_DESC_Y); mDim = 0; }
    }
  }
  // OBJ prio 2: the party (C2/DC1E: block x = C2/DC74[k] = 0x20 * (k + 1), y = 0xC0; OAM attr 22/24; FF/F628's halved
  // palette on a dimmed member), then BG1 prio 1 (every text cell, attr 20/21/29/3D) over them, then OBJ prio 3: the
  // hand (attr 30) and the down arrow (B0), then BG3's priority-1 text.
  for (int k = 0; k < s->nRoster && k < 7; k++) {
    int c = s->roster[k] & 7;
    mSprWpn = s->wpnOn ? s->wpnPal[c] : NULL;                                    // C2/F5A7 has run: its weapon colours
    mBlitPartySpr(h, fb, c, 0x20 * (k + 1), 0xC0, s->sprDim[c]);
    mSprWpn = NULL;
  }
  shopDrawBg1(h, fb, s, &b, qtyOpen, 1);
  // the lists' scrollbar (C2/8BB8, OAM 30 / 31, priority 3), behind the hand and the down arrow (lower OAM entries)
  if (s->sbTask) CtMenuRenderScrollbar(h, fb);
  int hx, hy;
  shopNode(s, s->cell, &hx, &hy);
  mBlitRGBA(fb, itemCursorRGBA, ITEMCURSOR_W, ITEMCURSOR_H, hx, hy);
  if (s->arrowRun && !s->arrowOn) {                                              // C2/8ABA: OAM 29 at node 11 +2/-1
    int ax, ay; shopNode(s, 11, &ax, &ay);
    mBlitRGBAFlipV(fb, ctMenuArrow, 16, 16, ax + 2, ay - 1);                     // tile 22, attr B0 (v-flip)
  }
  shopDrawBg3(h, fb, s);
}

