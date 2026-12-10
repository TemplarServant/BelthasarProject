// host_text.c - the text the Belthasar program draws: the dialogue font and its glyphs, the field's text box and
// its window, the decision box, the menu font, and the name-entry screen.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include "SDL.h"
#include "rom_verify.h"
#include "romview.h"
#include "scene.h"
#include "assets.h"
#include "lz.h"
#include "ct_vm.h"
#include "field_vm.h"
#include "battle.h"
#include "settings.h"
#include "present.h"
#include "motion.h"
#include "fieldnative.h"
#include "widext.h"
#include "menu.h"
#include "audio.h"
#include "wipe.h"
#include "vwf.h"
#include "datapack.h"
#include "tables/battle_hud.h"   // the strip's rows (the box clears them)
#include "field_host.h"
#include "host_text.h"

// ---- Dialogue font (the cGlyph/cGlyphW/cText helpers of main.c runField) ----
static int cGlyph(int ch) {
  if (ch >= 'A' && ch <= 'Z') return ch - 'A';
  if (ch >= 'a' && ch <= 'z') return 26 + ch - 'a';
  if (ch >= '0' && ch <= '9') return 52 + ch - '0';
  if (ch >= 0xA0 && ch <= 0xF3) return ch - 0xA0;   // raw CT charset codes (0xF1 = the ellipsis,
                                                    // 0xF0 hearts, 0xEE notes... see text.py)
  switch (ch) { case '!': return 62; case '?': return 63; case '/': return 64; case ':': return 67;
    case '(': return 69; case ')': return 70; case '\'': return 71; case '.': return 72;
    case ',': return 73; case '-': return 75; case '"': return 65; case '&': return 68;
    case '=': return 74; case '+': return 76; case '%': return 77; case '#': return 83;
    default: return -1; }
}
// The packed dialogue strings are UTF-8 (text.py decode); the field renderer is byte-based.
// Convert the few multibyte specials back to their ORIGINAL CT charset codes so they render
// (the '...' in "did you...?" is U+2026 = CT 0xF1).
int tbConvert(const char* s, int len, char* out, int cap) {
  int o = 0;
  for (int i = 0; i < len && o < cap - 1; i++) {
    unsigned char c = (unsigned char)s[i];
    if (c == 0xE2 && i + 2 < len) {
      unsigned char b1 = (unsigned char)s[i + 1], b2 = (unsigned char)s[i + 2];
      i += 2;
      if (b1 == 0x80 && b2 == 0xA6) out[o++] = (char)0xF1;        // ellipsis
      else if (b1 == 0x80 && b2 == 0x9D) out[o++] = (char)0xE2;   // the closing quote (0xE1 opens: '"')
      else if (b1 == 0x99 && b2 == 0xA5) out[o++] = (char)0xF0;   // heart
      else if (b1 == 0x99 && b2 == 0xAB) out[o++] = (char)0xEE;   // note
      else if (b1 == 0x88 && b2 == 0x9E) out[o++] = (char)0xF2;   // infinity
      else if (b1 == 0x80 && b2 == 0x94) out[o++] = '-';          // em-dash fallback
      continue;                                                   // unknown seq: dropped
    }
    if (c >= 0x80) continue;                                      // stray non-ASCII: dropped
    out[o++] = (char)c;
  }
  out[o] = 0;
  return o;
}

static int cGlyphW(const uint8_t* font, int gi) {
  if (gi < 0 || gi >= FONT_GLYPHS) return 5;
  return font[gi];
}
// glyph row clip band, used while the textbox scrolls (glyphs slide under the frame)
static int tbClipY0 = -1, tbClipY1 = 1 << 30;
// the real window bitmap (CT_ASSET_WINDOW, lifted from the oracle fb): [h u8] + 256*h*3 RGB
const uint8_t* tbWinPx = NULL;
int tbWinH = 0;
int tbWinGen = 0;                           // bumped whenever tbWinPx's picture changes (the window colour)
// The dialogue font, module-scoped so the headless battle-shot callback can composite the same overlays the
// interactive compose does. Set once with the other CT_ASSET_* lifts; NULL until then.
const uint8_t* g_font = NULL;
int tbCream = 0;                            // 1 = textbox palette (white text on the grey window)
// The field box's text is BG3 palette 2: its glyph colours 1-3 are CGRAM words 9, 10, 11 of the page C0/712E uploads (the
// field's $7E:2200). Most locations leave them 0C63 18C6 739C (24 / 49 / 231, cDrawGlyph's default tones), but a battle's
// return can change them (after the Naga-ette fight in the Manoria cathedral: 1483 4A51 7FFF). Set by the field's two box
// draws (the plain box and the decision box) to the uploaded page; NULL elsewhere (the battle's and the menus' text).
const uint8_t* g_tbTextCgram = NULL;
// CT_TBTRACE census: one box op produces one window (C0/1FCD creates it, C0/204D-204F destroys it, and the op's
// completion arm C0/3635 never re-creates it; see CtSceneTextboxUnparking).
int g_tbBoxes = 0, g_tbWindows = 0, g_tbReopen = 0;
// Render a dialogue-font glyph with an explicit 3-tone palette (tone[1]=shadow, [2]=AA, [3]=body).
static int cDrawGlyphP(uint8_t* fb, const uint8_t* font, int gi, int x, int y, const uint8_t tone[4][3]) {
  if (gi < 0) return 5;
  const uint8_t* g = font + FONT_GLYPHS + gi * 48;
  for (int ry = 0; ry < 12; ry++) {
    int p0 = g[ry * 4] | (g[ry * 4 + 1] << 8), p1 = g[ry * 4 + 2] | (g[ry * 4 + 3] << 8);
    if (y + ry < tbClipY0 || y + ry >= tbClipY1) continue;
    for (int rx = 0; rx < 12; rx++) {
      int bit = 11 - rx;
      int c = ((p0 >> bit) & 1) | (((p1 >> bit) & 1) << 1);
      if (c) plot(fb, x + rx, y + ry, tone[c][0], tone[c][1], tone[c][2]);
    } }
  return cGlyphW(font, gi);
}
static int cDrawGlyph(uint8_t* fb, const uint8_t* font, int gi, int x, int y) {
  if (gi < 0) return 5;
  const uint8_t* g = font + FONT_GLYPHS + gi * 48;
  // the glyphs are 3-tone with the drop shadow baked in: colour 3 = body, colour 1 = the shadow on each
  // stroke's right/bottom, colour 2 = mid anti-alias. One pass, no synthetic shadow.
  uint8_t tone[4][3];
  tone[1][0] = 24; tone[1][1] = 24; tone[1][2] = tbCream ? 24 : 56;          // shadow
  tone[2][0] = tbCream ? 49 : 64; tone[2][1] = tbCream ? 49 : 72; tone[2][2] = tbCream ? 49 : 120;  // AA
  tone[3][0] = tbCream ? 231 : 248; tone[3][1] = tone[3][0]; tone[3][2] = tbCream ? 231 : 248;      // body
  if (tbCream && g_tbTextCgram)                       // the field box: BG3 palette 2, CGRAM 9..11 (g_tbTextCgram)
    for (int c = 1; c <= 3; c++) {
      uint16_t w = (uint16_t)(g_tbTextCgram[(8 + c) * 2] | (g_tbTextCgram[(8 + c) * 2 + 1] << 8));
      int r5 = w & 0x1F, g5 = (w >> 5) & 0x1F, b5 = (w >> 10) & 0x1F;
      tone[c][0] = (uint8_t)((r5 << 3) | (r5 >> 2)); tone[c][1] = (uint8_t)((g5 << 3) | (g5 >> 2));
      tone[c][2] = (uint8_t)((b5 << 3) | (b5 >> 2));
    }
  for (int ry = 0; ry < 12; ry++) {
    int p0 = g[ry * 4] | (g[ry * 4 + 1] << 8), p1 = g[ry * 4 + 2] | (g[ry * 4 + 3] << 8);
    if (y + ry < tbClipY0 || y + ry >= tbClipY1) continue;
    for (int rx = 0; rx < 12; rx++) {
      int bit = 11 - rx;
      int c = ((p0 >> bit) & 1) | (((p1 >> bit) & 1) << 1);
      if (c) plot(fb, x + rx, y + ry, tone[c][0], tone[c][1], tone[c][2]);
    } }
  return cGlyphW(font, gi);
}
static int wordW(const uint8_t* font, const char* s, int i, int j) {
  int w = 0; for (int k = i; k < j; k++) { int g = cGlyph((unsigned char)s[k]); w += g < 0 ? 5 : cGlyphW(font, g); } return w;
}
// Dialogue box geometry and look, sampled from the oracle (Mom's allowance box): full-width window, 72px tall, top (y=8)
// or bottom (y=CAMH-80) per the script opcode (0xC1/C3 top, 0xC2/C4 bottom, 0xBB/C0 by the player's screen half); double
// light frame with rounded corners; the default grey scheme's blue-grey gradient (115,123,132)->(0,8,16) with a diamond
// weave; white text with a dark shadow; 16px line height.
// Four lines a page, and a page clears; there is no scroll. The typewriter C0/2126 keeps the line cursor $0131: a line
// code (05-08) steps it at 215B (`CMP #03 / BNE INC`, 3 wraps to 0), a page code (09-0C) zeroes it at 2161, and a line
// code met on line 3 goes to 21D8 = state 7, whose advance (2058) is state 8, the page ramp 1FB4/1FC0 that clears the
// window (JSR C0/20B2) and restarts the cursor. disasm/notes/textbox.md.
const uint8_t* menuFont;   // (CT_ASSET_MENUFONT, below: the decision hand's characters, drawChoiceBox)
#define TB_X0    8
#define TB_LINEH 16

// The text's first row in the window: the glyph rows sit at window top + 10 + 16k (measured on two oracle boxes, the
// tent keeper's bottom box and Marle's top box).
#define TB_TEXTY 10

// The pause and the self-closing end -- the dialogue's code 03 (C2/5945: one argument byte). The packer (assets/text.py)
// emits `03 n` as TB_PAUSE + two letters ('A' + n >> 4, 'A' + n & 15) and `03 00` as TB_AUTOEND, the string's end. Neither
// is drawn: tbStripPauses takes them out after the names are resolved and keeps where each pause stood, and the typewriter
// spends one iteration on each (C0/2176 -> 21A8, CtSceneTextboxPause).
#define TB_PAUSE   '\x03'
#define TB_AUTOEND '\x04'

// Removes the markers in place; tbPausePos[k] = the position in the stripped string the pause stood before, tbPauseArg[k]
// its n. Returns the new length; *autoEnd = the string ended on `03 00`.
int tbStripPauses(char* s, int len, int* pausePos, int* pauseArg, int* nPause, int* autoEnd) {
  int o = 0; *nPause = 0; *autoEnd = 0;
  for (int i = 0; i < len; i++) {
    if (s[i] == TB_AUTOEND) { *autoEnd = 1; break; }
    if (s[i] == TB_PAUSE && i + 2 < len) {
      int n = ((s[i + 1] - 'A') << 4) | (s[i + 2] - 'A');
      if (*nPause < TB_MAXPAUSE) { pausePos[*nPause] = o; pauseArg[*nPause] = n & 0xFF; (*nPause)++; }
      i += 2; continue;
    }
    s[o++] = s[i];
  }
  s[o] = 0;
  return o;
}
// The window's default grey scheme, resampled from the oracle: full width, double light frame (173,181,181 / white /
// dark gap) with rounded corners, a blue-grey gradient fill (115,123,132)->(0,8,16) with a faint diamond weave. (The
// Options menu offers 8 window colour schemes; grey is the default.)
int tbAnimBand = 1 << 20;                   // half-height of the visible band (px)
uint8_t g_tbBg3Row[CAMH], g_tbBoxRow[CAMH];   // per fb row: BG3 on / a line of the box (not the map's block)
int g_tbBg3On = 0;
// Per fb row, what HDMA channel 6 ($2131 CGADSUB, $2132 COLDATA) and channel 4's TS leave for that line (fieldHdmaTmRows),
// with CGWSEL / WOBJSEL as the field NMI pushes them ($0BDE / $0BDB, C0/EC25 / EC37). g_tbMathOn = channel 6 was walked.
uint8_t g_tbMath[CAMH], g_tbTs[CAMH], g_tbFix[CAMH][3];
uint8_t g_tbCgwsel = 0, g_tbWobjsel = 0;
int16_t g_tbWinL[256], g_tbWinR[256];        // channel 5's window 1 edges per line ($2126 / $2127), when on
int g_tbWinOn = 0;
int g_tbMathOn = 0;
// The field window's BG1 pixels: the CGRAM index of each of the window's 80 x 256 pixels (0 = transparent, the backdrop),
// from the tiles, map and attributes fieldWindowFromRom builds (C0/6E5C, C0/29F7). g_winIdxOk once built.
uint8_t g_winIdx[256 * 80];
int g_winIdxOk = 0;
// The field box as the PPU draws it. The window is BG1 (vscroll 956 on every box line: the rows map 1:1 onto the window's
// tilemap rows, also while the band ramps -- the band only clips), its colours CGRAM's (g_tbTextCgram), and its gradient
// each line's colour math: channel 6's CGADSUB and fixed colour under ppu_handlePixel's rule. A BG1 pixel takes the math
// when CGADSUB bit 0 is set, the backdrop when bit 5 is; the operand is the fixed colour (the box's lines have TS 00, so
// the half does not apply when CGWSEL adds the sub screen), subtracted when bit 7 is set; clipped to 0..31 per channel.
// The box's lines point channel 6 at FD/D52D's records (ADD 8..1, SUBTRACT 0..7, five lines a step), except the band's
// last line, which carries the map's record while channel 4 still shows the window (CGADSUB 24 with TM 01: the window's
// raw colour). The bitmap (g_winRom, the menus' source and this one's fallback) has the full-open gradient in every row.
// Returns 0 when the line state is not one this models (the caller keeps the bitmap): a colour window with a clip or
// prevent mode, or a sub screen on a line the math adds it to.
static int drawCtWindowPpu(uint8_t* fb, int top, int y0c, int y1c) {
  if (!g_winIdxOk || !g_tbMathOn || !g_tbTextCgram) return 0;
  int clip = (g_tbCgwsel >> 6) & 3, prev = (g_tbCgwsel >> 4) & 3, addSub = (g_tbCgwsel & 0x02) != 0;
  // The colour window decides per pixel: WOBJSEL bits 4-5 (window 1 on, inverted) with channel 5's edges a line (WH0 /
  // WH1, DMAP 41). MEASURED on the rule's cartridge, playthrough leg 122 (f72975, the box's band in Lavos's room):
  // WOBJSEL 20, CGWSEL 12 (prevent outside the window), W1 00..FF on the band's lines, so its last line takes its own
  // record (CGADSUB 17, COLDATA 0: the raw colours); the bitmap's full-open gradient was 4 steps darker there.
  const int colWin = (g_tbWobjsel & 0x20) != 0, colInv = (g_tbWobjsel & 0x10) != 0;
  if ((g_tbWobjsel & 0xA0) && (clip || prev) && (!g_tbWinOn || (g_tbWobjsel & 0x80))) {   // (window 2: WOBJLOG, not here)
    static int said = 0;
    if (!said) { said = 1; fprintf(stderr, "tbwindow: WOBJSEL=%02X CGWSEL=%02X -- colour window not modelled, bitmap kept\n",
                                   g_tbWobjsel, g_tbCgwsel); }
    return 0;
  }
  for (int y = 0; y < TB_H; y++) {
    int line = top + y;
    if (line < 0 || line >= CAMH || line < y0c || line >= y1c) continue;
    if (addSub && g_tbTs[line] && (g_tbMath[line] & 0x21)) {
      static int said = 0;
      if (!said) { said = 1; fprintf(stderr, "tbwindow: line %d TS=%02X with CGWSEL=%02X -- sub screen not modelled\n",
                                     line, g_tbTs[line], g_tbCgwsel); }
      return 0;
    }
  }
  // (the colour window's state per pixel, false with WOBJSEL's colour bits clear: clip / prevent mode 1 always, 2 never)
  for (int y = 0; y < TB_H; y++) {
    int line = top + y;
    if (line < 0 || line >= CAMH || line < y0c || line >= y1c) continue;
    int m = g_tbMath[line], sub = (m & 0x80) != 0, half = (m & 0x40) && !addSub;
    const uint8_t* fx = g_tbFix[line];
    uint8_t* dst = fb + ((size_t)line * CAMW) * 3;
    for (int x = 0; x < 256; x++) {
      int in = colWin ? ((x >= g_tbWinL[line] && x <= g_tbWinR[line]) ^ colInv) : 0;
      int clipAll = clip == 3 || (clip == 1 && !in) || (clip == 2 && in);
      int prevAll = prev == 3 || (prev == 1 && !in) || (prev == 2 && in);
      int ci = g_winIdx[y * 256 + x];
      uint16_t w = (uint16_t)(g_tbTextCgram[ci * 2] | (g_tbTextCgram[ci * 2 + 1] << 8));
      int on = ci ? (m & 0x01) : (m & 0x20);
      int c5[3] = { w & 31, (w >> 5) & 31, (w >> 10) & 31 };
      for (int c = 0; c < 3; c++) {
        int v = clipAll ? 0 : c5[c];
        if (on && !prevAll) {
          v = sub ? v - fx[c] : v + fx[c];
          if (half) v >>= 1;
          v = v < 0 ? 0 : v > 31 ? 31 : v;
        }
        dst[x * 3 + c] = (uint8_t)((v << 3) | (v >> 2));
      }
    }
  }
  return 1;
}
// The boxes with the bottom lines drawn (a mod, settings.h fillBottomLines): the picture is 224 lines tall instead of the
// SNES's 211, and a screen-fixed box -- the dialogue window, the fight's HUD strip and its message window -- keeps its place
// in it in proportion: the share of the free height above it stays what it was, so a box at the top moves a line at most
// and one at the bottom keeps its bottom margin (the bottom dialogue window 131..210 -> 144..223). The box is drawn as
// ever, at its own lines and with the per-line tables those lines carry, over the picture raised by the shift; lowering it
// back puts the picture where it was and the box `dy` lines down. g_fillBoxOn is set per frame by the compose (the
// interactive run with the mod on, where the V-IRQ would have blanked the lines); off, nothing here runs.
static uint8_t g_fillBoxSave[CAMW * CAMH * 3];
// The overscan scale (hostDstRect) cuts lines off the bottom: the boxes then share only the 13 lines less the cut, so a
// box at the bottom ends on the last line shown.
static int fillBoxDyOf(int top, int h) {
  const int room = 211 - h, extra = 13 - g_overscanCutBottom;
  if (!g_fillBoxOn || room <= 0 || top < 0 || extra <= 0) return 0;
  int dy = (extra * top + room / 2) / room;
  return dy > extra ? extra : dy;
}
// ...and in a fight the lines a lowered box leaves -- the top `dy` of its own band, which the SNES never shows as the arena
// -- show the arena, so they take the arena's shake and its effects as the nearest arena line has them (as the widescreen's
// sides of the band do): rows[y] = 1 for those lines, both boxes' sides (the HUD's and the message window's, $CA22).
void fillBoxArenaRows(const uint8_t* mem, uint8_t* rows) {
  memset(rows, 0, CAMH);
  if (!g_fillBoxOn || !mem) return;
  const int bottom = battleWindowsBottom(mem);
  const int top[2] = { bottom ? CT_BHUD_Y0 : CT_BHUD_Y0_TOP, bottom ? CT_BRESULT_Y_TOP : CT_BRESULT_Y_BOTTOM };
  const int h[2] = { CT_BHUD_H, CT_BRESULT_H };
  for (int k = 0; k < 2; k++)
    for (int y = top[k], dy = fillBoxDyOf(top[k], h[k]); y < top[k] + dy && y < CAMH; y++) rows[y] = 1;
}
int fillBoxBegin(uint8_t* fb, int top, int h) {
  const int row = CAMW * 3;
  int dy = fillBoxDyOf(top, h);
  if (dy <= 0) return 0;
  memcpy(g_fillBoxSave, fb, (size_t)row * CAMH);
  memmove(fb, fb + (size_t)dy * row, (size_t)(CAMH - dy) * row);
  g_fillBoxDy = dy;
  return dy;
}
void fillBoxEnd(uint8_t* fb, int dy) {
  const int row = CAMW * 3;
  if (dy <= 0) return;
  memmove(fb + (size_t)dy * row, fb, (size_t)(CAMH - dy) * row);
  memcpy(fb, g_fillBoxSave, (size_t)dy * row);
  g_fillBoxDy = 0;
}
void drawCtWindow(uint8_t* fb, int top, int h) {
  int mid = top + h / 2;
  int y0c = mid - tbAnimBand, y1c = mid + tbAnimBand;
  for (int y = top; y < top + h && y + g_fillBoxDy < CAMH; y++)                  // (the box is screen-fixed: the rows
    if (y >= 0 && y >= y0c && y < y1c)                                           //  its opening band draws)
      memset(g_motBuf[g_motIdx].own + (y + g_fillBoxDy) * g_motBuf[g_motIdx].w + g_motViewX, CT_MOT_FIXED, CAMW);
  if (h == TB_H && drawCtWindowPpu(fb, top, y0c, y1c)) return;     // the field box: the PPU's own picture
  if (tbWinPx && tbWinH > 24) {
    // blit the real window: rows map 1:1 when h == native height; otherwise 9-patch rows
    // (top 12 + bottom 10 verbatim, the body sampled proportionally from the texture band)
    for (int y = 0; y < h; y++) {
      if (top + y < y0c || top + y >= y1c) continue;   // open-animation band
      int sy;
      if (h == tbWinH) sy = y;
      else if (y < 12) sy = y;
      else if (y >= h - 10) sy = tbWinH - (h - y);
      else sy = 12 + (int)((int64_t)(y - 12) * (tbWinH - 22) / (h - 22));
      const uint8_t* src = tbWinPx + (size_t)sy * 256 * 3;
      memcpy(fb + ((size_t)(top + y) * CAMW) * 3, src, 256 * 3);
    }
    return;
  }
  for (int y = 0; y < h; y++) {
    if (top + y < y0c || top + y >= y1c) continue;
    for (int x = 0; x < CAMW; x++) {
      int ey = y < 4 ? y : (h - 1 - y < 4 ? h - 1 - y : 4);
      int ex = x < 4 ? x : (CAMW - 1 - x < 4 ? CAMW - 1 - x : 4);
      int ring = ex < ey ? ex : ey;
      int cx = x < 4 ? x : CAMW - 1 - x, cy = y < 4 ? y : h - 1 - y;
      if (cx + cy < 2) continue;                   // rounded corner notch
      uint8_t r, g, b;
      if (ring == 0) { r = 173; g = 181; b = 181; }
      else if (ring == 1) { r = 255; g = 255; b = 255; }
      else if (ring == 2) { r = 90; g = 82; b = 82; }
      else if (ring == 3) { r = 173; g = 181; b = 181; }
      else {
        int base = 115 - (115 * y) / (h - 1);      // (115,123,132) -> (0,8,16)
        if (((((x + y) >> 2) ^ ((x - y) >> 2)) & 1) == 0) base -= 8;
        if (base < 0) base = 0;
        r = (uint8_t)base; g = (uint8_t)(base + 8); b = (uint8_t)(base + 16);
      }
      plot(fb, x, top + y, r, g, b);
    }
  }
}
int pageChars(const char* s, int start, int end) {   // reveal length of a page (visible chars)
  int n = 0;                                                // TB_IND = the break token's own indent:
  for (int i = start; i < end; i++)                         // part of the control code, never typed
    if (s[i] != '\n' && !TB_PGBRK(s[i]) && s[i] != TB_IND) n++;
  return n;
}
// Word-wrap into LINES: lineStart[i] = char offset of line i; lineBrk[i] = 1 when a '\f' page break precedes the
// line, 2 when the self-turning TB_AUTOPG does (the window clears at either). Returns the line count (capped).
int layoutLines(const uint8_t* font, const char* s, int len, int* lineStart, uint8_t* lineBrk, int maxLines) {
  int maxw = CAMW - 2 * TB_X0, line = 0, x = TB_X0, i = 0;
  lineStart[0] = 0; lineBrk[0] = 0;
  if (!font || !s) return 1;
  while (i < len && line + 1 < maxLines) {
    char c = s[i];
    if (TB_PGBRK(c)) { i++; lineStart[++line] = i; lineBrk[line] = (c == TB_AUTOPG) ? 2 : 1; x = TB_X0; continue; }
    if (c == '\n') { i++; lineStart[++line] = i; lineBrk[line] = 0; x = TB_X0; continue; }
    if (c == ' ' || c == TB_IND) { i++; x += 4; continue; }
    int j = i; while (j < len && s[j] != ' ' && s[j] != TB_IND && s[j] != '\n' && !TB_PGBRK(s[j])) j++;
    int w = wordW(font, s, i, j);
    if (x + w > TB_X0 + maxw && x > TB_X0) { lineStart[++line] = i; lineBrk[line] = 0; x = TB_X0; }
    x += w; i = j;
  }
  return line + 1;
}

// The clip of what the window's BG3 draws -- the text and the decision's hand (dlg_cursor, drawn into the window, no OBJ):
// the window band, narrowed to the lines channel 4 gives BG3. Returns 0 when no such line is left (nothing to draw).
// (Only when the table holds the box at all: a run whose tables were not built for this window -- a scene loaded straight
//  from the command line -- keeps the band. tbBoxInTable says whether any of the window's rows is one of the box's lines.)
static int tbBoxInTable(int top) {
  if (!g_tbBg3On) return 0;
  for (int y = (top > 0 ? top : 0); y < top + TB_H && y < CAMH; y++) if (g_tbBoxRow[y]) return 1;
  return 0;
}
static int tbBg3Clip(int top) {
  { int mid = top + TB_H / 2, b0 = mid - tbAnimBand, b1 = mid + tbAnimBand;
    tbClipY0 = (top + 4 > b0) ? top + 4 : b0;
    tbClipY1 = (top + TB_H - 4 < b1) ? top + TB_H - 4 : b1; }
  if (tbBoxInTable(top)) {                                     // the lines channel 4 gives BG3 (fieldHdmaTmRows), inside the
    int y0 = -1, y1 = -1;                               // window's band: the rows around it are the map's own lines,
    int mid = top + TB_H / 2;                           // which may carry BG3 too (the cathedral's sunbeams)
    int b0 = mid - tbAnimBand, b1 = mid + tbAnimBand;
    if (b0 < top) b0 = top; if (b1 > top + TB_H) b1 = top + TB_H;
    for (int y = (b0 > 0 ? b0 : 0); y < b1 && y < CAMH; y++)
      if (g_tbBg3Row[y] && g_tbBoxRow[y]) { if (y0 < 0) y0 = y; y1 = y + 1; }
    if (y0 < 0) { tbClipY0 = -1; tbClipY1 = 1 << 30; return 0; }    // no BG3 line inside the band: no text
    tbClipY0 = y0; tbClipY1 = y1;
  }
  return 1;
}
// The cartridge's text box shows a text tilemap C0/2B78 builds at $7E:F000 (C0/2C32, 16 runs of tile 1xx, attribute
// 29, in the VWF's 16x16 order), uploaded by C0/6EF1; the port draws the slots' glyphs directly and keeps no such map
// (the picture is the same; $7E:F000-F1FF differs in a WRAM compare after a load).
void drawTbSlots(uint8_t* fb, const uint8_t* font, const char* s, int len, const int* pos, const int* n, int top) {
  if (!font || !s) return;
  if (!tbBg3Clip(top)) return;
  for (int k = 0; k < 4; k++) {
    if (pos[k] < 0 || n[k] <= 0) continue;
    int x = TB_X0, y = top + TB_TEXTY + k * TB_LINEH, shown = 0;
    for (int i = pos[k]; i < len && shown < n[k]; i++) {
      char c = s[i];
      if (c == '\n' || TB_PGBRK(c)) break;
      if (c == TB_IND) { x += 4; continue; }       // the break token's indent: drawn, never counted
      if (c == ' ') { x += 4; shown++; continue; }
      x += cDrawGlyph(fb, font, cGlyph((unsigned char)c), x, y);
      shown++;
    }
  }
  tbClipY0 = -1; tbClipY1 = 1 << 30;
}
// Decision box: the decoded string is a prompt then indented option lines (start with a
// space). Count selectable options (lines starting with whitespace) in [start,end).
int choiceOptions(const char* s, int start, int end) {
  int n = 0, sol = 1;
  for (int i = start; i < end; i++) {
    if (s[i] == '\n' || TB_PGBRK(s[i])) { sol = 1; continue; }
    if (sol) { if (s[i] == ' ' || s[i] == TB_IND) n++; sol = 0; }
  }
  return n;
}
// Draw one decision-box page [start,end): the prompt + option lines typed out (reveal) and
// the ROM's pointing-hand cursor on the selected option (when full). result = option idx.
// A decision box is the ordinary dialogue window, the same geometry on every page (oracle, Norstein Bekkler's lab,
// loc 1B2, `C0 40 03`): the prompt page and the option page occupy the same rows, and the window texture's 80 rows
// map 1:1 onto them. disasm/notes/field_doors_occluders_decisionbox.md.
void drawChoiceBox(uint8_t* fb, const uint8_t* font, const char* s, int len, const int* slotPos, const int* slotN,
                          int start, int end, int sel, int full, int atTop, int optFirst) {
  int nlines = 1; for (int i = start; i < end; i++) if (s[i] == '\n') nlines++;
  if (nlines > 6) nlines = 6;
  int top = atTop ? TB_TOPY : TB_BOTY;
  drawCtWindow(fb, top, TB_H);
  if (!font || !s) return;
  // The text is clipped by the window band, like the window itself (drawCtWindow honours `tbAnimBand`, the
  // band's half-height, = $0127 while a ramp runs), so during the open and close ramps only the band's rows
  // show text.
  { int mid = top + TB_H / 2;
    int b0 = mid - tbAnimBand, b1 = mid + tbAnimBand;
    tbClipY0 = (top + 4 > b0) ? top + 4 : b0;
    tbClipY1 = (top + TB_H - 4 < b1) ? top + TB_H - 4 : b1; }
  int y0 = top + TB_TEXTY;
  (void)nlines; (void)start; (void)end;
  drawTbSlots(fb, font, s, len, slotPos, slotN, top);          // the page's text: what VRAM holds
  int handOn = tbBg3Clip(top);                                  // (drawTbSlots released the clip; the hand is BG3 too)
  if (handOn && full && optFirst >= 0) {
    // The cursor is the ROM's pointing hand, four BG3 cells of the window's map (no OBJ): C0/F05E writes `28FC 28FD` at
    // $1C02 + $40*line and `28FE 28FF` at $1C22 + $40*line (F094 / F0F9 / F0D9 / F0B4 and +$20; line = $0163): columns
    // 2-3, the line's two map rows, priority 1, palette 2, no flip. Characters FC-FF at BG3's base $5000 hold what
    // C0/6F5E ships to $57E0 at every load (C0/289E) and from the NMI (C0/EAC8): `$FF:9260`, $40 bytes -- the menu
    // font's characters 0x60-0x63 (CT_ASSET_MENUFONT is FF/8C60 by char code). Palette 2 is CGRAM 8-11, the text's
    // (g_tbTextCgram): C0/70E9's 0C63 / 18C6 / 739C, or what a fight's CC/E6B7 left there until the next load. MEASURED
    // on the rule's cartridge, playthrough leg 57 (the Medina inn, f4815-f4915, after a fight with no load since):
    // CGRAM 9-11 = 1483 / 4A51 / 7FFF and the hand drawn in them; the port's fixed image (the load's colours, lifted
    // from another frame) was 115 px apart. The line's map rows start 4 px above its glyph row.
    static const uint16_t hw[4] = { 0x28FC, 0x28FD, 0x28FE, 0x28FF };
    static const uint16_t dflt[4] = { 0, 0x0C63, 0x18C6, 0x739C };           // C0/70E9's, when no page is handed
    int rowY = y0 + (optFirst + sel) * TB_LINEH - 4;
    for (int cell = 0; cell < 4 && menuFont; cell++) {
      uint16_t w = hw[cell]; int tile = w & 0x3FF, pal = (w >> 10) & 7;
      const uint8_t* g = menuFont + 0x600 + (tile - 0xFC) * 16;             // $FF:9260 + (tile - FC) * 16
      int x0 = 8 * (2 + (cell & 1)), yc = rowY + 8 * (cell >> 1);
      for (int ty = 0; ty < 8; ty++) {
        int py = yc + ty;
        if (py < tbClipY0 || py >= tbClipY1) continue;                     // the band clips the hand too: plot()
        for (int tx = 0; tx < 8; tx++) {
          int b = 7 - tx, c = ((g[ty * 2] >> b) & 1) | (((g[ty * 2 + 1] >> b) & 1) << 1);
          if (!c) continue;
          uint16_t cw = g_tbTextCgram ? (uint16_t)(g_tbTextCgram[(pal * 4 + c) * 2] | (g_tbTextCgram[(pal * 4 + c) * 2 + 1] << 8))
                                      : dflt[c];
          int r5 = cw & 31, g5 = (cw >> 5) & 31, b5 = (cw >> 10) & 31;
          plot(fb, x0 + tx, py, (r5 << 3) | (r5 >> 2), (g5 << 3) | (g5 >> 2), (b5 << 3) | (b5 >> 2));
        } } }
  }
  tbClipY0 = -1; tbClipY1 = 1 << 30;                           // release it, as drawTbSlots does
}

// C2/E40E, the naming screen's build, in frames. C2/E201 is `JSR C2/E40E / INC $68 / JMP C2/83B2`: the build and the
// fade-in's spawn in one dispatcher pass, NMI-on CPU work with no wait inside (~2.0M cycles). Under the rule NMI-on work
// costs no frames (CLAUDE.md, the zelda3 model); CT_ORACLE_NMION_HOLD=0 brings back the old one-frame valve's four
// frames, for measurement only.
int nameBuildFrames(void) {
  static int v = -1; if (v < 0) { const char* e = getenv("CT_ORACLE_NMION_HOLD"); v = !(e && *e == '0') ? 0 : 4; } return v;
}

// CT charset byte -> ASCII (inverse of parse_character) so typed names stay plain ASCII in
// the name table (every grid char has an ASCII form).
char ctToAscii(uint8_t c) {
  if (c >= 0xA0 && c <= 0xB9) return (char)('A' + (c - 0xA0));
  if (c >= 0xBA && c <= 0xD3) return (char)('a' + (c - 0xBA));
  if (c >= 0xD4 && c <= 0xDD) return (char)('0' + (c - 0xD4));
  switch (c) { case 0xDE: return '!'; case 0xDF: return '?'; case 0xE0: return '/'; case 0xF3: return '#';
    case 0xE1: case 0xE2: return '"'; case 0xE3: return ':'; case 0xE4: return '&'; case 0xE5: return '(';
    case 0xE6: return ')'; case 0xE7: return '\''; case 0xE8: return '.'; case 0xE9: return ','; case 0xEA: return '=';
    case 0xEB: return '-'; case 0xEC: return '+'; case 0xED: return '%'; default: return ' '; }
}
// The name-entry screen, built from components as the ROM assembles it: two windows (the dialogue box's background),
// the keyboard and the entered name in the 8x8 menu font (with its drop shadow), the portrait, the name-cursor
// triangles and the grid's hand pointer. Geometry is 256-space, measured from the oracle's tilemap/OAM layout.
const uint8_t* nsPortrait[8] = {0};       // CT_ASSET_PORTRAIT per naming id 0-7 ([w][h]+RGB): the party, the Epoch
const uint8_t* nsHand = NULL;             // grid hand-pointer sprite (16x16 RGBA)
// The menu's party-panel standing sprites, one per charId ([w u8][h u8] + RGBA): the menu draws the character's own
// field sprite. Built once from CT_ASSET_SPRITE[charId] composed at the standing frame CT_ASSET_SPRITEANIM[charId]
// byte 3 names, then cropped to the opaque box (see the derivation above mBlitSprAnchored in menu.c).
const uint8_t* mnPartySpr[7] = {0};
uint8_t* mnPartySprBuf[7] = {0};
// The menu sprite animator's art side: the animator (menu.c) produces an assembly frame per character (the ROM's
// sprite-block byte +0x03), and this composes the character's sprite at that frame, cached, in mnPartySpr's blob shape.
// The raw asset pointers are file-scope because the menu calls the hook.
const uint8_t* mnSprBlob[7] = {0}; uint32_t mnSprBlobLen[7] = {0};
const uint8_t* mnSprAnim[7] = {0}; uint32_t mnSprAnimLen[7] = {0};
#define MN_SPRFRAMES 256
static uint8_t* mnSprFrameCache[7][MN_SPRFRAMES];
// Compose CT_ASSET_SPRITE[c] at assembly frame `frame` and crop to its opaque box (what the menu
// panels blit). Returns a malloc'd blob, or NULL.
static uint8_t* mnComposeBlob(const uint8_t* sb, uint32_t sl, int frame,
                              int* cropX, int* cropY) {
  uint8_t* sidx = (uint8_t*)malloc(CT_SPR_W * CT_SPR_H); uint8_t spal[48];
  uint8_t* blob = NULL;
  if (!sidx) return NULL;
  if (CtComposeSprite(sb, sl, frame, sidx, spal)) {
    int x0 = CT_SPR_W, x1 = -1, y0 = CT_SPR_H, y1 = -1;
    for (int yy = 0; yy < CT_SPR_H; yy++)
      for (int xx = 0; xx < CT_SPR_W; xx++)
        if (sidx[yy * CT_SPR_W + xx]) {
          if (xx < x0) x0 = xx; if (xx > x1) x1 = xx;
          if (yy < y0) y0 = yy; if (yy > y1) y1 = yy;
        }
    if (x1 >= x0 && y1 >= y0 && (x1 - x0 + 1) <= 255 && (y1 - y0 + 1) <= 255) {
      int bw = x1 - x0 + 1, bh = y1 - y0 + 1;
      blob = (uint8_t*)malloc(2 + (size_t)bw * bh * 4);
      if (blob) {
        blob[0] = (uint8_t)bw; blob[1] = (uint8_t)bh;
        if (cropX) *cropX = x0; if (cropY) *cropY = y0;   // the crop's canvas origin
        for (int yy = 0; yy < bh; yy++)
          for (int xx = 0; xx < bw; xx++) {
            uint8_t v = sidx[(y0 + yy) * CT_SPR_W + (x0 + xx)];
            uint8_t* d = blob + 2 + ((size_t)yy * bw + xx) * 4;
            d[0] = v ? spal[v * 3] : 0; d[1] = v ? spal[v * 3 + 1] : 0;
            d[2] = v ? spal[v * 3 + 2] : 0; d[3] = v;   // alpha = the colour index (opaque = nonzero)
          }
      }
    }
  }
  free(sidx);
  return blob;
}
static int16_t mnSprFrameOx[7][MN_SPRFRAMES], mnSprFrameOy[7][MN_SPRFRAMES];
const uint8_t* mnPartySprFrame(int charId, int asmFrame, int* cropX, int* cropY) {
  if (charId < 0 || charId > 6 || asmFrame < 0 || asmFrame >= MN_SPRFRAMES) return NULL;
  if (!mnSprFrameCache[charId][asmFrame]) {
    int cx = 0, cy = 0;
    if (!mnSprBlob[charId]) return NULL;
    mnSprFrameCache[charId][asmFrame] =
        mnComposeBlob(mnSprBlob[charId], mnSprBlobLen[charId], asmFrame, &cx, &cy);
    mnSprFrameOx[charId][asmFrame] = (int16_t)cx; mnSprFrameOy[charId][asmFrame] = (int16_t)cy;
  }
  if (cropX) *cropX = mnSprFrameOx[charId][asmFrame];
  if (cropY) *cropY = mnSprFrameOy[charId][asmFrame];
  return mnSprFrameCache[charId][asmFrame];
}
// Any sprite's frame for the menu (CtMenuHost.anySprFrame): C2/F422's blocks name a sprite by the $E4:F000 header index,
// the asset's own id. A small cache: the exchange's figure is one sprite at one frame.
CtAssets* mnAssets = NULL;
const uint8_t* mnAnySprFrame(int sprId, int asmFrame, int* cropX, int* cropY) {
  static int kId[4] = { -1, -1, -1, -1 }, kFr[4], kX[4], kY[4], kNext = 0; static uint8_t* kBlob[4];
  for (int k = 0; k < 4; k++)
    if (kId[k] == sprId && kFr[k] == asmFrame) { if (cropX) *cropX = kX[k]; if (cropY) *cropY = kY[k]; return kBlob[k]; }
  if (!mnAssets || sprId < 0 || asmFrame < 0) return NULL;
  uint32_t sl = 0; const uint8_t* sb = CtAssetGet(mnAssets, CT_ASSET_SPRITE, (uint32_t)sprId, &sl);
  if (!sb) return NULL;
  int cx = 0, cy = 0; uint8_t* b = mnComposeBlob(sb, sl, asmFrame, &cx, &cy);
  if (!b) return NULL;
  int k = kNext; kNext = (kNext + 1) & 3;
  free(kBlob[k]); kBlob[k] = b; kId[k] = sprId; kFr[k] = asmFrame; kX[k] = cx; kY[k] = cy;
  if (cropX) *cropX = cx; if (cropY) *cropY = cy;
  return b;
}
const uint8_t* nsTri = NULL;              // name-cursor triangle (11x12 RGBA; V-flip for the down arrow)
const uint8_t* nsWin = NULL;              // CT_ASSET_NAMEWIN: window bg (BG2 isolated), [w][h]u16+RGB
const uint8_t* nsMsg = NULL;              // CT_ASSET_NAMEMSG: "Enter a name..." box [x0,y0,w,h]u16+RGB
const uint8_t* menuFont = NULL;           // CT_ASSET_MENUFONT: raw 2bpp, tile = char code
// The menu program's font (every C2:8000 entry: the X-menu, the naming screen, the loader, the shops): C2/8096's
// graphics build C2/968D copies FF/8E60 (the font from tile 0x20) to $7E:5000 and then FF/C9FC over tiles 0x30-0x3F
// (CtMenuFontOverlayC9FC) -- the Config editor's arrow is tile 0x31. The battle HUD's VRAM is the plain font.
uint8_t menuFontC2Buf[256 * 16];
const uint8_t* menuFontC2 = NULL;

#define NS_GX 52                                 // keyboard glyph (8x8) top-left col0/row0 (oracle x52)
#define NS_GY 84
#define NS_PITCH 16
#define NS_NX 160                                // name field: char i at x = NS_NX + i*8
#define NS_NAMETOP 40                            //   glyph top (baseline y46)
#define NS_PX 88                                 // portrait top-left
#define NS_PY 16
#define NS_HANDX 36                              // grid hand sprite top-left, measured from the oracle's frame;
#define NS_HANDY 83                              //   points at the selected letter
static int asciiToCt(char a);   // fwd: ASCII -> CT char code (defined below, via the keyboard grid)
// One 8x8 menu-font glyph (2bpp, tile = char code) in the menu text palette (CGRAM row 0):
// 1 = shadow, 2 = anti-alias, 3 = white body -- so the drop shadow is part of the glyph.
static void drawFontGlyphP(const uint8_t* font, uint8_t* fb, int code, int x, int y, const uint8_t pal[4][3]) {
  if (!font) return;
  const uint8_t* g = font + (code & 0xFF) * 16;
  for (int yy = 0; yy < 8; yy++) {
    int b0 = g[yy * 2], b1 = g[yy * 2 + 1];
    for (int xx = 0; xx < 8; xx++) {
      int bit = 7 - xx, v = ((b0 >> bit) & 1) | (((b1 >> bit) & 1) << 1);
      int px = x + xx, py = y + yy;
      if (v && px >= 0 && px < CAMW && py >= 0 && py < 224) plot(fb, px, py, pal[v][0], pal[v][1], pal[v][2]);
    }
  }
}
static void drawMenuGlyphP(uint8_t* fb, int code, int x, int y, const uint8_t pal[4][3]) {
  drawFontGlyphP(menuFontC2 ? menuFontC2 : menuFont, fb, code, x, y, pal);
}
void drawMenuGlyph(uint8_t* fb, int code, int x, int y) {
  // CGRAM row 0, 5-bit -> 8-bit as (v<<3)|(v>>2): shadow / anti-alias / white (the oracle's white 255,255,255;
  // shadow 24,33,41).
  static const uint8_t PAL[4][3] = {{0,0,0},{24,33,41},{140,148,148},{255,255,255}};
  drawMenuGlyphP(fb, code, x, y, PAL);
}
// Dim variant = BG palette 4 (CGRAM 65/66/67): the non-focused party member's panel is dim grey (body 123,123,123).
void drawMenuGlyphDim(uint8_t* fb, int code, int x, int y) {
  static const uint8_t PAL[4][3] = {{0,0,0},{8,16,16},{66,74,74},{123,123,123}};
  drawMenuGlyphP(fb, code, x, y, PAL);
}
// A lighter, low-contrast dim: the Equip screen's non-selected gear names (oracle-measured): body 140,148,148 (the
// bright glyph's AA tone), AA 90,107,107, shadow 49,66,74.
void drawMenuGlyphDim2(uint8_t* fb, int code, int x, int y) {
  static const uint8_t PAL[4][3] = {{0,0,0},{49,66,74},{90,107,107},{140,148,148}};
  drawMenuGlyphP(fb, code, x, y, PAL);
}
// Cyan = BG palette 2, the colour C2/A5E7 gives a stat the previewed equipment raises (row code $08 -> palette 2;
// $1C, a stat it lowers, is palette 7 = drawMenuGlyphDim2's three tones). The same palette the shop's panel digits
// use for "better" (ctShopTextPal[1], measured): shadow 0,33,33 / mid 0,148,148 / body 0,255,255.
void drawMenuGlyphCyan(uint8_t* fb, int code, int x, int y) {
  static const uint8_t PAL[4][3] = {{0,0,0},{0,33,33},{0,148,148},{0,255,255}};
  drawMenuGlyphP(fb, code, x, y, PAL);
}
// Yellow variant = the ROM item-menu palette #2 (usable-item text). CGRAM ramp from ROM FF/CBB4
// (words 0000/0084/0131/03FF, BGR555->RGB888 (v<<3)|(v>>2)): shadow 33,33,0 / anti-alias 140,74,0 /
// body 255,255,0. The item list draws a field-usable item ($7700[id]&0x02) in this palette (C2/AE83).
void drawMenuGlyphYellow(uint8_t* fb, int code, int x, int y) {
  static const uint8_t PAL[4][3] = {{0,0,0},{33,33,0},{140,74,0},{255,255,0}};
  drawMenuGlyphP(fb, code, x, y, PAL);
}
// Save-screen text = the Save screen's BG3 palette 4 (menu_open_items.md 4.2), decoded from the oracle's CGRAM:
// shadow 24,24,24 / mid 49,49,49 / body 231,231,231.
void drawMenuGlyphSave(uint8_t* fb, int code, int x, int y) {
  static const uint8_t PAL[4][3] = {{0,0,0},{24,24,24},{49,49,49},{231,231,231}};
  drawMenuGlyphP(fb, code, x, y, PAL);
}
// (The non-cursor rows' 115/24/8 dim is not a palette but the PPU's windowed half colour math, applied by
//  CtMenuRenderSave as a band halve.)
// The two VWF hooks the load screen needs (menu.h): the dialogue font (host approximations; bank C2's own engine is vwf.c).
// A space is 4 px there and here -- cGlyphW has no entry for it.
int mVwfWidth(const char* s) {
  int w = 0;
  for (; *s; s++) w += (*s == ' ') ? 4 : cGlyphW(g_font, cGlyph((unsigned char)*s));
  return w;
}
void mVwfDraw(uint8_t* fb, const char* s, int x, int y, const uint8_t tone[4][3]) {
  if (!g_font) return;
  for (; *s; s++)
    x += (*s == ' ') ? 4 : cDrawGlyphP(fb, g_font, cGlyph((unsigned char)*s), x, y, tone);
}
// The CT char code for an ASCII name char (looked up via the keyboard grid), or 0.
static int asciiToCt(char a) {
  for (int j = 0; j < 80; j++) if (ctToAscii(NAME_GRID[j]) == a) return NAME_GRID[j];
  return 0;
}
// A window at an arbitrary rect, the dialogue box's window, derived from the CT_ASSET_WINDOW bitmap:
//   - frame: its bevel, 9-patched (corners verbatim, edges stretched; they are uniform lines).
//   - fill: its vertical gradient (the per-row average) resampled to this window's height, plus its weave texture
//     tiled at a fixed size, so the gradient stretches and the weave does not.
#define NS_FRAME 5                                   // the window border thickness (px)
static void drawCtWindowRect(uint8_t* fb, int dx, int dy, int dw, int dh) {
  int haveWin = tbWinPx && tbWinH > 24;
  // The window's gradient = the per-row average of its fill (computed once). FH = the fill band.
  static int rowDone = -1, rowR[256], rowG[256], rowB[256];
  const int FY0 = 8, FH = (tbWinH > 16 ? tbWinH - 16 : 1);   // fill rows FY0 .. FY0+FH
  if (haveWin && rowDone != tbWinGen) {              // (again when the window's colour changed)
    rowDone = tbWinGen;
    for (int sy = 0; sy < tbWinH; sy++) {
      long sr = 0, sg = 0, sb = 0; int n = 0;
      for (int sx = 16; sx < 240; sx++) {            // fill x-range, clear of the frame bevel
        const uint8_t* s = tbWinPx + ((size_t)sy * 256 + sx) * 3;
        sr += s[0]; sg += s[1]; sb += s[2]; n++;
      }
      rowR[sy] = (int)(sr / n); rowG[sy] = (int)(sg / n); rowB[sy] = (int)(sb / n);
    }
  }
  for (int y = 0; y < dh; y++) {
    for (int x = 0; x < dw; x++) {
      // Note: this window has square corners (the oracle fills the corner pixel), so there is no notch; the
      // 9-patch samples the asset's own corner.
      int fd = x; if (dw - 1 - x < fd) fd = dw - 1 - x;
      if (y < fd) fd = y; if (dh - 1 - y < fd) fd = dh - 1 - y;  // distance to nearest edge
      uint8_t r, g, b;
      if (haveWin && fd < NS_FRAME) {                // frame: the bevel, 9-patched from tbWinPx
        int C = NS_FRAME;
        int sx = (x < C) ? x : (x >= dw - C) ? 256 - (dw - x) : C + (int)((int64_t)(x - C) * (256 - 2 * C) / (dw - 2 * C));
        int sy = (y < C) ? y : (y >= dh - C) ? tbWinH - (dh - y) : C + (int)((int64_t)(y - C) * (tbWinH - 2 * C) / (dh - 2 * C));
        const uint8_t* s = tbWinPx + ((size_t)sy * 256 + sx) * 3;
        r = s[0]; g = s[1]; b = s[2];
      } else if (haveWin) {                          // fill: the gradient (resampled) + the dither (tiled)
        int gy = FY0 + (dh > 1 ? (y * (FH - 1)) / (dh - 1) : 0);   // window y -> the gradient's row
        int sx = 16 + (x % 216), sy = FY0 + (y % FH);             // tiled dither sample (fixed size)
        const uint8_t* s = tbWinPx + ((size_t)sy * 256 + sx) * 3;
        int rr = rowR[gy] + (s[0] - rowR[sy]);                     // gradient(gy) + dither delta(sy)
        int gg = rowG[gy] + (s[1] - rowG[sy]);
        int bb = rowB[gy] + (s[2] - rowB[sy]);
        r = (uint8_t)(rr < 0 ? 0 : rr > 255 ? 255 : rr);
        g = (uint8_t)(gg < 0 ? 0 : gg > 255 ? 255 : gg);
        b = (uint8_t)(bb < 0 ? 0 : bb > 255 ? 255 : bb);
      } else {                                       // fallback (window asset missing): plain gradient
        int base = 115 - (115 * y) / (dh - 1); if (base < 0) base = 0;
        r = (uint8_t)base; g = (uint8_t)(base + 8); b = (uint8_t)(base + 16);
      }
      int px = dx + x, py = dy + y;
      if (px >= 0 && px < CAMW && py >= 0 && py < 224) plot(fb, px, py, r, g, b);
    }
  }
}
// Blit the name-cursor triangle (the 11x12 ROM sprite $FF:9D70) at (x0,y0). `vflip` draws it upside-down: the OAM
// uses one up-pointing tile with the vertical-flip bit for the down-pointing one above the name.
static void nsBlitTri(uint8_t* fb, const uint8_t* spr, int x0, int y0, int vflip) {
  if (!spr) return;
  int w = spr[0], h = spr[1]; const uint8_t* px = spr + 2;
  for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
    const uint8_t* p = px + ((size_t)(vflip ? h - 1 - j : j) * w + i) * 4;
    int dx = x0 + i, dy = y0 + j;
    if (p[3] && dx >= 0 && dx < CAMW && dy >= 0 && dy < 224) plot(fb, dx, dy, p[0], p[1], p[2]);
  }
}
// Blit a [w u8][h u8]+RGBA sprite at (x0,y0) (skips alpha==0).
static void nsBlitSprite(uint8_t* fb, const uint8_t* spr, int x0, int y0) {
  if (!spr) return;
  int w = spr[0], h = spr[1]; const uint8_t* px = spr + 2;
  for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
    const uint8_t* p = px + ((size_t)j * w + i) * 4;
    int dx = x0 + i, dy = y0 + j;
    if (p[3] && dx >= 0 && dx < CAMW && dy >= 0 && dy < 224) plot(fb, dx, dy, p[0], p[1], p[2]);
  }
}
void drawNameScreen(uint8_t* fb, const uint8_t* font, int charId, const char* buf, int pos, int curRow, int curCol, int fade, int msg) {
  (void)font;
  memset(fb, 0, (size_t)CAMW * 224 * 3);                  // black background
  if (nsWin) {                                            // the window background (BG2 isolated
    int ww = nsWin[0] | (nsWin[1] << 8), wh = nsWin[2] | (nsWin[3] << 8);  // from the oracle: weave and
    const uint8_t* wp = nsWin + 4;                        //   HDMA gradient, both windows, black elsewhere)
    int n = ww < CAMW ? ww : CAMW, m = wh < 224 + NS_HEAD ? wh : 224 + NS_HEAD;
    for (int y = NS_HEAD; y < m; y++)                     //   (the bake's row y is the picture's line y - NS_HEAD)
      memcpy(fb + (size_t)(y - NS_HEAD) * CAMW * 3, wp + (size_t)y * ww * 3, (size_t)n * 3);
  } else {                                                // fallback: the procedural windows
    drawCtWindowRect(fb, 80, 8, 144, 58);
    drawCtWindowRect(fb, 32, 72, 192, 144);
  }
  for (int r = 0; r < 8; r++) for (int c = 0; c < 10; c++)   // the keyboard, in the menu font
    drawMenuGlyph(fb, NAME_GRID[r * 10 + c], NS_GX + c * NS_PITCH, NS_GY + r * NS_PITCH);
  // The portrait, C2/EC38 on the id `$0D46`: the seven party members' and, for id 7, the Epoch's -- its own 36 tiles
  // sent over the first portrait's (C2/E44D `CMP #07 / BCC` / `LDX #FC68 / JSR C2/8385`: $0480 bytes from $FF:EB88) and
  // its palette $FF:CE50. Measured on the rule's cartridge, playthrough leg 108 f35700: the Epoch's naming shows it,
  // where the port's window was empty (2295 px).
  if (charId >= 0 && charId < 8 && nsPortrait[charId]) {
    const uint8_t* p = nsPortrait[charId]; int pw = p[0], ph = p[1]; const uint8_t* pb = p + 2;
    for (int j = 0; j < ph; j++) for (int i = 0; i < pw; i++) {
      int dx = NS_PX + i, dy = NS_PY + j;
      if (dx >= 0 && dx < CAMW && dy >= 0 && dy < 224)
        memcpy(fb + ((size_t)dy * CAMW + dx) * 3, pb + ((size_t)j * pw + i) * 3, 3);
    }
  }
  for (int i = 0; i < 5; i++)                             // the entered name (menu font, with shadow)
    if (buf[i] && buf[i] != ' ') drawMenuGlyph(fb, asciiToCt(buf[i]), NS_NX + i * 8, NS_NAMETOP);
  // The arrows' x is C2/E34A's: `LDA $0F06 / CMP #05 / BCC / LDA #04 / ASL x3 / ADC #9C / STA $0880 / STA $0884` -- the
  // edit index, but never past the last letter: a full name ($0F06 = 5, C2/E341) keeps them over its fifth. MEASURED on
  // the rule's cartridge, playthrough leg 130 (Magus's name, five letters typed): the arrows over the fifth letter from
  // f9500 to f10800, where the port drew them a letter further right (292 px a picture).
  { int tx = NS_NX + (pos < 5 ? pos : 4) * 8 - 2;         // name-edit cursor = the 11x12 triangle
    nsBlitTri(fb, nsTri, tx, 25, 1);                      //   above the name (V-flipped), apex down
    nsBlitTri(fb, nsTri, tx, 47, 0); }                    //   below the name, apex up; both move with pos
  nsBlitSprite(fb, nsHand, NS_HANDX + curCol * NS_PITCH, NS_HANDY + curRow * NS_PITCH);  // grid hand
  if (msg && nsMsg) {                                    // the "Enter a name, then push the Start Button."
    int mx = nsMsg[0] | (nsMsg[1] << 8), my = (nsMsg[2] | (nsMsg[3] << 8)) - NS_HEAD;  // prompt box (new-game Crono only;
    int mw = nsMsg[4] | (nsMsg[5] << 8), mh = nsMsg[6] | (nsMsg[7] << 8);  // its rect is in the frame's lines):
    const uint8_t* mb = nsMsg + 8;
    for (int j = 0; j < mh; j++) for (int i = 0; i < mw; i++) {
      int dx = mx + i, dy = my + j;
      if (dx >= 0 && dx < CAMW && dy >= 0 && dy < 224)
        memcpy(fb + ((size_t)dy * CAMW + dx) * 3, mb + ((size_t)j * mw + i) * 3, 3);
    }
  }
  if (fade < 16) {                                       // fade in/out: the whole modal ramps from/to black
    uint8_t* p = fb;
    for (int i = 0; i < CAMW * 224; i++, p += 3) {
      p[0] = (uint8_t)(p[0] * fade / 16); p[1] = (uint8_t)(p[1] * fade / 16); p[2] = (uint8_t)(p[2] * fade / 16);
    }
  }
}
