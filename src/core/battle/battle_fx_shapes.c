// battle_fx_shapes.c -- the shapes an effect cuts out of the screen: lines, triangles, quads, half planes and circles, drawn
// into the two windows' line buffers.
#include <math.h>
#include <string.h>
#include "fx_ops.h"
#include "battle_ram.h"
#include "romview.h"
#include "battle_fxwide.h"
#include "battle_module.h"
#include "battle_fx_priv.h"

// CE/E7CF: the direction of the segment ($23,$24) -> ($25,$26), in 256ths of a turn.
static int battleFxAngle(const uint8_t* rom, int x1, int y1, int x2, int y2) {
  int a = x1 & 7; x1 = (x1 - a) & 0xFF; x2 = (x2 - a) & 0xFF;      // EE7CF-EE7E1
  a = y1 & 7; y1 = (y1 - a) & 0xFF; y2 = (y2 - a) & 0xFF;          // EE7E3-EE7F5
  int d27 = (x1 - x2) & 0xFF, s28 = (x1 < x2) ? 0xFF : 0x00;       // EE7F7-EE802
  int d29 = (y1 - y2) & 0xFF, s2A = (y1 < y2) ? 0xFF : 0x00;       // EE804-EE80F
  int m48 = ((d27 ^ s28) - s28) & 0xFF, m4A = ((d29 ^ s2A) - s2A) & 0xFF;   // EE811-EE825 (|dx|, |dy|)
  if (m48 & 4) m48 += 8;                                           // EE829-EE834 (16-bit)
  if (m4A & 4) m4A += 8;                                           // EE836-EE841
  int idx = ((m4A & 0xFFF8) << 2) + (m48 >> 3);                    // EE843-EE854
  int t = CtRomByte(rom, 0x400000L, (long)((uint32_t)ROM_ANGLE_TBL + idx));                              // EE85B
  if (!(s28 & 0x80)) return ((s2A & 0x80) ? (0x80 - t) : (0x80 + t)) & 0xFF;   // EE863-EE876
  return ((s2A & 0x80) ? t : (0 - t)) & 0xFF;                      // EE879-EE882
}
// D1/F972: an edge's 8.8 x-step, (xend - xstart) << 8 / dy through the hardware divider ($4204/$4206; x/0 = FFFF),
// negated on the borrow path.
int battleFxSlope(int xend, int xstart, int dy) {
  int d = (xend - xstart) & 0xFF;
  if (xend >= xstart) return dy ? ((d << 8) / dy) & 0xFFFF : 0xFFFF;                 // D1/F979-F98D
  d = (xstart - xend) & 0xFF;                                                          // D1/F98E `EOR #FF / INC A`
  return (-(dy ? ((d << 8) / dy) : 0xFFFF)) & 0xFFFF;                                  // D1/F9A1-F9AB
}
// D1/F9AF: fill quad n's window pair from the eight corner bytes at $CD0D+n.. ($CD0D x0 $CD0F y0 $CD11 x1 $CD13 y1
// $CD15 x2 $CD17 y2 $CD19 x3 $CD1B y3), through the WRAM port $2180 (the high byte of each 16-bit `STA $217F`; the low
// byte goes to APU port 3, and two `LDA $217F` reads step the port over the other window's pair).
static void btFxPolySides(const uint8_t* s, int w, const int* x, const int* y, int n, int wedge);
void battleFxRaster(CtBattleHost* h, int n) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  s[BR_FX_WINDOW_PAIR] = (uint8_t)n;                                          // D1/F9B0
  int px[4], py[4];
  for (int k = 0; k < 4; k++) { px[k] = s[BR_FX_QUAD_X + n + k * 4]; py[k] = s[BR_FX_QUAD_Y + n + k * 4]; }   // D1/F9B3-F9D9
  int cx[4], cy[4]; for (int k = 0; k < 4; k++) { cx[k] = px[k]; cy[k] = py[k]; }   // (round the shape: 0-1, 1-3, 3-2, 2-0)
  #define SWAP(i, j) do { int t_ = px[i]; px[i] = px[j]; px[j] = t_; t_ = py[i]; py[i] = py[j]; py[j] = t_; } while (0)
  for (int pass = 0; pass < 4; pass++)                             // D1/F8EB: four passes, `CMP / BCC` = swap on >=
    for (int k = 0; k < 3; k++) if (py[k] >= py[k + 1]) SWAP(k, k + 1);
  int mode;
  if (py[0] == py[1]) {                                            // D1/F9E7 flat top
    if (px[0] >= px[1]) SWAP(0, 1);
    if (px[2] >= px[3]) SWAP(2, 3);
    mode = 0;                                                      // -> D1/FA29
  } else if (px[2] < px[1]) mode = 1;                              // D1/FA0C BCC -> FA1D -> D1/FA68
  else { SWAP(1, 2); mode = 2; }                                   // D1/FA12 -> FA23 -> D1/FAE8
  #undef SWAP
  int s03 = battleFxSlope(px[2], px[0], (py[2] - py[0]) & 0xFF);   // D1/F91D: edge 0-2
  int s05 = battleFxSlope(px[3], px[2], (py[3] - py[2]) & 0xFF);   //           edge 2-3
  int s07 = battleFxSlope(px[1], px[0], (py[1] - py[0]) & 0xFF);   //           edge 0-1
  int s09 = battleFxSlope(px[3], px[1], (py[3] - py[1]) & 0xFF);   //           edge 1-3
  static const int16_t none = 0;
  (void)none;
  long port = (long)(CtRomByte(rom, 0x400000L, (long)(ROM_FX_WINPORT_TBL + (((s[BR_NMI_FRAME_COUNT] & 1) * 2 + (n & 1)) * 2)))
                   | (CtRomByte(rom, 0x400000L, (long)(ROM_FX_WINPORT_TBL + (((s[BR_NMI_FRAME_COUNT] & 1) * 2 + (n & 1)) * 2) + 1)) << 8)) + py[0] * 4;   // CD/38B6
  int cnt[3], sa[3], sb[3], X, Y;
  if (mode == 0) {
    cnt[0] = (py[2] - py[1]) & 0xFF; sa[0] = s03; sb[0] = s09; cnt[1] = cnt[2] = 0;   // D1/FA32-FA54
    X = px[0] << 8; Y = px[1] << 8;
  } else if (mode == 1) {
    cnt[0] = (py[1] - py[0]) & 0xFF; sa[0] = s03; sb[0] = s07;     // D1/FA6E-FA9A
    cnt[1] = (py[2] - py[1]) & 0xFF; sa[1] = s03; sb[1] = s09;     // D1/FAAA-FAB7
    cnt[2] = (py[3] - py[2]) & 0xFF; sa[2] = s05; sb[2] = s09;     // D1/FAC7-FAD4
    X = Y = px[0] << 8;
  } else {
    cnt[0] = (py[2] - py[0]) & 0xFF; sa[0] = s03; sb[0] = s07;     // D1/FAEE-FB1A
    cnt[1] = (py[1] - py[2]) & 0xFF; sa[1] = s05; sb[1] = s07;     // D1/FB2A-FB37
    cnt[2] = (py[3] - py[1]) & 0xFF; sa[2] = s05; sb[2] = s09;     // D1/FB47-FB54
    X = Y = px[0] << 8;
  }
  for (int sec = 0; sec < 3; sec++) {
    int c = 0;                                                     // the section's one CLC; the carry chains after it
    for (int l = 0; l < cnt[sec]; l++) {
      int v = X + sa[sec] + c; c = v >> 16; X = v & 0xFFFF;
      if (port >= 0 && port < 0x10000) s[port] = (uint8_t)(X >> 8);
      v = Y + sb[sec] + c; c = v >> 16; Y = v & 0xFFFF;
      if (port + 1 >= 0 && port + 1 < 0x10000) s[port + 1] = (uint8_t)(Y >> 8);
      port += 4;
    }
  }
  // The direct-page locals it leaves above the NMI's $00-$2A restore: CD/38B6 stores $45 := y0 * 4 and
  // $47 := ($7C & 1) * 2 (16-bit); the section counters then take them and count them down to 0. The flat top
  // (D1/FA38) uses $45 only, the other two modes (D1/FA74-FA84, FAF4-FB04) all three.
  s[0x45] = s[0x46] = 0;
  if (mode == 0) { s[0x47] = (uint8_t)((s[BR_NMI_FRAME_COUNT] & 1) * 2); s[0x48] = 0; }
  else s[0x47] = s[0x48] = s[0x49] = s[0x4A] = 0;
  btFxPolySides(s, n & 1, cx, cy, 4, 0);
}
// CD/2466-2493, the shared arms: `LDA $5D8E / TAY` (the half-width w), `$45 = $CD08 - 40`, `$47 = $45 + 80`, and with
// SEP #10 the four signed products of CD/3BFD / CD/3C00: c[0] = $49 = 3BFD($45) (+40: the cosine), c[1] = $4B = 3C00($45),
// c[2] = $45 = 3BFD($47), c[3] = $47 = 3C00($47). Ops D9 and AC reach it through CD/2466, op DA has its own copy
// (CD/193D-196A, the same instructions).
static void battleFxQuadArms(const uint8_t* rom, const uint8_t* s, int c[4]) {
  int w = s[BR_ASC_STORE + 0xE];
  int a45 = (s[BR_FX_SEGMENT_ANGLE] - 0x40) & 0xFF, a47 = (a45 + 0x80) & 0xFF;  // CD/246A-2475
  c[0] = battleFxTrig(rom, a45 + 0x40, w); c[1] = battleFxTrig(rom, a45, w);   // CD/2479-2485
  c[2] = battleFxTrig(rom, a47 + 0x40, w); c[3] = battleFxTrig(rom, a47, w);   // CD/2487-2493
}
// CD/2466-24EC: the quad of the segment at $5DA0+Y (bound points Y/2 and Y/2+1) at half-width $5D8E across the angle
// already in $CD08: corners into quad n's slots $CD0D+n.. (CD/249F-24E4, 8-bit adds), rasterized as window n by
// D1/F9AF (CD/24E9). Op D9 (CD/19BF `JMP CD/2466`) takes its angle from the same segment, op AC from pair 1.
static void battleFxQuadTail(CtBattleHost* h, int n, int Y) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  int c[4]; battleFxQuadArms(rom, s, c);
  int x1 = s[BR_ASC_BOUND_POINT + Y], y1 = s[BR_ASC_BOUND_POINT + 1 + Y], x2 = s[BR_ASC_BOUND_POINT + 2 + Y], y2 = s[BR_ASC_BOUND_POINT + 3 + Y];
  s[BR_FX_QUAD_X + n] = (uint8_t)(x1 + c[0]); s[BR_FX_QUAD_Y + n] = (uint8_t)(y1 + c[1]);   // CD/249F-24E4
  s[BR_FX_QUAD_X + 4 + n] = (uint8_t)(x1 + c[2]); s[BR_FX_QUAD_Y + 4 + n] = (uint8_t)(y1 + c[3]);
  s[BR_FX_QUAD_X + 8 + n] = (uint8_t)(x2 + c[0]); s[BR_FX_QUAD_Y + 8 + n] = (uint8_t)(y2 + c[1]);
  s[BR_FX_QUAD_X + 0xC + n] = (uint8_t)(x2 + c[2]); s[BR_FX_QUAD_Y + 0xC + n] = (uint8_t)(y2 + c[3]);
  battleFxRaster(h, n);                                            // CD/24E9 JSL D1/F9AF
}
// Program op D9 n k (CD/19B1): the segment $5DA0+4k -> $5DA2+4k, clamped to x 08..F8, y 08..D4 in place (CD/2433),
// its angle to $CD08 (CD/1B22), the four corners at half-width w = $5D8E across it (CD/2466), rasterized as window n.
void battleFxLine(CtBattleHost* h, int n, int k) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  int X = (k * 4) & 0xFF;
  for (int j = 0; j < 4; j++) {                                    // CD/2433: CD/1B42 (x) / CD/1B50 (y)
    int v = s[BR_ASC_BOUND_POINT + X + j], hi = (j & 1) ? 0xD4 : 0xF8;
    if (v < 0x08) v = 0x08; else if (v >= hi) v = hi;
    s[BR_ASC_BOUND_POINT + X + j] = (uint8_t)v;
  }
  int x1 = s[BR_ASC_BOUND_POINT + X], y1 = s[BR_ASC_BOUND_POINT + 1 + X], x2 = s[BR_ASC_BOUND_POINT + 2 + X], y2 = s[BR_ASC_BOUND_POINT + 3 + X];
  int th = battleFxAngle(rom, x1, y1, x2, y2);
  s[BR_FX_SEGMENT_ANGLE] = (uint8_t)th;                                         // CD/1B3D
  battleFxQuadTail(h, n, X);                                       // CD/19BF JMP CD/2466
}
void CtBattleFxLineMem(uint8_t* mem, int n, int k) {
  static CtBattleHost scratch;
  memset(&scratch, 0, sizeof scratch);
  scratch.mem = mem;
  battleFxLine(&scratch, n, k);
}
// Program op 88 00 (CD/29DA -> D1/FBD2[0] = D1/FCF4): the buffer being drawn is emptied, every line `FF 00` (W?L > W?R).
void battleFxWinClear(uint8_t* s) {
  long b = (s[BR_NMI_FRAME_COUNT] & 1) ? BR_FX_LINE_BUFFER_B : BR_FX_LINE_BUFFER_A;
  for (long x = 0; x < 0x380; x += 2) { s[b + x] = 0xFF; s[b + x + 1] = 0x00; }
  btFxSidesDrop(s, 0, 0); btFxSidesDrop(s, 1, 0);
}
// Program op B2 k (CD/20D3 -> CE/E000): window k's pair of the first 216 lines (8 x 27) carried from the buffer on
// screen into the one being drawn, so a frame that rasterizes only the other window keeps this one.
void battleFxWinCarry(uint8_t* s, int k) {
  battleFxGoOnCarried(k & 1);
  const int drawn = s[BR_NMI_FRAME_COUNT] & 1, w = k & 1;
  BtFxBelow* to = &gFxBelow[drawn][w]; const BtFxBelow* was = &gFxBelow[!drawn][w];
  const int from = was->n && was->from < BT_FX_CARRIED ? was->from : BT_FX_CARRIED;
  static const uint16_t segA[8] = { 0xC161, 0xC1CD, 0xC239, 0xC2A5, 0xC311, 0xC37D, 0xC3E9, 0xC455 };
  int odd = s[BR_NMI_FRAME_COUNT] & 1;
  for (int g = 0; g < 8; g++)
    for (int X = (k * 2) & 0xFF; X != (((k * 2) & 0xFF) + 0x6C); X += 4) {
      long a = segA[g] + X, b = a + 0x380;
      if (odd) { s[b] = s[a]; s[b + 1] = s[a + 1]; } else { s[a] = s[b]; s[a + 1] = s[b + 1]; }
    }
  for (int line = from; line < BT_FX_KEPT; line++)
    if (!btFxEdgesKept(s, !drawn, w, line, &to->row[line - from]))
      to->row[line - from] = btFxEdges(s, !drawn, w, line < BT_FX_LINES ? line : BT_FX_LINES - 1);
  to->from = from; to->n = BT_FX_KEPT - from; to->last = btFxEdges(s, drawn, w, from - 1);
  memcpy(gFxSide[drawn][w], gFxSide[!drawn][w], sizeof gFxSide[0][0]); gFxAbove[drawn][w] = gFxAbove[!drawn][w];
}
// ---- The shape window: program ops 8A (set), 89 (step), AB (centre on a bound point) and 8B (draw) ----
// Two shape records k = 0 / 1 (centre $CAA6+k / $CAA8+k, radius $CAA4+k, shape $CAD1+k); op 8B draws record k into
// window k&1's pair of the buffer not on screen. battle_fx_program_census.md, "The window-shape routines in detail".
// Op 8A b0 b1 b2 b3 (CD/2FED): X = b0 & 1, the shape b0 >> 4, then x, y and the radius; five bytes with the runner's INY.
void battleFxShapeSet(uint8_t* s, int b0, int b1, int b2, int b3) {
  int X = b0 & 1;                                                  // D2FED-2FF1
  s[BR_FX_SHAPE_KIND + X] = (uint8_t)(b0 >> 4);                              // D2FF2-2FF8: the shape
  s[BR_FX_SHAPE_CENTRE_X + X] = (uint8_t)b1;                                     // D2FFB-3000: x
  s[BR_FX_SHAPE_CENTRE_Y + X] = (uint8_t)b2;                                     // D3003-3006: y
  s[BR_FX_SHAPE_RADIUS + X] = (uint8_t)b3;                                     // D3009-300C: the radius
}
// Op 89 b0 b1 b2 b3 (CD/2FBC): X = the whole b0 (no mask), then three 8-bit adds: x += b1; y += b2, the wrapped sum
// capped at D3; radius += b3. Five bytes, as 8A.
void battleFxShapeStep(uint8_t* s, int b0, int b1, int b2, int b3) {
  int X = b0 & 0xFF;                                               // D2FBC-2FBE
  s[BR_FX_SHAPE_CENTRE_X + X] = (uint8_t)(s[BR_FX_SHAPE_CENTRE_X + X] + b1);                   // D2FC2-2FC8
  int y = (s[BR_FX_SHAPE_CENTRE_Y + X] + b2) & 0xFF;                             // D2FCC-2FD0
  if (y >= 0xD3) y = 0xD3;                                         // D2FD2-2FD6
  s[BR_FX_SHAPE_CENTRE_Y + X] = (uint8_t)y;                                      // D2FD8
  s[BR_FX_SHAPE_RADIUS + X] = (uint8_t)(s[BR_FX_SHAPE_RADIUS + X] + b3);                   // D2FDC-2FE2
}
// Op AB b (CD/24F3): `JSR CD/2436` clamps bound points 0 and 1 in place (x to 08..F8, y to 08..D4), then record 0's
// centre := point b & 7F (bit 7: record 1's). The operand is not consumed here: two bytes.
void battleFxShapeAt(uint8_t* s, int b) {
  for (int j = 0; j < 4; j++) {                                    // D2436-245F
    int v = s[BR_ASC_BOUND_POINT + j], hi = (j & 1) ? 0xD4 : 0xF8;
    if (v < 0x08) v = 0x08; else if (v >= hi) v = hi;
    s[BR_ASC_BOUND_POINT + j] = (uint8_t)v;
  }
  int y = (b << 1) & 0xFF;                                         // D24F6-24F9
  if (b & 0x80) { s[BR_FX_SHAPE_CENTRE_X + 1] = s[BR_ASC_BOUND_POINT + y]; s[BR_FX_SHAPE_CENTRE_Y + 1] = s[BR_ASC_BOUND_POINT + 1 + y]; }   // D250B-2514
  else          { s[BR_FX_SHAPE_CENTRE_X] = s[BR_ASC_BOUND_POINT + y]; s[BR_FX_SHAPE_CENTRE_Y] = s[BR_ASC_BOUND_POINT + 1 + y]; }   // D24FE-2507
}
// The two-byte stores of the shape code: `STA $xxxx,X` with M = 16 lands at DB:xxxx + X, 24-bit (a carry walks into
// bank $7F, s + 0x10000 in the port's flat image).
static void battleFxShapePut16(uint8_t* s, long a, int w) { s[a & 0x1FFFF] = (uint8_t)w; s[(a + 1) & 0x1FFFF] = (uint8_t)(w >> 8); }
static int battleFxShapeGet16(const uint8_t* s, long a) { return s[a & 0x1FFFF] | (s[(a + 1) & 0x1FFFF] << 8); }
// The shape op's row table (BR_FX_SHAPE_ROWS) before the cut to 0..FF, a left / right pair a row, and its row at a word's
// address as a line of a window: `x` = the line's offset in the buffer, the window's pair in it.
static int16_t s_fxShapeRow[256][2];
static void battleFxShapeSide(const uint8_t* s, long word, int x) {
  const int row = (int)((word - BR_FX_SHAPE_ROWS) >> 1) & 0xFF;
  btFxSideKeep(btFxDrawn(s), (x >> 1) & 1, x >> 2, (uint16_t)battleFxShapeGet16(s, word), s_fxShapeRow[row][0], s_fxShapeRow[row][1]);
}
// CD/3616, the placers' copy through the unrolled CE/E1C7..E7C7 block: word k of the table to line k of the window,
// k = d/2 - 1 .. 0. Returns 1 when the entry falls outside the block (d above 512, or "negative"): the ROM would run
// code that is not the copy, so it is reported as a stop and nothing is guessed.
static int battleFxShapeCopy(uint8_t* s, int y, int e, int x) {   // CD/3640 JSL CE/E7C8 -> CE/E7CC JMP ($004B)
  int d = (e - y) & 0xFFFF;                                        // D3616-361D `STY $45 / LDA $4B / SEC / SBC $45`
  if ((d & 1) || d > 512) return 1;
  long base = (s[BR_NMI_FRAME_COUNT] & 1) ? BR_FX_LINE_BUFFER_B : BR_FX_LINE_BUFFER_A;                     // D362D-3632 / D3636-3651
  long src = (0xB900 + y) & 0xFFFF, dst = (base + x) & 0xFFFF;     // `TYA / CLC / ADC #B900 / TAY`: 16-bit registers (the
                                                                   //   pairs' `$2k,Y` / `$4k,X` then carry into bank $7F)
  for (int k = d / 2 - 1; k >= 0; k--) {                           // CE/E7C7 - 6(k+1): `LDA $2k,Y / STA $4k,X`
    battleFxShapePut16(s, dst + 4 * k, battleFxShapeGet16(s, src + 2 * k));
    battleFxShapeSide(s, src + 2 * k, x + 4 * k);
  }
  return 0;
}
// The rows [row, end) of the shape's table the bottom trim leaves out, `lines` lines each, from line `line` on.
static void battleFxShapeBelow(const uint8_t* s, int w, int line, int row, int end, int lines) {
  BtFxBelow* t = &gFxBelow[s[BR_NMI_FRAME_COUNT] & 1][w];
  t->n = 0;
  if (line < 1 || line > BT_FX_LINES || row <= 0) return;
  t->from = line; t->last = (uint16_t)battleFxShapeGet16(s, BR_FX_SHAPE_ROWS + 2L * (row - 1));
  for (; row < end; row++)
    for (int i = 0; i < lines && line + t->n < BT_FX_KEPT; i++) {
      battleFxShapeSide(s, BR_FX_SHAPE_ROWS + 2L * row, 4 * (line + t->n) + 2 * w);
      t->row[t->n++] = (uint16_t)battleFxShapeGet16(s, BR_FX_SHAPE_ROWS + 2L * row);
    }
}
// The shape's rows the top trim leaves out, `lines` lines each: down from `row`, the one on line 0 (when `top`, the shape's
// first line, is 0), to `end`, and no edges past it.
static void battleFxShapeAbove(const uint8_t* s, int w, int top, int row, int end, int lines) {
  BtFxAbove* t = &gFxAbove[btFxDrawn(s)][w];
  if (end < 0) end = 0;                                            // (a radius past 7F: the table begins at row 0)
  t->on = top == 0 && row >= end && row < 256;
  if (!t->on) return;
  t->first = (uint16_t)battleFxShapeGet16(s, BR_FX_SHAPE_ROWS + 2L * row);
  for (int k = 0; k < CT_FIGHT_PAST; k++) {
    const int r = row - 1 - k / lines;
    t->row[k][0] = r >= end ? s_fxShapeRow[r][0] : 1; t->row[k][1] = r >= end ? s_fxShapeRow[r][1] : 0;
  }
}
// Op 8B k (CD/2FB7 `LDA [$40] / JMP CD/3189`): `STA $CAAA`, CD/31AA's half-chords (nothing drawn when `$CAA4,k & 7F` is
// 0), then one of six shapes through CD:319E, each a table builder and a placer. Returns 1 when the ROM would leave
// the six (a shape number above 5, or a placer's copy entered outside its block): a stop.
int battleFxShapeDraw(CtBattleHost* h, int k) {
  uint8_t* s = h->mem;
  s[BR_FX_SHAPE_DRAWN] = (uint8_t)k;                                          // D3189
  // CD/31AA (X 8-bit): the midpoint circle of radius r = $CAA4,k & 7F over one octant, in 8 bits.
  int r = s[BR_FX_SHAPE_RADIUS + k] & 0x7F;                                    // D31AA-31B3
  if (!r) return 0;                                                // D31B5 CLC / RTS -> D318F BCC -> D319D RTS
  int a49 = r, x = r, a51 = 0, y = 0, a = 0xFF, a47;
  for (;;) {
    a47 = a;                                                       // D31C1
    if (x < a51) break;                                            // D31C3-31C6
    s[BR_FX_SHAPE_HALF_CHORD + y] = (uint8_t)x; y = (y + 1) & 0xFF;                // D31C8-31CB
    a = ((((a51 << 1) & 0xFF) ^ 0xFF) + a49) & 0xFF; a49 = a;      // D31CC-31D4
    a51 = (a51 + 1) & 0xFF;                                        // D31D6
    if (a < a47) continue;                                         // D31D8-31DA
    x = (x - 1) & 0xFF;                                            // D31DC
    a = (((x << 1) & 0xFF) + a49) & 0xFF; a49 = a;                 // D31DD-31E2
  }
  int n = y;                                                       // D31E6 STY $47: the rows of the octant
  long wm = 0xBA00;                                                // D31E8-31F6: WMADD := $7E:BA00 (the $2180 stream)
  int shape = s[BR_FX_SHAPE_KIND + k] & 0x7F;                                // D3191-319A: `ASL A` (8-bit) drops bit 7 before the
  if (shape > 5) return 1;                                         //   16-bit TAX; 6..7F index code bytes past the table
  // The table builders (X 8-bit): rows [cx - h, cx + h] (floored at 0, capped at FF) at $B900+X / $B901+X with X from FE
  // down by two (the upper half) and, on the rows that go through `STA $2180`, streamed from $BA00 up (the lower half).
  // CD/31FE (shapes 0 3): every row both ways; CD/3273 (1 2): the odd rows skip the stream; 3337 (4 5): h doubled.
  int cx = s[BR_FX_SHAPE_CENTRE_X + k], xi = 0xFE, a4F = 0xFF;
  int wide = (shape == 4 || shape == 5), alt = (shape == 1 || shape == 2);
  #define SHAPE_ROW(hw) do {                                                                     \
      int l_ = cx - (hw), r_ = (hw) + cx, both_ = 1;                                              \
      if (alt) { a4F = (a4F + 1) & 0xFF; both_ = !(a4F & 1); }     /* D3288-328E / D32ED-32F3 */  \
      for (int half_ = 0; half_ <= both_; half_++) {               /* (the row in each half) */   \
        int16_t* side_ = s_fxShapeRow[(half_ ? (wm - BR_FX_SHAPE_ROWS) >> 1 : xi >> 1) & 0xFF];   \
        side_[0] = (int16_t)l_; side_[1] = (int16_t)r_; }                                         \
      if (l_ < 0) l_ = 0;                                                                         \
      if (r_ > 0xFF) r_ = 0xFF;                                                                   \
      s[BR_FX_SHAPE_ROWS + xi] = (uint8_t)l_; if (both_) { s[wm & 0x1FFFF] = (uint8_t)l_; wm++; }          \
      s[BR_FX_SHAPE_ROWS + 1 + xi] = (uint8_t)r_; if (both_) { s[wm & 0x1FFFF] = (uint8_t)r_; wm++; }          \
      xi = (xi - 2) & 0xFF;                                                                       \
    } while (0)
  y = 0;
  do {                                                             // D320F-3235 / D3288-32D8 / D3348-3372
    int hw = s[BR_FX_SHAPE_HALF_CHORD + y]; if (wide) hw = (hw << 1) & 0xFF;
    SHAPE_ROW(hw);
    y = (y + 1) & 0xFF;
  } while (y != n);
  s[BR_FX_SHAPE_HALF_CHORD + y] = 0;                                               // D3237 / D32DA / D3374 `TDC / STA $B800,Y`
  y = (y - 1) & 0xFF;
  int h47 = (s[BR_FX_SHAPE_HALF_CHORD + y] - 1) & 0xFF;                            // D323B-3240 / D32DE-32E3 / D3378-337D
  do {                                                             // D3242-326E / D32E5-3332 / D337F-33B0
    if (s[BR_FX_SHAPE_HALF_CHORD + y] != s[BR_FX_SHAPE_HALF_CHORD + y - 1]) {
      int hw = wide ? ((h47 << 1) & 0xFF) : h47;
      SHAPE_ROW(hw);
    }
    h47 = (h47 - 1) & 0xFF; y = (y - 1) & 0xFF;
  } while (y != 0);
  #undef SHAPE_ROW
  // The placers (`REP #10`, then M = 16): the table's rows around its centre $BA00 into the window lines from the shape's
  // top, clipped at line 0 and at line DE. r and cy are the whole bytes $CAA4,k / $CAA8,k (bit 7 of the radius stays).
  int R = s[BR_FX_SHAPE_RADIUS + k], cy = s[BR_FX_SHAPE_CENTRE_Y + k];
  int w2 = (k & 1) * 2;                                            // `LDA $CAAA / AND #0001 / ASL A`: window k&1's pair
  long buf = (s[BR_NMI_FRAME_COUNT] & 1) ? BR_FX_LINE_BUFFER_B : BR_FX_LINE_BUFFER_A;
  unsigned a49u, a4Bu, a4Fu, a45u, A;
  if (shape == 0 || shape == 4) {                                  // CD/35A5: the whole circle, rows 80-r .. 80+r
    a49u = (0x80 - R) & 0xFFFF; a4Bu = (0x80 + R) & 0xFFFF;        // D35B7-35C5
    a4Fu = (cy - R) & 0xFFFF;                                      // D35C7-35CC
    if (a4Fu & 0x8000) { a49u = (a49u + ((0u - a4Fu) & 0xFFFF)) & 0xFFFF; a4Fu = 0; }   // D35CE-35DD
    a45u = (R << 1) & 0xFFFF;                                      // D35DF ASL $45
    A = (a45u + a4Fu) & 0xFFFF;                                    // D35E1-35E4
    if (A >= 0xDE) { a45u = A - 0xDE; a4Bu = (a4Bu - a45u) & 0xFFFF; }   // D35E6-35F6
    int Y = (a49u << 1) & 0xFFFF; a4Bu = (a4Bu << 1) & 0xFFFF;     // D35F8-35FC
    int X = ((a4Fu << 2) + w2) & 0xFFFF;                           // D35FE-360E
    battleFxShapeBelow(s, k & 1, (int)a4Fu + (int)(a4Bu >> 1) - (int)a49u, (int)(a4Bu >> 1), 0x80 + R, 1);
    battleFxShapeAbove(s, k & 1, (int)a4Fu, (int)a49u, 0x80 - R, 1);
    return battleFxShapeCopy(s, Y, a4Bu, X);                       // D360F JSR CD/3616 (always: d = 0 is the RTS)
  }
  if (shape == 1 || shape == 2) {                                  // CD/352D / CD/347D: the lower half at half height,
    a49u = (0x80 - R) & 0xFFFF; a4Bu = ((R >> 1) + 0x80) & 0xFFFF; //   rows 80-r .. 80+r/2   (D353F-354E / D348F-349E)
    a4Fu = (cy - R) & 0xFFFF;                                      // D3550-3555 / D34A0-34A5
    if (a4Fu & 0x8000) { a49u = (a49u + ((0u - a4Fu) & 0xFFFF)) & 0xFFFF; a4Fu = 0; }   // D3557-3566 / D34A7-34B6
    A = ((R >> 1) + R + a4Fu) & 0xFFFF;                            // D3568-356F / D34B8-34BF
    if (A >= 0xDE) { a45u = A - 0xDE; a4Bu = (a4Bu - a45u) & 0xFFFF; }   // D3571-3581 / D34C1-34D1
    int Y = (a49u << 1) & 0xFFFF; a4Bu = (a4Bu << 1) & 0xFFFF;     // D3583-3587 / D34D3-34D7
    int X = ((a4Fu << 2) + w2) & 0xFFFF;                           // D3589-3599 / D34D9-34E9
    battleFxShapeBelow(s, k & 1, (int)a4Fu + (int)(a4Bu >> 1) - (int)a49u, (int)(a4Bu >> 1), 0x80 + (R >> 1), 1);
    battleFxShapeAbove(s, k & 1, shape == 1 ? (int)a4Fu : -1, (int)a49u, 0x80 - R, 1);   // (2: the row of its middle, all the way up)
    if (Y != (int)a4Bu && battleFxShapeCopy(s, Y, a4Bu, X)) return 1;   // D359A-359E / D34EA-34EE `CPY $4B / BEQ`
    if (shape == 1) return 0;                                      // D35A1 RTS
    // CD/34F1 (shape 2): lines 0 .. cy-1 take the equator row, the word at $BA00. A do-while to X = cy*4 + w2 (with
    // cy = 0 the 16-bit X goes all the way round, as the ROM's does).
    int end = ((cy << 2) + w2) & 0xFFFF, X2 = w2, w = battleFxShapeGet16(s, BR_FX_SHAPE_ROWS + 2 * 0x80);   // D34F1-3502, D350B / D351B
    do { battleFxShapePut16(s, buf + X2, w); battleFxShapeSide(s, BR_FX_SHAPE_ROWS + 0x100, X2); X2 = (X2 + 4) & 0xFFFF; } while (X2 != end);   // D350E-3517 / D351E-3527
    return 0;
  }
  // CD/33D9 (shapes 3 5): every table row onto two lines, rows 80-r .. 80+r from line cy - 2r.
  a49u = (0x80 - R) & 0xFFFF; a4Bu = (0x80 + R) & 0xFFFF;          // D33EB-33F9
  a45u = (R << 1) & 0xFFFF;                                        // D33FB ASL $45
  a4Fu = (cy - a45u) & 0xFFFF;                                     // D33FD-3402
  if (a4Fu & 0x8000) { a49u = (a49u + (((0u - a4Fu) & 0xFFFF) >> 1)) & 0xFFFF; a4Fu = 0; }   // D3404-3414 (`LSR A`)
  A = (a45u + cy) & 0xFFFF;                                        // D3416-3419
  if (A >= 0xDE) { a45u = (A - 0xDE) >> 1; a4Bu = (a4Bu - a45u) & 0xFFFF; }   // D341B-342D (`LSR $45`)
  int Y = (a49u << 1) & 0xFFFF; a4Bu = (a4Bu << 1) & 0xFFFF;       // D342F-3433
  int X = ((a4Fu << 2) + w2) & 0xFFFF;                             // D3435-3445
  battleFxShapeBelow(s, k & 1, (int)a4Fu + 2 * ((int)(a4Bu >> 1) - (int)a49u), (int)(a4Bu >> 1), 0x80 + R, 2);
  battleFxShapeAbove(s, k & 1, (int)a4Fu, (int)a49u, 0x80 - R, 2);
  do {                                                             // D344D-3460 / D3464-3477 (a do-while: Y = $4B at the
                                                                   //   start runs the 16-bit Y all the way round, as the ROM)
    int w = battleFxShapeGet16(s, BR_FX_SHAPE_ROWS + (long)Y);
    battleFxShapePut16(s, buf + X, w); battleFxShapePut16(s, buf + 4 + X, w);
    battleFxShapeSide(s, BR_FX_SHAPE_ROWS + (long)Y, X); battleFxShapeSide(s, BR_FX_SHAPE_ROWS + (long)Y, X + 4);
    Y = (Y + 2) & 0xFFFF; X = (X + 8) & 0xFFFF;
  } while (Y != (int)a4Bu);
  return 0;
}
// ct --sweepfxshape: the four ops on a bare image (they read nothing of the host but `mem`).
int CtBattleFxShapeOpMem(uint8_t* mem, int op, const uint8_t* b, int* adv) {
  static CtBattleHost scratch;
  memset(&scratch, 0, sizeof scratch);
  scratch.mem = mem;
  if (adv) *adv = 0;
  switch (op) {
    case FXOP_SHAPE_SET: battleFxShapeSet(mem, b[0], b[1], b[2], b[3]); if (adv) *adv = 3; return 0;
    case FXOP_SHAPE_STEP: battleFxShapeStep(mem, b[0], b[1], b[2], b[3]); if (adv) *adv = 3; return 0;
    case FXOP_SHAPE_AT_POINT: battleFxShapeAt(mem, b[0]); return 0;
    case FXOP_SHAPE_DRAW: return battleFxShapeDraw(&scratch, b[0]);
  }
  return 1;
}

// DE b (CD/1918 `LDA [$40] / STA $CD29`): the effect's freeze byte. The frame service copies it every frame right after
// the runner (CD/09B2 `LDA $CD29 / STA $A028`), and $A028 gates the combatants' OAM compose (CF/E764), the pose
// engine's publish (C1/4269) and CD/098E's OAM clear (JSL CE/F066). Lightning 2 (program 02) brackets its bolts with
// DE 01 / DE 00.
uint32_t battleFxOpDE(CtBattleHost* h, const uint8_t* rom, uint32_t p) {
  h->mem[BR_FX_FREEZE_REQ] = FXPB(0);
  return p;
}
// B7 b (CD/1F4D `LDA [$40] / STA $CA16`): the quadrant of the next block request's upload. CD/0607
// (battleFxTilemapUpload) sends the 16x16 block to CD:05FF[$CA16*2] = VRAM 7C00 / 7C10 / 7E00 / 7E10 and zeroes $CA16.
uint32_t battleFxOpB7(CtBattleHost* h, const uint8_t* rom, uint32_t p) {
  h->mem[BR_FX_BLOCK_UPLOAD_QUADRANT] = FXPB(0);
  return p;
}
// 8F b0 b1 b2 (CD/253B): the line wave. Amplitude b1, rate mask b0 & 1F, phase $CC90 stepped by b2; one record per
// line group at $0A00,Y (64 with b2 bit 7, $CA92 := 3; else 32, $CA92 := 2 -- CD/06B4's variant). CD/2630-2648: the
// layers from b0 into $CC95 / $CC93 / $CC91. `$40 += 2`. battle_fx_program_census.md, source notes.
uint32_t battleFxOp8F(CtBattleHost* h, const uint8_t* rom, uint32_t p) {
  uint8_t* s = h->mem;
  int b0 = FXPB(0), amp = FXPB(1), b2 = FXPB(2), mask = b0 & 0x1F;
  int big = (b2 & 0x80) != 0;
  if (!(s[BR_NMI_FRAME_COUNT] & mask)) s[BR_FX_LINE_WAVE_PHASE] = (uint8_t)(s[BR_FX_LINE_WAVE_PHASE] + (big ? (b2 & 0x7F) : b2));
  int x = s[BR_FX_LINE_WAVE_PHASE];
  for (int y = 0; y < (big ? 0x100 : 0x80); y += 4) {
    int v = (CtRomByte(rom, 0x400000L, (long)(ROM_FX_TRIG_TBL) + (long)(x)) * amp) >> 8;                                  // $4217
    if (x & 0x80) v = (-v) & 0xFF;                                 // CD/2580 / CD/25F2 `EOR #FF / INC A`
    s[BR_FX_LINE_WAVE + y] = (uint8_t)v; s[BR_FX_LINE_WAVE + 1 + y] = (v & 0x80) ? 0xFF : 0x00;
    x = (x + (big ? 4 : 8)) & 0xFF;                                // CD/25AF-25B3 / CD/2622-2626
  }
  s[BR_SCROLL_REFILL_MODE] = big ? 3 : 2;                                         // CD/25BA / CD/262B
  for (int k = 0; k < 6; k++) s[BR_FX_LINE_WAVE_LAYER + k] = 0;                   // CD/2630-263A
  s[BR_FX_LINE_WAVE_LAYER + 4] = (uint8_t)((b0 >> 7) & 1); s[BR_FX_LINE_WAVE_LAYER + 2] = (uint8_t)((b0 >> 6) & 1); s[BR_FX_LINE_WAVE_LAYER] = (uint8_t)((b0 >> 5) & 1);
  if ((s[BR_ARENA_KIND] & 0x7F) == 1) { s[BR_FX_LINE_WAVE_LAYER] = 0; s[BR_FX_LINE_WAVE_LAYER + 1] = 0; }   // CD/2651-265C
  return p + 2;                                                    // CD/264B-264F
}
// Angle 0, the line level: over it the ROM writes the right edges alone (CE/E89B), and the left ones are still those of the
// buffer's last shape -- a leftover wedge the game shows for a frame. The sides keep that shape's left edges with them.
static void btFxHalfPlaneLevel(const uint8_t* s, int buf, int w) {
  for (int line = 0; line < BT_FX_KEPT; line++) {
    BtFxSide* const e = &gFxSide[buf][w][line];
    const uint16_t now = line < BT_FX_LINES / 2 ? btFxEdges(s, buf, w, line) : 0;
    e->on = e->on && line < BT_FX_LINES / 2 && (uint8_t)e->edges == (uint8_t)now;
    e->edges = now; e->right = INT16_MAX;
  }
  BtFxAbove* const above = &gFxAbove[buf][w]; const uint16_t top = btFxEdges(s, buf, w, 0);
  above->on = above->on && (uint8_t)above->first == (uint8_t)top; above->first = top;
  for (int k = 0; k < CT_FIGHT_PAST; k++) above->row[k][1] = INT16_MAX;
}
// The half-plane's line past the view: the ROM draws it from the view's rim to the centre and turns that half about the centre
// for the other, so here it goes on both ways through ($4F,$51) with the segment's slope; also above the buffer's first line and
// under its last.
static void battleFxHalfPlaneSides(const uint8_t* s, int w, int x4f, int y51) {
  const int buf = btFxDrawn(s), dy = s[BR_FX_LINE_SEGMENT + 7], leftOf = s[BR_FX_LINE_ANGLE] & 0x80;
  const int dx = s[BR_FX_LINE_SEGMENT + 4] & 0x80 ? -s[BR_FX_LINE_SEGMENT + 6] : s[BR_FX_LINE_SEGMENT + 6];
  if (!dy && !s[BR_FX_LINE_ANGLE]) { btFxHalfPlaneLevel(s, buf, w); return; }
  btFxSidesForget(s, w);
  if (!dy) return;                                                 // (level: whole lines in or out, the sides as the view)
  BtFxBelow* t = &gFxBelow[buf][w];
  t->from = BT_FX_LINES; t->n = BT_FX_KEPT - BT_FX_LINES; t->last = btFxEdges(s, buf, w, BT_FX_LINES - 1);
  BtFxAbove* above = &gFxAbove[buf][w];
  above->on = 1; above->first = btFxEdges(s, buf, w, 0);
  for (int line = -CT_FIGHT_PAST; line < BT_FX_KEPT; line++) {
    int at = x4f + (line - y51) * dx / dy; at = at < -0x4000 ? -0x4000 : at > 0x4000 ? 0x4000 : at;   // (nearly level: far off)
    const int left = leftOf ? INT16_MIN : at, right = leftOf ? at : INT16_MAX;
    if (line < 0) { above->row[-1 - line][0] = (int16_t)left; above->row[-1 - line][1] = (int16_t)right; continue; }
    if (line >= BT_FX_LINES) t->row[line - BT_FX_LINES] = btFxCut(left, right);
    btFxSideKeep(buf, w, line, line < BT_FX_LINES ? btFxEdges(s, buf, w, line) : t->row[line - BT_FX_LINES], left, right);
  }
}
// CE/EA7E, JSL'd by op 97 with A = b2 & 7F and the segment's top point in $4F/$51: window w's half-plane, the side of
// the segment ($CA9B,$CA9C)-($CA9D,$CA9E) the angle $CAA3 faces, into the buffer being drawn. `a & 2` picks W2.
// Step by step: battle_fx_program_census.md, "The half-plane (op 97, CD/30BE -> CE/EA7E)".
static void battleFxHalfPlane(uint8_t* s, int a, int x4f, int y51) {
  long base = (s[BR_NMI_FRAME_COUNT] & 1) ? BR_FX_LINE_BUFFER_B : BR_FX_LINE_BUFFER_A;
  #define HP(o, v) do { long a_ = base + (long)(o); if (a_ >= 0 && a_ < 0x10000) s[a_] = (uint8_t)(v); } while (0)
  #define HR(o) (((base + (long)(o)) >= 0 && (base + (long)(o)) < 0x10000) ? s[base + (long)(o)] : 0)
  int ang = s[BR_FX_LINE_ANGLE], v45 = a & 0xFF, sel = a & 2;
  if (!(ang & 0x80)) { for (int l = 0; l < 224; l++) HP(l * 4 + (sel ? 3 : 1), 0xFF); }        // CE/E89B / E8D4 / E992 / E9CB
  else { for (int l = 0; l < 224; l++) HP(l * 4 + (sel ? 2 : 0), 0x00); v45 = (v45 + 1) & 0xFF; }   // E913 / E94D / EA0A / EA44
  int v47 = (y51 * 4 + v45) & 0xFFFF, Y;                           // CE/EA8D-EA96
  if ((ang & 0x80) && v45 != v47) {                                // CE/EAA4-EAAD / EC89-EC92
    Y = v45;
    if (x4f == 0xFF) { int X = 0x37C + v45; do { HP(Y, 0xFF); HP(X - 1, 0xFF); X -= 4; Y = (Y + 4) & 0xFFFF; } while (Y != v47); }
    else if (x4f == 0) { do { HP(Y - 1, 0xFF); HP(Y, 0x00); Y = (Y + 4) & 0xFFFF; } while (Y != v47); }   // 16-bit `00FF`
    else { do { HP(Y, x4f); Y = (Y + 4) & 0xFFFF; } while (Y != v47); }
  }
  Y = v47;                                                         // CE/EAF9
  int dx = s[BR_FX_LINE_SEGMENT + 6], dy = s[BR_FX_LINE_SEGMENT + 7], X = dy;                      // EAFB-EB09: X = dy until EB0F
  if (dy) {
    int e = dx, n = dy, neg = (s[BR_FX_LINE_SEGMENT + 4] & 0x80) != 0;
    X = x4f;                                                       // CE/EB0F
    do {
      int A = e;
      while (A >= dy) { A -= dy; X = (X + (neg ? -1 : 1)) & 0xFFFF; }   // EB19-EB20 / EB36-EB3D
      e = (A + dx) & 0xFF;                                         // EB22 / EB3F ADC $47 (carry clear)
      HP(Y, X); Y = (Y + 4) & 0xFFFF;                              // EB26-EB2D TXA / STA $C161,Y
    } while (--n > 0);                                             // EB2E DEC $4B / BNE
  }
  if (ang & 0x80) {                                                // CE/EBD5 / EC6E
    for (int xo = 0, yo = 0x37C; xo != 0x1C0; xo += 4, yo -= 4) HP(yo + 1 + sel, HR(xo + 1 + sel) ^ 0xFF);
  } else if (ang == 0) {                                           // CE/EB5E / EBF7
    for (int yo = 0; yo != 0x1C0; yo += 4) { HP(0x1C0 + sel + yo, 0xFF); HP(0x1C1 + sel + yo, 0x00); }
  } else {
    int lim = 0x380 + sel;                                         // CE/EB75 `CPY #0380` / EC0E `CPY #0382`
    if (Y != lim) {
      int A = X & 0xFF;
      if (A == 0xFF) { do { HP(Y, 0xFF); HP(Y + 1, 0x00); Y = (Y + 4) & 0xFFFF; } while (Y < lim); }
      else if (A == 0) { do { HP(Y, 0x00); HP(1 + sel + X, 0x00); X = (X + 4) & 0xFFFF; Y = (Y + 4) & 0xFFFF; } while (Y < lim); }
      else { do { HP(Y, A); Y = (Y + 4) & 0xFFFF; } while (Y < lim); }
    }
    for (int xo = 0x37C, yo = 0; yo != 0x1C0; xo -= 4, yo += 4) HP(yo + sel, HR(xo + sel) ^ 0xFF);   // CE/EBBA / EC53
  }
  #undef HR
  #undef HP
  battleFxHalfPlaneSides(s, sel >> 1, x4f, y51);
}
// 97 b0 b1 b2 (CD/30BE): the rotating half-plane. X = the slot, +1 with b2 bit 1. b2 bit 7: the angle `$CA77,X := b0`
// and nothing else. Else the angle += b1 into $CA77,X and $CAA3; the segment is CE:F28E[angle] -> the screen's centre
// (80, 70), top point first; CD/3134 stores the deltas and JSL CE/EA7E fills the half-plane. Either arm ends
// `LDY $40 / INY / INY / STY $40`.
#define ROM_FX_VEC_TBL         0x0EF28Eu   /* CE:F28E[angle*2]: the rim point (x, y) of CD/30EF */
uint32_t battleFxOp97(CtBattleHost* h, const uint8_t* rom, int X, uint32_t p) {
  uint8_t* s = h->mem;
  int b0 = FXPB(0), b1 = FXPB(1), b2 = FXPB(2);
  int x = X + ((b2 & 0x02) ? 1 : 0);                               // CD/30C2-30CB
  if (b2 & 0x80) { s[BR_FX_PROG_LINE_ANGLE + x] = (uint8_t)b0; return p + 2; }    // CD/30D8-30DD -> 312D
  int ang = (s[BR_FX_PROG_LINE_ANGLE + x] + b1) & 0xFF;                           // CD/30D3 / 30DF-30E3
  s[BR_FX_PROG_LINE_ANGLE + x] = (uint8_t)ang; s[BR_FX_LINE_ANGLE] = (uint8_t)ang;          // CD/30E5-30E8
  s[BR_FX_LINE_SEGMENT] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_VEC_TBL + ang * 2)); s[BR_FX_LINE_SEGMENT + 1] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_VEC_TBL + ang * 2 + 1));   // CD/30EB-30F3
  s[BR_FX_LINE_SEGMENT + 2] = 0x80; s[BR_FX_LINE_SEGMENT + 3] = 0x70;                              // CD/30F6-30F9
  if (s[BR_FX_LINE_SEGMENT + 3] < s[BR_FX_LINE_SEGMENT + 1]) {                                     // CD/30FF-3105 `CMP / BCS`
    uint8_t t0 = s[BR_FX_LINE_SEGMENT], t1 = s[BR_FX_LINE_SEGMENT + 1];
    s[BR_FX_LINE_SEGMENT] = s[BR_FX_LINE_SEGMENT + 2]; s[BR_FX_LINE_SEGMENT + 1] = s[BR_FX_LINE_SEGMENT + 3]; s[BR_FX_LINE_SEGMENT + 2] = t0; s[BR_FX_LINE_SEGMENT + 3] = t1;
  }
  s[BR_FX_LINE_SEGMENT + 4] = s[BR_FX_LINE_SEGMENT + 5] = s[BR_FX_LINE_SEGMENT + 6] = s[BR_FX_LINE_SEGMENT + 7] = 0;               // CD/3134-3139
  if (s[BR_FX_LINE_SEGMENT] > s[BR_FX_LINE_SEGMENT + 2])      { s[BR_FX_LINE_SEGMENT + 4] = 0xFF; s[BR_FX_LINE_SEGMENT + 6] = (uint8_t)(s[BR_FX_LINE_SEGMENT] - s[BR_FX_LINE_SEGMENT + 2]); }   // CD/3146-3150
  else if (s[BR_FX_LINE_SEGMENT] < s[BR_FX_LINE_SEGMENT + 2]) { s[BR_FX_LINE_SEGMENT + 4] = 0x01; s[BR_FX_LINE_SEGMENT + 6] = (uint8_t)(s[BR_FX_LINE_SEGMENT + 2] - s[BR_FX_LINE_SEGMENT]); }   // CD/3155-315F
  if (s[BR_FX_LINE_SEGMENT + 1] > s[BR_FX_LINE_SEGMENT + 3])      { s[BR_FX_LINE_SEGMENT + 5] = 0xFF; s[BR_FX_LINE_SEGMENT + 7] = (uint8_t)(s[BR_FX_LINE_SEGMENT + 1] - s[BR_FX_LINE_SEGMENT + 3]); }   // CD/316C-3176
  else if (s[BR_FX_LINE_SEGMENT + 1] < s[BR_FX_LINE_SEGMENT + 3]) { s[BR_FX_LINE_SEGMENT + 5] = 0x01; s[BR_FX_LINE_SEGMENT + 7] = (uint8_t)(s[BR_FX_LINE_SEGMENT + 3] - s[BR_FX_LINE_SEGMENT + 1]); }   // CD/317B-3185
  battleFxHalfPlane(s, b2 & 0x7F, s[BR_FX_LINE_SEGMENT], s[BR_FX_LINE_SEGMENT + 1]);           // CD/3118-3129
  return p + 2;                                                    // CD/312D-3131
}
// C9 (CD/1B78, no operand: `REP #20 / DEC $40`): `INC $A101`, EOR #08 on the eleven combatants' OBJ palette bytes
// $993C..$9946 and on the bracket's $9F46: palette n <-> n^4, so the combatants swap between the colour-math half (OBJ
// palettes 4-7) and the other one. All three are WRAM (BT_OBJPAL); $9F46 and $A101 are read by the bracket's
// attribute (battleBracketOam) and CF/E5AA's grey (battlePulseFrame).
uint32_t battleFxOpC9(CtBattleHost* h, uint32_t p) {
  uint8_t* s = h->mem;
  s[BR_OBJ_PALETTE_FLIPPED]++;                                                     // CD/1B78
  for (int k = 0; k < 11; k++) BT_OBJPAL(h, k) ^= 0x08;               // CD/1B7B-1B89
  s[BR_OAM_PALETTE_BITS] ^= 0x08;                                               // CD/1B8B-1B90
  return p - 1;                                                    // CD/1B93-1B97
}
// E1 (CD/1B9A `JSL D1/E70A`, no operand; D1/E776 `DEC $40`): `STZ $A101`; with `$2A21` bit 1, `$0575 ^= 40` (objslot
// record 2's destination); then both pages swap OBJ palettes 1-3 with 5-7 word by word ($2120-217F <-> $21A0-21FF,
// $2320-237F <-> $23A0-23FF), so after C9 the combatants' colours follow them to their new rows.
uint32_t battleFxOpE1(CtBattleHost* h, uint32_t p) {
  uint8_t* s = h->mem;
  s[BR_OBJ_PALETTE_FLIPPED] = 0;                                                   // D1/E70A
  if (s[BR_BATTLE_FLAGS_3] & 0x02) s[BR_OBJSLOT_REC + 0x55] ^= 0x40;                         // D1/E70D-E719
  for (int page = 0x2100; page <= 0x2300; page += 0x200)
    for (int k = 0x20; k < 0x80; k++) { uint8_t t = s[page + k]; s[page + k] = s[page + 0x80 + k]; s[page + 0x80 + k] = t; }
  return p - 1;                                                    // D1/E776
}

// ---- Program ops 85 86 A1 A3 A4 AC BD C3 D2 DA E0 (battleFxOpsQuadTri) ----
// Each takes its operand bytes `b` and moves *pp as the handler moves $40; ct --sweepfxquad grades them.
// CD/1B1F with X = 4 (ops AC and DA): `JSR CD/2436` clamps bound points 0 and 1 in place (x 08..F8, y 08..D4), then
// CD/1B22: the angle CE/E7CF of pair 1 ($5DA4,$5DA5 -> $5DA6,$5DA7), unclamped, into $CD08.
static void battleFxAnglePair1(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  for (int j = 0; j < 4; j++) {                                    // CD/2436-245F
    int v = s[BR_ASC_BOUND_POINT + j], hi = (j & 1) ? 0xD4 : 0xF8;
    if (v < 0x08) v = 0x08; else if (v >= hi) v = hi;
    s[BR_ASC_BOUND_POINT + j] = (uint8_t)v;
  }
  s[BR_FX_SEGMENT_ANGLE] = (uint8_t)battleFxAngle(rom, s[BR_ASC_BOUND_POINT + 4], s[BR_ASC_BOUND_POINT + 5], s[BR_ASC_BOUND_POINT + 6], s[BR_ASC_BOUND_POINT + 7]);   // CD/1B22-1B3D
}
// CD/38E5: an edge's 8.8 x-step through the divider (battleFxSlope), and the flag it returns in A: 0 on the add path,
// `LDA #01` (CD/3921) on the negated one.
static int battleFxTriSlope(int xend, int xstart, int dy, int* neg) {
  *neg = (xend & 0xFF) < (xstart & 0xFF);
  return battleFxSlope(xend & 0xFF, xstart & 0xFF, dy & 0xFF);
}
// A polygon's corners are bytes, and the ROM keeps its points inside the screen (CD/1B42: x 08..F8): a shape that leaves the
// view stands on one of its edges with an upright side there. Past it (a mod) the two edges that meet that side go on: a beam
// widens as it does in the view, a level trail stays level. The same above the screen's first line for a side lying on it, and
// for the band over a `wedge` (corners 0-1 its level side, 2 the point), whose slope goes on where the ROM fills straight up.
// `x`, `y`: the corners, in the order 0-1, 1-3, 3-2, 2-0 (n = 4) or any (n = 3).
enum { BT_FX_POLY_NEAR = 0x08, BT_FX_POLY_FAR = 0xF8 };
static int btFxPolyNext(int n, int i, int j) {      // the corner beside i that is not j
  static const uint8_t beside[4][2] = { { 1, 2 }, { 0, 3 }, { 0, 3 }, { 1, 2 } };
  return n == 3 ? 3 - i - j : beside[i][0] == j ? beside[i][1] : beside[i][0];
}
static int btFxFar(double v) { return v < -0x4000 ? -0x4000 : v > 0x4000 ? 0x4000 : (int)floor(v + 0.5); }
static void btFxPolySides(const uint8_t* s, int w, const int* x, const int* y, int n, int wedge) {
  const int buf = btFxDrawn(s);
  btFxSidesForget(s, w);
  static int16_t row[CT_FIGHT_PAST + BT_FX_KEPT][2]; static uint8_t has[CT_FIGHT_PAST + BT_FX_KEPT];   // (from line -CT_FIGHT_PAST)
  int any = 0, reach = 0;
  memset(has, 0, sizeof has);
  #define ROWS for (int at = 0, line = -CT_FIGHT_PAST; line < BT_FX_KEPT; at++, line++)
  #define VIEW(l) ((l) < BT_FX_LINES ? btFxEdges(s, buf, w, (l) < 0 ? 0 : (l)) : BT_FX_NO_EDGES)
  int flat = 1;                                                    // (all corners in one column: a line of the ROM's fill, no shape)
  for (int k = 1; k < n; k++) flat &= x[k] == x[0];
  if (flat) ROWS if (line >= 0 && line < BT_FX_LINES && VIEW(line) != BT_FX_NO_EDGES) { row[at][0] = 1; row[at][1] = 0; has[at] = 1; any = 1; }
  if (wedge && y[0] == y[1] && y[2] > y[0]) {
    const int k = x[0] == x[2] ? 1 : 0, out = x[k];                // (the slope's end; the other corner stands over the point)
    if (x[!k] == x[2] && (out <= BT_FX_POLY_NEAR || out >= BT_FX_POLY_FAR))
      ROWS if (line < y[0]) {
        const int e = btFxFar(out + (double)(line - y[0]) * (x[2] - out) / (y[2] - y[0])), left = out < x[2];
        row[at][0] = (int16_t)(left ? e : x[2]); row[at][1] = (int16_t)(left ? x[2] : e); has[at] = 1; any = 1; reach |= out != 0 && out != 255;
      }
  }
  for (int i = 0; i < n && !flat; i++)
    for (int j = 0; j < n; j++) {
      if (i == j || (n == 4 && i + j == 3)) continue;              // (a diagonal)
      const int a = btFxPolyNext(n, i, j), b = btFxPolyNext(n, j, i);
      if (x[i] == x[j] && y[i] < y[j] && (x[i] <= BT_FX_POLY_NEAR || x[i] >= BT_FX_POLY_FAR)) {
        const int out = x[i], dir = out <= BT_FX_POLY_NEAR ? -1 : 1;
        if ((x[a] - out) * dir >= 0 || (x[b] - out) * dir >= 0) continue;
        // (d columns out: from y[i] + up * d to y[j] + down * d)
        const double up = (double)(y[a] - y[i]) / (x[a] - out) * dir, down = (double)(y[b] - y[j]) / (x[b] - out) * dir;
        ROWS {
          double d0 = 0, d1 = 1e6;
          if (up < 0) d0 = fmax(d0, (line - y[i]) / up); else if (line < y[i]) continue; else if (up > 0) d1 = fmin(d1, (line - y[i]) / up);
          if (down > 0) d0 = fmax(d0, (line - y[j]) / down); else if (line >= y[j]) continue; else if (down < 0) d1 = fmin(d1, (line - y[j]) / down);
          if (d0 > d1) continue;
          const uint16_t v = VIEW(line); const int in = d0 <= 0, near = btFxFar(out + dir * d0), far_ = btFxFar(out + dir * d1);
          if (!has[at]) { row[at][0] = (int16_t)(in ? v & 0xFF : near); row[at][1] = (int16_t)(in ? v >> 8 : near); }
          row[at][dir > 0] = (int16_t)far_; has[at] = 1; any = 1; reach |= out != 0 && out != 255;
        }
      }
      if (y[i] == y[j] && !y[i] && x[i] < x[j] && y[a] > 0 && y[b] > 0)
        ROWS if (line < 0) {
          row[at][0] = (int16_t)btFxFar(x[i] + (double)line * (x[a] - x[i]) / y[a]); row[at][1] = (int16_t)btFxFar(x[j] + (double)line * (x[b] - x[j]) / y[b]);
          has[at] = 1; any = 1;
        }
    }
  if (!any) return;
  BtFxAbove* const above = &gFxAbove[buf][w]; BtFxBelow* const below = &gFxBelow[buf][w];
  above->on = 1; above->first = btFxEdges(s, buf, w, 0);
  below->from = BT_FX_LINES; below->n = BT_FX_KEPT - BT_FX_LINES; below->last = btFxEdges(s, buf, w, BT_FX_LINES - 1);
  ROWS {
    const int left = has[at] ? row[at][0] : 1, right = has[at] ? row[at][1] : 0;   // (none)
    if (line < 0) { above->row[-1 - line][0] = (int16_t)left; above->row[-1 - line][1] = (int16_t)right; continue; }
    if (line >= BT_FX_LINES) below->row[line - BT_FX_LINES] = btFxCut(left, right);
    if (!has[at]) continue;
    btFxSideKeep(buf, w, line, line < BT_FX_LINES ? btFxEdges(s, buf, w, line) : below->row[line - BT_FX_LINES], left, right);
    gFxSide[buf][w][line].reach = (uint8_t)reach;
  }
  #undef VIEW
  #undef ROWS
}
// CD/3685 (JSR from CD/367C): fill the window pair `$CC64 & 1` of the buffer being drawn with the triangle v = $12..$17
// (x0 y0 x1 y1 x2 y2). `wedge` = CD/3952 (op B8's fill). battle_fx_program_census.md, "The triangle fill".
void battleFxTriRasterV(CtBattleHost* h, uint8_t v[6], int wedge) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  #define TSW(i, j) do { uint8_t t0_ = v[2 * (i)], t1_ = v[2 * (i) + 1]; v[2 * (i)] = v[2 * (j)]; v[2 * (i) + 1] = v[2 * (j) + 1]; \
                         v[2 * (j)] = t0_; v[2 * (j) + 1] = t1_; } while (0)
  if (wedge) {                                                     // CD/3952-3969
    if (v[1] < v[3]) { v[5] = v[1]; v[4] = v[2]; }                 //   y0 < y1: $17 := y0, $16 := x1
    else             { v[5] = v[3]; v[4] = v[0]; }                 //   else:    $17 := y1, $16 := x0
  }
  const int cx[3] = { v[0], v[2], v[4] }, cy[3] = { v[1], v[3], v[5] };
  if (v[1] >= v[3]) TSW(0, 1);                                     // CD/3685-3691
  if (v[3] >= v[5]) TSW(1, 2);                                     // CD/3693-369F
  if (v[1] >= v[3]) TSW(0, 1);                                     // CD/36A1-36AD
  int n0, n1, sa[2], sb[2], X, Y, g0, g1;
  if (v[1] == v[3]) {                                              // CD/36AF: flat top
    if (v[0] >= v[2]) TSW(0, 1);                                   // CD/36B5-36C1
    int s03 = battleFxTriSlope(v[4], v[0], v[5] - v[1], &g0);      // CD/3777-3789
    int s05 = battleFxTriSlope(v[4], v[2], v[5] - v[3], &g1);      // CD/378B-379D
    n0 = (v[5] - v[1]) & 0xFF; n1 = 0;                             // $0F = y0, $11 = $10 = y2
    sa[0] = s03; sb[0] = s05; sa[1] = sb[1] = 0;
    X = v[0] << 8; Y = v[2] << 8;                                  // CD/37A9-37B8
  } else {
    if (v[2] >= v[4]) TSW(1, 2);                                   // CD/36C6-36D2
    if (v[3] == v[5]) {                                            // CD/36D4 -> CD/37BF: flat bottom
      int s03 = battleFxTriSlope(v[2], v[0], v[3] - v[1], &g0);    // CD/37BF-37D1
      int s05 = battleFxTriSlope(v[4], v[0], v[5] - v[1], &g1);    // CD/37D3-37E5
      n0 = (v[5] - v[1]) & 0xFF; n1 = 0;                           // $0F = y0, $10 = $11 = y2
      sa[0] = s03; sb[0] = s05; sa[1] = sb[1] = 0;
    } else {                                                       // CD/36DD
      int s03 = battleFxTriSlope(v[2], v[0], v[3] - v[1], &g0);    // CD/36DD-36F5 ($00 = the flag, $03)
      int s05 = battleFxTriSlope(v[4], v[0], v[5] - v[1], &g1);    // CD/36F7-3709 ($05)
      if (g1 == g0 && s03 >= s05) {                                // CD/370B-3713 `CMP $00 / BNE`, `CPY $05 / BCC`
        TSW(1, 2); int t = s03; s03 = s05; s05 = t;                // CD/3715-3723
      }
      if (wedge || v[5] >= v[3]) {                                 // CD/3725 `SBC $15 / BCC` not taken (CD/3A0A: no BCC)
        int s07 = battleFxTriSlope(v[4], v[2], v[5] - v[3], &g1);  // CD/372C-3739
        n0 = (v[3] - v[1]) & 0xFF; n1 = (v[5] - v[3]) & 0xFF;      // $11 = y1, $10 = y2 -> CD/37FE
        sa[0] = s03; sb[0] = s05; sa[1] = s07; sb[1] = s05;
      } else {                                                     // CD/3750
        int s07 = battleFxTriSlope(v[2], v[4], v[3] - v[5], &g1);  // CD/3750-3760
        n0 = (v[5] - v[1]) & 0xFF; n1 = (v[3] - v[5]) & 0xFF;      // $11 = y2, $10 = y1 -> CD/3854
        sa[0] = s03; sb[0] = s05; sa[1] = s03; sb[1] = s07;
      }
    }
    X = Y = v[0] << 8;                                             // CD/3743-3749 / 376A-3770 / 37F1-37F7
  }
  #undef TSW
  int sel = ((s[BR_NMI_FRAME_COUNT] & 1) * 2 + (s[BR_FX_WINDOW_PAIR] & 1)) * 2;             // CD/38BD-38D0 (CD/3B15-3B28)
  long port = (long)(CtRomByte(rom, 0x400000L, (long)(ROM_FX_WINPORT_TBL + sel)) | (CtRomByte(rom, 0x400000L, (long)(ROM_FX_WINPORT_TBL + sel + 1)) << 8));   // CD/38D1 (CD/3B29)
  // CD/38B6 works in the direct page above the NMI's saved $00-$2A, so these outlive the op: `STA $45` = the top line
  // * 4 (B = 0) and `LDA $7C / AND #0001 / ASL / STA $47`.
  s[0x47] = (uint8_t)((s[BR_NMI_FRAME_COUNT] & 1) * 2); s[0x48] = 0;             // CD/38C3 (CD/3B1B) STA $47, 16-bit
  if (!wedge) {
    s[0x45] = (uint8_t)(v[1] * 4); s[0x46] = (uint8_t)((v[1] * 4) >> 8);   // CD/38B9-38BB `ASL / ASL / STA $45`
    port += v[1] * 4;                                              // CD/38D5 ADC $45
  } else {
    s[0x45] = v[1];                                                // CD/3B11 STA $45 (8-bit)
    if (v[1]) {                                                    // CD/3B39 `LDA $45 / BEQ`
      s[0x47] = (uint8_t)X; s[0x48] = (uint8_t)(X >> 8); s[0x49] = (uint8_t)Y; s[0x4A] = (uint8_t)(Y >> 8);   // CD/3B3D-3B3F
      for (int l = 0; l < v[1]; l++, port += 4) {                  // CD/3B49-3B57
        if (port >= 0 && port < 0x10000) s[port] = (uint8_t)(X >> 8);
        if (port + 1 >= 0 && port + 1 < 0x10000) s[port + 1] = (uint8_t)(Y >> 8);
      }
      s[0x45] = 0;                                                 // DEC $45 down to 0
    }
  }
  int cnt[2] = { n0, n1 };
  for (int sec = 0; sec < 2; sec++) {
    int c = 0;                                                     // REP #21
    for (int l = 0; l < cnt[sec]; l++) {
      int t = X + sa[sec] + c; c = t >> 16; X = t & 0xFFFF;
      if (port >= 0 && port < 0x10000) s[port] = (uint8_t)(X >> 8);
      t = Y + sb[sec] + c; c = t >> 16; Y = t & 0xFFFF;
      if (port + 1 >= 0 && port + 1 < 0x10000) s[port + 1] = (uint8_t)(Y >> 8);
      port += 4;
    }
  }
  if (!wedge) btFxPolySides(s, s[BR_FX_WINDOW_PAIR] & 1, cx, cy, 3, 0);
  else {                                                           // (the level side first: v[4], v[5] made corner 2 level with 0 or 1)
    const int p = cy[0] == cy[2] ? 0 : 1, q = !p;
    btFxPolySides(s, s[BR_FX_WINDOW_PAIR] & 1, (const int[3]){ cx[p], cx[2], cx[q] }, (const int[3]){ cy[p], cy[2], cy[q] }, 3, 1);
  }
}
void battleFxTriRaster(CtBattleHost* h, uint8_t v[6]) { battleFxTriRasterV(h, v, 0); }   // CD/3685
// CD/3DC3: A = angle a, $45 = scale angle r, $47 = radius z -- `$49 = CE:F48E[r]`, then `CE:F48E[a] LSR` times z (the
// $4217 byte) times $49 (the $4217 byte again), negated (`EOR #FF / INC A`, CD/3DF6) when a >= 80 (`TYX / BPL`).
static int battleFxProj(const uint8_t* rom, int a, int r, int z) {
  int m = ((CtRomByte(rom, 0x400000L, (long)(ROM_FX_TRIG_TBL + (a & 0xFF))) >> 1) * (z & 0xFF)) >> 8;
  int v = (m * CtRomByte(rom, 0x400000L, (long)(ROM_FX_TRIG_TBL + (r & 0xFF)))) >> 8;
  return ((a & 0x80) ? -v : v) & 0xFF;
}
// CD/28D2 (X = the object, 0/1 -- its bytes interleave): the three vertices of object X's triangle, in the ROM's order --
//   y_i = proj($CAE4/6/8 + 40, $CAE2, $CADA/C/E) + $CAD6 -> $CAEC / $CAF0 / $CAF4
//   x_i = proj($CAE4/6/8,      $CAE0, $CADA/C/E) + $CAD4 -> $CAEA / $CAEE / $CAF2        (all ,X; 8-bit adds)
static void battleFxProject(const uint8_t* rom, uint8_t* s, int X) {
  static const int yo[3] = { 0xCAEC, 0xCAF0, 0xCAF4 }, xo[3] = { 0xCAEA, 0xCAEE, 0xCAF2 };
  for (int i = 0; i < 3; i++)                                      // CD/28D2-2913
    s[yo[i] + X] = (uint8_t)(battleFxProj(rom, s[BR_FX3D_VERTEX_ANGLE + 2 * i + X] + 0x40, s[BR_FX3D_SCALE_ANGLE_Y + X], s[BR_FX3D_RADIUS + 2 * i + X]) + s[BR_FX3D_Y + X]);
  for (int i = 0; i < 3; i++)                                      // CD/2916-294E
    s[xo[i] + X] = (uint8_t)(battleFxProj(rom, s[BR_FX3D_VERTEX_ANGLE + 2 * i + X], s[BR_FX3D_SCALE_ANGLE_X + X], s[BR_FX3D_RADIUS + 2 * i + X]) + s[BR_FX3D_X + X]);
}
int battleFxOpsQuadTri(CtBattleHost* h, int X, int op, const uint8_t* b, int* pp) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  int p = *pp;
  switch (op) {
    case FXOP_BLOCK_LOOP_START:                                    // CD/2EC8: op 83's loop head, and `STZ $CA3A,X` --
      s[BR_FX_PROG_LOOP_COUNT + X] = (uint8_t)(b[0] + 1);                         //   the block offset the positive ops add (CD/1675)
      s[BR_FX_PROG_LOOP_HEAD + X] = (uint8_t)p; s[BR_FX_PROG_LOOP_HEAD + 1 + X] = (uint8_t)(p >> 8);   // CD/2ED0-2ED4: the count byte's address
      s[BR_FX_PROG_BLOCK_OFFSET + X] = 0;                                           // CD/2EDA
      return 0;
    case FXOP_BLOCK_LOOP_END:                                      // CD/2EDE: op 84's tail, and the offset --
      if (--s[BR_FX_PROG_LOOP_COUNT + X]) {                                       //   `DEC $CA74,X / BEQ`
        *pp = s[BR_FX_PROG_LOOP_HEAD + X] | (s[BR_FX_PROG_LOOP_HEAD + 1 + X] << 8);                //   CD/2EE5-2EE8 back to the count byte
        s[BR_FX_PROG_BLOCK_OFFSET + X]++;                                           //   CD/2EEA INC $CA3A,X: the next pass's blocks +1
      } else {
        s[BR_FX_PROG_BLOCK_OFFSET + X] = 0;                                         //   CD/2EEE STZ $CA3A,X
        *pp = p - 1;                                               //   CD/2EF1-2EF4 DEY: no operand
      }
      return 0;
    case FXOP_INC_STORE_0F: s[BR_ASC_STORE + 0xF]++; *pp = p - 1; return 0;    // CD/1D4D INC $5D8F; CD/1D50 DEY (no operand)
    case FXOP_KEEP_SPRITES: s[BR_FX_OAM_CLEAR_OFF] = b[0]; return 0;            // CD/190D -- CD/0989 skips CE/F066 (the OAM clear) while set
    case FXOP_SHAPE_KIND: s[BR_FX_SHAPE_KIND + (b[0] & 1)] = (uint8_t)(b[0] >> 4); return 0;  // CD/1E36: op 8B's shape for object b&1
    case FXOP_PALETTE_FROM_STORE:                                  // CD/1AB2 `LDA $5D8A / STA $CA95 / STA $CA96 / JMP CD/1004`
      s[BR_FX_PALETTE_ID] = s[BR_FX_PALETTE_ID + 1] = s[BR_ASC_STORE + 0xA];
      battleFxPalReload(h);
      return 0;
    case FXOP_OBJECT_VERTICES: {                                   // CD/26E0 (X = b0, 16-bit): the three vertex angles and
      int o = b[0];                                                //   the three radii set; `$40 += 6`
      s[BR_FX3D_VERTEX_ANGLE + o] = b[1]; s[BR_FX3D_VERTEX_ANGLE + 2 + o] = b[2]; s[BR_FX3D_VERTEX_ANGLE + 4 + o] = b[3];
      s[BR_FX3D_RADIUS + o] = b[4]; s[BR_FX3D_RADIUS + 2 + o] = b[5]; s[BR_FX3D_RADIUS + 4 + o] = b[6];
      *pp = p + 6;
      return 0; }
    case FXOP_OBJECT_STEP: {                                       // CD/2717 (SEP #10, X = b0): object X stepped, 8-bit
      int o = b[0];                                                //   `CLC / ADC [$40],Y` each
      if (!rom) return 1;
      s[BR_FX3D_X + o] += b[1]; s[BR_FX3D_Y + o] += b[2];                // Y = 1, 2
      s[BR_FX3D_RADIUS + o] += b[3]; s[BR_FX3D_RADIUS + 2 + o] += b[3]; s[BR_FX3D_RADIUS + 4 + o] += b[3];   // Y = 3: the three radii
      s[BR_FX3D_SCALE_ANGLE_X + o] += b[4]; s[BR_FX3D_SCALE_ANGLE_Y + o] += b[5];                // Y = 4, 5: the two scale angles
      s[BR_FX3D_VERTEX_ANGLE + o] += b[6]; s[BR_FX3D_VERTEX_ANGLE + 2 + o] += b[6]; s[BR_FX3D_VERTEX_ANGLE + 4 + o] += b[6];   // Y = 6: the three vertex angles
      battleFxProject(rom, s, o);                                  // CD/277D JSR CD/28D2
      *pp = p + 6;                                                 // CD/2780-2788
      return 0; }
    case FXOP_TRIANGLE_FILL: {                                     // CD/2952 -> CD/3657 `TAX / STA $CC64`: object b's
      int o = b[0];                                                //   triangle ($CAEA,X ..$CAF4,X) filled as window b
      s[BR_FX_WINDOW_PAIR] = b[0];
      uint8_t v[6] = { s[BR_FX3D_TRI_X + o], s[BR_FX3D_TRI_Y + o], s[BR_FX3D_TRI_X + 4 + o], s[BR_FX3D_TRI_Y + 4 + o], s[BR_FX3D_TRI_X + 8 + o], s[BR_FX3D_TRI_Y + 8 + o] };
      battleFxTriRaster(h, v);                                     // CD/367C
      return 0; }
    case FXOP_BEAM_ROTATED:                                        // CD/2460: pair 0 clamped, the angle of pair 1, then
      battleFxAnglePair1(h);                                       //   CD/2466 on the segment of pair b1 into window b0
      battleFxQuadTail(h, b[0], (b[1] * 4) & 0xFF);                //   (CD/2495-249E: Y = b1*4, X = b0); `$40 += 1`
      *pp = p + 1;
      return 0;
    case FXOP_CONE: {                                              // CD/1937: the same head (LDX #0004 / JSR CD/1B1F) and
      if (!rom) return 1;                                          //   arms (CD/193D-196A); then a triangle -- base across
      battleFxAnglePair1(h);                                       //   point 2k+1 at +/-w, apex point 2k (CD/1976-199E) --
      int c[4]; battleFxQuadArms(rom, s, c);                       //   into window 0 always (`STZ $CC64`, CD/19A2: b0 goes
      int y = (b[1] * 4) & 0xFF;                                   //   to X at CD/1975 and is never read again)
      uint8_t v[6] = { (uint8_t)(s[BR_ASC_BOUND_POINT + 2 + y] + c[0]), (uint8_t)(s[BR_ASC_BOUND_POINT + 3 + y] + c[1]),
                       (uint8_t)(s[BR_ASC_BOUND_POINT + 2 + y] + c[2]), (uint8_t)(s[BR_ASC_BOUND_POINT + 3 + y] + c[3]), s[BR_ASC_BOUND_POINT + y], s[BR_ASC_BOUND_POINT + 1 + y] };
      s[BR_FX_WINDOW_PAIR] = 0;                                               // CD/19A2 (and STZ $0020: DP, the NMI restores it)
      battleFxTriRaster(h, v);                                     // CD/19A8 JSR CD/367C
      *pp = p + 1;                                                 // CD/19AB-19AE
      return 0; }
  }
  return 1;
}
