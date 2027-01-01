// menu_save_pic.c - the drawer of the save and load screens and of the overwrite prompt (docs/DECOUPLING_PLAN.md, phase
// P3). It reads its frame part (frame.h CtFrameSaveMenu) alone, filled once a frame by menu_save.c / menu_load.c; no
// WRAM and no SRAM is read here.
#include <string.h>
#include "rom_tables.h"
#include "romview.h"
#include "menu.h"
#include "tables/menu_chrome.h"       // the BG2 chrome's tiles
#include "tables/menu_loader.h"       // the load screen's BG2 plane, the faces, the numerals, the text's colours
#include "tables/menu_saveform.h"     // the Save screen's BG palettes: the slot buttons' grey marble
#include "menu_priv.h"

static uint8_t saveText[MH * MW * 3];  // the rows' text alone, over SAVE_CLEAR
enum { SAVE_CLEAR = 1 };               // no colour of the screen: 5 bits a channel, so never 1

// A 16x16 RGB blob (the face icons and the big slot numerals). CT_LOADER_ICON_TRANSPARENT marks
// palette index 0, which the PPU leaves showing whatever is underneath.
static void saveBlit16(uint8_t* fb, const uint32_t blob[16][16], int x0, int y0) {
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

// The screens' proportional text: the Save screen's (C2/D296 the slot rows, C2/D3AD the era caption): C2/F90C -> the
// glyph emitter C2/5DC4, advance = C2/60E6[code - 0xA0], over the 12 px glyphs at C2/2060 + code*24; the load screen's
// slot description and era name, in the same glyphs and advances. They are not centred: the pen starts at the block's
// left edge and the ROM string's own leading spaces position it ('  The Queen is Gone', 2 spaces of 4 px, inks at x8), so
// the strings are baked verbatim. The glyph top sits 4 px into the 16 px block. Falls back to the 8x8 menu font when the
// host has no VWF. vwf_engine.md.
static void saveVwf(const CtMenuHost* h, uint8_t* fb, const char* s, int x0, int y) {
  if (!*s) return;
  if (!h->vwfWidth || !h->vwfDraw) { mTextRaw(h, fb, s, x0, y); return; }
  h->vwfDraw(fb, s, x0, y, ctLoaderVwfTone);
}
// The bottom windows, with the era at line `y`: 140 on the Save screen, 149 on the load screen (the same fields and x,
// nine pixels lower: BG1's V is 01F7 there).
static void saveSummary(const CtMenuHost* h, uint8_t* fb, const CtFrameSaveSummary* s, int y) {
  if (s->on && (!s->ask || s->ask == 3)) {
  saveVwf(h, fb, s->era, 32, y);                       // the load screen's BG3 rows 17-18, cols 4-12
  mText(h, fb, "TIME", 24, y + 20);                                  // BG1 row 20, cols 3-6
  { char t[3]; t[2] = 0;                                             //   cols 8-12
    t[0] = (char)('0' + s->hh / 10); t[1] = (char)('0' + s->hh % 10);
    mText(h, fb, t, 64, y + 20);
    mGlyph(h, fb, 0x2D, 80, y + 20);                                 //   the ROM's ':' separator tile
    t[0] = (char)('0' + s->mm / 10); t[1] = (char)('0' + s->mm % 10);
    mText(h, fb, t, 88, y + 20); }
  mNumR(h, fb, s->gold, 96, y + 36);                                 // BG1 row 22, 'G' at col 12
  mText(h, fb, "G", 96, y + 36);
  mText(h, fb, "Save", 24, y + 52);                                  // BG1 row 24, cols 3-6
  mGlyph(h, fb, 0xEE, 64, y + 52);                                   //   col 8, the ROM's '#' tile
  mNumR(h, fb, s->saveNo, 104, y + 52);                              //   number right-aligned at col 12
  }
  if (s->ask & 1) {                                                  // C2/E862-E879: BG3 rows 19-20 and 21-22, col 4, over BG1
    char word[CT_WORD_LINE];
    saveVwf(h, fb, mLabel(h, CT_LOADER_ASK1, word, sizeof word), 32, y + 16);
    saveVwf(h, fb, mLabel(h, CT_LOADER_ASK2, word, sizeof word), 32, y + 32);
  }
  if (!s->on) return;
  for (int j = 0, py = y - 4; j < 3; j++) {                          // the party: BG1 rows 17-18 / 20-21 / 23-24
    const CtFrameSaveMember* c = &s->member[j];
    if (!c->on) continue;                                            // C2/D41B: no one there, and the next one takes the line
    if (c->charId < 7) saveBlit16(fb, ctLoaderIcon[c->charId], 120, py);   // BG1 cols 15-16 (C2/D481 reads on past its seven)
    mTextRaw(h, fb, c->name, 144, py);
    mText(h, fb, "LV", 192, py);       mStatCap(h, fb, c->lv, 7, 232, py);   // string 17: cap 7
    mText(h, fb, "HP", 144, py + 8);   mNumR(h, fb, c->hp, 184, py + 8);
    mText(h, fb, "MP", 192, py + 8);   mNumR(h, fb, c->mp, 232, py + 8);
    py += 24;                                                        // C2/D440-D446
  }
}
// The text of one row (32 lines from y0), laid over the chrome. On a non-cursor row (`dim`) `math=07` has BG1 and BG3 in the
// mask, so the text takes the fixed colour (the list's ramp, `d5` per line) before the halve, in the chrome's order: clamp
// at 0, halve, then cap at 31. The chrome's own math is done.
static void saveTextRow(uint8_t* fb, int y0, const int8_t* d5, int dim) {
  for (int yy = y0; yy < y0 + 32 && yy < MH; yy++)
    for (int xx = 0; xx < MW; xx++) {
      const size_t o = ((size_t)yy * MW + xx) * 3;
      if (saveText[o] == SAVE_CLEAR) continue;
      memcpy(fb + o, saveText + o, 3);
      if (!dim || xx < 16 || xx > 239) continue;
      for (int c = 0; c < 3; c++) {
        int v = (fb[o + c] >> 3) + d5[yy];
        if (v < 0) v = 0;
        v >>= 1;
        if (v > 31) v = 31;
        fb[o + c] = (uint8_t)((v << 3) | (v >> 2));
      }
    }
}

// ---- The Save screen (C2/CED4) ----
// The non-cursor slot rows are in the ROM's windowed half colour math band, which it moves with the cursor (`math=07
// half=1` on the non-cursor rows' 32 lines, W1 = 16..239): the lines mChromeTM halves. -1 = none (the preview).
static void saveHalfBand(int cursor) {
  memset(mHalfBand, 0, MH);
  if (cursor < 0) return;
  for (int i = 0; i < CT_MENU_SAVE_SLOTS; i++)
    if (i != cursor) for (int yy = 16 + i * 32; yy < 48 + i * 32; yy++) mHalfBand[yy] = 1;
}
// The overwrite prompt, over the slot list.
static void savePrompt(const MenuChromeLook* screen, uint8_t* fb, const CtFrameSaveMenu* f) {
  const CtMenuHost* h = screen->h;
  // $FF:C16F through C2/ED31 (C2/D4BB): op 08 (C2/F332, the BG2 buffer $3E00), op 02 (the backup of (2, 2) 28 x 12), op 04,
  // the window. It is BG2, like the Save chrome, so it takes the chrome's ramp and, on the non-cursor rows' lines, the
  // band's half colour math (C2/D4BB leaves the band where the list's cursor put it); its cells are the window
  // colour's (C2/C511 / C2/ED08).
  static uint16_t tm[CT_MENU_CHROME_TMW * CT_MENU_CHROME_TMH];
  memset(tm, 0, sizeof tm);
  if (h->rom && h->romLen > ROM_SAVE_PROMPT_PROGRAM + 17 && CtRomByte(h->rom, 0x400000L, (long)(ROM_SAVE_PROMPT_PROGRAM + 10)) == 0x04)
    mRomWindowCells(h, tm, CtRomPtr(h->rom, h->romLen, ROM_SAVE_PROMPT_PROGRAM + 11, 6), f->promptColour);
  saveHalfBand(f->cursor);
  // ...but not under the prompt: C2/D4BB sets $0D13 = 75 (C2/D4D5 puts back 59), switching on HDMA channel 5 ->
  // $2129 (window 2's right edge) from FF/BAE3's table (`10 00 50 EF 01 00`: lines 16-95 = 0xEF), and the Save screen's
  // register record (FF:BCE6 = $2123..$212F: W1 16..239, W2 left FF:BCEB = 0xB0, $212B = 08 -> the colour window is W1
  // XOR W2) takes x 176..239 of those lines out of the colour math, the ramp and the band.
  MenuChromeLook look = *screen;
  int16_t w2[MH][2];
  if (h->rom && h->romLen > ROM_SAVE_PROMPT_LEFT) {
    for (int y = 0; y < MH; y++) { w2[y][0] = 1; w2[y][1] = 0; }
    long t = ROM_SAVE_PROMPT_HDMA; int line = 0;
    for (int g = 0; g < 16 && CtRomByte(h->rom, 0x400000L, (long)(t)) && line < MH; g++, t += 2) {
      int n = CtRomByte(h->rom, 0x400000L, (long)(t)) & 0x7F, r = CtRomByte(h->rom, 0x400000L, (long)(t + 1));
      for (int k = 0; k < n && line < MH; k++, line++) { w2[line][0] = CtRomByte(h->rom, 0x400000L, (long)(ROM_SAVE_PROMPT_LEFT)); w2[line][1] = (int16_t)r; }
    }
    look.noMath = (const int16_t (*)[2])w2;
  }
  mChromeTM(&look, fb, tm, 2, ctMenuChromeSavePal, mWinGrad(5));
  saveHalfBand(-1);
  mText(h, fb, "Erase", 188, 28);
  mText(h, fb, "old",   188, 40);
  mText(h, fb, "save?", 188, 52);
  mText(h, fb, "Yes",   200, 64);
  mText(h, fb, "No",    200, 80);
  mHandCursor(h, fb, f->promptHand.x, f->promptHand.y);
}

// The Save screen, its BG2 chrome included. The cursor's row is bright; with no cursor (the ribbon's hover preview, on
// the ribbon's own chrome) every row is.
void CtMenuDrawSave(const CtMenuHost* host, uint8_t* fb, const CtFrameSaveMenu* f) {
  if (!host || !fb) return;
  CtMenuHost art = *host; art.mem = NULL; art.sram = art.sramPanel = NULL;   // (the text and the art alone)
  const CtMenuHost* h = &art;
  const MenuChromeLook look = { .h = h, .windows = &f->windows, .slot = f->slot };   // (C2/D266: each save's own colour)
  if (f->cursor >= 0) {
    saveHalfBand(f->cursor);
    CtMenuChrome(&look, fb, 6, 5, 0);
    saveHalfBand(-1);
  } else CtMenuChrome(&look, fb, 0, 5, 0);
  // The three slot buttons are the BG2 chrome (beveled tiles 0x300-0x313 at tile rows 2-5/6-9/10-13 = y 8/40/72, each
  // 32 px tall, cols 2-29), laid by CtMenuChrome; only the per-slot text is drawn here: the slot number and the chapter
  // title or "No data".
  memset(saveText, SAVE_CLEAR, sizeof saveText);
  for (int i = 0; i < CT_MENU_SAVE_SLOTS; i++) {
    int y = 16 + i * 32;                                  // slot i button top = BG2 tile rows 2/6/10 (y16/48/80)
    mDim = 4;                                             // Save text = the entered-Save BG3 palette 4 (231 body)
    char num[2] = { (char)('1' + i), 0 };
    // The slot number is VWF too, centred in the button's first four tiles, x[16,48), with the expression the row text
    // uses in x[80,208) (the advances are C2/60E6's).
    { int nw = h->vwfWidth ? h->vwfWidth(num) : (int)strlen(num) * 8;
      saveVwf(h, saveText, num, 16 + (32 - nw) / 2, y + 12); }
    // `C2/D296` renders the title through the VWF (C2/F90C) into the buffer at $0DC5, at y+12, in the x[80,208) field.
    saveVwf(h, saveText, f->slot[i].title, 80, y + 12);
    mDim = 0;
    saveTextRow(fb, 16 + i * 32, mWinGrad(5), f->cursor >= 0 && i != f->cursor);
  }
  // The two bottom panels: the boot Load screen's fields (CtMenuDrawLoader), same offsets and x, nine pixels higher
  // (era 140, TIME 160, gold 176, Save # 192, party rows 136 / 160 / 184).
  saveSummary(h, fb, &f->sum, 140);
  if (f->hand.on && f->cursor >= 0) mHandCursor(h, fb, f->hand.x, f->hand.y);
  if (f->prompt) savePrompt(&look, fb, f);
}

// ---- The load screen (menu mode 0, screen $0E) ----
// The per-line chrome composer (disasm/notes/boot_loader.md).
// BG2VOFS ($2110) runs in three bands, map line = (y + vofs(y)) & 0x1FF: y 1..40 vofs 0x00FF (the "New Game" bar),
// 41..136 vofs 0x01E7 (the three slots), 137..216 vofs 0x01F7 (the two bottom windows). The colour math is C2/86DD's
// ramp per bar; the non-cursor rows also halve (`math=07 half=1`), applied over the whole band afterwards so the text
// picks it up.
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
// `over` = a window over the list ("Erase old save?"): what tm does not map stays, and the window keeps out of the math.
static void mChromeTMScroll(const MenuChromeLook* look, uint8_t* fb, const uint16_t* tm, const uint8_t (*pal)[16][3],
                            int cursor, int over) {
  MenuChromeArt art;
  mChromeArt(look, pal, &art);
  if (!over) memset(fb, 0, (size_t)MW * MH * 3);       // index 0 / unmapped tiles = backdrop black
  for (int py = 0; py < MH; py++) {
    int v = ctMenuLoaderBand[CT_MENU_LOADER_NBAND - 1].vofs;   // past the table the register holds
    for (int b = 0; b < CT_MENU_LOADER_NBAND; b++)      // (py is the scanline; the table's first is line 1)
      if (py - 1 >= ctMenuLoaderBand[b].y0 && py - 1 <= ctMenuLoaderBand[b].y1) { v = ctMenuLoaderBand[b].vofs; break; }
    int ml = (py + v) & 0x1FF;                         // 32x64 map = 512 lines, second screen at +32 rows
    int dim = ldrRowOfLine(py) >= 0 && ldrRowOfLine(py) != cursor;   // `math=07 half=1`
    const uint16_t* row = tm + (ml >> 3) * 32;
    int sub = ml & 7;
    for (int tx = 0; tx < 32; tx++) {
      uint16_t e = row[tx];
      int tile = e & 0x3FF, pl = (e >> 10) & 7;
      int ti = tile - CT_MENU_CHROME_TILE0;
      if (ti < 0 || ti >= CT_MENU_CHROME_NTILE) continue;
      const uint8_t* g = mChromeTile(&art, ti, pl);   // (a saved slot in its own colour: C2/D266 $0D79 -> C2/ECDB)
      int isWin = (tile >= 0x3DC && tile <= 0x3EF) || (tile >= 0x300 && tile <= 0x313);
      int gy = (e & 0x8000) ? (7 - sub) : sub;          // V flip
      for (int xx = 0; xx < 8; xx++) {
        int px = tx * 8 + xx;
        if (px >= MW) break;
        int gx = (e & 0x4000) ? (7 - xx) : xx;          // H flip
        int val = g[gy * 8 + gx];
        const uint8_t* Pv = art.ink[pl][val];           // (the slot's own row, C2/ED08)
        int r = Pv[0], gg = Pv[1], b2 = Pv[2];
        if (isWin && !over) {                           // COLDATA carries a 5-bit intensity and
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
static int ldrRowTop(int row) { return (row == 3) ? 9 : 41 + 32 * (row & 3); }
// CtMenuWindowOp04's cells, into the plane's map from the window's corner.
static void ldrWindowPut(void* corner, int c, int r, uint16_t v) { ((uint16_t*)corner)[r * 32 + c] = v; }

// The load screen's "Erase old save?" (C2/E891): $FF:C391 through C2/ED31, whose op 04 is the Save screen's window (FF/C3A8: 8 x 10
// tiles at (22, 2)); BG2's band 2 puts it at lines 41-120. $0D13 = 7F switches on channel 5, FF/BBD3's `28 00 50 EF 01 00`:
// on those lines window 2 ends at 0xEF, so x 176-239 is out of the colour math, as under the Save screen's.
static void ldrPrompt(const CtMenuHost* h, uint8_t* fb, const CtFrameSaveMenu* f) {
  static uint16_t tm[64 * 32];
  memset(tm, 0, sizeof tm);
  if (h->rom && h->romLen > ROM_ERASE_PROMPT_PROGRAM + 32 && CtRomByte(h->rom, 0x400000L, ROM_ERASE_PROMPT_PROGRAM + 0x13) == 0x04)
    mRomWindowCells(h, tm, CtRomPtr(h->rom, h->romLen, ROM_ERASE_PROMPT_PROGRAM + 0x14, 6), f->promptColour);
  mChromeTMScroll(&(MenuChromeLook){ .h = h, .slot = f->slot }, fb, tm, ctMenuChromeLoaderPal, f->cursor, 1);
  mText(h, fb, "Erase", 188, 53);
  mText(h, fb, "old",   188, 65);
  mText(h, fb, "save?", 188, 77);
  mText(h, fb, "Yes",   200, 89);
  mText(h, fb, "No",    200, 105);
  mHandCursor(h, fb, f->promptHand.x, f->promptHand.y);
}

// The load screen. Every y is a BG map row through its layer's band
// table ($210E BG1VOFS: 40 lines @ $FFFF then $01F7; $2112 BG3VOFS: 40 @ $01F1, 96 @ $01E7, 80 @ $01F7), map_line = (y
// + vofs) & 0x1FF. The slot descriptions and the era go through the VWF (C2/EF65 in the ROM; saveVwf here).
// boot_loader.md.
void CtMenuDrawLoader(const CtMenuHost* host, uint8_t* fb, const CtFrameSaveMenu* f) {
  if (!host || !fb) return;
  CtMenuHost art = *host; art.mem = NULL; art.sram = art.sramPanel = NULL;   // (the text and the art alone)
  const CtMenuHost* h = &art;
  // The boot Load screen's rows are the Save screen's: C2/D266 reads each valid save's colour into $0D79 and C2/D329
  // draws the slot in it (tiles 0x300 + 20 v, row slot + 1).
  // The BG2 chrome: the same tiles and gradient as the other menu screens, through this screen's per-line scroll; it
  // finishes its own colour math per line, so only the text's is left.
  static uint16_t tm[sizeof ctMenuChromeLoaderTM / 2];
  memcpy(tm, ctMenuChromeLoaderTM, sizeof tm);
  if (f->plus) {                                       // C2/E7FF, FF:C36B: two windows over the "New Game" bar
    static const uint8_t win[2][6] = { { 0x8B, 3, 2, 33, 14, 4 }, { 0x8B, 3, 16, 33, 14, 4 } };
    for (int i = 0; i < 2; i++) CtMenuWindowOp04(h->rom, h->romLen, win[i], 0, ldrWindowPut, tm + win[i][3] * 32 + win[i][2]);
  }
  mChromeTMScroll(&(MenuChromeLook){ .h = h, .slot = f->slot }, fb, tm, ctMenuChromeLoaderPal, f->cursor, 0);
  memset(saveText, SAVE_CLEAR, sizeof saveText);
  mDim = 0;
  if (f->plus) { mText(h, saveText, "New Game", 40, 23); mText(h, saveText, "New Game +", 144, 23); }   // FF:C36B: texts 15 and 26
  else mText(h, saveText, "New Game", 104, 23);             // BG3 row 1, cols 13-20
  for (int i = 0; i < CT_MENU_SAVE_SLOTS; i++) {
    // BG3 rows 3 / 7 / 11 inverted through BG3's band 2 (vofs 487): (24 - 487) & 0x1FF = 49 (the modulo, not the
    // subtraction).
    int y = 49 + i * 32;
    saveBlit16(saveText, ctLoaderNumeral[i], 24, y);      // BG3 tiles at cols 3-4, rows 3-4 of the row
    saveVwf(h, saveText, f->slot[i].title, 80, y + 4);      // BG3 cols 10-25, 16 tiles
  }
  saveSummary(h, fb, &f->sum, 149);
  // ...and the windowed half colour math band the ROM moves with the cursor: every row but the cursor's is halved in
  // 5-bit space (as on the Save screen's slot list). All four rows are in the window; the New Game bar dims too.
  int8_t d5[MH];
  for (int y = 0; y < MH; y++) d5[y] = (int8_t)ldrGrad(y);
  for (int i = 0; i < 4; i++) saveTextRow(fb, ldrRowTop(i), d5, i != f->cursor);
  if (f->hand.on) mHandCursor(h, fb, f->hand.x, f->hand.y);      // (a sprite: no colour math)
  if (f->prompt) ldrPrompt(h, fb, f);
}
