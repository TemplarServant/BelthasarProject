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
#include "tables/menu_romdata.h" // baked menu ROM data (item/tech names, tech tables, config, categories)
#include "tables/menu_itemuse.h" // baked item-menu Use/Organize data ($7700 props + $CC effect tables)
#include "tables/menu_equip.h"   // baked equip data: the $7A00/$7B00/$7C00 item pages + the bonus/stat tables
#include "tables/menu_techrom.h" // baked tech data: the 37-group boundary/mask tables + the MP index page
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

#define MW 256
#define MH 224

// Alpha-blit an [w x hh] RGBA8888 bitmap (defined with the party sprites).
void mBlitRGBA(uint8_t* fb, const unsigned char* rgba, int w, int hh, int x0, int y0);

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
// The ribbon's colour window 2 (C2/9B92, the table at FF/BAAA): colour math is off inside the command box, x 64..191 on
// lines 96..143. A screen whose build leaves $0D13 alone (Config) keeps that channel for its build frame.
// menu2_config_toggles.md.
int mRibbonW2On;
int16_t mRibbonW2[MH][2];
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
const uint8_t* mChromeGlyph(int ti) {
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
void mSaveSlotColours(const CtMenuHost* h, const CtFrameSaveSlot slot[3]) {
  for (int i = 0; i < 3; i++) {
    mSlotColour[i] = slot[i].colour;
    mSlotSetLoad(h, slot[i].colour);
  }
}
// Which palette a caller passed. The palettes are `static const` in the tables headers, so every menu*.c holds its own
// copy and a pointer from menu_load.c or menu_form.c never equals menu.c's: compare the bytes (the first difference ends
// the compare at once for any other palette).
static int mPalIs(const uint8_t (*pal)[16][3], const uint8_t (*ref)[16][3]) {
  return pal == ref || (pal && memcmp(pal, ref, sizeof(uint8_t[8][16][3])) == 0);
}
const uint8_t* mSlotGlyph(const uint8_t (*pal)[16][3], int ti, int pl) {
  int k = ti - (0x300 - CT_MENU_CHROME_TILE0);
  if ((!mPalIs(pal, ctMenuChromeSavePal) && !mPalIs(pal, ctMenuChromeLoaderPal)) || k < 0 || k >= 20 || pl < 1 || pl > 3) return NULL;
  int v = mSlotColour[pl - 1];
  return (v > 0 && mSlotSetOk[v]) ? mSlotTile[v][k] : NULL;
}
const uint8_t* mChromeInk(const uint8_t (*pal)[16][3], int pl, int v) {
  if (v >= 8 && (mPalIs(pal, ctMenuChromeSavePal) || mPalIs(pal, ctMenuChromeLoaderPal)) && pl >= 1 && pl <= 3) {   // a slot's
                                                                            //   own colour (C2/ED08; the boot Load screen too)
    int c = mSlotColour[pl - 1];
    if (c > 0 && mSlotSetOk[c]) return mSlotRow[c][v - 8];
  }
  if (v >= 8 && (mPalIs(pal, ctMenuChromePal) || mPalIs(pal, ctMenuChromeSavePal))) {
    if (mWinLoaded && pl == 0) return mWinRow[v - 8];
    if (mWinDim >= 0 && pl == 4) return mWinDimRow[v - 8];
  }
  return pal[pl][v];
}
// The windowed half colour math (`math=07 half=1` inside W1 = 16..239): on a line of this band the PPU adds the fixed
// colour to the layer's colour, clamps at 0, halves, and only then caps at 31 -- one ALU pass, so a white border (31)
// + 8 reads 19, not the 15 that halving the capped sum gives. The boot Load screen's scroll chrome and the X menu's
// Save list use it.
uint8_t mHalfBand[MH];
uint8_t* mChromeZero;   // when set, mChromeTMPal2L marks the pixels its tiles leave at colour 0 (the layers below show)
int g_picUnseen;        // this frame's picture is not looked at (motion.h)
void mChromeTMPal2L(uint8_t* fb, const uint16_t* tm, int mode, const uint8_t (*pal)[16][3],
                           const int8_t* d5, int csTone) {
  if (g_picUnseen) return;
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
// its slot buttons (pal1/2/3). The Equip/Status screen and its preview tone the member boxes: mChromeMembers, below.
void CtMenuChrome(uint8_t* fb, int screen, int opt, int mode) {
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
  mChromeTMPal2L(fb, tm, mode, pal, mWinGrad(li), 0);
}
// The member select's windows (screen 1; `preview` = the ribbon's opt 0) with C2/9E76 over the member boxes: row
// `brightRow` keeps its palette, the others are dim. Both views use the same window list. Mode 0.
void mChromeMembers(uint8_t* fb, int preview, int brightRow) {
  static uint16_t scratch[CT_MENU_CHROME_TMW * CT_MENU_CHROME_TMH];
  const uint16_t* tm = preview ? ctMenuChromeRibbonTM[0] : ctMenuChromeEnteredTM[0];
  mChromeApplyCharSel(tm, scratch, brightRow);
  mChromeTMPal2L(fb, scratch, 0, ctMenuChromePal, mWinGrad(0), 0);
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
void mChromeRowsTM(uint8_t* fb, const uint16_t* tm, int rowLo, int rowHi, int colLo, int colHi, int yShift,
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
const uint8_t kStatCap[7] = { 0, 2, 1, 5, 3, 4, 6 };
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
static void mDrawRibbon(const CtMenuHost* h, uint8_t* fb, int menuOpt) {
  if (menuOpt < 0) menuOpt = 0; else if (menuOpt >= RIB_N) menuOpt = RIB_N - 1;
  // The ribbon box, on top of content, from the captured map: the ribbon's builder lays it after the member panels are
  // toned ($FF:BD2E's `02` copies the box, 16 x 6 cells, into (8,12) over the map C2/9E76 or C2/CC4F recoloured), so it
  // keeps its own palette even inside the selected panel's rows.
  CtMenuChrome(fb, 0, menuOpt, 1);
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
// Tech tables (screen 3, see CtMenuTechFill):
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

// The item list is direct-indexed (C2/AE43): row r = inventory slot ($0416 + r) for 10 rows, an empty slot a blank row
// (C2/B04B). The cursor graph is FF/B53E -> $7E:9380; C2/E964 places the hand at record[cell]'s first two bytes.
// menu2_item_rest.md.
#define ROM_ITEM_NAV 0x3FB53Eu                              /* FF/B53E -> $7E:9380 (menu_romdata.h) */
#define MI_NAVX(c)  mnuRom((long)ROM_ITEM_NAV + (long)(c) * 6)
#define MI_NAVY(c)  mnuRom((long)ROM_ITEM_NAV + (long)(c) * 6 + 1)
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
static void mBlitSprAnchored(uint8_t* fb, const uint8_t* blob, int cx, int feetY, int dim);
static const uint8_t* mPartyBlob(const CtMenuHost* h, int charId);
void mBlitPartySpr(const CtMenuHost* h, uint8_t* fb, int charId, int cx, int feetY, int dim);  // the blob at its animation pose, canvas-anchored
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

// One list row (C2/AE65): a slot's icon, name, count and category; an empty slot is a blank row (C2/B04B BEQ).
static void mItemRowFill(const CtMenuHost* h, const uint8_t* bag, int slot, CtFrameItemRow* r) {
  memset(r, 0, sizeof *r); r->icon = -1;
  if (slot < 0 || slot >= 0xF2) return;
  int id = bag[slot];
  if (id == 0) return;
  r->id = (uint8_t)id; r->count = bag[BR_INVENTORY_COUNT - BR_INVENTORY_ID + slot];
  CtMenuItemName(h->rom, h->romLen, id, r->name, sizeof r->name);   // a blank record (ids 1B-1D ..) draws no name
  r->usable = (uint8_t)(CtMenuItemUsable(id) != 0);       // $7700[id] & 0x02 -> BG palette 2, C2/AE83
  if (h->rom && h->romLen > 0x0C0B5EL + 11L * id)         // C2/B05A-B061: the whole 11-byte record $CC:0B5E + 11 id;
    r->icon = CtRomByte(h->rom, 0x400000L, (long)(0x0C0B5EL + 11L * id));   //   byte 0 = the type icon (a weapon's sword 0x20 ..;
                                                          //   FF = a blank tile)
  mCatName(h->rom, h->romLen, id, r->category, sizeof r->category);
}
// C2/B045's sprite word of target seat k: the centre in its high byte, the feet's line in its low one.
static int mItemSprWord(const CtMenuHost* h, int k) {
  if (!h->rom || h->romLen <= 0x2B045 + 6) return 0;
  return CtRomByte(h->rom, 0x400000L, (long)(0x2B045 + 2 * k)) | (CtRomByte(h->rom, 0x400000L, (long)(0x2B046 + 2 * k)) << 8);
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
  if (s->popCurve < 0 || !h->rom || h->romLen <= 0x3FCEBA + 0x60) return;
  int dy = CtRomByte(h->rom, 0x400000L, (long)(0x3FCEBA + s->popCurve));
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

// C2/9093: one member's number as OBJ digits -- the BCD value's positions (C2/F13F), leading zeros skipped, the first
// at the centre + C2:90F8[position], 8 px apart; tile 0x174 + digit, attr 31, in OBJ palette 0's colours 5-7. `palOff`
// = the ROM offset of the caller's four colours: FF/CB9C (a restore, C2/8F55) or FF/CBAC (a Tab, C2/B2A7).
// menu2_tech_effect.md.
void mItemPopDigits(const CtMenuHost* h, uint8_t* fb, int value, int positions, int cx, int y, long palOff) {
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
  uint8_t t = mem[BR_PARTY_CHAR_ID + a];                       // C2/C712 LDA $2980,X / STA $00
  mem[BR_PARTY_CHAR_ID + a] = mem[BR_PARTY_CHAR_ID + b];                 // C2/C71A LDA $2980,Y / C2/C71D STA $2980,X
  mem[BR_PARTY_CHAR_ID + b] = t;                               // C2/C720 LDA $00     / C2/C722 STA $2980,Y
}

// ---- The Form screen's entry gate (C2/C627) and the roster builder behind it (C2/CD2B) ----
// The screen opens when $0F0B + $0F0C >= 2 (C2/C62B-C634), else `STZ $67 / INC $68` sends it back to the ribbon. $0F0B
// = the active members not locked ($7F01DF & FF/F9BB[charId]); $0F0C = the non-empty reserves, scanned only when $0D36
// == 0 (C2/CD72). menu_open_items.md sec. 3.1/3.2.
#define MFORM_INSET  56    /* the Form panel's text column: MP_X + 56 = x 72 = tile col 9 */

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

enum { ITEM_POWER_MEAL = 0xC9 };                                       // C2/B32A CMP #C9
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
static void mPowerMealRoll(uint8_t* mem) {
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
  int x = CtMenuItemTabIndex(mem[BR_INVENTORY_ID + absSlot]);
  if (!x || !mem[BR_INVENTORY_COUNT + absSlot]) return 0;
  int pid = mem[BR_PARTY_CHAR_ID + tgtSlot];
  if (pid & 0x80) return 0;
  const uint8_t* sh = mem + BR_CHAR_SHEET + (size_t)(pid & 7) * 0x50;
  return sh[0x0B + CtRomByte(rom, 0x400000L, (long)(0x3FCF2BL + x))] < CtRomByte(rom, 0x400000L, (long)(0x3FCF32L + x)) ? 2 : 0;    // C2/B293-B2A3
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
  if (!rom || romLen < 0x3FCF3AL || !mem || x < 1 || x > 6 || tgtSlot < 0 || tgtSlot > 2) return;
  int pid = mem[BR_PARTY_CHAR_ID + tgtSlot];
  if (pid & 0x80) return;
  uint8_t* sh = mem + BR_CHAR_SHEET + (size_t)(pid & 7) * 0x50;
  int o = 0x0B + CtRomByte(rom, 0x400000L, (long)(0x3FCF2BL + x));
  int w = (sh[o] | (sh[o + 1] << 8)) + 1;                              // C2/B2FC INC $000B,X (16-bit)
  sh[o] = (uint8_t)(w & 0xFF); sh[o + 1] = (uint8_t)((w >> 8) & 0xFF);
  int b = 0x2F + CtRomByte(rom, 0x400000L, (long)(0x2B315L + x));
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
  // items confiscated (the Blackbird), which hides the bag in the Equip and Item screens (C2/90FC, field.c).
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
void mCharPanel(const CtMenuHost* h, uint8_t* fb, int x, int y, const CtMenuPanel* p, int textInset, int dim) {
  int x0 = x + textInset;
  // C2/A1EF (every panel builder: C2/A216, C2/AFED's B002, the Tech screen's BA32 / BEEF): `$0D5D` = 4 when
  // `$0D38[char]` (C2/813C: the effective max / 10) >= the current HP; string 06 prints the current HP in that
  // palette (BG1 palette 1, red; palette 5 when C2/9E76 dims the panel).
  const int lowHp = p->hpLow >= p->hp;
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
    int wpn = h->mem[BR_CHAR_SHEET + c * 0x50 + 0x29];
    long a = 0x110000L + 0x4B00 + 6L * CtRomByte(h->rom, 0x400000L, (long)(0x0D6CEC + wpn));   // C2/F5ED: $D1:4B00 + 6 * CD:6CEC[weapon]
    for (int k = 0; k < 3; k++)
      g_menuWpnPal[c][k] = (a + 2 * k + 1 < h->romLen) ? (uint16_t)(CtRomByte(h->rom, 0x400000L, (long)(a + 2 * k)) | (CtRomByte(h->rom, 0x400000L, (long)(a + 2 * k + 1)) << 8)) : 0;
  }
  g_menuWpnOn = 1;
}
// The rows a party sprite is plotted on (NULL: every row): the Tech screen's lines without OBJ, menu_tech_pic.c.
const uint8_t* mSprRowsOn;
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
      if (mSprRowsOn && !mSprRowsOn[dy]) continue;                // (a line whose TM has no OBJ: menu_tech_pic.c)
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
  if (!h || !h->mem || cell < 0) return;
  int e = h->mem[BR_PARTY_CHAR_ID + cell];
  if (e & 0x80) return;                                          // 2C99B BMI
  if (e < 8) g_mspr[e].want = (uint8_t)animId;                   // (`$1811 + e * 0x40`: past block 7 it is no block's)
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
  int spent = 0, budget = (h && h->mem) ? h->mem[MR_SPRITE_ADVANCE_BUDGET] : 1;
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
void mBlitPartySpr(const CtMenuHost* h, uint8_t* fb, int charId, int cx, int feetY, int dim) {
  mBlitPartySprPose(h, fb, charId, -1, cx, feetY, dim);
}
// The same at an explicit assembly frame `pose` (-1 = the animator's pose on screen): for a block the ROM drives by
// hand, like the Tech caster's block 7 while `$19D1` = 90 holds `$19E1`'s frame (C2/B4E6).
void mBlitPartySprPose(const CtMenuHost* h, uint8_t* fb, int charId, int pose, int cx, int feetY, int dim) {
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
// The ribbon main screen. The ROM shows the selected option's own screen live behind the floating icon box, so:
//   1) lay the BG2 chrome for this option (marble + that option's window panels), box skipped;
//   2) draw the option's preview content between the panels;
//   3) redraw the ribbon box on top, with the six icons and the two arrows.
void CtMenuRender(const CtMenuHost* h, uint8_t* fb, int menuOpt, int memberRow, int savePanel) {
  if (!h || !fb) return;
  if (menuOpt < 0) menuOpt = 0; else if (menuOpt > 5) menuOpt = 5;
  // (1) marble + this option's panels (ribbon box later); the drawers of Equip, Form and Save lay their own
  if (menuOpt != 0 && menuOpt != 4 && menuOpt != 5) CtMenuChrome(fb, 0, menuOpt, 0);
  switch (menuOpt) {
    case 0: {   // (2) the selected option's screen, live. Equip/Status: a full sub-screen behind the ribbon that
            // follows the kept cursor member ($0412), with no hand
            const CtMenuEquipState s = { .view = CT_EQUIP_SELECT, .preview = 1, .row = memberRow,
                                         .brightRow = memberRow };
            CtFrameEquipMenu f;
            CtMenuEquipFill(h, &s, &f); CtMenuDrawEquip(h, fb, &f); break; }
    case 1: {   // Item preview: no cursor (not entered yet), the list at its kept scroll $0416 (C2/9A4D zeroes it on a
            // ribbon move unless $0D88, the cursor memory, is set). The zeroing rebuilds nothing: a hover kept up while
            // the next tab builds is the list as it was built. menu2_item_rest.md.
            // No rows while the bag is confiscated: C2/AD91-AD98 `LDA $0D7E / BNE` -> the ribbon's Item builder (C2/AD50)
            // skips the row builder C2/AE43, and the back-to-ribbon exit C2/ADC3 only restores the bag (C2/9121), so the
            // rows stay as C2/ADD0's emptied list left them (leg 125, the Blackbird).
            CtMenuItemState s = { .cell = -1, .picked = -1, .info = -1 };
            if (h->mem) { s.scroll = h->mem[MR_ITEM_LIST_SCROLL] <= 232 ? h->mem[MR_ITEM_LIST_SCROLL] : 0;
                          s.noRows = h->mem[MR_BAG_CONFISCATED]; }
            CtFrameItemMenu f;
            CtMenuItemFill(h, &s, &f); CtMenuDrawItem(h, fb, &f); break; }
    case 2: {   // Tech preview: the party and the tabs alone
            CtMenuTechState s = { .row = -1, .selSlot = -1, .noList = 1, .tgt = -1, .colRow = -1, .pageTop = -1 };
            // $0418: 0 after a ribbon move (C2/9A5C), the screen's last tab after its B (C2/9B71 -> C2/B960 redraws no
            // tab)
            s.tab = (h->mem && h->mem[MR_TECH_TAB] < 3) ? h->mem[MR_TECH_TAB] : 0;
            CtFrameTechMenu f;
            CtMenuTechFill(h, &s, &f); CtMenuDrawTech(h, fb, &f); break; }
    case 3: {                                        // Config preview: no hand, no bottom bar
            CtMenuConfigState s = { .cell = -1, .nameN = -1, .valN = -1 };
            CtFrameConfigMenu f;
            CtMenuConfigFill(h, &s, &f); CtMenuDrawConfig(h, fb, &f); break; }
    // Form: the ribbon hover has no hand (the entered screen is this frame plus one hand sprite; cell = -1 as for the
    // Item preview).
    case 4: { CtMenuFormState s = { .preview = 1, .cursor = -1, .picked = -1 };
              CtFrameFormMenu f;
              CtMenuFormFill(h, &s, &f); CtMenuDrawForm(h, fb, &f); break; }
    case 5: {   // Save preview: no cursor -- the hover draws every row bright and no hand (CtMenuDrawSave lays its chrome:
            // the slots' own colours are in it)
            CtMenuSaveState s = { .cursor = -1, .hoverPanel = savePanel };
            CtFrameSaveMenu f;
            CtMenuSaveFill(h, &s, &f); CtMenuDrawSave(h, fb, &f); break; }
  }
  mDrawRibbon(h, fb, menuOpt);                       // (3) ribbon box + icons + arrows
}

// (the Equip/Status screen (menu screen 1), the gear list and the gear panel's slides: menu_equip.c)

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
  if (asW[MR_VWF_GLYPH_COUNT] == asW[MR_TYPEWRITER_STRIP_GEN_SEEN]) return;   // 2FAEC-2FAF4 -> C2/FB72 (the map's DMA only)
  asW[MR_TYPEWRITER_STRIP_GEN_SEEN] = asW[MR_VWF_GLYPH_COUNT];
  int dst = asW16(MR_TYPEWRITER_STRIP_VRAM), src = asW16(MR_TYPEWRITER_STRIP_SRC);
  for (int i = 0; i < 0x400; i++) {
    long va = 2L * dst + i - 2L * 0x7800;
    if (va >= 0 && va < (long)sizeof asV3) asV3[va] = asW[(src + i) & 0xFFFF];
  }
  int c = asW[MR_VWF_PEN_X];   // 2FB1C-2FB26: LSR / ADC #00, three times
  for (int k = 0; k < 3; k++) c = (c >> 1) + (c & 1);
  int b = (asW16(MR_TYPEWRITER_PEN_LAID) & 0xF8) >> 2;   // 2FB30-2FB37
  int x = (b + asW16(MR_TYPEWRITER_CELL_OFFSET) + asW16(MR_TYPEWRITER_MAP_CELL)) & 0xFFFF;
  int col = b >> 1;
  int y = (c - col) & 0xFFFF;
  int a = (col - 1 + asW16(MR_TYPEWRITER_CELL_TILE) + 0x10) & 0xFFFF;   // 2FB4D-2FB55
  for (int guard = 0; guard < 64; guard++) {                      // 2FB58-2FB68 (DEY / BNE)
    a &= 0xFFEF; asS16(x, a); a |= 0x10; asS16(x + 0x40, a); a = (a + 1) & 0xFFFF; x += 2;
    y = (y - 1) & 0xFFFF;
    if (!y) break;
  }
  asW[MR_TYPEWRITER_PEN_LAID] = asW[MR_VWF_PEN_X];   // 2FB6C-2FB6F
}
// C2/E5D3 on a new row, then C2/FA49: the map rows cleared, the strip and the cells' base, the task, C2/57DF.
void CtMenuAtbSelRestage(const uint8_t* rom, long romLen, int row) {
  if (!rom) return;
  asW[MR_DESC_DRAWN_ID] = (uint8_t)(row + 1); asW[BR_MSG_ID] = (uint8_t)(row + 1);   // 2E5DE-2E5E1
  asS16(MR_TYPEWRITER_MAP_CELL, 0x5248); asS16(MR_TYPEWRITER_MAP_VRAM, 0x6A20);   // 2E5E4-2E5ED
  asS16(BR_MSG_TABLE_PTR, 0xCF3B); asW[BR_MSG_TABLE_PTR + 2] = 0xFF;   // 2E5F0-2E5F8
  asW[MR_TYPEWRITER_CHARS_PER_FRAME] = 2; asS16(MR_TYPEWRITER_MAP_BYTES, 0x0200);   // 2E5FA-2E603
  asW[MR_VWF_MODE] = 0; asW[BR_MSG_DEST_PTR + 2] = 0x7E; asW[MR_TYPEWRITER_STRIP_GEN_SEEN] = 0; asS16(MR_TYPEWRITER_CELL_OFFSET, 0);   // 2FA4C-2FA59
  memset(asW + (asW16(MR_TYPEWRITER_MAP_CELL) & 0xFFC0), 0, (size_t)asW16(MR_TYPEWRITER_MAP_BYTES));   // 2FA5C-2FA6F: STZ + MVN
  asS16(BR_MSG_DEST_PTR, MR_VWF_STRIP_BUF); asS16(MR_TYPEWRITER_CELL_TILE, 0x3101); asS16(MR_TYPEWRITER_PEN_LAID, 8);   // 2FA72-2FA81
  asS16(MR_TYPEWRITER_STRIP_VRAM, 0x7800); asS16(MR_TYPEWRITER_STRIP_SRC, MR_VWF_STRIP_BUF);   // 2FA84-2FA8D
  CtVwfBegin(asW, rom, romLen);                                   // 2FA99 JSL C2/0003
  asTask = 1;                                                     // 2FA90-2FA96: slot 2
}
// One frame of the task (C2/FAA8): C2/5823 with the quota $0DC9, C2/FAE9; the end kills it, a newline (05) moves the map
// two rows down, the cells to the next group of 64 and the strip's VRAM 0x200 words on.
int CtMenuAtbSelTick(const uint8_t* rom, long romLen) {
  if (!asTask || !rom) return 0;
  asW[BR_MSG_CHAR_QUOTA] = asW[MR_TYPEWRITER_CHARS_PER_FRAME];
  CtVwfRun(asW, rom, romLen);                                     // 2FAB2 JSL C2/0009
  asUpload();                                                     // 2FAB6 JSR C2/FAE9
  int r = asW[BR_MSG_ENGINE_ANSWER];
  if (r == 0) { asTask = 0; return 0; }                           // 2FABC BEQ -> RTS (C2/8216)
  if (r == 5) {                                                   // 2FAC2-2FAE3
    asW[MR_TYPEWRITER_CELL_OFFSET] = (uint8_t)((asW[MR_TYPEWRITER_CELL_OFFSET] & 0xE0) + 0x80);
    asW[MR_TYPEWRITER_CELL_TILE] = (uint8_t)((asW[MR_TYPEWRITER_CELL_TILE] & 0xC0) + 0x41);
    asW[MR_TYPEWRITER_STRIP_GEN_SEEN] = 0; asW[MR_TYPEWRITER_STRIP_VRAM_HI] = (uint8_t)(asW[MR_TYPEWRITER_STRIP_VRAM_HI] + 2); asW[MR_TYPEWRITER_PEN_LAID] = 8;
  }
  return 1;
}
void CtMenuAtbSelKill(void) { asTask = 0; }                       // C2/E25F `LDA #74 / JSR C2/8255`: slot 2
int CtMenuAtbSelTyping(void) { return asTask; }
// The selector this frame, the cursor on `row`: its hand at the row's node of $FF:B7FA's graph ($9380: x, y per
// six-byte record) and the description as the typewriter has left it in BG3 (its map rows $5240-$543F, its characters as
// C2/FAE9 sent them).
void CtMenuAtbSelFill(const CtMenuHost* h, int row, CtFrameAtbSel* f) {
  f->windowColour = h->mem ? h->mem[MR_CFG_WORK + 6] : 0;
  long nd = 0x3FB7FBL + 6L * (row & 1);
  f->hand.on = 1;
  f->hand.x = CtRomByte(h->rom, h->romLen, nd); f->hand.y = CtRomByte(h->rom, h->romLen, nd + 1);
  for (int r = 0; r < CT_ATBSEL_ROWS; r++)
    for (int col = 0; col < 32; col++) f->cell[r][col] = (uint16_t)asW16(MR_BG3_MAP_BUF + (CT_ATBSEL_ROW0 + r) * 64 + col * 2);
  memcpy(f->chars, asV3, sizeof f->chars);
}

// (the Save screen and its overwrite prompt: menu_save.c, menu_save_pic.c)

// (the load screen: menu mode 0, screen $0E: menu_load.c)

// (the shop: menu mode 2, screen $0C: menu_shop.c)
