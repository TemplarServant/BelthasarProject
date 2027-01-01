// menu_draw.c -- what every menu screen is drawn with: the windows, the text and numbers, the icons, the party's panels and
// figures.
#include <string.h>
#include "rom_tables.h"
#include "romview.h"
#include "tables/menu_icons.h"   // captured OBJ ribbon icons (6 base + 6 selected-highlight, 16x16 RGBA)
#include "tables/menu_chrome.h"  // BG2 chrome: marble desktop + dark-blue window panels + ribbon box
#include "tables/menu_wingrad.h"  // the ROM's window-gradient lists ($FF:BBF2), run through C2/86DD below
#include "tables/menu_arrow.h"   // the ribbon selection cursor arrow (OBJ tile 0x22, 16x16, pal7)
#include "tables/menu_saveform.h" // Save-screen (opt5) BG palette: the slot buttons' grey-marble CGRAM
#include "marks8.h"
#include "menu_priv.h"   // the helpers menu.c shares with the menu_*.c files

// Alpha-blit an [w x hh] RGBA8888 bitmap (defined with the party sprites).
void mBlitRGBA(uint8_t* fb, const unsigned char* rgba, int w, int hh, int x0, int y0);
// C2/9E76, the member column's selection: for panels k = 0..2, C2/EC93 over six rows from 2 + 6k and twelve columns
// from 2, on BG1 ($2E84 + 0x180k) and BG2 (+$1000): attr = (attr & 0F) | (k == $0412 ? 00 : 10). The cursor's panel
// keeps its palette, the others take palette | 4 (the dim CGRAM rows); the box's right frame column (14) is outside
// the twelve and stays.
const uint16_t* mChromeApplyCharSel(const uint16_t* tm, uint16_t* scratch, int selSlot) {
  memcpy(scratch, tm, sizeof(uint16_t) * CT_MENU_CHROME_TMW * CT_MENU_CHROME_TMH);
  for (int k = 0; k < 3; k++)
    for (int r = 2 + 6 * k; r < 8 + 6 * k && r < CT_MENU_CHROME_TMH; r++)
      for (int c = 2; c < 14; c++) {
        uint16_t w = scratch[r * CT_MENU_CHROME_TMW + c];
        int attr = ((w >> 8) & 0x0F) | (k == selSlot ? 0x00 : 0x10);             // C2/ECC2 AND #0F / ORA
        scratch[r * CT_MENU_CHROME_TMW + c] = (uint16_t)((w & 0x00FF) | (attr << 8));
      }
  return scratch;
}
// SNES 5-bit -> 8-bit channel expand (c8 = (c5<<3)|(c5>>2)).
int mExp5(int c5) { if (c5 < 0) c5 = 0; if (c5 > 31) c5 = 31; return (c5 << 3) | (c5 >> 2); }

// ---- The window gradient (C2/86DD; disasm/notes/menu2_window_gradient.md) ----
// An HDMA channel over $2131/$2132 adds a grey fixed colour down each window and subtracts it on the way out: one
// 16-step ramp +8..-7 per window. C2/86DD walks the [kind, height] list at $FF:BBF2 (ctMenuWinList; 0x80 = end, kind 0
// = a flat band, 1 = a ramp) and carries the remainder ($A019 = height * 16, $A01B += $A019 a step).
static void mWinRamp(const uint8_t* lst, int8_t* d5) {
  int y = 0, acc = 0;
  for (int i = 0; i < 16 && y < MH; i += 2) {
    if (lst[i] & 0x80) break;                        // C2/871A BMI -- the one-byte terminator
    int h = lst[i + 1];
    if (lst[i] == 0) {                               // C2/875B: a flat band of `h` lines
      for (int k = 0; k < h && y < MH; k++) d5[y++] = 0;
    } else {
      int step = h * 16;                             // C2/8720: $A019 = height * 16
      for (int s = 0; s < 16; s++) {
        acc = (acc + step) & 0xFFFF;                 // C2/8733: $A01B += $A019
        int n = acc >> 8;                            // C2/873D: the line count is the integer part
        acc &= 0x00FF;                               // C2/8743: STZ $A01C -- keep the fraction
        for (int k = 0; k < n && y < MH; k++) d5[y++] = (int8_t)(8 - s);
      }
    }
  }
  while (y < MH) d5[y++] = 0;
}
// The ramp for one ribbon option, built on demand and memoised.
const int8_t* mWinGrad(int opt) {
  static int8_t cache[CT_MENU_WINLIST_N][MH];
  static int built[CT_MENU_WINLIST_N];
  if (opt < 0) opt = 0; else if (opt > CT_MENU_WINLIST_N - 1) opt = CT_MENU_WINLIST_N - 1;
  if (!built[opt]) { mWinRamp(ctMenuWinList[opt], cache[opt]); built[opt] = 1; }
  return cache[opt];
}
// Public, for --wingradtest (graded against the bands `ct.exe --hdma` reads off the oracle).
const int8_t* CtMenuWinGradRamp(int opt) { return mWinGrad(opt); }
void mChromeArt(const MenuChromeLook* look, const uint8_t (*pal)[16][3], MenuChromeArt* a) {
  memset(a, 0, sizeof *a);
  memcpy(a->ink, pal, sizeof a->ink);
  if (look->windows) {
    const MenuWindowSet* w = mWindowSet(look->h, look->windows->colour & 7);
    const MenuWindowSet* dim = look->windows->dim >= 0 ? mWindowSet(look->h, look->windows->dim & 7) : NULL;
    if (w) a->window = w->tile;
    if (w) memcpy(a->ink[0] + 8, w->row, sizeof w->row);
    if (dim) memcpy(a->ink[4] + 8, dim->dimRow, sizeof dim->dimRow);
  }
  // A saved slot in its own colour (C2/D266 reads each valid save's $2991 into $0D79,Y; C2/D329 draws it on palette
  // slot + 1). An empty slot keeps 0, which is the captured one.
  for (int i = 0; i < 3 && look->slot; i++) {
    const int v = look->slot[i].colour;
    const MenuWindowSet* s = v > 0 && v <= 7 ? mWindowSet(look->h, v) : NULL;
    if (!s) continue;
    a->slot[i] = s->tile;
    memcpy(a->ink[i + 1] + 8, s->row, sizeof s->row);
  }
}
const uint8_t* mChromeTile(const MenuChromeArt* a, int ti, int pl) {
  const int s = ti - (0x300 - CT_MENU_CHROME_TILE0), w = ti - (0x3DC - CT_MENU_CHROME_TILE0);
  if (s >= 0 && s < 20 && pl >= 1 && pl <= 3 && a->slot[pl - 1]) return a->slot[pl - 1][s];
  return (a->window && w >= 0 && w < 20) ? a->window[w] : ctMenuChromeTile[ti];
}
// The windowed half colour math (`math=07 half=1` inside W1 = 16..239): on a line of this band the PPU adds the fixed
// colour to the layer's colour, clamps at 0, halves, and only then caps at 31 -- one ALU pass, so a white border (31)
// + 8 reads 19, not the 15 that halving the capped sum gives. The boot Load screen's scroll chrome and the X menu's
// Save list use it.
uint8_t mHalfBand[MH];
uint8_t* mChromeZero;   // when set, mChromeTM marks the pixels its tiles leave at colour 0 (the layers below show)
int g_picUnseen;        // this frame's picture is not looked at (motion.h)
void mChromeTM(const MenuChromeLook* look, uint8_t* fb, const uint16_t* tm, int mode, const uint8_t (*pal)[16][3],
               const int8_t* d5) {
  if (g_picUnseen) return;
  // d5 = the per-line 5-bit COLDATA delta mWinGrad() generated for this screen's window list.
  MenuChromeArt art;
  mChromeArt(look, pal, &art);
  for (int ty = 0; ty < CT_MENU_CHROME_TMH; ty++)
    for (int tx = 0; tx < CT_MENU_CHROME_TMW; tx++) {
      uint16_t e = tm[ty * CT_MENU_CHROME_TMW + tx];
      int tile = e & 0x3FF, pl = (e >> 10) & 7;
      int isBox = (tile >= 0x3A4 && tile <= 0x3AC);    // the 9 ribbon-box pieces
      if (mode == 0 && isBox) continue;
      if (mode == 1 && !isBox) continue;
      int ti = tile - CT_MENU_CHROME_TILE0;
      if (ti < 0 || ti >= CT_MENU_CHROME_NTILE) continue;
      const uint8_t* g = mChromeTile(&art, ti, pl);
      // The whole dark window -- the frame bevel (0x3DC-0x3E7), the panel fill (0x3E8-0x3EF) and the Save buttons
      // (0x300-0x313) -- takes the colour-math ramp (mWinGrad); the marble and the ribbon box stay flat (the ROM
      // keeps them outside the colour window, HDMA ch1 -> $2126).
      int isWin  = (tile >= 0x3DC && tile <= 0x3EF) || (tile >= 0x300 && tile <= 0x313);
      for (int yy = 0; yy < 8; yy++)
        for (int xx = 0; xx < 8; xx++) {
          int v = g[yy * 8 + xx], px = tx * 8 + xx, py = ty * 8 + yy;
          if (px < MW && py < MH) {                    // index 0 = backdrop black (opaque background)
            if (mChromeZero) mChromeZero[py * MW + px] = (uint8_t)(v == 0);
            const uint8_t* C = art.ink[pl][v];
            int r = C[0], gg = C[1], b = C[2];
            if (isWin && !(look->noMath && px >= look->noMath[py][0] && px <= look->noMath[py][1])) {
              // COLDATA carries a 5-bit intensity that CGADSUB adds to or subtracts from the 5-bit palette colour:
              // conv5(clamp(v5 + d5)). Palette entries are stored as conv5(v5), so >> 3 recovers v5.
              int dd = d5[py];
              int c0 = (r >> 3) + dd, c1 = (gg >> 3) + dd, c2 = (b >> 3) + dd;
              if (mHalfBand[py] && px >= 16 && px <= 239) {  // clamp at 0, halve, then cap (the band's order)
                c0 = (c0 < 0 ? 0 : c0) >> 1; c1 = (c1 < 0 ? 0 : c1) >> 1; c2 = (c2 < 0 ? 0 : c2) >> 1;
              }
              c0 = c0 < 0 ? 0 : c0 > 31 ? 31 : c0;
              c1 = c1 < 0 ? 0 : c1 > 31 ? 31 : c1;
              c2 = c2 < 0 ? 0 : c2 > 31 ? 31 : c2;
              r = (c0 << 3) | (c0 >> 2); gg = (c1 << 3) | (c1 >> 2); b = (c2 << 3) | (c2 >> 2);
            }
            uint8_t* d = fb + ((size_t)py * MW + px) * 3;
            d[0] = (uint8_t)r; d[1] = (uint8_t)gg; d[2] = (uint8_t)b;
          }
        }
    }
}
// Draw the chrome for a menu screen. screen 0 = the ribbon (opt picks the per-option layout); 1..6 = the entered
// sub-screen; mode as in mChromeTM. The Save screen (opt 5) uses ctMenuChromeSavePal, the grey-marble palettes of
// its slot buttons (pal1/2/3). The Equip/Status screen and its preview tone the member boxes: mChromeMembers, below.
void CtMenuChrome(const MenuChromeLook* look, uint8_t* fb, int screen, int opt, int mode) {
  if (!fb) return;
  if (opt < 0) opt = 0; else if (opt > 5) opt = 5;
  int si = screen - 1; if (si < 0) si = 0; else if (si > 5) si = 5;
  const uint16_t* tm = (screen == 0) ? ctMenuChromeRibbonTM[opt] : ctMenuChromeEnteredTM[si];
  const uint8_t (*pal)[16][3] = (opt == 5) ? ctMenuChromeSavePal : ctMenuChromePal;
  // The window list: the ROM sets $7E:9D99 from the ribbon hover and does not rewrite it on entry, so an entered
  // screen N uses option N-1's list.
  int li = (screen > 0) ? (screen - 1) : opt;
  // The map goes through as captured: the member select's re-tone (C2/9E76, mChromeMembers) and the Form's (C2/CC4F) are
  // their drawers' (menu_equip_pic.c, menu_form_pic.c).
  mChromeTM(look, fb, tm, mode, pal, mWinGrad(li));
}
// The member select's windows (screen 1; `preview` = the ribbon's opt 0) with C2/9E76 over the member boxes: row
// `brightRow` keeps its palette, the others are dim. Both views use the same window list. Mode 0.
void mChromeMembers(const MenuChromeLook* look, uint8_t* fb, int preview, int brightRow) {
  static uint16_t scratch[CT_MENU_CHROME_TMW * CT_MENU_CHROME_TMH];
  const uint16_t* tm = preview ? ctMenuChromeRibbonTM[0] : ctMenuChromeEnteredTM[0];
  mChromeApplyCharSel(tm, scratch, brightRow);
  mChromeTM(look, fb, scratch, 0, ctMenuChromePal, mWinGrad(0));
}

// The entered Equip/Status detail chrome: after A on a character the left column becomes three boxes -- [char stat]
// [slot type "Weapon"] [item list] -- plus one tall right box (portrait, gear, stats). A different BG2 tilemap from
// the char select's (ctMenuChromeEnteredTM[0]), captured at word 0x6000 (_gen_menuchrome_equip.py). Mode 0.
void CtMenuChromeEquip(const MenuChromeLook* look, uint8_t* fb) {
  if (!fb) return;
  mChromeTM(look, fb, ctMenuChromeEquipTM, 0, ctMenuChromePal, mWinGrad(0));
}
// The candidate-list chrome (substate 3, C2/9CA5): C2/A41A's block copies $FF:BEA4 and $FF:BEEC raise the item-list box
// 4 tile rows and bring the description bar from the backup; captured at word 0x6000 (_gen_menuchrome_equiplist.py).
// The gear panel's window ends at line 207: tile rows 26-27 (y >= 208) are the marble desktop. menu2_equip_change.md.
// One band of a captured chrome tilemap (`tm`: tile rows rowLo..rowHi, columns colLo..colHi) drawn shifted down by
// yShift and clipped to screen rows [clipTop, clipBot), the window tiles taking the ramp of the destination line.
// `csDim` >= 0 re-tones rows 2-7 (a member box) by C2/9E76's palette | 4; -1 keeps the map's own palettes.
const int8_t* mChromeRowsGrad;   // the window ramp mChromeRowsTM paints with (0 = option 0's list)
// The settled candidate list's window ramp. Through the climb the colour-math bands are option 0's list (flat 16, one
// 192-line ramp in 12-line steps); once the list is open the ramp stops at line 176 and the description bar gets its
// own, lines 177-208 in 2-line steps 8 .. -7 (C2/86DD over a 32-line ramp; C2/A41A re-points the band table after the
// loop: $9694 = $969A, $9696 = $9300, $9698 = $0025). In this port's numbering (HDMA line - 1) that is y 176..207.
const int8_t* mWinGradEquipList(void) {
  static int8_t g[MH]; static int built;
  if (!built) {
    const int8_t* base = mWinGrad(0);
    for (int y = 0; y < MH; y++) g[y] = base[y];
    for (int y = 176; y < 208 && y < MH; y++) g[y] = (int8_t)(8 - (y - 176) / 2);
    built = 1;
  }
  return g;
}
void mChromeRowsTM(const MenuChromeLook* look, uint8_t* fb, const uint16_t* tm, int rowLo, int rowHi, int colLo, int colHi,
                   int yShift, int csDim, int clipTop, int clipBot) {
  MenuChromeArt art;
  mChromeArt(look, ctMenuChromePal, &art);
  for (int ty = rowLo; ty <= rowHi; ty++)
    for (int tx = colLo; tx <= colHi; tx++) {
      uint16_t e = tm[ty * CT_MENU_CHROME_TMW + tx];
      int tile = e & 0x3FF, pl = (e >> 10) & 7, ti = tile - CT_MENU_CHROME_TILE0;
      if (ti < 0 || ti >= CT_MENU_CHROME_NTILE) continue;
      const uint8_t* g = mChromeTile(&art, ti, pl);
      int isWin = (tile >= 0x3DC && tile <= 0x3EF) || (tile >= 0x300 && tile <= 0x313);
      if (isWin && csDim >= 0 && ty >= 2 && ty < 8 && tx < 14)       // a member box: C2/9E76's palette | 4 when dim
        pl = (pl & 3) | (csDim ? 4 : 0);
      for (int yy = 0; yy < 8; yy++)
        for (int xx = 0; xx < 8; xx++) {
          int v = g[yy * 8 + xx], px = tx * 8 + xx, py = ty * 8 + yy + yShift;
          if (px >= MW || py < clipTop || py >= clipBot) continue;   // clip to the box window
          const uint8_t* C = art.ink[pl][v];
          int r = C[0], gg = C[1], b = C[2];
          if (isWin) {                                    // the ramp at the destination line
            int dd = (mChromeRowsGrad ? mChromeRowsGrad : mWinGrad(0))[py];   // (screen 1 keeps option 0's list)
            int c0 = (r >> 3) + dd, c1 = (gg >> 3) + dd, c2 = (b >> 3) + dd;
            c0 = c0 < 0 ? 0 : c0 > 31 ? 31 : c0;
            c1 = c1 < 0 ? 0 : c1 > 31 ? 31 : c1;
            c2 = c2 < 0 ? 0 : c2 > 31 ? 31 : c2;
            r = (c0 << 3) | (c0 >> 2); gg = (c1 << 3) | (c1 >> 2); b = (c2 << 3) | (c2 >> 2);
          }
          if (isWin) { r = r < 0 ? 0 : r > 255 ? 255 : r; gg = gg < 0 ? 0 : gg > 255 ? 255 : gg; b = b < 0 ? 0 : b > 255 ? 255 : b; }
          uint8_t* d = fb + ((size_t)py * MW + px) * 3;
          d[0] = (uint8_t)r; d[1] = (uint8_t)gg; d[2] = (uint8_t)b;
        }
    }
}

// (The play clock, C2/85AE, is player.c's CtMenuClockTick: the third routine of the pad latch C2/84D2.)

// -------------------------------------------------------------- text helpers
// ASCII -> CT charset code (the menu font is indexed by CT code; the name-entry grid's mapping: 'A' = 0xA0,
// 'a' = 0xBA, '0' = 0xD4, ':' = 0xE3, '/' = 0xE0).
static int mCode(char a) {
  if (a & 0x80) return (uint8_t)a;                   // a CT code as it is (CtNameText)
  if (a >= 'A' && a <= 'Z') return 0xA0 + (a - 'A');
  if (a >= 'a' && a <= 'z') return 0xBA + (a - 'a');
  if (a >= '0' && a <= '9') return 0xD4 + (a - '0');
  switch (a) { case ':': return 0xE3; case '/': return 0xE0; case '.': return 0xE8;
               case '+': return 0xEC; case '!': return 0xDE; case '?': return 0xDF;
               case '%': return 0xED; case '&': return 0xE4;
               case '(': return 0xE5; case ')': return 0xE6; case '\'': return 0xE7;
               case ',': return 0xE9; case '=': return 0xEA; case '-': return 0xEB;
               case '#': return 0xF3; }   // the CT charset (assets/text.py's table; 0xEC '+' serves the
                                          // equip bonus line "Magic +2")
  return -1;                                         // space / unmapped: skip 8px
}
// When mDim != 0 the text/number helpers draw through the dim glyph (non-focused party panel, pal4). Default 0
// (bright pal0); mCharPanel sets and clears it around a panel.
int mDim = 0;
// A top clip line: mText/mNumR/mBlitIndexed skip glyphs and blits whose top is above it (the equip entry push, so a
// stat box scrolled off the window's top does not draw over the marble). 0 = no clip.
int mClipTop = 0;
// The matching bottom clip line (exclusive). The ROM masks BG1 to the window boxes, so text the tilemap still holds
// does not show when a box shrinks: the candidate list's chrome ends the right box at tile row 21 (y176) while EXP/NEXT
// stay in the BG1 buffer ($7E:0345E/$7E:0349E). MH = no clip.
int mClipBot = MH;
// mDim 6 / 7 = BG1 palette 1 / 5 of the menu CGRAM (ctMenuChromePal rows 1 / 5, the text's colours 5-7: a 2bpp glyph
// laid as 4bpp with plane 2 = plane 0 | plane 1, pixel v -> colour 4 + v): C2/A1EF's `$0D5D` = 4 -- a member's
// current HP at or under a tenth of the maximum -- and that row dimmed (C2/9E76, palette | 4).
static void mGlyphPalRow(const CtMenuHost* h, uint8_t* fb, int code, int x, int y, int row) {
  if (!h->menuFont2bpp) return;
  uint8_t own[16]; const uint8_t* g = CtMarkTile(h->menuFont2bpp, code, own);
  for (int yy = 0; yy < 8; yy++) {
    int b0 = g[yy * 2], b1 = g[yy * 2 + 1];
    for (int xx = 0; xx < 8; xx++) {
      int bit = 7 - xx, v = ((b0 >> bit) & 1) | (((b1 >> bit) & 1) << 1);
      int px = x + xx, py = y + yy;
      if (!v || px < 0 || px >= MW || py < 0 || py >= MH) continue;
      memcpy(fb + ((size_t)py * MW + px) * 3, ctMenuChromePal[row & 7][4 + v], 3);
    }
  }
}
static void mGlyphSel(const CtMenuHost* h, uint8_t* fb, int code, int x, int y) {
  if (mDim == 6 || mDim == 7) { mGlyphPalRow(h, fb, code, x, y, mDim == 6 ? 1 : 5); return; }
  void (*g)(uint8_t*, int, int, int) = (mDim == 5 && h->drawGlyphCyan) ? h->drawGlyphCyan : (mDim == 4 && h->drawGlyphSave) ? h->drawGlyphSave : (mDim == 3 && h->drawGlyphYellow) ? h->drawGlyphYellow : (mDim == 2 && h->drawGlyphDim2) ? h->drawGlyphDim2 : (mDim && h->drawGlyphDim) ? h->drawGlyphDim : h->drawGlyph;
  if (g) g(fb, code, x, y);
}
void mTextRaw(const CtMenuHost* h, uint8_t* fb, const char* s, int x, int y) {
  if (y < mClipTop || y >= mClipBot) return;           // whole row outside the box window -> clip
  for (int mark = 0; *s; s++) {
    if (ctTextIsMark((uint8_t)*s)) { mark = (uint8_t)*s; continue; }   // (a pack's words: marks8.h)
    int c = mCode(*s);
    if (c >= 0) mGlyphSel(h, fb, mark ? CtMarkCode(c, mark) : c, x, y);
    mark = 0; x += 8;
  }
}
const char* mLabel(const CtMenuHost* h, const char* s, char* buf, int cap) {
  return h->words && h->words->label(s, buf, cap) ? buf : s;
}
void mText(const CtMenuHost* h, uint8_t* fb, const char* s, int x, int y) {
  char word[CT_WORD_CELLS];
  mTextRaw(h, fb, mLabel(h, s, word, sizeof word), x, y);
}
// One raw glyph code in mText's palette (mDim), for a ROM string's non-ASCII bytes (an item record's icon).
void mCodeAt(const CtMenuHost* h, uint8_t* fb, int code, int x, int y) {
  if (y < mClipTop || y >= mClipBot) return;
  mGlyphSel(h, fb, code & 0xFF, x, y);
}
// C2/F0D1, the menu string's code 0C [cap, addr16]: the byte in two digits (C2/F114 fmt 11), or two stars (tile 2F)
// once it reaches FF:CF33[cap] (Speed at 16, the rest and the level at 99). kStatCap = the strings' cap per stat, by
// sheet offset - 0x36; the level's cap is 7. menu2_equip_change.md.
const uint8_t kStatCap[7] = { 0, 2, 1, 5, 3, 4, 6 };
void mStatCap(const CtMenuHost* h, uint8_t* fb, int v, int cap, int xRight, int y) {
  int lim = (h->rom && h->romLen > ROM_STAT_CAPS + 8) ? CtRomByte(h->rom, 0x400000L, (long)(ROM_STAT_CAPS + (cap & 7))) : 0x100;
  if (v >= lim) { mCodeAt(h, fb, 0x2F, xRight - 16, y); mCodeAt(h, fb, 0x2F, xRight - 8, y); }   // 2F0FA-2F107
  else mNumR(h, fb, v, xRight, y);
}
// Right-aligned decimal (every number field in the panels is right-aligned).
void mNumR(const CtMenuHost* h, uint8_t* fb, int v, int xRight, int y) {
  if (y < mClipTop || y >= mClipBot) return;           // whole row outside the box window -> clip
  char b[12]; int n = 0;
  if (v < 0) v = 0;
  do { b[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 11);
  for (int i = 0; i < n; i++) {
    int c = mCode(b[i]);
    if (c >= 0) mGlyphSel(h, fb, c, xRight - 8 * (i + 1), y);
  }
}
#define MP_W   96                                    /* 12 tiles */
#define MP_H   48                                    /* 6 tiles */

// ---------------------------------------------------------------- ribbon
// The six-icon command row and its selection marker, at the ROM's OAM: icons in slots 0-5 at X = 80+i*16, Y = 112,
// pal0, size 1, the selected one tile base+0x20; the arrows in slots 6/7, tile 0x22 pal7, X = 81+opt*16, Y = 96
// (vflip) / 128 (menu_phase2.md sec. 3(A)(B)).
#define RIB_X0    80                                  // first icon screen X (16px pitch: 80/96/.../160)
#define RIB_Y    112                                  // icon row screen Y (all six)
#define RIB_PITCH 16
#define RIB_N     6
void mBlitIcon(uint8_t* fb, const uint8_t* rgba, int x0, int y0) {   // 16x16 RGBA, skip alpha 0
  for (int j = 0; j < 16; j++)
    for (int i = 0; i < 16; i++) {
      const uint8_t* p = rgba + ((size_t)j * 16 + i) * 4;
      int dx = x0 + i, dy = y0 + j;
      if (p[3] && dx >= 0 && dx < MW && dy >= 0 && dy < MH)
        memcpy(fb + ((size_t)dy * MW + dx) * 3, p, 3);
    }
}
// The ribbon selection arrow (name-cursor triangle asset $FF/9D70): [w u8][h u8]+RGBA, `vflip` for the upper arrow
// (one tile, two flips, as the OAM: slot 7 vflip=1 above, slot 6 vflip=0 below).
static void mBlitTri(uint8_t* fb, const uint8_t* spr, int x0, int y0, int vflip) {
  if (!spr) return;
  int w = spr[0], hh = spr[1]; const uint8_t* px = spr + 2;
  for (int j = 0; j < hh; j++)
    for (int i = 0; i < w; i++) {
      const uint8_t* p = px + ((size_t)(vflip ? hh - 1 - j : j) * w + i) * 4;
      int dx = x0 + i, dy = y0 + j;
      if (p[3] && dx >= 0 && dx < MW && dy >= 0 && dy < MH)
        memcpy(fb + ((size_t)dy * MW + dx) * 3, p, 3);
    }
}
// Draw the ribbon over the chrome: the box is the BG2 tiles $3A4-$3AC (CtMenuChrome mode 1, redrawn over the
// preview content); this lays the six command icons (the selected one the +0x20 variant) and the two arrows.
void CtMenuDrawRibbon(uint8_t* fb, int menuOpt) {
  if (menuOpt < 0) menuOpt = 0; else if (menuOpt >= RIB_N) menuOpt = RIB_N - 1;
  // The ribbon box, on top of content, from the captured map: the ribbon's builder lays it after the member panels are
  // toned ($FF:BD2E's `02` copies the box, 16 x 6 cells, into (8,12) over the map C2/9E76 or C2/CC4F recoloured), so it
  // keeps its own palette even inside the selected panel's rows.
  CtMenuChrome(&(MenuChromeLook){ 0 }, fb, 0, menuOpt, 1);   // (none of its tiles is a window's)
  // (A) the six command icons (selected = highlight tile base+0x20 = ctMenuIconSel[i]).
  for (int i = 0; i < RIB_N; i++)
    mBlitIcon(fb, (i == menuOpt ? ctMenuIconSel[i] : ctMenuIconBase[i]), RIB_X0 + i * RIB_PITCH, RIB_Y);
  // (B) the two arrows around the selected icon: OBJ tile 0x22 (16x16, menu_arrow.h), both at X = 81 + opt*16; the
  // lower one at Y = 128 as is, the upper one at Y = 96 flipped. The arrow sits in rows 1-12 of its cell, so the tip
  // lands 1 px off the icon.
  {
    int ax = RIB_X0 + 1 + menuOpt * RIB_PITCH;                   // OAM X = 81 + opt*16
    for (int j = 0; j < 16; j++)
      for (int i = 0; i < 16; i++) {
        const uint8_t* pt = ctMenuArrow + ((size_t)j * 16 + i) * 4;         // top arrow (v-flip): read row 15-j
        const uint8_t* pf = ctMenuArrow + ((size_t)(15 - j) * 16 + i) * 4;
        int dx = ax + i;
        if (dx < 0 || dx >= MW) continue;
        if (pf[3]) { int dy = 96 + j; if (dy >= 0 && dy < MH) memcpy(fb + ((size_t)dy * MW + dx) * 3, pf, 3); }  // down arrow @Y96 flipped
        if (pt[3]) { int dy = 128 + j; if (dy >= 0 && dy < MH) memcpy(fb + ((size_t)dy * MW + dx) * 3, pt, 3); } // up arrow @Y128
      }
  }
  (void)mBlitTri;
}
// The one-row slide, shared by every list (C2/EB9B + C2/EB1F; menu2_equip_change.md sec. 11): the list is a layer of
// 16 px slots shown 12 lines each per 12-line band of an HDMA V-scroll table, and each step moves every band $0DAB
// lines, so the rows (the incoming one in its extra slot too) slide as one strip, cut to the list's band lines. The
// rows are drawn at their static places and shown shifted: fb(y) = strip(y + o).
uint8_t mListStrip[MH * MW * 3];
void mListStripClear(void) {                 // (1,2,3) cannot be a PPU colour: (v<<3)|(v>>2) is 0 or >= 8
  for (int i = 0; i < MH * MW; i++) { mListStrip[i * 3] = 1; mListStrip[i * 3 + 1] = 2; mListStrip[i * 3 + 2] = 3; }
}
void mListStripBlit(uint8_t* fb, int y0, int y1, int o) {
  for (int y = y0 < 0 ? 0 : y0; y < y1 && y < MH; y++) {
    int sy = y + o;
    if (sy < 0 || sy >= MH) continue;
    for (int x = 0; x < MW; x++) {
      const uint8_t* s = mListStrip + ((size_t)sy * MW + x) * 3;
      if (s[0] == 1 && s[1] == 2 && s[2] == 3) continue;
      memcpy(fb + ((size_t)y * MW + x) * 3, s, 3);
    }
  }
}
// Alpha-blit an RGBA bitmap flipped vertically (the scrollbar's up arrow = the down-arrow tile V-flipped, ROM attr
// 0x30 vs 0xB0). Same format as mBlitRGBA.
void mBlitRGBAFlipV(uint8_t* fb, const unsigned char* rgba, int w, int hh, int x0, int y0) {
  for (int j = 0; j < hh; j++)
    for (int i = 0; i < w; i++) {
      const unsigned char* p = rgba + ((size_t)(hh - 1 - j) * w + i) * 4;
      int dx = x0 + i, dy = y0 + j;
      if (p[3] && dx >= 0 && dx < MW && dy >= 0 && dy < MH) memcpy(fb + ((size_t)dy * MW + dx) * 3, p, 3);
    }
}

// C2/9093: one member's number as OBJ digits -- the BCD value's positions (C2/F13F), leading zeros skipped, the first
// at the centre + C2:90F8[position], 8 px apart; tile 0x174 + digit, attr 31, in OBJ palette 0's colours 5-7. `palOff`
// = the ROM offset of the caller's four colours: FF/CB9C (a restore, C2/8F55) or FF/CBAC (a Tab, C2/B2A7).
// menu2_tech_effect.md.
void mItemPopDigits(const CtMenuHost* h, uint8_t* fb, int value, int positions, int cx, int y, long palOff) {
  if (!h->rom || h->romLen < ROM_MENU_POPUP_DIGITS + 160 || palOff < 0 || h->romLen < palOff + 8) return;
  int dig[4] = { value % 10, (value / 10) % 10, (value / 100) % 10, (value / 1000) % 10 };
  uint8_t pal[4][3];
  for (int i = 1; i < 4; i++) {
    int c = CtRomByte(h->rom, 0x400000L, (long)(palOff + 2 * i)) | (CtRomByte(h->rom, 0x400000L, (long)(palOff + 1 + 2 * i)) << 8);
    pal[i][0] = (uint8_t)mExp5(c & 31); pal[i][1] = (uint8_t)mExp5((c >> 5) & 31); pal[i][2] = (uint8_t)mExp5((c >> 10) & 31);
  }
  int drawn = 0, x = 0;
  for (int pos = positions; pos >= 0; pos--) {
    int d = dig[pos];
    if (!d && pos && !drawn) continue;
    if (!drawn) x = cx + (int8_t)CtRomByte(h->rom, 0x400000L, (long)(ROM_POPUP_DIGIT_COLUMNS + pos));
    const uint8_t* t = CtRomPtr(h->rom, h->romLen, ROM_MENU_POPUP_DIGITS + 16L * d, 16);
    for (int r = 0; r < 8; r++)
      for (int b = 0; b < 8; b++) {
        int p0 = (t[2 * r] >> (7 - b)) & 1, p1 = (t[2 * r + 1] >> (7 - b)) & 1;
        if (!(p0 | p1)) continue;
        int px = x + b, py = y + r;                         // OAM Y is the port's y (the sprite's first line)
        if (px < 0 || px >= MW || py < 0 || py >= MH) continue;
        memcpy(fb + ((size_t)py * MW + px) * 3, pal[p0 + 2 * p1], 3);
      }
    drawn = 1;
    x += 8;
  }
}

// A titled "not implemented" placeholder for an unexpected sub-screen id.
void CtMenuRenderPlaceholder(const CtMenuHost* h, uint8_t* fb, int screen) {
  static const char* nm[7] = { "", "EQUIP", "ITEM", "TECH", "CONFIG", "FORM", "SAVE" };
  if (!fb) return;
  if (h) CtMenuChrome(&(MenuChromeLook){ .h = h, .windows = &h->windows }, fb, screen, 0, 0);
  if (h && h->drawWin) h->drawWin(fb, MI_HX, MI_HY, MI_HW, MI_HH);
  mText(h, fb, (screen >= 1 && screen <= 6) ? nm[screen] : "?", MI_HX + 12, MI_HY + 8);
  if (h && h->drawWin) h->drawWin(fb, MI_HX, MI_LY, MI_HW, MH - MI_LY - 8);
  mText(h, fb, "Not Implemented", MI_HX + 40, MI_LY + 60);
}

// One character panel (name / LV / HP cur|max / MP cur|max) at (x,y) from a CtMenuPanel. Shared by the party column
// (the member select) and the status detail header, so they draw the same geometry.
// `textInset` = px from the panel x to the text column (8 on the main screen; 24 on Tech, where the standing sprite
// takes the panel's left 16 px). `dim` = draw the panel dim (non-focused member).
void mCharPanel(const CtMenuHost* h, uint8_t* fb, int x, int y, const CtMenuPanel* p, int textInset, int dim) {
  int x0 = x + textInset;
  // C2/A1EF (every panel builder: C2/A216, C2/AFED's B002, the Tech screen's BA32 / BEEF): `$0D5D` = 4 when
  // `$0D38[char]` (C2/813C: the effective max / 10) >= the current HP; string 06 prints the current HP in that
  // palette (BG1 palette 1, red; palette 5 when C2/9E76 dims the panel).
  const int lowHp = p->hpLow >= p->hp;
  mDim = dim;                                        // route mText/mNumR through the dim/bright glyph
  mTextRaw(h, fb, p->name, x0, y + 16);              // row +16 (BG1 tile row 3): name ...... LV n
  mText(h, fb, "LV", x0 + 48, y + 16);
  mStatCap(h, fb, p->lv, 7, x0 + 80, y + 16);        // string 01: `LV` + code 0C cap 7
  // The numeric fields are tile-aligned: the current value right-aligned to x0+48, the "/" at x0+48 and the maximum
  // right-aligned to x0+80.
  mText(h, fb, "HP", x0, y + 24);                    // row +24: HP cur / max
  if (lowHp) mDim = dim ? 7 : 6;                     // string 06: `PAL $0D5D` before the current HP ..
  mNumR(h, fb, p->hp, x0 + 48, y + 24);
  mDim = dim;                                        //   .. `PAL $0051` after it
  mText(h, fb, "/", x0 + 48, y + 24);
  if (p->hpMaxDim) mDim = p->hpMaxDim;                // (the Equip preview's $0D57)
  mNumR(h, fb, p->hpMax, x0 + 80, y + 24);
  mDim = dim;
  mText(h, fb, "MP", x0, y + 32);                    // row +32: MP cur / max
  mNumR(h, fb, p->mp, x0 + 48, y + 32);
  mText(h, fb, "/", x0 + 48, y + 32);
  mNumR(h, fb, p->mpMax, x0 + 80, y + 32);
  mDim = 0;
}

// Alpha-blit a [w x hh] RGBA8888 (bytes R,G,B,A; A==0 = transparent) bitmap at (x0,y0).
void mBlitRGBA(uint8_t* fb, const unsigned char* rgba, int w, int hh, int x0, int y0) {
  for (int j = 0; j < hh; j++)
    for (int i = 0; i < w; i++) {
      const unsigned char* p = rgba + ((size_t)j * w + i) * 4;
      int dx = x0 + i, dy = y0 + j;
      if (p[3] && dx >= 0 && dx < MW && dy >= 0 && dy < MH)
        memcpy(fb + ((size_t)dy * MW + dx) * 3, p, 3);
    }
}
// ---- The party-panel standing sprite (disasm/notes/menu2_party_sprites.md) ----
// The character's own field sprite (CT_ASSET_SPRITE[charId]; standing frame = CT_ASSET_SPRITEANIM[charId] byte 3),
// composed by the host into h->partySpr[charId] and anchored by its opaque box to a centre x and a feet y per screen
// (the assembler C2/F657 is not ported). A locked or empty panel's sprite is dim: its palette halved in 5-bit.
// The placement, shared by the blitter and by the probe that grades it: the opaque box, then the blob's top-left such
// that the box is centred on `cx` and its bottom row is feetY-1.
static int mSprPlace(const uint8_t* blob, int cx, int feetY, int* ox, int* oy,
                     int* ix0o, int* ix1o, int* iy0o, int* iy1o) {
  if (!blob) return 0;
  int w = blob[0], hh = blob[1];
  const uint8_t* px = blob + 2;
  int ix0 = w, ix1 = -1, iy0 = hh, iy1 = -1;
  for (int j = 0; j < hh; j++)
    for (int i = 0; i < w; i++)
      if (px[((size_t)j * w + i) * 4 + 3]) {
        if (i < ix0) ix0 = i; if (i > ix1) ix1 = i;
        if (j < iy0) iy0 = j; if (j > iy1) iy1 = j;
      }
  if (ix1 < ix0) return 0;
  if (ox) *ox = cx - (ix0 + ix1 + 1) / 2;      // X = the sprite centre
  if (oy) *oy = feetY - 1 - iy1;               // Y = the feet line, one row below the last ink row
  if (ix0o) *ix0o = ix0; if (ix1o) *ix1o = ix1;
  if (iy0o) *iy0o = iy0; if (iy1o) *iy1o = iy1;
  return 1;
}
// The rows a party sprite is plotted on (NULL: every row): the Tech screen's lines without OBJ, menu_tech_pic.c.
const uint8_t* mSprRowsOn;
static void mBlitSprAnchored(uint8_t* fb, const uint8_t* blob, int cx, int feetY, int dim, const uint16_t* weapon) {
  int w, hh, x0, y0;
  if (!mSprPlace(blob, cx, feetY, &x0, &y0, NULL, NULL, NULL, NULL)) return;
  w = blob[0]; hh = blob[1];
  const uint8_t* px = blob + 2;
  for (int j = 0; j < hh; j++)
    for (int i = 0; i < w; i++) {
      const uint8_t* s = px + ((size_t)j * w + i) * 4;
      if (!s[3]) continue;
      int dx = x0 + i, dy = y0 + j;
      if (dx < 0 || dx >= MW || dy < 0 || dy >= MH) continue;
      if (mSprRowsOn && !mSprRowsOn[dy]) continue;                // (a line whose TM has no OBJ: menu_tech_pic.c)
      uint8_t* d = fb + ((size_t)dy * MW + dx) * 3;
      int idx = s[3] & 0x0F;
      if (weapon && idx >= 13) {                                  // C2/F5ED's weapon colours (never dimmed)
        uint16_t c = weapon[idx - 13];
        int r = c & 31, g = (c >> 5) & 31, bl = (c >> 10) & 31;
        d[0] = (uint8_t)((r << 3) | (r >> 2)); d[1] = (uint8_t)((g << 3) | (g >> 2)); d[2] = (uint8_t)((bl << 3) | (bl >> 2));
      } else if (dim && idx <= 12)                                 // FF/F628 halves colours 1-12 only
        for (int k = 0; k < 3; k++) { int v = (s[k] >> 3) >> 1; d[k] = (uint8_t)((v << 3) | (v >> 2)); }
      else { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; }
    }
}
// The screen box a party sprite lands in, computed as mBlitSprAnchored places it, so a probe grades the frame choice,
// the crop and the anchor together. It reports the standing frame's box on purpose: every animated pose is placed as
// an offset from it (mBlitPartySprPose), and a probe that followed the live pose would depend on the animation phase.
int CtMenuSprBox(const CtMenuHost* h, int charId, int cx, int feetY, int* bx0, int* bx1, int* by0, int* by1) {
  const uint8_t* blob = (h && charId >= 0 && charId < 7) ? h->partySpr[charId] : NULL;
  int x0, y0, ix0, ix1, iy0, iy1;
  if (!mSprPlace(blob, cx, feetY, &x0, &y0, &ix0, &ix1, &iy0, &iy1)) return 0;
  if (bx0) *bx0 = x0 + ix0; if (bx1) *bx1 = x0 + ix1;
  if (by0) *by0 = y0 + iy0; if (by1) *by1 = y0 + iy1;
  return 1;
}

static const uint8_t* mPartyBlob(const CtMenuHost* h, int charId) {
  return (charId >= 0 && charId < 7) ? h->partySpr[charId] : NULL;
}
// Draw a party sprite at its current animation pose: the standing frame's anchor (mSprPlace: ink centre at cx, bottom
// at feetY-1) plus the difference of the two crops' ink centres and bottoms, as the ROM anchors the OBJ block and lets
// the art move inside it. With no animator hook, or at the standing frame, the plain anchored blit.
// `pose` = the assembly frame the fill read (-1 = the animator's now): the animator's, or that of a block the ROM drives by
// hand, like the Tech caster's block 7 while `$19D1` = 90 holds `$19E1`'s frame (C2/B4E6).
void mBlitPartySprPose(const CtMenuHost* h, uint8_t* fb, int charId, int pose, int cx, int feetY, int dim,
                       const uint16_t* weapon) {
  const uint8_t* blob = mPartyBlob(h, charId);
  int dx = 0, dy = 0;
  if (h->partySprFrame && charId >= 0 && charId < 7) {
    int n = 0; const uint8_t* fr = msprFrames(h, charId, 0, &n);      // anim 0 = standing
    int stand = (fr && n > 0) ? fr[MSPR_D] : -1;
    if (pose < 0) pose = CtMenuSprShown(charId);                    // the pose on screen
    if (stand >= 0 && pose != stand) {
      int fx = 0, fy = 0, sx = 0, sy = 0;
      const uint8_t* pb = h->partySprFrame(charId, pose, &fx, &fy);
      const uint8_t* sb = h->partySprFrame(charId, stand, &sx, &sy);
      if (pb && sb) {
        dx = (fx + pb[0] / 2) - (sx + sb[0] / 2);
        dy = (fy + pb[1])     - (sy + sb[1]);
        blob = pb;
      }
    }
  }
  mBlitSprAnchored(fb, blob, cx + dx, feetY + dy, dim, weapon);
}
// Draw one glyph by its raw CT font index. Two cells on this screen do not use the code the ASCII mapping would pick:
// the clock's separator is tile 0x2D (not ':' = 0xE3) and the Save line's hash is 0xEE (not '#' = 0xF3), as in the
// BG1 tilemap `0B3 0A8 0AC 0A4 000 0D4 0DC 02D 0D8 0D7` and `0B2 0BA 0CF 0BE 0EF 0EE 0EF ...`.
void mGlyph(const CtMenuHost* h, uint8_t* fb, int code, int x, int y) {
  if (h->drawGlyph) h->drawGlyph(fb, code, x, y);
}
