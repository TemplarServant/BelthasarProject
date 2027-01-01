// menu_shop_pic.c - the drawer of the shop (screen $0C; docs/DECOUPLING_PLAN.md, phase P3). It reads its frame part
// (frame.h CtFrameShop) alone, filled once a frame by menu_shop.c's CtMenuShopFill.
#include <string.h>
#include "rom_tables.h"
#include "romview.h"
#include "menu.h"
#include "tables/menu_chrome.h"       // the BG2 chrome's tiles and colours
#include "tables/menu_shop.h"         // the shop's BG2 chrome, narrow digits and text palettes (captured)
#include "tables/menu_loader.h"       // the description line's colours (ctLoaderVwfTone)
#include "tables/menu_wingrad.h"      // the window-gradient lists' numbers
#include "tables/menu_arrow.h"        // the down arrow
#include "marks8.h"
#include "menu_priv.h"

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
  if (!h->rom || h->romLen < ROM_ITEM_NAMES + 11L * 256) return;
  sbCodes(b, col, row, CtRomPtr(h->rom, h->romLen, ROM_ITEM_NAMES + 11L * (id & 0xFF), 11), 11, attr);
}
// The menu's string interpreter as the shop uses it (C2/ED31's `06` string command -> the $FF:C457 table, ids
// $33-$3C): 00 end, 02 goto [word, relative to $2E00], 03 number [addr16, fmt, bank] (C2/F114), 04 include
// [addr16, bank], 08 blanks [n], anything else a glyph code at the cursor. The numbers the shop's strings name
// are the part's: $2C53 the gold, $04CB / $1044 / $0D4D the picker's quantity, total and stat.
static uint32_t sbRomNumVal(const CtFrameShop* f, int addr) {
  switch (addr) {
    case 0x2C53: return (uint32_t)f->gold;
    case 0x04CB: return (uint32_t)f->qty;
    case 0x1044: return f->total;
    case 0x0D4D: return (uint32_t)f->stat;
    default:     return 0;
  }
}
static void sbRomStr(ShopBg1* b, const CtMenuHost* h, const CtFrameShop* f, long a, int col, int row, int depth) {
  if (!h->rom || depth > 3) return;
  int pos = row * 32 + col;
  for (int guard = 0; guard < 96 && a > 0 && a < h->romLen; guard++) {
    int c = CtRomByte(h->rom, 0x400000L, (long)(a++));
    if (c == 0x00) return;
    if (c == 0x02) { pos = (CtRomByte(h->rom, 0x400000L, (long)(a)) | (CtRomByte(h->rom, 0x400000L, (long)(a + 1)) << 8)) / 2; a += 2; continue; }
    if (c == 0x03) {
      int addr = CtRomByte(h->rom, 0x400000L, (long)(a)) | (CtRomByte(h->rom, 0x400000L, (long)(a + 1)) << 8), fmt = CtRomByte(h->rom, 0x400000L, (long)(a + 2)); a += 4;
      int digits = (((fmt ^ 0x80) >> 4) & 7) + 1;
      sbNum(b, pos % 32, pos / 32, sbRomNumVal(f, addr), digits, 0x20);
      pos += digits; continue;
    }
    if (c == 0x04) {
      long inc = ((long)CtRomByte(h->rom, 0x400000L, (long)(a + 2)) - 0xC0) * 0x10000L + (CtRomByte(h->rom, 0x400000L, (long)(a)) | (CtRomByte(h->rom, 0x400000L, (long)(a + 1)) << 8)); a += 3;
      sbRomStr(b, h, f, inc, pos % 32, pos / 32, depth + 1);
      while (inc < h->romLen && CtRomByte(h->rom, 0x400000L, (long)(inc))) inc++;                               // (the include's cursor is
      continue;                                                                    //  not carried: its callers goto)
    }
    if (c == 0x08) { int n = CtRomByte(h->rom, 0x400000L, (long)(a++)); for (int k = 0; k < n; k++) sbPut(b, (pos + k) % 32, (pos + k) / 32, 0x20FF); pos += n; continue; }
    sbPut(b, pos % 32, pos / 32, (0x20 << 8) | c); pos++;
  }
}
static long sbRomStrAddr(const CtMenuHost* h, int id) {                        // $FF:C457 word table
  long t = ROM_MENU_STRING_PTRS + id * 2;
  if (!h->rom || h->romLen <= t + 1) return -1;
  return ROM_BANK_FF + (CtRomByte(h->rom, 0x400000L, (long)(t)) | (CtRomByte(h->rom, 0x400000L, (long)(t + 1)) << 8));
}
static int shopBg1V(const CtMenuHost* h, const CtFrameShop* f, int L, int col) {
  if (!f->equipLines && shopHdma(h, SHOP_HDMA_MODE_MAIN, 1, L) == 0x02 && col >= 1) {   // mode 2: entry col-1
    int e = col - 1;
    if (e >= 1 && e <= 11) return 0x1FF;
    if (f->qtyOpen && e >= 13 && e <= 28) return 0x16F;                          // C2/DF8F STA $5D5A + MVN 30 B
  }
  // C2/EB1F's live table over the list's bands (lines 48-143: 9 lines at +3, bands of 12, 3 lines of a ninth band at
  // the bottom): row space u = y - 48 + $0DAB; band k shows slot k's line u - 12k, and the band past either end is slot
  // 8 (C2/EB9B's extra entries: V7 + 4 below, V0 + 16n - 4 above, the same buffer lines)
  if (f->slide && !f->equipLines && L - 1 >= 48 && L - 1 < 144) {
    int u = L - 1 - 48 + f->slide, k = u >= 0 ? u / 12 : -1, t = u - 12 * k;
    if (k < 0 || k > 7) k = 8;
    int vk = shopHdma(h, SHOP_HDMA_BG1V_MAIN, 2, 48 + 12 * (k > 7 ? 7 : k) + 1) + (k > 7 ? 4 : 0);
    return (48 + 12 * k + t + vk - (L - 1)) & 0x1FF;
  }
  return shopHdma(h, f->equipLines ? SHOP_HDMA_BG1V_EQUIP : SHOP_HDMA_BG1V_MAIN, 2, L);
}
// One 2bpp text cell of a line: glyph = the menu font (tiles < 0x100) or the narrow digits (0x100-0x187), in BG
// palette p's colours 0-3 (a 2bpp glyph in a 4bpp BG1 tile, or BG3's own 2bpp palette 0 -- the same four colours).
static void shopCellLine(const CtMenuHost* h, uint8_t* fb, int y, int x0, uint16_t w, int gy) {
  int tile = w & 0x3FF, pl = (w >> 10) & 7;
  if (tile == 0 || tile == 0xEF || tile == 0xFF) return;                        // blank cells
  uint8_t own[16];
  const uint8_t* g = (tile < 0x100) ? h->menuFont2bpp + tile * 16
                   : (tile < 0x188) ? ctShopNarrowTiles[tile - 0x100]
                   : (tile >= CT_MARK_TILES && h->words) ? CtMarkTile(h->menuFont2bpp, tile, own) : NULL;   // (a pack's accents)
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
static void shopDrawBg1(const CtMenuHost* h, uint8_t* fb, const CtFrameShop* f, const ShopBg1* b, int prio) {
  if (!h->menuFont2bpp) return;
  for (int y = 0; y < MH; y++) {
    int L = y + 1, H = (L >= 193) ? 252 : 0;                                     // ch2 (both sets)
    for (int col = 0; col < 32; col++) {
      int line = (L + shopBg1V(h, f, L, col)) & 0x1FF;
      uint16_t w = b->w[(line >> 3) & 63][col];
      if (((w >> 13) & 1) != prio) continue;
      shopCellLine(h, fb, y, col * 8 - H, w, line & 7);
    }
  }
}
// BG3 (mode 1 with $2105 bit3: its priority-1 tiles over everything): the candidate list rows the equip sub-mode keeps
// in $4E00 (f->bg3), through ch3 or ch6. Mode 2's lines show no BG3 (it is the offset-per-tile data there).
static void shopDrawBg3(const CtMenuHost* h, uint8_t* fb, const CtFrameShop* f) {
  if (!h->menuFont2bpp) return;
  for (int y = 0; y < MH; y++) {
    int L = y + 1;
    if (!f->equipLines && shopHdma(h, SHOP_HDMA_MODE_MAIN, 1, L) == 0x02) continue;
    int line = (L + shopHdma(h, f->equipLines ? SHOP_HDMA_BG3V_EQUIP : SHOP_HDMA_BG3V_MAIN, 2, L)) & 0x1FF;
    if (f->equipSlide && f->equipLines && y >= 48 && y < 144) {                    // C2/EB1F's table over the list's
      int u = y - 48 + f->equipSlide, k = u >= 0 ? u / 12 : -1, t = u - 12 * k;   //   bands (9 lines at 006 .. 3 at
      if (k < 0 || k > 7) k = 8;                                                //   026 before line 144)
      int vk = shopHdma(h, SHOP_HDMA_BG3V_EQUIP, 2, 48 + 12 * (k > 7 ? 7 : k) + 1) + (k > 7 ? 4 : 0);
      line = (48 + 12 * k + t + 1 + vk) & 0x1FF;
    }
    int row = line >> 3;
    if (row >= CT_SHOP_BG3_ROWS) continue;
    for (int col = 0; col < 32; col++) shopCellLine(h, fb, y, col * 8, f->bg3[row][col], line & 7);
  }
}

// A pack's words in the cells composed here. (The rows copied from VRAM have theirs in the part: wordpack.c.)
static void shopWords(const CtMenuHost* h, const CtFrameShop* f, ShopBg1* b) {
  if (!h->words) return;
  h->words->cells(&b->w[6][2], 12, 0);                                           // Buy, Sell, Equip
  h->words->cells(&b->w[9][2], 12, 0);                                           // the purse's G
  h->words->cells(&b->w[13][2], 12, 0);                                          // the "Owned" and "Equipped" numbers' names
  h->words->cells(&b->w[16][2], 12, 0);
  for (int r = 0; r < f->rowN; r++) if (f->row[r].id) h->words->cells(&b->w[5 + 2 * r][15], 10, 1);
  if (!f->qtyOpen) return;
  h->words->cells(&b->w[55][16], 10, 1);
  h->words->cells(&b->w[58][15], 16, 0);                                         // the total's G
  h->words->cells(&b->w[61][15], 16, 0);                                         // Attack, Defense
}

void CtMenuDrawShop(const CtMenuHost* host, uint8_t* fb, const CtFrameShop* f) {
  if (!host || !fb) return;
  CtMenuHost art = *host; art.mem = NULL;                   // (the text and the art alone)
  const CtMenuHost* h = &art;
  // The backdrop first (CGRAM 0, black): the chrome's map leaves columns 31-32 transparent, and the PPU shows the
  // backdrop there (where the list's scrollbar arrow reaches x 252 on its off frames).
  memset(fb, 0, (size_t)MW * MH * 3);
  mChromeTM(&(MenuChromeLook){ .h = h, .windows = &f->windows }, fb,
                f->equipWindows ? ctMenuChromeShopEquipTM : ctMenuChromeShopTM, 2, ctMenuChromePal,
                mWinGrad(CT_MENU_WINLIST_SHOP));                                 // (line y + 256: map rows 32-59)
  static ShopBg1 b; memset(&b, 0, sizeof b);
  // C2/DACA's display list $FF:C213 draws string $3C at (3,6): it includes $36 "Buy  Sell" there, then goes to (3,9)
  // for the gold {$2C53 fmt 63} + "G", (2,13) "# Owned" and (2,16) "# Equipped". The label is then rewritten by the
  // list entries: $34 "  Buy    " (C2C1), $35 "  Sell   " (C2CB), $33 " Equip   " (C2D5, the equip sub-mode), back to
  // $36 (C2B0), all at (3,6).
  sbRomStr(&b, h, f, sbRomStrAddr(h, 0x3C), 3, 6, 0);
  if (f->mode == CT_SHOP_BUY)   sbRomStr(&b, h, f, sbRomStrAddr(h, 0x34), 3, 6, 0);
  if (f->mode == CT_SHOP_SELL)  sbRomStr(&b, h, f, sbRomStrAddr(h, 0x35), 3, 6, 0);
  if (f->mode == CT_SHOP_EQUIP) sbRomStr(&b, h, f, sbRomStrAddr(h, 0x33), 3, 6, 0);
  if (f->box) {
    sbNum(&b, 9, 14, (uint32_t)f->owned, 2, 0x20);
    sbNum(&b, 10, 17, (uint32_t)f->equipped, 1, 0x20);
  }
  // The list: row r at buffer (14, 5+2r) = name then the price, 5 digits.
  for (int r = 0; r < f->rowN; r++) {
    if (!f->row[r].id) continue;
    sbItemName(&b, h, 14, 5 + 2 * r, f->row[r].id, 0x20);
    sbNum(&b, 25, 5 + 2 * r, (uint32_t)f->row[r].price, 5, 0x20);                // F114 fmt $42
  }
  // The quantity window (C2/DF76): name (15,55), qty (27,55) 2 digits, total (21,58) 7 digits + G, stat row 61.
  if (f->qtyOpen) {
    sbItemName(&b, h, 15, 55, f->qtyId, 0x20);
    sbRomStr(&b, h, f, sbRomStrAddr(h, 0x37), 0, 0, 0);                          // C2/E001 -> $FF:C2DE: $37 @(0,0)
    if (f->statKind >= 0) {
      sbRomStr(&b, h, f, sbRomStrAddr(h, f->statKind == 0 ? 0x39 : 0x3A), 17, 61, 0);   // "Attack: " / "Defense:"
      sbRomStr(&b, h, f, sbRomStrAddr(h, 0x3B), 26, 61, 0);                      // {$0D4D fmt 21}
    } else sbRomStr(&b, h, f, sbRomStrAddr(h, 0x38), 14, 61, 0);                 // 16 blanks
  }
  shopWords(h, f, &b);
  // The rows the ROM writes once and reads back, as VRAM holds them (f->bg1): row 2 (the "E" markers) and rows
  // 24/25 (the party panel: C2/DC1E's icons, C2/DE21's numbers, C2/EC93's dims), rows 32-47 (the equip sub-mode's gear
  // and stat rows, shown only by the equip set's bands).
  for (int c = 0; c < 32; c++) { b.w[2][c] = f->bg1[2][c]; b.w[24][c] = f->bg1[24][c]; b.w[25][c] = f->bg1[25][c]; }
  for (int r = 32; r < CT_SHOP_BG1_ROWS; r++) for (int c = 0; c < 32; c++) b.w[r][c] = f->bg1[r][c];
  shopDrawBg1(h, fb, f, &b, 0);                                                  // BG1 prio 0 (the shield cells)
  // The description (C2/F2F3 -> C2/FA49 into the BG3 buffer $4E84): the ROM's stored line ($CC:2EB1) in the BG3 menu text
  // palette.
  if (f->desc[0]) {
    if (h->vwfDraw) h->vwfDraw(fb, f->desc, SHOP_DESC_X, SHOP_DESC_Y, ctLoaderVwfTone);   // C2/FA49 is a VWF render
    else { mDim = 4; mTextRaw(h, fb, f->desc, SHOP_DESC_X, SHOP_DESC_Y); mDim = 0; }
  }
  // OBJ prio 2: the party (C2/DC1E: block x = C2/DC74[k] = 0x20 * (k + 1), y = 0xC0; OAM attr 22/24; FF/F628's halved
  // palette on a dimmed member), then BG1 prio 1 (every text cell, attr 20/21/29/3D) over them, then OBJ prio 3: the
  // hand (attr 30) and the down arrow (B0), then BG3's priority-1 text.
  for (int k = 0; k < 7; k++) {
    const CtFrameShopMember* m = &f->member[k];
    if (!m->on) continue;
    mBlitPartySprPose(h, fb, m->charId, m->pose, 0x20 * (k + 1), 0xC0, m->dim, m->weaponOn ? m->weapon : NULL);
  }
  shopDrawBg1(h, fb, f, &b, 1);
  mScrollbar(fb, &f->bar);                                                       // behind the hand and the down arrow
  mHand(fb, &f->hand);
  if (f->arrow.on) mBlitRGBAFlipV(fb, ctMenuArrow, 16, 16, f->arrow.x, f->arrow.y);   // tile 22, attr B0 (v-flip)
  shopDrawBg3(h, fb, f);
}
