// marks8.c - a letter of the 8x8 menu font with its accent (marks8.h). The cell is the letter's own: a capital, which fills it, is
// squeezed to make room (the rows that say the least are lost first), an i or a j gives its dot up.
#include "marks8.h"
#include <string.h>

enum { N = 8, BODY = 3, SHADOW = 1, LETTERS = 52, UPPER_A = 0xA0, LOWER_I = 0xC2, LOWER_J = 0xC3, BANG = 0xDE, QUERY = 0xDF, KINDS = 8, CEDILLA = 6 };
typedef uint8_t Cell[N][N];

int CtMarkCode(int code, int mark) {
  if (mark == CT_MARK_TURNED) return code == BANG || code == QUERY ? CT_MARK_TILES + KINDS * LETTERS + (code - BANG) : code;
  if (code < UPPER_A || code >= UPPER_A + LETTERS || !ctTextIsMark(mark)) return code;
  return CT_MARK_TILES + (mark - CT_MARK_FIRST) * LETTERS + (code - UPPER_A);
}
static void cellRead(const uint8_t* g, Cell p) {
  for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) p[y][x] = (uint8_t)((g[y * 2] >> (7 - x) & 1) | (g[y * 2 + 1] >> (7 - x) & 1) << 1);
}
static int inked(const uint8_t row[N]) { return memchr(row, BODY, N) != NULL; }
static void turned(Cell p) {                               // in its own place, its shadow again to the right and below
  Cell o; int x0 = N, x1 = -1, y0 = N, y1 = -1;
  for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) if (p[y][x] > SHADOW) {
    if (x < x0) x0 = x;
    if (x > x1) x1 = x;
    if (y < y0) y0 = y;
    if (y > y1) y1 = y;
  }
  memcpy(o, p, sizeof o); memset(p, 0, sizeof o);
  for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) if (o[y][x] > SHADOW) p[y0 + y1 - y][x0 + x1 - x] = o[y][x];
  for (int y = N - 1; y; y--) for (int x = N - 1; x; x--) if (!p[y][x] && p[y - 1][x - 1] == BODY) p[y][x] = SHADOW;
}
static void cedilla(Cell p) {
  int l = N, r = -1;
  for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) if (p[y][x] == BODY) { if (x < l) l = x; if (x > r) r = x; }
  const int mid = (l + r + 1) / 2;
  if (r < 0) return;
  p[N - 1][mid] = BODY;
  if (mid + 1 < N) p[N - 1][mid + 1] = SHADOW;
}
static void squeeze(Cell p) {                              // one row less: of the two next to each other most alike, the upper
  int at = 1, least = N + 1, top = 0;
  while (top < N && !inked(p[top])) top++;
  for (int y = top + 1; y < N - 1; y++) {
    int d = 0;
    for (int x = 0; x < N; x++) d += p[y][x] != p[y + 1][x];
    if (d < least) { least = d; at = y; }
  }
  memmove(p[1], p[0], (size_t)at * N); memset(p[0], 0, N);
}
static void accent(Cell p, int kind, int dotted) {
  static const char* const SHAPE[KINDS][2] = { { "#.", ".#" }, { ".#", "#." }, { ".#.", "#.#" }, { ".#.#", "#.#." }, { "#.#", NULL }, { "##", "##" }, { NULL, NULL }, { "#.#", ".#." } };
  const char* const* s = SHAPE[kind]; const int w = (int)strlen(s[0]), rows = s[1] ? 2 : 1;
  int top = 0, l = N, r = -1;
  if (dotted) {                                            // (the dot, its shadow and the row under them: the accent stands over its columns)
    while (top < N && !inked(p[top])) top++;
    for (int x = 0; x < N && top < N; x++) if (p[top][x] == BODY) { if (x < l) l = x; r = x; }
    while (top < N && inked(p[top])) memset(p[top++], 0, N);
    while (top < N && !inked(p[top])) memset(p[top++], 0, N);
  }
  for (top = 0; top < N && !inked(p[top]);) top++;
  for (; top < 2; top++) squeeze(p);
  for (int y = 0; y < N && !dotted; y++) for (int x = 0; x < N; x++) if (p[y][x] == BODY) { if (x < l) l = x; if (x > r) r = x; }
  const int left = l + r + 2 > w ? (l + r + 2 - w) / 2 : 0, at = top - 2 - (dotted && rows == 2);   // (a letter so low has a row to spare under it)
  for (int pass = 0; pass < 2; pass++)                     // (the shadow first, one point right and down)
    for (int y = 0; y < rows; y++) for (int x = 0; x < w; x++) if (s[y][x] == '#') {
      const int Y = at + y + !pass, X = left + x + !pass;
      if (Y < N && X < N && (pass || !p[Y][X])) p[Y][X] = pass ? BODY : SHADOW;
    }
}
const uint8_t* CtMarkTile(const uint8_t* font, int code, uint8_t own[16]) {
  const int k = code - CT_MARK_TILES, kind = k / LETTERS; Cell p;
  if (k < 0 || k > KINDS * LETTERS + 1) return font + (code & 0xFF) * 16;
  const int letter = kind == KINDS ? BANG + k % LETTERS : UPPER_A + k % LETTERS;
  cellRead(font + letter * 16, p);
  if (kind == KINDS) turned(p); else if (kind == CEDILLA) cedilla(p); else accent(p, kind, letter == LOWER_I || letter == LOWER_J);
  memset(own, 0, 16);
  for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) for (int b = 0; b < 2; b++) own[y * 2 + b] |= (uint8_t)((p[y][x] >> b & 1) << (7 - x));
  return own;
}
