// battle_fxpic.c - see battle_fxpic.h.
#include "battle_fxpic.h"
#include "battle_fxscatter.h"
#include <string.h>

enum { CUT_LEFT = 2, CUT_RIGHT = 4, CUT_TOP = 8,                   // a pixel's figure is cut by that edge of the map
       LINE_FIGURES = 1, LINE_WHOLE = 2,
       ROWS = 32, COLS = 16, BLANK = -1 };
static struct {
  int on, page, scatter;
  uint8_t map[0x800], chr[0x1000];                                 // what it was made from
  uint8_t px[ROWS * 16][256], line[ROWS * 16];                     // 0 = clear; the colour (1-3) in bits 4-5
} s_pic;

// A cell of 16 x 16 pixels into s_pic.px; its map word, or BLANK.
static int cellRead(int r, int c) {
  const uint8_t* m = s_pic.map + (r * 32 + s_pic.page * 16 + c) * 2;
  const int w = m[0] | m[1] << 8; int any = 0;
  for (int y = 0; y < 16; y++) {
    const int ty = w & 0x8000 ? 15 - y : y;
    for (int x = 0; x < 16; x++) {
      const int tx = w & 0x4000 ? 15 - x : x;
      const uint8_t* t = s_pic.chr + (((w + (tx >> 3) + (ty >> 3) * 16) & 0x3FF) * 16 + (ty & 7) * 2) % 0x4000;
      if (t + 1 >= s_pic.chr + sizeof s_pic.chr) continue;         // (outside the effect's sheets)
      const int bit = 7 - (tx & 7), p = (t[0] >> bit & 1) | (t[1] >> bit & 1) << 1;
      if (p) { s_pic.px[r * 16 + y][c * 16 + x] = (uint8_t)(1 | p << 4); any = 1; }
    }
  }
  return any ? w : BLANK;
}
// A figure ends at a cell the map has elsewhere with nothing on that side of it.
static int cellEnds(int cell[ROWS][COLS], int w, int dr, int dc) {
  for (int r = 0; r < ROWS; r++)
    for (int c = 0; c < COLS; c++)
      if (cell[r][c] == w && r + dr >= 0 && c + dc >= 0 && c + dc < COLS && cell[r + dr][c + dc] == BLANK) return 1;
  return 0;
}
static void markCut(int bit, const uint8_t* open) {                // the figures from the edge's cells `open`
  static uint32_t todo[ROWS * 16 * 256]; int n = 0;
  for (int i = 0; i < (bit == CUT_TOP ? 256 : ROWS * 16); i++) {
    const int y = bit == CUT_TOP ? 0 : i, x = bit == CUT_TOP ? i : bit == CUT_LEFT ? 0 : 255;
    if (open[i >> 4] && s_pic.px[y][x]) { s_pic.px[y][x] |= (uint8_t)bit; todo[n++] = (uint32_t)(y << 8 | x); }
  }
  while (n) {
    const int at = (int)todo[--n], y0 = at >> 8, x0 = at & 255;
    for (int y = y0 - 1; y <= y0 + 1; y++)
      for (int x = x0 - 1; x <= x0 + 1; x++) {
        if (y < 0 || y >= ROWS * 16 || x < 0 || x > 255 || !s_pic.px[y][x] || (s_pic.px[y][x] & bit)) continue;
        s_pic.px[y][x] |= (uint8_t)bit; todo[n++] = (uint32_t)(y << 8 | x);
      }
  }
}
// A ring as wide as the screen touches the map's edge and is whole: on every row it stands there, what is behind it is a hole it
// closes, wider than half the map. (A figure the edge cuts leaves its inside open to it.)
static int ringCloses(int bit) {
  static uint8_t out[ROWS * 16][256]; static uint32_t todo[ROWS * 16 * 256]; int n = 0, rows = 0;
  memset(out, 0, sizeof out);
  #define OUT(y, x) do { if (!s_pic.px[y][x] && !out[y][x]) { out[y][x] = 1; todo[n++] = (uint32_t)((y) << 8 | (x)); } } while (0)
  for (int y = 0; y < ROWS * 16; y++) { OUT(y, 0); OUT(y, 255); }
  for (int x = 0; x < 256; x++) { OUT(0, x); OUT(ROWS * 16 - 1, x); }
  while (n) {
    const int at = (int)todo[--n], y = at >> 8, x = at & 255;
    if (y) OUT(y - 1, x);
    if (y < ROWS * 16 - 1) OUT(y + 1, x);
    if (x) OUT(y, x - 1);
    if (x < 255) OUT(y, x + 1);
  }
  #undef OUT
  for (int y = 0; y < ROWS * 16; y++) {
    const int d = bit == CUT_LEFT ? 1 : -1; int x = bit == CUT_LEFT ? 0 : 255, hole = 0;
    if (!s_pic.px[y][x]) continue;
    while (x >= 0 && x < 256 && s_pic.px[y][x]) x += d;
    for (; x >= 0 && x < 256 && !s_pic.px[y][x] && !out[y][x]; x += d) hole++;
    if (hole < 96) return 0;                                       // (half of it, on a row a figure in the ring's middle parts)
    rows++;
  }
  return rows > 0;
}
void CtBattleFxPicMake(const CtBattleHost* h, int placed, int x, int y) {
  s_pic.scatter = h && CtBattleFxScatterMake(h, x, y);
  if (!h || placed || s_pic.scatter) { s_pic.on = 0; return; }
  const int page = x >> 8 & 1;
  if (s_pic.on && s_pic.page == page && !memcmp(s_pic.map, h->fxBg3Map, sizeof s_pic.map) && !memcmp(s_pic.chr, h->fxBg3Chr, sizeof s_pic.chr)) return;
  s_pic.on = 1; s_pic.page = page;
  memcpy(s_pic.map, h->fxBg3Map, sizeof s_pic.map); memcpy(s_pic.chr, h->fxBg3Chr, sizeof s_pic.chr);
  memset(s_pic.px, 0, sizeof s_pic.px);
  int cell[ROWS][COLS], drawn = 0, whole = 0; uint8_t open[ROWS];
  for (int r = 0; r < ROWS; r++) {
    int same = 1;                                                  // one cell all across, whichever way it is turned
    for (int c = 0; c < COLS; c++) { cell[r][c] = cellRead(r, c); same = same && cell[r][c] != BLANK && !((cell[r][c] ^ cell[r][0]) & 0x3FF); }
    for (int y = r * 16; y < r * 16 + 16; y++) {
      int n = 0;
      for (int x = 0; x < 256; x++) n += s_pic.px[y][x] != 0;
      s_pic.line[y] = same || n == 256 ? LINE_WHOLE : n ? LINE_FIGURES : 0;
      drawn += s_pic.line[y] != 0; whole += s_pic.line[y] == LINE_WHOLE;
    }
  }
  if (2 * whole < drawn)                                           // (discs side by side may fill a line too)
    for (int y = 0; y < ROWS * 16; y++) if (s_pic.line[y]) s_pic.line[y] = LINE_FIGURES;
  for (int r = 0; r < ROWS; r++) open[r] = cell[r][0] != BLANK && !cellEnds(cell, cell[r][0], 0, -1);
  if (!ringCloses(CUT_LEFT)) markCut(CUT_LEFT, open);
  for (int r = 0; r < ROWS; r++) open[r] = cell[r][COLS - 1] != BLANK && !cellEnds(cell, cell[r][COLS - 1], 0, 1);
  if (!ringCloses(CUT_RIGHT)) markCut(CUT_RIGHT, open);
  for (int c = 0; c < COLS; c++) open[c] = cell[0][c] != BLANK && !cellEnds(cell, cell[0][c], -1, 0);
  markCut(CUT_TOP, open);
}
int CtBattleFxPicLine(CtBattleFxLine* c, int line, int hs3, int vs3, int past, int* ly) {
  if (!s_pic.on && !s_pic.scatter) return 0;
  const int up = ((line + 1 + vs3 + 256) & 511) - 256;             // (the map's row, those above the map below 0)
  c->page0 = 256 - ((hs3 - (s_pic.scatter ? 0 : 256 * s_pic.page) + 256) & 511);         // (the picture's column 0 on the screen)
  c->row = up & 511; c->top = 0; c->whole = 0;
  if (s_pic.scatter) { c->row = up; return 1; }
  if (past && !s_pic.line[c->row]) {
    const int in = line < 0 ? -1 - line : 447 - line;              // the screen's own line, mirrored at its edge
    if (s_pic.line[(in + 1 + vs3) & 511] == LINE_WHOLE) *ly = in;
    else if (up < 0) { c->top = 1; *ly = line - 1 - 2 * up; }      // (row -1 is row 0)
    c->row = (*ly + 1 + vs3) & 511;
  }
  c->whole = s_pic.line[c->row] == LINE_WHOLE;
  return 1;
}
int CtBattleFxPicColumn(const CtBattleFxLine* c, int xs) {
  if (!c->pic) return xs < -c->once || xs >= 256 + c->once ? CT_FXPIC_NOTHING : xs;
  if (s_pic.scatter) {                                             // (the page itself, the lines of it under the screen too, is BG3's)
    const int x = xs - c->page0, in = x >= 0 && x < 256 && c->row >= 0 && c->row < 256;
    if (in || (xs >= 0 && xs < 256 && c->line >= 0 && c->line < CT_FIGHT_LINES)) return xs;
    const int v = CtBattleFxScatterAt(x, c->row);
    return v ? CT_FXPIC_COLOUR + v : CT_FXPIC_NOTHING;
  }
  if (xs >= 0 && xs < 256 && !c->top) return xs;
  int x = xs - c->page0, cut = c->top ? CUT_TOP : 0;               // (the picture's column)
  if (c->whole) { x &= 511; return (x > 255 ? 511 - x : x) + c->page0; }
  if (x < 0 || x > 255) {                                          // (mirrored at the edge)
    cut |= x > 255 ? CUT_RIGHT : CUT_LEFT; x = x > 255 ? 511 - x : -1 - x;
    if (x < 0 || x > 255) return CT_FXPIC_NOTHING;
  }
  return (s_pic.px[c->row][x] & cut) == cut ? x + c->page0 : CT_FXPIC_NOTHING;
}
