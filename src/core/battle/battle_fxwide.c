// battle_fxwide.c - see battle_fxwide.h. disasm/notes/battle_fx_program_census.md, "A circle past the game's own screen".
//
// Op 8B's circle is drawn from a radius of 7 bits (CD/31AA `AND #7F`) and grown by the program's op 89 inside counted loops
// (ops 83 / 84): the loops end when the circle has left the SNES's 256 columns. In a wider picture the end shows: Aura Whirl's
// ring (program 03) stops at 160 pixels and its hole closes it there. Here the circle is followed as the program draws it, and
//   - one that was growing and is as wide as the SNES's screen goes on at its pace once the program lets it stand;
//   - of a ring (the two windows' circles, one centre) both go on, also over the clear that ends the ring for the game: its
//     hole had closed it, or the screen had none of it left;
//   - when the program turns the effect off before the circle is out of the picture, the pace is raised from the moment the
//     circle is as wide as the SNES's screen, so that it leaves (a disc: covers the picture) in the time there is.
// Only shapes 4 and 5, twice as wide as the radius, get that wide.
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "fx_ops.h"
#include "battle_ram.h"
#include "battle_fxwide.h"
#include "romview.h"

enum { SCREEN_R = 64, DRAWN_R = 0x7F, MOST_R = 2000 };   // (a radius of 64 is the screen's 256 columns wide)
typedef struct {
  int live, kind, cx, cy, last, X;      // the shape record as op 8B last drew it, and the program's slot
  int R, f, dR, df;                     // its last growth: to the radius R on frame f, by dR in df frames
  int asked, emptied, hard, pace;       // `pace`: raised, from radius `from` on frame `at`, `step` a frame
  double from, step; int at;
  uint8_t set[9];                       // the staged screens, windows and math it was drawn under
} Circle;
static Circle s_c[2];
static int s_gap[2];                    // a ring: circle 0's radius less circle 1's, after each of the last two draws
typedef struct { int frame, on[2], kind[2], cx[2], cy[2]; double R[2]; } Shown;
static Shown s_now, s_was;              // this frame's circles are in the buffer the next picture shows
static int s_pic[4];

void CtBattleFxPicture(int x0, int y0, int x1, int y1) { s_pic[0] = x0; s_pic[1] = y0; s_pic[2] = x1; s_pic[3] = y1; }
int battleFxPictureWide(void) { return s_pic[2] - s_pic[0] > 256; }
int battleFxPictureAbove(void) { return s_pic[1] < 0; }
void battleFxGoOnForget(void) { memset(s_c, 0, sizeof s_c); memset(&s_now, 0, sizeof s_now); memset(&s_was, 0, sizeof s_was); }

static void setOf(const uint8_t* s, uint8_t* set) {
  memcpy(set, s + BR_WINDOW_REG_STAGE, 5); memcpy(set + 5, s + BR_PPU_STAGE_TM, 2); memcpy(set + 7, s + BR_PPU_STAGE_CGWSEL, 2);
}
void battleFxGoOnDrawn(const uint8_t* s, int frame, int X, int k) {
  Circle* const c = &s_c[k & 1];
  const int kind = s[BR_FX_SHAPE_KIND + k] & 0x7F, cx = s[BR_FX_SHAPE_CENTRE_X + k], cy = s[BR_FX_SHAPE_CENTRE_Y + k], r = s[BR_FX_SHAPE_RADIUS + k];
  if (!c->live || c->kind != kind || c->cx != cx || c->cy != cy || r < c->last) {
    memset(c, 0, sizeof *c);
    c->live = 1; c->kind = kind; c->cx = cx; c->cy = cy; c->R = r; c->f = frame;
  } else if (r > c->last && r <= DRAWN_R) {     // (past 7F the game draws no such circle: it stands at the last one)
    c->dR = r - c->R; c->df = frame - c->f; c->R = r; c->f = frame;
  }
  c->last = r; c->X = X; c->emptied = c->hard = 0;
  setOf(s, c->set);
  s_gap[1] = s_gap[0]; s_gap[0] = s_c[0].last - s_c[1].last;
}
void battleFxGoOnCarried(int w) { s_c[w].emptied = 0; }
void battleFxGoOnEmptied(int w, int hard) { s_c[w].emptied = 1; s_c[w].hard |= hard; }

static double paceOf(const Circle* c) { return c->pace ? c->step : c->df > 0 ? (double)c->dR / c->df : 0; }
static double radiusAt(const Circle* c, int f) {
  const double r = c->pace ? c->from + c->step * (f - c->at) : c->R + paceOf(c) * (f - c->f);
  return r > MOST_R ? MOST_R : r;
}
static int ringOf(const Circle* a, const Circle* b) { return a->live && b->live && a->kind == b->kind && a->cx == b->cx && a->cy == b->cy; }
static int wideOf(const Circle* c) { return (c->kind == 4 || c->kind == 5) && (c->R >= SCREEN_R || c->pace); }

// The frames until the program (slot c->X, read on from its pointer as CD/1654 runs it) turns the effect off or begins another
// shape; for a disc, until it empties the window too. -1: the circle shrinks first, nothing cuts it. A wait on the anim script
// counts as none.
static int framesLeft(const uint8_t* s, const Circle* c, int k, int ring) {
  // the bytes of ops 80..F9, the op included (the length law, battle_fx_program_census.md sec. 2)
  static const char LEN[] = "2222121225522284231422242222322222588225A322322223222222222222262229261228221332222222223323332222421222222223222212222222233";
  long len = 0; const uint8_t* const rom = CtBattleRom(&len);
  const int X = c->X; int p = s[BR_FX_PROG_PTR + X] | s[BR_FX_PROG_PTR + 1 + X] << 8, f = 0, empty = 0;
  int count = s[BR_FX_PROG_LOOP_COUNT + X], head = (s[BR_FX_PROG_LOOP_HEAD + X] | s[BR_FX_PROG_LOOP_HEAD + 1 + X] << 8) + 1;   // (kept: the count byte's address)
  int back = (s[BR_FX_PROG_CALL_RETURN + X] | s[BR_FX_PROG_CALL_RETURN + 1 + X] << 8) + 1;   // (...and the call's last byte's)
  const int div = s[BR_FX_PROG_DIVIDER + X] ? s[BR_FX_PROG_DIVIDER + X] : 1;
  if (!rom || !s[BR_FX_PROG_ACTIVE + X]) return -1;
  #define AT(o) CtRomByte(rom, 0x400000L, 0x110000L + (((o)) & 0xFFFF))
  for (int n = 0; n < 6000 && f < 600; n++) {
    const int op = AT(p), a = AT(p + 1), b = AT(p + 2);
    if (op < FXOP_MISC) { if (empty) break; f++; p++; continue; }  // a block or an idle: the frame ends
    if (op > FXOP_POKE_BYTE) break;
    switch (op) {
      case FXOP_LOOP_START: case FXOP_BLOCK_LOOP_START: count = (a + 1) & 0xFF; head = p + 2; p += 2; continue;
      case FXOP_LOOP_END: case FXOP_BLOCK_LOOP_END: count = (count - 1) & 0xFF; p = count ? head : p + 1; continue;
      case FXOP_CALL: back = p + 3; p = a | b << 8; continue;
      case FXOP_RETURN: p = back; continue;
      case FXOP_JUMP: p = a | b << 8; continue;
      case FXOP_WINDOW_FILL: if (a) goto end; if (!ring) empty = 1; break;
      case FXOP_SHAPE_DRAW: case FXOP_WINDOW_CARRY: if (a == k) empty = 0; break;
      case FXOP_SHAPE_STEP: if ((a == k || ring) && (AT(p + 4) & 0x80)) return -1; break;
      case FXOP_SHAPE_SET: if (ring || (a & 1) == k) goto end; break;  // (the low digit: the record)
      case FXOP_HDMA_PRESET: case FXOP_COLOUR_MATH: case FXOP_W12SEL: case FXOP_W34SEL: case FXOP_WOBJSEL: case FXOP_WBGLOG:
      case FXOP_WOBJLOG: case FXOP_CGWSEL: case FXOP_CGADSUB: case FXOP_MAIN_SCREEN:
      case FXOP_SUB_SCREEN_WINDOW: case FXOP_SHAPE_KIND: case FXOP_JUMP_TABLE_LOW: case FXOP_JUMP_TABLE_HIGH: goto end;
    }
    p += LEN[op - 0x80] == 'A' ? 10 : LEN[op - 0x80] - '0';
  }
end:
  #undef AT
  return (f + 1) * div;
}
// The radius of the circle through the picture's farthest corner.
static double radiusOut(const Circle* c) {
  const double dx = fmax(c->cx - s_pic[0], s_pic[2] - 1 - c->cx) / 2, dy = fmax(c->cy - s_pic[1], s_pic[3] - 1 - c->cy) / (c->kind == 5 ? 2 : 1);
  return sqrt(dx * dx + dy * dy) + 1;
}
static void step(const uint8_t* s, int f) {
  for (int w = 0; w < 2; w++) {
    Circle* const c = &s_c[w]; uint8_t set[9];
    if (!c->live) continue;
    setOf(s, set);
    if (c->hard || memcmp(set, c->set, sizeof set) || (s[BR_FX_SHAPE_KIND + w] & 0x7F) != c->kind || s[BR_FX_SHAPE_CENTRE_X + w] != c->cx
        || s[BR_FX_SHAPE_CENTRE_Y + w] != c->cy || s[BR_FX_SHAPE_RADIUS + w] != c->last) c->live = 0;
  }
  const int ring = ringOf(&s_c[0], &s_c[1]) && s_c[0].dR > 0 && s_c[1].dR > 0, both = ring && wideOf(&s_c[0]) && wideOf(&s_c[1]);
  for (int w = 0; w < 2; w++) if (s_c[w].emptied && !both) s_c[w].live = 0;
  for (int w = 0; w < 2; w++) {
    Circle* const c = &s_c[w]; Circle* const o = &s_c[!w];
    if (!c->live || c->asked || c->dR <= 0 || !wideOf(c)) continue;
    c->asked = 1;
    const int left = framesLeft(s, c, w, ring);
    const double in = ring && radiusAt(o, f) < radiusAt(c, f) ? radiusAt(o, f) : radiusAt(c, f), need = left > 0 ? (radiusOut(c) - in) / left : 0;
    // (two circles that overtake each other in turns, a frame each: the ring is as thick as they stand apart on average)
    const int turns = ring && (s_gap[0] < 0) != (s_gap[1] < 0) && s_gap[0] && s_gap[1];
    const double mid = (radiusAt(c, f) + radiusAt(o, f)) / 2, apart = (abs(s_gap[0]) + abs(s_gap[1])) / 4.0;
    for (int i = 0; i < 1 + ring; i++) {
      Circle* const q = i ? o : c;
      if (need <= paceOf(q) && !turns) continue;
      q->from = !turns ? radiusAt(q, f) : i ? mid - apart : mid + apart; q->at = f; q->step = fmax(need, paceOf(q)); q->pace = 1; q->asked = 1;
    }
  }
}
// Window w's edges on `line`, uncut; left > right: none.
static void edgesAt(const Shown* n, int w, int line, int* left, int* right) {
  const double r = n->R[w], d = n->kind[w] == 5 ? (line - n->cy[w] - 0.5) / 2 : line - n->cy[w], q = r * r - d * d;   // (shape 5: a row on two lines, CD/33D9)
  if (q < 0) { *left = 1; *right = 0; return; }
  const int h = (int)(2 * sqrt(q) + 0.5);
  *left = n->cx[w] - h; *right = n->cx[w] + h;
}
static void put(const Shown* n, CtFrameFightRegs* R, int line) {
  for (int w = 0; w < 2; w++) {
    if (!n->on[w]) continue;
    int l, r; edgesAt(n, w, line, &l, &r);
    const int none = l > 255 || r < 0 || l > r;
    R->reg[0x26 + 2 * w] = (uint8_t)(none ? 0xFF : l < 0 ? 0 : l); R->reg[0x27 + 2 * w] = (uint8_t)(none ? 0 : r > 255 ? 255 : r);
    R->sideOn |= (uint8_t)(1 << w); R->side[w][0] = (int16_t)l; R->side[w][1] = (int16_t)r;
  }
}
int battleFxGoOnApply(CtFrameFight* o, const uint8_t* s, int frame, const uint8_t* lines) {
  if (s_pic[0] >= s_pic[2]) return 0;
  if (frame != s_now.frame) {
    if (frame < s_now.frame || frame > s_now.frame + 8) memset(s_c, 0, sizeof s_c);   // (another fight's, or a snapshot's)
    s_was = s_now; step(s, frame); s_now.frame = frame;
    for (int w = 0; w < 2; w++) {
      const Circle* const c = &s_c[w];
      s_now.on[w] = c->live && c->dR > 0 && wideOf(c) && (c->pace || frame - c->f >= c->df);
      s_now.kind[w] = c->kind; s_now.cx[w] = c->cx; s_now.cy[w] = c->cy; s_now.R[w] = radiusAt(c, frame);
    }
  }
  const Shown* const n = &s_was;
  if (!(n->on[0] | n->on[1])) return 0;
  int any = 0;
  for (int line = 0; line < CT_FIGHT_LINES; line++) {
    if (o->own[line] && lines[line]) { put(n, &o->regs[line], line); any = 1; }
    if (o->near[line] || o->side[line]) put(n, &o->band[line], line);
  }
  if (!any) return 0;
  for (int k = 0; k < CT_FIGHT_PAST; k++) {
    if (o->edgeOn[0]) put(n, &o->over[k], -1 - k);
    if (o->edgeOn[1]) put(n, &o->under[k], CT_FIGHT_LINES + k);
  }
  return 1;
}
