// host_text.c - the text the Belthasar program draws: the dialogue font and its glyphs, the field's text box and
// its window, the decision box, the menu font, and the name-entry screen.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include "SDL.h"
#include "timing_rule.h"
#include "romview.h"
#include "scene.h"
#include "assets.h"
#include "lz.h"
#include "ct_vm.h"
#include "battle.h"
#include "motion.h"
#include "menu.h"
#include "audio.h"
#include "wipe.h"
#include "vwf.h"
#include "tables/menu_chrome.h"       // (menu_shop.h takes the chrome's sizes)
#include "tables/menu_shop.h"         // the menus' text colours (ctShopTextPal)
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
// The dialogue font, module-scoped so the headless battle-shot callback can composite the same overlays the
// interactive compose does. Set once with the other CT_ASSET_* lifts; NULL until then.
const uint8_t* g_font = NULL;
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
static int cDrawGlyph(uint8_t* fb, const uint8_t* font, int gi, int x, int y, const CtFramePalette* pal) {
  if (gi < 0) return 5;
  const uint8_t* g = font + FONT_GLYPHS + gi * 48;
  // the glyphs are 3-tone with the drop shadow baked in: colour 3 = body, colour 1 = the shadow on each
  // stroke's right/bottom, colour 2 = mid anti-alias. One pass, no synthetic shadow.
  uint8_t tone[4][3] = { { 0, 0, 0 }, { 24, 24, 24 }, { 49, 49, 49 }, { 231, 231, 231 } };   // shadow, AA, body: C0/70E9's
  if (pal)                       // the field box's text: BG3 palette 2, CGRAM 9..11 of the page C0/712E uploads (textbox.md)
    for (int c = 1; c <= 3; c++) {
      uint16_t w = pal->cgram[8 + c];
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
int ctTextHas(int c) { return cGlyph(c) >= 0; }
int ctTextWidth(const uint8_t* font, const char* s, int n) {
  int w = 0;
  for (int i = 0; i < n; i++) {
    const int c = (unsigned char)s[i];
    if (!ctTextIsMark(c)) w += c == ' ' || c == TB_IND ? 4 : cGlyph(c) < 0 ? 5 : cGlyphW(font, cGlyph(c));
  }
  return w;
}
// A letter with its accent, or turned (marks8.h): the accent over the letter's first row, in the letter's own tones, a row between
// them; an i gives its dot up. Its rows -4 to 11 are two letters of the font's form in `own`, eight rows each, the second's from
// row 4; 0 = the font has no such letter.
enum { MARKED_FONT = FONT_GLYPHS + 2 * 48 };
static int markedGlyphs(const uint8_t* font, int c, int mark, uint8_t own[MARKED_FONT]) {
  static const char* const SHAPE[8][2] = { { "3..", ".33" }, { "..3", "33." }, { ".33.", "3..3" }, { ".3.3", "3.3." }, { "3.3", "3.3" }, { "33", "33" },
                                           { ".3", "33" }, { "3..3", ".33." } };
  const int gi = cGlyph(c);
  if (gi < 0) return 0;
  int px[16][12] = { { 0 } }, top = -1;                      // (rows -4 to 11)
  const uint8_t* g = font + FONT_GLYPHS + gi * 48;
  for (int r = 0; r < 12; r++) for (int k = 0; k < 12; k++) {
    const int v = (((g[r * 4] | g[r * 4 + 1] << 8) >> (11 - k)) & 1) | ((((g[r * 4 + 2] | g[r * 4 + 3] << 8) >> (11 - k)) & 1) << 1);
    if (mark == CT_MARK_TURNED) { if (r < 10 && k < cGlyphW(font, gi)) px[4 + 9 - r][cGlyphW(font, gi) - 1 - k] = v; continue; }
    if ((c == 'i' || c == 'j') && r < 2) continue;
    px[4 + r][k] = v;
    if (v == 3 && top < 0) top = r;
  }
  if (mark != CT_MARK_TURNED) {
    const char* const* s = SHAPE[mark - CT_MARK_FIRST]; const int w = (int)strlen(s[0]), under = s == SHAPE[6];
    const int left = (cGlyphW(font, gi) - 1 - w + 1) / 2, at = 4 + (under ? 8 : top - 3);
    for (int pass = 0; pass < 2; pass++)                     // (the shadow first, one point right and down)
      for (int r = 0; r < 2; r++) for (int k = 0; k < w; k++)
        if (s[r][k] == '3') {
          const int Y = at + r + !pass, X = left + k + !pass;
          if (Y >= 0 && Y < 16 && X >= 0 && X < 12 && (pass || !px[Y][X])) px[Y][X] = pass ? 3 : 1;
        }
  }
  memset(own, 0, MARKED_FONT);
  for (int half = 0; half < 2; half++) {
    uint8_t* to = own + FONT_GLYPHS + half * 48;
    for (int r = 0; r < 8; r++) for (int k = 0; k < 12; k++) {
      const int v = px[half * 8 + r][k], b = 11 - k;
      if (v & 1) to[r * 4 + (b >> 3)] |= (uint8_t)(1 << (b & 7));
      if (v & 2) to[r * 4 + 2 + (b >> 3)] |= (uint8_t)(1 << (b & 7));
    }
  }
  return 1;
}
static int drawMarked(uint8_t* fb, const uint8_t* font, int c, int mark, int x, int y, const CtFramePalette* pal) {
  uint8_t own[MARKED_FONT];
  if (!markedGlyphs(font, c, mark, own)) return cDrawGlyph(fb, font, cGlyph(c), x, y, pal);
  for (int half = 0; half < 2; half++) cDrawGlyph(fb, own, half, x, y - 4 + half * 8, pal);
  return cGlyphW(font, cGlyph(c));
}
// The dialogue box: full width, 72 px tall, at the top or the bottom by the script's opcode; four 16 px lines a page,
// and a page clears (the typewriter C0/2126, line cursor $0131). disasm/notes/textbox.md.
const uint8_t* menuFont;   // (CT_ASSET_MENUFONT, below: the decision hand's characters, drawTextBox)
#define TB_X0    8
#define TB_LINEH 16

// The text's first row in the window: the glyph rows sit at window top + 10 + 16k (measured on two oracle boxes, the
// tent keeper's bottom box and Marle's top box).
#define TB_TEXTY 10

// The dialogue's code 03 (C2/5945), as the packer (assets/text.py) emits it: `03 n` = TB_PAUSE + two letters,
// `03 00` = TB_AUTOEND. Neither is drawn; the typewriter spends one iteration on each (C0/2176 -> 21A8).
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
// The frame's text box part (frame.h CtFrameTextBox): the box, filled by fieldTextBoxFill (field_frames.c), and the
// window's HDMA lines, by fieldHdmaTmRows / fieldHdmaMathRows (field_window.c); read by the box's draw below.
// The field window's BG1 pixels: the CGRAM index of each of the window's 80 x 256 pixels (0 = transparent, the backdrop),
// from the tiles, map and attributes fieldWindowFromRom builds (C0/6E5C, C0/29F7). g_winIdxOk once built.
uint8_t g_winIdx[256 * 80];
int g_winIdxOk = 0;
// The field box as the PPU draws it: the window's BG1 pixels in the uploaded CGRAM, under each line's colour math
// (channel 6, FD/D52D's records). Returns 0 when the line state is one it does not model -- a colour window with a
// clip or prevent mode, a sub screen the math adds -- and the caller keeps the bitmap. textbox.md.
static int drawCtWindowPpu(uint8_t* fb, int top, int y0c, int y1c, const CtFrameTextBox* tb) {
  if (!g_winIdxOk || !tb->mathOn || !tb->pal) return 0;
  int clip = (tb->cgwsel >> 6) & 3, prev = (tb->cgwsel >> 4) & 3, addSub = (tb->cgwsel & 0x02) != 0;
  // The colour window, per pixel: WOBJSEL bits 4-5 with channel 5's edges (textbox.md, "Host drawing notes").
  const int colWin = (tb->wobjsel & 0x20) != 0, colInv = (tb->wobjsel & 0x10) != 0;
  if ((tb->wobjsel & 0xA0) && (clip || prev) && (!tb->winOn || (tb->wobjsel & 0x80))) {   // (window 2: WOBJLOG, not here)
    static int said = 0;
    if (!said) { said = 1; fprintf(stderr, "tbwindow: WOBJSEL=%02X CGWSEL=%02X -- colour window not modelled, bitmap kept\n",
                                   tb->wobjsel, tb->cgwsel); }
    return 0;
  }
  for (int y = 0; y < TB_H; y++) {
    int line = top + y;
    if (line < 0 || line >= CAMH || line < y0c || line >= y1c) continue;
    if (addSub && tb->ts[line] && (tb->math[line] & 0x21)) {
      static int said = 0;
      if (!said) { said = 1; fprintf(stderr, "tbwindow: line %d TS=%02X with CGWSEL=%02X -- sub screen not modelled\n",
                                     line, tb->ts[line], tb->cgwsel); }
      return 0;
    }
  }
  // (the colour window's state per pixel, false with WOBJSEL's colour bits clear: clip / prevent mode 1 always, 2 never)
  for (int y = 0; y < TB_H; y++) {
    int line = top + y;
    if (line < 0 || line >= CAMH || line < y0c || line >= y1c) continue;
    int m = tb->math[line], sub = (m & 0x80) != 0, half = (m & 0x40) && !addSub;
    const uint8_t* fx = tb->fix[line];
    uint8_t* dst = fb + ((size_t)line * CAMW) * 3;
    for (int x = 0; x < 256; x++) {
      int in = colWin ? ((x >= tb->winL[line] && x <= tb->winR[line]) ^ colInv) : 0;
      int clipAll = clip == 3 || (clip == 1 && !in) || (clip == 2 && in);
      int prevAll = prev == 3 || (prev == 1 && !in) || (prev == 2 && in);
      int ci = g_winIdx[y * 256 + x];
      uint16_t w = tb->pal->cgram[ci];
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
// The mod "fill the bottom lines" (settings.h fillBottomLines): the picture is 224 lines instead of 211 and a
// screen-fixed box keeps its place in proportion. The box is drawn at its own lines over the picture raised by `dy`,
// then both are lowered back. g_fillBoxOn is set per frame by the compose.
static uint8_t g_fillBoxSave[CAMW * CAMH * 3];
// The overscan scale (hostDstRect) cuts lines off the bottom: the boxes then share only the 13 lines less the cut, so a
// box at the bottom ends on the last line shown.
int fillBoxDyOf(int top, int h) {
  const int room = 211 - h, extra = 13 - g_overscanCutBottom;
  if (!g_fillBoxOn || room <= 0 || top < 0 || extra <= 0) return 0;
  int dy = (extra * top + room / 2) / room;
  return dy > extra ? extra : dy;
}
// ...and in a fight the lines a lowered box leaves -- the top `dy` of its own band (the whole band when the taller
// picture takes the box out, g_tallBoxOn), which the SNES never shows as the arena
// -- show the arena, so they take the arena's shake and its effects as the nearest arena line has them (as the widescreen's
// sides of the band do): rows[y] = 1 for those lines, both boxes' sides (the HUD's and the message window's, $CA22).
void fillBoxArenaRows(const uint8_t* mem, uint8_t* rows) {
  memset(rows, 0, CAMH);
  if ((!g_fillBoxOn && !g_tallBoxOn) || !mem) return;
  const int bottom = battleWindowsBottom(mem);
  const int top[2] = { bottom ? CT_BHUD_Y0 : CT_BHUD_Y0_TOP, bottom ? CT_BRESULT_Y_TOP : CT_BRESULT_Y_BOTTOM };
  const int h[2] = { CT_BHUD_H, CT_BRESULT_H };
  for (int k = 0; k < 2; k++)                      // (the taller picture's, R6: the boxes leave their whole bands)
    for (int y = top[k], dy = g_tallBoxOn ? h[k] : fillBoxDyOf(top[k], h[k]); y < top[k] + dy && y < CAMH; y++) rows[y] = 1;
}
// "The display's" taller picture (a mod, X13 R5; g_tallBoxOn set per frame by the compose, which also empties the list,
// tallBoxReset): a screen-fixed box is not drawn into the view but taken out of it -- drawn at its own lines over the view,
// its pixels kept in g_tallBoxPx (g_tallBoxM: its number, 1..) and the view's lines put back -- and placed in proportion
// of the taller picture where it is presented (fieldTallBoxPlace). fillBoxBegin then answers -1 and fillBoxEnd takes
// the box out. A frame holds several (a fight's HUD strip and its message window).
int g_tallBoxOn;
int g_tallBoxN, g_tallBoxTop[CT_TALL_BOXES], g_tallBoxH[CT_TALL_BOXES], g_tallBoxAt[CT_TALL_BOXES], g_tallBoxAtH[CT_TALL_BOXES];
uint8_t g_tallBoxPx[CAMW * CAMH * 3], g_tallBoxM[CAMW * CAMH];
void tallBoxReset(void) { g_tallBoxN = 0; memset(g_tallBoxM, 0, sizeof g_tallBoxM); }
int fillBoxBegin(uint8_t* fb, int top, int h) {
  const int row = CAMW * 3;
  if (g_tallBoxOn && g_tallBoxN < CT_TALL_BOXES) {
    memcpy(g_fillBoxSave, fb, (size_t)row * CAMH);
    g_tallBoxAt[g_tallBoxN] = top; g_tallBoxAtH[g_tallBoxN] = h; g_tallBoxTop[g_tallBoxN] = -1; g_tallBoxH[g_tallBoxN] = 0;
    return -1;
  }
  int dy = fillBoxDyOf(top, h);
  if (dy <= 0) return 0;
  memcpy(g_fillBoxSave, fb, (size_t)row * CAMH);
  memmove(fb, fb + (size_t)dy * row, (size_t)(CAMH - dy) * row);
  g_fillBoxDy = dy;
  return dy;
}
void fillBoxEnd(uint8_t* fb, int dy) {
  const int row = CAMW * 3;
  if (dy == -1) {                                  // (the taller picture's box: out of the view, kept for its own place)
    const int k = g_tallBoxN, at = g_tallBoxAt[k], ah = g_tallBoxAtH[k];
    int y0 = CAMH, y1 = -1;                        // (its band's rows, whole: drawCtWindow marked them, and the rows a
    for (int y = 0; y < CAMH; y++) {               //  fight's box drew, g_bBoxRow -- a box pixel equal to the world under
      uint8_t* f = fb + (size_t)y * row; const uint8_t* s = g_fillBoxSave + (size_t)y * row;   //  it is still the box's;
      const int band = g_tallBoxM[y * CAMW] == 0x80 || (g_bBoxRow[y] && y >= at && y < at + ah);   // elsewhere what it changed)
      if (g_tallBoxM[y * CAMW] == 0x80) g_tallBoxM[y * CAMW] = 0;
      if (!band && !memcmp(f, s, (size_t)row)) continue;
      for (int x = 0; x < CAMW; x++)
        if (band || memcmp(f + x * 3, s + x * 3, 3)) { g_tallBoxM[y * CAMW + x] = (uint8_t)(k + 1); memcpy(g_tallBoxPx + ((size_t)y * CAMW + x) * 3, f + x * 3, 3); }
      memcpy(f, s, (size_t)row);
      if (band) g_bBoxRow[y] = 0;                  // (the line is the world's again)
      if (y < y0) y0 = y;
      y1 = y;
    }
    g_tallBoxTop[k] = y1 < 0 ? -1 : y0; g_tallBoxH[k] = y1 < 0 ? 0 : y1 + 1 - y0;
    g_tallBoxN++;
    return;
  }
  if (dy <= 0) return;
  memmove(fb + (size_t)dy * row, fb, (size_t)(CAMH - dy) * row);
  memcpy(fb, g_fillBoxSave, (size_t)dy * row);
  g_fillBoxDy = 0;
}
static void drawCtWindow(uint8_t* fb, const CtFrameTextBox* tb) {
  const int top = tb->top, h = TB_H, mid = top + h / 2;
  int y0c = mid - tb->band, y1c = mid + tb->band;
  for (int y = top; y < top + h && y + g_fillBoxDy < CAMH; y++)                  // (the box is screen-fixed: the rows
    if (g_tallBoxOn) { if (y >= 0 && y >= y0c && y < y1c) g_tallBoxM[y * CAMW] = 0x80; }   //  its opening band draws; the
    else if (y >= 0 && y >= y0c && y < y1c)                                      //  taller picture's box: fillBoxEnd)
      memset(g_motBuf[g_motIdx].own + (y + g_fillBoxDy) * g_motBuf[g_motIdx].w + g_motViewX, CT_MOT_FIXED, CAMW);
  if (drawCtWindowPpu(fb, top, y0c, y1c, tb)) return;     // the field box: the PPU's own picture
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
static int tbBoxInTable(int top, const CtFrameTextBox* tb) {
  if (!tb->bg3On) return 0;
  for (int y = (top > 0 ? top : 0); y < top + TB_H && y < CAMH; y++) if (tb->boxRow[y]) return 1;
  return 0;
}
static int tbBg3Clip(const CtFrameTextBox* tb) {
  const int top = tb->top;
  { int mid = top + TB_H / 2, b0 = mid - tb->band, b1 = mid + tb->band;
    tbClipY0 = (top + 4 > b0) ? top + 4 : b0;
    tbClipY1 = (top + TB_H - 4 < b1) ? top + TB_H - 4 : b1; }
  if (tbBoxInTable(top, tb)) {                                     // the lines channel 4 gives BG3 (fieldHdmaTmRows), inside the
    int y0 = -1, y1 = -1;                               // window's band: the rows around it are the map's own lines,
    int mid = top + TB_H / 2;                           // which may carry BG3 too (the cathedral's sunbeams)
    int b0 = mid - tb->band, b1 = mid + tb->band;
    if (b0 < top) b0 = top; if (b1 > top + TB_H) b1 = top + TB_H;
    for (int y = (b0 > 0 ? b0 : 0); y < b1 && y < CAMH; y++)
      if (tb->bg3Row[y] && tb->boxRow[y]) { if (y0 < 0) y0 = y; y1 = y + 1; }
    if (y0 < 0) { tbClipY0 = -1; tbClipY1 = 1 << 30; return 0; }    // no BG3 line inside the band: no text
    tbClipY0 = y0; tbClipY1 = y1;
  }
  return 1;
}
// The window's line buffer $7E:F000 as the typewriter leaves it (C2/5823, a 2bpp strip with the pen from x 8): `n` characters
// of the line at `pos` (pos < 0: C0/20B2's cleared buffer), 256 x 16 pixels in the order C0/2B78's map shows them -- the
// left half's characters 00-0F over 10-1F, the right half's 20-2F over 30-3F; a glyph's twelve rows start on row 4.
void CtTextLineChars(uint16_t out[CT_TEXT_LINE_WORDS], const uint8_t* font, const char* s, int len, int pos, int n) {
  memset(out, 0, 0x200 * sizeof out[0]);
  if (!font || !s || pos < 0) return;
  int x = TB_X0, shown = 0, mark = 0;
  for (int i = pos; i < len && shown < n; i++) {
    char c = s[i]; uint8_t own[MARKED_FONT];
    if (ctTextIsMark((unsigned char)c)) { mark = (unsigned char)c; continue; }
    if (c == '\n' || TB_PGBRK(c)) break;
    if (c == TB_IND) { x += 4; continue; }
    shown++;
    if (c == ' ') { x += 4; continue; }
    int gi = cGlyph((unsigned char)c);
    if (gi < 0) { x += 5; continue; }
    const int two = mark && markedGlyphs(font, (unsigned char)c, mark, own);   // (an accent's rows are the strip's first four)
    const uint8_t* g = two ? own + FONT_GLYPHS : font + FONT_GLYPHS + gi * 48;
    mark = 0;
    for (int ry = 0; ry < (two ? 24 : 12); ry++)
      for (int rx = 0; rx < 12; rx++) {
        int px = x + rx, py = two ? ry % 12 + ry / 12 * 8 : 4 + ry, b = 11 - rx;
        if (px >= 256 || py >= 16) break;
        int v = (((g[ry * 4] | (g[ry * 4 + 1] << 8)) >> b) & 1) | ((((g[ry * 4 + 2] | (g[ry * 4 + 3] << 8)) >> b) & 1) << 8);
        out[((px >> 7) * 0x20 + (py >> 3) * 0x10 + ((px >> 3) & 15)) * 8 + (py & 7)] |= (uint16_t)(v << (7 - (px & 7)));
      }
    x += cGlyphW(font, gi);
  }
}
// The cartridge's text box shows a text tilemap C0/2B78 builds at $7E:F000 (C0/2C32, 16 runs of tile 1xx, attribute
// 29, in the VWF's 16x16 order), uploaded by C0/6EF1; the port draws the slots' glyphs directly and keeps no such map
// (the picture is the same; $7E:F000-F1FF differs in a WRAM compare after a load).
static void drawTbSlots(uint8_t* fb, const uint8_t* font, const CtFrameTextBox* tb) {
  const char* s = tb->str; const int* pos = tb->linePos, *n = tb->lineN; const int len = tb->len, top = tb->top;
  if (!tbBg3Clip(tb)) return;
  for (int k = 0; k < 4; k++) {
    if (pos[k] < 0 || n[k] <= 0) continue;
    int x = TB_X0, y = top + TB_TEXTY + k * TB_LINEH, shown = 0, mark = 0;
    for (int i = pos[k]; i < len && shown < n[k]; i++) {
      char c = s[i];
      if (ctTextIsMark((unsigned char)c)) { mark = (unsigned char)c; continue; }
      if (c == '\n' || TB_PGBRK(c)) break;
      if (c == TB_IND) { x += 4; continue; }       // the break token's indent: drawn, never counted
      if (c == ' ') { x += 4; shown++; continue; }
      const int y0 = tbClipY0;                     // (an accent over the first line stands above the text's own rows)
      if (mark && tb->band >= CT_TB_OPEN && y0 > top + 4) tbClipY0 = top + 4;
      x += mark ? drawMarked(fb, font, (unsigned char)c, mark, x, y, tb->pal) : cDrawGlyph(fb, font, cGlyph((unsigned char)c), x, y, tb->pal);
      tbClipY0 = y0; shown++; mark = 0;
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
// The field's text box, a dialogue's or a decision's (one window: disasm/notes/field_doors_occluders_decisionbox.md): the
// window, its lines as VRAM holds them, and the decision's pointing hand. While a ramp runs only the band's rows show,
// of the window and of the text alike (tbBg3Clip).
void drawTextBox(uint8_t* fb, const uint8_t* font, const CtFrameTextBox* tb) {
  if (g_picUnseen) return;
  drawCtWindow(fb, tb);
  if (!font || !tb->str) return;
  drawTbSlots(fb, font, tb);
  int handOn = tb->handLine >= 0 && tbBg3Clip(tb);             // (drawTbSlots released the clip; the hand is BG3 too)
  if (handOn) {
    // The cursor is the ROM's pointing hand, four BG3 cells of the window's map (C0/F05E: `28FC 28FD` / `28FE 28FF`,
    // columns 2-3 of the line's two map rows): the menu font's characters 0x60-0x63 in palette 2, the text's colours.
    // The line's map rows start 4 px above its glyph row. textbox.md, "Host drawing notes".
    static const uint16_t hw[4] = { 0x28FC, 0x28FD, 0x28FE, 0x28FF };
    static const uint16_t dflt[4] = { 0, 0x0C63, 0x18C6, 0x739C };           // C0/70E9's, when no page is handed
    int rowY = tb->top + TB_TEXTY + tb->handLine * TB_LINEH - 4;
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
          uint16_t cw = tb->pal ? tb->pal->cgram[pal * 4 + c] : dflt[c];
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
  return fieldRuleNmiOnHold() ? 0 : 4;
}

// The naming screen's art, which its drawer (menu_name_pic.c) and the menu take through the menu's host.
const uint8_t* nsPortrait[8] = {0};       // CT_ASSET_PORTRAIT per naming id 0-7 ([w][h]+RGB): the party, the Epoch
const uint8_t* nsHand = NULL;             // grid hand-pointer sprite (16x16 RGBA)
// The menu's party-panel standing sprites, one per charId ([w u8][h u8] + RGBA): the menu draws the character's own
// field sprite. Built once from CT_ASSET_SPRITE[charId] composed at the standing frame CT_ASSET_SPRITEANIM[charId]
// byte 3 names, then cropped to the opaque box (see the derivation above mBlitSprAnchored in host_text.c).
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
const uint8_t* nsMsg = NULL;              // CT_ASSET_NAMEMSG: "Enter a name..." box [x0,y0,w,h]u16+RGB
const uint8_t* menuFont = NULL;           // CT_ASSET_MENUFONT: raw 2bpp, tile = char code
// The menu program's font (every C2:8000 entry: the X-menu, the naming screen, the loader, the shops): C2/8096's
// graphics build C2/968D copies FF/8E60 (the font from tile 0x20) to $7E:5000 and then FF/C9FC over tiles 0x30-0x3F
// (CtMenuFontOverlayC9FC) -- the Config editor's arrow is tile 0x31. The battle HUD's VRAM is the plain font.
uint8_t menuFontC2Buf[256 * 16];
const uint8_t* menuFontC2 = NULL;

// One 8x8 menu-font glyph (2bpp, tile = char code) in the menu text palette (CGRAM row 0):
// 1 = shadow, 2 = anti-alias, 3 = white body -- so the drop shadow is part of the glyph.
static void drawFontGlyphP(const uint8_t* font, uint8_t* fb, int code, int x, int y, const uint8_t pal[4][3]) {
  if (!font) return;
  uint8_t own[16]; const uint8_t* g = CtMarkTile(font, code, own);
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
// The menus' text palettes are ctShopTextPal's (the shop's BG3 palettes 0-7, decoded from the cartridge's CGRAM): each is
// {-, shadow, anti-alias, body}, 5-bit -> 8-bit as (v<<3)|(v>>2). The colours come with the player's data, never from here.
enum { TEXT_PAL_BRIGHT = 0, TEXT_PAL_SAVE = 1, TEXT_PAL_CYAN = 2, TEXT_PAL_DIM = 4, TEXT_PAL_DIM2 = 7 };
void drawMenuGlyph(uint8_t* fb, int code, int x, int y) {
  drawMenuGlyphP(fb, code, x, y, ctShopTextPal[TEXT_PAL_BRIGHT]);
}
// Dim variant = BG palette 4 (CGRAM 65/66/67): the non-focused party member's panel is dim grey.
void drawMenuGlyphDim(uint8_t* fb, int code, int x, int y) {
  drawMenuGlyphP(fb, code, x, y, ctShopTextPal[TEXT_PAL_DIM]);
}
// A lighter, low-contrast dim: the Equip screen's non-selected gear names. Its body is the bright glyph's anti-alias tone.
void drawMenuGlyphDim2(uint8_t* fb, int code, int x, int y) {
  drawMenuGlyphP(fb, code, x, y, ctShopTextPal[TEXT_PAL_DIM2]);
}
// Cyan = BG palette 2, the colour C2/A5E7 gives a stat the previewed equipment raises (row code $08 -> palette 2;
// $1C, a stat it lowers, is palette 7 = drawMenuGlyphDim2's three tones); the shop's panel digits use it for "better".
void drawMenuGlyphCyan(uint8_t* fb, int code, int x, int y) {
  drawMenuGlyphP(fb, code, x, y, ctShopTextPal[TEXT_PAL_CYAN]);
}
// Yellow (FF/CBB4, CtMenuYellowPal): the item list draws a field-usable item ($7700[id]&0x02) in this palette (C2/AE83).
void drawMenuGlyphYellow(uint8_t* fb, int code, int x, int y) {
  uint8_t pal[4][3]; long romLen = 0;
  const uint8_t* rom = CtBattleRom(&romLen);
  CtMenuYellowPal(rom, romLen, pal);
  drawMenuGlyphP(fb, code, x, y, pal);
}
// Save-screen text = the Save screen's BG3 palette 4 (menu_open_items.md 4.2): the same three tones as the shop's palette 1.
void drawMenuGlyphSave(uint8_t* fb, int code, int x, int y) {
  drawMenuGlyphP(fb, code, x, y, ctShopTextPal[TEXT_PAL_SAVE]);
}
// (The non-cursor rows' 115/24/8 dim is not a palette but the PPU's windowed half colour math, applied by
//  CtMenuDrawSave as a band halve.)
// The two VWF hooks the load screen needs (menu.h): the dialogue font (host approximations; bank C2's own engine is vwf.c).
// A space is 4 px there and here -- cGlyphW has no entry for it.
int mVwfWidth(const char* s) {
  int w = 0;
  for (; *s; s++) w += (*s == ' ') ? 4 : cGlyphW(g_font, cGlyph((unsigned char)*s));
  return w;
}
void mVwfDraw(uint8_t* fb, const char* s, int x, int y, const uint8_t tone[4][3]) {
  if (!g_font) return;
  for (int mark = 0; *s; s++) {
    const int c = (unsigned char)*s; uint8_t own[MARKED_FONT];
    if (ctTextIsMark(c)) { mark = c; continue; }             // (a pack's words: marks8.h)
    if (mark && markedGlyphs(g_font, c, mark, own)) {
      for (int half = 0; half < 2; half++) cDrawGlyphP(fb, own, half, x, y - 4 + half * 8, tone);
      x += cGlyphW(g_font, cGlyph(c));
    } else x += c == ' ' ? 4 : cDrawGlyphP(fb, g_font, cGlyph(c), x, y, tone);
    mark = 0;
  }
}
