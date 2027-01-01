// battle_fxscatter.c - see battle_fxscatter.h.
#include "battle_fxscatter.h"
#include "battle_internal.h"
#include "battle_ram.h"
#include "romview.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { N = 16, PAGE_BYTES = 0x200, PAGES = 24, BLANK = 0x00EE,     // (CD/1052 fills the pages with EE)
       KINDS = 64, SEEN = 2048, STAGES = 16, BIRTHS = 256, GUESSES = 4096,
       LEFT = 11, RIGHT = 11, ABOVE = 9, BELOW = 8,                // the cells around the page: CT_MOT_W and the display's 448 lines,
                                                                   //   and two more, the page being moved by that (effect 77)
       PW = (LEFT + N + RIGHT) * 16, PH = (ABOVE + N + BELOW) * 16 };
typedef struct { int h, w; uint16_t c[N][N]; } Figure;
typedef struct { int kind, page, y, x, turn; } Sight;              // a figure on a page; places are middles, in half cells
typedef struct { int page, y, x, turn, from, h, w; } Birth;        // page: where its stage 0 is or would be; from: its first stage;
                                                                   //   h, w: the most cells it takes, of one around the page
typedef struct { int64_t score; Birth b; } Guess;
static uint8_t s_pages[0x3000];
static int s_known, s_fx, s_n, s_scatter, s_drawn, s_atX, s_atY;
static uint8_t s_chr[0x1000];
static Figure s_kind[KINDS], s_life[STAGES][4];                    // ...the life's stages, by turn: 1 = left-right, 2 = upside down
static int s_kinds, s_stages, s_births, s_own;                     // the births: the game's own first
static Birth s_birth[BIRTHS];
static uint8_t s_px[PH][PW];

static int cellAt(int p, int r, int c) { const uint8_t* m = s_pages + p * PAGE_BYTES + (r * N + c) * 2; return m[0] | m[1] << 8; }
static int flash(int p) {                                          // a page of one cell all over
  for (int i = 0; i < N * N; i++) if (cellAt(p, i / N, i % N) == BLANK || cellAt(p, i / N, i % N) != cellAt(p, 0, 0)) return 0;
  return 1;
}
static void turned(Figure* o, const Figure* f, int turn) {
  o->h = f->h; o->w = f->w;
  for (int r = 0; r < f->h; r++)
    for (int c = 0; c < f->w; c++) {
      const uint16_t v = f->c[turn & 2 ? f->h - 1 - r : r][turn & 1 ? f->w - 1 - c : c];
      o->c[r][c] = v == BLANK ? v : (uint16_t)(v ^ (turn & 1 ? 0x4000 : 0) ^ (turn & 2 ? 0x8000 : 0));
    }
}
static int same(const Figure* a, const Figure* b) {
  if (a->h != b->h || a->w != b->w) return 0;
  for (int r = 0; r < a->h; r++) if (memcmp(a->c[r], b->c[r], (size_t)a->w * 2)) return 0;
  return 1;
}
// The figure's cells about the middle (y, x) of page p: how many are on the page, and how many of those are as drawn.
static int seen(const Figure* f, int p, int y, int x, int whole, int* on) {
  const int r0 = (y - f->h) >> 1, c0 = (x - f->w) >> 1; int n = 0, m = 0;
  for (int r = r0 < 0 ? -r0 : 0; r < f->h && r0 + r < N; r++)
    for (int c = c0 < 0 ? -c0 : 0; c < f->w && c0 + c < N; c++) {
      if (f->c[r][c] == BLANK) continue;
      n++; m += cellAt(p, r0 + r, c0 + c) == f->c[r][c];
      if (whole && m < n) return 0;
    }
  *on = n;
  return m;
}
// The figures that stand alone somewhere, clear of the page's edges: cells joined side by side.
static void kindsRead(void) {
  s_kinds = 0;
  for (int p = 0; p < s_n; p++) {
    uint8_t done[N][N] = { { 0 } };
    for (int i = 0; i < N * N; i++) {
      if (done[i / N][i % N] || cellAt(p, i / N, i % N) == BLANK) continue;
      int todo[N * N], n = 0, at = 0, r0 = N, r1 = 0, c0 = N, c1 = 0;
      todo[n++] = i; done[i / N][i % N] = 1;
      while (at < n) {
        const int r = todo[at] / N, c = todo[at] % N; at++;
        r0 = r < r0 ? r : r0; r1 = r > r1 ? r : r1; c0 = c < c0 ? c : c0; c1 = c > c1 ? c : c1;
        for (int d = 0; d < 4; d++) {
          const int y = r + (d == 0) - (d == 1), x = c + (d == 2) - (d == 3);
          if (y < 0 || y >= N || x < 0 || x >= N || done[y][x] || cellAt(p, y, x) == BLANK) continue;
          done[y][x] = 1; todo[n++] = y * N + x;
        }
      }
      if (!r0 || !c0 || r1 == N - 1 || c1 == N - 1 || s_kinds == KINDS) continue;
      Figure f, t; int k = 0; f.h = r1 - r0 + 1; f.w = c1 - c0 + 1;
      for (int r = 0; r < f.h; r++) for (int c = 0; c < f.w; c++) f.c[r][c] = BLANK;
      for (int j = 0; j < n; j++) f.c[todo[j] / N - r0][todo[j] % N - c0] = (uint16_t)cellAt(p, todo[j] / N, todo[j] % N);
      for (; k < s_kinds; k++) { int turn = 0; for (; turn < 4; turn++) { turned(&t, &f, turn); if (same(&t, &s_kind[k])) break; } if (turn < 4) break; }
      if (k == s_kinds) s_kind[s_kinds++] = f;
    }
  }
}
// The life: the kinds that follow one another at one place, page after page.
static int lifeRead(void) {
  static Sight at[SEEN]; static uint16_t next[KINDS][KINDS][4]; int n = 0, count[KINDS] = { 0 };
  for (int k = 0; k < s_kinds; k++)
    for (int turn = 0; turn < 4; turn++) {
      Figure f; int on; turned(&f, &s_kind[k], turn);
      for (int p = 0; p < s_n; p++)
        for (int r = 0; r + f.h <= N; r++)
          for (int c = 0; c + f.w <= N; c++) {
            const Sight s = { k, p, 2 * r + f.h, 2 * c + f.w, turn }; int j = 0;
            if (!seen(&f, p, s.y, s.x, 1, &on)) continue;
            while (j < n && (at[j].kind != k || at[j].page != p || at[j].y != s.y || at[j].x != s.x)) j++;   // (one with two turns alike)
            if (j == n && n < SEEN) { at[n++] = s; count[k]++; }
          }
    }
  memset(next, 0, sizeof next);
  for (int i = 0; i < n; i++)
    for (int j = 0; j < n; j++)
      if (at[j].page == at[i].page + 1 && at[j].y == at[i].y && at[j].x == at[i].x && at[j].kind != at[i].kind)
        next[at[i].kind][at[j].kind][at[i].turn ^ at[j].turn]++;
  int to[KINDS], turnTo[KINDS], isNext[KINDS] = { 0 }, first = -1, path[STAGES], turn[STAGES];
  #define VOTES(a, b) (next[a][b][0] + next[a][b][1] + next[a][b][2] + next[a][b][3])
  #define TURN_OF(a, b, out) do { out = 0; for (int t_ = 1; t_ < 4; t_++) if (next[a][b][t_] > next[a][b][out]) out = t_; } while (0)
  for (int k = 0; k < s_kinds; k++) {
    int best = -1, votes = 0;
    if (count[k] > 1) for (int j = 0; j < s_kinds; j++) if (count[j] > 1 && VOTES(k, j) > votes) { votes = VOTES(k, j); best = j; }
    to[k] = best; turnTo[k] = 0;
    if (best >= 0) { isNext[best] = 1; TURN_OF(k, best, turnTo[k]); }
  }
  for (int k = 0; k < s_kinds; k++) if (to[k] >= 0 && !isNext[k] && (first < 0 || count[k] > count[first])) first = k;
  if (first < 0) return 0;
  int len = 0; path[len] = first; turn[len++] = 0;
  while (len < STAGES && to[path[len - 1]] >= 0) {
    const int k = to[path[len - 1]]; int i = 0; while (i < len && path[i] != k) i++;
    if (i < len) break;
    turn[len] = turn[len - 1] ^ turnTo[path[len - 1]]; path[len++] = k;
  }
  for (;;) {                                                       // (stages before it that stand alone once only)
    int best = -1, votes = 0, i, t;
    for (int k = 0; k < s_kinds; k++) { for (i = 0; i < len && path[i] != k; i++) {} if (i == len && VOTES(k, path[0]) > votes) { votes = VOTES(k, path[0]); best = k; } }
    if (best < 0 || len == STAGES) break;
    TURN_OF(best, path[0], t); t ^= turn[0];
    memmove(path + 1, path, sizeof *path * (size_t)len); memmove(turn + 1, turn, sizeof *turn * (size_t)len); path[0] = best; turn[0] = t; len++;
  }
  #undef VOTES
  #undef TURN_OF
  for (int i = 0; i < len; i++) for (int t = 0; t < 4; t++) turned(&s_life[i][t], &s_kind[path[i]], turn[i] ^ t);
  return len;
}
static int byScore(const void* a, const void* b) {
  const Guess* x = a; const Guess* y = b;
  if (x->score != y->score) return x->score < y->score ? 1 : -1;
  if (x->b.from != y->b.from) return x->b.from - y->b.from;
  if (x->b.turn != y->b.turn) return x->b.turn - y->b.turn;
  if (x->b.page != y->b.page) return x->b.page - y->b.page;
  return x->b.y != y->b.y ? x->b.y - y->b.y : x->b.x - y->b.x;
}
static int byPage(const void* a, const void* b) {
  const Birth* x = a; const Birth* y = b; const int p = x->page + x->from, q = y->page + y->from;
  return p != q ? p - q : x->y != y->y ? x->y - y->y : x->x - y->x;
}
// The births, the best explained first: each must be most of what its cells show and claim cells no other has. 1 when together
// they are the pages but for the cells drawn for two figures that meet.
static int birthsRead(void) {
  static Guess g[GUESSES]; static uint8_t used[PAGES][N][N], tried[PAGES + STAGES][2 * N + 32][2 * N + 32]; int n = 0;
  memset(tried, 0, sizeof tried);
  for (int i = 0; i < s_stages; i++)
    for (int t = 0; t < 4; t++) {
      const Figure* f = &s_life[i][t]; int on;
      for (int p = 0; p < s_n; p++)
        for (int y = f->h - 2 * (f->h - 1); y <= 2 * N + f->h - 2; y += 2)
          for (int x = f->w - 2 * (f->w - 1); x <= 2 * N + f->w - 2; x += 2) {
            uint8_t* const done = &tried[p - i + STAGES][y + 16][x + 16];
            if ((*done >> t & 1) || !seen(f, p, y, x, 1, &on) || on < 2) continue;
            *done |= (uint8_t)(1 << t);
            for (int from = 0; from < s_stages - 2; from++) {
              int64_t m = 0, all = 0;
              for (int j = from; j < s_stages; j++)
                if (p - i + j >= 0 && p - i + j < s_n) { int o; m += seen(&s_life[j][t], p - i + j, y, x, 0, &o); all += o; }
              if (all < 2 || 10 * m < 6 * all || n == GUESSES) continue;
              g[n].score = m * m * m * 4096 / (all * all); g[n++].b = (Birth){ p - i, y, x, t, from, 0, 0 };
            }
          }
    }
  qsort(g, (size_t)n, sizeof *g, byScore);
  memset(used, 0, sizeof used); s_births = 0;
  for (int k = 0; k < n && s_births < BIRTHS / 4; k++) {
    const Birth* b = &g[k].b; int all = 0, fresh = 0;
    for (int pass = 0; pass < 2; pass++) {
      for (int j = b->from; j < s_stages; j++) {
        const int p = b->page + j; const Figure* f = &s_life[j][b->turn]; const int r0 = (b->y - f->h) >> 1, c0 = (b->x - f->w) >> 1;
        if (p < 0 || p >= s_n) continue;
        for (int r = 0; r < f->h; r++)
          for (int c = 0; c < f->w; c++) {
            if (r0 + r < 0 || r0 + r >= N || c0 + c < 0 || c0 + c >= N || f->c[r][c] == BLANK || cellAt(p, r0 + r, c0 + c) != f->c[r][c]) continue;
            if (pass) used[p][r0 + r][c0 + c] = 1; else { all++; fresh += !used[p][r0 + r][c0 + c]; }
          }
      }
      if (10 * fresh < 6 * all) break;
    }
    if (10 * fresh >= 6 * all) s_birth[s_births++] = *b;
  }
  qsort(s_birth, (size_t)s_births, sizeof *s_birth, byPage);
  int cells = 0, told = 0;
  for (int p = 0; p < s_n; p++) {
    if (!flash(p)) for (int i = 0; i < N * N; i++) { cells += cellAt(p, i / N, i % N) != BLANK; told += used[p][i / N][i % N]; }
  }
  return cells && 16 * told >= 15 * cells;
}
// Two births on the pages both are on: the cells they share, and through *near how far apart they are (or as it was).
static int meet(const Birth* a, const Birth* b, int* near) {
  int cells = 0; const int dy = abs(a->y - b->y), dx = abs(a->x - b->x);
  for (int i = a->from; i < s_stages; i++) {
    const int j = a->page + i - b->page; if (j < b->from || j >= s_stages) continue;
    const Figure* f = &s_life[i][0]; const Figure* g = &s_life[j][0]; const int h = (f->h + g->h - dy) / 2, w = (f->w + g->w - dx) / 2;
    if (h > 0 && w > 0) cells += h * w;
    if ((dy > dx ? dy : dx) < *near) *near = dy > dx ? dy : dx;
  }
  return cells;
}
// More births around the page -- left of it, right, above and under -- as many a cell as on it. Each of the game's own gives its
// moment, first stage and turn to its share; the place is the generator's, on the rows the game's own are on (Lavos' rain falls on
// the lower ones), the figure clear of the page and no nearer the others, nor over more of them, than the game's own are to one
// another.
static void birthsAround(void) {
  uint32_t seed = 0x9E3779B9u ^ (uint32_t)s_fx * 0x01000193u; int nearest = 4 * N, over = 0, y0 = 2 * N, y1 = 0;
  s_own = s_births;
  for (int i = 0; i < s_own; i++) {
    for (int j = 0; j < i; j++) { const int c = meet(&s_birth[i], &s_birth[j], &nearest); if (c > over) over = c; }
    if (s_birth[i].y < y0) y0 = s_birth[i].y;
    if (s_birth[i].y > y1) y1 = s_birth[i].y;
  }
  y0 = y0 < 0 ? 0 : y0 >> 1; y1 = y1 > 2 * N ? N : y1 >> 1;
  const int cols = LEFT + N + RIGHT, up = y0 <= 2 ? ABOVE : 0, down = y1 >= N - 2 ? BELOW : 0;   // (none above rows it leaves free)
  const struct { int y0, y1, x0, x1, cells; } at[4] = { { y0, y1, -LEFT, 0, N * LEFT }, { y0, y1, N, N + RIGHT, N * RIGHT },
    { -ABOVE, 0, -LEFT, N + RIGHT, up * cols }, { N, N + BELOW, -LEFT, N + RIGHT, down * cols } };
  int owed[4] = { N * N / 2, N * N / 2, 0, 0 };
  for (int i = 0; i < s_own; i++) {
    int h = 0, w = 0;
    for (int j = s_birth[i].from; j < s_stages; j++) { if (s_life[j][0].h > h) h = s_life[j][0].h; if (s_life[j][0].w > w) w = s_life[j][0].w; }
    for (int o = 0; o < 4; o++) for (owed[o] += at[o].cells; owed[o] >= N * N && s_births < BIRTHS; owed[o] -= N * N) {
      Birth best = s_birth[i]; int bestNear = INT_MIN;
      for (int k = 0; k < 64; k++) {
        Birth b = s_birth[i]; int near = 8 * N, most = 0;
        #define ROLL(n) (seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5, (int)((seed >> 8) % (uint32_t)(n)))
        do { b.y = 2 * (at[o].y0 + ROLL(at[o].y1 - at[o].y0 + 1)) + (h & 1); b.x = 2 * (at[o].x0 + ROLL(at[o].x1 - at[o].x0 + 1)) + (w & 1); }
        while (b.y + h > 0 && b.y - h < 2 * N && b.x + w > 0 && b.x - w < 2 * N);
        #undef ROLL
        for (int j = 0; j < s_births; j++) { const int c = meet(&b, &s_birth[j], &near); if (c > most) most = c; }
        const int fits = most <= over && near >= nearest;
        if (fits || near - most > bestNear) { best = b; bestNear = near - most; }
        if (fits) break;
      }
      best.h = h; best.w = w; s_birth[s_births++] = best;
    }
  }
  qsort(s_birth, (size_t)s_births, sizeof *s_birth, byPage);       // (a newer figure is drawn over an older one)
}
static int pixelOf(int w, int x, int y) {                          // a 16 x 16 cell's (battleFxBg3PixelP)
  if (w & 0x4000) x = 15 - x;
  if (w & 0x8000) y = 15 - y;
  const uint32_t a = (uint32_t)((w + (x >> 3) + (y >> 3) * 16) & 0x3FF) * 16 + (uint32_t)(y & 7) * 2;
  if (a + 1 >= sizeof s_chr) return 0;
  const int bit = 7 - (x & 7), p = (s_chr[a] >> bit & 1) | (s_chr[a + 1] >> bit & 1) << 1;
  return p ? 4 * ((w & 0x1C00) >> 10) + p + (w & 0x2000 ? CT_FXSCATTER_FRONT : 0) : 0;
}
// A birth around the page that reaches into the box y0-y1, x0-x1 of it, in pixels.
static int reaches(const Birth* b, int y0, int y1, int x0, int x1) {
  return b->h && (b->y + b->h) * 8 > y0 && (b->y - b->h) * 8 < y1 && (b->x + b->w) * 8 > x0 && (b->x - b->w) * 8 < x1;
}
static void pageDraw(int p) {
  memset(s_px, 0, sizeof s_px); s_drawn = p;
  for (int k = 0; k < s_births; k++) {
    const Birth* b = &s_birth[k]; const int i = p - b->page;
    if (i < b->from || i >= s_stages) continue;
    if (reaches(b, s_atY, s_atY + CT_FIGHT_LINES, s_atX, s_atX + 256)) continue;   // (the page moved: the screen's edge would cut it)
    const Figure* f = &s_life[i][b->turn]; const int y0 = (b->y - f->h) * 8 + ABOVE * 16, x0 = (b->x - f->w) * 8 + LEFT * 16;
    for (int y = 0; y < f->h * 16; y++)
      for (int x = 0; x < f->w * 16; x++) {
        const int w = f->c[y >> 4][x >> 4];
        if (w == BLANK || y0 + y < 0 || y0 + y >= PH || x0 + x < 0 || x0 + x >= PW) continue;
        const int v = pixelOf(w, x & 15, y & 15);
        if (v) s_px[y0 + y][x0 + x] = (uint8_t)v;
      }
  }
}
static void effectRead(const uint8_t* s, int fx) {
  long len = 0; const uint8_t* rom = CtBattleRom(&len); s_known = 1; s_fx = fx; s_scatter = 0; s_births = s_stages = s_kinds = 0; s_drawn = -1;
  memcpy(s_pages, s + BR_FX_PAGES, sizeof s_pages);
  if (!rom) return;
  s_n = CtRomByte(rom, 0x400000L, (long)(ROM_FX_LAYOUT_ROW + (uint32_t)fx * 6)) & 0x3F;   // CD/1097
  if (s[BR_FX_LAYOUT_ROW + 5] != N || s_n < 4 || s_n > PAGES) return;       // (a page of fewer rows is a figure's, put at its target)
  kindsRead();
  s_stages = lifeRead();
  if (s_stages < 3 || !birthsRead() || s_births < 6) return;
  s_scatter = 1;
  birthsAround();
}
static void effectTake(const CtBattleHost* h) {
  const uint8_t* s = h->mem; const int fx = s[BR_FX_PROGRAM_ID];
  if (!s_known || s_fx != fx || memcmp(s_pages, s + BR_FX_PAGES, sizeof s_pages)) effectRead(s, fx);
  if (memcmp(s_chr, h->fxBg3Chr, sizeof s_chr)) { memcpy(s_chr, h->fxBg3Chr, sizeof s_chr); s_drawn = -1; }
}
int CtBattleFxScatterTell(const CtBattleHost* h, FILE* to) {
  effectTake(h);
  if (!s_scatter) return 0;
  int off = 0, of = 0, over = 0;
  for (int p = 0; p < s_n; p++) {
    if (flash(p)) continue;
    pageDraw(p);
    for (int y = 0; y < N * 16; y++)
      for (int x = 0; x < N * 16; x++) { const int v = pixelOf(cellAt(p, y >> 4, x >> 4), x & 15, y & 15); of += v != 0; off += v != s_px[ABOVE * 16 + y][LEFT * 16 + x]; }
  }
  for (int k = 0; k < s_births; k++)                               // (one from outside that reaches into the page)
    over += reaches(&s_birth[k], 0, N * 16, 0, N * 16);
  fprintf(to, "fxscatter effect %02X: %d pages, %d stages, %d births on the page and %d around it (%d reach into it); %d of the page's %d pixels drawn otherwise\n",
          s_fx, s_n, s_stages, s_own, s_births - s_own, over, off, of);
  s_drawn = -1;
  return 1;
}
int CtBattleFxScatterMake(const CtBattleHost* h, int x, int y) {
  const uint8_t* s = h->mem; static int tell = -1;
  if (tell < 0) { const char* const e = getenv("CT_BATTLE_FXSCATTER"); tell = e && *e; }
  if (tell && (!s_known || s_fx != s[BR_FX_PROGRAM_ID])) CtBattleFxScatterTell(h, stderr);
  effectTake(h);
  const int p = ((s[BR_FX_BLOCK_LAST_SRC] | s[BR_FX_BLOCK_LAST_SRC + 1] << 8) - BR_FX_PAGES) / PAGE_BYTES;
  if (!s_scatter || s[BR_FX_BLOCK_LAST_QUADRANT] || p < 0 || p >= s_n || flash(p)) return 0;
  x = ((x + 256) & 511) - 256; y = ((y + 256) & 511) - 256;        // (the map comes round every 512)
  if (x < -128 || x > 128 || y < -128 || y > 128) return 0;        // (another part of the map: the page is hidden)
  for (int r = 0; r < N; r++)                                      // (the page is the one on the screen)
    if (memcmp(h->fxBg3Map + r * 64, s_pages + p * PAGE_BYTES + r * N * 2, N * 2)) return 0;
  if (p != s_drawn || x != s_atX || y != s_atY) { s_atX = x; s_atY = y; pageDraw(p); }
  return 1;
}
int CtBattleFxScatterAt(int x, int y) {
  x += LEFT * 16; y += ABOVE * 16;
  return x < 0 || x >= PW || y < 0 || y >= PH ? 0 : s_px[y][x];
}
