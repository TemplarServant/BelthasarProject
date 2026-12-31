// battle_fxpic.c - see battle_fxpic.h.
#include "battle_fxpic.h"
#include <string.h>

enum { CUT_LEFT = 2, CUT_RIGHT = 4, CUT_TOP = 8,                   // a pixel's figure is cut by that edge of the map
       LINE_FIGURES = 1, LINE_WHOLE = 2,
       ROWS = 32, COLS = 16, BLANK = -1, FLIP = 0x4000 };
static struct {
  int on, page;
  uint8_t map[0x800], chr[0x1000];                                 // what it was made from
  uint8_t px[ROWS * 16][256], line[ROWS * 16];                     // 0 = clear; the colour (1-3) in bits 4-5
  int8_t axis[2][ROWS];                                            // left and right: the cell a figure's axis is before (0 none),
  uint8_t from[2][ROWS * 16];                                      //   and its first pixel on a line, both counted towards that edge
} s_pic;

// A cell of 16 x 16 pixels into s_pic.px; its map word, or BLANK.
static int cellRead(int r, int c) {
  const uint8_t* m = s_pic.map + (r * 32 + s_pic.page * 16 + c) * 2;
  const int w = m[0] | m[1] << 8; int any = 0;
  for (int y = 0; y < 16; y++) {
    const int ty = w & 0x8000 ? 15 - y : y;
    for (int x = 0; x < 16; x++) {
      const int tx = w & FLIP ? 15 - x : x;
      const uint8_t* t = s_pic.chr + (((w + (tx >> 3) + (ty >> 3) * 16) & 0x3FF) * 16 + (ty & 7) * 2) % 0x4000;
      if (t + 1 >= s_pic.chr + sizeof s_pic.chr) continue;         // (outside the effect's sheets)
      const int bit = 7 - (tx & 7), p = (t[0] >> bit & 1) | (t[1] >> bit & 1) << 1;
      if (p) { s_pic.px[r * 16 + y][c * 16 + x] = (uint8_t)(1 | p << 4); any = 1; }
    }
  }
  return any ? w : BLANK;
}
// A row of cells counted towards the edge. Its cells a..to are the flipped ones of those before a: a figure's right half.
static int flipped(const int* w, int a, int to) {
  for (int i = a; i <= to; i++) if (w[i] == BLANK || 2 * a - 1 - i < 0 || w[i] != (w[2 * a - 1 - i] ^ FLIP)) return 0;
  return 1;
}
static int axisOf(const int* w) {                                  // the axis of the figure at the edge, or 0
  for (int a = COLS - 1; a >= COLS / 2; a--) if (flipped(w, a, COLS - 1)) return a;
  return 0;
}
// A figure ends at a cell the map has elsewhere with nothing on that side of it.
static int cellEnds(int cell[ROWS][COLS], int w, int dr, int dc) {
  for (int r = 0; r < ROWS; r++)
    for (int c = 0; c < COLS; c++)
      if (cell[r][c] == w && r + dr >= 0 && c + dc >= 0 && c + dc < COLS && cell[r + dr][c + dc] == BLANK) return 1;
  return 0;
}
// The first cell of the figure about `axis`, `dc` the way out from it. A cell with an axis of its own before it ends another
// figure, which touches this one.
static int firstOf(int cell[ROWS][COLS], const int* w, int axis, int dc) {
  int f = 2 * axis - COLS;
  for (; f > 0 && w[f - 1] != BLANK && !cellEnds(cell, w[f], 0, dc); f--)
    for (int b = f - 1; b > 0; b--) if (flipped(w, b, f - 1)) return f;
  return f;
}
// ...its first pixel on a line another figure covers: from the axis out past its border, to where nothing is or the colour of
// its middle, `fill`, comes back (the other's).
static int firstCovered(int y, int e, int axis, int first, int fill) {
  int border = 0;
  for (int o = axis - 1; o >= first; o--) {
    const int p = s_pic.px[y][e ? o : 255 - o];
    if (!p || (p == fill && border)) return o + 1;
    border = border || p != fill;
  }
  return first;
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
static void edgeMake(int cell[ROWS][COLS], int e, uint8_t* open) { // e: 0 the left edge, 1 the right
  int w[ROWS][COLS], own[ROWS];
  for (int r = 0; r < ROWS; r++) {
    for (int c = 0; c < COLS; c++) w[r][c] = cell[r][e ? c : COLS - 1 - c];
    own[r] = axisOf(w[r]);
  }
  for (int r = 0; r < ROWS; r++) {
    int of = r;                                                    // (a row another figure covers takes the axis of the nearest)
    for (int d = 1, up = w[r][COLS - 1] != BLANK, dn = up; (up || dn) && !own[of]; d++) {
      up = up && r - d >= 0 && w[r - d][COLS - 1] != BLANK; dn = dn && r + d < ROWS && w[r + d][COLS - 1] != BLANK;
      of = up && own[r - d] ? r - d : dn && own[r + d] ? r + d : r;
    }
    const int axis = own[of], first = axis ? 16 * firstOf(cell, w[r], axis, e ? -1 : 1) : 0;
    const int fill = axis ? s_pic.px[of * 16 + 8][e ? 16 * axis - 1 : 256 - 16 * axis] : 0;
    s_pic.axis[e][r] = (int8_t)axis;
    for (int y = r * 16; y < r * 16 + 16; y++) s_pic.from[e][y] = (uint8_t)(of != r ? firstCovered(y, e, 16 * axis, first, fill) : first);
    open[r] = w[r][COLS - 1] != BLANK && !axis && !cellEnds(cell, w[r][COLS - 1], 0, e ? 1 : -1);
  }
}
void CtBattleFxPicMake(const CtBattleHost* h, int page) {
  if (!h) { s_pic.on = 0; return; }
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
  edgeMake(cell, 0, open); markCut(CUT_LEFT, open);
  edgeMake(cell, 1, open); markCut(CUT_RIGHT, open);
  for (int c = 0; c < COLS; c++) open[c] = cell[0][c] != BLANK && !cellEnds(cell, cell[0][c], -1, 0);
  markCut(CUT_TOP, open);
}
int CtBattleFxPicLine(CtBattleFxLine* c, int line, int hs3, int vs3, int past, int* ly) {
  if (!s_pic.on) return 0;
  const int up = ((line + 1 + vs3 + 256) & 511) - 256;             // (the map's row, those above the map below 0)
  c->page0 = 256 - ((hs3 - 256 * s_pic.page + 256) & 511);         // (the picture's column 0 on the screen)
  c->row = up & 511; c->top = 0;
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
  if (xs >= 0 && xs < 256 && !c->top) return xs;
  int x = xs - c->page0, cut = c->top ? CUT_TOP : 0;               // (the picture's column)
  if (c->whole) { x &= 511; return (x > 255 ? 511 - x : x) + c->page0; }
  if (x < 0 || x > 255) {
    const int e = x > 255, axis = s_pic.axis[e][c->row >> 4];
    const int out = (axis ? 32 * axis : 512) - 1 - (e ? x : 255 - x);   // the other side of the axis, or of the edge
    if (out < s_pic.from[e][c->row]) return CT_FXPIC_NOTHING;
    if (!axis) cut |= e ? CUT_RIGHT : CUT_LEFT;
    x = e ? out : 255 - out;
  }
  return (s_pic.px[c->row][x] & cut) == cut ? x + c->page0 : CT_FXPIC_NOTHING;
}
