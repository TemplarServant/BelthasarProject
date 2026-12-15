// menu_load.c -- the load screen: menu mode 0, screen $0E, out of menu.c (D8).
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
#include "menu_priv.h"   // the helpers menu.c shares with the menu_*.c files
#include "menu_priv.h"

#define MW 256
#define MH 224

// ---- The load screen: menu mode 0, screen $0E (C2/E60B, builder C2/E7C3; disasm/notes/boot_loader.md) ----
// The cursor $0054 = 0..2 the slot buttons, 3 = "New Game"; $0D49+row nonzero = the row may hold it (FF/F9C4 per slot;
// $0D4C is 0xFF except on the New-Game+ path, not ported). C2/E743 walks it off empty rows; C2/E7CF starts it on
// $30:7FE0, the last slot saved, or on 3 when all are empty.

// C2/E7C3's occupancy scan, as the four bytes the ROM keeps at $0D49..$0D4C. Returns the number of occupied save
// slots (0..3).
int CtMenuLoaderOccupancy(const CtMenuHost* h, unsigned char* occ) {
  int n = 0;
  for (int s = 0; s < CT_MENU_SAVE_SLOTS; s++) {
    int used = h && CtMenuSaveSlotValid(h->sram, h->sramLen, s);
    if (occ) occ[s] = (unsigned char)(used ? 1 : 0);
    n += used;
  }
  if (occ) occ[3] = 0xFF;                    // $0D4C: "New Game" is always selectable here
  return n;
}

// ---- The screen's node graph ($7E:9380) ----
// Six bytes a node (C2/EA27: row*6): the hand's OAM X, Y, then Up, Down, Left, Right (C2/E9E5 takes the lowest set bit
// of $F5; the table $C2:EA1F maps R/L/D/U to +5/+4/+3/+2). A four-node vertical ring with New Game above slot 0;
// Left/Right stay put. Nodes 4/5, the New-Game+ prompt pair, are not ported. boot_loader.md.
static const unsigned char CT_LOADER_NODE[4][6] = {
  { 8,  53, 3, 1, 0, 0 },
  { 8,  85, 0, 2, 1, 1 },
  { 8, 117, 1, 3, 2, 2 },
  { 8,  21, 2, 0, 3, 3 },
};
// The neighbour a direction press moves to. `dir`: 0 Right, 1 Left, 2 Down, 3 Up (the ROM's index from the $F5
// scan); the node byte is +5-dir.
int CtMenuLoaderNeighbour(int row, int dir) {
  if (row < 0 || row > 3 || dir < 0 || dir > 3) return row;
  return CT_LOADER_NODE[row][5 - dir] & 3;
}
// The hand's OAM position for a row, from the node (+0 X, +1 Y).
void CtMenuLoaderHandOam(int row, int* x, int* y) {
  if (row < 0 || row > 3) row = 0;
  if (x) *x = CT_LOADER_NODE[row][0];
  if (y) *y = CT_LOADER_NODE[row][1];
}

// C2/E743, the cursor settle, after the graph move: while $0D49,X is 0 the row steps -1 when the press was Up ($5A bit
// 3, latched from $F5 by C2/E9F2) and +1 otherwise, `AND #03`. boot_loader.md.
int CtMenuLoaderStep(const CtMenuHost* h, int row, int up) {
  unsigned char occ[4];
  CtMenuLoaderOccupancy(h, occ);
  int x = row & 3;
  for (int guard = 0; guard < 8; guard++) {            // the ROM's loop is unbounded; $0D4C != 0
    if (occ[x]) return x;                              //   guarantees it terminates within 4 steps
    x = up ? ((x + 3) & 3) : ((x + 1) & 3);            // E753-E755: DEX on Up, INX INX DEX otherwise
  }
  return 3;
}

// C2/E7CF-E7E6: the row the screen opens on.
int CtMenuLoaderDefaultRow(const CtMenuHost* h) {
  unsigned char occ[4];
  int n = CtMenuLoaderOccupancy(h, occ);
  if (!n) return 3;                          // E7DE BNE / E7E0 LDA #03: nothing to load
  int last = (h && h->sram && h->sramLen >= 0x2000) ? h->sram[0x1FE0] : 0;   // E7CF LDA $307FE0
  if (last < 0 || last > 3) last = 0;
  return occ[last] ? last : CtMenuLoaderStep(h, last, 0);
}

// The chapter title a slot shows: C2/D266's storyline -> C2/D27C's threshold walk. `storyline` is the slot's own
// $+0x0603 byte. An empty slot takes C2/D28D's arm -> index 26 = "No data".
const char* CtMenuLoaderChapter(int storyline, int used) {
  if (!used) return ctLoaderChapter[CT_LOADER_CHAPTERS - 1];   // C2/D28D LDA #1A
  int x = 26;                                                  // C2/D27C LDX #1A
  do { x--; } while (x > 0 && storyline < ctLoaderChapThr[x]);  // C2/D27F CMP / D283 BCC
  return ctLoaderChapter[x];
}
// The era name for a location id (C2/D3AD's nibble table + C2/D3D4's pointer table).
const char* CtMenuLoaderEra(int locId) {
  return ctLoaderEra[ctLoaderEraOf[locId & 0x1FF] & 7];
}

// ---- The per-line chrome composer (disasm/notes/boot_loader.md) ----
// BG2VOFS ($2110) runs in three bands, map line = (y + vofs(y)) & 0x1FF: y 0..39 vofs 0x00FF (the "New Game" bar),
// 40..135 vofs 0x01E7 (the three slots), 136..215 vofs 0x01F7 (the two bottom windows). The colour math is C2/86DD's
// ramp per bar; the non-cursor rows also halve (`math=07 half=1`), applied over the whole band afterwards so the text
// picks it up.
static uint8_t ldrSnap[MW * MH * 3];   /* the chrome as composed, so the text's halve can be told apart */
#define CT_LDR_WIN0   9      /* the first row's top; the four rows are 32 lines each */
#define CT_LDR_WINBOT 137    /* the two bottom windows, 80 lines, one band */
static int ldrGrad(int y) {
  int y0, h;
  if (y < CT_LDR_WIN0) return 0;                       // lines 0..8: math=00, no math at all
  if (y < CT_LDR_WINBOT) { y0 = CT_LDR_WIN0 + ((y - CT_LDR_WIN0) / 32) * 32; h = 32; }
  else                   { y0 = CT_LDR_WINBOT; h = 80; }
  int k = ((y - y0) * 16) / h;                         // 16 steps across the window's own height
  if (k > 15) k = 15;
  return 8 - k;                                        // +8 at the top .. -7 at the bottom
}
// The visual row a scanline belongs to, as a cursor row (3 = New Game on top, then slots 0/1/2), or -1 for the bottom
// windows and the dead lines above the list.
static int ldrRowOfLine(int y) {
  if (y < CT_LDR_WIN0 || y >= CT_LDR_WINBOT) return -1;
  int r = (y - CT_LDR_WIN0) / 32;                       // 0 = the New Game bar
  return r ? r - 1 : 3;
}
static void mChromeTMScroll(uint8_t* fb, const uint16_t* tm, const uint8_t (*pal)[16][3],
                            int cursor) {
  memset(fb, 0, (size_t)MW * MH * 3);                  // index 0 / unmapped tiles = backdrop black
  for (int py = 0; py < MH; py++) {
    int v = ctMenuLoaderBand[CT_MENU_LOADER_NBAND - 1].vofs;   // past the table the register holds
    for (int b = 0; b < CT_MENU_LOADER_NBAND; b++)
      if (py >= ctMenuLoaderBand[b].y0 && py <= ctMenuLoaderBand[b].y1) { v = ctMenuLoaderBand[b].vofs; break; }
    int ml = (py + v) & 0x1FF;                         // 32x64 map = 512 lines, second screen at +32 rows
    int dim = ldrRowOfLine(py) >= 0 && ldrRowOfLine(py) != cursor;   // `math=07 half=1`
    const uint16_t* row = tm + (ml >> 3) * 32;
    int sub = ml & 7;
    for (int tx = 0; tx < 32; tx++) {
      uint16_t e = row[tx];
      int tile = e & 0x3FF, pl = (e >> 10) & 7;
      int ti = tile - CT_MENU_CHROME_TILE0;
      if (ti < 0 || ti >= CT_MENU_CHROME_NTILE) continue;
      const uint8_t* g = mSlotGlyph(pal, ti, pl);     // a saved slot in its own colour (C2/D266 $0D79 -> C2/ECDB)
      if (!g) g = ctMenuChromeTile[ti];
      const uint8_t (*P)[3] = pal[pl];
      int isWin = (tile >= 0x3DC && tile <= 0x3EF) || (tile >= 0x300 && tile <= 0x313);
      int gy = (e & 0x8000) ? (7 - sub) : sub;          // V flip
      for (int xx = 0; xx < 8; xx++) {
        int px = tx * 8 + xx;
        if (px >= MW) break;
        int gx = (e & 0x4000) ? (7 - xx) : xx;          // H flip
        int val = g[gy * 8 + gx];
        const uint8_t* Pv = (val >= 8) ? mChromeInk(pal, pl, val) : P[val];   // (the slot's own row, C2/ED08)
        int r = Pv[0], gg = Pv[1], b2 = Pv[2];
        if (isWin) {                                    // COLDATA carries a 5-bit intensity and
          int dd = ldrGrad(py);                         //   CGADSUB adds/subtracts it in 5 bits
          int c0 = (r >> 3) + dd, c1 = (gg >> 3) + dd, c2 = (b2 >> 3) + dd;
          // Note the order: the sum is clamped at zero, then halved when this row is not the cursor's (`math=07
          // half=1`), and only then capped at 31 -- one ALU pass.
          if (c0 < 0) c0 = 0; if (c1 < 0) c1 = 0; if (c2 < 0) c2 = 0;
          if (dim) { c0 >>= 1; c1 >>= 1; c2 >>= 1; }
          if (c0 > 31) c0 = 31; if (c1 > 31) c1 = 31; if (c2 > 31) c2 = 31;
          r = (c0 << 3) | (c0 >> 2); gg = (c1 << 3) | (c1 >> 2); b2 = (c2 << 3) | (c2 >> 2);
        }
        uint8_t* d = fb + ((size_t)py * MW + px) * 3;
        d[0] = (uint8_t)r; d[1] = (uint8_t)gg; d[2] = (uint8_t)b2;
      }
    }
  }
}

// The four rows the screen draws, in the geometry the bands above produce. Row 3 (New Game) is band 1's bar; rows
// 0-2 (the save slots) are band 2's three blocks.
#define CT_LDR_ROW_H 32
static int ldrRowTop(int row) { return (row == 3) ? 9 : 41 + 32 * (row & 3); }

// The screen's BG2 chrome: the same tiles and gradient as the other menu screens, through this screen's per-line
// scroll.
void CtMenuChromeLoaderAt(uint8_t* fb, int cursor) {
  if (!fb) return;
  mChromeTMScroll(fb, ctMenuChromeLoaderTM, ctMenuChromeLoaderPal, cursor);
}

// A 16x16 RGB blob (the face icons and the big slot numerals). CT_LOADER_ICON_TRANSPARENT marks
// palette index 0, which the PPU leaves showing whatever is underneath.
void mBlit16(uint8_t* fb, const uint32_t blob[16][16], int x0, int y0) {
  for (int y = 0; y < 16; y++) {
    int py = y0 + y;
    if (py < 0 || py >= MH) continue;
    for (int x = 0; x < 16; x++) {
      uint32_t c = blob[y][x];
      int px = x0 + x;
      if (c == CT_LOADER_ICON_TRANSPARENT || px < 0 || px >= MW) continue;
      uint8_t* d = fb + ((size_t)py * MW + px) * 3;
      d[0] = (uint8_t)(c >> 16); d[1] = (uint8_t)(c >> 8); d[2] = (uint8_t)c;
    }
  }
}

// Draw one glyph by its raw CT font index. Two cells on this screen do not use the code the ASCII mapping would pick:
// the clock's separator is tile 0x2D (not ':' = 0xE3) and the Save line's hash is 0xEE (not '#' = 0xF3), as in the
// BG1 tilemap `0B3 0A8 0AC 0A4 000 0D4 0DC 02D 0D8 0D7` and `0B2 0BA 0CF 0BE 0EF 0EE 0EF ...`.
void mGlyph(const CtMenuHost* h, uint8_t* fb, int code, int x, int y) {
  if (h->drawGlyph) h->drawGlyph(fb, code, x, y);
}

// The two proportional fields, the slot description and the era name, in the dialogue VWF's glyphs and advances. They
// are not centred: the pen starts at the block's left edge and the ROM string's own leading spaces position it
// ('  The Queen is Gone', 2 spaces of 4 px, inks at x8), so the strings are baked verbatim. The glyph top sits 4 px
// into the 16 px block. Falls back to the 8x8 menu font when the host has no VWF.
static void ldrVwf(const CtMenuHost* h, uint8_t* fb, const char* s, int x0, int ncols, int y) {
  if (!h->vwfWidth || !h->vwfDraw) { mText(h, fb, s, x0, y); return; }
  (void)ncols;
  h->vwfDraw(fb, s, x0, y, ctLoaderVwfTone);
}

// Draw the load screen. `cursor` 0..2 = a save slot, 3 = New Game. Every y is a BG map row through its layer's band
// table ($210E BG1VOFS: 40 lines @ $FFFF then $01F7; $2112 BG3VOFS: 40 @ $01F1, 96 @ $01E7, 80 @ $01F7), map_line = (y
// + vofs) & 0x1FF. The slot descriptions and the era go through the VWF (C2/EF65 in the ROM; ldrVwf here).
// boot_loader.md.
void CtMenuRenderLoader(const CtMenuHost* h, uint8_t* fb, int cursor) {
  if (!h || !fb) return;
  if (cursor < 0) cursor = 0; else if (cursor > 3) cursor = 3;
  // The boot Load screen's rows are the Save screen's: C2/D266 reads each valid save's colour into $0D79 and C2/D329
  // draws the slot in it (tiles 0x300 + 20 v, row slot + 1).
  CtMenuSaveSlotColours(h, NULL);
  CtMenuChromeLoaderAt(fb, cursor);        // the chrome finishes its own colour math per line
  memcpy(ldrSnap, fb, sizeof ldrSnap);     // ...so only what the text writes still needs halving
  mDim = 0;
  mText(h, fb, "New Game", 104, 23);                  // BG3 row 1, cols 13-20
  CtMenuSaveSummary cur; int curUsed = 0; memset(&cur, 0, sizeof cur);
  for (int i = 0; i < CT_MENU_SAVE_SLOTS; i++) {
    // BG3 rows 3 / 7 / 11 inverted through BG3's band 2 (vofs 487): (24 - 487) & 0x1FF = 49 (the modulo, not the
    // subtraction).
    int y = 49 + i * 32;
    mBlit16(fb, ctLoaderNumeral[i], 24, y);           // BG3 tiles at cols 3-4, rows 3-4 of the row
    CtMenuSaveSummary s;
    int used = CtMenuSaveSlot(h, i, &s) && CtMenuSaveSlotValid(h->sram, h->sramLen, i);
    int story = used ? h->sram[CtMenuSaveSlotBase(i) + 0x0603] : 0;    // C2/D276 LDA $300603,X
    ldrVwf(h, fb, CtMenuLoaderChapter(story, used), 80, 16, y + 4);   // BG3 cols 10-25, 16 tiles
    if (used && i == cursor) { cur = s; curUsed = 1; }
  }
  // The bottom-left summary window and the party window are the cursor slot's, blank while the cursor sits on New
  // Game or an empty slot.
  if (curUsed) {
    ldrVwf(h, fb, CtMenuLoaderEra(cur.locId), 32, 9, 149);            // BG3 rows 17-18, cols 4-12
    mText(h, fb, "TIME", 24, 169);                                   // BG1 row 20, cols 3-6
    { char t[3]; t[2] = 0;                                            //   cols 8-12
      t[0] = (char)('0' + cur.hh / 10); t[1] = (char)('0' + cur.hh % 10);
      mText(h, fb, t, 64, 169);
      mGlyph(h, fb, 0x2D, 80, 169);                                  //   the ROM's separator tile
      t[0] = (char)('0' + cur.mm / 10); t[1] = (char)('0' + cur.mm % 10);
      mText(h, fb, t, 88, 169); }
    mNumR(h, fb, cur.gold, 96, 185);                                 // BG1 row 22, 'G' at col 12
    mText(h, fb, "G", 96, 185);
    mText(h, fb, "Save", 24, 201);                                   // BG1 row 24, cols 3-6
    mGlyph(h, fb, 0xEE, 64, 201);                                    //   col 8, the ROM's hash tile
    mNumR(h, fb, cur.saveNo, 104, 201);                              //   number right-aligned at col 12
    // The three party panels (BG1 rows 17-18 / 20-21 / 23-24, cols 18-28).
    const uint8_t* sr = h->sram; unsigned base = CtMenuSaveSlotBase(cursor);
    static const int PY[3] = { 145, 169, 193 };
    for (int j = 0; j < 3; j++) {
      int id = sr[base + 0x0580 + j];                                // C2/D1C1: the saved party
      if (id & 0x80) continue;
      const uint8_t* sheet = sr + base + 0x0200 + (size_t)(id & 7) * 0x50;   // C2/D1D3
      int y = PY[j];
      mBlit16(fb, ctLoaderIcon[id & 7], 120, y);                     // BG1 cols 15-16
      mText(h, fb, CtGetName(id & 7), 144, y);
      mText(h, fb, "LV", 192, y);       mStatCap(h, fb, sheet[0x12], 7, 232, y);   // string 17: cap 7
      mText(h, fb, "HP", 144, y + 8);   mNumR(h, fb, sheet[3] | (sheet[4] << 8), 184, y + 8);
      mText(h, fb, "MP", 192, y + 8);   mNumR(h, fb, sheet[7] | (sheet[8] << 8), 232, y + 8);
    }
  }
  // The hand, from the node table: OAM (8, 53/85/117/21). An OBJ renders one line below its OAM Y
  // (ct-field-sprite-pos), so the top left is OAM_Y + 1.
  { int hx, hy; CtMenuLoaderHandOam(cursor, &hx, &hy); mHandCursor(h, fb, hx, hy + 1); }
  // ...and the windowed half colour math band the ROM moves with the cursor: every row but the cursor's is halved in
  // 5-bit space (as on the Save screen's slot list). All four rows are in the window; the New Game bar dims too.
  for (int i = 0; i < 4; i++) {
    if (i == cursor) continue;
    int y0 = ldrRowTop(i);
    for (int yy = y0; yy < y0 + CT_LDR_ROW_H && yy < MH; yy++)
      for (int xx = 16; xx <= 239 && xx < MW; xx++) {
        size_t o = ((size_t)yy * MW + xx) * 3;
        if (!memcmp(fb + o, ldrSnap + o, 3)) continue;      // chrome: its math is done above
        // `math=07` puts BG1/BG3 in the mask too, so the text on a non-cursor row takes the same gradient before the
        // halve, in the chrome's order: clamp at 0, halve, then cap at 31.
        for (int c = 0; c < 3; c++) {
          int v = (fb[o + c] >> 3) + ldrGrad(yy);
          if (v < 0) v = 0;
          v >>= 1;
          if (v > 31) v = 31;
          fb[o + c] = (uint8_t)((v << 3) | (v >> 2));
        }
      }
  }
}

