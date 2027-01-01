// menu.c -- the menu program (bank C2): the ROM's names, texts and window lists the screens read, and the Item and Form
// screens' parts of the frame (menu.h; disasm/notes/menu_entry.md and the menu2_*.md dossiers).
#include <string.h>
#include "rom_tables.h"
#include "romview.h"
#include <stdio.h>
#include "tables/menu_chrome.h"  // BG2 chrome: marble desktop + dark-blue window panels + ribbon box
#include "tables/menu_desc.h"   // the ROM's stored item/equip description strings (CC/2EB1, C2/F2F3)
#include "tables/menu_opt0.h"     // opt0 Equip/Status detail: element plaques + 48x48 portrait + equip icons
#include "tables/menu_romdata.h" // baked menu ROM data (item/tech names, tech tables, config, categories)
#include "tables/menu_equip.h"   // baked equip data: the $7A00/$7B00/$7C00 item pages + the bonus/stat tables
#include "ct_vm.h"   // CtNameText
#include "menu_priv.h"   // the helpers menu.c shares with the menu_*.c files
#include "menu_ram.h"
#include "bank7f_ram.h"
#include "world_ram.h"
#include "battle_ram.h"

// Byte at a ROM file offset, served from the baked menu_romdata.h tables (item/tech names, tech range/MP/maxcnt,
// config), so the menu needs no runtime ROM. Offsets outside the baked ranges return 0.
uint8_t mnuRom(long off) {
  if (off >= (long)CTROMCC_BASE     && off < (long)CTROMCC_BASE     + (long)sizeof ctRomCC)     return ctRomCC[off - (long)CTROMCC_BASE];
  if (off >= (long)CTROMC2_BASE     && off < (long)CTROMC2_BASE     + (long)sizeof ctRomC2)     return ctRomC2[off - (long)CTROMC2_BASE];
  if (off >= (long)CTROMCFG_BASE    && off < (long)CTROMCFG_BASE    + (long)sizeof ctRomCfg)    return ctRomCfg[off - (long)CTROMCFG_BASE];
  if (off >= (long)CTROMMAXCNT_BASE && off < (long)CTROMMAXCNT_BASE + (long)sizeof ctRomMaxCnt) return ctRomMaxCnt[off - (long)CTROMMAXCNT_BASE];
  if (off >= (long)CTITEMNAV_BASE     && off < (long)CTITEMNAV_BASE     + (long)sizeof ctItemNav)     return ctItemNav[off - (long)CTITEMNAV_BASE];
  if (off >= (long)CTCFGNAV_BASE      && off < (long)CTCFGNAV_BASE      + (long)sizeof ctCfgNav)      return ctCfgNav[off - (long)CTCFGNAV_BASE];
  if (off >= (long)CTCFGDEFAULTS_BASE && off < (long)CTCFGDEFAULTS_BASE + (long)sizeof ctCfgDefaults) return ctCfgDefaults[off - (long)CTCFGDEFAULTS_BASE];
  return 0;
}
// An equipped item's menu icon is byte 0 of its $CC:0B5E name record (0x20 sword .. 0x29 accessory), so the weapon
// slot shows the weapon type. Returns the 8x8 icon tile (pal0), or NULL for an unknown byte.
const uint8_t* mEquipIcon(int itemId) {
  int t = mnuRom((long)CTROMCC_BASE + (long)itemId * 11);   // 11-byte stride; byte 0 = icon tile id
  return (t >= 0x20 && t <= 0x29) ? gen_opt0_icon_tiles[t - 0x20] : NULL;
}

// ---- BG2 chrome (menu_chrome.h) ----
// The mode-1 BG2 layer captured from the oracle (tiles 0x300-0x3EF, CGRAM palettes, the per-screen tilemaps). mode: 0 =
// marble + panels without the ribbon-box tiles, 1 = only the ribbon box, 2 = everything.
// The member window (the Equip screen, C2/A051 / C2/A1B2): its three panels are C2/816A's roster list from the scroll
// $0413 on -- $0D5F[$0413 + row] the charId, $0D68[..] its $2980 slot -- over the list's length $85 (FF/F813: the
// active party, or the whole roster from storyline 49). -1 = an empty row.
int mWindowSlot(const uint8_t* mem, int scroll, int row) {
  int i = scroll + row;
  if (!mem || i < 0 || i >= mem[MR_MEMBER_LIST_COUNT] || i >= 9 || mem[MR_ROSTER_CHAR + i] == 0xFF) return -1;
  return mem[MR_ROSTER_SLOT + i];
}
// The yellow text's four colours, FF/CBB4: a usable item's name (C2/AE83) and the Config bar's value.
void CtMenuYellowPal(const uint8_t* rom, long romLen, uint8_t pal[4][3]) {
  for (int i = 0; i < 4; i++) {
    const int c = CtRomByte(rom, romLen, ROM_YELLOW_TEXT_COLOURS + 2 * i) | CtRomByte(rom, romLen, ROM_YELLOW_TEXT_COLOURS + 1 + 2 * i) << 8;
    for (int k = 0; k < 3; k++) pal[i][k] = (uint8_t)mExp5((c >> (5 * k)) & 31);
  }
}
const MenuWindowSet* mWindowSet(const CtMenuHost* h, int v) {
  static MenuWindowSet set[8];
  static int ok[8];
  if (!h || !h->rom || h->romLen < ROM_WINDOW_COLOURS + 0x80) return NULL;
  MenuWindowSet* s = &set[v];
  if (ok[v]) return s;
  const uint8_t* t = CtRomPtr(h->rom, h->romLen, ROM_WINDOW_TILES + (long)v * 0x280, 0x280);
  for (int k = 0; k < 20; k++)
    for (int y = 0; y < 8; y++) {
      int p0 = t[k * 32 + 2 * y], p1 = t[k * 32 + 2 * y + 1], p2 = t[k * 32 + 16 + 2 * y];
      int p3 = p0 | p1 | p2;                                                // C2/962E
      for (int x = 0; x < 8; x++) {
        int b = 7 - x;
        s->tile[k][y * 8 + x] = (uint8_t)(((p0 >> b) & 1) | (((p1 >> b) & 1) << 1) | (((p2 >> b) & 1) << 2)
                                          | (((p3 >> b) & 1) << 3));
      }
    }
  const uint8_t* c = CtRomPtr(h->rom, h->romLen, ROM_WINDOW_COLOURS + (long)v * 16, 16);
  for (int i = 0; i < 8; i++) {
    const int w = c[2 * i] | (c[2 * i + 1] << 8), half = (w >> 1) & 0x3DEF;   // C2/ED08; C2/A0E7
    for (int k = 0; k < 3; k++) {
      s->row[i][k] = (uint8_t)mExp5((w >> (5 * k)) & 31);
      s->dimRow[i][k] = (uint8_t)mExp5((half >> (5 * k)) & 31);
    }
  }
  ok[v] = 1;
  return s;
}

// ---------------------------------------------------------------- data layer
// `$0D38[char]` (C2/813C: the effective max / 10): the HP at or under which a panel prints it red.
int CtMenuHpLow(const uint8_t* mem, int charId) {
  return mem[MR_HP_BAR_SCALE + 2 * (charId & 7)] | (mem[MR_HP_BAR_SCALE + 1 + 2 * (charId & 7)] << 8);
}
int CtMenuPanelData(const uint8_t* mem, int slot, CtMenuPanel* out) {
  if (!mem || slot < 0 || slot > 8) return 0;
  int id = mem[BR_PARTY_CHAR_ID + slot];                       // $7E2980-82 active party, $2983-88 the reserve
  if (id & 0x80) return 0;                           // bit7 = empty slot
  const uint8_t* sh = mem + BR_CHAR_SHEET + (size_t)(id & 7) * 0x50;   // the char sheet
  out->charId = id & 7;
  out->hp    = sh[3] | (sh[4] << 8);                 // +3 curHP
  out->hpMax = sh[0x3F] | (sh[0x40] << 8);           // +0x3F: the effective max (string 06 prints $9ACF; +5 is
                                                     //   the base -- a Silver/Gold Earring's +25/50% is only here)
  out->mp    = sh[7] | (sh[8] << 8);                 // +7 curMP
  out->mpMax = sh[9] | (sh[10] << 8);                // +9 maxMP
  out->lv    = sh[0x12];                             // +0x12 level
  CtNameText(mem + BR_CHAR_NAME + out->charId * 6, out->name);
  out->hpLow = CtMenuHpLow(mem, out->charId);
  out->attack = sh[0x3D]; out->defense = sh[0x3E];
  out->hpMaxDim = 0;
  return 1;
}

// Roster slot `slot`'s panel as a frame part; 0 = an empty slot (the part is cleared).
int mPanelFill(const uint8_t* mem, int slot, CtFrameMenuPanel* o) {
  CtMenuPanel p;
  memset(o, 0, sizeof *o);
  if (!CtMenuPanelData(mem, slot, &p)) return 0;
  o->on = 1; o->charId = p.charId; snprintf(o->name, sizeof o->name, "%s", p.name);
  o->lv = p.lv; o->hp = p.hp; o->hpMax = p.hpMax; o->mp = p.mp; o->mpMax = p.mpMax; o->hpLow = p.hpLow;
  o->attack = p.attack; o->defense = p.defense;
  return 1;
}

// ------------------------------------------------------------------- compose
// Layout of the main screen (opt0 ribbon): the left column is three 12-tile (96 px) panels, each 6 tiles (48 px)
// tall, stacked from tile row 2 (y8 in the 224-line frame), then the TIME/G box at tile rows 20-25 (y152). Panel
// text rows sit at box+8/+16/+24 (name / HP / MP).
#define MP_X   16                                    /* panel column: tile col 2 = x16 */
#define MP_PITCH 48

// ---------------------------------------------------------- Item screen
// The item-name table $CC/0B5E: fixed 11-byte records in the CT encoding, space-padded with no terminator, so all 11
// are decoded and the leading and trailing spaces stripped (menu_open_items.md 2).
#define ROM_ITEM_STRIDE 11         /* fixed record width (items and techs) */
// Tech tables (screen 3, see CtMenuTechFill):
#define ROM_TECH_MP     0x0C253Bu  /* SNES $CC/253B, tech MP cost, 1 byte per techId. C2/BC22 LDA $CC253B,X.
                                      ids 1..8 = 2,2,2,4,8,10,12,20. */
#define ROM_TECH_MAXCNT 0x03FF951u /* SNES $FF/F951, per-char single-tech "add" threshold (FF/F893). */

// Decode one fixed-width (11-byte) CT name record at file offset `off` into `out` (encoding: see the item table
// above), stripping leading and trailing spaces.
static int mMapName(const uint8_t* rom, long romLen, size_t off, char* out, int cap) {
  (void)rom; (void)romLen;                          // the name bytes come from the baked ctRomCC
  if (out && cap > 0) out[0] = 0;
  if (cap < 2) return 0;
  char tmp[ROM_ITEM_STRIDE + 1]; int n = 0;
  for (int i = 0; i < ROM_ITEM_STRIDE; i++) {
    uint8_t c = mnuRom((long)off + i); char ch;
    if      (c >= 0xA0 && c <= 0xB9) ch = (char)('A' + c - 0xA0);
    else if (c >= 0xBA && c <= 0xD3) ch = (char)('a' + c - 0xBA);
    else if (c >= 0xD4 && c <= 0xDD) ch = (char)('0' + c - 0xD4);
    else if (c == 0xE7)              ch = '\'';
    else if (c == 0xE8)              ch = '.';
    else                             ch = ' ';   // 0xEF/0xFF pad, 0x20-0x2F (equip/star icon), unmapped
    tmp[n++] = ch;
  }
  tmp[n] = 0;
  int s = 0; while (tmp[s] == ' ') s++;           // strip leading (0xFF lead byte / 0x2F star icon -> space)
  int e = n; while (e > s && tmp[e - 1] == ' ') e--;   // strip trailing 0xEF padding
  int w = 0; for (int i = s; i < e && w < cap - 1; i++) out[w++] = tmp[i];
  out[w] = 0;
  return w;
}

int CtMenuItemName(const uint8_t* rom, long romLen, int id, char* out, int cap) {
  if (out && cap > 0) out[0] = 0;
  if (id < 0 || id > 255) return 0;
  return mMapName(rom, romLen, ROM_ITEM_NAMES + (size_t)id * ROM_ITEM_STRIDE, out, cap);
}

// The item category label (WEAPON/HELMET/ARMOR/ACCESSORY/ITEM) shown after the count on each item row: the pointer
// table $FF/B310 + id*2 (file 0x3FB310) -> a NUL-terminated CT string in bank $FF (file 0x3F0000 + ptr).
static int mCatName(const uint8_t* rom, long romLen, int id, char* out, int cap) {
  (void)rom; (void)romLen;                          // resolved at build time into ctItemCat (menu_romdata.h)
  if (out && cap > 0) out[0] = 0;
  if (cap < 2 || id < 0 || id > 255) return 0;
  const char* s = ctItemCat[id]; int w = 0;
  for (; w < 11 && s[w] && w < cap - 1; w++) out[w] = s[w];
  out[w] = 0;
  return w;
}

// Screen 3: decode single tech `techId`'s name from ROM $CC/15C4 + techId*11 (1 = Cyclone). The elemental techs
// carry a leading 0x2F star icon that the decoder folds to a space (then stripped).
int CtMenuTechName(const uint8_t* rom, long romLen, int techId, char* out, int cap) {
  if (out && cap > 0) out[0] = 0;
  if (techId < 0 || techId > 0xFF) return 0;
  return mMapName(rom, romLen, ROM_TECH_NAMES + (size_t)techId * ROM_ITEM_STRIDE, out, cap);
}

// The item list is direct-indexed (C2/AE43): row r = inventory slot ($0416 + r) for 10 rows, an empty slot a blank row
// (C2/B04B). The cursor graph is FF/B53E -> $7E:9380; C2/E964 places the hand at record[cell]'s first two bytes.
// menu2_item_rest.md.
#define ROM_ITEM_NAV 0x3FB53Eu                              /* FF/B53E -> $7E:9380 (menu_romdata.h) */
#define MI_NAVX(c)  mnuRom((long)ROM_ITEM_NAV + (long)(c) * 6)
#define MI_NAVY(c)  mnuRom((long)ROM_ITEM_NAV + (long)(c) * 6 + 1)
static const uint8_t gen_opt0_icon_def[8 * 8];            // the shield/DEF icon
// The item description: C2/F2F3 stages the id ($020C) and the 24-bit source $CC:2EB1 ($020D-$020F), a table of 16-bit
// pointers by item id; src/data/menu_desc.h is that table decoded. Returns 1 if a description was written.
// disasm/notes/menu_item_descriptions.md.
int mItemDesc(int id, char* out, int cap) {
  if (out && cap) out[0] = 0;
  if (!out || cap <= 0 || id < 0 || id >= (int)(sizeof ctItemDesc / sizeof ctItemDesc[0])) return 0;
  if (!ctItemDesc[id][0]) return 0;
  snprintf(out, (size_t)cap, "%s", ctItemDesc[id]);
  return 1;
}
// The number of C2/0009 steps that type item `id`'s line (one decoded character each; C2/FA49's task).
int CtMenuItemDescLen(int id) {
  char d[48];
  return mItemDesc(id, d, sizeof d) ? (int)strlen(d) : 0;
}
// The decoded length of string `id` of C2/FA49's table `kind`: 0 = $CC:2EB1 (the item descriptions, C2/F2F3),
// 1 = $CC:3A09 (the tech descriptions and, from $76, the tab names -- C2/BE33 / C2/BE16).
int CtMenuStrLen(const uint8_t* mem, int kind, int id) {
  char d[48];
  return kind == 1 ? CtMenuTechDesc(mem, id, d, sizeof d) : CtMenuItemDescLen(id);
}

// One list row (C2/AE65): a slot's icon, name, count and category; an empty slot is a blank row (C2/B04B BEQ).
static void mItemRowFill(const CtMenuHost* h, const uint8_t* bag, int slot, CtFrameItemRow* r) {
  memset(r, 0, sizeof *r); r->icon = -1;
  if (slot < 0 || slot >= 0xF2) return;
  int id = bag[slot];
  if (id == 0) return;
  r->id = (uint8_t)id; r->count = bag[BR_INVENTORY_COUNT - BR_INVENTORY_ID + slot];
  CtMenuItemName(h->rom, h->romLen, id, r->name, sizeof r->name);   // a blank record (ids 1B-1D ..) draws no name
  r->usable = (uint8_t)(CtMenuItemUsable(id) != 0);       // $7700[id] & 0x02 -> BG palette 2, C2/AE83
  if (h->rom && h->romLen > ROM_ITEM_NAMES + 11L * id)         // C2/B05A-B061: the whole 11-byte record $CC:0B5E + 11 id;
    r->icon = CtRomByte(h->rom, 0x400000L, (long)(ROM_ITEM_NAMES + 11L * id));   //   byte 0 = the type icon (a weapon's sword 0x20 ..;
                                                          //   FF = a blank tile)
  mCatName(h->rom, h->romLen, id, r->category, sizeof r->category);
}
// C2/B045's sprite word of target seat k: the centre in its high byte, the feet's line in its low one.
static int mItemSprWord(const CtMenuHost* h, int k) {
  if (!h->rom || h->romLen <= ROM_ITEM_PARTY_POS + 6) return 0;
  return CtRomByte(h->rom, 0x400000L, (long)(ROM_ITEM_PARTY_POS + 2 * k)) | (CtRomByte(h->rom, 0x400000L, (long)(ROM_ITEM_PARTY_POS + 1 + 2 * k)) << 8);
}
// The target overlay's members (C2/AFED) and C2/9016's pop-up numbers.
static void mItemOverlayFill(const CtMenuHost* h, const CtMenuItemState* s, CtFrameItemMenu* f) {
  f->overlay = 1;
  for (int k = 0; k < 3; k++) {
    CtFrameItemMember* o = &f->member[k];
    if (!mPanelFill(h->mem, k, &o->panel)) continue;
    int w = mItemSprWord(h, k);
    o->panel.hp = s->shown[k][0]; o->panel.mp = s->shown[k][1];
    o->pose = CtMenuSprShown(o->panel.charId); o->cx = (w >> 8) & 0xFF; o->feetY = w & 0xFF;
    // An all-party item: C2/8AD5's task (slot 6) and no nav hand. C2/8AFD steps three counters $0DA3-$0DA5 and toggles
    // bit k of $0DA0; a hand (tile 20, attr 30) is drawn for each member whose bit is clear, at its nav cell's x + 2
    // and the same y (C2/8B85 runs with A 16-bit, so C2/89FA's y - 1 is lost). menu2_item_rest.md.
    if (s->allHands >= 0 && !((s->allHands >> k) & 1)) o->hand = (CtFrameHand){ 1, MI_NAVX(0x0C + k) + 2, MI_NAVY(0x0C + k) };
  }
  // C2/9016's pop-up: every member with an amount, the digits at the member's sprite word minus the curve FF/CEBA
  if (s->popCurve < 0 || !h->rom || h->romLen <= ROM_POPUP_BOUNCE + 0x60) return;
  int dy = CtRomByte(h->rom, 0x400000L, (long)(ROM_POPUP_BOUNCE + s->popCurve));
  f->popDigits = s->popPool == 2 ? 1 : 3; f->popPal = s->popPal;
  for (int k = 0; k < 3; k++) {
    int amt = s->popAmt[k][s->popPool == 2 ? 1 : 0], w = mItemSprWord(h, k);
    if (amt < 0) continue;
    f->member[k].pop = amt; f->member[k].popX = (w >> 8) & 0xFF; f->member[k].popY = (w & 0xFF) - dy;
  }
}
// The equipment info panel (Item substate 5: C2/AB2F -> C2/AE91): the users' names (C2/AEB6: $7A00[id] & $29AF), the
// value $7E:0D4D (C2/AF0B) and the label's type (C2/8881). menu2_item_rest.md sec. 7.
static void mItemInfoFill(const CtMenuHost* h, int itemId, CtFrameItemMenu* f) {
  f->info = 1;
  int mask = ctEqMask[itemId] & h->mem[BR_RECRUITED_CHARS_MASK];                 // C2/AEB6
  for (int c = 0; c < 8 && f->userN < 7; c++)
    if (mask & (0x80 >> c)) { CtNameText(h->mem + BR_CHAR_NAME + c * 6, f->user[f->userN]); f->userN++; }
  f->infoKind = itemId < 0x5A ? 0 : itemId < 0x7B ? 1 : itemId < 0x94 ? 2 : 3;   // C2/8881
  f->infoValue = itemId < 148 ? ctEqPower[itemId] : 0;                           // $0D4D
}
// The Item screen (C2/AA34) as its widgets, drawn by menu_pic.c: the state is described in menu.h, the part in frame.h.
void CtMenuItemFill(const CtMenuHost* h, const CtMenuItemState* s, CtFrameItemMenu* f) {
  memset(f, 0, sizeof *f);
  if (h) f->windows = h->windows;
  if (h && h->weapons) f->weapons = *h->weapons;
  f->preview = s->preview;
  for (int k = 0; k < 3; k++) f->member[k].pop = -1;
  if (!h || !h->mem) return;
  const uint8_t* bag = s->bag ? s->bag : h->mem + BR_INVENTORY_ID;
  const int cell = s->cell, target = cell >= 0x0C;

  // The description box: C2/F2F3's line -- item `descId` ($0D77), the first `descN` characters C2/FA49's string
  // task has typed (one a frame from the C2/F2F3 frame on; the caller runs the task).
  if (s->descN > 0 && mItemDesc(s->descId, f->desc, sizeof f->desc) && s->descN < (int)strlen(f->desc)) f->desc[s->descN] = 0;

  // The rows, direct-indexed (C2/AE43). C2/AC8A's slide has 11 bands (10 rows + the incoming one drawn at $344A),
  // `scroll` already the new window.
  f->slide = s->slideO;
  f->row0 = s->slideO < 0 ? -1 : 0;
  f->rowN = s->slideO ? CT_ITEM_ROWS + 1 : s->noRows ? 0 : CT_ITEM_ROWS;
  int first = s->slideO > 0 ? s->scroll - 1 : s->scroll;
  for (int k = 0; k < f->rowN; k++) mItemRowFill(h, bag, first + k, &f->row[k]);

  // The pinned item's blinking hand (the Move source $0F00, a separate OAM sprite $0774, C2/89FA): anchored to the
  // picked row, 4 on / 4 off, offset (+2,-1) from the nav hand.
  if (!target && s->picked >= 0 && s->pinnedOn) {
    int prow = s->picked - s->scroll;
    int dy = s->slideO ? (s->slideO > 0 ? 12 - s->slideO : -12 - s->slideO) : 0;   // $0D9E: +-12 less $0D22 a step (C2/ACD0)
    if (prow >= 0 && prow < CT_ITEM_ROWS) f->pinned = (CtFrameHand){ 1, MI_NAVX(prow) + 2, MI_NAVY(prow) - 1 + dy };
  }
  // The nav hand, record[cell] of FF/B53E: on a list row, on a label (C2/AA4A: 0x0A = (40,31), 0x0B = (136,31)) or on a
  // target (C2/B17F: 0x0C-0x0E = (120, 99 + 40k), from the A on -- C2/B18B $54 := 0C -- through C2/AF42's two build
  // frames too).
  if (cell >= 0 && cell < 0x0C + 3 && s->navHand)
    f->nav = (CtFrameHand){ 1, MI_NAVX(cell), MI_NAVY(cell) };
  // The scrollbar (C2/8BB8, task slot 4). C2/8C0B parks both arrows when $0D94 is zero; the ribbon's preview does not
  // stage $0D92..$0D9A, so `cell < 0` stands in for that gate. menu2_item_rest.md.
  if (!target && cell >= 0) CtMenuScrollbarFill(h->mem, &f->bar);

  if (s->info >= 0 && s->info <= 0xF1) mItemInfoFill(h, s->info, f);
  if (s->overlay) mItemOverlayFill(h, s, f);
}

// The party-exchange swap, C2/C70C: $2980,X and $2980,Y exchanged through $00, X = $0F00 and Y = $0F01 the two picked
// roster slots. The indexes are 8-bit over $2980..$2988, so a reserve <-> active exchange is the same swap.
// menu2_form_screen.md.
void CtMenuFormSwap(uint8_t* mem, int a, int b) {
  if (!mem || a < 0 || a > 8 || b < 0 || b > 8) return;
  uint8_t t = mem[BR_PARTY_CHAR_ID + a];                       // C2/C712 LDA $2980,X / STA $00
  mem[BR_PARTY_CHAR_ID + a] = mem[BR_PARTY_CHAR_ID + b];                 // C2/C71A LDA $2980,Y / C2/C71D STA $2980,X
  mem[BR_PARTY_CHAR_ID + b] = t;                               // C2/C720 LDA $00     / C2/C722 STA $2980,Y
}

void CtMenuFormRoster(const uint8_t* mem, const uint8_t* glb, int* activeFree, int* reserveN) {
  int free_ = 0, res = 0;
  if (mem) {
    for (int i = 0; i < 3; i++) {                      // C2/CD4A-CD72, the active party
      uint8_t a = mem[BR_PARTY_CHAR_ID + i];
      if (a & 0x80) continue;                          // C2/CD4F BMI: empty slot, no panel entry
      free_++;                                         // C2/CD51 INC $0F0B
      uint8_t lock = glb ? glb[B7_PARTY_LOCKED] : 0;            // C2/CD55 LDA $7F01DF (the $7F0000 flag page)
      if (lock & MFORM_LOCKMASK(a)) free_--;           // C2/CD59-CD5F: locked -> DEC $0F0B
    }
    if (mem[MR_FORM_RESERVE_OFF] == 0)                              // C2/CD72 LDA $0D36 / BNE: skip the reserve scan
      for (int x = 3; x < 9; x++)                      // C2/CD81-CD8D: $2983..$2988
        if (!(mem[BR_PARTY_CHAR_ID + x] & 0x80)) res++;          // C2/CD96 STY $0F0C
  }
  if (activeFree) *activeFree = free_;
  if (reserveN)   *reserveN   = res;
}

// C2/CD2B's output, the panel array $7E:0F02..$0F0A: 0x80 = an empty slot, 0x40|i = a member locked by the story
// ($7F:01DF & (0x80 >> charId)), i = selectable. $0D36 is 0xFF for the whole X menu (C2/989E), so entries 3..8 stay
// 0x80; the reserves belong to screen $07 (C2/C7A6). menu2_form_screen.md.
void CtMenuFormPanels(const uint8_t* mem, const uint8_t* glb, uint8_t* panel9) {
  if (!panel9) return;
  for (int i = 0; i < 9; i++) panel9[i] = 0x80;
  if (!mem) return;
  // C2/CD43-CD6A runs two cursors: $00 is the roster slot and Y the panel position, advanced only for an occupied
  // slot (C2/CD4F BMI skips the STA/INY). So the list is compacted: the value is the roster slot, the position the
  // count of occupied slots so far. Field op 0xD6 (C0/3A07) can leave a hole by writing #80 into a slot in place.
  int y = 0;
  for (int i = 0; i < 3; i++) {
    uint8_t a = mem[BR_PARTY_CHAR_ID + i];
    if (a & 0x80) continue;                            // C2/CD4F BMI: empty, Y not advanced
    uint8_t lock = glb ? glb[B7_PARTY_LOCKED] : 0;
    panel9[y++] = (uint8_t)((lock & MFORM_LOCKMASK(a)) ? (0x40 | i) : i); // C2/CD64: value = slot, position = Y
  }
}

// C2/C632: the gate. 1 = the ROM opens screen 5; 0 = it refuses and returns to the ribbon.
int CtMenuFormCanOpen(const uint8_t* mem, const uint8_t* glb) {
  int f = 0, r = 0;
  CtMenuFormRoster(mem, glb, &f, &r);
  return (f + r) >= 2;
}

// The Save screen's entry gate (C2/CEDC + C2/9875, menu_open_items.md 4.1): $0D34 = 0 on the overworld ($0100 >= 0x1F0)
// or on a save point ($7F01CE bit 15), else 0xFFFF; C2/CEDC refuses when bit 6 of $0D34 | $0294 | $0299 | $029E is set.
// $0D34 is computed here, not read: C2/9875 rewrites it at every open.
int CtMenuSaveCanOpen(const uint8_t* mem, const uint8_t* glb) {
  if (!mem) return 0;
  int loc = mem[MR_FIELD_LOCATION] | (mem[MR_FIELD_LOCATION + 1] << 8);            // C2/98A1 LDA $0100 (the location word)
  int savePt = glb ? (glb[B7_MENU_RULES] & 0x80) : 0;           // C2/98AC $7F01CE bit15 = byte $01CF bit7
  int d34 = (loc >= 0x01F0) ? 0x00 : (savePt ? 0x00 : 0xFF);
  int v = d34 | mem[WR_EPOCH_FLAGS] | mem[0x0299] | mem[WR_DACTYL_FLAGS]; // C2/CEDC LDA $0D34 / ORA / ORA / ORA
  return (v & 0x40) == 0;                                // C2/CEE8 AND #$40 / BEQ -> open
}

// The stored-description table's shape, for --desctest: the entry count and how many the ROM fills. ctItemDesc lives
// in this translation unit only.
int CtMenuDescTable(int* nonEmptyOut) {
  int n = (int)(sizeof ctItemDesc / sizeof ctItemDesc[0]), ne = 0;
  for (int k = 0; k < n; k++) if (ctItemDesc[k][0]) ne++;
  if (nonEmptyOut) *nonEmptyOut = ne;
  return n;
}

// The gear description line: the same stored table as an item's ($CC:2EB1, one id space; see mItemDesc). Its words
// are the ROM's (Vigor/Strike/Magic/Speed); the bonus mask (ctEqBonusIdx/ctEqBonusSet) is the source of the effect,
// not of the text. Returns the length written, 0 if this id has no line.
int CtMenuEquipDesc(int id, char* out, int cap) {
  if (out && cap > 0) out[0] = 0;
  if (!out || cap <= 0 || id < 0 || id >= (int)(sizeof ctItemDesc / sizeof ctItemDesc[0])) return 0;
  if (!ctItemDesc[id][0]) return 0;
  snprintf(out, (size_t)cap, "%s", ctItemDesc[id]);
  return (int)strlen(out);
}
// The party art carries each pixel's OBJ colour index in its alpha byte (the host's compose). Colours 1-12 are the
// character's own ($E4; FF/F628 halves them for a dim), 13-15 its weapon's: C2/F5ED loads them from $D1 by the sheet's
// +0x29 when a screen runs C2/F5A7, and until then they hold what the menu's init left (black, the art's own).
// The X menu's screens that run C2/F5A7 in their build (Item C2/AE0A, Tech C2/B8EF, Form C2/CA21 / CB0A) load
// them for all seven characters; the menu's init leaves them black again. CtMenuWeaponPal(h, 1, o) is that second loop of
// C2/F5A7 (the weapon = the sheet's +0x29 now), (h, 0, o) the init. menu2_party_sprites.md.
void CtMenuWeaponPal(const CtMenuHost* h, int on, CtFrameMenuWeapons* o) {
  o->on = 0;
  if (!on || !h || !h->mem || !h->rom || h->romLen <= ROM_WEAPON_COLOUR_INDEX + 0x100) return;
  for (int c = 0; c < 7; c++) {
    int wpn = h->mem[BR_CHAR_SHEET + c * 0x50 + 0x29];
    long a = ROM_BANK_D1 + 0x4B00 + 6L * CtRomByte(h->rom, 0x400000L, (long)(ROM_WEAPON_COLOUR_INDEX + wpn));   // C2/F5ED: $D1:4B00 + 6 * CD:6CEC[weapon]
    for (int k = 0; k < 3; k++)
      o->colour[c][k] = (a + 2 * k + 1 < h->romLen) ? (uint16_t)(CtRomByte(h->rom, 0x400000L, (long)(a + 2 * k)) | (CtRomByte(h->rom, 0x400000L, (long)(a + 2 * k + 1)) << 8)) : 0;
  }
  o->on = 1;
}
// The Form panel geometry, in one place so a probe grades what the renderer uses: the text column and the sprite
// anchor C2/CE6E gives each panel.
void CtMenuFormGeom(int panel, int* textX, int* feetY, int* centreX) {
  if (textX)   *textX   = MP_X + MFORM_INSET;        // x 72 = tile col 9
  if (feetY)   *feetY   = 56 + panel * MP_PITCH;     // C2/CE6E[$12 + 2*panel] low byte: 56 / 104 / 152
  if (centreX) *centreX = 168;                       //   ... high byte, 0xA8, the same for all three
}
// (the Save screen and its overwrite prompt: menu_save.c, menu_save_pic.c)

// (the load screen: menu mode 0, screen $0E: menu_load.c)

// (the shop: menu mode 2, screen $0C: menu_shop.c)
