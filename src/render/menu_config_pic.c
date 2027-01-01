// menu_config_pic.c - the drawers of the Config screen (menu screen 4) and of screen $0D's battle-mode selector
// (docs/DECOUPLING_PLAN.md, phase P3). They read their frame parts (frame.h) alone, filled once a frame by
// menu_config.c's CtMenuConfigFill and menu_atbsel.c's CtMenuAtbSelFill; no WRAM is read here.
#include <string.h>
#include "rom_tables.h"
#include "menu.h"
#include "romview.h"
#include "tables/menu_chrome.h"       // the window cells and the menu's colours
#include "tables/menu_loader.h"       // the bar's name colours (ctLoaderVwfTone)
#include "tables/menu_configgrid.h"   // the icon grid: 10 setting icons + checkboxes + speed faces (RGBA)
#include "marks8.h"
#include "menu_priv.h"

// Draw a "12345678" number strip (n digits, 8 px pitch) at (sx,sy): all in the light dim ramp (drawGlyphDim2), then
// the current value cv (1..n) redrawn bright (pal0).
static void mCfgStrip(const CtMenuHost* h, uint8_t* fb, int sx, int sy, int cv, int n) {
  mDim = 2;
  for (int d = 1; d <= n; d++) { char s[2] = { (char)('0' + d), 0 }; mText(h, fb, s, sx + (d - 1) * 8, sy); }
  mDim = 0;
  if (cv >= 1 && cv <= n) { char s[2] = { (char)('0' + cv), 0 }; mText(h, fb, s, sx + (cv - 1) * 8, sy); }
}
// The settings' icons, in the grid's order.
static const uint8_t* const cfgIcon[10] = {
  CFG_ICON_STEREO, CFG_ICON_BATTLEMODE, CFG_ICON_SAVEMENU, CFG_ICON_SAVEBATTLE, CFG_ICON_SAVESKILL,
  CFG_ICON_BATTLESPEED, CFG_ICON_WINDOWCOLOR, CFG_ICON_BATTLEGAUGE, CFG_ICON_CONTROLPAD, CFG_ICON_SKILLINFO };
// Both renderers ink from the y they are handed (the bar's ink rows 188..196).
void mBarVwf(const CtMenuHost* h, uint8_t* fb, const char* s, int x, int y,
                    const uint8_t tone[4][3]) {
  if (h->vwfDraw) { h->vwfDraw(fb, s, x, y, tone); return; }
  mTextRaw(h, fb, s, x, y);         // no VWF on this host -> the 8x8 menu font
}
// The columns of each line that the ribbon's window 2 keeps out of the colour math (C2/9B92, the table at FF/BAAA): its
// command box, x 64..191 on lines 96..143. 0 without the ROM. menu2_config_toggles.md.
static int cfgRibbonWindow(const CtMenuHost* h, int16_t w[MH][2]) {
  if (!h->rom || h->romLen < ROM_RIBBON_WINDOW_HDMA + 64) return 0;
  for (int y = 0; y < MH; y++) { w[y][0] = 1; w[y][1] = 0; }
  long a = ROM_RIBBON_WINDOW_HDMA; int line = 0;
  for (int g = 0; g < 16 && CtRomByte(h->rom, h->romLen, a); g++, a += 5) {
    int n = CtRomByte(h->rom, h->romLen, a) & 0x7F, l = CtRomByte(h->rom, h->romLen, a + 3), r = CtRomByte(h->rom, h->romLen, a + 4);
    for (int k = 0; k < n && line < MH; k++, line++) { w[line][0] = (int16_t)l; w[line][1] = (int16_t)r; }
  }
  return 1;
}
// Config (opt3), its background too: left = a 2 x 5 grid of 16x16 setting icons with checkboxes,
// right = the value panel. The bottom bar: C2/C4BC -> C2/F943 renders the name through the VWF and the value after it,
// yellow. menu_phase2.md.
void CtMenuDrawConfig(const CtMenuHost* host, uint8_t* fb, const CtFrameConfigMenu* f) {
  if (!host || !fb) return;
  CtMenuHost art = *host; art.mem = NULL;                    // (the text and the art alone)
  const CtMenuHost* h = &art;
  { int16_t box[MH][2];
    const int out = f->ribbonWindow && cfgRibbonWindow(h, box);
    CtMenuChrome(&(MenuChromeLook){ .h = h, .windows = &f->windows, .noMath = out ? (const int16_t (*)[2])box : NULL }, fb, f->preview ? 0 : 4, 3, 0); }
  // -- left grid: 10 cells (cursors 0-9). Col A icon x24/box x40, col B icon x72/box x88; rows y{24..152}.
  static const int rowY[5] = { 24, 56, 88, 120, 152 };
  for (int c = 0; c < 10; c++) {
    int col = c / 5, iy = rowY[c % 5];
    int ix = col ? 72 : 24, bx = col ? 88 : 40;
    mBlitRGBA(fb, cfgIcon[c], 16, 16, ix, iy);
    mBlitRGBA(fb, f->box[c] ? CFG_CHECKBOX_CHECKED : CFG_CHECKBOX_EMPTY, 16, 16, bx, iy);
  }
  // -- right value panel: category icons (x120) + value rows.
  mBlitRGBA(fb, CFG_ICON_BATTLESPEED, 16, 16, 120, 28);      // cassette heads the 3 speed rows
  mBlitRGBA(fb, CFG_ICON_WINDOWCOLOR, 16, 16, 120, 52);      // window heads the window-color row
  mBlitRGBA(fb, CFG_ICON_BATTLEGAUGE, 16, 16, 120, 76);      // capsule heads the battle-gauge row
  mBlitRGBA(fb, CFG_ICON_CONTROLPAD,  16, 16, 120, 100);     // gamepad heads the button map
  mBlitRGBA(fb, CFG_FACE_LEFT,  16, 8, 136, 24);             // faces flank the Battle-Gauge-Speed strip
  mBlitRGBA(fb, CFG_FACE_RIGHT, 16, 8, 216, 24);
  mCfgStrip(h, fb, 152, 24, f->gaugeSpeed, 8);               // Battle Gauge Speed
  mText(h, fb, "Fast", 144, 32); mText(h, fb, "Slow", 192, 32);  // Battle Speed (no marker: not ported)
  mCfgStrip(h, fb, 152, 40, f->messageSpeed, 8);             // Battle Mes. Speed
  mCfgStrip(h, fb, 152, 56, f->windowColour, 8);             // Window Color
  // Battle Gauge: Off / 1 / 2 on row y80 (its icon at y76).
  { int bg = f->gauge;
    mDim = (bg != 0) ? 2 : 0; mText(h, fb, "Off", 144, 80); mDim = 0;   // same light dim ramp as
    mDim = (bg != 1) ? 2 : 0; mText(h, fb, "1", 184, 80); mDim = 0;     //   mCfgStrip above
    mDim = (bg != 2) ? 2 : 0; mText(h, fb, "2", 208, 80); mDim = 0; }
  // Control Pad button map, 12 px pitch from y100.
  static const char* const bmL[6] = { "Confirm", "Cancel", "Menu", "Dash", "Map", "Warp" };
  for (int i = 0; i < 6; i++) {
    int by = 100 + i * 12;
    mText(h, fb, bmL[i], 144, by);
    for (int k = 0; k < 3; k++) mCodeAt(h, fb, f->button[i][k], 208 + k * 8, by);
  }
  // -- the hand: mHandCursor's sprite inks 3 px inside its place.
  if (f->hand.on) mHandCursor(h, fb, f->hand.x, f->hand.y);
  // -- bottom bar: a setting's icon + name + value.
  if (!f->bar) return;
  if (f->barIcon >= 0) mBlitRGBA(fb, cfgIcon[f->barIcon], 16, 16, 24, 184);
  if (f->barName[0]) mBarVwf(h, fb, f->barName, MI_HX + 40, 188, ctLoaderVwfTone);
  if (f->barValue[0]) {
    uint8_t yellow[4][3];
    CtMenuYellowPal(h->rom, h->romLen, yellow);
    mBarVwf(h, fb, f->barValue, f->barValueX, 188, yellow);
  }
}

// ---- Screen $0D's battle-mode selector (C2/E576; the ROM's lists are described in menu.c) ----
// BG1's string (C2/EF48 -> C2/EF7E as $FF:C429's op 06 runs it, $5F = 80): 01 a row down, 02 goto ($2E00 + word), 0A the
// attribute byte, a code >= 10 a cell.
static void asBg1Map(const CtMenuHost* h, uint16_t map[32][32]) {
  memset(map, 0, sizeof(uint16_t) * 32 * 32);
  int idx = CtRomByte(h->rom, h->romLen, ROM_ATBSEL_TITLE_ARGS) | (CtRomByte(h->rom, h->romLen, ROM_ATBSEL_TITLE_ARGS + 1) << 8);
  int x0 = CtRomByte(h->rom, h->romLen, ROM_ATBSEL_TITLE_ARGS + 2), y0 = CtRomByte(h->rom, h->romLen, 0x3FC430L);
  int f88 = CtRomByte(h->rom, h->romLen, 0x3FC431L);
  long a = ROM_BANK_FF + (CtRomByte(h->rom, h->romLen, ROM_MENU_STRING_PTRS + 2L * idx) | (CtRomByte(h->rom, h->romLen, ROM_MENU_STRING_PTRS + 1 + 2L * idx) << 8));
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
void CtMenuDrawAtbSel(const CtMenuHost* host, uint8_t* fb, const CtFrameAtbSel* f) {
  if (!host || !fb) return;
  CtMenuHost art = *host; art.mem = NULL;                        // (the ROM's and the host's art alone)
  const CtMenuHost* h = &art;
  memset(fb, 0, (size_t)MW * MH * 3);                            // the backdrop, CGRAM 0
  if (!h->rom || h->romLen < 0x400000L) return;
  // BG2: $FF:C429's op 04 window, in the window colour's cells and the list's ramp (C2/86DD over $FF:BC5E).
  static uint16_t tm[CT_MENU_CHROME_TMW * CT_MENU_CHROME_TMH];
  memset(tm, 0, sizeof tm);
  mRomWindowCells(h, tm, CtRomPtr(h->rom, h->romLen, ROM_ATBSEL_WINDOW_ARGS, 6), f->windowColour);
  mChromeTM(&(MenuChromeLook){ .h = h, .windows = &f->windows }, fb, tm, 2, ctMenuChromePal, mWinGrad(9));
  // BG1: the string's cells at the VOFS of $FF:BA1B's HDMA (lines 0-79 FFFF, then 0003).
  static uint16_t map[32][32];
  asBg1Map(h, map);
  for (int r = 0; h->words && r < 32; r++) h->words->cells(map[r], 32, 0);   // (a pack's words: its two rows)
  for (int y = 0; y < MH; y++) {
    int L = y + 1, line = (L + (L < 80 ? -1 : 3)) & 0xFF;
    for (int col = 0; col < 32; col++) {
      uint16_t e = map[line >> 3][col];
      int t = e & 0x3FF, pl = (e >> 10) & 7, gy = (e & 0x8000) ? 7 - (line & 7) : (line & 7);
      if (!t) continue;
      for (int xx = 0; xx < 8; xx++) {
        int gx = (e & 0x4000) ? 7 - xx : xx, v = 0;
        if (t >= 0x180 && t < 0x1A4) {                            // $FF:F008, 4bpp
          long g = ROM_ATBSEL_TITLE_TILES + 32L * (t - 0x180);
          int p0 = CtRomByte(h->rom, h->romLen, g + 2 * gy), p1 = CtRomByte(h->rom, h->romLen, g + 2 * gy + 1);
          int p2 = CtRomByte(h->rom, h->romLen, g + 16 + 2 * gy), p3 = CtRomByte(h->rom, h->romLen, g + 17 + 2 * gy);
          int bit = 7 - gx;
          v = ((p0 >> bit) & 1) | (((p1 >> bit) & 1) << 1) | (((p2 >> bit) & 1) << 2) | (((p3 >> bit) & 1) << 3);
        } else if (t >= 0x1A4 && t < 0x1B0) {                     // $FF:F488, the low planes
          long g = ROM_ATBSEL_LABEL_TILES + 16L * (t - 0x1A4);
          int p0 = CtRomByte(h->rom, h->romLen, g + 2 * gy), p1 = CtRomByte(h->rom, h->romLen, g + 2 * gy + 1), bit = 7 - gx;
          v = ((p0 >> bit) & 1) | (((p1 >> bit) & 1) << 1);
        } else if ((t < 0x100 || t >= CT_MARK_TILES) && h->menuFont2bpp) {   // the menu font (C2/968D), the low planes; its letters with an accent
          uint8_t own[16];
          const uint8_t* g = CtMarkTile(h->menuFont2bpp, t, own);
          int bit = 7 - gx;
          v = ((g[2 * gy] >> bit) & 1) | (((g[2 * gy + 1] >> bit) & 1) << 1);
        }
        if (!v) continue;
        int px = col * 8 + xx;
        if (px >= MW) continue;
        long pal = (pl == 4) ? ROM_ATBSEL_TITLE_COLOURS : ROM_UI_COLOURS;             // CGRAM rows 4 ($9500 <- $FF:CE9A) and 0
        asRgb(h, pal, v, fb + ((size_t)y * MW + px) * 3);
      }
    }
  }
  // OBJ: the hand on the row.
  if (f->hand.on) mHandCursor(h, fb, f->hand.x, f->hand.y);
  // BG3 (priority 1): the description at VOFS 1, or a pack's words in its lines' places (from column 5, four rows into the tiles).
  uint8_t tone[4][3];
  for (int v = 0; v < 4; v++) asRgb(h, 0x3F9C78L, v, tone[v]);
  for (int l = 0; l < 2; l++) if (f->words[l][0]) mBarVwf(h, fb, f->words[l], 40, (CT_ATBSEL_ROW0 + 2 * l) * 8 + 2, tone);
  for (int y = 0; y < MH; y++) {
    int line = (y + 2) & 0xFF, r = line >> 3;
    if (r < CT_ATBSEL_ROW0 || r >= CT_ATBSEL_ROW0 + CT_ATBSEL_ROWS) continue;
    if (r < CT_ATBSEL_ROW0 + 4 && f->words[(r - CT_ATBSEL_ROW0) >> 1][0]) continue;
    for (int col = 0; col < 32; col++) {
      int e = f->cell[r - CT_ATBSEL_ROW0][col], t = e & 0x3FF;
      long o = 16L * (t - 0x100);
      if (t < 0x100 || o + 16 > (long)sizeof f->chars) continue;
      int gy = (e & 0x8000) ? 7 - (line & 7) : (line & 7);
      for (int xx = 0; xx < 8; xx++) {
        int gx = (e & 0x4000) ? 7 - xx : xx, bit = 7 - gx;
        int v = ((f->chars[o + 2 * gy] >> bit) & 1) | (((f->chars[o + 2 * gy + 1] >> bit) & 1) << 1);
        if (!v) continue;
        asRgb(h, 0x3F9C78L, v, fb + ((size_t)y * MW + col * 8 + xx) * 3);   // BG3 palette 4: $FF:9C78
      }
    }
  }
}
