// menu.c -- the menu program (bank C2): the X-button menu and its sub-screens, the save and load screens, the
// shop and the exchange (menu.h; disasm/notes/menu_entry.md and the menu2_*.md dossiers).
//
// The menu's data layer reads and writes the ROM's own RAM; the pictures are composed from captured chrome and the
// host's font and sprite hooks.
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
                               //   string tables it shows (chapter title, era name)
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
static const uint8_t* mEquipIcon(int itemId) {
  int t = mnuRom((long)CTROMCC_BASE + (long)itemId * 11);   // 11-byte stride; byte 0 = icon tile id
  return (t >= 0x20 && t <= 0x29) ? gen_opt0_icon_tiles[t - 0x20] : NULL;
}

#define MW 256
#define MH 224

// Alpha-blit an [w x hh] RGBA8888 bitmap (defined with the party sprites).
void mBlitRGBA(uint8_t* fb, const unsigned char* rgba, int w, int hh, int x0, int y0);

// ---- BG2 chrome (menu_chrome.h) ----
// The mode-1 BG2 layer captured from the oracle (tiles 0x300-0x3EF, CGRAM palettes, the per-screen tilemaps). mode: 0 =
// marble + panels without the ribbon-box tiles, 1 = only the ribbon box, 2 = everything. The char-select context (the
// party $2980 and the selected char) tones the party boxes (C2/9E76, mChromeApplyCharSel); (NULL, -1) = none.
static const uint8_t* g_charSelMem = NULL;
static int g_charSelChar = -1;
void CtMenuSetCharSel(const uint8_t* mem, int selChar) { g_charSelMem = mem; g_charSelChar = selChar; }
// The member window (the Equip screen, C2/A051 / C2/A1B2): its three panels are C2/816A's roster list from the scroll
// $0413 on -- $0D5F[$0413 + row] the charId, $0D68[..] its $2980 slot -- over the list's length $85 (FF/F813: the
// active party, or the whole roster from storyline 49). -1 = the three active slots in order (the screens whose own
// window is not ported: the Tech screen's $041A).
static int mPanelScroll = -1;
void CtMenuSetPanelWindow(int scroll) { mPanelScroll = scroll; }
static int mPanelRowSlot(const uint8_t* mem, int row) {
  if (mPanelScroll < 0) return row;
  int i = mPanelScroll + row;
  if (!mem || i < 0 || i >= mem[0x0085] || i >= 9 || mem[0x0D5F + i] == 0xFF) return -1;
  return mem[0x0D68 + i];
}
static int mRowChar(const uint8_t* mem, int row, int fallback) {
  int sl = mPanelRowSlot(mem, row);
  return (mem && sl >= 0 && sl < 9) ? (mem[0x2980 + sl] & 7) : fallback;
}
// The member panel the cursor is on ($0412): the window row holding the selected character (with no window, the first
// of $2980..$2982).
static int mCharSelSlot(void) {
  if (!g_charSelMem) return -1;
  for (int k = 0; k < 3; k++) {
    int sl = mPanelRowSlot(g_charSelMem, k);
    if (sl < 0 || sl > 8) continue;
    int e = g_charSelMem[0x2980 + sl];
    if (!(e & 0x80) && (e & 7) == g_charSelChar) return k;
  }
  return -1;
}
// C2/9E76, the member column's selection: for panels k = 0..2, C2/EC93 over six rows from 2 + 6k and twelve columns
// from 2, on BG1 ($2E84 + 0x180k) and BG2 (+$1000): attr = (attr & 0F) | (k == $0412 ? 00 : 10). The cursor's panel
// keeps its palette, the others take palette | 4 (the dim CGRAM rows); the box's right frame column (14) is outside
// the twelve and stays.
static const uint16_t* mChromeApplyCharSel(const uint16_t* tm, uint16_t* scratch, int selSlot) {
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
static int mExp5(int c5) { if (c5 < 0) c5 = 0; if (c5 > 31) c5 = 31; return (c5 << 3) | (c5 >> 2); }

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
// C2/CC4F's per-panel dim (2CC78 `LDA $0F02,X / AND #00C0`: locked 0x40 or empty 0x80): C2/ECC2 rewrites only the
// attribute byte, the palette nibble, of panel r's tile rows 2 + 6r .. 7 + 6r, columns 8..23. The live array decides,
// not the capture; only the Form views run it (C2/CA3F). menu2_form_screen.md.
static const uint8_t* g_formPanelDim = 0;   /* C2/CD2B's $7E:0F02 array, or NULL = leave the map alone */
void CtMenuSetFormPanelDim(const uint8_t* panel9) { g_formPanelDim = panel9; }
// Rewrite the three panel blocks' palette from the live entries. Returns `tm` unchanged when there is nothing to do.
static const uint16_t* mChromeApplyPanelDim(const uint16_t* tm, uint16_t* scratch) {
  if (!g_formPanelDim) return tm;
  memcpy(scratch, tm, sizeof(uint16_t) * CT_MENU_CHROME_TMW * CT_MENU_CHROME_TMH);
  for (int r = 0; r < 3; r++) {
    int dim = (g_formPanelDim[r] & 0xC0) != 0;                 // 2CC7B AND #00C0
    for (int ty = 2 + 6 * r; ty < 8 + 6 * r && ty < CT_MENU_CHROME_TMH; ty++)
      for (int tx = 8; tx <= 23; tx++) {
        uint16_t* e = &scratch[ty * CT_MENU_CHROME_TMW + tx];
        int t = *e & 0x3FF;
        // Only the window's own tiles: the ribbon box (0x3A4-0x3AC) and the marble are laid over this map afterwards
        // and keep their palettes (C2/ECC2 writes the attribute blindly; the ROM restores the box on top).
        if (!((t >= 0x3DC && t <= 0x3EF) || (t >= 0x300 && t <= 0x313))) continue;
        *e = (uint16_t)((*e & ~0x1C00) | (dim ? (4 << 10) : 0));
      }
  }
  return scratch;
}
// The ribbon's colour window 2 (C2/9B92, the table at FF/BAAA): colour math is off inside the command box, x 64..191 on
// lines 96..143. A screen whose build leaves $0D13 alone (Config) keeps that channel for its build frame.
// menu2_config_toggles.md.
static int mRibbonW2On;
static int16_t mRibbonW2[MH][2];
void CtMenuChromeRibbonWindow(const CtMenuHost* h, int on) {
  mRibbonW2On = 0;
  if (!on || !h || !h->rom || h->romLen < 0x3FBAAAL + 64) return;
  for (int y = 0; y < MH; y++) { mRibbonW2[y][0] = 1; mRibbonW2[y][1] = 0; }
  long a = 0x3FBAAAL; int line = 0;
  for (int g = 0; g < 16 && CtRomByte(h->rom, 0x400000L, (long)(a)); g++, a += 5) {
    int n = CtRomByte(h->rom, 0x400000L, (long)(a)) & 0x7F, l = CtRomByte(h->rom, 0x400000L, (long)(a + 3)), r = CtRomByte(h->rom, 0x400000L, (long)(a + 4));
    for (int k = 0; k < n && line < MH; k++, line++) { mRibbonW2[line][0] = (int16_t)l; mRibbonW2[line][1] = (int16_t)r; }
  }
  mRibbonW2On = 1;
}
// The window colour ($0D8C = $2991 & 7, C2/983F -> C2/C511): tiles 0x3DC-0x3EF from FF/(9E10 + v * 0x280) with
// C2/962E's plane 3, and C2/ED08's FF/(B210 + v * 16) on CGRAM row 0's colours 8-15. The dim row 4 is C2/A0E7's halves,
// of the colour of the last A0E7 (`dimV`, tracked by the caller). menu2_config_toggles.md.
static int mWinLoaded, mWinColour = -1, mWinDim = -1;   // tiles 0x3DC-0x3EF + row 0's colours 8-15 = the ROM's colour
static uint8_t mWinTile[20][64], mWinRow[8][3], mWinDimRow[8][3];
void CtMenuWindowColourLoad(const CtMenuHost* h, int v, int dimV) {
  v &= 7;
  if (!h || !h->rom || h->romLen < 0x3FB210L + 0x80) { mWinLoaded = 0; mWinColour = mWinDim = -1; return; }
  if (dimV >= 0 && (dimV & 7) != mWinDim) {                                  // C2/A0E7 over FF/B210's words
    const uint8_t* c = CtRomPtr(h->rom, h->romLen, 0x3FB210L + (long)(dimV & 7) * 16, 16);
    for (int i = 0; i < 8; i++) {
      int w = ((c[2 * i] | (c[2 * i + 1] << 8)) >> 1) & 0x3DEF;
      mWinDimRow[i][0] = (uint8_t)mExp5(w & 31); mWinDimRow[i][1] = (uint8_t)mExp5((w >> 5) & 31);
      mWinDimRow[i][2] = (uint8_t)mExp5((w >> 10) & 31);
    }
  }
  mWinDim = dimV < 0 ? -1 : (dimV & 7);
  if (mWinLoaded && v == mWinColour) return;
  const uint8_t* t = CtRomPtr(h->rom, h->romLen, 0x3F9E10L + (long)v * 0x280, 0x280);
  for (int k = 0; k < 20; k++)
    for (int y = 0; y < 8; y++) {
      int p0 = t[k * 32 + 2 * y], p1 = t[k * 32 + 2 * y + 1], p2 = t[k * 32 + 16 + 2 * y];
      int p3 = p0 | p1 | p2;                                                // C2/962E
      for (int x = 0; x < 8; x++) {
        int b = 7 - x;
        mWinTile[k][y * 8 + x] = (uint8_t)(((p0 >> b) & 1) | (((p1 >> b) & 1) << 1) | (((p2 >> b) & 1) << 2)
                                           | (((p3 >> b) & 1) << 3));
      }
    }
  const uint8_t* c = CtRomPtr(h->rom, h->romLen, 0x3FB210L + (long)v * 16, 16);                     // C2/ED08
  for (int i = 0; i < 8; i++) {
    int w = c[2 * i] | (c[2 * i + 1] << 8);
    mWinRow[i][0] = (uint8_t)mExp5(w & 31); mWinRow[i][1] = (uint8_t)mExp5((w >> 5) & 31);
    mWinRow[i][2] = (uint8_t)mExp5((w >> 10) & 31);
  }
  mWinLoaded = 1; mWinColour = v;
}
// A chrome tile's pixels / a menu CGRAM colour, through the loaded window colour.
static const uint8_t* mChromeGlyph(int ti) {
  int w = ti - (0x3DC - CT_MENU_CHROME_TILE0);
  return (mWinLoaded && w >= 0 && w < 20) ? mWinTile[w] : ctMenuChromeTile[ti];
}
// The Save slots in their own colours: C2/D266 reads each valid save's $2991 into $0D79,Y and C2/D329 draws the slot
// with it -- tiles 0x300 + 20 v (C2/9724's eight sets) and FF/B210 + v * 16 on row (slot + 1)'s colours 8-15 (C2/ED08).
// An empty slot keeps 0. menu2_save_rest.md.
static int mSlotColour[3];
static uint8_t mSlotTile[8][20][64], mSlotRow[8][8][3];
static int mSlotSetOk[8];
static void mSlotSetLoad(const CtMenuHost* h, int v) {
  if (v <= 0 || v > 7 || mSlotSetOk[v] || !h || !h->rom || h->romLen < 0x3FB210L + 0x80) return;
  const uint8_t* t = CtRomPtr(h->rom, h->romLen, 0x3F9E10L + (long)v * 0x280, 0x280);
  for (int k = 0; k < 20; k++)
    for (int y = 0; y < 8; y++) {
      int p0 = t[k * 32 + 2 * y], p1 = t[k * 32 + 2 * y + 1], p2 = t[k * 32 + 16 + 2 * y], p3 = p0 | p1 | p2;
      for (int x = 0; x < 8; x++) {
        int b = 7 - x;
        mSlotTile[v][k][y * 8 + x] = (uint8_t)(((p0 >> b) & 1) | (((p1 >> b) & 1) << 1) | (((p2 >> b) & 1) << 2)
                                               | (((p3 >> b) & 1) << 3));
      }
    }
  const uint8_t* c = CtRomPtr(h->rom, h->romLen, 0x3FB210L + (long)v * 16, 16);
  for (int i = 0; i < 8; i++) {
    int w = c[2 * i] | (c[2 * i + 1] << 8);
    mSlotRow[v][i][0] = (uint8_t)mExp5(w & 31); mSlotRow[v][i][1] = (uint8_t)mExp5((w >> 5) & 31);
    mSlotRow[v][i][2] = (uint8_t)mExp5((w >> 10) & 31);
  }
  mSlotSetOk[v] = 1;
}
void CtMenuSaveSlotColours(const CtMenuHost* h, const int* colour3) {
  for (int i = 0; i < 3; i++) {
    int v = 0;
    if (colour3) v = colour3[i] & 7;
    else if (h && h->sram && CtMenuSaveSlotValid(h->sram, h->sramLen, i)) v = h->sram[CtMenuSaveSlotBase(i) + 0x0591] & 7;
    mSlotColour[i] = v;
    mSlotSetLoad(h, v);
  }
}
const uint8_t* mSlotGlyph(const uint8_t (*pal)[16][3], int ti, int pl) {
  int k = ti - (0x300 - CT_MENU_CHROME_TILE0);
  if ((pal != ctMenuChromeSavePal && pal != ctMenuChromeLoaderPal) || k < 0 || k >= 20 || pl < 1 || pl > 3) return NULL;
  int v = mSlotColour[pl - 1];
  return (v > 0 && mSlotSetOk[v]) ? mSlotTile[v][k] : NULL;
}
const uint8_t* mChromeInk(const uint8_t (*pal)[16][3], int pl, int v) {
  if (v >= 8 && (pal == ctMenuChromeSavePal || pal == ctMenuChromeLoaderPal) && pl >= 1 && pl <= 3) {   // a slot's
                                                                            //   own colour (C2/ED08; the boot Load screen too)
    int c = mSlotColour[pl - 1];
    if (c > 0 && mSlotSetOk[c]) return mSlotRow[c][v - 8];
  }
  if (v >= 8 && (pal == ctMenuChromePal || pal == ctMenuChromeSavePal)) {
    if (mWinLoaded && pl == 0) return mWinRow[v - 8];
    if (mWinDim >= 0 && pl == 4) return mWinDimRow[v - 8];
  }
  return pal[pl][v];
}
// The windowed half colour math (`math=07 half=1` inside W1 = 16..239): on a line of this band the PPU adds the fixed
// colour to the layer's colour, clamps at 0, halves, and only then caps at 31 -- one ALU pass, so a white border (31)
// + 8 reads 19, not the 15 that halving the capped sum gives. The boot Load screen's scroll chrome and the X menu's
// Save list use it.
static uint8_t mHalfBand[MH];
static uint8_t* mChromeZero;   // when set, mChromeTMPal2L marks the pixels its tiles leave at colour 0 (the layers below show)
static void mChromeTMPal2L(uint8_t* fb, const uint16_t* tm, int mode, const uint8_t (*pal)[16][3],
                           const int8_t* d5, int csTone) {
  // d5 = the per-line 5-bit COLDATA delta mWinGrad() generated for this screen's window list.
  // csTone is unused (the member boxes' tone comes from C2/9E76's palette rows).
  (void)csTone;
  if (!d5) d5 = mWinGrad(0);
  for (int ty = 0; ty < CT_MENU_CHROME_TMH; ty++)
    for (int tx = 0; tx < CT_MENU_CHROME_TMW; tx++) {
      uint16_t e = tm[ty * CT_MENU_CHROME_TMW + tx];
      int tile = e & 0x3FF, pl = (e >> 10) & 7;
      int isBox = (tile >= 0x3A4 && tile <= 0x3AC);    // the 9 ribbon-box pieces
      if (mode == 0 && isBox) continue;
      if (mode == 1 && !isBox) continue;
      int ti = tile - CT_MENU_CHROME_TILE0;
      if (ti < 0 || ti >= CT_MENU_CHROME_NTILE) continue;
      const uint8_t* g = mSlotGlyph(pal, ti, pl);
      if (!g) g = mChromeGlyph(ti);
      // The whole dark window -- the frame bevel (0x3DC-0x3E7), the panel fill (0x3E8-0x3EF) and the Save buttons
      // (0x300-0x313) -- takes the colour-math ramp (mWinGrad); the marble and the ribbon box stay flat (the ROM
      // keeps them outside the colour window, HDMA ch1 -> $2126).
      int isWin  = (tile >= 0x3DC && tile <= 0x3EF) || (tile >= 0x300 && tile <= 0x313);
      for (int yy = 0; yy < 8; yy++)
        for (int xx = 0; xx < 8; xx++) {
          int v = g[yy * 8 + xx], px = tx * 8 + xx, py = ty * 8 + yy;
          if (px < MW && py < MH) {                    // index 0 = backdrop black (opaque background)
            if (mChromeZero) mChromeZero[py * MW + px] = (uint8_t)(v == 0);
            const uint8_t* C = mChromeInk(pal, pl, v);
            int r = C[0], gg = C[1], b = C[2];
            if (isWin && !(mRibbonW2On && px >= mRibbonW2[py][0] && px <= mRibbonW2[py][1])) {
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
void mChromeTMPal2(uint8_t* fb, const uint16_t* tm, int mode, const uint8_t (*pal)[16][3], const int8_t* d5) {
  mChromeTMPal2L(fb, tm, mode, pal, d5, 0);
}
static void mChromeTMPal(uint8_t* fb, const uint16_t* tm, int mode, const uint8_t (*pal)[16][3]) { mChromeTMPal2(fb, tm, mode, pal, NULL); }
// Draw the chrome for a menu screen. screen 0 = the ribbon (opt picks the per-option layout); 1..6 = the entered
// sub-screen; mode as in mChromeTMPal. The Save screen (opt 5) uses ctMenuChromeSavePal, the grey-marble palettes of
// its slot buttons (pal1/2/3). The char-select boxes are toned by C2/9E76's palette rows (mChromeApplyCharSel).
void CtMenuChrome(uint8_t* fb, int screen, int opt, int mode) {
  if (!fb) return;
  if (opt < 0) opt = 0; else if (opt > 5) opt = 5;
  int si = screen - 1; if (si < 0) si = 0; else if (si > 5) si = 5;
  const uint16_t* tm = (screen == 0) ? ctMenuChromeRibbonTM[opt] : ctMenuChromeEnteredTM[si];
  const uint8_t (*pal)[16][3] = (opt == 5) ? ctMenuChromeSavePal : ctMenuChromePal;
  // The window list: the ROM sets $7E:9D99 from the ribbon hover and does not rewrite it on entry, so an entered
  // screen N uses option N-1's list.
  int li = (screen > 0) ? (screen - 1) : opt;
  // The char select (entered screen 1 and its ribbon opt-0 preview) tones its party-column boxes by selection; both
  // views use the same list.
  int charSel = (screen == 1) || (screen == 0 && opt == 0);
  // The Form views re-apply C2/CC4F over the captured map (mChromeApplyPanelDim); the member select and its ribbon
  // preview re-apply C2/9E76 (mChromeApplyCharSel); every other map passes through.
  { static uint16_t scratch[CT_MENU_CHROME_TMW * CT_MENU_CHROME_TMH];
    const uint16_t* use = ((screen == 5) || (screen == 0 && opt == 4)) ? mChromeApplyPanelDim(tm, scratch)
                        : (charSel && g_charSelMem) ? mChromeApplyCharSel(tm, scratch, mCharSelSlot()) : tm;
    // The ribbon's builder lays its command box after the member panels are toned: $FF:BD2E's `02` copies the box
    // (16 x 6 cells) into (8,12) over the map C2/9E76 recoloured, so the box keeps its own palette even inside the
    // selected panel's rows (where C2/9E76 clears palette bit 2).
    if (screen == 0 && use == scratch)
      for (int r = 12; r < 18; r++)
        for (int c = 8; c < 24; c++) scratch[r * CT_MENU_CHROME_TMW + c] = tm[r * CT_MENU_CHROME_TMW + c];
    mChromeTMPal2L(fb, use, mode, pal, mWinGrad(li), 0); }
}

// The entered Equip/Status detail chrome: after A on a character the left column becomes three boxes -- [char stat]
// [slot type "Weapon"] [item list] -- plus one tall right box (portrait, gear, stats). A different BG2 tilemap from
// the char select's (ctMenuChromeEnteredTM[0]), captured at word 0x6000 (_gen_menuchrome_equip.py). Mode 0.
void CtMenuChromeEquip(uint8_t* fb) {
  if (!fb) return;
  mChromeTMPal(fb, ctMenuChromeEquipTM, 0, ctMenuChromePal);
}
// The candidate-list chrome (substate 3, C2/9CA5): C2/A41A's block copies $FF:BEA4 and $FF:BEEC raise the item-list box
// 4 tile rows and bring the description bar from the backup; captured at word 0x6000 (_gen_menuchrome_equiplist.py).
// The gear panel's window ends at line 207: tile rows 26-27 (y >= 208) are the marble desktop. menu2_equip_change.md.
#define CT_MENU_EQUIP_MARBLE_Y  (26 * 8)   /* top of the bottom marble strip */
// One band of a captured chrome tilemap (`tm`: tile rows rowLo..rowHi, columns colLo..colHi) drawn shifted down by
// yShift and clipped to screen rows [clipTop, clipBot), the window tiles taking the ramp of the destination line.
// `csDim` >= 0 re-tones rows 2-7 (a member box) by C2/9E76's palette | 4; -1 keeps the map's own palettes.
static const int8_t* mChromeRowsGrad;   // the window ramp mChromeRowsTM paints with (0 = option 0's list)
static void mChromeRowsTM(uint8_t* fb, const uint16_t* tm, int rowLo, int rowHi, int colLo, int colHi, int yShift,
                          int csDim, int clipTop, int clipBot);
// The settled candidate list's window ramp. Through the climb the colour-math bands are option 0's list (flat 16, one
// 192-line ramp in 12-line steps); once the list is open the ramp stops at line 176 and the description bar gets its
// own, lines 177-208 in 2-line steps 8 .. -7 (C2/86DD over a 32-line ramp; C2/A41A re-points the band table after the
// loop: $9694 = $969A, $9696 = $9300, $9698 = $0025). In this port's numbering (HDMA line - 1) that is y 176..207.
static const int8_t* mWinGradEquipList(void) {
  static int8_t g[MH]; static int built;
  if (!built) {
    const int8_t* base = mWinGrad(0);
    for (int y = 0; y < MH; y++) g[y] = base[y];
    for (int y = 176; y < 208 && y < MH; y++) g[y] = (int8_t)(8 - (y - 176) / 2);
    built = 1;
  }
  return g;
}
static void mChromeRowsTM(uint8_t* fb, const uint16_t* tm, int rowLo, int rowHi, int colLo, int colHi, int yShift,
                          int csDim, int clipTop, int clipBot) {
  for (int ty = rowLo; ty <= rowHi; ty++)
    for (int tx = colLo; tx <= colHi; tx++) {
      uint16_t e = tm[ty * CT_MENU_CHROME_TMW + tx];
      int tile = e & 0x3FF, pl = (e >> 10) & 7, ti = tile - CT_MENU_CHROME_TILE0;
      if (ti < 0 || ti >= CT_MENU_CHROME_NTILE) continue;
      const uint8_t* g = mChromeGlyph(ti);
      int isWin = (tile >= 0x3DC && tile <= 0x3EF) || (tile >= 0x300 && tile <= 0x313);
      if (isWin && csDim >= 0 && ty >= 2 && ty < 8 && tx < 14)       // a member box: C2/9E76's palette | 4 when dim
        pl = (pl & 3) | (csDim ? 4 : 0);
      for (int yy = 0; yy < 8; yy++)
        for (int xx = 0; xx < 8; xx++) {
          int v = g[yy * 8 + xx], px = tx * 8 + xx, py = ty * 8 + yy + yShift;
          if (px >= MW || py < clipTop || py >= clipBot) continue;   // clip to the box window
          const uint8_t* C = mChromeInk(ctMenuChromePal, pl, v);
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

// ---------------------------------------------------------------- data layer
int CtMenuPanelData(const uint8_t* mem, int slot, CtMenuPanel* out) {
  if (!mem || slot < 0 || slot > 8) return 0;
  int id = mem[0x2980 + slot];                       // $7E2980-82 active party, $2983-88 the reserve
  if (id & 0x80) return 0;                           // bit7 = empty slot
  const uint8_t* sh = mem + 0x2600 + (size_t)(id & 7) * 0x50;   // the char sheet
  out->charId = id & 7;
  out->hp    = sh[3] | (sh[4] << 8);                 // +3 curHP
  out->hpMax = sh[0x3F] | (sh[0x40] << 8);           // +0x3F: the effective max (string 06 prints $9ACF; +5 is
                                                     //   the base -- a Silver/Gold Earring's +25/50% is only here)
  out->mp    = sh[7] | (sh[8] << 8);                 // +7 curMP
  out->mpMax = sh[9] | (sh[10] << 8);                // +9 maxMP
  out->lv    = sh[0x12];                             // +0x12 level
  out->name  = CtGetName(out->charId);
  return 1;
}

// (The play clock, C2/85AE, is player.c's CtMenuClockTick: the third routine of the pad latch C2/84D2.)

// -------------------------------------------------------------- text helpers
// ASCII -> CT charset code (the menu font is indexed by CT code; the name-entry grid's mapping: 'A' = 0xA0,
// 'a' = 0xBA, '0' = 0xD4, ':' = 0xE3, '/' = 0xE0).
static int mCode(char a) {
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
static int mItemNoRows = 0;  // C2/AD91-AD98: LDA $0D7E / BNE -> the ribbon's Item builder (C2/AD50) skips the row builder
                             //   C2/AE43 while the bag is confiscated; the back-to-ribbon exit C2/ADC3 only restores the bag
                             //   (C2/9121), so the rows stay as C2/ADD0's emptied list left them (leg 125, the Blackbird)
static int mNavHandOk = 1;   // C2/E954's $0D9B gate for the Item screen's nav hand (CtMenuSetNavHandShown, below)
// ---- C2/A5C3 / C2/A5E7: the candidate list's live preview (menu2_equip_change.md sec. 2.16) ----
// The candidate's id is patched into the sheet copy's gear byte ($9A90 + $0D26), the copy recomputed (C2/916E) and each
// row of C2/A642 compared with the current value: $0D4D+row = 00 unchanged / 08 higher (BG palette 2) / 1C lower
// (palette 7).
static int mEqPrevOn = 0;
static uint8_t mEqPrevNew[11], mEqPrevOld[11];   // CtMenuRecalcDerived's 11 bytes: +36..+3C, +3D, +3E, +3F/+40
static void mEqPrevSet(const CtMenuHost* h, int charId, int gearSlot, int candId) {
  static const uint8_t kSheetOff[4] = { 0x29, 0x27, 0x28, 0x2A };   // C2/A4AB by slot: weapon helm armor accessory
  const uint8_t* sh = h->mem + 0x2600 + (size_t)(charId & 7) * 0x50;
  uint8_t tmp[0x50];
  for (int i = 0; i < 0x50; i++) tmp[i] = sh[i];
  for (int i = 0; i < 11; i++) mEqPrevOld[i] = sh[0x36 + i];       // the committed values (C2/A600 LDA $9A90,X)
  tmp[kSheetOff[gearSlot & 3]] = (uint8_t)candId;                   // C2/A5D6 STA $9A90,X
  CtMenuRecalcDerived(tmp, mEqPrevNew);                             // C2/A5EA JSR C2/916E (+ the $A8 doubling)
  mEqPrevOn = 1;
}
static int mEqPrevDim(int k) {                                      // C2/A609: 00 / 08 higher / 1C lower
  if (!mEqPrevOn || mEqPrevNew[k] == mEqPrevOld[k]) return 0;
  return mEqPrevNew[k] > mEqPrevOld[k] ? 5 : 2;                    // palette 2 (cyan) / palette 7 (= dim2's tones)
}
static int mEqPrevVal(const uint8_t* sh, int k) { return mEqPrevOn ? mEqPrevNew[k] : sh[0x36 + k]; }
// A top clip line: mText/mNumR/mBlitIndexed skip glyphs and blits whose top is above it (the equip entry push, so a
// stat box scrolled off the window's top does not draw over the marble). 0 = no clip.
static int mClipTop = 0;
// The matching bottom clip line (exclusive). The ROM masks BG1 to the window boxes, so text the tilemap still holds
// does not show when a box shrinks: the candidate list's chrome ends the right box at tile row 21 (y176) while EXP/NEXT
// stay in the BG1 buffer ($7E:0345E/$7E:0349E). MH = no clip.
static int mClipBot = MH;
// mDim 6 / 7 = BG1 palette 1 / 5 of the menu CGRAM (ctMenuChromePal rows 1 / 5, the text's colours 5-7: a 2bpp glyph
// laid as 4bpp with plane 2 = plane 0 | plane 1, pixel v -> colour 4 + v): C2/A1EF's `$0D5D` = 4 -- a member's
// current HP at or under a tenth of the maximum -- and that row dimmed (C2/9E76, palette | 4).
static void mGlyphPalRow(const CtMenuHost* h, uint8_t* fb, int code, int x, int y, int row) {
  if (!h->menuFont2bpp) return;
  const uint8_t* g = h->menuFont2bpp + (code & 0xFF) * 16;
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
void mText(const CtMenuHost* h, uint8_t* fb, const char* s, int x, int y) {
  if (y < mClipTop || y >= mClipBot) return;           // whole row outside the box window -> clip
  for (; *s; s++, x += 8) {
    int c = mCode(*s);
    if (c >= 0) mGlyphSel(h, fb, c, x, y);
  }
}
// One raw glyph code in mText's palette (mDim), for a ROM string's non-ASCII bytes (an item record's icon).
void mCodeAt(const CtMenuHost* h, uint8_t* fb, int code, int x, int y) {
  if (y < mClipTop || y >= mClipBot) return;
  mGlyphSel(h, fb, code & 0xFF, x, y);
}
// C2/F0D1, the menu string's code 0C [cap, addr16]: the byte in two digits (C2/F114 fmt 11), or two stars (tile 2F)
// once it reaches FF:CF33[cap] (Speed at 16, the rest and the level at 99). kStatCap = the strings' cap per stat, by
// sheet offset - 0x36; the level's cap is 7. menu2_equip_change.md.
static const uint8_t kStatCap[7] = { 0, 2, 1, 5, 3, 4, 6 };
void mStatCap(const CtMenuHost* h, uint8_t* fb, int v, int cap, int xRight, int y) {
  int lim = (h->rom && h->romLen > 0x3FCF33L + 8) ? CtRomByte(h->rom, 0x400000L, (long)(0x3FCF33L + (cap & 7))) : 0x100;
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

// ------------------------------------------------------------------- compose
// Layout of the main screen (opt0 ribbon): the left column is three 12-tile (96 px) panels, each 6 tiles (48 px)
// tall, stacked from tile row 2 (y8 in the 224-line frame), then the TIME/G box at tile rows 20-25 (y152). Panel
// text rows sit at box+8/+16/+24 (name / HP / MP).
#define MP_X   16                                    /* panel column: tile col 2 = x16 */
#define MP_W   96                                    /* 12 tiles */
#define MP_H   48                                    /* 6 tiles */
#define MP_PITCH 48
#define MT_X   16                                    /* TIME/G box: tile rows 20-25, cols 2-13 */
#define MT_Y   152
#define MT_W   96
#define MT_H   48

// ---------------------------------------------------------------- ribbon
// The six-icon command row and its selection marker, at the ROM's OAM: icons in slots 0-5 at X = 80+i*16, Y = 112,
// pal0, size 1, the selected one tile base+0x20; the arrows in slots 6/7, tile 0x22 pal7, X = 81+opt*16, Y = 96
// (vflip) / 128 (menu_phase2.md sec. 3(A)(B)).
#define RIB_X0    80                                  // first icon screen X (16px pitch: 80/96/.../160)
#define RIB_Y    112                                  // icon row screen Y (all six)
#define RIB_PITCH 16
#define RIB_N     6
static void mBlitIcon(uint8_t* fb, const uint8_t* rgba, int x0, int y0) {   // 16x16 RGBA, skip alpha 0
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
static void mDrawRibbon(const CtMenuHost* h, uint8_t* fb, int menuOpt) {
  if (menuOpt < 0) menuOpt = 0; else if (menuOpt >= RIB_N) menuOpt = RIB_N - 1;
  CtMenuChrome(fb, 0, menuOpt, 1);                   // the ribbon box, on top of content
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

// ---------------------------------------------------------- Item screen
// The item-name table $CC/0B5E: fixed 11-byte records in the CT encoding, space-padded with no terminator, so all 11
// are decoded and the leading and trailing spaces stripped (menu_open_items.md 2).
#define ROM_ITEM_NAMES 0x0C0B5Eu   /* SNES $CC/0B5E, the item-name table (menu_open_items.md 2): the pointer-table
                                      builder C2/98ED ($7E7D00[id] = 0x0B5E + id*11, `ADC #$000B` / `CPY #$01E4`
                                      = 0xF2 entries) and the fetch C2/F2E2 (`LDA #$CC0B` = bank $CC, 11-byte
                                      record). One uniform table, key items included. */
#define ROM_ITEM_STRIDE 11         /* fixed record width (items and techs) */
// Tech tables (screen 3, see CtMenuRenderTech):
#define ROM_TECH_NAMES  0x0C15C4u  /* SNES $CC/15C4, the single-tech name table; name = base + techId*11
                                      (1 = Cyclone .. 8 = Luminaire), the item table continued
                                      (0xC0B5E + 242*11 == 0xC15C4). C2/BDD9 LDA #15C4. */
#define ROM_TECH_MP     0x0C253Bu  /* SNES $CC/253B, tech MP cost, 1 byte per techId. C2/BC22 LDA $CC253B,X.
                                      ids 1..8 = 2,2,2,4,8,10,12,20. */
#define ROM_TECH_RANGE  0x02BD40u  /* SNES $C2/BD40, per-char cumulative tech-id boundary (C2/BD11/BD17):
                                      char X's single techs = ids [tbl[X], tbl[X+1]) =
                                      01,09,11,19,21,29,31,39 (Crono id0 -> ids 1..8). */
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

// The Item screen's layout: a full-width header window across the top ([Item icon] then "Use/Move"), then a tall
// list window with one row per held item.
#define MI_HX  8
#define MI_HY  8
#define MI_HW  240
#define MI_HH  32
#define MI_LY  72                                  /* item-list window top = BG2 tile row 10 (y72) */
#define MI_ROW0 (MI_LY + 16)                       /* first item baseline y88 */
#define MI_ROWH 12                                 /* row pitch = the nav graph's list pitch (Y = 87 + 12*row) */

// The item list is direct-indexed (C2/AE43): row r = inventory slot ($0416 + r) for 10 rows, an empty slot a blank row
// (C2/B04B). Returns the extent = 1 + the highest non-empty slot; ids[]/cnts[] are the raw $2400/$2500 slots. The
// cursor graph is FF/B53E -> $7E:9380; C2/E964 places the hand at record[cell]'s first two bytes. menu2_item_rest.md.
#define ROM_ITEM_NAV 0x3FB53Eu                              /* FF/B53E -> $7E:9380 (menu_romdata.h) */
#define MI_NAVX(c)  mnuRom((long)ROM_ITEM_NAV + (long)(c) * 6)
#define MI_NAVY(c)  mnuRom((long)ROM_ITEM_NAV + (long)(c) * 6 + 1)
#define MI_ROWS 10                                          /* visible list rows (window $0DDB=0..$0DDC=9) */
// The one-row slide, shared by every list (C2/EB9B + C2/EB1F; menu2_equip_change.md sec. 11): the list is a layer of
// 16 px slots shown 12 lines each per 12-line band of an HDMA V-scroll table, and each step moves every band $0DAB
// lines, so the rows (the incoming one in its extra slot too) slide as one strip, cut to the list's band lines. The
// rows are drawn at their static places and shown shifted: fb(y) = strip(y + o).
static uint8_t mListStrip[MH * MW * 3];
static void mListStripClear(void) {                 // (1,2,3) cannot be a PPU colour: (v<<3)|(v>>2) is 0 or >= 8
  for (int i = 0; i < MH * MW; i++) { mListStrip[i * 3] = 1; mListStrip[i * 3 + 1] = 2; mListStrip[i * 3 + 2] = 3; }
}
static void mListStripBlit(uint8_t* fb, int y0, int y1, int o) {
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
static void mCharPanel(const CtMenuHost* h, uint8_t* fb, int x, int y, const CtMenuPanel* p, int textInset, int dim);
static void mBlitSprAnchored(uint8_t* fb, const uint8_t* blob, int cx, int feetY, int dim);
static const uint8_t* mPartyBlob(const CtMenuHost* h, int charId);
void mBlitPartySpr(const CtMenuHost* h, uint8_t* fb, int charId, int cx, int feetY, int dim);  // the blob at its animation pose, canvas-anchored
static void mBlitIndexed(uint8_t* fb, const uint8_t* idx, int w, int hh, int x0, int y0, const uint32_t* pal);
static const uint32_t* mDimPal(const uint32_t* pal);
static const uint8_t gen_opt0_icon_def[8 * 8];            // the shield/DEF icon
static int mInventoryRaw(const uint8_t* mem, int* ids, int* cnts, int cap) {
  int extent = 0;
  for (int i = 0; i < cap && i < 0xF2; i++) {
    ids[i] = mem ? mem[0x2400 + i] : 0;
    cnts[i] = mem ? mem[0x2500 + i] : 0;
    if (ids[i]) extent = i + 1;
  }
  return extent;
}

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
int CtMenuStrLen(int kind, int id) {
  if (kind == 1) return (id >= 0 && id < (int)(sizeof ctTechDesc / sizeof ctTechDesc[0])) ? (int)strlen(ctTechDesc[id]) : 0;
  return CtMenuItemDescLen(id);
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

// One list row (C2/AE65): slot `slot`'s icon, name, ":" count and category at text line y; empty slots draw nothing.
static void mItemRow(const CtMenuHost* h, uint8_t* fb, const int* ids, const int* cnts, int slot, int y) {
  if (slot < 0 || slot >= 0xF2) return;
  int id = ids[slot];
  if (id == 0) return;                                    // empty slot -> blank row (C2/B04B BEQ)
  char nm[16];
  CtMenuItemName(h->rom, h->romLen, id, nm, sizeof nm);   // a blank record (ids 1B-1D ..) draws no name
  // Field-usable items (Tonic, ...) draw yellow, the rest white ($7700[id] & 0x02 -> BG palette 2, C2/AE83). Only
  // the name is coloured; the ":" and the count stay white.
  mDim = CtMenuItemUsable(id) ? 3 : 0;
  if (h->rom && h->romLen > 0x0C0B5EL + 11L * id)         // C2/B05A-B061: the whole 11-byte record $CC:0B5E + 11 id
    mCodeAt(h, fb, CtRomByte(h->rom, 0x400000L, (long)(0x0C0B5EL + 11L * id)), 40, y);  //   from x40 in the row's attr; byte 0 = the type icon
                                                          //   (a weapon's sword 0x20 ..; FF = a blank tile)
  mText(h, fb, nm, 48, y);                                // name at x48 (yellow if usable)
  mDim = 0;
  if (h->drawGlyph) h->drawGlyph(fb, 0x2D, 128, y);       // ": count CATEGORY"; under target select the overlay
  mNumR(h, fb, cnts[slot], 152, y);                       //   covers these columns (CtMenuRenderItemOverlay); on
  char cat[16];                                           //   C2/AF42's two build frames they are still on screen
  if (mCatName(h->rom, h->romLen, id, cat, sizeof cat)) mText(h, fb, cat, 160, y);  // category at x160
}
#define MI_BAND0 84                                        /* the list's first band line (channel 3, BG1 V: 40 + 44) */
#define MI_LISTTOP 88   /* but BG1 is on from line 88 only: channel 4's TM table ($212C) is 12 (BG2 + OBJ) on lines
                          72-87 and 13 on 88-207, so the slide's first rows cut there */
// The Item screen (C2/AA34); the parameters are described in menu.h.
void CtMenuRenderItem(const CtMenuHost* h, uint8_t* fb, int cell, int scroll,
                      int pickedSlot, int targetMode, int partyN, int pinnedBlinkOn, int barBlinkOn,
                      int descId, int descN, int slideO) {
  if (!h || !fb) return;
  // the background (the BG2 chrome) is laid by the caller (CtMenuChrome)
  // The header window: the Item ribbon icon and the two action labels, "Use/Move" (the list/move context) and
  // "Organize" (the sort). Both labels stay white; the hand marks the selected one.
  int onLabels = (cell == 0x0A || cell == 0x0B);
  mBlitIcon(fb, ctMenuIconSel[1], MI_HX + 16, MI_HY + 16);  // the selected (orange) Item icon at (24,24)
  mText(h, fb, "Use/Move", MI_HX + 48, MI_HY + 24);
  mText(h, fb, "Organize", MI_HX + 144, MI_HY + 24);
  if (onLabels && mNavHandOk)                              // the hand on the selected label (C2/AA4A), from nav
    mBlitRGBA(fb, itemCursorRGBA, ITEMCURSOR_W, ITEMCURSOR_H,  // graph FF/B53E's record like the list rows
              MI_NAVX(cell), MI_NAVY(cell));                // (0x0A = (40,31), 0x0B = (136,31))

  // The description box: C2/F2F3's line -- item `descId` ($0D77), the first `descN` characters C2/FA49's string
  // task has typed (one a frame from the C2/F2F3 frame on; the caller runs the task).
  { char desc[48];                        // >= the ROM table's longest line (35 chars + NUL)
    if (descN > 0 && mItemDesc(descId, desc, sizeof desc)) {
      if (descN < (int)strlen(desc)) desc[descN] = 0;
      if (h->vwfDraw) h->vwfDraw(fb, desc, 24, 60, ctLoaderVwfTone);   // C2/FA49 is a VWF render (the shop's too),
                                                          // lines 60-67
      else mText(h, fb, desc, 24, 60);
    } }

  int ids[0xF2], cnts[0xF2];
  mInventoryRaw(h->mem, ids, cnts, 0xF2);
  if (slideO) {                                             // C2/AC8A's slide (11 bands: 10 rows + the incoming one
    mListStripClear();                                      //   drawn at $344A), `scroll` already the new window
    int r0 = slideO > 0 ? scroll - 1 : scroll, k0 = slideO > 0 ? 0 : -1;
    for (int k = 0; k < MI_ROWS + 1; k++) mItemRow(h, mListStrip, ids, cnts, r0 + k, MI_ROW0 + (k0 + k) * MI_ROWH);
    mListStripBlit(fb, MI_LISTTOP, MI_BAND0 + MI_ROWS * MI_ROWH, slideO);
  } else if (!mItemNoRows) {                                 // (the ribbon's preview with $0D7E set: no rows, C2/AD93)
    int y = MI_ROW0;
    for (int r = 0; r < MI_ROWS && y <= MH - MI_ROWH; r++, y += MI_ROWH)   // direct-indexed rows (C2/AE43)
      mItemRow(h, fb, ids, cnts, scroll + r, y);
  }
  if (!targetMode) {
    // The pinned hand first, then the nav hand on top, so the steady nav hand wins when both land on the same row.
    // The pinned item's blinking hand (the Move source $0F00, a separate OAM sprite $0774, C2/89FA): anchored to
    // the picked row, 4 on / 4 off, offset (+2,-1) from the nav hand.
    if (pickedSlot >= 0 && pinnedBlinkOn) {
      int prow = pickedSlot - scroll;
      int dy = slideO ? (slideO > 0 ? 12 - slideO : -12 - slideO) : 0;   // $0D9E: +-12 less $0D22 a step (C2/ACD0)
      if (prow >= 0 && prow < MI_ROWS)
        mBlitRGBA(fb, itemCursorRGBA, ITEMCURSOR_W, ITEMCURSOR_H,
                  MI_NAVX(prow) + 2, MI_NAVY(prow) - 1 + dy);
    }
    // the steady nav hand on the current list row: record[cell] of FF/B53E.
    if (!onLabels && cell >= 0 && cell < MI_ROWS && mNavHandOk)
      mBlitRGBA(fb, itemCursorRGBA, ITEMCURSOR_W, ITEMCURSOR_H, MI_NAVX(cell), MI_NAVY(cell));
    // The scrollbar (C2/8BB8, task slot 4): the up and down arrows are the thumb, at X $0D92 and Y $0D93 + (($0D95 *
    // $0D98.w) >> 8), blinking 8 frames on / 8 off. C2/8C0B parks both when $0D94 is zero; the port does not stage
    // $0D92..$0D9A, so `cell < 0` (the preview marker) stands in for that gate. menu2_item_rest.md.
    if (barBlinkOn && cell >= 0) CtMenuRenderScrollbar(h, fb);
  }

  // Target select (C2/B17F): the hand on the target's nav record (cells 0x0C-0x0E: (120, 99 + 40k)) from the A on
  // (C2/B18B $54 := 0C), through C2/AF42's two build frames too; the overlay itself is CtMenuRenderItemOverlay's.
  if (targetMode && cell >= 0x0C && cell < 0x0C + 3 && mNavHandOk)
    mBlitRGBA(fb, itemCursorRGBA, ITEMCURSOR_W, ITEMCURSOR_H, MI_NAVX(cell), MI_NAVY(cell));
}

// ---- The target overlay (C2/B17F -> C2/AF42), offset-per-tile ----
// C2/AFB5's BG3 rows (0x6090 H, 0x60AF V) put lines 80-207 in mode 2, so screen columns 16-28 show BG1/BG2 at (x + 144,
// y + 176): the window $FF:C0A6 built and C2/AFED's three member panels. The party's sprites stand at C2:B045's words.
// `shown` = the HP/MP C2/AFED last drew; `pop*` = C2/9016's digits. menu2_item_rest.md.
static void mItemPopDigits(const CtMenuHost* h, uint8_t* fb, int value, int positions, int cx, int y, long palOff);
static void mPanelAtkDefOne(const CtMenuHost* h, uint8_t* fb, int textInset, int y, int charId, int dim);
static void mItemOverlayWindow(const CtMenuHost* h, uint8_t* fb);
// C2/AFB5's offset-per-tile window ($FF:C0A6 at (2,32) 14 x 16, shown at map x = (x + 144) & 255, map y = y + 176 over
// x 128..231, y 80..207): the target overlay's and the equipment info panel's (C2/AE91 starts with the same JSR).
static void mItemOverlayWindow(const CtMenuHost* h, uint8_t* fb) {
  const int8_t* d5 = mWinGrad(1);                           // the Item screen's window list (C2/86DD, option 1)
  for (int y = 80; y < 208; y++) {
    int my = y + 176, r = (my >> 3) - 32;
    if (r < 0 || r >= 16) continue;
    for (int x = 128; x < 232; x++) {
      int mx = (x + 144) & 255, c = (mx >> 3) - 2;
      if (c < 0 || c >= 14) continue;
      uint16_t e = ctItemOverlayWinTM[r][c];
      int ti = (e & 0x3FF) - CT_MENU_CHROME_TILE0;
      if (ti < 0 || ti >= CT_MENU_CHROME_NTILE) continue;
      int v = mChromeGlyph(ti)[(my & 7) * 8 + (mx & 7)];
      const uint8_t* P = mChromeInk(ctMenuChromePal, (e >> 10) & 7, v);
      int c0 = (P[0] >> 3) + d5[y], c1 = (P[1] >> 3) + d5[y], c2 = (P[2] >> 3) + d5[y];   // a window tile: the ramp
      c0 = c0 < 0 ? 0 : c0 > 31 ? 31 : c0; c1 = c1 < 0 ? 0 : c1 > 31 ? 31 : c1; c2 = c2 < 0 ? 0 : c2 > 31 ? 31 : c2;
      uint8_t* d = fb + ((size_t)y * MW + x) * 3;
      d[0] = (uint8_t)mExp5(c0); d[1] = (uint8_t)mExp5(c1); d[2] = (uint8_t)mExp5(c2);
    }
  }
}
void CtMenuRenderItemOverlay(const CtMenuHost* h, uint8_t* fb, int tgt, const uint16_t shown[3][2],
                             int popCurve, int popPool, const int popAmt[3][2], long popPal, int multiBits) {
  if (!h || !fb || !h->mem) return;
  mItemOverlayWindow(h, fb);
  for (int k = 0; k < 3; k++) {                             // BG1: C2/AFED's panels
    CtMenuPanel p;
    if (!CtMenuPanelData(h->mem, k, &p)) continue;
    if (shown) { p.hp = shown[k][0]; p.mp = shown[k][1]; }
    mCharPanel(h, fb, MP_X + 112, 72 + 40 * k, &p, 8, 0);
    mPanelAtkDefOne(h, fb, 120, 112 + 40 * k, p.charId, 0);
  }
  // OBJ: the party at C2:B045, prio 2. C2/F657 walks the blocks in their order ($1800 + 0x40 n, n = the character), and
  // the first in the OAM lies on top: where two sprites overlap (a kneeling member over the next panel's) the lower
  // character id covers the higher -- drawn here from the highest id down.
  for (int c = 6; c >= 0; c--) for (int k = 0; k < 3; k++) {
    CtMenuPanel p;
    if (!CtMenuPanelData(h->mem, k, &p) || p.charId != c) continue;
    int w = (h->rom && h->romLen > 0x2B045 + 6) ? (CtRomByte(h->rom, 0x400000L, (long)(0x2B045 + 2 * k)) | (CtRomByte(h->rom, 0x400000L, (long)(0x2B046 + 2 * k)) << 8)) : 0;
    mBlitPartySpr(h, fb, p.charId, (w >> 8) & 0xFF, w & 0xFF, 0);
  }
  if (multiBits >= 0) {
    // An all-party item: C2/8AD5's task (slot 6) and no nav hand. C2/8AFD steps three counters $0DA3-$0DA5 and toggles
    // bit k of $0DA0; a hand (tile 20, attr 30) is drawn for each member whose bit is clear, at its nav cell's x + 2
    // and the same y (C2/8B85 runs with A 16-bit, so C2/89FA's y - 1 is lost). menu2_item_rest.md.
    for (int k = 0; k < 3; k++) {
      CtMenuPanel p;
      if ((multiBits >> k) & 1) continue;
      if (!CtMenuPanelData(h->mem, k, &p)) continue;
      mBlitRGBA(fb, itemCursorRGBA, ITEMCURSOR_W, ITEMCURSOR_H, MI_NAVX(0x0C + k) + 2, MI_NAVY(0x0C + k));
    }
  }
  if (tgt >= 0 && tgt < 3 && mNavHandOk)                    // the nav hand (prio 3)
    mBlitRGBA(fb, itemCursorRGBA, ITEMCURSOR_W, ITEMCURSOR_H, MI_NAVX(0x0C + tgt), MI_NAVY(0x0C + tgt));
  // C2/9016's pop-up: every member with an amount, the digits at the member's sprite word minus the curve FF/CEBA
  if (popCurve >= 0 && popAmt && h->rom && h->romLen > 0x3FCEBA + 0x60) {
    int dy = CtRomByte(h->rom, 0x400000L, (long)(0x3FCEBA + popCurve));
    for (int k = 0; k < 3; k++) {
      int amt = popAmt[k][popPool == 2 ? 1 : 0];
      if (amt < 0) continue;
      int w = CtRomByte(h->rom, 0x400000L, (long)(0x2B045 + 2 * k)) | (CtRomByte(h->rom, 0x400000L, (long)(0x2B046 + 2 * k)) << 8);
      mItemPopDigits(h, fb, amt, popPool == 2 ? 1 : 3, (w >> 8) & 0xFF, (w & 0xFF) - dy, popPal);
    }
  }
}
// The equipment info panel (Item substate 5: C2/AB2F -> C2/AE91): the overlay's window (C2/AFB5), string $22 of
// $FF:C457, the users' names (C2/AEB6: $7A00[id] & $29AF), the value $7E:0D4D (C2/AF0B) and the label C2:AF3A[type]
// (C2/8881). Map (col, row) shows at x = 8 col - 144, y = 8 row - 176 (mod 256). menu2_item_rest.md sec. 7.
void CtMenuRenderItemInfo(const CtMenuHost* h, uint8_t* fb, int itemId) {
  if (!h || !fb || !h->mem || itemId < 0 || itemId > 0xF1) return;
  mItemOverlayWindow(h, fb);
#define IIX(c) ((8 * (c) - 144) & 255)
#define IIY(r) ((8 * (r) - 176) & 255)
  mText(h, fb, "Can be used", IIX(4), IIY(2));
  mText(h, fb, "by", IIX(4), IIY(3));
  mGlyph(h, fb, 0x2D, IIX(6), IIY(3));
  int mask = ctEqMask[itemId] & h->mem[0x29AF], n = 0;       // C2/AEB6
  for (int c = 0; c < 8 && n < 7; c++)
    if (mask & (0x80 >> c)) {
      mText(h, fb, CtGetName(c), IIX(4 + (n % 2) * 7), IIY(6 + n / 2));
      n++;
    }
  int type = itemId < 0x5A ? 0 : itemId < 0x7B ? 1 : itemId < 0x94 ? 2 : 3;   // C2/8881
  if (type == 0) { mText(h, fb, "Attack", IIX(4), IIY(12)); mGlyph(h, fb, 0x2D, IIX(10), IIY(12)); }
  else if (type <= 2) { mText(h, fb, "Defense", IIX(4), IIY(12)); mGlyph(h, fb, 0x2D, IIX(11), IIY(12)); }
  mNumR(h, fb, itemId < 148 ? ctEqPower[itemId] : 0, IIX(15), IIY(12));   // $0D4D, three digits at cols 12-14
#undef IIX
#undef IIY
}
// C2/9093: one member's number as OBJ digits -- the BCD value's positions (C2/F13F), leading zeros skipped, the first
// at the centre + C2:90F8[position], 8 px apart; tile 0x174 + digit, attr 31, in OBJ palette 0's colours 5-7. `palOff`
// = the ROM offset of the caller's four colours: FF/CB9C (a restore, C2/8F55) or FF/CBAC (a Tab, C2/B2A7).
// menu2_tech_effect.md.
static void mItemPopDigits(const CtMenuHost* h, uint8_t* fb, int value, int positions, int cx, int y, long palOff) {
  if (!h->rom || h->romLen < 0x3F9390L + 160 || palOff < 0 || h->romLen < palOff + 8) return;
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
    if (!drawn) x = cx + (int8_t)CtRomByte(h->rom, 0x400000L, (long)(0x290F8 + pos));
    const uint8_t* t = CtRomPtr(h->rom, h->romLen, 0x3F9390L + 16L * d, 16);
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

// The party-exchange swap, C2/C70C: $2980,X and $2980,Y exchanged through $00, X = $0F00 and Y = $0F01 the two picked
// roster slots. The indexes are 8-bit over $2980..$2988, so a reserve <-> active exchange is the same swap.
// menu2_form_screen.md.
void CtMenuFormSwap(uint8_t* mem, int a, int b) {
  if (!mem || a < 0 || a > 8 || b < 0 || b > 8) return;
  uint8_t t = mem[0x2980 + a];                       // C2/C712 LDA $2980,X / STA $00
  mem[0x2980 + a] = mem[0x2980 + b];                 // C2/C71A LDA $2980,Y / C2/C71D STA $2980,X
  mem[0x2980 + b] = t;                               // C2/C720 LDA $00     / C2/C722 STA $2980,Y
}

// ---- The Form screen's entry gate (C2/C627) and the roster builder behind it (C2/CD2B) ----
// The screen opens when $0F0B + $0F0C >= 2 (C2/C62B-C634), else `STZ $67 / INC $68` sends it back to the ribbon. $0F0B
// = the active members not locked ($7F01DF & FF/F9BB[charId]); $0F0C = the non-empty reserves, scanned only when $0D36
// == 0 (C2/CD72). menu_open_items.md sec. 3.1/3.2.
#define MFORM_LOCKMASK(id) ((uint8_t)(0x80u >> ((id) & 7)))   // FF/F9BB[id]
#define MFORM_INSET  56    /* the Form panel's text column: MP_X + 56 = x 72 = tile col 9 */

void CtMenuFormRoster(const uint8_t* mem, const uint8_t* glb, int* activeFree, int* reserveN) {
  int free_ = 0, res = 0;
  if (mem) {
    for (int i = 0; i < 3; i++) {                      // C2/CD4A-CD72, the active party
      uint8_t a = mem[0x2980 + i];
      if (a & 0x80) continue;                          // C2/CD4F BMI: empty slot, no panel entry
      free_++;                                         // C2/CD51 INC $0F0B
      uint8_t lock = glb ? glb[0x01DF] : 0;            // C2/CD55 LDA $7F01DF (the $7F0000 flag page)
      if (lock & MFORM_LOCKMASK(a)) free_--;           // C2/CD59-CD5F: locked -> DEC $0F0B
    }
    if (mem[0x0D36] == 0)                              // C2/CD72 LDA $0D36 / BNE: skip the reserve scan
      for (int x = 3; x < 9; x++)                      // C2/CD81-CD8D: $2983..$2988
        if (!(mem[0x2980 + x] & 0x80)) res++;          // C2/CD96 STY $0F0C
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
    uint8_t a = mem[0x2980 + i];
    if (a & 0x80) continue;                            // C2/CD4F BMI: empty, Y not advanced
    uint8_t lock = glb ? glb[0x01DF] : 0;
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
  int loc = mem[0x0100] | (mem[0x0101] << 8);            // C2/98A1 LDA $0100 (the location word)
  int savePt = glb ? (glb[0x01CF] & 0x80) : 0;           // C2/98AC $7F01CE bit15 = byte $01CF bit7
  int d34 = (loc >= 0x01F0) ? 0x00 : (savePt ? 0x00 : 0xFF);
  int v = d34 | mem[0x0294] | mem[0x0299] | mem[0x029E]; // C2/CEDC LDA $0D34 / ORA / ORA / ORA
  return (v & 0x40) == 0;                                // C2/CEE8 AND #$40 / BEQ -> open
}

// ---- Item screen Use / Move / Organize ----
// The usable gate (C2/AB14): $7E7700[id] bit 1. C2/9969, the last step of C2/9875's $7700 build: off a save point
// ($0D34 != 0) the Shelter (C8) loses the bit (`LDA #02 / TRB $77C8`); ctItemProp holds the table before that step, so
// it is applied here. menu2_item_rest.md.
static int g_mItemShelterGate = 0;                       // 1 = $0D34 == 0 at the last menu open
void CtMenuItemOpenGate(const uint8_t* mem, const uint8_t* glb) {
  if (!mem) { g_mItemShelterGate = 0; return; }
  int loc = mem[0x0100] | (mem[0x0101] << 8);            // C2/98A1-98B2, as CtMenuSaveCanOpen
  int savePt = glb ? (glb[0x01CF] & 0x80) : 0;
  g_mItemShelterGate = (loc >= 0x01F0 || savePt) ? 1 : 0;
}
int CtMenuItemUsable(int id) {
  if (id < ITFX_BASE || id > 0xF2) return 0;
  int p = ctItemProp[id];
  if (id == 0xC8 && !g_mItemShelterGate) p &= ~0x02;    // C2/996E LDA #02 / TRB $77C8
  return (p & 0x02) ? 1 : 0;
}

// Apply a consumable's field effect to one char sheet ($7E2600 + charId*0x50), as the heal paths C2/8E82 (HP) and
// C2/8EAB (MP): the amount (HP: capped at 999) is added to the current pool and clamped to the max (+0x3F effective
// max HP / +0x09 max MP); full restores set the pool to its max. A Tab is C2/B200's own loop (CtMenuItemTabApply = C2/B2E0). The caller
// consumes the count separately (C2/87D5).
static void mItemApplyOne(uint8_t* mem, int idx, int charId) {
  uint8_t* sh = mem + 0x2600 + (size_t)(charId & 7) * 0x50;
  int kind = ctItemFxKind[idx], amt = ctItemFxAmt[idx], pool = ctItemFxPool[idx];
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
  if (!rom || romLen < 0x3FCF3AL || !mem || absSlot < 0 || absSlot >= 0xF2 || tgtSlot < 0 || tgtSlot > 2) return 0;
  int x = CtMenuItemTabIndex(mem[0x2400 + absSlot]);
  if (!x || !mem[0x2500 + absSlot]) return 0;
  int pid = mem[0x2980 + tgtSlot];
  if (pid & 0x80) return 0;
  const uint8_t* sh = mem + 0x2600 + (size_t)(pid & 7) * 0x50;
  return sh[0x0B + CtRomByte(rom, 0x400000L, (long)(0x3FCF2BL + x))] < CtRomByte(rom, 0x400000L, (long)(0x3FCF32L + x)) ? 2 : 0;    // C2/B293-B2A3
}
// C2/9137 on a sheet whose working copy C2/8820 just re-took: C2/916E's eleven derived bytes to +0x36..+0x40 and its
// clamped current HP to +3 (no C2/813C: the HP bar's scale is not this routine's).
static void mSheet9137(uint8_t* sh) {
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
  if (!rom || romLen < 0x3FCF3AL || !mem || x < 1 || x > 6 || tgtSlot < 0 || tgtSlot > 2) return;
  int pid = mem[0x2980 + tgtSlot];
  if (pid & 0x80) return;
  uint8_t* sh = mem + 0x2600 + (size_t)(pid & 7) * 0x50;
  int o = 0x0B + CtRomByte(rom, 0x400000L, (long)(0x3FCF2BL + x));
  int w = (sh[o] | (sh[o + 1] << 8)) + 1;                              // C2/B2FC INC $000B,X (16-bit)
  sh[o] = (uint8_t)(w & 0xFF); sh[o + 1] = (uint8_t)((w >> 8) & 0xFF);
  int b = 0x2F + CtRomByte(rom, 0x400000L, (long)(0x2B315L + x));
  if (sh[b] < 0x63) sh[b]++;                                           // C2/B303-B30B
  mSheet9137(sh);                                                      // C2/B30E JSR C2/8820 / C2/B311 JSR C2/9137
}

// The pick's store of $0DBF, C2/8ECC's first operand: C2/B17F stores B2 for an HP item and 8A without, the Power Meal's
// C2/B107 jumps there, and the Shelter's C2/B1F8 enters past the store (`JMP C2/B18B`), so it runs on what the last
// pick left. The Tabs' C2/B200 never reaches C2/8ECC. menu2_item_rest.md.
void CtMenuItemPick(uint8_t* mem, int id) {
  int idx = id - ITFX_BASE;
  if (!mem || idx < 0 || idx >= ITFX_N) return;
  if (ctItemFxDbf[idx]) mem[0x0DBF] = ctItemFxDbf[idx];
}
static void mRestoreAmountsDp(uint8_t* mem, int amtSrc, int nib, unsigned cur, int* out6);   // C2/8ECC, below

// C2/8E2D, the effect half of a use (C2/8F55 runs it on the A; C2/B31C consumes 42+ frames later). `popAmt[k]` = the
// numbers C2/9016 floats over party slot k: [0] HP = the item's amount capped at 999 (C2/8E82 `CMP #03E7`) or the max
// when it restores to full ($0DBF bit 6) -- not the HP actually gained --, [1] MP = its amount or the max (C2/8EAB);
// -1 = none. Returns $0F5D: bit 0 = an HP number, bit 1 = an MP number.
int CtMenuItemApply(uint8_t* mem, int absSlot, int targetSlot, int popAmt[3][2]) {
  for (int k = 0; k < 3; k++) popAmt[k][0] = popAmt[k][1] = -1;
  if (!mem || absSlot < 0 || absSlot >= 0xF2) return 0;
  int id = mem[0x2400 + absSlot];
  if (!CtMenuItemUsable(id)) return 0;
  int idx = id - ITFX_BASE;
  if (idx < 0 || idx >= ITFX_N || ctItemFxKind[idx] == ITFX_NONE || ctItemFxKind[idx] == ITFX_TAB) return 0;
  int kind = ctItemFxKind[idx], amt = ctItemFxAmt[idx], pool = ctItemFxPool[idx], bits = 0;
  mRestoreAmountsDp(mem, mem[0x0DBF], ctItemFxNib[idx], mem[0x0D00], NULL);   // C2/8E2D's JSR C2/8ECC: the six words
  for (int m = 0; m < 3; m++) {
    if (!ctItemFxAll[idx] && m != (targetSlot & 3)) continue;
    int pid = mem[0x2980 + m];
    if (pid & 0x80) continue;
    const uint8_t* sh = mem + 0x2600 + (size_t)(pid & 7) * 0x50;
    if (kind == ITFX_HP || (kind == ITFX_FULL && (pool & 1))) {
      popAmt[m][0] = (kind == ITFX_FULL) ? (sh[0x3F] | (sh[0x40] << 8)) : amt;
      if (popAmt[m][0] > 999) popAmt[m][0] = 999;
      bits |= 1;
    }
    if (kind == ITFX_MP || (kind == ITFX_FULL && (pool & 2))) {
      popAmt[m][1] = (kind == ITFX_FULL) ? (sh[9] | (sh[10] << 8)) : amt;
      bits |= 2;
    }
    mItemApplyOne(mem, idx, pid & 7);
  }
  return bits;
}
// C2/B31C's C2/87D5: one unit of the used slot, the id zeroed in place at 0.
void CtMenuItemConsume(uint8_t* mem, int absSlot) {
  if (!mem || absSlot < 0 || absSlot >= 0xF2) return;
  int c = mem[0x2500 + absSlot];
  if (c > 0) c--;
  mem[0x2500 + absSlot] = c & 0xFF;
  if (c == 0) mem[0x2400 + absSlot] = 0;
}
// Use a consumable from the item menu: apply its effect to `targetSlot` (party slot 0..2) or the whole party
// (all-party items), then decrement the source slot and zero it in place at 0. `absSlot` = the inventory slot holding
// the item ($0F00). Returns 1 if consumed. Heal C2/8E82 + consume C2/87D5.
int CtMenuItemUse(uint8_t* mem, int absSlot, int targetSlot) {
  if (!mem || absSlot < 0 || absSlot >= 0xF2) return 0;
  int id = mem[0x2400 + absSlot];
  if (!CtMenuItemUsable(id)) return 0;
  int idx = id - ITFX_BASE;
  if (idx < 0 || idx >= ITFX_N || ctItemFxKind[idx] == ITFX_NONE) return 0;
  if (CtMenuItemTabIndex(id)) return 0;                                // a Tab: C2/B2E0 needs the ROM (CtMenuItemTabApply)
  if (ctItemFxAll[idx]) {                                              // all-party (scope bit3, $0DBD)
    for (int m = 0; m < 3; m++) { int pid = mem[0x2980 + m]; if (pid & 0x80) continue; mItemApplyOne(mem, idx, pid & 7); }
  } else {
    int pid = mem[0x2980 + (targetSlot & 3)];
    if (pid & 0x80) return 0;                                         // empty target slot: no-op
    mItemApplyOne(mem, idx, pid & 7);
  }
  int c = mem[0x2500 + absSlot];                                      // consume 1 (C2/87D5, $04CB=1)
  if (c > 0) c--;
  mem[0x2500 + absSlot] = c & 0xFF;
  if (c == 0) mem[0x2400 + absSlot] = 0;                              // count 0 -> zero the id slot in place
  return 1;
}

// ---- Equip change (screen 1, substate 3; disasm/notes/menu2_equip_change.md) ----
// C2/9C29 = { C2/9C31 build, C2/9C39 char select, C2/9C70 gear-slot select, C2/9CA5 candidate list }. A on a gear
// row enters the list when the candidate count $0FC6 is non-zero and buzzes (id $01, C2/9C8D JMP C2/EACC) when it is
// zero.

// C2/87FA: find the slot holding `id` with a non-zero count (X is 8-bit: all 256 slots, not the bag's $F2). The found
// arm records it: $04C7 = the slot, $04C8 = 0. Returns the slot or -1. menu2_equip_change.md.
static int mInvFind(uint8_t* mem, int id) {
  for (int x = 0; x < 0x100; x++)
    if (mem[0x2400 + x] == (uint8_t)id && mem[0x2500 + x]) { mem[0x04C7] = (uint8_t)x; mem[0x04C8] = 0; return x; }
  return -1;
}

int CtMenuInvAdd(uint8_t* mem, int id, int qty) {            // C2/8791
  if (!mem || !id) return 0;                                 // C2/8795: id 0 -> nothing, A = 0
  if (id == 0x5A || id == 0x7B || id == 0x94) return id;     // C2/879A/879E/87A2: the three "none" sentinels
                                                             // are never added -- the engine's whole unequip
                                                             // rule. A keeps the id.
  int x = mInvFind(mem, id);                                 // C2/87A6
  if (x < 0) {                                               // C2/87AB: first slot with id 0, from X = 0 (87FA's
    for (x = 0; x < 0x100 && mem[0x2400 + x]; x++) {}        //   loop wrapped there) to the 8-bit X's wrap
    if (x >= 0x100) return 0xFF;                             // C2/87B3 inventory full
    mem[0x2400 + x] = (uint8_t)id; mem[0x2500 + x] = 0;      // C2/87B7
  }
  int n = (mem[0x2500 + x] + qty) & 0xFF;                    // C2/87C0 LDA / CLC / ADC $04CB, 8-bit
  mem[0x2500 + x] = (uint8_t)(n >= 0x63 ? 0x63 : n);         // C2/87C7 CMP #63 / BCC: the stack cap is 99
  return 0;
}

int CtMenuInvRemove(uint8_t* mem, int id, int qty) {         // C2/87D5
  if (!mem || !id) return 0;
  int x = mInvFind(mem, id);
  if (x < 0) return 0xFF;                                    // not held
  int n = mem[0x2500 + x] - qty;
  if (n < 0) return 0xFE;                                    // C2/87E5 borrow -> not enough, no write
  mem[0x2500 + x] = (uint8_t)n;
  if (n == 0) mem[0x2400 + x] = 0;                           // C2/87EE STZ $2400,X
  return 0;
}

int CtMenuEquipCandidates(const uint8_t* mem, int gearSlot, int charId, uint8_t* cand, uint8_t* cnt) {
  if (!mem || !cand || !cnt || gearSlot < 0 || gearSlot > 3) return 0;
  int lo = ctEqRange[gearSlot * 2], hi = ctEqRange[gearSlot * 2 + 1];   // C2/89DC, interleaved [lo,hi)
  int bit = 0x80 >> (charId & 7);                                       // FF/F9BB
  int n = 0;
  for (int i = 0; i < 0xF2; i++) {                                      // C2/8953: walk the whole bag
    int id = mem[0x2400 + i];
    if (!id || id < lo || id >= hi) continue;
    if (!(ctEqMask[id] & bit)) continue;                                // C2/93AF: equippable by this char
    cand[n] = (uint8_t)id; cnt[n] = mem[0x2500 + i]; n++;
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

void CtMenuRecalcDerived(const uint8_t* sheet, uint8_t* out11) {        // C2/916E + the C2/9137 tail
  if (!sheet || !out11) return;
  int bon[7] = { 0, 0, 0, 0, 0, 0, 0 }, wpnPow = 0, defSum = 0;
  int curHP = sheet[3] | (sheet[4] << 8);
  int hpMax = sheet[5] | (sheet[6] << 8);
  for (int pass = 3; pass >= 0; pass--) {                               // accessory, helm, armor, weapon (C2/9261)
    int off = (pass == 3) ? 0x2A : (pass == 2) ? 0x27 : (pass == 1) ? 0x28 : 0x29;
    int id = sheet[off];
    if (pass == 3) {                                                    // C2/9295: the accessory scales maxHP
      int add = (id == 0xA1) ? (hpMax >> 1) : (id == 0xA0) ? (hpMax >> 2) : 0;
      hpMax += add; if (hpMax > 999) hpMax = 999;
      if (curHP > hpMax) curHP = hpMax;
    } else if (pass == 0) wpnPow = ctEqPower[id];                       // C2/9276
    else                  defSum += ctEqPower[id];                      // C2/9281 / C2/9286
    int b = ctEqBonusIdx[id];                                           // C2/92C4: the bonus-set index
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
    int v = sheet[0x0B + y] + bon[y];
    if (v > ctEqStatCap[k]) v = ctEqStatCap[k];                         // Note: the cap is indexed by k
    out11[y] = (uint8_t)v;
  }
  int atk;                                                              // C2/91DB, per character class
  switch (sheet[0] & 7) {
    case 1: case 2: atk = (2 * (out11[4] + wpnPow)) / 3;                              break;  // Marle, Lucca
    case 5:         atk = (16 * out11[0] + ctEqAyla[sheet[0x12] % 100]) / 9;          break;  // Ayla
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
  uint8_t* sh = mem + 0x2600 + (size_t)(charId & 7) * 0x50;
  uint8_t d[11]; CtMenuRecalcDerived(sh, d);
  for (int i = 0; i < 7; i++) sh[0x36 + i] = d[i];
  sh[0x3D] = d[7]; sh[0x3E] = d[8]; sh[0x3F] = d[9]; sh[0x40] = d[10];
  int cur = sh[3] | (sh[4] << 8), mx = d[9] | (d[10] << 8);
  if (cur > mx) { sh[3] = (uint8_t)(mx & 0xFF); sh[4] = (uint8_t)(mx >> 8); }
  mem[0x0D38 + (charId & 7) * 2] = (uint8_t)(mx / 10);                  // C2/813C: the HP-bar scale
  mem[0x0D39 + (charId & 7) * 2] = 0;
}

// The menu open's bag and sheet pass (C2/8139 `JSR C2/9875`): C2/9988 zeroes every bag slot that is empty, a "none"
// sentinel ($5A, $7B, $94) or >= $F2; C2/99B2 recomputes each sheet's derived block (C2/8816 + C2/9137), the effective
// max HP +$3F/+$40 included. C2/9895-98B2 sets $0D32 / $0D34 / $0D36. menu_open_items.md.
void CtMenuOpenFlags(uint8_t* mem, const uint8_t* glb) {
  if (!mem) return;
  // C2/987B-9892: `STZ $0D7C / STZ $0D7E`, then with $7F00BA bit 0 `DEC $0D7C` and, bit 1 clear, `DEC $0D7E` -- FFFF: the
  // items confiscated (the Blackbird), which hides the bag in the Equip and Item screens (C2/90FC, field.c).
  mem[0x0D7C] = mem[0x0D7D] = 0; mem[0x0D7E] = mem[0x0D7F] = 0;
  if (glb && (glb[0x00BA] & 0x01)) {
    mem[0x0D7C] = mem[0x0D7D] = 0xFF;
    if (!(glb[0x00BA] & 0x02)) mem[0x0D7E] = mem[0x0D7F] = 0xFF;
  }
  mem[0x0D32] = mem[0x0D33] = 0; mem[0x0D34] = mem[0x0D35] = 0;      // 29895 / 29898
  mem[0x0D36] = mem[0x0D37] = 0xFF;                                 // 2989B-2989E
  if (((mem[0x0100] | (mem[0x0101] << 8)) & 0xFFFF) < 0x01F0) {    // 298A1-298A7
    mem[0x0D32] = mem[0x0D33] = 0xFF;                               // 298A9 DEC $0D32
    if (!(glb && (glb[0x01CF] & 0x80))) mem[0x0D34] = mem[0x0D35] = 0xFF;   // 298AC-298B2
  }
}
void CtMenuOpenSheets(uint8_t* mem) {
  if (!mem) return;
  for (int x = 0; x < 0x100; x++) {                                    // C2/9988, X 8-bit: the whole 256-slot page
    int id = mem[0x2400 + x];
    if (!mem[0x2500 + x] || !id || id == 0x5A || id == 0x7B || id == 0x94 || id >= 0xF2) {
      mem[0x2400 + x] = 0; mem[0x2500 + x] = 0;
    }
  }
  for (int c = 0; c < 7; c++) CtMenuEquipWriteBack(mem, c);            // C2/99B2 -> C2/8816 + C2/9137
}

int CtMenuEquipApply(uint8_t* mem, uint8_t* glb, int charId, int gearSlot, int newId) {  // C2/9CC1
  if (!mem || gearSlot < 0 || gearSlot > 3) return 0;
  uint8_t* sh = mem + 0x2600 + (size_t)(charId & 7) * 0x50;
  int off = ctEqSheetOff[gearSlot];                                     // C2/A4AB
  int old = sh[off];
  CtMenuInvAdd(mem, old, 1);           // C2/9CCE: the "full" return is ignored, as in the ROM
  sh[off] = (uint8_t)newId;
  CtMenuInvRemove(mem, newId, 1);      // C2/9CD9
  if (gearSlot == 0 && glb && (charId & 7) < 6) glb[0x00B4 + (charId & 7)] = 0;   // C2/9CFC: a weapon change
  CtMenuEquipWriteBack(mem, charId);   // the tail: recompute + rewrite +0x03/+0x36..+0x40 + the HP scale
  return 1;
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

// C2/E92D, at the top of every frame: all OAM hidden, then `LDA #FF / TRB $0D9B / BNE` -- the nav hand ($0770 at $54's
// record) is drawn only when $0D9B was 0, and $0D9B is cleared. C2/8AFD (an all-party item's hands) sets it to 20 on
// each run, so the nav hand is gone on every frame after one, and back a frame late after the B, whose frame still ran
// it.
void CtMenuSetNavHandShown(int on) { mNavHandOk = on; }
// $0DBD bit 3 (the item's scope, $CC:1BB5): an all-party item. C2/B19B `LDA $0DBD / AND #08 / BEQ / JSR C2/8AD5`.
int CtMenuItemAllParty(const uint8_t* mem, int absSlot) {
  if (!mem || absSlot < 0 || absSlot >= 0xF2) return 0;
  int idx = mem[0x2400 + absSlot] - ITFX_BASE;
  return (idx >= 0 && idx < ITFX_N) ? ctItemFxAll[idx] : 0;
}
// C2/B870: $7E:0DBC, the target validity mask: bit 1 = this target's HP can be restored (16-bit, +3 against the
// effective max +0x3F), bit 0 = its MP can (8-bit, +7 against +9). A with the mask zero is refused (C2/B1B5 -> the buzz
// C2/EACC). The item's bits come from the baked effect tables (the ROM's $0DBD). menu2_item_rest.md.
int CtMenuItemTargetMask(const uint8_t* mem, int absSlot, int tgtSlot) {
  if (!mem || absSlot < 0 || absSlot >= 0xF2) return 0;
  int id = mem[0x2400 + absSlot];
  int idx = id - ITFX_BASE;
  if (idx < 0 || idx >= ITFX_N || ctItemFxKind[idx] == ITFX_NONE) return 0;
  int kind = ctItemFxKind[idx], pool = ctItemFxPool[idx];
  int doHp = (kind == ITFX_HP) || (kind == ITFX_FULL && (pool & 1));       // $0DBD bit7
  int doMp = (kind == ITFX_MP) || (kind == ITFX_FULL && (pool & 2));       // $0DBD bit6
  if (!doHp && !doMp) return 0;                                            // a Tab / status item: C2/B870
                                                                           //   leaves the mask at 0
  int all = ctItemFxAll[idx];                                              // $0DBD bit3
  int n = 1, i = tgtSlot;
  if (all) { n = 0; for (int k = 0; k < 3; k++) if (!(mem[0x2980 + k] & 0x80)) n++; i = 0; }
  for (; n-- > 0; i++) {
    if (i < 0 || i > 2) break;
    int pid = mem[0x2980 + i];
    if (pid & 0x80) continue;                                              // an empty slot restores nothing
    const uint8_t* sh = mem + 0x2600 + (size_t)(pid & 7) * 0x50;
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
  for (int k = 0; k < 6; k++) { mem[0x0022 + 2 * k] = (uint8_t)(out6[k] & 0xFF);
                                mem[0x0023 + 2 * k] = (uint8_t)((out6[k] >> 8) & 0xFF); }
}

// C2/8E82 (HP) / C2/8EAB (MP), one pool of one character. `full` = $0DC0 bit 6 -> the amount is the max. The two
// differ in two places: the HP one clamps the shown amount to 999 (`CMP #03E7`) and the MP one does not, and the MP
// maximum is the sheet's +0x09/+0x0A. Returns what is displayed (before the clamp to the max).
static int mPoolApply(uint8_t* mem, int charId, int mp, int amount, int full) {
  uint8_t* sh = mem + 0x2600 + (size_t)(charId & 7) * 0x50;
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
  const uint8_t* csh = mem + 0x2600 + (size_t)(casterCharId & 7) * 0x50;
  if (csh[7] < CtMenuTechMp(casterCharId, techId, tab, csh[0x2A])) return 0;   // C2/B839
  int fx = ctTechFx[techId];
  int n = 1, i = tgtSlot;
  if (fx & 0x08) { n = 0; for (int k = 0; k < 3; k++) if (!(mem[0x2980 + k] & 0x80)) n++; i = 0; }
  for (; n-- > 0; i++) {
    if (i < 0 || i > 2) break;
    int pid = mem[0x2980 + i];
    if (pid & 0x80) continue;
    const uint8_t* sh = mem + 0x2600 + (size_t)(pid & 7) * 0x50;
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
  uint8_t* csh = mem + 0x2600 + (size_t)(casterCharId & 7) * 0x50;
  int cost = CtMenuTechMp(casterCharId, techId, tab, csh[0x2A]);       // C2/B427 -> C2/BC22
  if (csh[7] < cost) return 0;                                         // C2/B42D, an 8-bit compare
  int fx = ctTechFx[techId], nib = ctTechNib[techId];                  // $0DBD / $0DC0
  int amt[6]; mRestoreAmountsDp(mem, csh[0x39], nib, rngCur, amt);     // $0DBF = the derived Magic
  int start = (fx & 0x08) ? 0 : tgtSlot, count = 1;                    // C2/8E2D: bit 3 = all party
  if (fx & 0x08) { count = 0; for (int k = 0; k < 3; k++) if (!(mem[0x2980 + k] & 0x80)) count++; }
  for (int i = 0; i < count; i++) {
    int slot = start + i;
    if (slot < 0 || slot > 2) break;
    int pid = mem[0x2980 + slot];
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
  uint8_t* csh = mem + 0x2600 + (size_t)(casterCharId & 7) * 0x50;
  csh[7] = (uint8_t)((csh[7] - CtMenuTechMp(casterCharId, techId, tab, csh[0x2A])) & 0xFF);
}

// Move: swap two inventory slots (ids and counts), C2/AAE3. a = $0F00 (lifted), b = $0D26 (destination). Empty slots
// take part normally (a 0 is left behind; the list is not compacted).
void CtMenuItemSwap(uint8_t* mem, int a, int b) {
  if (!mem || a < 0 || a >= 0xF2 || b < 0 || b >= 0xF2 || a == b) return;
  uint8_t ti = mem[0x2400 + a]; mem[0x2400 + a] = mem[0x2400 + b]; mem[0x2400 + b] = ti;  // swap ids  (C2/AAE3)
  uint8_t tc = mem[0x2500 + a]; mem[0x2500 + a] = mem[0x2500 + b]; mem[0x2500 + b] = tc;  // swap counts (C2/AAF1)
}

// Organize: rebuild $2400/$2500 in the ROM's order, merging duplicate stacks (cap 99) and compacting out empties
// (C2/AB62): accumulate presence/count per id, then emit consumables (BC..CF, non-key) -> key items (bit 3,
// ascending) -> weapons (00-59) -> helmets (5A-7A) -> armor (7B-93) -> accessories (94-BB), ascending id within each
// range; zero-fill the tail.
static void mOrgEmit(uint8_t* mem, int* present, int* cnt, int* py, int gstart, int glen) {
  for (int id = gstart; id < gstart + glen && id <= 0xF2; id++) {
    if (!present[id] || (ctItemProp[id] & 0x08)) continue;            // skip absent and key items (bit 3)
    if (*py < 0xF2) { mem[0x2400 + *py] = (uint8_t)id; mem[0x2500 + *py] = (uint8_t)cnt[id]; (*py)++; }
    present[id] = 0;
  }
}
void CtMenuItemOrganize(uint8_t* mem) {
  if (!mem) return;
  int present[0x100] = { 0 }, cnt[0x100] = { 0 };
  for (int i = 0; i < 0xF2; i++) {                                    // accumulate (C2/AB87): merge stacks, cap 99
    int id = mem[0x2400 + i]; if (!id) continue;
    present[id] = 1; cnt[id] += mem[0x2500 + i]; if (cnt[id] > 99) cnt[id] = 99;
  }
  int y = 0;
  mOrgEmit(mem, present, cnt, &y, ctOrgStart[0], ctOrgLen[0]);        // group0 consumables (non-key)
  for (int id = 0; id <= 0xF1; id++)                                  // key-item pass (bit 3 set), ascending
    if (present[id] && (ctItemProp[id] & 0x08)) {
      if (y < 0xF2) { mem[0x2400 + y] = (uint8_t)id; mem[0x2500 + y] = (uint8_t)cnt[id]; y++; }
      present[id] = 0;
    }
  for (int g = 1; g < 5; g++) mOrgEmit(mem, present, cnt, &y, ctOrgStart[g], ctOrgLen[g]);  // weapons/helm/armor/acc
  for (; y < 0xF2; y++) { mem[0x2400 + y] = 0; mem[0x2500 + y] = 0; } // zero-fill the tail
}

// A titled "not implemented" placeholder for an unexpected sub-screen id.
void CtMenuRenderPlaceholder(const CtMenuHost* h, uint8_t* fb, int screen) {
  static const char* nm[7] = { "", "EQUIP", "ITEM", "TECH", "CONFIG", "FORM", "SAVE" };
  if (!fb) return;
  // the background (the BG2 chrome) is laid by the caller (CtMenuChrome)
  if (h && h->drawWin) h->drawWin(fb, MI_HX, MI_HY, MI_HW, MI_HH);
  mText(h, fb, (screen >= 1 && screen <= 6) ? nm[screen] : "?", MI_HX + 12, MI_HY + 8);
  if (h && h->drawWin) h->drawWin(fb, MI_HX, MI_LY, MI_HW, MH - MI_LY - 8);
  mText(h, fb, "Not Implemented", MI_HX + 40, MI_LY + 60);
}

// One character panel (name / LV / HP cur|max / MP cur|max) at (x,y) from a CtMenuPanel. Shared by the party column
// (CtMenuRender / char select) and the status detail header, so they draw the same geometry.
// `textInset` = px from the panel x to the text column (8 on the main screen; 24 on Tech, where the standing sprite
// takes the panel's left 16 px). `dim` = draw the panel dim (non-focused member).
static int mPanelHpMaxDim = -1;                      // >= 0: the max HP's own palette (the Equip preview's $0D57)
static void mCharPanel(const CtMenuHost* h, uint8_t* fb, int x, int y, const CtMenuPanel* p, int textInset, int dim) {
  int x0 = x + textInset;
  // C2/A1EF (every panel builder: C2/A216, C2/AFED's B002, the Tech screen's BA32 / BEEF): `$0D5D` = 4 when
  // `$0D38[char]` (C2/813C: the effective max / 10) >= the current HP; string 06 prints the current HP in that
  // palette (BG1 palette 1, red; palette 5 when C2/9E76 dims the panel).
  int lowHp = 0;
  if (h->mem) {
    int sc = h->mem[0x0D38 + 2 * (p->charId & 7)] | (h->mem[0x0D39 + 2 * (p->charId & 7)] << 8);
    lowHp = sc >= p->hp;
  }
  mDim = dim;                                        // route mText/mNumR through the dim/bright glyph
  mText(h, fb, p->name, x0, y + 16);                 // row +16 (BG1 tile row 3): name ...... LV n
  mText(h, fb, "LV", x0 + 48, y + 16);
  mStatCap(h, fb, p->lv, 7, x0 + 80, y + 16);        // string 01: `LV` + code 0C cap 7
  // The numeric fields are tile-aligned: the current value right-aligned to x0+48, the "/" at x0+48 and the maximum
  // right-aligned to x0+80.
  mText(h, fb, "HP", x0, y + 24);                    // row +24: HP cur / max
  if (lowHp) mDim = dim ? 7 : 6;                     // string 06: `PAL $0D5D` before the current HP ..
  mNumR(h, fb, p->hp, x0 + 48, y + 24);
  mDim = dim;                                        //   .. `PAL $0051` after it
  mText(h, fb, "/", x0 + 48, y + 24);
  if (mPanelHpMaxDim >= 0) mDim = mPanelHpMaxDim;
  mNumR(h, fb, p->hpMax, x0 + 80, y + 24);
  mDim = dim;
  mText(h, fb, "MP", x0, y + 32);                    // row +32: MP cur / max
  mNumR(h, fb, p->mp, x0 + 48, y + 32);
  mText(h, fb, "/", x0 + 48, y + 32);
  mNumR(h, fb, p->mpMax, x0 + 80, y + 32);
  mDim = 0;
}

// The three party panels down the left column. The TIME/G box (mTimeGold) is drawn separately, since not every screen
// has it. `focusChar` < 0 dims no panel: the dim belongs to the Equip/Status char select, which tones every panel but
// the one it stands on. The Tech screen has a char-select cursor too and dims nothing.
static void mPartyPanels(const CtMenuHost* h, uint8_t* fb, int textInset, int focusChar) {
  for (int row = 0; row < 3; row++) {              // focus = the ribbon lead, or the char-select cursor's char:
    int y = 8 + row * MP_PITCH;                     //   it stays bright, the others dim (pal4)
    CtMenuPanel p;
    if (!CtMenuPanelData(h->mem, mPanelRowSlot(h->mem, row), &p)) continue;
    mCharPanel(h, fb, MP_X, y, &p, textInset, focusChar >= 0 && p.charId != focusChar);
  }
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
#define MP_SPR_CX_TECH 28   /* Tech-screen sprite centre x */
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
// The party art carries each pixel's OBJ colour index in its alpha byte (field.c's compose). Colours 1-12 are the
// character's own ($E4; FF/F628 halves them for a dim), 13-15 its weapon's: C2/F5ED loads them from $D1 by the sheet's
// +0x29 when a screen runs C2/F5A7, and until then they hold what the menu's init left (black, the art's own). A
// caller sets mSprWpn (three BGR555 words) around the blit when the weapon colours are loaded.
const uint16_t* mSprWpn = NULL;
// ...and the X menu's screens that run C2/F5A7 in their build (Item C2/AE0A, Tech C2/B8EF, Form C2/CA21 / CB0A) load
// them for all seven characters; the menu's init leaves them black again. CtMenuWeaponPal(h, 1) is that second loop of
// C2/F5A7 (the weapon = the sheet's +0x29 now), (h, 0) the init. menu2_party_sprites.md.
static int g_menuWpnOn = 0; static uint16_t g_menuWpnPal[7][3];
void CtMenuWeaponPal(const CtMenuHost* h, int on) {
  g_menuWpnOn = 0;
  if (!on || !h || !h->mem || !h->rom || h->romLen <= 0x0D6CEC + 0x100) return;
  for (int c = 0; c < 7; c++) {
    int wpn = h->mem[0x2600 + c * 0x50 + 0x29];
    long a = 0x110000L + 0x4B00 + 6L * CtRomByte(h->rom, 0x400000L, (long)(0x0D6CEC + wpn));   // C2/F5ED: $D1:4B00 + 6 * CD:6CEC[weapon]
    for (int k = 0; k < 3; k++)
      g_menuWpnPal[c][k] = (a + 2 * k + 1 < h->romLen) ? (uint16_t)(CtRomByte(h->rom, 0x400000L, (long)(a + 2 * k)) | (CtRomByte(h->rom, 0x400000L, (long)(a + 2 * k + 1)) << 8)) : 0;
  }
  g_menuWpnOn = 1;
}
// The Tech screen's lines without OBJ: HDMA channel 2 writes TM from $7E:9100, the record at FF/BBDA ([lines, TM]: `10
// 02 | 70 17 | 20 17 | 30 06 | 10 02 | 00`), so a sprite's rows above line 16 or under the list are not on the main
// screen. mSprRowsOn = the rows a party sprite is plotted on (NULL: every row). menu2_tech_screen.md.
#define ROM_TECH_TM_F 0x3FBBDAL
static const uint8_t* mSprRowsOn;
static const uint8_t* mTechObjRows(const CtMenuHost* h) {
  static uint8_t on[MH]; static int built;
  if (!h || !h->rom || h->romLen <= ROM_TECH_TM_F + 12) return NULL;
  if (!built) {
    const int n = CtRomByte(h->rom, 0x400000L, ROM_TECH_TM_F);
    int y = 0;
    for (int i = 0; i + 1 < n && y < MH; i += 2) {             // a direct table: `lines` of one byte
      const int cnt = CtRomByte(h->rom, 0x400000L, ROM_TECH_TM_F + 1 + i), tm = CtRomByte(h->rom, 0x400000L, ROM_TECH_TM_F + 2 + i);
      if (!cnt) break;
      for (int k = 0; k < (cnt & 0x7F) && y < MH; k++) on[y++] = (uint8_t)((tm & 0x10) != 0);
    }
    const uint8_t last = y ? on[y - 1] : 1;                    // (past the end the register keeps its last byte)
    while (y < MH) on[y++] = last;
    built = 1;
  }
  return on;
}
static void mBlitSprAnchored(uint8_t* fb, const uint8_t* blob, int cx, int feetY, int dim) {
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
      if (mSprRowsOn && !mSprRowsOn[dy]) continue;                // (a line whose TM has no OBJ: mTechObjRows)
      uint8_t* d = fb + ((size_t)dy * MW + dx) * 3;
      int idx = s[3] & 0x0F;
      if (mSprWpn && idx >= 13) {                                  // C2/F5ED's weapon colours (never dimmed)
        uint16_t c = mSprWpn[idx - 13];
        int r = c & 31, g = (c >> 5) & 31, bl = (c >> 10) & 31;
        d[0] = (uint8_t)((r << 3) | (r >> 2)); d[1] = (uint8_t)((g << 3) | (g >> 2)); d[2] = (uint8_t)((bl << 3) | (bl >> 2));
      } else if (dim && idx <= 12)                                 // FF/F628 halves colours 1-12 only
        for (int k = 0; k < 3; k++) { int v = (s[k] >> 3) >> 1; d[k] = (uint8_t)((v << 3) | (v >> 2)); }
      else { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; }
    }
}
// The screen box a party sprite lands in, computed as mBlitSprAnchored places it, so a probe grades the frame choice,
// the crop and the anchor together. It reports the standing frame's box on purpose: every animated pose is placed as
// an offset from it (mBlitPartySpr), and a probe that followed the live pose would depend on the animation phase.
int CtMenuSprBox(const CtMenuHost* h, int charId, int cx, int feetY, int* bx0, int* bx1, int* by0, int* by1) {
  const uint8_t* blob = (h && charId >= 0 && charId < 7) ? h->partySpr[charId] : NULL;
  int x0, y0, ix0, ix1, iy0, iy1;
  if (!mSprPlace(blob, cx, feetY, &x0, &y0, &ix0, &ix1, &iy0, &iy1)) return 0;
  if (bx0) *bx0 = x0 + ix0; if (bx1) *bx1 = x0 + ix1;
  if (by0) *by0 = y0 + iy0; if (by1) *by1 = y0 + iy1;
  return 1;
}
// ---- The menu sprite animator (disasm/notes/menu2_party_sprites.md, "The menu sprite animator") ----
// C2/F657's task walks the nine blocks at $1800 + 0x40*n once a frame and C2/F69B advances one, over the character's
// ordinary animation set (CT_ASSET_SPRITEANIM). The state is kept in g_mspr: $7E:1800 is the field's per-object array
// in this engine. Not modelled: the VRAM DMA at 2F707 (the host composes the frame).
typedef struct { uint8_t want, cur, count, frame, pose, shown, loop; int chr; } CtMenuSprBlk;   // shown = on screen
// Blocks 0-6 are the characters' own ($1800 + 0x40 * charId, C2/F626); block 7 ($19C0) is a copy whose character is
// set at run time, the Tech screen's caster (C2/BA09). `loop` = block +0x21, the restart point of a request with
// bit 7 (C2/B4E6's $19D1 = 90; 2F6E0 `LDA $11 / BPL / LDA $21 / STA $16`).
static CtMenuSprBlk g_mspr[8];

// CT_ASSET_SPRITEANIM: [nAnims u8] then per anim [n u8] + n x {U,D,L,R asm u8, delay u8}. Returns the frame array for
// `ai` (and its count), or NULL. The same walk as field.c's animFrames.
static const uint8_t* msprFrames(const CtMenuHost* h, int c, int ai, int* n) {
  *n = 0;
  if (!h || c < 0 || c > 6) return NULL;
  const uint8_t* an = h->spriteAnim[c];
  unsigned al = h->spriteAnimLen[c];
  if (!an || al < 2) return NULL;
  if (ai < 0 || ai >= an[0]) return NULL;
  const uint8_t* p = an + 1;
  const uint8_t* end = an + al;
  for (int k = 0; k < ai; k++) { if (p >= end) return NULL; p += 1 + (size_t)p[0] * 5; }
  if (p >= end || p + 1 + (size_t)p[0] * 5 > end) return NULL;
  *n = p[0];
  return p + 1;
}
#define MSPR_D     1   /* the D (facing-down) column of a {U,D,L,R,delay} record, the menu's facing */
#define MSPR_DELAY 4

int CtMenuSprPose(const CtMenuHost* h, int charId) {
  if (charId < 0 || charId > 6) return 0;
  (void)h;
  { const char* f = getenv("CT_FORMPOSE");   /* debug: pin an animating block to one frame */
    if (f && g_mspr[charId].cur) return atoi(f); }
  return g_mspr[charId].pose;
}
int CtMenuSprShown(int charId) {
  if (charId < 0 || charId > 6) return 0;
  { const char* f = getenv("CT_FORMPOSE");   /* debug: pin an animating block to one frame */
    if (f && g_mspr[charId].cur) return atoi(f); }
  return g_mspr[charId].shown;
}
void CtMenuSprReset(const CtMenuHost* h) {
  for (int c = 0; c < 7; c++) {
    int n = 0; const uint8_t* fr = msprFrames(h, c, 0, &n);      // anim 0 = the standing pose
    g_mspr[c].want = g_mspr[c].cur = 0;
    g_mspr[c].count = 0; g_mspr[c].frame = 0;
    g_mspr[c].pose = (fr && n > 0) ? fr[MSPR_D] : 0;
    g_mspr[c].shown = g_mspr[c].pose;
    g_mspr[c].loop = 0; g_mspr[c].chr = c;
  }
  memset(&g_mspr[7], 0, sizeof g_mspr[7]); g_mspr[7].chr = -1;   // block 7: no character until C2/BA09
}
// C2/BA09 -> C2/F422: block 7 takes `charId` (only when it differs: `CMP $00 / BEQ`), at its standing pose.
void CtMenuSprBlock7(const CtMenuHost* h, int charId) {
  if (charId < 0 || charId > 6 || g_mspr[7].chr == charId) return;
  int n = 0; const uint8_t* fr = msprFrames(h, charId, 0, &n);
  g_mspr[7].chr = charId; g_mspr[7].want = g_mspr[7].cur = 0; g_mspr[7].count = 0; g_mspr[7].frame = 0;
  g_mspr[7].pose = (fr && n > 0) ? fr[MSPR_D] : 0; g_mspr[7].shown = g_mspr[7].pose;
}
// Block 7's request (+0x11, $19D1) and loop frame (+0x21, $19E1); `loop` < 0 leaves +0x21 as it is.
void CtMenuSprRequest7(int animId, int loop) {
  g_mspr[7].want = (uint8_t)animId;
  if (loop >= 0) g_mspr[7].loop = (uint8_t)loop;
}
int CtMenuSprChar7(void) { return g_mspr[7].chr; }
int CtMenuSprShown7(void) { return g_mspr[7].shown; }
// C2/C997: `LDA $2980,X / BMI ->rts / ... TAX / TYA / STA $1811,X` -- the roster byte for cell x names the character
// whose block gets the request; bit 7 (an empty cell) writes nothing.
static void msprRequestCell(const CtMenuHost* h, int cell, int animId) {
  if (!h || !h->mem || cell < 0 || cell > 8) return;
  int e = h->mem[0x2980 + cell];
  if (e & 0x80) return;                                          // 2C99B BMI
  g_mspr[e & 7].want = (uint8_t)animId;
}
// C2/C973: everyone still (anim 0), the cursor's member ($0F0D) walking (1), the picked member ($0F00, FF = none) on
// anim 0x0B. Indexed by the cell, not the panel row (C2/C997 reads $2980 with the cell): on a party with a leading hole
// the two differ (not checked against the oracle). menu2_form_screen.md.
void CtMenuSprFormAnims(const CtMenuHost* h, int cursorCell, int pickedCell) {
  for (int x = 8; x >= 0; x--) msprRequestCell(h, x, 0);
  msprRequestCell(h, cursorCell, 1);
  if (pickedCell >= 0) msprRequestCell(h, pickedCell, 0x0B);
}
// The shop's writer: C2/DD7C `JSR C2/F626` (Y = charId * 0x40) then `STA $1811,Y`, by character, not by cell.
void CtMenuSprRequest(int charId, int animId) {
  if (charId < 0 || charId > 6) return;
  g_mspr[charId].want = (uint8_t)animId;
}
void CtMenuSprTick(const CtMenuHost* h) {
  if (getenv("CT_SPRDBG")) {   /* debug: the block state this frame, per character */
    for (int c = 0; c < 7; c++) if (g_mspr[c].want || g_mspr[c].cur)
      printf("[mspr] c%d want=%02X cur=%02X frame=%d count=%d pose=%02X\n",
              c, g_mspr[c].want, g_mspr[c].cur, g_mspr[c].frame, (int8_t)g_mspr[c].count, g_mspr[c].pose);
  }
  // The upload budget (2F65D STZ $0D73 / 2F678 CMP $0D75 / BCS): a block advances only while $0D73 < $0D75, and a new
  // pose's upload (C2/F75C) adds the block's $1802 byte, 01 for every PC block. So $0D75 new poses a frame, in block
  // order; a blocked block keeps its decremented count and retries. menu2_party_sprites.md.
  int spent = 0, budget = (h && h->mem) ? h->mem[0x0D75] : 1;
  for (int c = 0; c < 8; c++) {
    CtMenuSprBlk* b = &g_mspr[c];
    if (b->chr < 0) continue;                                    // block 7 with no character
    int adv = 0;
    if (b->want != b->cur) adv = 1;                              // 2F66E BNE
    else if (b->want != 0) {                                     // 2F670 CMP #00 / BEQ
      b->count--;                                                // 2F674 DEC $13
      if ((int8_t)b->count < 0) adv = 1;                         // 2F676 BPL
    }
    if (!adv) continue;
    if (spent >= budget) continue;                               // 2F67B CMP $0D75 / BCS ->2F683
    b->frame++;                                                  // 2F69B INC $16
    int changed = (b->want != b->cur);                           // 2F69D CMP $12
    b->cur = b->want;                                            // 2F6A1 STA $12
    if (changed) b->frame = 0;                                   // 2F6A5 STZ $16
    int n = 0; const uint8_t* fr = msprFrames(h, b->chr, b->cur & 0x7F, &n);
    if (!fr || n <= 0) continue;
    int dead = 0, guard = 0;
    for (;;) {                                                   // 2F6F7 LDY $16 / LDA [$1E],Y
      // The ROM's table ends in a 0 duration; ours is length-counted, so "past the end" is that 0.
      if (b->frame < n && fr[(size_t)b->frame * 5 + MSPR_DELAY]) break;
      if ((b->cur & 0x80) && ++guard < 4) { b->frame = b->loop; continue; }   // 2F6E0 BPL / LDA $21 / STA $16
      if (b->frame != 0) { b->frame = 0; continue; }              // 2F6EE STZ $16 (restart)
      b->frame--; dead = 1; break;                                // 2F6F2 DEC $16 / RTS (empty anim)
    }
    if (dead) continue;                                           //   -- and no extra DEC $13
    b->count = fr[(size_t)b->frame * 5 + MSPR_DELAY];             // 2F6FD STA $13
    if (fr[(size_t)b->frame * 5 + MSPR_D] != b->pose) spent++;    // 2F701 CMP $03 / BEQ: a new pose is uploaded
    b->pose  = fr[(size_t)b->frame * 5 + MSPR_D];                 // 2F705 STA $03
    b->count--;                                                   // 2F752 DEC $13
  }
  // The picture shows this tick's pose: the new pose's OAM (C2/F871) and its tiles (C2/F75C's queue) both go out in
  // this frame's NMI.
  for (int c = 0; c < 8; c++) g_mspr[c].shown = g_mspr[c].pose;
}

static const uint8_t* mPartyBlob(const CtMenuHost* h, int charId) {
  return (charId >= 0 && charId < 7) ? h->partySpr[charId] : NULL;
}
// Draw a party sprite at its current animation pose: the standing frame's anchor (mSprPlace: ink centre at cx, bottom
// at feetY-1) plus the difference of the two crops' ink centres and bottoms, as the ROM anchors the OBJ block and lets
// the art move inside it. With no animator hook, or at the standing frame, the plain anchored blit.
static void mBlitPartySprPose(const CtMenuHost* h, uint8_t* fb, int charId, int pose, int cx, int feetY, int dim);
void mBlitPartySpr(const CtMenuHost* h, uint8_t* fb, int charId, int cx, int feetY, int dim) {
  mBlitPartySprPose(h, fb, charId, -1, cx, feetY, dim);
}
// The same at an explicit assembly frame `pose` (-1 = the animator's pose on screen): for a block the ROM drives by
// hand, like the Tech caster's block 7 while `$19D1` = 90 holds `$19E1`'s frame (C2/B4E6).
static void mBlitPartySprPose(const CtMenuHost* h, uint8_t* fb, int charId, int pose, int cx, int feetY, int dim) {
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
  const uint16_t* keepWpn = mSprWpn;
  if (!mSprWpn && g_menuWpnOn && charId >= 0 && charId < 7) mSprWpn = g_menuWpnPal[charId];   // (the shop sets its own)
  mBlitSprAnchored(fb, blob, cx + dx, feetY + dy, dim);
  mSprWpn = keepWpn;
}
// The Form panel geometry, in one place so a probe grades what the renderer uses: the text column and the sprite
// anchor C2/CE6E gives each panel.
void CtMenuFormGeom(int panel, int* textX, int* feetY, int* centreX) {
  if (textX)   *textX   = MP_X + MFORM_INSET;        // x 72 = tile col 9
  if (feetY)   *feetY   = 56 + panel * MP_PITCH;     // C2/CE6E[$12 + 2*panel] low byte: 56 / 104 / 152
  if (centreX) *centreX = 168;                       //   ... high byte, 0xA8, the same for all three
}
// The Form screen's three panels: the panel array is compacted, so row r shows roster slot pan[r]&0x3F, and a locked
// entry (bit 6) is dim.
static void mFormSprites(const CtMenuHost* h, uint8_t* fb, const uint8_t* pan) {
  if (!h || !h->mem) return;
  for (int r = 0; r < 3; r++) {
    if (pan[r] & 0x80) continue;
    int cid = h->mem[0x2980 + (pan[r] & 0x3F)] & 7;
    int feet, cx; CtMenuFormGeom(r, NULL, &feet, &cx);
    mBlitPartySpr(h, fb, cid, cx, feet, (pan[r] & 0x40) ? 1 : 0);
  }
}
// The Tech screen's three panels (the sprite sits left of the text there, centre x 28).
static void mPartySprites(const CtMenuHost* h, uint8_t* fb) {
  for (int row = 0; row < 3; row++) {                   // (the window's rows: $041A on the Tech screen)
    CtMenuPanel p;
    if (!CtMenuPanelData(h->mem, mPanelRowSlot(h->mem, row), &p)) continue;
    mBlitPartySpr(h, fb, p.charId, MP_SPR_CX_TECH, 56 + row * MP_PITCH, 0);
  }
}
// The Tech screen's Single/Dual/Triple tabs (top right, BG1 tiles 0x164-0x16F). Tab `active` (0/1/2) is drawn in the
// cream selected palette, the others grey. Each tab is a 2x2 group of 8x8 tiles.
static void mTechTabs(uint8_t* fb, int active) {
  for (int t = 0; t < 3; t++) {
    int sel = (t == active) ? 0 : 1;
    for (int q = 0; q < 4; q++) {                    // TL,TR,BL,BR
      const uint8_t* g = techTabTiles[t * 4 + q];
      int ox = (q & 1) * 8, oy = (q >> 1) * 8;
      for (int yy = 0; yy < 8; yy++)
        for (int xx = 0; xx < 8; xx++) {
          int v = g[yy * 8 + xx]; if (!v) continue;  // index 0 transparent
          const uint8_t* c = techTabPal[sel][v & 15];
          int dx = techTabX[t] + ox + xx, dy = TECH_TAB_Y + oy + yy;
          if (dx >= 0 && dx < MW && dy >= 0 && dy < MH) {
            uint8_t* d = fb + ((size_t)dy * MW + dx) * 3; d[0] = c[0]; d[1] = c[1]; d[2] = c[2];
          }
        }
    }
  }
}
// One panel's "MP Used" row (Tech; string 0x20's last row): the label and, when mpUsed >= 0, that participant's own
// cost $9890 (C2/BC22, per panel). C2/BA2F sets $0D5E = 4 (BG1 palette 1, red) when the member's MP $9A97 is below the
// cost. menu2_tech_screen.md.
static void mTechMpUsedOne(const CtMenuHost* h, uint8_t* fb, int panel, int mpUsed, int curMp) {
  int y = 8 + panel * MP_PITCH + 40;                 // the 4th text row (name/HP/MP at +16/+24/+32)
  mText(h, fb, "MP Used", 40, y);
  if (mpUsed >= 0) {
    if ((curMp & 0xFF) < (mpUsed & 0xFF)) mDim = 6;
    mNumR(h, fb, mpUsed, 120, y);
    mDim = 0;
  }
}

// The Tech screen's "MP Used" rows draw undimmed for every panel, lead or not.
static void mTechMpUsed(const CtMenuHost* h, uint8_t* fb, int mpSlot, int mpUsed) {
  for (int slot = 0; slot < 3; slot++) {                 // (rows of the window)
    CtMenuPanel p;
    if (!CtMenuPanelData(h->mem, mPanelRowSlot(h->mem, slot), &p)) continue;
    int y = 8 + slot * MP_PITCH + 40;                // the 4th text row (name/HP/MP at +16/+24/+32)
    mText(h, fb, "MP Used", 40, y);
    if (slot == mpSlot && mpUsed >= 0) mNumR(h, fb, mpUsed, 120, y);
  }
}
// The TIME / G box, as C2/F28E: HH:MM from the digit pairs $0404-05 / $0402-03 (C2/F2CC), capped at 99:59 when $0406 !=
// 0. The cells are tilemap: they show what the last C2/F28D wrote (callers C2/9A3A, A0B7, A238, D3AA), so mClockKept =
// the pair the last build drew (hh * 100 + mm, -1 = none) and `kept` draws it. menu2_equip_change.md.
static int mClockKept = -1;
static void mTimeGoldOf(const CtMenuHost* h, uint8_t* fb, int kept) {
  const uint8_t* m = h->mem;
  int hh = m[0x405] * 10 + m[0x404], mm = m[0x403] * 10 + m[0x402];
  if (m[0x406]) { hh = 99; mm = 59; }                // overflow cap (C2/F290-F296 default 63/3B)
  if (kept && mClockKept >= 0) { hh = mClockKept / 100; mm = mClockKept % 100; }
  else mClockKept = hh * 100 + mm;
  mText(h, fb, "TIME", MT_X + 8, MT_Y + 24);         // TIME row (y 176)
  // The separator is tile 0x2D, not the charset ':' (0xE3): C2/F28E builds the clock into the tilemap and writes the
  // middle cell itself (2F2B2 `LDA $7D / AND #FF00 / ORA #002D / STA $0000,X`). The two are different glyphs.
  { char t[3]; t[2] = 0;
    t[0] = (char)('0' + hh / 10); t[1] = (char)('0' + hh % 10);
    mText(h, fb, t, MT_X + 48, MT_Y + 24);
    mGlyph(h, fb, 0x2D, MT_X + 64, MT_Y + 24);
    t[0] = (char)('0' + mm / 10); t[1] = (char)('0' + mm % 10);
    mText(h, fb, t, MT_X + 72, MT_Y + 24); }
  int gold = m[0x2C53] | (m[0x2C54] << 8) | (m[0x2C55] << 16);   // $7E2C53 24-bit LE
  mNumR(h, fb, gold, MT_X + 80, MT_Y + 40);          // gold row (y 192), the value then G on the right
  mText(h, fb, "G", MT_X + 80, MT_Y + 40);
}

static void mDetailRight(const CtMenuHost* h, uint8_t* fb, int charId, int equipSel);  // opt0 detail (below)
static void mPanelAtkDef(const CtMenuHost* h, uint8_t* fb, int textInset, int focusChar);  // party-panel 4th row

// The ribbon main screen. The ROM shows the selected option's own screen live behind the floating icon box, so:
//   1) lay the BG2 chrome for this option (marble + that option's window panels), box skipped;
//   2) draw the option's preview content between the panels;
//   3) redraw the ribbon box on top, with the six icons and the two arrows.
static int mHoverClockKept;                       // (CtMenuSetHoverClockKept)
void CtMenuSetHoverClockKept(int kept) { mHoverClockKept = kept; }
void CtMenuRender(const CtMenuHost* h, uint8_t* fb, int menuOpt) {
  if (!h || !fb) return;
  if (menuOpt < 0) menuOpt = 0; else if (menuOpt > 5) menuOpt = 5;
  int lead = h->mem ? (h->mem[0x2980] & 7) : 0;      // (2) the selected option's screen, live:
  CtMenuChrome(fb, 0, menuOpt, 0);                   // (1) marble + this option's panels (ribbon box later)
                                                     //   (the caller sets the char-select context, so the opt-0
                                                     //    preview's bright box follows the kept cursor)
  // opt0 (Equip/Status) is a full sub-screen behind the ribbon and follows the kept cursor member (g_charSelChar, set
  // by the caller).
  int selCh = (g_charSelChar >= 0) ? g_charSelChar : lead;
  switch (menuOpt) {
    case 0: mPartyPanels(h, fb, 8, selCh); mPanelAtkDef(h, fb, 8, selCh); mTimeGoldOf(h, fb, mHoverClockKept); mDetailRight(h, fb, selCh, -1); break;  // Equip/Status
    case 1: mItemNoRows = h->mem && h->mem[0x0D7E];    // the confiscation gate of C2/AD50 (C2/AD93)
            CtMenuRenderItem(h, fb, -1, (h->mem && h->mem[0x0416] <= 232) ? h->mem[0x0416] : 0, -1, 0, 0, 1, 1, 0, 0, 0);
            mItemNoRows = 0; break;   // Item preview: no cursor (not
            // entered yet), the list at its kept scroll $0416 (C2/9A4D zeroes it on a ribbon move unless $0D88, the
            // cursor memory, is set). The zeroing rebuilds nothing: a hover kept up while the next tab builds is the
            // list as it was built. menu2_item_rest.md.
    case 2: mPartyPanels(h, fb, 24, -1); mPartySprites(h, fb);
            mTechTabs(fb, (h->mem && h->mem[0x0418] < 3) ? h->mem[0x0418] : 0);   // $0418: 0 after a ribbon move (C2/9A5C),
            mTechMpUsed(h, fb, -1, -1); break;   // the screen's last tab after its B (C2/9B71 -> C2/B960 redraws no tab)
    case 3: CtMenuRenderConfig(h, fb, -1, 1, 0, -1, -1); break;   // Config preview: no hand, no bottom bar
    // Form: the ribbon hover has no hand (the entered screen is this frame plus one hand sprite; cell = -1 as for the
    // Item preview).
    case 4: CtMenuRenderForm(h, fb, -1, -1, NULL, 0); break;
    case 5: CtMenuRenderSave(h, fb, -1); break;              // Save preview: no cursor -- the hover draws every row
                                                             //   bright and no hand
  }
  (void)lead;
  mDrawRibbon(h, fb, menuOpt);                       // (3) ribbon box + icons + arrows
}

// ------------------------------------------------------- Screen 1 = Equip/Status
// Char sheet $7E2600 + charId*0x50.
#define SH_STRIDE   0x50
#define SH_STATS    0x36   /* 7 effective stats (base + equipment), Power,Stamina,Speed,Magic,Hit,Evade,M.Def --
                            * the derived block the status page displays (0x0B is the base). e.g. Crono 0x38
                            * SPD = 13 (base 12 + Wood Sword +1). Recomputed by C2/916E (CtMenuRecalcDerived). */
#define SH_LEVEL    0x12
#define SH_XP       0x13   /* EXP, 3-byte LE */
#define SH_HELM     0x27   /* equipped Helm id      (name-record icon byte 0x27) */
#define SH_ARMOR    0x28   /* equipped Armor/body   (icon byte 0x28) */
#define SH_WEAPON   0x29   /* equipped Weapon       (icon byte 0x20-0x26) */
#define SH_ACCESSORY 0x2A  /* equipped Accessory    (icon byte 0x29) */
#define SH_NEXT     0x2B   /* XP to next level, word (Crono/Marle LV1=20, Lucca LV2=40 = displayed NEXT) */

// stat indices within +0x0B: 0 Power, 1 Stamina, 2 Speed, 3 Magic, 4 Hit, 5 Evade, 6 M.Def
enum { ST_PWR = 0, ST_STAM, ST_SPD, ST_MAG, ST_HIT, ST_EV, ST_MDEF };

// The party-panel selection cursor: the ROM hand sprite ($FF/9CF0), the same hand the name-entry grid uses
// (h->handCursor, [w u8][h u8] + RGBA; alpha 0 = transparent). (x,y) = the sprite's top left. A plain white triangle
// stands in only when the asset is absent. (mHandFlip: the same 16 x 16 OBJ with its attribute's H flip, bit 6.)
static int mHandFlip;
void mHandCursor(const CtMenuHost* h, uint8_t* fb, int x, int y) {
  const uint8_t* s = h ? h->handCursor : NULL;
  if (s) {
    int w = s[0], hh = s[1]; const uint8_t* px = s + 2;
    for (int j = 0; j < hh; j++)
      for (int i = 0; i < w; i++) {
        const uint8_t* p = px + ((size_t)j * w + (mHandFlip ? w - 1 - i : i)) * 4;
        int dx = x + i, dy = y + j;
        if (p[3] && dx >= 0 && dx < MW && dy >= 0 && dy < MH)
          memcpy(fb + ((size_t)dy * MW + dx) * 3, p, 3);
      }
    return;
  }
  for (int j = 0; j < 11; j++) {                      // fallback triangle (no asset)
    int wgt = j <= 5 ? j : 10 - j;
    for (int i = 0; i <= wgt; i++) {
      int dx = x + i, dy = y + j;
      if (dx >= 0 && dx < MW && dy >= 0 && dy < MH) {
        uint8_t* d = fb + ((size_t)dy * MW + dx) * 3;
        d[0] = d[1] = d[2] = 255;
      }
    }
  }
}

// (a) Character select (the entered Equip/Status screen): the opt0 layout without the ribbon box -- party panels,
// ATK/DEF, TIME/G and the selected member's full right detail (element plaque, portrait, name/level, 4 equips, 7
// stats, EXP/NEXT) -- plus the hand on the selected active-party slot (0..2). The cursor is $0054/$0412.
void CtMenuRenderCharSelect(const CtMenuHost* h, uint8_t* fb, int selSlot, int dimSlot, int hand, int kept) {
  if (!h || !fb) return;
  // the background (the BG2 chrome) is laid by the caller (CtMenuChrome)
  // selSlot / dimSlot are window ROWS ($0412): the member is the window's (mPanelRowSlot)
  int selChar = (h->mem && selSlot >= 0 && selSlot < 3) ? mRowChar(h->mem, selSlot, 0) : 0;
  // The panels' dim is C2/9E76's (BG1 AND BG2), which reads $0412 BEFORE C2/9D17 stores the new cursor: it follows the
  // hand one frame late. The detail (C2/A22F) is drawn after the store: the new member at once.
  int dimChar = (h->mem && dimSlot >= 0 && dimSlot < 3) ? mRowChar(h->mem, dimSlot, selChar) : selChar;
  mPartyPanels(h, fb, 8, dimChar);                     // $0412's member is bright, the others dim
  mPanelAtkDef(h, fb, 8, dimChar);                     // the ATK/DEF 4th panel row (Equip main screen)
  // The select's own frames end in C2/9D58 `JMP C2/A22F`, whose first call is C2/F28D: the clock of this frame. `kept`
  // = a frame that does not get there: C2/A2CD's (C2/9C9F `JSR C2/A85C / JMP C2/A2CD`, the way back's landing; the next
  // frame's handler draws the minute, leg 92 f31229 / f31230), the A frame (C2/9C4C -> C2/A71E's setup) and the
  // screen's build frame (C2/9C31 -> C2/A11A).
  mTimeGoldOf(h, fb, kept);
  mDetailRight(h, fb, selChar, -1);                    // the selected member's full detail (all equips bright)
  if (hand && selSlot >= 0 && selSlot < 3)             // the hand at (8,35) for slot 0, pitch 48
    mHandCursor(h, fb, 8, 8 + selSlot * MP_PITCH + 27);
}

// Alpha-blit an indexed [w x hh] bitmap (index 0 = transparent) through a 16-entry 0xAABBGGRR palette.
static void mBlitIndexed(uint8_t* fb, const uint8_t* idx, int w, int hh, int x0, int y0, const uint32_t* pal) {
  for (int j = 0; j < hh; j++)
    for (int i = 0; i < w; i++) {
      uint32_t c = pal[idx[j * w + i] & 15];
      if (!(c >> 24)) continue;                        // alpha 0 = transparent
      int dx = x0 + i, dy = y0 + j;
      if (dx >= 0 && dx < MW && dy >= mClipTop && dy < mClipBot && dy < MH) {   // clip to the box window
        uint8_t* d = fb + ((size_t)dy * MW + dx) * 3;
        d[0] = c & 0xFF; d[1] = (c >> 8) & 0xFF; d[2] = (c >> 16) & 0xFF;   // 0xAABBGGRR -> R,G,B
      }
    }
}
// C2/EC38 + C2/A273: the detail's portrait and element plaque, from the ROM. The portrait: tile 0x200 + FF:CE70[id]
// (FF/0000 on, 36 tiles a character), 6x6 from (120,24), palette at FF:CE78[id]. The plaque: the word at FF:CE88 +
// C2:A2C6[id] (FF/D5E4 on, 12 tiles each), 6x2 from (176,24), palette at FF:CE92+x; word 0000 = no plaque.
// menu2_equip_change.md.
static void mRomTiles4(uint8_t* fb, const CtMenuHost* h, long src, int cols, int rows, int x0, int y0, long palSrc) {
  if (!h->rom || src < 0 || src + 32L * cols * rows > h->romLen || palSrc < 0 || palSrc + 32 > h->romLen) return;
  uint8_t pal[16][3];
  for (int i = 0; i < 16; i++) {
    int c = CtRomByte(h->rom, 0x400000L, (long)(palSrc + 2 * i)) | (CtRomByte(h->rom, 0x400000L, (long)(palSrc + 2 * i + 1)) << 8);
    pal[i][0] = (uint8_t)mExp5(c & 31); pal[i][1] = (uint8_t)mExp5((c >> 5) & 31); pal[i][2] = (uint8_t)mExp5((c >> 10) & 31);
  }
  for (int t = 0; t < cols * rows; t++) {
    const uint8_t* b = CtRomPtr(h->rom, h->romLen, src + 32L * t, 32);
    for (int r = 0; r < 8; r++)
      for (int x = 0; x < 8; x++) {
        int bit = 7 - x;
        int v = ((b[2 * r] >> bit) & 1) | (((b[2 * r + 1] >> bit) & 1) << 1) |
                (((b[16 + 2 * r] >> bit) & 1) << 2) | (((b[16 + 2 * r + 1] >> bit) & 1) << 3);
        if (!v) continue;
        int dx = x0 + (t % cols) * 8 + x, dy = y0 + (t / cols) * 8 + r;
        if (dx < 0 || dx >= MW || dy < mClipTop || dy >= mClipBot || dy >= MH) continue;
        memcpy(fb + ((size_t)dy * MW + dx) * 3, pal[v], 3);
      }
  }
}
static void mDetailArt(const CtMenuHost* h, uint8_t* fb, int charId) {
  if (!h->rom || h->romLen < 0x3FD5E4L + 4 * 0x180) return;
  const long FF = 0x3F0000L;
  int id = charId & 7;
  int tile = CtRomByte(h->rom, 0x400000L, (long)(FF + 0xCE70 + id));                                      // + 0x200
  long pp = CtRomByte(h->rom, 0x400000L, (long)(FF + 0xCE78 + 2 * id)) | (CtRomByte(h->rom, 0x400000L, (long)(FF + 0xCE79 + 2 * id)) << 8);
  mRomTiles4(fb, h, FF + 32L * (tile - 1), 6, 6, 120, 24, FF + pp);       // tile 0x201 = FF/0000
  int x = CtRomByte(h->rom, 0x400000L, (long)(0x2A2C6 + id));
  int w = CtRomByte(h->rom, 0x400000L, (long)(FF + 0xCE88 + x)) | (CtRomByte(h->rom, 0x400000L, (long)(FF + 0xCE89 + x)) << 8);
  long ep = CtRomByte(h->rom, 0x400000L, (long)(FF + 0xCE92 + x)) | (CtRomByte(h->rom, 0x400000L, (long)(FF + 0xCE93 + x)) << 8);
  if ((w & 0x3FF) >= 0x100) mRomTiles4(fb, h, FF + 0xD5E4 + 32L * ((w & 0x3FF) - 0x100), 6, 2, 176, 24, FF + ep);
}
// The opt0 (Equip/Status) detail in the right window: the portrait and plaque (mDetailArt), then name (176,48), LEVEL
// (176,64, value x232), the 4 equipped items (8x8 type icon x136 + name x144), the 7 stats in two columns (labels
// x120/x176, values x168/x232), then EXP and NEXT.
static const int eqRowY[4] = { 80, 92, 104, 116 };  // equip rows, 12 px pitch
// equipSel = the Equip screen's slot cursor (0..3): that slot's item stays bright, the other three dim (pal4).
// equipSel < 0 = all four bright.
static void mDetailRight(const CtMenuHost* h, uint8_t* fb, int charId, int equipSel) {
  if (!h || !h->mem) return;
  const uint8_t* sh = h->mem + 0x2600 + (size_t)(charId & 7) * SH_STRIDE;
  mDetailArt(h, fb, charId);
  mText(h, fb, CtGetName(charId & 7), 176, 48);      // name (below the plaque)
  mText(h, fb, "LEVEL", 176, 64);  mStatCap(h, fb, sh[SH_LEVEL], 7, 232, 64);   // string 04: code 0C cap 7
  int eq[4] = { sh[SH_WEAPON], sh[SH_HELM], sh[SH_ARMOR], sh[SH_ACCESSORY] };
  // On the Equip screen the non-cursor rows dim the type icon too (icon indices 1/2/3 take the dim text's grey ramp):
  // pal0 {282018,909088,F8F8F8} -> {49,66,74 / 90,107,107 / 140,148,148}.
  static const uint32_t eqIconDimPal[16] = { 0x00000000, 0xFF4A4231, 0xFF6B6B5A, 0xFF94948C, 0xFF000000,
    0xFF4A4231, 0xFF6B6B5A, 0xFF94948C, 0xFF7B7373, 0xFFE7FFFF, 0xFF73736B, 0xFF635A5A, 0xFF4A4239, 0xFF423931, 0xFF393129, 0xFF101018 };
  for (int i = 0; i < 4; i++) {
    int y = eqRowY[i];
    int rowDim = (equipSel >= 0 && i != equipSel);     // non-cursor Equip row -> dim icon + text
    const uint8_t* ic = eq[i] ? mEquipIcon(eq[i]) : NULL;   // the item's own type icon
    if (ic) mBlitIndexed(fb, ic, 8, 8, 136, y, rowDim ? eqIconDimPal : gen_opt0_pal0);   // type-icon (x136)
    char nm[16] = "";
    if (eq[i]) CtMenuItemName(h->rom, h->romLen, eq[i], nm, sizeof nm);   // C2/A6F0 -> C2/F2DC: the record as it is
                                                       //   (an empty slot's id, e.g. the confiscated 00 / 5A / 7B / 94, is all EF: blank)
    mDim = rowDim ? 2 : 0;                             // Equip: the non-cursor slots use the lighter dim2
    mText(h, fb, nm, 144, y);                          // equipped-item name (x144)
    mDim = 0;
  }
  const uint8_t* st = sh + SH_STATS;                 // stats: label column x120, right column x176, 12 px pitch
  // (under the candidate list's preview each value is the NEW one, in C2/A5E7's palette for its row)
  #define ST_NUM(i, x, y) do { mDim = mEqPrevDim(i); mStatCap(h, fb, mEqPrevOn ? mEqPrevNew[i] : st[i], kStatCap[i], x, y); \
                               mDim = 0; } while (0)
  mText(h, fb, "PWR.", 120, 132);  ST_NUM(ST_PWR, 168, 132);   // labels carry a trailing '.', except HIT;
  mText(h, fb, "SPD.", 176, 132);  ST_NUM(ST_SPD, 232, 132);   // the values are the effective stats
  mText(h, fb, "HIT", 120, 144);   ST_NUM(ST_HIT, 168, 144);
  mText(h, fb, "EV.",  176, 144);  ST_NUM(ST_EV, 232, 144);
  mText(h, fb, "MAG.", 120, 156);  ST_NUM(ST_MAG, 168, 156);
  mText(h, fb, "STAM.",176, 156);  ST_NUM(ST_STAM, 232, 156);
  mText(h, fb, "M DEF.",120, 168); ST_NUM(ST_MDEF, 232, 168);   // "M DEF." (space + trailing dot)
  #undef ST_NUM
  int xp = sh[SH_XP] | (sh[SH_XP + 1] << 8) | (sh[SH_XP + 2] << 16);
  int next = sh[SH_NEXT] | (sh[SH_NEXT + 1] << 8);
  mText(h, fb, "EXP", 120, 184);   mNumR(h, fb, xp, 232, 184);
  mText(h, fb, "NEXT",120, 192);   mNumR(h, fb, next, 232, 192);
}

// The Equip/Status party panel's 4th row (BG1 row 6): [weapon icon 0x20] attack [shield icon 0x2E] defence, the
// sheet's +0x3D / +0x3E. The Tech screen draws "MP Used" in this row instead (mTechMpUsed); the Status detail draws
// nothing here.
static const uint8_t gen_opt0_icon_def[8*8] = {   // BG1 tile 0x2E (shield), from the oracle's VRAM
  3,3,3,3,3,3,2,1, 3,2,3,2,2,3,2,1, 3,2,3,2,2,3,2,1, 3,3,3,3,3,3,2,1,
  3,2,3,2,2,3,2,1, 3,2,3,2,2,3,2,1, 1,3,3,3,3,2,1,0, 0,1,1,1,1,1,0,0 };
// A dim panel's icons: they are BG1 text tiles (palette 0) like its letters, and the ROM dims a panel by moving its
// cells to palette | 4 (C2/9E76 / C2/EC93), so the icons take CGRAM row 4 like the dim text. `pal` keeps index 0's
// transparency; the colours are ctMenuChromePal[4] (the menu's CGRAM), as 0xAABBGGRR.
static const uint32_t* mDimPal(const uint32_t* pal) {
  static uint32_t d[16];
  for (int i = 0; i < 16; i++) {
    const uint8_t* c = ctMenuChromePal[4][i];
    d[i] = (pal[i] & 0xFF000000) | ((uint32_t)c[2] << 16) | ((uint32_t)c[1] << 8) | c[0];
  }
  return d;
}
// The party panel's 4th text row at x0 = MP_X + textInset: weapon-type icon at x0+8, attack right-aligned to x0+40,
// armour icon at x0+48, defence right-aligned to x0+80 -- the ROM's tile columns 10 / 11-13 / 15 / 16-18
// (menu2_form_screen.md 4.4). The Form screen draws the same row at x0 = 72.
static void mPanelAtkDefOne(const CtMenuHost* h, uint8_t* fb, int textInset, int y, int charId, int dim) {
  const uint8_t* sh = h->mem + 0x2600 + (size_t)(charId & 7) * SH_STRIDE;
  int x0 = MP_X + textInset;
  mDim = dim;
  const uint32_t* ipal = mDim ? mDimPal(gen_opt0_pal0) : gen_opt0_pal0;  // icons dim with the text
  // C2/A216 -> C2/A1EF: `LDA $9A90 / AND #0007 / STA $0D4D / ... LDA #0020 / TSB $0D4D`, and string 0's code 07 (C2/F071)
  // writes $0D4D as the cell: tile 0x20 | the sheet's character id ($9A90 = the sheet's byte 0), the weapon id never read
  // (the Blackbird, weapons confiscated: Marle 0021 and Lucca 0022 with weapon 00, leg 125 f67400).
  const uint8_t* wic = gen_opt0_icon_tiles[charId & 7];   // (the party panel's code 07 cell)
  if (wic) mBlitIndexed(fb, wic, 8, 8, x0 + 8, y, ipal);                 // weapon icon (attack)
  mNumR(h, fb, sh[0x3D], x0 + 40, y);               // attack  (sheet +0x3D)
  mBlitIndexed(fb, gen_opt0_icon_def, 8, 8, x0 + 48, y, ipal);           // shield icon (defence)
  mNumR(h, fb, sh[0x3E], x0 + 80, y);               // defence (sheet +0x3E)
  mDim = 0;
}
static void mPanelAtkDef(const CtMenuHost* h, uint8_t* fb, int textInset, int focusChar) {
  if (!h || !h->mem) return;
  for (int row = 0; row < 3; row++) {
    CtMenuPanel p;
    if (!CtMenuPanelData(h->mem, mPanelRowSlot(h->mem, row), &p)) continue;
    mPanelAtkDefOne(h, fb, textInset, 8 + row * MP_PITCH + 40, p.charId, p.charId != focusChar);
  }
}

// ---------------------------------------------------- Equip screen (A on a party member, C2/9C29 slot select)
// C2/A38B: the slot's label = the 10-byte record C2/A3BA + slot*10, written by C2/EF65 (the 8x8 menu font) from BG1
// cell $3086 = x 24; the records carry their own spaces, so Weapon/Helmet/Armor start at x 40 and Accessory at x 24.
// menu2_equip_change.md.
static void mSlotLabel(const CtMenuHost* h, uint8_t* fb, int slot, int y) {
  if (!h || !h->rom || h->romLen < 0x2A3BA + 40 || !h->drawGlyph) return;
  if (y < mClipTop || y >= mClipBot) return;
  const uint8_t* r = CtRomPtr(h->rom, h->romLen, 0x2A3BA + (slot & 3) * 10, 10);
  for (int k = 0; k < 10; k++) {
    if (!r[k]) break;                                                   // C2/EF7E: 00 ends the string
    if (r[k] != 0xFF && r[k] != 0xEF) h->drawGlyph(fb, r[k], 24 + 8 * k, y);
  }
}
// One char panel (name/HP/MP) at the top and its ATK/DEF row, from a charId (the Equip screen shows only the picked
// member, not the party column).
static void mEquipCharPanel(const CtMenuHost* h, uint8_t* fb, int charId, int yOff, int dim) {
  const uint8_t* sh = h->mem + 0x2600 + (size_t)(charId & 7) * SH_STRIDE;
  CtMenuPanel p;                                       // build the panel from the char sheet
  p.charId = charId & 7; p.name = CtGetName(p.charId); p.lv = sh[0x12];
  p.hp = sh[3] | (sh[4] << 8); p.hpMax = sh[0x3F] | (sh[0x40] << 8);   // +0x3F (string 06)
  p.mp = sh[7] | (sh[8] << 8); p.mpMax = sh[9] | (sh[10] << 8);
  // The candidate list's preview: string 09 `goto 0114 / PAL $0D57 / NUM $9B25 f22` -- the new effective max over
  // the panel's, in C2/A61F's colour ($9B25 against $9ACF, 16-bit: 00 same / 08 higher / 1C lower).
  if (mEqPrevOn && !dim) {
    int nw = mEqPrevNew[9] | (mEqPrevNew[10] << 8), od = mEqPrevOld[9] | (mEqPrevOld[10] << 8);
    p.hpMax = nw;
    mPanelHpMaxDim = (nw == od) ? 0 : (nw > od) ? 5 : 2;
  }
  mCharPanel(h, fb, MP_X, 8 + yOff, &p, 8, dim);       // top panel (yOff animates it up on entry; dim = pushed box)
  mPanelHpMaxDim = -1;
  int y = 8 + 40 + yOff;                               // row6 = the ATK/DEF row (weapon icon + ATK, shield + DEF)
  const uint32_t* ipal = dim ? mDimPal(gen_opt0_pal0) : gen_opt0_pal0;
  const uint8_t* wic = gen_opt0_icon_tiles[charId & 7]; // the character's icon (C2/A216 -> C2/A1EF, as the party panel's)
  mDim = dim;
  if (wic) mBlitIndexed(fb, wic, 8, 8, 32, y, ipal);
  if (!dim) mDim = mEqPrevDim(7);
  mNumR(h, fb, dim ? sh[0x3D] : mEqPrevVal(sh, 7), 64, y);         // Attack (the preview's value and palette)
  mDim = dim;
  mBlitIndexed(fb, gen_opt0_icon_def,    8, 8, 72, y, ipal);
  if (!dim) mDim = mEqPrevDim(8);
  mNumR(h, fb, dim ? sh[0x3E] : mEqPrevVal(sh, 8), 104, y);        // Defence
  mDim = 0;
}
// ---- The candidate list, drawn by the ROM in both gear substates ----
// C2/A569 writes the 8 rows at $7E:4FC6 + row*0x80 (BG1 map row 7 col 3 = x 24; $7E:4E00 -> VRAM word $6800, descriptor
// $C2:FC1B) and neither substate rewrites them: the window moves. Rows at y = 108 + row*12 in substate 2, 76 + row*12
// in substate 3 (the nav graph's list cells 4..11). menu2_equip_change.md.
#define CT_MENU_EQ_LIST_Y     76   /* substate-3 row 0 (the list box top, tile row 8, + 12) */
#define CT_MENU_EQ_LIST_RISE  32   /* $FF:BEA4's 4-tile-row block copy == $0D93 0x62 -> 0x42 */
/* The substate-3 right box ends at chrome tile row 21 (y168..175), see ctMenuChromeEquipListTM. */
#define CT_MENU_EQ_LIST_DETAIL_BOT (22 * 8)
static void mEquipCandRows(const CtMenuHost* h, uint8_t* fb, const uint8_t* cand, const uint8_t* cnt,
                           int n, int cell, int scroll, int yOff, int hand) {
  if (!cand || !cnt) return;
  long rl = h->romLen; const uint8_t* rom = h->rom;
  for (int row = 0; row < 8; row++) {                       // up to eight visible rows ($0DD8 = page 8),
    int i = scroll + row;                                   //   scrolled by $0FC8
    if (i >= n) break;
    char nm[16] = ""; CtMenuItemName(rom, rl, cand[i], nm, sizeof nm);
    mText(h, fb, nm, 24, CT_MENU_EQ_LIST_Y + yOff + row * 12);   // the name only: C2/A59A draws no count ($0F62,
                                                                  //   C2/8953's, is never shown; menu_equip_list_no_count.md)
  }
  // The hand on the highlighted candidate, at its nav record: C2/A321's $FF:BE6D loads the graph $FF:B731 = a length
  // byte (0x48, twelve records) then [x, y, up, down, left, right]; cells 4-11 are the list's rows, (8, 75 + 12 * row),
  // one line above the row's text origin.
  if (hand && rom && rl > 0x3FB732L + 12 * 6) { int row = cell - scroll;
    if (row >= 0 && row < 8) { long r = 0x3FB732L + (long)(4 + row) * 6;
                               mHandCursor(h, fb, CtRomByte(rom, 0x400000L, (long)(r)), CtRomByte(rom, 0x400000L, (long)(r + 1)) + yOff); } }
}
// `stage` = where the panel's build stands. 0: the gear select (substate 2). 1: C2/A321's frame, the last of the entry
// slide -- the left column built, the right detail still the member select's, no hand, no list. 2: the next frame
// (C2/9C5E-9C67) -- the list drawn (C2/A569) and the hand on cell 0; the rows dim a frame later (C2/A3E2).
// menu2_equip_change.md.
void CtMenuRenderEquip(const CtMenuHost* h, uint8_t* fb, int charId, int slot, int stage,
                       const uint8_t* cand, const uint8_t* cnt, int n) {
  if (!h || !fb) return;
  if (slot < 0) slot = 0; else if (slot > 3) slot = 3;
  // the background (the BG2 chrome) is laid by the caller (CtMenuChrome)
  mEquipCharPanel(h, fb, charId, 0, 0);                // only the picked member's panel (others collapsed)
  // (the Equip screen has no TIME/G box, unlike the char select)
  mSlotLabel(h, fb, slot, 80);                         // the slot-type label (C2/A38B)
  // No hand here: C2/9C61 builds (C2/8953) and draws (C2/A569) the list while the cursor is on the gear rows. The list
  // is BG3, on only through HDMA channel 3, which C2/9ECD turns on from the gear select's first frame ($0D13 = 4D;
  // C2/A321 left C5): at stage 2 the rows are in VRAM but their layer is off. menu2_equip_change.md.
  if (stage == 0) mEquipCandRows(h, fb, cand, cnt, n, -1, 0, CT_MENU_EQ_LIST_RISE, 0);
  mDetailRight(h, fb, charId, stage ? -1 : slot);      // full detail, the cursor slot bright, the others dim
  if (stage != 1) mHandCursor(h, fb, 120, eqRowY[slot] - 1);   // the hand on the cursor slot's item (pitch 12)
}
// The list box's climb, substate 2 -> 3 (C2/A41A -> C2/A4AF): eight passes of C2/A518, each adding 4 to the
// offset-per-tile tables $5CC2 / $5D42 and to $96A3 and taking 4 off the band's line $96A0; then C2/A463 draws the list
// with the hand. `s` = the pass count * 4 (4..28); the background is the gear panel's chrome. menu2_equip_change.md.
static uint8_t mSlideTxt[MH * MW * 3];                  // the BG1 layer the slides move and cut per line (below)
static void mSlideTxtClear(void);
static void mSlideTxtBlit(uint8_t* fb, int srcOff, int y0, int y1);
static void mSlideTxtBlitX(uint8_t* fb, int srcOff, int y0, int y1, int x0, int x1);
void CtMenuRenderEquipListRise(const CtMenuHost* h, uint8_t* fb, int charId, int slot, int s, int gearHand) {
  if (!h || !fb) return;
  if (slot < 0) slot = 0; else if (slot > 3) slot = 3;
  if (s < 0) s = 0; else if (s > CT_MENU_EQ_LIST_RISE) s = CT_MENU_EQ_LIST_RISE;
  mChromeRowsTM(fb, ctMenuChromeEquipTM, 8, 25, 2, 13, -s, -1, 64, CT_MENU_EQUIP_MARBLE_Y);   // the column, list cleared
  // the slot-type label rides it and goes under the box line by line: the band's lines from 64 show the column, the
  // lines above show the member's box
  mSlideTxtClear(); mSlotLabel(h, mSlideTxt, slot, 80); mSlideTxtBlit(fb, s, 64, CT_MENU_EQUIP_MARBLE_Y);
  if (s < CT_MENU_EQ_LIST_RISE) {                              // (when settled the list's own render draws these
    mEquipCharPanel(h, fb, charId, 0, 0);                       //  two, once: a glyph does not clear its cell, so a
    mDetailRight(h, fb, charId, slot);                          //  second pass would leave old digits under the new)
  }                                                             // the picked member's box on top; the detail stays put
  if (gearHand) mHandCursor(h, fb, 120, eqRowY[slot] - 1);   // the gear hand (not while the list holds the cursor)
  // the description bar: the candidate list chrome's tile rows 22-25 (C2/A41A's $FF:BEEC block copy puts them there
  // from the off-screen backup), climbing from the window's bottom, its top at 176 + (32 - s); once the loop has exited
  // (s = 32) the bar has its own ramp (mWinGradEquipList)
  if (s >= CT_MENU_EQ_LIST_RISE) mChromeRowsGrad = mWinGradEquipList();
  mChromeRowsTM(fb, ctMenuChromeEquipListTM, 22, 25, 2, 29, CT_MENU_EQ_LIST_RISE - s, -1, 16, CT_MENU_EQUIP_MARBLE_Y);
  mChromeRowsGrad = 0;
}
// The candidate list with the cursor in it (substate 3): the rows risen 32 px, the hand on the highlighted row, the
// bottom bar with its line (C2/A44A -> C2/F2F3); the right-hand detail is clipped to the shortened box. The one-row
// slide (C2/EB9B + C2/EB1F) moves the rows and the incoming one (slot 8, $53C6) $0DAB px a step as one strip, cut to
// lines 72-167. menu2_equip_change.md.
#define CT_MENU_EQ_LIST_BAND0 72       /* the list's first band line (the channel-6 table: 72 lines at 1F0 first) */
static void mEqListSlideRows(const CtMenuHost* h, uint8_t* fb, const uint8_t* cand, const uint8_t* cnt, int n,
                             int scroll, int slideO) {
  long rl = h->romLen; const uint8_t* rom = h->rom;
  mListStripClear();
  int r0 = slideO > 0 ? scroll - 1 : scroll, k0 = slideO > 0 ? 0 : -1;   // Down: the old window + the new bottom row;
  for (int k = 0; k < 9; k++) {                                          //   Up: the new top row + the old window
    int i = r0 + k;
    if (i < 0 || i >= n) continue;
    char nm[16] = ""; CtMenuItemName(rom, rl, cand[i], nm, sizeof nm);
    int y = CT_MENU_EQ_LIST_Y + (k0 + k) * 12;
    mText(h, mListStrip, nm, 24, y);                                   // (C2/9F84's A59A: the name only)
  }
  mListStripBlit(fb, CT_MENU_EQ_LIST_BAND0, CT_MENU_EQ_LIST_BAND0 + 96, slideO);   // fb(y) = strip(y + $0DAB)
}
void CtMenuRenderEquipList(const CtMenuHost* h, uint8_t* fb, int charId, int gearSlot,
                           const uint8_t* cand, const uint8_t* cnt, int n, int cell, int scroll, int hand, int prev,
                           int descN, int prevId, int slideO) {
  if (!h || !fb || !cand) return;
  if (gearSlot < 0) gearSlot = 0; else if (gearSlot > 3) gearSlot = 3;
  if (prev && prevId >= 0) mEqPrevSet(h, charId, gearSlot, prevId);   // C2/A5C3's last preview (the slide skips it)
  else if (prev && cell >= 0 && cell < n) mEqPrevSet(h, charId, gearSlot, cand[cell]);   // C2/A5C3 (the cursor is live)
  mEquipCharPanel(h, fb, charId, 0, 0);                     // the picked member's panel stays on top
  mClipBot = CT_MENU_EQ_LIST_DETAIL_BOT;
  mDetailRight(h, fb, charId, gearSlot);                    // ... and so does the right-hand detail
  mClipBot = MH;
  mEqPrevOn = 0;
  if (slideO) {                                             // the strip moves; the hand stays on its nav record
    mEqListSlideRows(h, fb, cand, cnt, n, scroll, slideO);
    mEquipCandRows(h, fb, cand, cnt, 0, cell, scroll, 0, hand);
  } else mEquipCandRows(h, fb, cand, cnt, n, cell, scroll, 0, hand);
  // the bottom bar: C2/A5DF's C2/F2F3, the description of $0D77 (the last id it staged), typed by C2/FA49's string
  // task one character a frame in the VWF, as on the Item screen
  { char d[40];
    if (descN > 0 && h->mem && CtMenuEquipDesc(h->mem[0x0D77], d, sizeof d) > 0) {   // 35 + NUL
      if (descN < (int)strlen(d)) d[descN] = 0;
      if (h->vwfDraw) h->vwfDraw(fb, d, 24, 188, ctLoaderVwfTone);
      else mText(h, fb, d, 24, 188);
    } }
}

// ---- C2/A71E + C2/A7B7: the gear panel's entry slide (menu2_shell_exit.md, "The gear panel's entry slide") ----
// Each of 24 steps C2/A7B7 adds 6 to $5CC2 (the new column) and $0DAB to $5D42 (the party column, after $0D25 = (3 -
// $0412) * 8 steps) and rewrites the channel-6 BG3-V table. `k` = the steps done (1..23), `selSlot` = $0412, `dimSlot`
// = the member C2/9E76 last left bright; the caller lays the member select's chrome. mSlideTxt = a BG1 layer drawn
// apart.
static void mSlideTxtClear(void) {                      // (1,2,3) cannot be a PPU colour: (v<<3)|(v>>2) is 0 or >= 8
  for (int i = 0; i < MH * MW; i++) { mSlideTxt[i * 3] = 1; mSlideTxt[i * 3 + 1] = 2; mSlideTxt[i * 3 + 2] = 3; }
}
// fb(x, y) = the layer's (x, y + srcOff) over lines [y0, y1) and the pixels [x0, x1)
static void mSlideTxtBlitX(uint8_t* fb, int srcOff, int y0, int y1, int x0, int x1) {
  for (int y = y0 < 0 ? 0 : y0; y < y1 && y < MH; y++) {
    int sy = y + srcOff;
    if (sy < 0 || sy >= MH) continue;
    for (int x = x0 < 0 ? 0 : x0; x < x1 && x < MW; x++) {
      const uint8_t* s = mSlideTxt + ((size_t)sy * MW + x) * 3;
      if (s[0] == 1 && s[1] == 2 && s[2] == 3) continue;
      memcpy(fb + ((size_t)y * MW + x) * 3, s, 3);
    }
  }
}
// fb(x, y) = the layer's (x, y + srcOff) over lines [y0, y1) and screen columns 2-13
static void mSlideTxtBlit(uint8_t* fb, int srcOff, int y0, int y1) {
  for (int y = y0 < 0 ? 0 : y0; y < y1 && y < MH; y++) {
    int sy = y + srcOff;
    if (sy < 0 || sy >= MH) continue;
    for (int x = 16; x < 112; x++) {
      const uint8_t* s = mSlideTxt + ((size_t)sy * MW + x) * 3;
      if (s[0] == 1 && s[1] == 2 && s[2] == 3) continue;
      memcpy(fb + ((size_t)y * MW + x) * 3, s, 3);
    }
  }
}
// C2/9DAF: the incoming member's panel is written off-screen (C2/A216) and toned dim (C2/9EB0), the column block-copied
// (C2/EF05) into one strip, and each of twelve steps adds $0D22 (+-4) to the column's offset-per-tile V ($5D42), cut to
// lines 16-159. The dim, $0412 / $71, the blip and the right-hand detail (C2/A22F) wait for the twelfth step.
// menu2_equip_change.md.
void CtMenuRenderEquipMemberSlide(const CtMenuHost* h, uint8_t* fb, int oldScroll, int dir, int o, int dimRow,
                                  int handRow, int detailChar) {
  if (!h || !fb || !h->mem) return;
  int keep = mPanelScroll;
  mPanelScroll = oldScroll < 0 ? 0 : oldScroll;          // the buffer still holds the old window
  int dimChar = mRowChar(h->mem, dimRow, detailChar);
  int d = dir > 0 ? o : -o;                              // fb(y) = the strip (y + d)
  // BG2: the three boxes as C2/9E76 left them, and the incoming one (dim) past the end the column moves towards
  static uint16_t scratch[CT_MENU_CHROME_TMW * CT_MENU_CHROME_TMH];
  const uint16_t* cs = mChromeApplyCharSel(ctMenuChromeEnteredTM[0], scratch, dimRow);
  mChromeRowsTM(fb, cs, 2, 19, 2, 13, -d, -1, 16, 160);
  mChromeRowsTM(fb, cs, 2, 7, 2, 13, (dir > 0 ? 144 : -48) - d, 1, 16, 160);
  // BG1: the old window's panels and the incoming member's (row 3 below, row -1 above), drawn apart and moved
  mSlideTxtClear();
  int base = dir > 0 ? 0 : MP_PITCH;                     // (an Up's row -1 would sit above the layer: all one row lower)
  for (int row = dir > 0 ? 0 : -1; row <= (dir > 0 ? 3 : 2); row++) {
    CtMenuPanel p;
    int sl = mPanelRowSlot(h->mem, row);
    if (!CtMenuPanelData(h->mem, sl, &p)) continue;
    mCharPanel(h, mSlideTxt, MP_X, 8 + row * MP_PITCH + base, &p, 8, p.charId != dimChar);
    mPanelAtkDefOne(h, mSlideTxt, 8, 8 + row * MP_PITCH + 40 + base, p.charId, p.charId != dimChar);
  }
  mSlideTxtBlit(fb, d + base, 16, 160);
  mPanelScroll = keep;
  mTimeGoldOf(h, fb, 1);                                // (C2/9DAF's loop 29E06-29E3F yields inside the handler: C2/A22F
                                                        //  is the twelfth frame's, after the loop)
  mDetailRight(h, fb, detailChar, -1);
  if (handRow >= 0 && handRow < 3) mHandCursor(h, fb, 8, 8 + handRow * MP_PITCH + 27);
}
// C2/B5C8: the incoming member's panel into BG1 (C2/BAFC its sprite block, C2/BA2F its "MP Used"), the BG1 column
// block-copied beside it (C2/EF05 from (5,2), 10 x 18), then twelve steps of $0D22 (+-4): $0D30 -= $0D22 (the OAM Y the
// party sprites are drawn with), $0DAB, the offset-per-tile word $24 += $0D22 into $5D44 / $5DC4 (bit 13 alone: BG1,
// not BG2, so the boxes stay while the text moves), $0D95 +-1, a yield; the twelfth settles and C2/B54D goes on.
void CtMenuRenderTechMemberSlide(const CtMenuHost* h, uint8_t* fb, int oldScroll, int dir, int o, int handRow) {
  if (!h || !fb || !h->mem) return;
  int keep = mPanelScroll;
  mPanelScroll = oldScroll < 0 ? 0 : oldScroll;
  int d = dir > 0 ? o : -o;
  const uint16_t* tm = ctMenuChromeEnteredTM[2];
  // The layers' band narrows for the slide: C2/B5C8 switches the HDMA set ($0D13 = 6B), and the TM table it enables
  // shows BG1 and OBJ on lines 24-151 only (TM 17 there, 02 -- BG2 alone -- above and below, against 17 on lines 16-160
  // when settled). So lines 16-23 and 152-159 are the boxes alone, and in between the boxes carry the moved text and
  // sprites.
  const int8_t* gk = mChromeRowsGrad; mChromeRowsGrad = mWinGrad(2);   // (the Tech screen's window ramp: option 2's)
  mChromeRowsTM(fb, tm, 2, 2, 0, 31, 0, -1, 16, 24);
  mChromeRowsTM(fb, tm, 18, 19, 0, 31, 0, -1, 152, 160);
  mChromeRowsTM(fb, tm, 2, 19, 2, 14, 0, -1, 24, 152);
  mChromeRowsGrad = gk;
  // BG1 (columns 3-14: $5D44's twelve words, bit 13 = BG1 only) and the sprites ($0D30 = -d on their OAM Y) move
  // together: the old window's panels and "MP Used" and the incoming member's, drawn apart
  mSlideTxtClear();
  int base = dir > 0 ? 0 : MP_PITCH;
  for (int row = dir > 0 ? 0 : -1; row <= (dir > 0 ? 3 : 2); row++) {
    CtMenuPanel p;
    if (!CtMenuPanelData(h->mem, mPanelRowSlot(h->mem, row), &p)) continue;
    mCharPanel(h, mSlideTxt, MP_X, 8 + row * MP_PITCH + base, &p, 24, 0);
    mText(h, mSlideTxt, "MP Used", 40, 8 + row * MP_PITCH + 40 + base);
    mBlitPartySpr(h, mSlideTxt, p.charId, MP_SPR_CX_TECH, 56 + row * MP_PITCH + base, 0);
  }
  mSlideTxtBlitX(fb, d + base, 24, 152, 16, 120);
  mPanelScroll = keep;
  if (handRow >= 0 && handRow < 3) mHandCursor(h, fb, 8, 8 + handRow * MP_PITCH + 27);
}
void CtMenuRenderEquipEntry(const CtMenuHost* h, uint8_t* fb, int selSlot, int dimSlot, int k) {
  if (!h || !fb || !h->mem) return;
  if (selSlot < 0) selSlot = 0; else if (selSlot > 2) selSlot = 2;
  if (k < 1) k = 1; else if (k > 24) k = 24;
  int selChar = mRowChar(h->mem, selSlot, h->mem[0x2980] & 7);          // (rows of the member window)
  int dimChar = (dimSlot >= 0 && dimSlot < 3) ? mRowChar(h->mem, dimSlot, selChar) : selChar;
  int b26 = 6 * k;                                      // $26
  int b24 = 0x30 - 6 * k; if (b24 < 0) b24 = 0;         // $24
  int b22 = 0x90 - (6 * k > 0x30 ? 6 * k - 0x30 : 0);   // $22
  int push = (3 - selSlot) * 8;                         // $0D25
  int d = k > push ? 6 * (k - push) : 0;                // $5D42 - 0x61FF
  int topA = 16 + b22 + b24;                            // the $26 band's first line (= 208 - 6k)
  // the member select as it stands, without its hand
  mPartyPanels(h, fb, 8, dimChar);
  mPanelAtkDef(h, fb, 8, dimChar);
  mTimeGoldOf(h, fb, 1);                                // (C2/A71E's steps run no C2/F28D: the cells of the last select frame)
  mDetailRight(h, fb, selChar, -1);
  if (d > 0) {                                          // the party column, lines 16 .. 16+$22: its own map d lines down
    static uint16_t scratch[CT_MENU_CHROME_TMW * CT_MENU_CHROME_TMH];
    const uint16_t* cs = mChromeApplyCharSel(ctMenuChromeEnteredTM[0], scratch, dimSlot);
    mChromeRowsTM(fb, cs, 2, 19, 2, 13, -d, -1, 16, 16 + b22);
    mSlideTxtClear();
    mPartyPanels(h, mSlideTxt, 8, dimChar);
    mPanelAtkDef(h, mSlideTxt, 8, dimChar);
    mSlideTxtBlit(fb, d, 16, 16 + b22);
  }
  // the new column: BG2 rows 40-57 = the built panel's rows 8-25, BG1 = "Weapon" alone
  mChromeRowsTM(fb, ctMenuChromeEquipTM, 8, 25, 2, 13, topA - 64, -1, topA, topA + b26);
  mSlideTxtClear();
  mSlotLabel(h, mSlideTxt, 0, 80);                      // string 7 at (5,42) = the Weapon record's cells from column 3
  mSlideTxtBlit(fb, 64 - topA, topA, topA + b26);
}
// ---- C2/A85C: the way back, the entry slide run the other way (menu2_shell_exit.md, "The gear panel's way back") ----
// After the setup frame ($5CC2 = 0x60FF, $5D42 = 0x6000 | (48 * $0412 - 1)), 24 steps (C2/A970): $5CC2 -= 6, $5D42 -=
// $0DAB (6 for $0D25 = 8 * $0412 steps), the gear column cut at line 207. `j` = the steps done (0 = the setup frame ..
// 23; the 24th is also C2/A2CD's rebuild, drawn as the member select).
void CtMenuRenderEquipExit(const CtMenuHost* h, uint8_t* fb, int charId, int slot, int selSlot, int j) {
  if (!h || !fb || !h->mem) return;
  if (slot < 0) slot = 0; else if (slot > 3) slot = 3;
  if (selSlot < 0) selSlot = 0; else if (selSlot > 2) selSlot = 2;
  if (j < 0) j = 0; else if (j > 24) j = 24;
  int selChar = mRowChar(h->mem, selSlot, h->mem[0x2980] & 7);          // (rows of the member window)
  int push = 8 * selSlot;                               // $0D25 when $0412 != 0 ($0DAB = 6 for those steps)
  int d = selSlot ? 48 * selSlot - 6 * (j < push ? j : push) : 0;   // ($5D42 & 0x1FF) + 1
  int b22 = 0x30 + 6 * j;                               // $22
  int topA = 16 + b22;                                  // the 0x1D0 band's first line
  mDetailRight(h, fb, charId, slot);                    // (the caller laid the gear panel's chrome)
  // the party column: BG2 rows 2-25 as BE5B + C2/9E76 left them
  static uint16_t tm[CT_MENU_CHROME_TMW * CT_MENU_CHROME_TMH];
  memcpy(tm, ctMenuChromeEquipTM, sizeof tm);
  for (int r = 8; r <= 25; r++)
    for (int c = 2; c < 14; c++) tm[r * CT_MENU_CHROME_TMW + c] = tm[(2 + (r - 2) % 6) * CT_MENU_CHROME_TMW + c];
  for (int k = 0; k < 3; k++)                           // C2/9E76 over panels 0-2 (rows 2-19), BG1 and BG2
    for (int r = 2 + 6 * k; r < 8 + 6 * k; r++)
      for (int c = 2; c < 14; c++) {
        uint16_t w = tm[r * CT_MENU_CHROME_TMW + c];
        int attr = ((w >> 8) & 0x0F) | (k == selSlot ? 0x00 : 0x10);
        tm[r * CT_MENU_CHROME_TMW + c] = (uint16_t)((w & 0x00FF) | (attr << 8));
      }
  mChromeRowsTM(fb, tm, 2, 25, 2, 13, -d, -1, 16, topA);
  mSlideTxtClear();
  mPartyPanels(h, mSlideTxt, 8, selChar);
  mPanelAtkDef(h, mSlideTxt, 8, selChar);
  mTimeGoldOf(h, mSlideTxt, 1);                         // (the cells of before the gear panel: C2/A85C runs no C2/F28D.
                                                        //  Playthrough leg 92 f31224-31229: 05:04 slides up 57 frames
                                                        //  after the clock's 05:05, which the landing's rebuild draws)
  mSlideTxtBlit(fb, d, 16, topA);
  // the gear column: BG2 rows 40-57, BG1 rows 41-42 = C2/A38B's copy of the label rows 9-10
  mChromeRowsTM(fb, ctMenuChromeEquipTM, 8, 25, 2, 13, topA - 64, -1, topA, CT_MENU_EQUIP_MARBLE_Y);
  mSlideTxtClear();
  mSlotLabel(h, mSlideTxt, slot, 80);
  mSlideTxtBlit(fb, 64 - topA, topA, CT_MENU_EQUIP_MARBLE_Y);
}

// ---------------------------------------------------- Screen 5 = Form / party exchange (C2/C621)
// `cursor` = the slot the hand rests on ($0054); `picked` = the first-picked slot (-1 = none). C2/C649 starts the
// cursor on the first cell of C2/CD2B's array that is neither locked (0x40) nor empty (0x80): `LDA $0F02,X / AND #C0 /
// BNE ->loop / STX $54`. menu2_form_screen.md.
int CtMenuFormEntryCell(const uint8_t* mem, const uint8_t* glb) {
  uint8_t fp[9];
  CtMenuFormPanels(mem, glb, fp);
  for (int k = 0; k < 3; k++) if (!(fp[k] & 0xC0)) return k;
  return 0;
}
// ---------------------------------------------------- Screen 7 = the exchange with reserves (C2/C7A6)
// Menu mode 5 (C2/808F[5] = $07): the field's Y at storyline >= 0x49 (C0/1985 -> C0/19CE) and the script op `C8 00`
// (C0/0D04 -> C0/19C7). The Form's machinery (C2/C6B9, C2/C805, C2/C70C) run with $0D36 = $71 = 0, on the menu's WRAM
// (menu2_form_screen.md 2.3-2.11).

// C2/CD2B: `$0F02..$0F0A = 80`, `STZ $0F0B`; the actives compacted from $0F02 (`slot | 40` when $7F01DF & FF/F9BB[id]
// locks the character, which also takes it out of $0F0B); with $0D36 = 0 the reserves $2983..$2988 compacted from $0F05
// and their count in $0F0C (C2/CD72-CD96). With $0D36 != 0 the reserve scan is skipped and $0F0C is left alone.
void CtMenuExchRoster(uint8_t* mem, const uint8_t* glb) {
  if (!mem) return;
  for (int i = 0; i < 9; i++) mem[0x0F02 + i] = 0x80;             // 2CD2E-2CD3D
  mem[0x0F0B] = 0; mem[0x0F0C] = 0;                                // 2CD40 STZ $0F0B (16-bit: $0F0C too)
  int y = 0;
  for (int x = 0; x < 3; x++) {                                    // 2CD45-2CD70
    uint8_t a = mem[0x2980 + x];
    if (a & 0x80) continue;                                        // 2CD4F BMI
    mem[0x0F0B]++;                                                 // 2CD51
    uint8_t v = (uint8_t)x;
    if (glb && (glb[0x01DF] & MFORM_LOCKMASK(a))) { mem[0x0F0B]--; v |= 0x40; }   // 2CD55-2CD62
    mem[0x0F02 + y++] = v;                                         // 2CD64-2CD69
  }
  if (mem[0x0D36]) return;                                         // 2CD72 LDA $0D36 / BNE ->2CD99
  int r = 0;
  for (int x = 3; x < 9; x++) {                                    // 2CD7D-2CD90
    if (mem[0x2980 + x] & 0x80) continue;                          // 2CD84 BMI
    mem[0x0F05 + r++] = (uint8_t)x;                                // 2CD86-2CD8C (`ORA $00`, $00 = 0 on this entry)
  }
  mem[0x0F0C] = (uint8_t)r;                                        // 2CD96 STY $0F0C
}
// C2/C649 (screen 7 enters it with X = 0, C2/C7BE): the first panel entry that is neither locked nor empty, over all
// nine (with every active member locked the hand starts on the reserve column), then both picks to FF and `INC $68`.
void CtMenuExchEntry(uint8_t* mem) {
  if (!mem) return;
  int x = 0;
  while (x < 9 && (mem[0x0F02 + x] & 0xC0)) x++;                  // 2C648-2C64E
  mem[0x0054] = (uint8_t)(x < 9 ? x : 0);                          // 2C650 STX $54
  mem[0x0F00] = 0xFF; mem[0x0F01] = 0xFF;                          // 2C652-2C657
}
// The screen's setup list copies the cursor graph $FF:B77A (a length byte 2A, then seven 6-byte cells: hand X, hand Y,
// up, down, left, right; bit 7 of a neighbour = "ran off the reserve list") to $7E:9380 verbatim. The X menu's Form
// overwrites the hand X with 38 (C2/CB18); screen 7 keeps the table's 08 / E8.
void CtMenuExchGraph(uint8_t* mem, const uint8_t* rom, long romLen) {
  if (!mem || !rom || romLen < 0x3FB77A + 43) return;
  CtRomCopy(mem + 0x9380, rom, romLen, 0x3FB77B, 42);
}
// The exchange's BG3 wave: C2/CE86 runs `JSL FF/F677` (C3/0002 unpacks $FF:E8DC to $7E:B000, the map at $7E:4E00 from
// $FF:F6F2, $0D0E = 01FF) and queues the uploads (C2/CE96, $FF:FC14); C2/CE9D spawns the task C2/CECE, `JSL FF/F716`
// every second frame. HOFS comes by HDMA from $9240 + 2 * (y & 15). menu2_form_screen.md 2.11.
void CtMenuExchWaveInit(uint8_t* m, const uint8_t* rom, long romLen) {
  if (!m || !rom || romLen < 0x3FF7D8) return;
  { static uint8_t out[0x10000]; size_t n = ct_lz_decompress_bounded(rom, (size_t)romLen, out, sizeof out, 0x3FE8DC);
    if (n > 0x5000) n = 0x5000;
    memcpy(m + 0xB000, out, n); }                                  // 3FF678-3FF690 JSL C3/0002
  m[0x0D0E] = 0xFF; m[0x0D0F] = 0x01;                              // 3FF694-3FF697
  int y = 0x4E00;
  for (int k = 0; k < 6; k++) {                                    // 3FF69A-3FF6CA
    int row = y, v = CtRomByte(rom, 0x400000L, (long)(0x3FF6F2 + 2 * k)) | (CtRomByte(rom, 0x400000L, (long)(0x3FF6F3 + 2 * k)) << 8);
    for (int i = 0; i < 16; i++, v++, y += 2) { m[y] = (uint8_t)v; m[y + 1] = (uint8_t)(v >> 8); }
    for (int i = 0; i < 0x20; i++) m[y + i] = m[row + i];          // 3FF6BA-3FF6BF MVN, $20 bytes
    y += 0x20;
  }
  for (int i = 0; i < 0x680; i++) m[0x4F80 + i] = m[0x4E00 + i];   // 3FF6CC-3FF6D5: byte by byte, over itself
  CtRomCopy(m + 0x94B0, rom, romLen, 0x3FF706, 16);                          // 3FF6D8-3FF6E1
  CtRomCopy(m + 0x9100, rom, romLen, 0x3FF6FE, 8);                           // 3FF6E4-3FF6ED
  m[0x0F10] = 0; m[0x0F11] = 0;                                    // 2CEA8 STZ $0F10 (16-bit)
  CtRomCopy(m + 0x0F12, rom, romLen, 0x3FD57A, 12);                          // 2CEB4-2CEBD MVN $7E,$FF
}
// The prompt's text (C2/C9E5): string 4, or 5 when $0D7C is set, of the table $FF:CF3B, drawn by C2/F905 through the
// VWF (C2/57DF / C2/5823) into the strip $7E:5E00 and laid by C2/FBB4 at BG1 (6, 21) and (6, 23). The prompt's figure:
// C2/F422 record 0x48 of the type-1 table ($E4:F000 header index 0x4F) at y 202, x 32, attr 20 (C2/F871).
// menu2_form_screen.md.
#define MEXCH_FIG_SPR 0x4F
static int mExchFigOn;
void CtMenuExchFigure(int on) { mExchFigOn = on; }
void CtMenuExchPrompt(uint8_t* m, const uint8_t* rom, long romLen) {
  if (!m || !rom || romLen < 0x3FD010) return;
  memset(m + 0x5E00, 0, 0x800);                                    // (the strip as the init left it: zero)
  m[0x020C] = (m[0x0D7C] | m[0x0D7D]) ? 5 : 4;                     // 2CA72-2CA7B
  m[0x0DC5] = 0x00; m[0x0DC6] = 0x5E;                              // 2CA7E-2CA81
  m[0x020D] = 0x3B; m[0x020E] = 0xCF; m[0x020F] = 0xFF;            // 2CA84-2CA8C
  m[0x0214] = 0x81;                                                // 2F905-2F911 (C2/F905: LDA #81)
  m[0x0210] = m[0x0DC5]; m[0x0211] = m[0x0DC6]; m[0x0212] = 0x7E;  // 2F914-2F91C
  CtVwfBegin(m, rom, romLen);                                      // 2F91F JSL C2/0003
  for (int guard = 0; guard < 16; guard++) {
    m[0x0213] = 0x20;                                              // 2F923-2F925
    if (CtVwfRun(m, rom, romLen) < 0) break;                       // 2F928 JSL C2/0009
    if (m[0x0215] != 5) break;                                     // 2F92C-2F931
    m[0x0211] = (uint8_t)(m[0x0211] + 4);                          // 2F933-2F93F
  }
  static const struct { int x, a; } lines[2] = { { 0x334C, 0x0100 }, { 0x33CC, 0x0121 } };   // 2CABA-2CACF
  for (int l = 0; l < 2; l++) {                                    // C2/FBB4
    int x = lines[l].x, a = lines[l].a;
    for (int k = 0; k < 8; k++, x += 2) {
      int v = a & 0x33EF, u = v | 0x10;
      m[x] = (uint8_t)v; m[x + 1] = (uint8_t)(v >> 8); m[x + 0x40] = (uint8_t)u; m[x + 0x41] = (uint8_t)(u >> 8);
      a = (u + 1) & 0xFFEF;
    }
  }
}
// FF/F716, one step of the task: `$0F10`, `$0F11` up (8-bit); every fourth (`$0F11 & 3` = 0) `$0D0C` up, `$0D0E` down and
// `$0F10` back by two (all 8-bit). Then 16-bit: `$00 = $0D0C`, X = `($0F10 * 2) & 3E` -- the `ASL` leaving bit 15 of the word
// in the carry -- Y = `$51`, and while Y < $20: `$9240,Y = $FF:F759,X + $00 + C` (the first sum takes the ASL's carry, the rest
// the CPY's clear one), X += 4, Y += 2.
void CtMenuExchWaveTick(uint8_t* m, const uint8_t* rom, long romLen) {
  if (!m || !rom || romLen < 0x3FF7D8) return;
  m[0x0F10]++; m[0x0F11]++;                                        // 3FF719-3FF71C
  if (!(m[0x0F11] & 3)) { m[0x0D0C]++; m[0x0D0E]--; m[0x0F10] -= 2; }   // 3FF71F-3FF72F
  int base = m[0x0D0C] | (m[0x0D0D] << 8);                         // 3FF734-3FF737
  int w = m[0x0F10] | (m[0x0F11] << 8), c = (w >> 15) & 1;         // 3FF739-3FF73C ASL A
  int x = (w << 1) & 0x3E, y = m[0x0051] | (m[0x0052] << 8);       // 3FF73D-3FF741
  while (y < 0x20) {                                               // 3FF743-3FF755
    int v = (CtRomByte(rom, 0x400000L, (long)(0x3FF759 + x)) | (CtRomByte(rom, 0x400000L, (long)(0x3FF75A + x)) << 8)) + base + c;
    m[0x9240 + y] = (uint8_t)v; m[0x9241 + y] = (uint8_t)(v >> 8);
    c = 0; x += 4; y += 2;
  }
}
// The table the picture reads: the HDMA reads $9240 while the frame is drawn, after this frame's main thread has
// stepped the task; the rest of the picture is what its NMI uploaded. So BG3's HOFS comes from the step the next frame
// makes when one is due (CtMenuExchWaveNext, from field.c's schedule of the task). menu2_form_screen.md.
static int mExchWaveNext;
void CtMenuExchWaveNext(int due) { mExchWaveNext = due; }
static void mExchWaveTable(const uint8_t* m, const uint8_t* rom, long romLen, uint8_t* out) {
  memcpy(out, m + 0x9240, 32);
  if (!mExchWaveNext || !rom || romLen < 0x3FF7D8) return;
  uint8_t f10 = (uint8_t)(m[0x0F10] + 1), f11 = (uint8_t)(m[0x0F11] + 1), d0c = m[0x0D0C];   // FF/F716 on copies
  if (!(f11 & 3)) { d0c++; f10 -= 2; }
  int base = d0c | (m[0x0D0D] << 8), w = f10 | (f11 << 8), c = (w >> 15) & 1;
  int x = (w << 1) & 0x3E, y = m[0x0051] | (m[0x0052] << 8);
  while (y < 0x20) {
    int v = (CtRomByte(rom, 0x400000L, (long)(0x3FF759 + x)) | (CtRomByte(rom, 0x400000L, (long)(0x3FF75A + x)) << 8)) + base + c;
    out[y] = (uint8_t)v; out[y + 1] = (uint8_t)(v >> 8);
    c = 0; x += 4; y += 2;
  }
}
// C2/C9AE, the re-drive when the landed entry is not selectable: a Left/Right press hops to the other column when the
// side it is on has nobody selectable (`$0F0B` / `$0F0C` = 0); otherwise the graph is walked once more along Up (bit 3
// of $5A) or Down (anything else, Left/Right included): C2/C9CD-C9E0.
static void mExchRedrive(uint8_t* m) {
  if (m[0x5A] & 0x03) {                                            // 2C9AE-2C9B2
    if (m[0x54] < 3) { if (!m[0x0F0B]) { m[0x54] = (uint8_t)(m[0x54] + 3); return; } }   // 2C9B4-2C9CA
    else             { if (!m[0x0F0C]) { m[0x54] = (uint8_t)(m[0x54] - 3); return; } }   // 2C9C3-2C9CA
  }
  int c = m[0x54] & 0x0F; if (c > 6) c = 6;                        // 2C9CD JSR C2/EA27: X = cell * 6
  uint8_t v = (m[0x5A] & 0x08) ? m[0x9382 + c * 6] : m[0x9383 + c * 6];   // 2C9D2-2C9E0
  m[0x54] = (uint8_t)(v & 0x0F);
}
// C2/E9E2 + C2/C805, one call per input frame: `dir` = the auto-repeat byte $F5 (bit 0 R, 1 L, 2 D, 3 U). E9E2 moves
// $54 over the graph ($81 = the old cell; a neighbour with bit 7 sets $5A bit 7); C805 scrolls the reserves (C2/C85B),
// re-drives while the entry is locked or empty (C2/C819, C2/C9AE) and sets $0F0D, $7F, $56. Returns 1 when the cursor
// moved. menu2_form_screen.md.
int CtMenuExchMove(uint8_t* m, int dir) {
  if (!m) return 0;
  m[0x81] = m[0x54];                                               // 2E9E5
  m[0x0D1E] = 0x80;                                                // 2E9E9
  m[0x5A] = (uint8_t)(dir & 0x0F);                                 // 2E9F0 LDA $F5 / STA $5A
  int x = 0;
  while (x < 4 && !((dir >> x) & 1)) x++;                          // 2E9F4-2E9FA
  if (x < 4 && !m[0x0D1F]) {                                       // 2E9FE-2EA04
    m[0x0D1E] = (uint8_t)x;
    int c = m[0x54] & 0x0F; if (c > 6) c = 6;
    m[0x55] = m[0x54];                                             // 2EA0C
    static const int off[4] = { 5, 4, 3, 2 };                      // 2EA1F: EA45 R, EA40 L, EA3B D, EA36 U
    uint8_t v = m[0x9380 + c * 6 + off[x]];
    m[0x54] = v;                                                   // 2EA48
    if (v & 0x80) { m[0x5A] |= 0x80; m[0x54] &= 0x7F; }            // 2EA4A-2EA50
  }
  m[0x0D1F] = 0;                                                   // 2EA1A
  CtMenuExchValidate(m);
  return m[0x81] != m[0x54];
}
// C2/C805 alone: what the screen's build (C2/CAF3) runs on the entry cell, with no move before it.
void CtMenuExchValidate(uint8_t* m) {
  if (!m) return;
  m[0x0D9E] = 0;                                                   // 2C808
  if (m[0x0F0C] >= 5 && (m[0x5A] & 0x80)) {                        // 2C80B-2C816: C2/C85B
    if (m[0x5A] & 0x08) {                                          //   Up off the top of the reserve column
      m[0x54] = 3;
      if (m[0x80]) { m[0x80]--; m[0x0D9E] = 0xD0; }                //   (C2/C8BA's redraw is the picture's)
    } else {                                                       //   Down off its bottom
      int lim = m[0x0F0C] - 3;
      m[0x54] = 6;
      if (m[0x80] + 1 < lim) { m[0x80]++; m[0x0D9E] = 0x30; }
    }
  }
  uint8_t e;
  for (int guard = 0; ; guard++) {                                 // 2C819-2C83B
    if (!(m[0x0F0B] | m[0x0F0C])) { m[0x54] = 0; e = 0x40; break; }
    int k = m[0x54] < 3 ? m[0x54] : m[0x54] + m[0x80];
    e = (k < 9) ? m[0x0F02 + k] : 0x80;
    if (!(e & 0xC0) || guard > 16) break;
    mExchRedrive(m);
  }
  m[0x0F0D] = e;                                                   // 2C83D
  m[0x0D13] &= (uint8_t)~0x04;                                     // 2C843 TRB $0D13
  m[0x56] = 0; m[0x7F] = m[0x54];                                  // 2C848-2C84C
  if (m[0x54] >= 3) m[0x56] = 1;                                   // 2C84E-2C852
}
// C2/C674 (screen 7's A, C2/C7F7: refused while $0F0D carries the lock bit): the first pick. $0DA8 = the scroll, $54 =
// $0D9C = $7F, $0F00 = $0F0D. Returns 0 when refused (no blip: C2/C7FA's BVS goes straight to the RTS).
int CtMenuExchPick(uint8_t* m) {
  if (!m || (m[0x0F0D] & 0x40)) return 0;                          // 2C7F7 BIT $0F0D / BVS
  m[0x0DA8] = m[0x80];                                             // 2C677
  m[0x54] = m[0x7F]; m[0x0D9C] = m[0x7F];                          // 2C67C-2C680
  m[0x0F00] = m[0x0F0D];                                           // 2C6A8-2C6AB
  return 1;
}
// C2/C6D0 + C2/C6DE-C70A (the second-pick substate, C2/C6B9, shared with the Form screen): A on a selectable entry
// stores it in $0F01 and runs the swap C2/C70C over $2980..$2988 (then C2/816A, C2/CD2B -- the roster rebuilt from the
// new party -- and the panels' redraw); A on a locked one, or B, cancels. Either way the picks go back to FF and the
// cursor to $7F. Returns 1 when the swap ran.
int CtMenuExchSecond(uint8_t* m, const uint8_t* glb, int a) {
  if (!m) return 0;
  int swapped = 0;
  if (a && !(m[0x0F0D] & 0x40)) {                                  // 2C6D0 BIT $0F0D / BVS ->2C6DE
    m[0x0F01] = m[0x0F0D];                                         // 2C6D5
    int i = m[0x0F00] & 0x3F, j = m[0x0F01] & 0x3F;
    CtMenuFormSwap(m, i, j);                                       // 2C70F-2C722
    CtMenuRosterLists(m);                                          // 2C725 JSR C2/816A
    CtMenuExchRoster(m, glb);                                      // 2C77C JSR C2/CD2B
    swapped = 1;
  }
  m[0x54] = m[0x7F];                                               // 2C6E1
  m[0x0F00] = 0xFF; m[0x0F01] = 0xFF;                              // 2C6EA-2C6EF
  return swapped;
}

// Screen $07's picture, from the menu's WRAM: BG2 the captured chrome (ctMenuChromeExchTM) under the ramp of list 0
// with C2/CC4F's dim on the three active panels; BG1 each panel at C2/C784's (column, row); OBJ the members at
// C2/CDE3's places (C2/CE6E), the hand at cell $54 and the picked cell's second hand ($0D9C); BG3 the wave; the
// prompt's text and figure. menu2_form_screen.md; tools/menu_exchange_pic_cmp.py compares it with the oracle's.
void CtMenuRenderExchange(const CtMenuHost* h, uint8_t* fb, int pickBlink) {
  if (!h || !fb || !h->mem) return;
  const uint8_t* m = h->mem;
  { static uint16_t scratch[CT_MENU_CHROME_TMW * CT_MENU_CHROME_TMH];
    memcpy(scratch, ctMenuChromeExchTM, sizeof scratch);
    for (int r = 0; r < 3; r++) {
      int dim = (m[0x0F02 + r] & 0xC0) != 0;                          // 2CC7B AND #00C0
      for (int ty = 2 + 6 * r; ty < 8 + 6 * r; ty++)
        for (int tx = 2; tx <= 15; tx++) {
          uint16_t* e = &scratch[ty * CT_MENU_CHROME_TMW + tx];
          int t = *e & 0x3FF;
          if (!((t >= 0x3DC && t <= 0x3EF) || (t >= 0x300 && t <= 0x313))) continue;
          *e = (uint16_t)((*e & ~0x1C00) | (dim ? (4 << 10) : 0));
        }
    }
    static uint8_t zero[MW * MH];
    memset(zero, 1, sizeof zero); mChromeZero = zero;            // (a cell BG2 does not draw is transparent too)
    mChromeTMPal2L(fb, scratch, 0, ctMenuChromePal, mWinGrad(0), 0);
    mChromeZero = NULL;
    // BG3, the wave (CtMenuExchWaveInit / Tick), where BG2's windows leave colour 0. Its map $7E:4E00 (32 x 32, VRAM
    // $6800), its 2bpp characters $7E:B000 (VRAM $7000), CGRAM from $7E:9480; line y at VOFS $0D0E + 1 and HOFS
    // $9240[y & 15] (the HDMA). (TMW = 04 masks BG3 by window 2 alone, which is empty here, 255..0; window 1, 16..239,
    // is the colour math's.)
    if (m[0x0D0E] | m[0x0D0F]) {
      int vofs = (m[0x0D0E] | (m[0x0D0F] << 8)) & 0x3FF;
      uint8_t tbl[32]; mExchWaveTable(m, h->rom, h->romLen, tbl);    // (the HDMA's table: the next main-thread step's)
      for (int y = 0; y < MH; y++) {
        int hofs = (tbl[2 * (y & 15)] | (tbl[2 * (y & 15) + 1] << 8)) & 0x3FF;
        int by = (y + 1 + vofs) & 0xFF;                               // (the PPU fetches line y + 1 of the BG)
        for (int x = 0; x < MW; x++) {
          if (!zero[y * MW + x]) continue;
          uint8_t* d = fb + (y * MW + x) * 3;
          d[0] = d[1] = d[2] = 0;                                       // the backdrop (CGRAM 0) unless BG3 has a colour here
          int bx = (x + hofs) & 0xFF;
          int e = m[0x4E00 + ((by >> 3) * 32 + (bx >> 3)) * 2] | (m[0x4E01 + ((by >> 3) * 32 + (bx >> 3)) * 2] << 8);
          int t = e & 0x3FF, pl = (e >> 10) & 7, fx = bx & 7, fy = by & 7;
          if (e & 0x4000) fx = 7 - fx;
          if (e & 0x8000) fy = 7 - fy;
          if (t * 16 + 16 > 0x5000) continue;
          const uint8_t* g = m + 0xB000 + t * 16 + fy * 2;
          int ci = ((g[0] >> (7 - fx)) & 1) | (((g[1] >> (7 - fx)) & 1) << 1);
          if (!ci) continue;
          int cw = m[0x9480 + (pl * 4 + ci) * 2] | (m[0x9481 + (pl * 4 + ci) * 2] << 8);
          int r5 = cw & 31, g5 = (cw >> 5) & 31, b5 = (cw >> 10) & 31;
          d[0] = (uint8_t)((r5 << 3) | (r5 >> 2)); d[1] = (uint8_t)((g5 << 3) | (g5 >> 2)); d[2] = (uint8_t)((b5 << 3) | (b5 >> 2));
        }
      }
    } }
  // BG1, the prompt's text (CtMenuExchPrompt): the map buffer's cells (6..13, 21..24) whose tile is the strip's
  // ($0100-$013F, $7E:5E00 + 32 per tile, 4bpp), in BG1's palette (CGRAM 0 on: the menu's palettes).
  for (int r = 21; r <= 24; r++)
    for (int c = 6; c <= 13; c++) {                                   // (the cells C2/FBB4 lays; the init cleared the rest)
      int e = m[0x2E00 + (r * 32 + c) * 2] | (m[0x2E01 + (r * 32 + c) * 2] << 8), t = e & 0x3FF, pl = (e >> 10) & 7;
      if (t < 0x100 || t >= 0x140) continue;
      const uint8_t* g = m + 0x5E00 + (t - 0x100) * 32;
      for (int yy = 0; yy < 8; yy++)
        for (int xx = 0; xx < 8; xx++) {
          int fy = (e & 0x8000) ? 7 - yy : yy, fx = (e & 0x4000) ? xx : 7 - xx;
          int ci = ((g[fy * 2] >> fx) & 1) | (((g[fy * 2 + 1] >> fx) & 1) << 1) | (((g[16 + fy * 2] >> fx) & 1) << 2) |
                   (((g[17 + fy * 2] >> fx) & 1) << 3);
          if (!ci) continue;
          uint8_t* d = fb + ((r * 8 + yy) * MW + c * 8 + xx) * 3;
          memcpy(d, ctMenuChromePal[pl][ci], 3);
        }
    }
  if (mExchFigOn && h->anySprFrame) {                                  // OBJ, priority 2: over BG1 and BG2 (CtMenuExchFigure)
    int cx = 0, cy = 0; const uint8_t* b = h->anySprFrame(MEXCH_FIG_SPR, 0, &cx, &cy);
    if (b) {
      int bw = b[0], bh = b[1], x0 = 32 - CT_SPR_OX + cx, y0 = 202 - CT_SPR_OY + cy;
      for (int yy = 0; yy < bh; yy++)
        for (int xx = 0; xx < bw; xx++) {
          const uint8_t* s = b + 2 + ((size_t)yy * bw + xx) * 4;
          int px = x0 + xx, py = y0 + yy;
          if (!s[3] || px < 0 || px >= MW || py < 0 || py >= MH) continue;
          memcpy(fb + (py * MW + px) * 3, s, 3);
        }
    }
  }
  for (int r = 0; r < 3; r++) {                                       // the actives, C2/C784 column 3
    uint8_t e = m[0x0F02 + r];
    if (e & 0x80) continue;
    CtMenuPanel p;
    if (!CtMenuPanelData(h->mem, e & 0x3F, &p)) continue;
    int y = 8 + r * MP_PITCH, dim = (e & 0x40) ? 1 : 0;
    mCharPanel(h, fb, MP_X, y, &p, 3 * 8 - MP_X, dim);
    mPanelAtkDefOne(h, fb, 3 * 8 - MP_X, y + 40, p.charId, dim);
    mBlitPartySpr(h, fb, p.charId, 116, 56 + r * MP_PITCH, dim);    // C2/CE6E[0 + 2r]
  }
  for (int k = 0; k < 4; k++) {                                       // the reserves, column 0x13, from the scroll
    int ix = m[0x80] + k;
    if (ix >= 6) break;
    uint8_t e = m[0x0F05 + ix];
    if (e & 0x80) continue;
    CtMenuPanel p;
    if (!CtMenuPanelData(h->mem, e & 0x3F, &p)) continue;
    int y = 8 + k * MP_PITCH;
    mCharPanel(h, fb, MP_X, y, &p, 0x13 * 8 - MP_X, 0);
    mPanelAtkDefOne(h, fb, 0x13 * 8 - MP_X, y + 40, p.charId, 0);
    mBlitPartySpr(h, fb, p.charId, 140, 56 + k * MP_PITCH, 0);      // C2/CE6E[6 + 2k]
  }
  // The hand: the graph's (x, y), H-flipped on the reserve column ($56 != 0: C2/E964-E977 `LDA #40 / TSB $0773`). The
  // picked cell's second hand keeps the word of the pick (C2/8A31 -> $0DA1, C2/8A8B -> $0776). It is the OAM entry
  // behind the cursor's ($0774 after $0770), so it is drawn first. menu2_form_screen.md.
  if (m[0x0F00] != 0xFF && pickBlink) {
    int pc = m[0x0D9C] & 0x0F; if (pc > 6) pc = 6;
    mHandFlip = pc >= 3;
    mHandCursor(h, fb, m[0x9380 + pc * 6] + 2, m[0x9381 + pc * 6] - 1);
  }
  int c = m[0x54] & 0x0F; if (c > 6) c = 6;
  mHandFlip = m[0x56] != 0;
  mHandCursor(h, fb, m[0x9380 + c * 6], m[0x9381 + c * 6]);
  mHandFlip = 0;
}

void CtMenuRenderForm(const CtMenuHost* h, uint8_t* fb, int cursor, int picked, const uint8_t* panel9,
                      int pickBlink) {
  if (!h || !fb) return;
  // the background (the BG2 chrome) is laid by the caller (CtMenuChrome)
  // The Form frame is the ribbon's opt-4 hover minus the icon box. The panel text starts at x 72 (tile col 9) on every
  // panel, the hand left of it. C2/CC4F dims the rows whose $0F02,X entry is locked (bit 6) or empty (bit 7); the array
  // is compacted (C2/CD2B), so row r shows roster slot panel9[r] & 0x3F. menu2_form_screen.md.
  { uint8_t local[9]; const uint8_t* pan = panel9;
    if (!pan) { CtMenuFormPanels(h->mem, h->glb, local); pan = local; }  // ribbon hover: build it here, with the
                                                                         //   locks (C2/CA3F runs C2/CC4F too)
    for (int r = 0; r < 3; r++) {
      if (pan[r] & 0x80) continue;                                        // empty panel: nothing drawn
      CtMenuPanel p;
      if (!CtMenuPanelData(h->mem, pan[r] & 0x3F, &p)) continue;
      int y = 8 + r * MP_PITCH, dim = (pan[r] & 0x40) ? 1 : 0;            // C2/CC4F: locked -> palette 4
      int tx; CtMenuFormGeom(r, &tx, NULL, NULL);
      mCharPanel(h, fb, MP_X, y, &p, tx - MP_X, dim);
      mPanelAtkDefOne(h, fb, tx - MP_X, y + 40, p.charId, dim);           // the 4th row (tile row 6n+6)
    }
    mFormSprites(h, fb, pan); }                      // the standing sprites, at C2/CE6E's own anchor
  // The Exchange icon is the highlight variant of the ribbon's swap-arrows icon (tile base + 0x20), the coloured one.
  // It is a BG widget, at tile column 11 (MI_HX + 80), flush against the text at column 13.
  mBlitIcon(fb, ctMenuIconSel[4], MI_HX + 80, 176);
  mText(h, fb, "Exchange", MI_HX + 96, 184);
  // The picked member gets a second hand as well as its sprite pose (anim 0x0B, C2/C973): OAM slot 29 at (+2, -1) from
  // the nav hand, its staging word $7E:0774 alternating with the parked 00E0 every four frames in step with $7E:0DA0
  // (the counter the Item screen's pinned hand uses). Visible on the $0DA0 == 0 half (C2:8A8B places it, C2:E942 parks
  // it).
  if (picked >= 0 && picked < 3 && pickBlink)
    mHandCursor(h, fb, 56 + 2, 35 + picked * 48 - 1);
  // The anchor is the nav record: the three party cells of $7E:9380 are (0x38, 0x23), (0x38, 0x53), (0x38, 0x83) =
  // (56, 35 + 48*r), the x from C2/CB18 (`LDA #38 / STA $9380 / STA $9386 / STA $938C`). The table is built at run
  // time (the four reserve cells at x = 0xE8 carry roster-dependent neighbours), so the port does not bake it.
  if (cursor >= 0 && cursor < 3) mHandCursor(h, fb, 56, 35 + cursor * 48);
}

// The bottom-bar VWF run, defined with the Config screen below (both bars go through C2/F943's renderer); the Tech bar
// is the first caller in file order.
// ---------------------------------------------------------- Screen 3 = Tech (menu2_tech_screen.md)
// One list machine over 37 tech groups: C2/BD40 = the cumulative id boundaries (groups 0-6 the characters' singles
// $01..$38, 7-21 the doubles $39..$65, 22-36 the triples $66..$74) and C2/BD65 = the (firstGroup, count) window of each
// tab. Names come from $CC/15C4, single costs from $CC/253B.

// FF/F863 + FF/F876 + C2/B979: the menu's tech bitfield $7E:7F00[37], built at the open from the persistent $7E:2837.
// A group is copied only when every member is in the roster (the ROM leaves the others stale; the port writes 0), and
// then one not-yet-learned tech per character is added so the screen can show it dim: nextIdx7[c] carries that
// tech's id.
void CtMenuTechBits(const uint8_t* mem, uint8_t* bits37, uint8_t* nextIdx7) {
  if (!bits37) return;
  for (int g = 0; g < 37; g++) bits37[g] = 0;
  for (int k = 0; k < 7; k++) if (nextIdx7) nextIdx7[k] = 0xFF;
  if (!mem) return;
  int absent = 0xFE;                                   // FF/F865: bit per charId, set = not in the roster
  for (int slot = 0; slot < 9; slot++) {
    int cch = mem[0x2980 + slot];
    if (!(cch & 0x80)) absent &= ~(0x80 >> (cch & 7));
  }
  for (int g = 36; g >= 0; g--) {
    if (ctTechGroupMask[g] & absent) continue;         // a member is missing -> the ROM skips the copy
    bits37[g] = mem[0x2837 + g];
  }
  // FF/F876-F87A `LDA $7F01E0 / STA $02`, and per character F88C `LSR $02 / BCS ->F899`: the character's bit of the
  // magic gate (bit 0 for charId 0) grants the row past F893's cap. MEASURED on the rule's cartridge, playthrough leg 116
  // f18000 (the Ocean Palace, Crono's single techs): `$7F01E0` 47, `$2837` FC, the menu's `$7F00` FE -- Confuse listed
  // dim as the seventh row, which the port left out (Crono's cap FF/F951 is 02).
  const int gate = mem[0x101E0];
  for (int cch = 0; cch < 7; cch++) {                  // FF/F876: the "next to learn", drawn dim
    int n = 8, a = bits37[cch];
    for (;;) { int b = a & 1; a >>= 1; if (b) break; if (--n == 0) break; }
    if ((((gate >> cch) & 1) || n < ctTechNextCap[cch]) && n < 8) {
      bits37[cch] = (uint8_t)(bits37[cch] | (0x80 >> n));
      if (nextIdx7) nextIdx7[cch] = (uint8_t)(ctTechBound[cch] + n);   // the tech id that is only previewed
    }
  }
  for (int k = 0; k < 5; k++) bits37[32 + k] = mem[0x2857 + k];        // C2/B979's MVN (the rock triples)
}

// CC/3A09 + id*2: the tech's description, decoded at bake time. Returns the length written; ids 0x76..0x78 are the
// Single/Double/Triple tab names, which the bar shows when no row is highlighted.
int CtMenuTechDesc(int techId, char* out, int cap) {
  if (out && cap > 0) out[0] = 0;
  if (!out || cap < 2 || techId < 0 || techId >= (int)(sizeof ctTechDesc / sizeof ctTechDesc[0])) return 0;
  int n = 0;
  for (const char* s = ctTechDesc[techId]; *s && n < cap - 1; s++) out[n++] = *s;
  out[n] = 0;
  return n;
}

// C2/BC22 + C2/BC59: what this tech costs this character. A single indexes CC/253B by the tech id; a double/triple
// indexes it through $7E:1607 + charId*64 + techId, so the same tech shows a different number in each participant's
// panel. The accessory halves it: $A2 once, $A3 twice, both rounding up.
int CtMenuTechMp(int charId, int techId, int tab, int accessoryId) {
  int ix = techId;
  if (tab != 0) {
    int o = (charId & 7) * 64 + techId - 0x39;
    ix = (o >= 0 && o < (int)sizeof ctTechMpIdx) ? ctTechMpIdx[o] : 0;
  }
  int mp = ctTechMpCost[ix & 0xFF];
  if (accessoryId == 0xA3) mp = (mp + 1) >> 1;
  if (accessoryId == 0xA2 || accessoryId == 0xA3) mp = (mp + 1) >> 1;
  return mp;
}

int CtMenuTechList(const CtMenuHost* h, int charId, int tab, int* techId, int* mp, int* group,
                   int* dim, int cap) {
  if (!h || !h->mem || cap <= 0) return 0;
  if (tab < 0) tab = 0; else if (tab > 2) tab = 2;
  uint8_t bits[37], nxt[7];
  CtMenuTechBits(h->mem, bits, nxt);
  int acc = h->mem[0x2600 + (size_t)(charId & 7) * 0x50 + 0x2A];
  int first = ctTechTabWin[tab * 2], cnt = ctTechTabWin[tab * 2 + 1];
  int mask = 0x80 >> (charId & 7), n = 0;
  for (int g = first; g < first + cnt && g < 37; g++) {               // C2/BCCD: only the groups this
    if (!(ctTechGroupMask[g] & mask)) continue;                       //   character belongs to
    int b = bits[g];
    // C2/BD00's do-while: `id != BD40[g+1]` is what makes group 36 emit exactly one id (BD40[37] = 0).
    for (int id = ctTechBound[g]; ; ) {
      if (b & 0x80) {
        if (n < cap) {
          techId[n] = id;
          if (group) group[n] = g;
          if (mp)    mp[n] = CtMenuTechMp(charId, id, tab, acc);
          if (dim)   dim[n] = (nxt[charId & 7] == id) ? 1 : 0;        // the previewed, unlearned one
          n++;
        }
      }
      b = (b << 1) & 0xFF;
      id++;
      if (id == ctTechBound[g + 1]) break;
    }
  }
  return n;
}

// The hand's nav cell when it is not the list row's: C2/B471 moves $54 to cell 8 on the list's A, and that frame's
// picture is still the list (C2/BE79 has only yielded) with the hand already on the target cell. -1 = the list row.
static int g_techHandCell = -1;
void CtMenuTechHandCell(int cell) { g_techHandCell = cell; }
static int g_techListRan = 1;                  // the list's handler has run (C2/BDEB is its call: none on the A's frame)
void CtMenuTechListRan(int ran) { g_techListRan = ran; }
void CtMenuRenderTech(const CtMenuHost* h, uint8_t* fb, int charId, int tab, int row, int scroll,
                      int selSlot, int fresh, int barId, int barX, int barN) {
  if (!h || !fb) return;
  // the background (the BG2 chrome) is laid by the caller (CtMenuChrome)
  // The party panels, the standing sprites and the Single/Dual/Triple tabs (top right, where there is no portrait).
  if (tab < 0) tab = 0; else if (tab > 2) tab = 2;
  int tids[64], mps[64], grp[64], dim[64];
  int n = CtMenuTechList(h, charId, tab, tids, mps, grp, dim, 64);
  // In the list the left column is the participant list, not the party: a Dual list draws the two set bits of
  // CC/2963[group], each with its own "MP Used" (C2/BC22's per-character $7E:1607 index), and leaves the other panels
  // blank; a Single list draws the one participant. Outside the list (selSlot >= 0) it is the party.
  int part[3], np = 0;
  if (row >= 0 && row < n) {
    part[np++] = charId & 7;                                    // C2/BBD6: panel 0 = the selected char
    int gm = ctTechGroupMask[grp[row] & 0x3F];
    for (int k = 0; k < 7 && np < 3; k++)
      if ((gm & (0x80 >> k)) && k != (charId & 7)) part[np++] = k;
  }
  if (np) {
    for (int i = 0; i < np; i++) {
      CtMenuPanel pp; int slot = -1;
      for (int s2 = 0; s2 < 9; s2++) if (h->mem && (h->mem[0x2980 + s2] & 7) == part[i]   // (a reserve caster's
                                        && !(h->mem[0x2980 + s2] & 0x80)) { slot = s2; break; }  //  slot too)
      if (slot < 0 || !CtMenuPanelData(h->mem, slot, &pp)) continue;
      mCharPanel(h, fb, MP_X, 8 + i * MP_PITCH, &pp, 24, 0);    // every participant draws bright
      mTechMpUsedOne(h, fb, i, mps[row < n ? row : 0] >= 0
                     ? CtMenuTechMp(part[i], tids[row], tab,
                                    h->mem[0x2600 + (size_t)part[i] * 0x50 + 0x2A]) : -1, pp.mp);
      // Panel 0's sprite is block 7, the caster's copy (C2/BA09: $19CE = 381C = feet 0x38, centre 0x1C). A Dual /
      // Triple partner's is its own block: C2/BBA7's loop runs C2/BAFC for participant i -- `STA $1800,Y` (the char),
      // `STZ $1818,Y` (+0x18 = 0: C2/F657 emits its OAM), +0x0F = 1C, +0x0E = C2:BB1A[i] (38 / 68 / 98) -- while the
      // caster's own block and the other members' stay at +0x18 = 40 (not drawn).
      if (h->rom && h->romLen > 0x2BB1A + 3) {
        if (i == 0 && CtMenuSprChar7() == part[0])
          mBlitPartySprPose(h, fb, part[0], CtMenuSprShown7(), 0x1C, CtRomByte(h->rom, 0x400000L, (long)(0x2BB1A)), 0);
        else if (i > 0)
          mBlitPartySprPose(h, fb, part[i], CtMenuSprShown(part[i]), 0x1C, CtRomByte(h->rom, 0x400000L, (long)(0x2BB1A + i)), 0);
      }
    }
    // C2/BDEB (every frame of the list, C2/B724): on the Single tab, with the highlighted tech the not-learned one
    // ($7700 bit 6, the list's dim entry), C2/ED31 FF:C026 prints string #$21 at (5,9): "Skill Pts", a line down "Need "
    // and the word at the caster's sheet + $2D (C2/F011 -> C2/F114 fmt $42: five cells, right-aligned), the TP still
    // needed.
    if (tab == 0 && row >= 0 && row < n && dim[row] && h->mem && g_techListRan) {
      const uint8_t* sh = h->mem + 0x2600 + (size_t)(charId & 7) * 0x50;
      mText(h, fb, "Skill Pts", 40, 72);
      mText(h, fb, "Need", 40, 88);
      mNumR(h, fb, sh[0x2D] | (sh[0x2E] << 8), 120, 88);
    }
  } else {
    mPartyPanels(h, fb, 24, -1);                     // char select: the Tech screen dims no panel
    mPartySprites(h, fb);
    mTechMpUsed(h, fb, -1, -1);                      // the "MP Used" label, no value
  }
  mTechTabs(fb, tab);                                // $7E:0418
  // The list is eight rows (C2/BD73 `LDA #0008`) at x144, y = 60 + 12*row, scrolled by $7E:0F4A; a row past the end
  // draws blank (C2/BDA6). The next-to-learn tech is present but dim (C2/BDC0's $0C). Names only: the cost is in the
  // panels' "MP Used".
  for (int i = 0; i < 8 && !fresh; i++) {         // (the build frame, C2/B979, has no list yet: C2/BC6F draws it
    int k = scroll + i;                              //  on substate 2's first frame, the $84 = FF it left)
    if (k >= n) break;
    char nm[16] = "";
    if (!CtMenuTechName(h->rom, h->romLen, tids[k], nm, sizeof nm))
      snprintf(nm, sizeof nm, "Tech %d", tids[k]);   // ROM absent: show the tech id
    // C2/BDB2 picks the row's attribute from $7E7700 + techId (2BDC0-2BDCF): 0x0C when bit 6 is set (the next-to-learn
    // tech, FF/F8AE: `dim[k]`), 0x00 when bit 7 is clear, else 0x08 (usable outside battle, FF/F830-F84B) unless DP $78
    // has bit 7 (a reserve caster). menu2_tech_screen.md.
    mDim = dim[k] ? 2 : (h->mem && h->mem[0x0071] < h->mem[0x0073]                     // 2BDCF BIT $78 / BMI
                         && CtMenuTechFieldUsable(h->mem, charId, tids[k])) ? 3 : 0;
    // C2/BDD9-BDE6: Y = $15C4 + techId * 11, `LDA #CC0B / JSR C2/EF65` -- the record's eleven cells as they stand, so a
    // magic tech's leading 2F (the star) is drawn in cell 0 and its name starts a cell to the right; EF is the pad.
    if (tids[k] >= 0 && tids[k] <= 0xFF && nm[0]) {
      for (int c = 0; c < ROM_ITEM_STRIDE; c++) {
        int code = mnuRom((long)ROM_TECH_NAMES + (long)tids[k] * ROM_ITEM_STRIDE + c);
        if (code != 0xEF && code != 0xFF) mCodeAt(h, fb, code, 144 + c * 8, 60 + i * 12);
      }
    } else
      mText(h, fb, nm, 144, 60 + i * 12);
    mDim = 0;
  }
  // the list cursor, when the list is entered, at its nav record: the screen's graph $FF:B7A5 (a length byte, 0x54 =
  // fourteen records, then [x, y, up, down, left, right]); cells 0-7 = the rows, (128, 59 + 12 i), a line above the
  // text's origin
  { int i = row - scroll;
    if (g_techHandCell >= 0) i = g_techHandCell;              // (C2/B471's frame: $54 is already the target cell)
    if (row >= 0 && i >= 0 && i < 14 && row < n && h->rom && h->romLen > 0x3FB7A6L + 14 * 6)
      mHandCursor(h, fb, CtRomByte(h->rom, 0x400000L, (long)(0x3FB7A6L + i * 6)), CtRomByte(h->rom, 0x400000L, (long)(0x3FB7A6L + i * 6 + 1))); }
  // Char select (selSlot >= 0): the hand rests on a party panel instead, and the list is a preview. There is no
  // right-hand detail column; the three tabs fill it.
  if (selSlot >= 0 && selSlot < 3) mHandCursor(h, fb, 8, 8 + selSlot * MP_PITCH + 27);
  // The description bar: C2/BE33 (the tech's string, $0DC5 = 5344, one character a step) or C2/BE16 (the tab name $76 +
  // tab, $0DC5 = 5356, ten a step: $0DC9), both through the VWF (C2/FA49). The ink lands at x = ($0DC5 - ($0DC5 &
  // FFC0)) * 4 + 8: 24 and 96; text top y180. `barId` = $0D77, `barN` = the characters typed so far.
  // menu2_tech_screen.md.
  if (!fresh && barN > 0 && barId >= 0 && barId < (int)(sizeof ctTechDesc / sizeof ctTechDesc[0])) {
    char line[40]; int k = 0;
    for (const char* p = ctTechDesc[barId]; *p && k < barN && k < (int)sizeof line - 1; p++) line[k++] = *p;
    line[k] = 0;
    if (line[0]) mBarVwf(h, fb, line, barX, 180, ctLoaderVwfTone);
  }
}

// The tech target overlay (substate 4, C2/B48E), as C2/BE79 builds it: the caster's panel (C2/BA2F at $2ECA, his sprite
// in block 7 at C2/BAFC's (0x1C, 0x38)) and the party in the list's window (C2/BEDC: panels at $3662 + 0x100 k, sprites
// at C2:BF2F[k]); the hand is nav cell 8 + tgt of $FF:B7A5. `shown` / `casterMp` = what the last build drew; `castPose`
// >= 0 = block 7's fixed frame (C2:B519[charId]); the popup = C2/9016's number at each anchor minus FF/CEBA[popCurve].
// menu2_tech_effect.md.
void CtMenuRenderTechTarget(const CtMenuHost* h, uint8_t* fb, int charId, int tab, int row, int tgt,
                            const uint16_t shown[3][2], int casterMp, int casterHp, int castPose,
                            int popCurve, int popPool, const int popAmt[3][2], int barId, int barX, int barN) {
  if (!h || !fb || !h->mem) return;
  if (tab < 0) tab = 0; else if (tab > 2) tab = 2;
  int tids[64], mps[64], grp[64], dim[64];
  int n = CtMenuTechList(h, charId, tab, tids, mps, grp, dim, 64);
  int slot = -1;
  for (int s2 = 0; s2 < 3; s2++) if ((h->mem[0x2980 + s2] & 7) == (charId & 7) && !(h->mem[0x2980 + s2] & 0x80)) slot = s2;
  CtMenuPanel pp;
  if (slot >= 0 && CtMenuPanelData(h->mem, slot, &pp)) {          // C2/BA2F: the caster, panel 0
    if (casterMp >= 0) pp.mp = casterMp;
    // ...and his HP: the panel is C2/BA2F's, drawn when C2/BE79 builds the overlay and not on the frame the heal lands
    // on the sheets. MEASURED on the rule's cartridge, playthrough leg 141 f50100 (Marle's `Heal` on herself, the number
    // rising): her caster panel reads 541/682 like her row of the list, with 682 on the sheet (91 px the port drew).
    if (casterHp >= 0) pp.hp = casterHp;                           // (THE CASTER'S HP AS LAST DRAWN)
    mCharPanel(h, fb, MP_X, 8, &pp, 24, 0);
    mTechMpUsedOne(h, fb, 0, (row >= 0 && row < n)
                   ? CtMenuTechMp(charId & 7, tids[row], tab, h->mem[0x2600 + (size_t)(charId & 7) * 0x50 + 0x2A]) : -1,
                   pp.mp);
  }
  mSprRowsOn = mTechObjRows(h);                                    // (the screen's TM lines, for every sprite below)
  if (CtMenuSprChar7() == (charId & 7) && h->rom && h->romLen > 0x2BB1A + 3)   // block 7 at $19CE (0x1C, 0x38): its
    mBlitPartySprPose(h, fb, charId & 7, CtMenuSprShown7(), 0x1C, CtRomByte(h->rom, 0x400000L, (long)(0x2BB1A)), 0);   //   own animation (the cast's)
  (void)castPose;
  mTechTabs(fb, tab);
  for (int k = 0; k < 3; k++) {                                    // C2/BEDC: the party in the list's window
    CtMenuPanel p;
    if (!CtMenuPanelData(h->mem, k, &p)) continue;
    if (shown) { p.hp = shown[k][0]; p.mp = shown[k][1]; }
    mCharPanel(h, fb, MP_X + 112, 48 + 32 * k, &p, 8, 0);
  }
  if (h->rom && h->romLen > 0x2BF2F + 6)                           // the sprites, the OAM's order (C2/F657: the lowest
    for (int c = 6; c >= 0; c--) for (int k = 0; k < 3; k++) {     //   character id on top, as the Item overlay's)
      CtMenuPanel p;
      if (!CtMenuPanelData(h->mem, k, &p) || p.charId != c) continue;
      int w = CtRomByte(h->rom, 0x400000L, (long)(0x2BF2F + 2 * k)) | (CtRomByte(h->rom, 0x400000L, (long)(0x2BF30 + 2 * k)) << 8);
      mBlitPartySpr(h, fb, p.charId, (w >> 8) & 0xFF, w & 0xFF, 0);
    }
  mSprRowsOn = NULL;
  if (tgt >= 0 && tgt < 3 && h->rom && h->romLen > 0x3FB7A6L + 14 * 6)
    mHandCursor(h, fb, CtRomByte(h->rom, 0x400000L, (long)(0x3FB7A6L + (8 + tgt) * 6)), CtRomByte(h->rom, 0x400000L, (long)(0x3FB7A6L + (8 + tgt) * 6 + 1)));
  if (popCurve >= 0 && popAmt && h->rom && h->romLen > 0x3FCEBA + 0x60) {   // C2/9016 at each anchor
    int dy = CtRomByte(h->rom, 0x400000L, (long)(0x3FCEBA + popCurve));
    for (int k = 0; k < 3; k++) {
      int amt = popAmt[k][popPool == 2 ? 1 : 0];
      if (amt < 0) continue;
      int w = CtRomByte(h->rom, 0x400000L, (long)(0x2BF2F + 2 * k)) | (CtRomByte(h->rom, 0x400000L, (long)(0x2BF30 + 2 * k)) << 8);
      mItemPopDigits(h, fb, amt, popPool == 2 ? 1 : 3, (w >> 8) & 0xFF, (w & 0xFF) - dy, 0x3FCB9CL);   // C2/8F55's
    }
  }
  if (barN > 0 && barId >= 0 && barId < (int)(sizeof ctTechDesc / sizeof ctTechDesc[0])) {   // the bar, as the list's
    char line[40]; int k = 0;
    for (const char* p = ctTechDesc[barId]; *p && k < barN && k < (int)sizeof line - 1; p++) line[k++] = *p;
    line[k] = 0;
    if (line[0]) mBarVwf(h, fb, line, barX, 180, ctLoaderVwfTone);
  }
}

// (the Config screen (menu screen 4) and its toggle machine: menu_config.c)

// ---- Screen $0D's battle-mode selector (C2/E1E3 -> C2/E576; disasm/notes/battle_atbmode.md) ----
// The picture is the ROM's: C2/E576 copies the title's characters $FF:F008 (0x480 bytes, 4bpp tiles 0x180-0x1A3) and
// twelve 2bpp tiles $FF:F488 (16 bytes each into the low planes of tiles 0x1A4-0x1AF) and runs $FF:C429 through C2/ED31:
// op 06 lays string $24 of $FF:C457 in BG1 at (10, 3), op 04 the window (2, 16) 28 x 10 in BG2, op 0E the HDMA lists
// ($FF:BA1B BG1's VOFS -> $9100, $FF:B7FA the node graph -> $9380, $FF:BC5E the window list -> $9D99 = mWinGrad's list 9).
// The palettes: BG1's 0 = $FF:9C68, its 4 (the title) = $FF:CE9A (C2/E5A6 -> $9500), BG3's 4 = $FF:9C78. The
// description is C2/E5D3's: string $54 + 1 of $FF:CF3B through the VWF (C2/57DF, C2/5823) into the strip $7E:5E00, typed
// by C2/FA49's task two characters a frame ($0DC9), and laid in BG3's map $5248 by C2/FAE9.
static uint8_t asW[0x20000];          // the typewriter's WRAM: the VWF's page $0200-$02A1, $0DC1-$0DD7, the strip, the map
static uint8_t asV3[0x1000];          // BG3's characters at VRAM $7800-$7FFF (words) as C2/FAE9's uploads leave them
static int asTask;                    // slot 2's task: 1 while it types
static int asW16(int a) { return asW[a] | (asW[a + 1] << 8); }
static void asS16(int a, int v) { asW[a] = (uint8_t)v; asW[a + 1] = (uint8_t)(v >> 8); }
void CtMenuAtbSelOpen(void) {                                     // C2/9819's fill: $7E:2E00-$6DFF zero
  memset(asW, 0, sizeof asW); memset(asV3, 0, sizeof asV3); asTask = 0;
}
// C2/FAE9: a new strip page ($0217 against $0DC3) sends the strip ($0DD6, 0x400 bytes) to VRAM $0DD4 and lays the cells
// from the old pen's column ($0DD2) to the new pen's ($0234, rounded up), top tile T and bottom T | 10.
static void asUpload(void) {
  if (asW[0x0217] == asW[0x0DC3]) return;                         // 2FAEC-2FAF4 -> C2/FB72 (the map's DMA only)
  asW[0x0DC3] = asW[0x0217];
  int dst = asW16(0x0DD4), src = asW16(0x0DD6);
  for (int i = 0; i < 0x400; i++) {
    long va = 2L * dst + i - 2L * 0x7800;
    if (va >= 0 && va < (long)sizeof asV3) asV3[va] = asW[(src + i) & 0xFFFF];
  }
  int c = asW[0x0234];                                            // 2FB1C-2FB26: LSR / ADC #00, three times
  for (int k = 0; k < 3; k++) c = (c >> 1) + (c & 1);
  int b = (asW16(0x0DD2) & 0xF8) >> 2;                            // 2FB30-2FB37
  int x = (b + asW16(0x0DC1) + asW16(0x0DC5)) & 0xFFFF;
  int col = b >> 1;
  int y = (c - col) & 0xFFFF;
  int a = (col - 1 + asW16(0x0DC7) + 0x10) & 0xFFFF;              // 2FB4D-2FB55
  for (int guard = 0; guard < 64; guard++) {                      // 2FB58-2FB68 (DEY / BNE)
    a &= 0xFFEF; asS16(x, a); a |= 0x10; asS16(x + 0x40, a); a = (a + 1) & 0xFFFF; x += 2;
    y = (y - 1) & 0xFFFF;
    if (!y) break;
  }
  asW[0x0DD2] = asW[0x0234];                                      // 2FB6C-2FB6F
}
// C2/E5D3 on a new row, then C2/FA49: the map rows cleared, the strip and the cells' base, the task, C2/57DF.
void CtMenuAtbSelRestage(const uint8_t* rom, long romLen, int row) {
  if (!rom) return;
  asW[0x0D77] = (uint8_t)(row + 1); asW[0x020C] = (uint8_t)(row + 1);   // 2E5DE-2E5E1
  asS16(0x0DC5, 0x5248); asS16(0x0DCC, 0x6A20);                  // 2E5E4-2E5ED
  asS16(0x020D, 0xCF3B); asW[0x020F] = 0xFF;                      // 2E5F0-2E5F8
  asW[0x0DC9] = 2; asS16(0x0DD0, 0x0200);                         // 2E5FA-2E603
  asW[0x0214] = 0; asW[0x0212] = 0x7E; asW[0x0DC3] = 0; asS16(0x0DC1, 0);   // 2FA4C-2FA59
  memset(asW + (asW16(0x0DC5) & 0xFFC0), 0, (size_t)asW16(0x0DD0));        // 2FA5C-2FA6F: STZ + MVN
  asS16(0x0210, 0x5E00); asS16(0x0DC7, 0x3101); asS16(0x0DD2, 8);         // 2FA72-2FA81
  asS16(0x0DD4, 0x7800); asS16(0x0DD6, 0x5E00);                   // 2FA84-2FA8D
  CtVwfBegin(asW, rom, romLen);                                   // 2FA99 JSL C2/0003
  asTask = 1;                                                     // 2FA90-2FA96: slot 2
}
// One frame of the task (C2/FAA8): C2/5823 with the quota $0DC9, C2/FAE9; the end kills it, a newline (05) moves the map
// two rows down, the cells to the next group of 64 and the strip's VRAM 0x200 words on.
int CtMenuAtbSelTick(const uint8_t* rom, long romLen) {
  if (!asTask || !rom) return 0;
  asW[0x0213] = asW[0x0DC9];
  CtVwfRun(asW, rom, romLen);                                     // 2FAB2 JSL C2/0009
  asUpload();                                                     // 2FAB6 JSR C2/FAE9
  int r = asW[0x0215];
  if (r == 0) { asTask = 0; return 0; }                           // 2FABC BEQ -> RTS (C2/8216)
  if (r == 5) {                                                   // 2FAC2-2FAE3
    asW[0x0DC1] = (uint8_t)((asW[0x0DC1] & 0xE0) + 0x80);
    asW[0x0DC7] = (uint8_t)((asW[0x0DC7] & 0xC0) + 0x41);
    asW[0x0DC3] = 0; asW[0x0DD5] = (uint8_t)(asW[0x0DD5] + 2); asW[0x0DD2] = 8;
  }
  return 1;
}
void CtMenuAtbSelKill(void) { asTask = 0; }                       // C2/E25F `LDA #74 / JSR C2/8255`: slot 2
int CtMenuAtbSelTyping(void) { return asTask; }
// BG1's string (C2/EF48 -> C2/EF7E as $FF:C429's op 06 runs it, $5F = 80): 01 a row down, 02 goto ($2E00 + word), 0A the
// attribute byte, a code >= 10 a cell.
static void asBg1Map(const CtMenuHost* h, uint16_t map[32][32]) {
  memset(map, 0, sizeof(uint16_t) * 32 * 32);
  int idx = CtRomByte(h->rom, h->romLen, 0x3FC42DL) | (CtRomByte(h->rom, h->romLen, 0x3FC42EL) << 8);
  int x0 = CtRomByte(h->rom, h->romLen, 0x3FC42FL), y0 = CtRomByte(h->rom, h->romLen, 0x3FC430L);
  int f88 = CtRomByte(h->rom, h->romLen, 0x3FC431L);
  long a = 0x3F0000L + (CtRomByte(h->rom, h->romLen, 0x3FC457L + 2L * idx) | (CtRomByte(h->rom, h->romLen, 0x3FC458L + 2L * idx) << 8));
  int pos = y0 * 32 + x0, line = pos, attr = 0;
  for (int guard = 0; guard < 256; guard++) {
    int c = CtRomByte(h->rom, h->romLen, a++);
    if (c == 0x00) break;
    if (c >= 0x10) { if (pos >= 0 && pos < 32 * 32) map[pos / 32][pos % 32] = (uint16_t)((attr << 8) | c); pos++; continue; }
    if (c == 0x01) { line += (f88 & 0x80) ? 32 : 64; pos = line; }
    else if (c == 0x02) { int w = CtRomByte(h->rom, h->romLen, a) | (CtRomByte(h->rom, h->romLen, a + 1) << 8); a += 2; line = pos = w / 2; }
    else if (c == 0x0A) attr = CtRomByte(h->rom, h->romLen, a++);
    else break;                                                   // (codes this string does not use)
  }
}
static void asRgb(const CtMenuHost* h, long pal, int ci, uint8_t* d) {   // a BGR555 colour of the ROM, 8-bit per channel
  int cw = CtRomByte(h->rom, h->romLen, pal + 2L * ci) | (CtRomByte(h->rom, h->romLen, pal + 2L * ci + 1) << 8);
  int r = cw & 31, g = (cw >> 5) & 31, b = (cw >> 10) & 31;
  d[0] = (uint8_t)((r << 3) | (r >> 2)); d[1] = (uint8_t)((g << 3) | (g >> 2)); d[2] = (uint8_t)((b << 3) | (b >> 2));
}
void CtMenuRenderAtbSel(const CtMenuHost* h, uint8_t* fb, int row) {
  if (!h || !fb) return;
  memset(fb, 0, (size_t)MW * MH * 3);                            // the backdrop, CGRAM 0
  if (!h->rom || h->romLen < 0x400000L) return;
  // BG2: $FF:C429's op 04 window, in the window colour's cells and the list's ramp (C2/86DD over $FF:BC5E).
  static uint16_t tm[CT_MENU_CHROME_TMW * CT_MENU_CHROME_TMH];
  memset(tm, 0, sizeof tm);
  mRomWindowCells(h, tm, CtRomPtr(h->rom, h->romLen, 0x3FC436L, 6), h->mem ? h->mem[0x0D8C] : 0);
  mChromeTMPal2L(fb, tm, 2, ctMenuChromePal, mWinGrad(9), 0);
  // BG1: the string's cells at the VOFS of $FF:BA1B's HDMA (lines 0-79 FFFF, then 0003).
  static uint16_t map[32][32];
  asBg1Map(h, map);
  for (int y = 0; y < MH; y++) {
    int L = y + 1, line = (L + (L < 80 ? -1 : 3)) & 0xFF;
    for (int col = 0; col < 32; col++) {
      uint16_t e = map[line >> 3][col];
      int t = e & 0x3FF, pl = (e >> 10) & 7, gy = (e & 0x8000) ? 7 - (line & 7) : (line & 7);
      if (!t) continue;
      for (int xx = 0; xx < 8; xx++) {
        int gx = (e & 0x4000) ? 7 - xx : xx, v = 0;
        if (t >= 0x180 && t < 0x1A4) {                            // $FF:F008, 4bpp
          long g = 0x3FF008L + 32L * (t - 0x180);
          int p0 = CtRomByte(h->rom, h->romLen, g + 2 * gy), p1 = CtRomByte(h->rom, h->romLen, g + 2 * gy + 1);
          int p2 = CtRomByte(h->rom, h->romLen, g + 16 + 2 * gy), p3 = CtRomByte(h->rom, h->romLen, g + 17 + 2 * gy);
          int bit = 7 - gx;
          v = ((p0 >> bit) & 1) | (((p1 >> bit) & 1) << 1) | (((p2 >> bit) & 1) << 2) | (((p3 >> bit) & 1) << 3);
        } else if (t >= 0x1A4 && t < 0x1B0) {                     // $FF:F488, the low planes
          long g = 0x3FF488L + 16L * (t - 0x1A4);
          int p0 = CtRomByte(h->rom, h->romLen, g + 2 * gy), p1 = CtRomByte(h->rom, h->romLen, g + 2 * gy + 1), bit = 7 - gx;
          v = ((p0 >> bit) & 1) | (((p1 >> bit) & 1) << 1);
        } else if (t < 0x100 && h->menuFont2bpp) {                // the menu font (C2/968D), the low planes
          const uint8_t* g = h->menuFont2bpp + t * 16;
          int bit = 7 - gx;
          v = ((g[2 * gy] >> bit) & 1) | (((g[2 * gy + 1] >> bit) & 1) << 1);
        }
        if (!v) continue;
        int px = col * 8 + xx;
        if (px >= MW) continue;
        long pal = (pl == 4) ? 0x3FCE9AL : 0x3F9C68L;             // CGRAM rows 4 ($9500 <- $FF:CE9A) and 0
        asRgb(h, pal, v, fb + ((size_t)y * MW + px) * 3);
      }
    }
  }
  // OBJ: the hand at the row's node of $FF:B7FA's graph ($9380: x, y per six-byte record).
  { long nd = 0x3FB7FBL + 6L * (row & 1);
    mHandCursor(h, fb, CtRomByte(h->rom, h->romLen, nd), CtRomByte(h->rom, h->romLen, nd + 1)); }
  // BG3 (priority 1): the description's map rows ($5240-$543F) at VOFS 1, its characters as C2/FAE9 sent them.
  for (int y = 0; y < MH; y++) {
    int line = (y + 2) & 0xFF, r = line >> 3;
    if (r < 17 || r > 24) continue;
    for (int col = 0; col < 32; col++) {
      int e = asW16(0x4E00 + r * 64 + col * 2), t = e & 0x3FF;
      long o = 16L * (t - 0x100);
      if (t < 0x100 || o + 16 > (long)sizeof asV3) continue;
      int gy = (e & 0x8000) ? 7 - (line & 7) : (line & 7);
      for (int xx = 0; xx < 8; xx++) {
        int gx = (e & 0x4000) ? 7 - xx : xx, bit = 7 - gx;
        int v = ((asV3[o + 2 * gy] >> bit) & 1) | (((asV3[o + 2 * gy + 1] >> bit) & 1) << 1);
        if (!v) continue;
        asRgb(h, 0x3F9C78L, v, fb + ((size_t)y * MW + col * 8 + xx) * 3);   // BG3 palette 4: $FF:9C78
      }
    }
  }
}

static int mSavePromptOn = 0, svLastCursor = -1, mSaveHoverPanel = -1;
void CtMenuSavePromptUp(int on) { mSavePromptOn = on; }
// B off the Save screen (C2/9A98 -> C2/9B71 -> C2:9B83[5] = C2/D0DB) only sets $0D13 = 19: nothing is redrawn, so the
// ribbon's Save preview is the screen's last picture -- the rows (bright: the preview's HDMA has no band channel), no
// hand, and the summary panel of the slot the cursor left. A preview built by the ribbon (its row loop C2/D10D leaves
// `$79` = 3, which C2/D36C draws as no panel) has none. `slot` = that panel's slot, -1 = a built preview.
void CtMenuSetSaveHoverPanel(int slot) { mSaveHoverPanel = slot; }
void CtMenuRenderSavePrompt(const CtMenuHost* h, uint8_t* fb, int sel) {
  if (!h || !fb || (sel != 3 && sel != 4)) return;
  // $FF:C16F through C2/ED31 (C2/D4BB): op 08 (C2/F332, the BG2 buffer $3E00), op 02 (the backup of (2, 2) 28 x 12), op 04,
  // the window. It is BG2, like the Save chrome, so it takes the chrome's ramp and, on the non-cursor rows' lines, the
  // band's half colour math (C2/D4BB leaves the band where the list's cursor put it); its cells are the window
  // colour's (C2/C511 / C2/ED08).
  static uint16_t tm[CT_MENU_CHROME_TMW * CT_MENU_CHROME_TMH];
  memset(tm, 0, sizeof tm);
  if (h->rom && h->romLen > 0x3FC16FL + 17 && CtRomByte(h->rom, 0x400000L, (long)(0x3FC16FL + 10)) == 0x04)
    mRomWindowCells(h, tm, CtRomPtr(h->rom, h->romLen, 0x3FC16FL + 11, 6), h->mem ? h->mem[0x0D8C] : 0);
  memset(mHalfBand, 0, sizeof mHalfBand);
  if (svLastCursor >= 0)
    for (int i = 0; i < CT_MENU_SAVE_SLOTS; i++)
      if (i != svLastCursor) for (int yy = 16 + i * 32; yy < 48 + i * 32; yy++) mHalfBand[yy] = 1;
  // ...but not under the prompt: C2/D4BB sets $0D13 = 75 (C2/D4D5 puts back 59), switching on HDMA channel 5 ->
  // $2129 (window 2's right edge) from FF/BAE3's table (`10 00 50 EF 01 00`: lines 16-95 = 0xEF), and the Save screen's
  // register record (FF:BCE6 = $2123..$212F: W1 16..239, W2 left FF:BCEB = 0xB0, $212B = 08 -> the colour window is W1
  // XOR W2) takes x 176..239 of those lines out of the colour math, the ramp and the band.
  int w2On = mRibbonW2On; int16_t w2Save[MH][2]; memcpy(w2Save, mRibbonW2, sizeof w2Save);
  if (h->rom && h->romLen > 0x3FBCEBL) {
    for (int y = 0; y < MH; y++) { mRibbonW2[y][0] = 1; mRibbonW2[y][1] = 0; }
    long t = 0x3FBAE3L; int line = 0;
    for (int g = 0; g < 16 && CtRomByte(h->rom, 0x400000L, (long)(t)) && line < MH; g++, t += 2) {
      int n = CtRomByte(h->rom, 0x400000L, (long)(t)) & 0x7F, r = CtRomByte(h->rom, 0x400000L, (long)(t + 1));
      for (int k = 0; k < n && line < MH; k++, line++) { mRibbonW2[line][0] = CtRomByte(h->rom, 0x400000L, (long)(0x3FBCEBL)); mRibbonW2[line][1] = (int16_t)r; }
    }
    mRibbonW2On = 1;
  }
  mChromeTMPal2L(fb, tm, 2, ctMenuChromeSavePal, mWinGrad(5), 0);
  mRibbonW2On = w2On; memcpy(mRibbonW2, w2Save, sizeof w2Save);
  memset(mHalfBand, 0, sizeof mHalfBand);
  mText(h, fb, "Erase", 188, 28);
  mText(h, fb, "old",   188, 40);
  mText(h, fb, "save?", 188, 52);
  mText(h, fb, "Yes",   200, 64);
  mText(h, fb, "No",    200, 80);
  mHandCursor(h, fb, 184, (sel == 3) ? 63 : 79);       // $7E:9380 records 3 / 4
}

// Forward declarations: both live with the boot Load screen further down, and this screen draws the same glyphs.
// The Save screen's VWF fields (C2/D296 the slot rows, C2/D3AD the era caption): C2/F90C -> the glyph emitter C2/5DC4,
// advance = C2/60E6[code - 0xA0], over the 12 px glyphs at C2/2060 + code*24. The ROM's strings are pre-padded and the
// padding is the centring, so they are drawn left-aligned (spaces advance 4 px). vwf_engine.md.
static void svVwf(const CtMenuHost* h, uint8_t* fb, const char* s, int x0, int y) {
  if (!s || !*s) return;
  if (h->vwfWidth && h->vwfDraw) { h->vwfDraw(fb, s, x0, y, ctLoaderVwfTone); return; }
  mText(h, fb, s, x0, y);        // no VWF on this host -> the 8x8 menu font
}
static uint8_t svSnap[MH * MW * 3];
void CtMenuRenderSave(const CtMenuHost* h, uint8_t* fb, int cursor) {
  if (!h || !fb) return;
  svLastCursor = cursor;
  int panelSlot = cursor >= 0 ? cursor : mSaveHoverPanel;   // the summary panel's slot (the hover's: the one left)
  // the background (the BG2 chrome) is laid by the caller (CtMenuChrome)
  // cursor < 0 = the ribbon's hover preview: every row bright, no hand
  if (cursor >= CT_MENU_SAVE_SLOTS) cursor = CT_MENU_SAVE_SLOTS - 1;
  // The two non-cursor slot rows are in the ROM's windowed half colour math band, which it moves with the cursor
  // (`math=07 half=1` on the non-cursor rows' 32 lines, W1 = 16..239), so the chrome is laid again with the band
  // (mChromeTMPal2L), and the text below takes the same math.
  if (cursor >= 0) {
    memset(mHalfBand, 0, sizeof mHalfBand);
    for (int i = 0; i < CT_MENU_SAVE_SLOTS; i++)
      if (i != cursor) for (int yy = 16 + i * 32; yy < 48 + i * 32; yy++) mHalfBand[yy] = 1;
    CtMenuChrome(fb, 6, 5, 0);
    memset(mHalfBand, 0, sizeof mHalfBand);
    memcpy(svSnap, fb, sizeof svSnap);
  }
  // The three slot buttons are the BG2 chrome (beveled tiles 0x300-0x313 at tile rows 2-5/6-9/10-13 = y 8/40/72, each
  // 32 px tall, cols 2-29), laid by CtMenuChrome; only the per-slot text is drawn here: the slot number and the chapter
  // title or "No data". The bottom panels are the cursor slot's, as on the boot Load screen, and stay blank while the
  // cursor sits on an empty one.
  CtMenuSaveSummary cur; int curUsed = 0; memset(&cur, 0, sizeof cur);
  for (int i = 0; i < CT_MENU_SAVE_SLOTS; i++) {
    int y = 16 + i * 32;                                  // slot i button top = BG2 tile rows 2/6/10 (y16/48/80)
    mDim = 4;                                             // Save text = the entered-Save BG3 palette 4 (231 body)
    char num[2] = { (char)('1' + i), 0 };
    // The slot number is VWF too, centred in the button's first four tiles, x[16,48), with the expression the row text
    // uses in x[80,208) (the advances are C2/60E6's).
    { int nw = h->vwfWidth ? h->vwfWidth(num) : (int)strlen(num) * 8;
      svVwf(h, fb, num, 16 + (32 - nw) / 2, y + 12); }
    CtMenuSaveSummary s;
    // The slot row is the chapter title: `C2/D26D-D288` reads the save file's storyline byte (slot+0x0603 = record 4 =
    // $7F:0000), walks the threshold table FF/D024 for the largest index whose entry it is >=, and draws string
    // FF/D03E[X] (index 0x1A = "No data"), the pair CtMenuLoaderChapter ports for the boot Load screen. `C2/D296`
    // renders it through the VWF (C2/F90C) into the buffer at $0DC5, at y+12, in the x[80,208) field.
    int used = CtMenuSaveSlot(h, i, &s) && CtMenuSaveSlotValid(h->sram, h->sramLen, i);
    int story = used ? h->sram[CtMenuSaveSlotBase(i) + 0x0603] : 0;   // C2/D276 LDA $300603,X
    svVwf(h, fb, CtMenuLoaderChapter(story, used), 80, y + 12);
    if (used && i == panelSlot) { cur = s; curUsed = 1; }
    mDim = 0;
    // The hand's ink box lands at (x8..23, y31..42 + 32*i): the sprite's opaque pixels sit at local (x0..15, y2..13)
    // in the FF/9CF0 tile, so the top left is (MI_HX, y+13) (menu_open_items.md 4.2).
    if (cursor >= 0 && i == cursor && !mSavePromptOn) mHandCursor(h, fb, MI_HX, y + 13);   // (the prompt holds the
                                                                                            //  nav hand: $54 = 3 / 4)
  }
  // The two bottom panels: the boot Load screen's fields (CtMenuRenderLoader), same offsets and x, nine pixels higher
  // (era 140, TIME 160, gold 176, Save # 192, party rows 136 / 160 / 184). The era caption is C2/D3AD: $98C2 =
  // savefile+0x05F3 & 0x1FF -> the FF/D296 nibble table -> FF/D396[era] (CtMenuLoaderEra). boot_loader.md.
  if (h->sramPanel && panelSlot >= 0) {       // the panel C2/D32C last drew: after a save it is a frame behind the rows
    CtMenuHost hp = *h; hp.sram = h->sramPanel;
    memset(&cur, 0, sizeof cur);
    curUsed = CtMenuSaveSlot(&hp, panelSlot, &cur) && CtMenuSaveSlotValid(hp.sram, hp.sramLen, panelSlot);
  }
  if (curUsed) {
    mDim = 0;
    svVwf(h, fb, CtMenuLoaderEra(cur.locId), 32, 140);
    mText(h, fb, "TIME", 24, 160);
    { char t[3]; t[2] = 0;
      t[0] = (char)('0' + cur.hh / 10); t[1] = (char)('0' + cur.hh % 10);
      mText(h, fb, t, 64, 160);
      mGlyph(h, fb, 0x2D, 80, 160);                                  // the ROM's ':' separator tile
      t[0] = (char)('0' + cur.mm / 10); t[1] = (char)('0' + cur.mm % 10);
      mText(h, fb, t, 88, 160); }
    mNumR(h, fb, cur.gold, 96, 176);
    mText(h, fb, "G", 96, 176);
    mText(h, fb, "Save", 24, 192);
    mGlyph(h, fb, 0xEE, 64, 192);                                    // the ROM's '#' tile
    mNumR(h, fb, cur.saveNo, 104, 192);
    // ...and the saved party (C2/D1C1 reads slot+0x0580, C2/D1D3 the sheet at slot+0x0200 + id*0x50).
    { const uint8_t* sr = h->sramPanel ? h->sramPanel : h->sram; unsigned base = CtMenuSaveSlotBase(panelSlot);
      static const int PY[3] = { 136, 160, 184 };
      for (int j = 0; j < 3; j++) {
        int id = sr[base + 0x0580 + j];
        if (id & 0x80) continue;
        const uint8_t* sheet = sr + base + 0x0200 + (size_t)(id & 7) * 0x50;
        int py = PY[j];
        mBlit16(fb, ctLoaderIcon[id & 7], 120, py);
        mText(h, fb, CtGetName(id & 7), 144, py);
        mText(h, fb, "LV", 192, py);       mStatCap(h, fb, sheet[0x12], 7, 232, py);   // string 17: cap 7
        mText(h, fb, "HP", 144, py + 8);   mNumR(h, fb, sheet[3] | (sheet[4] << 8), 184, py + 8);
        mText(h, fb, "MP", 192, py + 8);   mNumR(h, fb, sheet[7] | (sheet[8] << 8), 232, py + 8);
      } }
  }
  // The band's text: `math=07` has BG3 in the mask, so a non-cursor row's text takes the fixed colour (the list's
  // ramp, mWinGrad(5)) before the halve, in the Load screen's order (clamp at 0, halve, cap). The text is what differs
  // from the chrome laid above.
  if (cursor >= 0) {
    const int8_t* d5 = mWinGrad(5);
    for (int i = 0; i < CT_MENU_SAVE_SLOTS; i++) {
      if (i == cursor) continue;
      for (int yy = 16 + i * 32; yy < 48 + i * 32; yy++)
        for (int xx = 16; xx <= 239; xx++) {
          size_t o = ((size_t)yy * MW + xx) * 3;
          if (!memcmp(fb + o, svSnap + o, 3)) continue;
          for (int c = 0; c < 3; c++) {
            int v = (fb[o + c] >> 3) + d5[yy];
            if (v < 0) v = 0;
            v >>= 1;
            if (v > 31) v = 31;
            fb[o + c] = (uint8_t)((v << 3) | (v >> 2));
          }
        }
    }
  }
}

// (the load screen: menu mode 0, screen $0E: menu_load.c)

// (the shop: menu mode 2, screen $0C: menu_shop.c)
