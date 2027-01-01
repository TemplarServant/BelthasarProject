// menu_config.c -- the Config screen (menu screen 4) and its toggle machine, out of menu.c (D8).
#include <string.h>
#include "rom_tables.h"
#include "romview.h"
#include <stdio.h>
#include <stdlib.h>   // atoi (config number-strip values)
#include "menu.h"
#include "lz.h"            // ct_lz_decompress_bounded: the exchange's BG3 characters (FF/F677's C3/0002)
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
#include "tables/menu_itemoverlay.h" // the Item target overlay's BG2 window cells ($FF:C0A6, captured from VRAM)
#include "tables/menu_itemdetail.h" // Item screen: the grey selection hand cursor (OBJ tile 0x20, pal0, RGBA)
#include "tables/menu_tech.h"     // Tech screen Single/Dual/Triple category tabs (BG1 tiles 0x164-0x16F)
#include "tables/menu_romdata.h" // baked menu ROM data (item/tech names, tech tables, config, categories)
#include "tables/menu_itemuse.h" // baked item-menu Use/Organize data ($7700 props + $CC effect tables)
#include "tables/menu_equip.h"   // baked equip data: the $7A00/$7B00/$7C00 item pages + the bonus/stat tables
#include "tables/menu_techrom.h" // baked tech data: the 37-group boundary/mask tables + the MP index page
#include "menu_priv.h"   // the helpers menu.c shares with the menu_*.c files
#include "menu_priv.h"
#include "menu_ram.h"
#include "bank7f_ram.h"
#include "field_ram.h"
#include "battle_ram.h"


// ---------------------------------------------------------- Screen 4 = Config (menu2_config_toggles.md)
// The bottom bar (C2/C4BC): name = masterTable[cursor], value = masterTable[$0D86[cellRam[cursor]] + cellBase[cursor]]
// (-> $0DCF); masterTable = the pointer table at FF/D3FE, cellRam = C2/C4F9, cellBase = C2/C505. The port draws the
// settings as a text list rather than the ROM's icon grid.
#define ROM_CFG_CELLRAM  0x02C4F9u   /* C2/C4F9, per-cell offset into the unpacked config bytes (12) */
#define ROM_CFG_CELLBASE 0x02C505u   /* C2/C505, per-cell value-string base index (12) */
#define ROM_CFG_STRTAB   0x03FD3FEu  /* FF/D3FE, master string pointer table (16-bit LE, bank-FF rel) */
#define CFG_PACKED       0x2990      /* $7E2990-92, the persistent packed config (3 bytes, save data) */
#define CFG_WORK         0x0D86      /* $7E0D86-91, the 12 working bytes (C2/92F4 unpack; menu lifetime) */
#define CFG_MIRROR       0x0F09      /* $7E0F09-12, the checkbox mirror; +4/+5/+6 are the sub-mode flags */
#define CFG_BTN_WORK     0x0F00      /* $7E0F00-08, the editor's working copy (C2/C11D MVN) */
#define CFG_BTN_MERGED   0x2993      /* $7E2993-9B, the live merged map the game reads (C2/C54F) */
#define ROM_CFG_NAV      0x3FB5A0u   /* FF/B5A0, the 21x6 cursor graph, copied to $7E:9380 */
#define ROM_CFG_BTNCYCLE 0x02C207u   /* C2/C207, the assignable-button cycle order, FF-terminated (7) */
#define ROM_CFG_ROWIDX   0x02C2BDu  /* C2/C2BD, row -> map index (identity 00..07) */
#define ROM_CFG_CONFLICT 0x02C2C5u   /* C2/C2C5, per-row conflict-list pointer table (16-bit LE, bank C2) */
#define CFG_NAV_RAM      0x9380      /* $7E9380, where the screen builder puts the nav table */

// Unpack the packed config $7E2990-92 into the 12 working bytes as C2/92F4 does, into `out`: the fallback for a
// caller that renders before the menu has opened (the working copy at $0D86 is not set up then).
static void mCfgUnpack(const uint8_t* mem, uint8_t out[12]) {
  for (int i = 0; i < 12; i++) out[i] = 0;
  if (!mem) return;
  uint8_t a = mem[CFG_PACKED], b = mem[CFG_PACKED + 1], c = mem[CFG_PACKED + 2];
  out[0x00] = (a >> 3) & 1;      // $0D86 = $2990 bit3          (ROL chain C2/9308-931C)
  out[0x01] = (a >> 4) & 1;      // $0D87 = $2990 bit4
  out[0x02] = (a >> 5) & 1;      // $0D88 = $2990 bit5
  out[0x03] = (a >> 6) & 1;      // $0D89 = $2990 bit6
  out[0x04] = c & 3;             // $0D8A = $2992 & 3           (C2/9345)
  out[0x05] = a & 7;             // $0D8B = $2990 & 7           (C2/931F)
  out[0x06] = b & 7;             // $0D8C = $2991 & 7           (C2/9327)
  out[0x07] = (b >> 6) & 1;      // $0D8D = $2991 bit6          (C2/933D ROL chain)
  out[0x08] = (b >> 7) & 1;      // $0D8E = $2991 bit7
  out[0x09] = (a >> 7) & 1;      // $0D8F = $2990 bit7
  out[0x0A] = (b >> 3) & 7;      // $0D90 = $2991 bits3-5       (C2/9332)
  out[0x0B] = 0;                 // $0D91 = not in packed source (stays 0 -> "Battle Speed" blank)
}

// Decode one config string: masterTable[strIdx] -> a NUL-terminated CT string at FF/D462+.
static int mCfgStr(const uint8_t* rom, long romLen, int strIdx, char* out, int cap) {
  (void)rom; (void)romLen;                           // the config strings are baked into ctRomCfg
  if (out && cap > 0) out[0] = 0;
  if (cap < 2 || strIdx < 0) return 0;
  long pe = (long)ROM_CFG_STRTAB + (long)strIdx * 2;
  unsigned p = mnuRom(pe) | (mnuRom(pe + 1) << 8);
  long so = (long)ROM_BANK_FF + p;
  int w = 0;
  for (int i = 0; i < 24; i++) {
    uint8_t c = mnuRom(so + i);
    if (c == 0x00) break;                            // NUL terminator
    char ch;
    if      (c >= 0xA0 && c <= 0xB9) ch = (char)('A' + c - 0xA0);
    else if (c >= 0xBA && c <= 0xD3) ch = (char)('a' + c - 0xBA);
    else if (c >= 0xD4 && c <= 0xDD) ch = (char)('0' + c - 0xD4);
    else if (c == 0xDF)             ch = '?';        // the font's '?' ("Save Menu Cursor?", cells 2-4)
    else if (c == 0xE0)             ch = '/';
    else if (c == 0xE7)             ch = '\'';
    else if (c == 0xE8)             ch = '.';
    else if (c == 0xEF)             ch = ' ';
    else                            continue;        // unmapped: skip
    if (w < cap - 1) out[w++] = ch;
  }
  out[w] = 0;
  return w;
}

int CtMenuConfigItem(const CtMenuHost* h, int idx, char* name, int nameCap, char* val, int valCap) {
  if (name && nameCap > 0) name[0] = 0;
  if (val && valCap > 0) val[0] = 0;
  if (!h || idx < 0 || idx >= CT_MENU_CONFIG_COUNT) return 0;   // the tables are baked into menu_romdata.h
  mCfgStr(NULL, 0, idx, name, nameCap);              // name = masterTable[idx] (C2/C4BC cursor name)
  { int off  = mnuRom(ROM_CFG_CELLRAM + idx) & 0x0F; // which config byte (C2/C4F9[cursor], 0..0x0B)
    int base = mnuRom(ROM_CFG_CELLBASE + idx);       // value-string base  (C2/C505[cursor])
    // The live working byte: C2/C4BC reads `$0D86,Y`, and those twelve bytes are the only copy the screen edits (the
    // packed $2990-92 is written once, by the B-exit pack C2/934F). The packed bytes are the fallback for a caller
    // that renders without opening the menu.
    uint8_t fallback[12]; int cv;
    if (h->mem && (h->mem[CFG_WORK] | h->mem[CFG_WORK + 1] | h->mem[CFG_WORK + 5] | h->mem[CFG_WORK + 6]
                   | h->mem[CFG_WORK + 9] | h->mem[CFG_WORK + 10] | h->mem[CFG_WORK + 3])) cv = h->mem[CFG_WORK + off];
    else { mCfgUnpack(h->mem, fallback); cv = fallback[off]; }
    mCfgStr(NULL, 0, base + cv, val, valCap);         // value = masterTable[base + configByte] (-> $0DCF)
  }
  return 1;
}

int CtMenuConfigBarStr(int strIdx, char* out, int cap) {
  if (out && cap > 0) out[0] = 0;
  if (!out || cap <= 0 || strIdx < 0) return 0;
  return mCfgStr(NULL, 0, strIdx, out, cap);
}

// ---- Config (screen 4), the toggle machine (disasm/notes/menu2_config_toggles.md) ----
// Substate 1 (C2/BF45) runs the mover C2/E9E2, decodes A/B (C2/E984) and dispatches the cell through C2/BFD4's 12-entry
// table ($BFFF): nine two-state toggles, three 8-step cycles ($0D8B/$0D8C/$0D90, C2/C164), the 3-option row $0D8A
// (substate 3) and the button editor $0D87 (substate 2).

void CtMenuConfigUnpack(uint8_t* mem) {                 // C2/92F4, from the menu open C2/8133
  if (!mem) return;
  for (int i = 0; i < 12; i++) mem[CFG_WORK + i] = 0;   // C2/92FA: an overlapping MVN clears $0D86..$0D91
  uint8_t a = mem[CFG_PACKED], b = mem[CFG_PACKED + 1], d = mem[CFG_PACKED + 2];
  mem[CFG_WORK + 0x09] = (uint8_t)((a >> 7) & 1);       // ROL chain C2/9308-931C, top bit first
  mem[CFG_WORK + 0x03] = (uint8_t)((a >> 6) & 1);
  mem[CFG_WORK + 0x02] = (uint8_t)((a >> 5) & 1);
  mem[CFG_WORK + 0x01] = (uint8_t)((a >> 4) & 1);
  mem[CFG_WORK + 0x00] = (uint8_t)((a >> 3) & 1);
  mem[CFG_WORK + 0x05] = (uint8_t)(a & 7);              // C2/931F $0D8B
  mem[CFG_WORK + 0x06] = (uint8_t)(b & 7);              // C2/9327 $0D8C
  mem[CFG_WORK + 0x0A] = (uint8_t)((b >> 3) & 7);       // C2/9332 $0D90
  mem[CFG_WORK + 0x08] = (uint8_t)((b >> 7) & 1);       // C2/933D ROL chain
  mem[CFG_WORK + 0x07] = (uint8_t)((b >> 6) & 1);
  mem[CFG_WORK + 0x04] = (uint8_t)(d & 3);              // C2/9345 $0D8A
}

void CtMenuConfigPack(uint8_t* mem) {                   // C2/934F, from the B-exit C2/BF67
  if (!mem) return;
  const uint8_t* w = mem + CFG_WORK;
  mem[CFG_PACKED]     = (uint8_t)((w[0x09] << 7) | (w[0x03] << 6) | (w[0x02] << 5)
                                | (w[0x01] << 4) | (w[0x00] << 3) | (w[0x05] & 7));
  mem[CFG_PACKED + 1] = (uint8_t)((w[0x08] << 7) | (w[0x07] << 6) | ((w[0x0A] & 7) << 3) | (w[0x06] & 7));
  mem[CFG_PACKED + 2] = (uint8_t)(w[0x04] & 3);
}

// The button map's six rows in the menu's BG tilemap buffer $7E:2E00 (C2:C5A7: 0374 03F4 0474 04F4 0574 05F4 -- tile
// column 26, a row every two tile rows): the label word at +0, then +2 / +4 = the "-> new" pair C2/C5C7 lays.
#define CFG_LABEL_BUF 0x2E00
static unsigned cfgLabelOff(int row) {
  return (unsigned)mnuRom(ROM_CFG_BUTTON_ROW_CELLS + (unsigned)row * 2) | ((unsigned)mnuRom(ROM_CFG_BUTTON_ROW_CELLS + 1 + (unsigned)row * 2) << 8);
}
static void cfgPutWord(uint8_t* mem, unsigned a, unsigned w) { mem[a] = (uint8_t)w; mem[a + 1] = (uint8_t)(w >> 8); }
// C2/C5B3: a single-bit mask -> its glyph word: SEC, then INX INX / ROL A until the carry comes out (8-bit A), and the
// word at FF/D554,X (A0 'A', B7 'X', AB 'L', B1 'R', A1 'B', B8 'Y', B2 'S' for bits 7..1).
static unsigned cfgMaskGlyph(int mask) {
  unsigned a = (unsigned)mask & 0xFF, c = 1, x = 0xFFFE;
  do { x = (x + 2) & 0xFFFF; unsigned out = a >> 7; a = ((a << 1) | c) & 0xFF; c = out; } while (!c);
  return (unsigned)mnuRom(ROM_BUTTON_GLYPHS + x) | ((unsigned)mnuRom(ROM_BUTTON_GLYPHS + 1 + x) << 8);
}
// C2/C57A: the six labels from the live map $2993+0..5, and the two words after each blanked (00FF).
static void cfgLabels(uint8_t* mem) {
  for (int row = 0; row < 6; row++) {
    unsigned y = CFG_LABEL_BUF + cfgLabelOff(row);
    cfgPutWord(mem, y, cfgMaskGlyph(mem[CFG_BTN_MERGED + row]));
    cfgPutWord(mem, y + 2, 0x00FF); cfgPutWord(mem, y + 4, 0x00FF);
  }
}
// C2/C5C7 (the tail of an assignment, C2/C237 JMP): every row whose working mask differs from the committed map
// ($0408.. copied to $9890.., the row being edited forced to FF so it always differs) gets tile 31 (the arrow) and the
// working mask's glyph after its label; the others get FFFF twice.
static void cfgMarkChanges(uint8_t* mem, int editRow) {
  for (int i = 0; i < 8; i++) mem[MR_COPY_LIST + i] = mem[MR_CUSTOM_BUTTON_MAP + i];   // C2/C5CA MVN, 8 bytes
  mem[MR_COPY_LIST + editRow] = 0xFF;                                         // C2/C5E3
  for (int row = 5; row >= 0; row--) {                                  // C2/C5D6 $00 = 5 .. DEC / BPL
    int m = mem[CFG_BTN_WORK + row];
    unsigned w = (m == mem[MR_COPY_LIST + row]) ? 0xFFFF : 0x0031;
    unsigned y = CFG_LABEL_BUF + cfgLabelOff(row);
    cfgPutWord(mem, y + 2, w); cfgPutWord(mem, y + 4, w);
    if (w != 0xFFFF) cfgPutWord(mem, y + 4, cfgMaskGlyph(m));
  }
}

const uint8_t* CtMenuFontOverlayC9FC(void) { return ctMenuFontC9FC; }

void CtMenuListWindow(uint8_t* mem, int page, int count, unsigned dividend) {
  if (!mem) return;
  page &= 0xFF; count &= 0xFF;
  mem[MR_LIST_PAGE_ROWS] = (uint8_t)page;                          // 2EA84 LDA $00 / STA $0DD8
  int a = count - page;                                 // 2EA89 TYA / SEC / SBC $00
  uint8_t div = (uint8_t)a;                             // 2EA8D STA $4206 (the 8-bit divisor, as written)
  int n = page, range = div;                            // 2EA91 STA $01
  if (a < 0) { range = 0; n = count; }                  // 2EA93 BCS / STZ $01 / STY $00
  mem[MR_LIST_LAST_CELL] = (uint8_t)((n ? n - 1 : 0) + mem[MR_LIST_FIRST_CELL]);   // 2EA99 LDA $00 / BEQ / DEC A / CLC / ADC $0DDB
  mem[MR_LIST_SCROLL_RANGE] = mem[MR_SCROLLBAR_MAX] = mem[MR_LIST_SCROLL_RANGE_PAGER] = (uint8_t)range;   // 2EAA5
  unsigned q = div ? (dividend & 0xFFFF) / div : 0xFFFF;   // $4214 (a divide by 0 gives FFFF)
  mem[MR_SCROLLBAR_STEP] = (uint8_t)q; mem[MR_SCROLLBAR_STEP + 1] = (uint8_t)(q >> 8);   // 2EAB1 LDA $004214 / STA $0D98
}

int CtMenuListPage(uint8_t* mem, int pageBits, int* cell) {
  if (!mem || !(pageBits & 3)) return 0;               // 293C2 LDA $0D1D / AND #03 / BEQ
  int s = mem[MR_LIST_PAGE_SCROLL], a;
  if (pageBits & 2) {                                   // bit1 (R): a page back
    a = (s - mem[MR_LIST_PAGE_ROWS]) & 0xFF;                       // 293CD SBC $0DD8 (8-bit)
    if (!(a < mem[MR_LIST_SCROLL_RANGE_PAGER])) { if (cell) *cell = mem[MR_LIST_FIRST_CELL]; a = 0; }   // 293D4 CMP $0DDA / BCC; $54 := $0DDB
  } else {                                              // bit0 (L): a page on
    a = s + mem[MR_LIST_PAGE_ROWS];                                // 293E2 ADC $0DD8 / BCS
    if (a > 0xFF || !(a < mem[MR_LIST_SCROLL_RANGE_PAGER])) { if (cell) *cell = mem[MR_LIST_LAST_CELL]; a = mem[MR_LIST_SCROLL_RANGE_PAGER]; }   // $54 := $0DDC
  }
  if (a == s) return 0;                                 // 293F8 CMP $0DD9 / BEQ
  mem[MR_LIST_PAGE_SCROLL] = (uint8_t)a; mem[MR_SCROLLBAR_POS] = (uint8_t)a; mem[MR_CURSOR_CELL_BEFORE] = 0xFF;   // 293FD
  return 1;
}

void CtMenuListSlideSeed(uint8_t* mem, int dir) {
  mem[MR_SLIDE_STEP] = (uint8_t)(3 * dir);                                     // 2EC1E STX $0D22
  mem[MR_SLIDE_COUNTER] = 4;                                                   // 2EC27 STX $0D24
  if (mem[FR_PAD_REPEAT_COUNT] == 5) mem[FR_PAD_REPEAT_COUNT] = 4;             // 2EC2A-2EC33
}

// C2/8BB8, the scrollbar task (slot 4): the up and down triangles (tile 22, attr 30 / B0) at X = $0D92, the up one at Y
// = $0D93 + hi($0D95 x $0D98) + lo($0D95 x $0D99) and the down one 8 below, on the blink's on phase ($0D97 bit 0) with
// $0D9A clear and $0D94 != 0; no up arrow at scroll 0, no down arrow once $0D95 >= $0D94. The caller draws this while
// the task lives. menu2_equip_change.md.
void CtMenuScrollbarFill(const uint8_t* m, CtFrameScrollbar* f) {
  memset(f, 0, sizeof *f);
  if (!m || !(m[MR_SCROLLBAR_BLINK_PHASE] & 1) || m[MR_SCROLLBAR_HIDE] || !m[MR_SCROLLBAR_MAX]) return;   // 28BD0 / 28BD6 / 28C0B
  unsigned s = m[MR_SCROLLBAR_POS];
  unsigned a = ((s * m[MR_SCROLLBAR_STEP]) >> 8) & 0xFF;           // 28BF0 PLA: hi(scroll x step.lo)
  a += m[MR_SCROLLBAR_Y_BASE];                                      // 28BFC CLC / ADC $0D93
  unsigned c = a >> 8; a &= 0xFF;
  a += ((s * m[MR_SCROLLBAR_STEP + 1]) & 0xFF) + c;                    // ADC $4216: lo(scroll x step.hi)
  c = a >> 8; a &= 0xFF;
  f->x = m[MR_SCROLLBAR_X]; f->yUp = (int)a; f->yDown = (int)((a + 8 + c) & 0xFF);   // 28C07 ADC #08
  f->down = s < m[MR_SCROLLBAR_MAX];                                // 28C1A / 28C1F: OAM 31
  f->up = s != 0;                                                   // 28C10 / 28C15: OAM 30
}

void CtMenuRosterLists(uint8_t* mem) {
  if (!mem) return;
  for (int i = 0; i < 9; i++) mem[MR_ROSTER_CHAR + i] = 0xFF;   // C2/8115: $0D5F..$0D67 := FF
  int y = 0; mem[MR_ACTIVE_MEMBER_COUNT] = 0; mem[MR_ROSTER_MEMBER_COUNT] = 0;          // C2/816D STX $73 / STX $75
  for (int x = 0; x < 9; x++) {                         // C2/8174 LDA $2980,X / BMI skip
    if (mem[BR_PARTY_CHAR_ID + x] & 0x80) continue;
    mem[MR_ROSTER_CHAR + y] = mem[BR_PARTY_CHAR_ID + x]; mem[MR_ROSTER_SLOT + y] = (uint8_t)x; y++;
    if (x < 3) mem[MR_ACTIVE_MEMBER_COUNT]++;                           // C2/8182 CPX #03 / BCS / INC $73
    mem[MR_ROSTER_MEMBER_COUNT]++;                                      // C2/8187 INC $75
  }
  // FF/F813: the list is the active party -- or the whole roster once $7F:0000 >= 0x49 with $7F:00BA bit0 clear
  int n = mem[MR_ACTIVE_MEMBER_COUNT];
  if (mem[B7_IMAGE(B7_STORYLINE)] >= 0x49 && !(mem[B7_IMAGE(B7_STOLEN_FLAGS)] & 1)) n = mem[MR_ROSTER_MEMBER_COUNT];
  mem[MR_MEMBER_LIST_COUNT] = (uint8_t)n; mem[MR_MEMBER_LIST_COUNT + 1] = 0;             // FF/F82A STX $85 / STZ $86
}

// C2/C3E4: the ten checkboxes into the tilemap buffer: for i = 9..0 the 2x2 block at C2:C41B[i] (+0, +2, +40, +42)
// gets tiles $1530.. + 4 * ((C2:C42F[i] ^ $0F09[i]) & 1). Run by C2/BFD4 after the cell's handler and by the screen
// build (C2/C340), not by the substate-3 / substate-2 handlers, so leaving the 3-option row (C2/BFC5 clears $0F0D)
// shows the old mark until the next frame's C2/BFD4 redraws it.
static unsigned cfgBoxAddr(int i) {
  return (unsigned)mnuRom(ROM_CFG_CHECKBOX_CELLS + (unsigned)i * 2) | ((unsigned)mnuRom(ROM_CFG_CHECKBOX_CELLS + 1 + (unsigned)i * 2) << 8);
}
static void cfgCheckboxes(uint8_t* mem) {
  for (int i = 9; i >= 0; i--) {
    unsigned y = cfgBoxAddr(i);
    unsigned t = 0x1530u + 4u * ((unsigned)(mnuRom(ROM_CFG_CHECKBOX_POLARITY + (unsigned)i) ^ mem[CFG_MIRROR + i]) & 1u);
    cfgPutWord(mem, y, t); cfgPutWord(mem, y + 2, t + 1); cfgPutWord(mem, y + 0x40, t + 2); cfgPutWord(mem, y + 0x42, t + 3);
  }
}

void CtMenuConfigRebuildLive(uint8_t* mem) {            // C2/C54F = C2/C555 + C2/C57A
  if (!mem) return;
  for (int i = 0; i < 9; i++)                           // ROM defaults C2/FCA9 -> $2993..$299B
    mem[CFG_BTN_MERGED + i] = mnuRom(ROM_CFG_DEFAULT + 3 + i);
  if (mem[CFG_WORK + 0x01])                             // Control Pad == Custom -> the player's map wins
    for (int i = 0; i < 9; i++) mem[CFG_BTN_MERGED + i] = mem[MR_CUSTOM_BUTTON_MAP + i];
  cfgLabels(mem);                                       // C2/C552 JMP C2/C57A
}

void CtMenuConfigDefaults(uint8_t* mem) {               // C2/95D4..C2/960A (a new game)
  if (!mem) return;
  for (int i = 0; i < 12; i++) mem[CFG_PACKED + i] = mnuRom(ROM_CFG_DEFAULT + i);
  for (int i = 0; i < 9; i++)  mem[MR_CUSTOM_BUTTON_MAP + i] = mnuRom(ROM_CFG_DEFAULT + 3 + i);
}

void CtMenuConfigBuild(uint8_t* mem) {                  // C2/C3B5 (nav copy) + C2/C43A (mirror)
  if (!mem) return;
  for (int i = 0; i < CT_MENU_CONFIG_CELLS * 6; i++)    // FF/B5A0 -> $7E:9380, verbatim
    mem[CFG_NAV_RAM + i] = mnuRom(ROM_CFG_NAV + i);
  for (int i = 0; i < 10; i++) mem[CFG_MIRROR + i] = mem[CFG_WORK + i];   // $0D86..$0D8F -> $0F09..$0F12
  mem[CFG_MIRROR + 4] = 0; mem[CFG_MIRROR + 5] = 0; mem[CFG_MIRROR + 6] = 0;  // the three sub-mode flags
  mem[MR_NAV_FREEZE] = 0;                                      // the cursor freeze (cell 6's edit mode) starts clear
  cfgCheckboxes(mem);                                   // C2/C340 JSR C2/C3E4
  cfgLabels(mem);                                       // C2/C349 JSR C2/C57A: the labels alone, the live map as it stands
}

int CtMenuConfigNav(const uint8_t* mem, int cell, int dir) {
  if (!mem || cell < 0 || cell >= CT_MENU_CONFIG_CELLS || dir < 0 || dir > 3) return cell;
  static const int off[4] = { 5, 4, 3, 2 };             // C2/EA1F: dir 0 Right=+5, 1 Left=+4, 2 Down=+3, 3 Up=+2
  int n = mem[CFG_NAV_RAM + cell * 6 + off[dir]];
  return (n < CT_MENU_CONFIG_CELLS) ? n : cell;
}

void CtMenuConfigCellPos(const uint8_t* mem, int cell, int* x, int* y) {
  int cx = 8, cy = 27;
  if (mem && cell >= 0 && cell < CT_MENU_CONFIG_CELLS) {
    cx = mem[CFG_NAV_RAM + cell * 6 + 0]; cy = mem[CFG_NAV_RAM + cell * 6 + 1];
  }
  if (x) *x = cx; if (y) *y = cy;
}

// C2/C164: cycle a byte 0..7 with Left/Right, wrapping both ways. Up/Down fall through to the nav table (`$5A & 3 ==
// 0` -> the routine does nothing), which is how cells 10/11 let Up/Down swap strips.
static void cfgCycle(uint8_t* mem, int addr, int dirBits, CtMenuConfigIO* io) {
  int d = dirBits & 3;                                   // bit0 = Right, bit1 = Left
  if (!d) return;
  int v = mem[addr];
  v = (d & 1) ? (v + 1) : (v - 1);                       // C2/C16F..C175
  mem[addr] = (uint8_t)(v & 7);                          // C2/C177 AND #07
  io->blip = 1;                                          // C2/C17F
}

// C2/C26C: the conflict pass. Every row in `row`'s list that holds the new mask inherits the old (live) one, and $04
// records the last row that had to give it up.
static void cfgConflict(uint8_t* mem, int row, int newMask, int* lastSwapped) {
  int y = mnuRom(ROM_CFG_ROWIDX + row);                  // C2/C23A: row -> map index (identity 00..07)
  mem[CFG_BTN_WORK + y] = (uint8_t)newMask;              // the assignment
  int oldMask = mem[CFG_BTN_MERGED + y];                 // C2/C247 LDA $2993,Y = the live mask it had
  unsigned pe = ROM_CFG_CONFLICT + (unsigned)row * 2;
  unsigned lp = (unsigned)mnuRom(pe) | ((unsigned)mnuRom(pe + 1) << 8);   // a bank-C2 pointer
  int len = mnuRom(ROM_BANK_C2 + lp);                      // list = [len, rows...]
  for (int i = len - 1; i >= 0; i--) {                   // C2/C26C walks it downward (LDX $02 / DEX / BPL)
    int r2 = mnuRom(ROM_BANK_C2 + lp + 1 + (unsigned)i);
    if (mem[CFG_BTN_WORK + r2] == (uint8_t)newMask) {
      mem[CFG_BTN_WORK + r2] = (uint8_t)oldMask;
      if (lastSwapped) *lastSwapped = r2;
    }
  }
}

// C2/C20F: assign `newMask` to `row`, settle the conflicts twice, then repair the two page slots.
static void cfgAssign(uint8_t* mem, int row, int newMask) {
  for (int i = 0; i < 9; i++) mem[CFG_BTN_WORK + i] = mem[MR_CUSTOM_BUTTON_MAP + i];   // reset the working copy from the live map
  int last = 0;                                          // $04
  cfgConflict(mem, row, newMask, &last);                 // pass 1
  cfgConflict(mem, last, mem[CFG_BTN_WORK + last], &last);   // pass 2: re-settle the row that gave way
  {                                                      // C2/C286: repair the L/R page slots
    int m = mem[CFG_BTN_WORK + 0] | mem[CFG_BTN_WORK + 1];
    if (mem[CFG_BTN_WORK + 7] == 0x10) mem[CFG_BTN_WORK + 7] = mem[CFG_BTN_WORK + 6];
    if (!(0x10 & m))                   mem[CFG_BTN_WORK + 6] = 0x10;
    if (mem[CFG_BTN_WORK + 6] == 0x20) mem[CFG_BTN_WORK + 6] = mem[CFG_BTN_WORK + 7];
    if (!(0x20 & m))                   mem[CFG_BTN_WORK + 7] = 0x20;
  }
  cfgMarkChanges(mem, row);                              // C2/C237 JMP C2/C5C7
}

// C2/BFFF: the 12-entry cell -> handler table, as one switch. $54 <= 11 holds while the substate is 1 (cells 12-20
// live only inside substates 3 and 2, which never reach C2/BFD4).
static void cfgCellDispatch(uint8_t* mem, int* cell, int* sub, int a, int b, int dirBits,
                            CtMenuConfigIO* io) {
  mem[MR_CFG_BAR_CELL] = (uint8_t)*cell;                          // C2/BFDA STA $0417 = the cell the bar describes
  switch (*cell) {
    case 0:  if (a) { uint8_t v = (uint8_t)((mem[CFG_WORK + 0x00] + 1) & 1);   // Stereo (C2/C017)
                      mem[CFG_WORK + 0x00] = v; mem[CFG_MIRROR + 0] = v;
                      io->apuStereo = v; }               // C2/C028: APU cmd $F3, param 0 stereo / 1 mono
             break;
    case 1:  if (a) { uint8_t v = (uint8_t)((mem[CFG_WORK + 0x03] + 1) & 1);   // Battle Mode (C2/C06E)
                      mem[CFG_WORK + 0x03] = v; mem[CFG_MIRROR + 3] = v; } break;
    case 2:  if (a) { uint8_t v = (uint8_t)((mem[CFG_WORK + 0x02] + 1) & 1);   // Save Menu Cursor (C2/C038)
                      mem[CFG_WORK + 0x02] = v; mem[CFG_MIRROR + 2] = v; } break;
    case 3:  if (a) { uint8_t v = (uint8_t)((mem[CFG_WORK + 0x07] + 1) & 1);   // Save Battle Cursor (C2/C04A)
                      mem[CFG_WORK + 0x07] = v; mem[CFG_MIRROR + 7] = v; } break;
    case 4:  if (a) { uint8_t v = (uint8_t)((mem[CFG_WORK + 0x08] + 1) & 1);   // Save Skill/Item (C2/C05C)
                      mem[CFG_WORK + 0x08] = v; mem[CFG_MIRROR + 8] = v; } break;
    case 9:  if (a) { uint8_t v = (uint8_t)((mem[CFG_WORK + 0x09] + 1) & 1);   // Skill/Item Info (C2/C095)
                      mem[CFG_WORK + 0x09] = v; mem[CFG_MIRROR + 9] = v; } break;
    case 5:  if (a) { *cell = 10; mem[MR_CFG_BAR_CELL] = 10; mem[CFG_MIRROR + 5] = 1; } break;   // C2/C0A7 header
    case 10: cfgCycle(mem, CFG_WORK + 0x05, dirBits, io);                       // Battle Gauge Speed
             if (a || b) { *cell = 5; mem[MR_CFG_BAR_CELL] = 5; mem[CFG_MIRROR + 5] = 0; } break;   // C2/C0B9
    case 11: cfgCycle(mem, CFG_WORK + 0x0A, dirBits, io);                       // Battle Mes. Speed
             if (a || b) { *cell = 5; mem[MR_CFG_BAR_CELL] = 5; mem[CFG_MIRROR + 5] = 0; } break;   // C2/C0D1
    case 6:                                                                     // Window Color (C2/C12C)
             if (mem[CFG_MIRROR + 6]) { cfgCycle(mem, CFG_WORK + 0x06, dirBits, io);
                                        io->winLoad = 1; }                      // C2/C13D JSR C2/C511, every frame
             if (a || b) {                                                      // A or B toggles edit mode
               mem[CFG_MIRROR + 6] ^= 1;
               // C2/C157 STX $93A4: the ROM rewrites cell 6's own nav record, so the hand moves beside the colour
               // strip while editing and back to the grid slot after.
               mem[CFG_NAV_RAM + 6 * 6 + 0] = (uint8_t)(mem[CFG_MIRROR + 6] ? 0x88 : 0x38);
               mem[CFG_NAV_RAM + 6 * 6 + 1] = (uint8_t)(mem[CFG_MIRROR + 6] ? 0x37 : 0x3B);
               io->blip = 1;                                                    // C2/C15A
             }
             mem[MR_NAV_FREEZE] = mem[CFG_MIRROR + 6];          // C2/C160: != 0 -> C2/E9E2 refuses to move next frame
             break;
    case 7:  if (a) { *cell = 12 + (mem[CFG_WORK + 0x04] & 3);                   // C2/C080 -> the 3-option row
                      mem[CFG_MIRROR + 4]++; *sub = 3; } break;
    case 8: {                                                                   // Control Pad (C2/C0E9)
             if (a) {
               uint8_t v = (uint8_t)((mem[CFG_WORK + 0x01] + 1) & 1);
               mem[CFG_WORK + 0x01] = v; mem[CFG_MIRROR + 1] = v;
               if (v) { *cell = 15; *sub = 2;                                    // became Custom -> the editor
                        for (int i = 0; i < 9; i++) mem[CFG_BTN_WORK + i] = mem[MR_CUSTOM_BUTTON_MAP + i]; }
             } else if (mem[MR_SCREEN_CELL] == 8 && (dirBits & 1)) {                     // C2/C0EE: Right, twice
               if (mem[CFG_WORK + 0x01]) { *cell = 15; *sub = 2;
                        for (int i = 0; i < 9; i++) mem[CFG_BTN_WORK + i] = mem[MR_CUSTOM_BUTTON_MAP + i]; }
               else { *cell = 3; mem[MR_CFG_BAR_CELL] = 3; }                              // Standard -> hop to cell 3
             }
             CtMenuConfigRebuildLive(mem);                                       // C2/C128, always
             break; }
    default: break;
  }
  mem[MR_SCREEN_CELL] = mem[MR_CFG_BAR_CELL];                             // C2/BFE4: $7F = $0417 after the handler ran
  cfgCheckboxes(mem);                                    // C2/BFEC JSR C2/C3E4
  if (a) io->blip = 1;                                   // C2/BFFA: a blip on every A press, whatever it did
}

int CtMenuConfigFrame(uint8_t* mem, int* cell, int* sub, CtMenuConfigIO* io) {
  if (!mem || !cell || !sub || !io) return 0;
  io->blip = 0; io->apuStereo = -1;
  int prevCell = *cell;                                  // C2/E9E5 STA $81: the cell before the mover
  int dirBits  = (io->dir >= 0 && io->dir <= 3) ? (1 << io->dir) : 0;   // the ROM's $5A
  // ---- C2/E9E2: the cursor moves first, unless cell 6's edit mode froze it ($0D1F, C2/EA01)
  if (io->dir >= 0 && mem[MR_NAV_FREEZE] == 0) *cell = CtMenuConfigNav(mem, *cell, io->dir);
  mem[MR_NAV_FREEZE] = 0;                                       // C2/EA1A STZ $0D1F
  mem[MR_NAV_DIR] = (uint8_t)(io->dir < 0 ? 0x80 : io->dir);
  // ---- C2/E98D: the frame a substate changes eats its own button, so entering a sub-mode never re-fires the A
  //      that opened it.
  int a = io->a, b = io->b;
  if (mem[MR_NAV_SUBSTATE_SEEN] != (uint8_t)*sub) { a = 0; b = 0; }
  mem[MR_NAV_SUBSTATE_SEEN] = (uint8_t)*sub;

  if (*sub == 3) {                                       // C2/BF9F: the Battle-Gauge 3-option row
    if (a || b) { mem[CFG_MIRROR + 4] = 0; *cell = mem[MR_CFG_BAR_CELL]; *sub = 1; io->blip = 1; }   // C2/BFC5
    else if (*cell != prevCell) {                        // C2/BFAF: the value is the cursor cell - 12
      mem[CFG_WORK + 0x04] = (uint8_t)(*cell - 12); io->blip = 1;
    }
    return 0;
  }
  if (*sub == 2) {                                       // C2/BF6D: the Control-Pad button editor
    if ((dirBits & 2) || b) {                            // Left or B: commit working -> live and leave
      for (int i = 0; i < 9; i++) mem[MR_CUSTOM_BUTTON_MAP + i] = mem[CFG_BTN_WORK + i];
      io->blip = 1; *cell = mem[MR_CFG_BAR_CELL]; *sub = 1;       // $0417 is still 8 -> back to the Control Pad cell
      CtMenuConfigRebuildLive(mem);
      return 0;
    }
    if (io->start) {                                     // C2/C188: Start restores the ROM defaults
      io->blip = 1;
      for (int i = 0; i < 9; i++) {
        mem[MR_CUSTOM_BUTTON_MAP + i] = mnuRom(ROM_CFG_DEFAULT + 3 + i);
        mem[CFG_BTN_WORK + i] = mnuRom(ROM_CFG_DEFAULT + 3 + i);
      }
      CtMenuConfigRebuildLive(mem);
    } else if (dirBits & 0x0C) {                         // C2/C1AC: a row change commits working -> live
      io->blip = 1;
      for (int i = 0; i < 9; i++) mem[MR_CUSTOM_BUTTON_MAP + i] = mem[CFG_BTN_WORK + i];
      CtMenuConfigRebuildLive(mem);
    }
    { int row = *cell - 15;                              // C2/C1C6
      if (row >= 0 && row < 6) {
        int x = mem[MR_ZERO_WORD];                             // C2/C1CC LDX $51 (0 in practice, kept as written)
        int m;
        while ((m = mnuRom(ROM_CFG_BTNCYCLE + (unsigned)x)) != 0xFF && !(m & mem[CFG_BTN_WORK + row])) x++;
        if (m != 0xFF && io->dir >= 0 && io->dir < 2) {   // C2/C1E1: Up/Down never re-assign
          if (io->dir == 1) { x--; if (x < 0) x = 6; }    // Left  (C2/C1EF DEX / BPL / LDX #06)
          else              { x++; if (x >= 7) x = 0; }   // Right (C2/C1E8 INX / CPX #07 -> LDX #01 then DEX)
          cfgAssign(mem, row, mnuRom(ROM_CFG_BTNCYCLE + (unsigned)x));
          io->blip = 1;                                   // C2/C1FD
        }
      } }
    return 0;
  }
  // ---- substate 1: the 2x5 grid (C2/BF45)
  if (b && !(mem[CFG_MIRROR + 5] | mem[CFG_MIRROR + 6])) {   // C2/BF5F: not inside a sub-mode
    CtMenuConfigPack(mem);                                    // C2/BF67 -> $2990-92
    return 1;                                                 // C2/BF6A JMP C2/9A98 (back to the ribbon)
  }
  cfgCellDispatch(mem, cell, sub, a, b, dirBits, io);         // C2/BF52 JSR C2/BFD4
  if (*cell != prevCell) io->blip = 1;                        // C2/BF5B: a blip when the cursor moved
  return 0;
}

// $0DCF of setting `idx`: the value string's index (C2/C4BC: $0D86[C2C4F9[idx]] + C2C505[idx]).
int CtMenuConfigBarVal(const CtMenuHost* h, int idx) {
  if (!h || idx < 0 || idx >= CT_MENU_CONFIG_COUNT) return 0;
  int off = mnuRom(ROM_CFG_CELLRAM + idx) & 0x0F, base = mnuRom(ROM_CFG_CELLBASE + idx);
  uint8_t fallback[12]; int cv;
  if (h->mem && (h->mem[CFG_WORK] | h->mem[CFG_WORK + 1] | h->mem[CFG_WORK + 5] | h->mem[CFG_WORK + 6]
                 | h->mem[CFG_WORK + 9] | h->mem[CFG_WORK + 10] | h->mem[CFG_WORK + 3])) cv = h->mem[CFG_WORK + off];
  else { mCfgUnpack(h->mem, fallback); cv = fallback[off]; }
  return (base + cv) & 0xFF;
}
// The Config screen this frame: its settings, its hand and its bar, from the WRAM image and `s`.
void CtMenuConfigFill(const CtMenuHost* h, const CtMenuConfigState* s, CtFrameConfigMenu* f) {
  memset(f, 0, sizeof *f);
  if (h) f->windows = h->windows;
  // cell < 0 = the ribbon's opt-3 hover: the grid is there, but no hand and no bottom bar (the bar is $0417, and its
  // two strings are staged by C2/C4BC, which the screen's handler runs; the ribbon has not entered it yet). Cell/cursor
  // -1 = no cursor, as on the Item, Form and Save previews.
  int cell = s->cell, hover = (cell < 0);
  f->preview = hover;
  // The ribbon's window (HDMA channel 1) goes on through the build frame, which leaves $0D13 alone (C2/C3B5)
  f->ribbonWindow = s->fresh;
  if (cell < 0) cell = 0;
  else if (cell >= CT_MENU_CONFIG_CELLS) cell = CT_MENU_CONFIG_CELLS - 1;
  // The bottom bar describes $0417, not the cursor: the sub-modes leave it on the cell you came from (5, 7 or 8)
  // while the cursor sits on 10/11, 12-14 or 15-20 (C2/BFDA / C2/C0B0 / C2/C0AE).
  int bar = (h->mem && cell > 11) ? (h->mem[MR_CFG_BAR_CELL] & 0x0F) : cell;
  if (bar >= CT_MENU_CONFIG_COUNT) bar = CT_MENU_CONFIG_COUNT - 1;
  for (int c = 0; c < 10; c++) {
    // Checkbox (C2/C3E4): tile = $1530 + 4*((C2C42F[i] ^ $0F09[i]) & 1), so the mirror decides, not the setting, and
    // the mirror slot for grid cells 5/6/7 is a sub-mode flag (C2/C43A zeroes $0F0D/$0F0E/$0F0F after the copy).
    // Slot 0's polarity is 1 because "Stereo On" is the zero value. cfgBox maps the grid slot to the ROM's checkbox
    // index (the order of C2/C41B's tilemap addresses).
    static const int cfgBox[10] = { 0, 3, 2, 7, 8, 5, 6, 4, 1, 9 };
    static const int cfgPol[10] = { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0 };   /* C2/C42F */
    int bi = cfgBox[c];
    int on = cfgPol[bi] & 1;                                           // (no WRAM: the polarity alone)
    if (h->mem) { unsigned a = cfgBoxAddr(bi);                         // the block C2/C3E4 last laid
                  on = (((unsigned)h->mem[a] | ((unsigned)h->mem[a + 1] << 8)) - 0x1530u) >> 2 & 1; }
    f->box[c] = (uint8_t)on;
  }
  // The multi-value settings' values, off their strings ("Off" reads 0).
  char v6[12], v7[12], v10[12], v11[12], junk[24];
  CtMenuConfigItem(h, 6, junk, sizeof junk, v6, sizeof v6);   // Window Color
  CtMenuConfigItem(h, 7, junk, sizeof junk, v7, sizeof v7);   // Battle Gauge
  CtMenuConfigItem(h, 10, junk, sizeof junk, v10, sizeof v10); // Battle Gauge Speed
  CtMenuConfigItem(h, 11, junk, sizeof junk, v11, sizeof v11); // Battle Mes. Speed
  f->windowColour = atoi(v6); f->gauge = atoi(v7); f->gaugeSpeed = atoi(v10); f->messageSpeed = atoi(v11);
  // The button map's right column is the ROM's own buffer: the three words C2/C57A / C2/C5C7 keep at $2E00 +
  // C2:C5A7[row] (the live map's glyph, then the arrow and the working glyph after an assignment), tiles 26-28 of the
  // row (tile FF, C2/C57A's 00FF, is the font's blank).
  for (int i = 0; i < 6; i++)
    for (int k = 0; k < 3; k++)
      f->button[i][k] = h->mem ? h->mem[CFG_LABEL_BUF + cfgLabelOff(i) + (unsigned)k * 2] : 0xFF;
  // The hand, placed from the cell's own nav record: its first two bytes are the cursor position (C2/E964 `LDA
  // $9380,X / STA $0770`).
  if (!hover) { f->hand.on = 1; CtMenuConfigCellPos(h->mem, cell, &f->hand.x, &f->hand.y); }
  // The bottom bar: the setting $0417 describes -- its icon + name + value.
  if (hover || s->fresh) return;                      // the hover and the build frame (C2/C3B5): bare bar row
  f->bar = 1; f->barIcon = -1;
  // C2/C4BC lays the bar's 2x2 icon from FF/D562[$0417]: cells 10 / 11 (the two strips) carry cell 5's word (1538, the
  // speed icon), so the grid cell whose word it is names the picture.
  { unsigned want = (unsigned)mnuRom(ROM_CFG_BAR_ICONS + bar * 2) | ((unsigned)mnuRom(ROM_CFG_BAR_ICONS + 1 + bar * 2) << 8);
    for (int c = 0; c < 10; c++)
      if (((unsigned)mnuRom(ROM_CFG_BAR_ICONS + c * 2) | ((unsigned)mnuRom(ROM_CFG_BAR_ICONS + 1 + c * 2) << 8)) == want) {
        f->barIcon = c; break; } }
  char* nm = f->barName; char* vl = f->barValue;
  CtMenuConfigItem(h, bar, nm, 24, vl, 12);
  f->barNameId = bar; f->barValueId = s->valN >= 0 && h->mem ? h->mem[MR_DESC_DRAWN_VALUE_ID] : CtMenuConfigBarVal(h, bar);
  // The value on the bar is the string the task LATCHED, not the setting's live one: C2/FA08 `LDA $0DCF / STA $020C /
  // STA $0D78` at the value run's start, and C2/F988 `LDA $00C0 / BNE` restarts it for a changed $0DCF only once the
  // task's slot is idle. A toggle while the old value is still being typed lets it finish (its last glyphs, then the
  // terminator's pass) before the new one is cleared in and typed. valN < 0 = no task has run (the whole live value).
  if (s->valN >= 0 && h->mem) CtMenuConfigBarStr(f->barValueId, vl, 12);
  // C2/F943's task types the name one character a frame and then the value (nameN / valN typed so far; -1 = whole);
  // the value's column comes from the whole name's pen ($0DC1 from $0DD2 after the name's terminator), two tiles past
  // the pen's tile (2F9ED: ($0DD2 & F8) / 4 + 2 -> $0DC1).
  int pen = MI_HX + 40 + (h->vwfWidth ? h->vwfWidth(nm) : (int)strlen(nm) * 8);
  f->barValueX = (pen & ~7) + 16;
  if (s->nameN >= 0 && s->nameN < (int)strlen(nm)) nm[s->nameN] = 0;
  if (s->valN >= 0 && s->valN < (int)strlen(vl)) vl[s->valN] = 0;
}
