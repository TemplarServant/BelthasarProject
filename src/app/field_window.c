// The field's windows (field_window.h): the iris window -- window 1 on BG1/BG2 and on BG3, from HDMA channel 5's table --
// the colour window, window 1 as the colour math's, and the text box's HDMA rows (channels 4 and 6).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "scene.h"
#include "ct_vm.h"
#include "field_vm.h"
#include "audio.h"
#include "field_host.h"
#include "host_text.h"   // g_tallBoxOn
#include "field_window.h"
#include "field_ram.h"
#include "menu_ram.h"
#include "bank7f_ram.h"
#include "world_ram.h"
#include "game_frame.h"

// ---- The iris window: window 1 on BG1/BG2, from the ROM's own table (disasm/notes/field_iris_window.md) ----
// C0/21E1's entries 1/2 (ct_vm.c ctIrisFrame) rebuild the circle through C3/0077 into the buffer $0356/$0358 names, and
// HDMA channel 5 (`E4 <buf> F0 <buf+200> 00`: 212 lines, then held) hands row y entry y; the displayed window is the
// table written in the same frame. It masks BG1 and BG2 where W12SEL ($0BD9) gives them window 1 and TMW ($7F:1522)
// masks them on the main screen, while HDMA channel 5 runs ($0128 bit 5). The iris's set is $22 / $17; a different one
// is reported once and not drawn.
// The layers it takes off the main screen there (BL1 1 / BL2 2): TMW's bits 0 / 1. C0/21E1's entry 0C (C0/264F, `FF
// 9E`; ctEntry0CFrame) hands window 1 to both (W12SEL 22) and masks BG1 alone (TMW 11): BG2 stands inside the circle.
// For such a set the sprites' passes read the map without the masked layer there (.map, .mapOff, .mapPart).
// (.bgMask)
// ...and inside it the layer each pixel is with BG1 and BG2 gone -- BG3, or 0 for the backdrop -- for the colour math
// (fieldColWindowApply: the backdrop is in the math only with CGADSUB bit 5). disasm/notes/field_iris_window.md.
uint8_t g_bgWinLay[FIELD_WMAX * CAMH]; int g_bgWinLayOn;
// Window 1's edges as HDMA channel 5 hands them out: the channel's table in the set FD/C2C1 built this frame (`$0153`
// bit 0 clear = set A, $7F:1133; set = set B, $7F:13EB). DMAP 41, indirect: `<count> <addr16>` entries, a count above
// $80 one word (WH0, WH1) a line, else one word held, 00 the end. Screen row y takes the table's line y.
// disasm/notes/field_hdma_tables.md. g_fillBoxOn / g_fillBoxDy: the bottom lines drawn (a mod; fillBoxBegin below).
// (The bottom lines drawn, a mod: a text box's lines take one word for all its 2n lines -- mode 1's / mode 2's `2n $1534`,
//  set B's $1536 (field_hdma_tables.md) -- the box's own window, which takes BG1 and BG2 off the whole line under the box.
//  A lowered box (fillBoxBegin) leaves the top of its band to the picture, so with the mod on those lines take the
//  picture's window there: the line's own word of the buffer the table's first run hands out (`E4 $17C8 | 9D $1890 |
//  .. $18CA`), as every line of mode 0's table does. The picture's rows (`sub` = 1) take it on the whole run: the lines
//  the lowered box covers again are hidden under it. The box's own rows (`sub` = 0) keep the box's window: it draws at
//  its ROM lines before fillBoxEnd lowers it, and with the picture's window the colour window's prevent mode (CGWSEL
//  0x12, prev=1) would take its gradient away (textbox.md, "Host drawing notes").)
void fieldCh5Rows(const uint8_t* w128, int16_t* L, int16_t* R, int sub) {
  const uint8_t* b7f = w128 + 0x10000;
  const int setB = (w128[FR_HDMA_BUILD_FLAGS] & 0x01) != 0;
  unsigned t = setB ? 0x13EB : 0x1133, line = 0, l = 0, r = 0, buf = 0;
  const unsigned boxW = setB ? 0x1536 : 0x1534;
  for (int guard = 0; guard < 64 && line < 256; guard++) {
    unsigned n = b7f[t & 0xFFFF];
    if (!n) break;
    unsigned a = (unsigned)(b7f[(t + 1) & 0xFFFF] | (b7f[(t + 2) & 0xFFFF] << 8));
    if (!guard) buf = a;
    t += 3;
    unsigned cnt = n == 0x80 ? 128 : (n & 0x7F), rep = n > 0x80;
    for (unsigned k = 0; k < cnt && line < 256; k++, line++) {
      if (rep || k == 0) { unsigned q = a + (rep ? 2 * k : 0); l = b7f[q & 0xFFFF]; r = b7f[(q + 1) & 0xFFFF]; }
      if (sub && (g_fillBoxOn || g_tallBoxOn) && a == boxW && buf && buf != boxW && line < 212) {   // (the mod: the picture's window, not the box's)
        unsigned q = buf + 2 * line; L[line] = b7f[q & 0xFFFF]; R[line] = b7f[(q + 1) & 0xFFFF]; continue; }
      L[line] = (int16_t)l; R[line] = (int16_t)r;
    }
  }
  for (; line < 256; line++) { L[line] = (int16_t)l; R[line] = (int16_t)r; }
}
// ...and with the picture's origin held at a room's bottom (`hold` lines, the same mod: view.fillHold in the compose) the map and
// the objects are that many lines lower than the SNES's, so the window rows the ROM placed on the screen move down with
// them -- the iris stood above the gate it opens round. The lines above take the table's first.
void fillWinRowsHold(int16_t* L, int16_t* R, int hold) {
  if (hold <= 0 || hold >= CAMH) return;
  memmove(L + hold, L, (size_t)(256 - hold) * sizeof *L);
  memmove(R + hold, R, (size_t)(256 - hold) * sizeof *R);
  for (int y = 1; y < hold; y++) { L[y] = L[0]; R[y] = R[0]; }
}
// ---- The same rows from what they are (frame.h CtFrameCircle, field_iris_window.md sec. 12; CtFrameQuad, field_quad_window.md) ----
// The buffer's line that window 1's channel hands row y, or -1 on the text box's lines. Past the last line
// handed out that one stays.
static int win1Line(const CtFrameWin1Table* t, int y) {
  if (t->boxLines && y >= t->boxTop && y < t->boxTop + t->boxLines) return -1;
  return y >= t->lines ? t->lines - 1 : y;
}
// The lines C3/0077 leaves as they were: all those outside a `bare` circle, and line 0 under a circle whose top is line 1
// (C3/01B0 `CMP #0001 / BMI / BEQ` skips the fill above it). What they hold is an earlier circle's, not this one's.
int ctFrameCircleKeeps(const CtFrameCircle* c, const CtFrameWin1Table* t, int y) {
  const int line = win1Line(t, y);
  if (line < 0) return 0;
  if (!c->bare) return line == 0 && c->r && c->cy - c->r == 1;
  return line < c->cy - c->r || line > c->cy + (c->half ? c->r >> 1 : c->r);
}
// Every line of window 1 from the intent and nothing else; a kept line (above) is given as an empty window.
void ctFrameCircleRows(const CtFrameCircle* c, const CtFrameWin1Table* t, int16_t* L, int16_t* R) {
  static uint8_t w[2 << 16];
  const uint8_t* b = w + 0x117C8;
  w[WR_CIRCLE_X] = (uint8_t)c->cx; w[WR_CIRCLE_Y] = (uint8_t)c->cy; w[WR_CIRCLE_RADIUS] = (uint8_t)c->r;
  w[WR_CIRCLE_LINES_PTR] = 0xC8; w[WR_CIRCLE_LINES_PTR + 1] = 0x17; w[WR_CIRCLE_LINES_PTR + 2] = 0x7F;
  CtIrisCircleImage(w, (uint8_t)((c->half ? 0x01 : 0x00) | (c->bare ? 0x80 : 0x00)));
  for (int y = 0; y < 256; y++) {
    const int q = win1Line(t, y);
    if (q < 0) { L[y] = (int16_t)t->boxL; R[y] = (int16_t)t->boxR; }
    else if (ctFrameCircleKeeps(c, t, y)) { L[y] = 1; R[y] = 0; }
    else { L[y] = b[2 * q]; R[y] = b[2 * q + 1]; }
  }
}
// The same of a quad. `kept`: bit 0 the row's left byte, bit 1 its right one, is one C3/0EFA does not write for these corners:
// it comes out as it was, whatever that is -- found by making the lines twice, over 00 and over FF.
void ctFrameQuadRows(const CtFrameQuad* q, const CtFrameWin1Table* t, int16_t* L, int16_t* R, uint8_t* kept) {
  static uint8_t w[2][2 << 16];
  for (int k = 0; k < 2; k++) {
    memset(w[k], 0, 0x400); memset(w[k] + 0x11700, k ? 0xFF : 0x00, 0x400);
    for (int i = 0; i < 4; i++) { w[k][FV_QUAD_CORNERS + 2 * i] = (uint8_t)q->x[i]; w[k][FV_QUAD_CORNERS + 2 * i + 1] = (uint8_t)q->y[i]; }
    w[k][FV_QUAD_FOOT] = (uint8_t)q->foot; w[k][FV_QUAD_FOOT + 1] = (uint8_t)(q->foot >> 8);
    w[k][FV_QUAD_LINES_PTR] = 0xC8; w[k][FV_QUAD_LINES_PTR + 1] = 0x17; w[k][FV_QUAD_LINES_PTR + 2] = 0x7F;
    CtPolyQuadImage(w[k]);
  }
  for (int y = 0; y < 256; y++) {
    const int n = win1Line(t, y);
    kept[y] = 0;
    if (n < 0) { L[y] = (int16_t)t->boxL; R[y] = (int16_t)t->boxR; continue; }
    const uint8_t* a = w[0] + 0x117C8 + 2 * n, *b = w[1] + 0x117C8 + 2 * n;
    L[y] = a[0]; R[y] = a[1]; kept[y] = (uint8_t)((a[0] != b[0]) | (a[1] != b[1]) << 1);
  }
}
// CT_CIRCLECHECK=1 / CT_QUADCHECK=1: the rows the picture is drawn from against the intent's, every line of every frame window
// 1's channel runs.
static long ckFrames[4], ckBad, ckKept, ckKeptOther, ckNone, ckTold;
static long ckQuad[4], ckQuadBad, ckQuadKept, ckQuadNone, ckQuadTold;
static void circleTotals(void) {
  printf("circlecheck: %ld frames (%ld half, %ld bare, %ld under a box), %ld lines differ; %ld lines kept, %ld not empty; %ld frames of other lines\n",
         ckFrames[0], ckFrames[1], ckFrames[2], ckFrames[3], ckBad, ckKept, ckKeptOther, ckNone);
  fflush(stdout);
}
static void quadTotals(void) {
  printf("quadcheck: %ld frames (%ld flat, %ld shown, %ld under a box), %ld lines differ; %ld edges kept; %ld frames of other lines\n",
         ckQuad[0], ckQuad[1], ckQuad[2], ckQuad[3], ckQuadBad, ckQuadKept, ckQuadNone);
  fflush(stdout);
}
static void circleCheck(const uint8_t* w128) {
  static int on = -1;
  if (on < 0) { on = getenv("CT_CIRCLECHECK") != NULL; if (on) atexit(circleTotals); }
  if (!on || !(w128[FR_HDMAEN_SHADOW] & 0x20)) return;
  const CtFrameCircle* c = &g_frame.windows.circle; const CtFrameWin1Table* t = &g_frame.windows.win1;
  if (!c->on) { ckNone++; return; }
  int16_t L[256], R[256], l[256], r[256];
  fieldCh5Rows(w128, L, R, 0);
  ctFrameCircleRows(c, t, l, r);
  ckFrames[0]++; ckFrames[1] += c->half; ckFrames[2] += c->bare; ckFrames[3] += t->boxLines != 0;
  for (int y = 0; y < 256; y++) {
    if (ctFrameCircleKeeps(c, t, y)) { ckKept++; ckKeptOther += L[y] <= R[y]; continue; }
    if (L[y] == l[y] && R[y] == r[y]) continue;
    ckBad++;
    if (ckTold++ < 12) printf("circlecheck: $0139=%02X (%02X,%02X) r %02X half %d bare %d box %d+%d line %d: rows %d..%d intent %d..%d\n",
                              w128[FR_WINDOW_FX_STATE], c->cx, c->cy, c->r, c->half, c->bare, t->boxTop, t->boxLines, y, L[y], R[y], l[y], r[y]);
  }
}
static void quadCheck(const uint8_t* w128) {
  static int on = -1;
  if (on < 0) { on = getenv("CT_QUADCHECK") != NULL; if (on) atexit(quadTotals); }
  if (!on || !(w128[FR_HDMAEN_SHADOW] & 0x20)) return;
  const CtFrameQuad* q = &g_frame.windows.quad; const CtFrameWin1Table* t = &g_frame.windows.win1;
  if (!q->on) { ckQuadNone++; return; }
  int16_t L[256], R[256], l[256], r[256]; uint8_t kept[256]; int shown = 0;
  fieldCh5Rows(w128, L, R, 0);
  ctFrameQuadRows(q, t, l, r, kept);
  for (int y = 0; y < 256; y++) {
    shown |= L[y] <= R[y] && win1Line(t, y) >= 0;
    ckQuadKept += (kept[y] & 1) + (kept[y] >> 1);
    if (((kept[y] & 1) || L[y] == l[y]) && ((kept[y] & 2) || R[y] == r[y])) continue;
    ckQuadBad++;
    if (ckQuadTold++ < 12) printf("quadcheck: (%02X,%02X) (%02X,%02X) (%02X,%02X) (%02X,%02X) foot %02X box %d+%d line %d: rows %d..%d intent %d..%d kept %d\n",
                                  q->x[0], q->y[0], q->x[1], q->y[1], q->x[2], q->y[2], q->x[3], q->y[3], q->foot, t->boxTop, t->boxLines, y, L[y], R[y], l[y], r[y], kept[y]);
  }
  ckQuad[0]++; ckQuad[1] += q->y[0] == q->y[1] && q->y[1] == q->y[2] && q->y[2] == q->y[3]; ckQuad[2] += shown; ckQuad[3] += t->boxLines != 0;
}
// The frame's shape, from the ROM's request (CtVmCircleAsked, CtVmQuadAsked), and its table from the box's machine: the builder
// FD/C2C1 gives 2n lines ($0127 = n, $0126 = the side) to the box's own window, $7F:1534 (set A) / 1536 -- mode 1 after 7 +
// (29 - n) lines, mode 2 after 64 + 1D + (29 - n + 1). field_hdma_tables.md.
static void fieldWin1Fill(const uint8_t* w128) {
  CtFrameCircle* c = &g_frame.windows.circle; CtFrameQuad* q = &g_frame.windows.quad; CtFrameWin1Table* t = &g_frame.windows.win1;
  memset(c, 0, sizeof *c); memset(q, 0, sizeof *q); memset(t, 0, sizeof *t);
  int arg = 0;
  if (!w128 || !(w128[FR_HDMAEN_SHADOW] & 0x20)) return;
  c->on = CtVmCircleAsked(w128, &c->cx, &c->cy, &c->r, &arg);
  if (c->on) { c->half = (arg & 0x7F) == 1; c->bare = arg >> 7; }
  else q->on = CtVmQuadAsked(w128, q->x, q->y, &q->foot);
  if (!c->on && !q->on) return;
  t->lines = 0x64 + 0x70;                                              // mode 0: E4, F0
  const int side = w128[MR_FIELD_TEXTBOX_SIDE], n = w128[MR_FIELD_TEXTBOX_HEIGHT];
  if (n && (side == 1 || side == 2)) {
    const uint8_t* b = w128 + ((w128[FR_HDMA_BUILD_FLAGS] & 0x01) ? B7_IMAGE(B7_FIELD_HDMA_BOX_WINDOW_B) : B7_IMAGE(B7_FIELD_HDMA_BOX_WINDOW));
    t->boxTop = side == 1 ? 0x07 + 0x29 - n : 0x64 + 0x1D + 0x29 - n + 1; t->boxLines = 2 * n;
    // (the runs' sum: n leaves it. But mode 2's last run is (29-n-1)|80, and with the box fully open, n = 28, that is 80: one word
    //  held for 128 lines, the buffer's line 211.)
    t->lines = side == 1 ? 0x07 + 0x29 + 0x64 + 0x47 : 0x64 + 0x1D + 0x29 + 0x29 + (n == 0x28);
    t->boxL = b[0]; t->boxR = b[1];
  }
}
void fieldBgWindowRows(const uint8_t* w128) {
  fieldWin1Fill(w128);
  if (w128) { circleCheck(w128); quadCheck(w128); }
  g_frame.windows.bgOn = 0;
  if (!w128) return;
  uint8_t w12 = w128[FR_W12SEL_SHADOW], tmw = (uint8_t)CtVmHdmaAhead(w128, B7_FIELD_HDMA_TMW);   // (ct_vm.c: TMW as this picture's lines read it)
  if (!(w128[FR_HDMAEN_SHADOW] & 0x20) || !(w12 & 0x22) || !(tmw & 0x03)) return;
  if ((w12 & 0x33) != 0x22) {
    static int said = 0;
    if (!said) { said = 1; fprintf(stderr, "bgwindow: W12SEL=%02X TMW=%02X -- not window 1 on BG1 and BG2, not drawn\n", w12, tmw); }
    return;
  }
  fieldCh5Rows(w128, g_frame.windows.bgL, g_frame.windows.bgR, 1);
  g_frame.windows.bgOn = 1; g_frame.windows.bgMask = tmw & 0x03;
}
// ...and window 1 on BG3 (W34SEL $0BDA's low nibble), C0/21E1's fixed circles (C0/2514 / 2589): it takes BG3 off the
// main screen where TMW ($7F:1522) has bit 2, inside the circle or -- inverted, W34SEL bit 0 -- outside it. The map
// there is the map without BG3 (bgWinPixel), per picture pixel g_bg3WinM. disasm/notes/field_iris_window.md.
// (.bg3On)
uint8_t g_bg3WinM[FIELD_WMAX * CAMH];
void fieldBg3WindowRows(const uint8_t* w128, int cw, int ch, int hold) {
  g_frame.windows.bg3On = 0;
  if (!w128 || g_frame.windows.bgOn) return;
  const uint8_t w34 = w128[FR_W34SEL_SHADOW], tmw = (uint8_t)CtVmHdmaAhead(w128, B7_FIELD_HDMA_TMW), tsw = (uint8_t)CtVmHdmaAhead(w128, B7_FIELD_HDMA_TSW);
  const uint8_t ts = (uint8_t)CtVmHdmaAhead(w128, B7_FIELD_HDMA_TS);
  if (!(w128[FR_HDMAEN_SHADOW] & 0x20) || !(w34 & 0x02) || !(tmw & 0x04)) return;   // channel 5 off, BG3 not in window 1, or TMW keeps it
  if ((w34 & 0x08) || ((ts & 0x04) && !(tsw & 0x04))) {                   // (window 2 too, or BG3 kept on the sub screen)
    static int said = 0;
    if (!said) { said = 1; fprintf(stderr, "bg3window: W34SEL=%02X TS=%02X TSW=%02X -- not window 1 alone on both screens, not drawn\n",
                                   w34, ts, tsw); }
    return;
  }
  int16_t L[256], Rr[256];
  fieldCh5Rows(w128, L, Rr, 1);
  fillWinRowsHold(L, Rr, hold);
  const int inv = w34 & 0x01;
  memset(g_bg3WinM, 0, sizeof g_bg3WinM);
  for (int y = 0; y < ch && y < CAMH; y++)
    for (int x = 0; x < cw && x < g_fw; x++) {
      const int vx = x - g_fx, in = vx >= L[y] && vx <= Rr[y];
      g_bg3WinM[(size_t)y * g_fw + x] = (uint8_t)(in ^ inv);
    }
  g_frame.windows.bg3On = 1;
}
int fieldBg3WindowBare(const CtFrameWindows* fw, const uint8_t* w128) {
  return fw->bg3On && fw->map && !(CtVmHdmaAhead(w128, B7_FIELD_HDMA_TM) & 0x10) && !(fw->colMath & 0x20);
}

// ---- The colour window: window 1 as the colour math's window (C0/2409, ct_vm.c ctLineStep) ----
// C0/21E1's entry 6 builds a quad into window 1's table through C3/0EFA (the buffer $0350/$0352 names) and makes it the
// colour window: WOBJSEL $0BDB = $20, CGWSEL $0BDE = $12 (math only inside it); the fixed colour is COLDATA $0121's.
// Any other colour-window set is reported once and not drawn. disasm/notes/field_quad_window.md sec. 2 and "The colour
// window with a sub screen".
// (.colL / .colR / .colOn / .colHalf / .colAddSub / .colPrevent)
// The sprites' own colour math: a main-screen OBJ pixel of palettes 4-7 takes the math when CGADSUB ($0BE0) has bit 4
// set, with or without a colour window. The bake does the map's layers; this pass does the sprites over them
// (fieldColWindowApply).
// (.colObjMath; the window's: .colMath / .colFix)
// The map's own pixels against the FIXED colour, with no colour window: channel 6's rows carry `$0BE0` / `$0121` on
// every map line (FD/C6E7; the NMI's own write, C0/EC3D-EC45), and a main pixel with its math bit set takes the fixed
// colour wherever no sub layer covers it (snes/ppu.c ppu_handlePixel: `secondLayer != 5`), halved only when CGWSEL does
// not add the sub screen. The bake does the pixels a sub layer covers; these are the others.
// disasm/notes/field_quad_window.md.
// (.colFixMap)
// The OBJ on the sub screen too: with TS holding OBJ and no BG that TM does not hold, an OBJ pixel of palettes 4-7 is
// its own operand (snes/ppu.c ppu_handlePixel: `secondLayer` = 4, so CGADSUB's half applies).
// disasm/notes/field_quad_window.md.
// (.colObjOnSub)
// The map lines' CGADSUB and fixed colour as the PPU takes them: channel 6's map run of the table set the NMI ships
// (FD/C1EE: `$0153 & 0F` clear -> set A, `$7F:152C` CGADSUB / `$152D` COLDATA; set -> set B, `$152E` / `$152F`), over
// the NMI's own COLDATA writes (`E0` then `$0121`, C0/EC3D-EC45). They are the live `$0BE0` / `$0121` except while the
// main loop is held (a song upload): the NMI ships the last set built. Channel 6 off: the NMI's registers.
// disasm/notes/field_hdma_tables.md.
uint8_t fieldShippedMath(const uint8_t* w128, uint8_t* fix) {
  fix[0] = fix[1] = fix[2] = 0;
  uint8_t cd = w128[FR_COLDATA_SHADOW];
  for (int k = 0; k < 2; k++) {                                   // COLDATA E0, then $0121 (bits 5 / 6 / 7: R / G / B)
    uint8_t v = k ? cd : 0xE0;
    if (v & 0x20) fix[0] = v & 0x1F;
    if (v & 0x40) fix[1] = v & 0x1F;
    if (v & 0x80) fix[2] = v & 0x1F;
  }
  if (!(w128[FR_HDMAEN_SHADOW] & 0x40)) return w128[FR_CGADSUB_SHADOW];                // HDMAEN's shadow: channel 6 off
  int b = (w128[FR_HDMA_BUILD_FLAGS] & 0x0F) ? 2 : 0;
  uint8_t v = w128[B7_IMAGE(B7_FIELD_HDMA_COLDATA) + b];
  if (v & 0x20) fix[0] = v & 0x1F;
  if (v & 0x40) fix[1] = v & 0x1F;
  if (v & 0x80) fix[2] = v & 0x1F;
  return w128[B7_IMAGE(B7_FIELD_HDMA_MATH) + b];
}
uint8_t g_capUnder[FIELD_WMAX * CAMH * 3];   // the picture under the caption plane's letters (fieldColWindowApply)
void fieldColWindowRows(const uint8_t* w128) {
  g_frame.windows.colOn = 0; g_frame.windows.colObjMath = 0; g_frame.windows.colFixMap = 0; g_frame.windows.colObjOnSub = 0;
  if (!w128) return;
  const uint8_t tm = (uint8_t)CtVmHdmaAhead(w128, B7_FIELD_HDMA_TM), ts = (uint8_t)CtVmHdmaAhead(w128, B7_FIELD_HDMA_TS);   // (channel 4's, live)
  g_frame.windows.colObjOnSub = (ts & 0x10) && !(ts & ~tm & 0x0F);
  g_frame.windows.colObjMain = (tm & 0x10) != 0; g_frame.windows.colObjSub = (ts & 0x10) != 0;
  uint8_t wobj = w128[FR_WOBJSEL_SHADOW], cgw = w128[FR_CGWSEL_SHADOW];
  g_frame.windows.colMath = fieldShippedMath(w128, g_frame.windows.colFix);             // the math every pass below uses: CGADSUB, COLDATA, CGWSEL
  g_frame.windows.colHalf = (g_frame.windows.colMath & 0x40) && !(cgw & 0x02);
  g_frame.windows.colAddSub = (cgw & 0x02) && ts != 0;                       // CGWSEL bit 1 with a sub screen: the sub pixel is added
  g_frame.windows.colPrevent = (cgw >> 4) & 3;                               //   (and the prevent mode: 0 never, 1 outside, 2 inside, 3 always)
  g_frame.windows.colObjMath = (tm & 0x10) && (g_frame.windows.colMath & 0x10) && (cgw & 0xC0) == 0;   // OBJ on the main screen, with math
  // (no clip, never prevented -- CGWSEL's high nibble clear -- and something to do: a fixed colour, or the half it takes
  //  when CGWSEL does not add the sub screen)
  g_frame.windows.colFixMap = (g_frame.windows.colMath & 0x27) && (cgw & 0xF0) == 0 &&
                ((g_frame.windows.colFix[0] | g_frame.windows.colFix[1] | g_frame.windows.colFix[2]) || g_frame.windows.colHalf);
  if (!(w128[FR_HDMAEN_SHADOW] & 0x20) || !(wobj & 0xF0)) return;            // HDMA channel 5 off, or no colour window
  if ((wobj & 0xF0) != 0x20 || (cgw & 0xF0) != 0x10) {
    static int said = 0;
    if (!said) { said = 1; fprintf(stderr, "colwindow: WOBJSEL=%02X CGWSEL=%02X TS=%02X -- not the drawn set (window 1, math "
                                           "inside, no clip), not drawn\n", wobj, cgw, w128[B7_IMAGE(B7_FIELD_HDMA_TS)]); }
    return;
  }
  fieldCh5Rows(w128, g_frame.windows.colL, g_frame.windows.colR, 1);   // (the quad's C3/0EFA buffer and C0/232A's circle alike: channel 5's table)
  g_frame.windows.colOn = 1;
}
// The math over the composed frame: `objPal` = the OBJ palette of the sprite on top per pixel (0xFF where the BG shows);
// FIELD_COL_CAPTION where a caption's letter does: BG3, already drawn (.._OBJ: its sub pixel is the sprite it covers);
// the map's part (frame.h CtFrameMap): `cov` = the bake's main-layer bit per map pixel (0 = the backdrop), the bake's sub
// screen, its layer bits and the main screen before the math.
// What the pass below does to the map's pixels of a line, for one that draws them itself (map_layers.h CtMapRowHd): from column x
// (of w) on, the same for *n columns. 0 = nothing. Its steps are fieldColWindowApply's for a pixel with no sprite.
int fieldColMapSpan(const CtFrameWindows* fw, const CtFrameMap* map, const CtFramePalette* pal, int line, int x, int w, int* n, CtMapHdMath* o) {
  const int subOn = map->subRgb && fw->colAddSub, c0 = pal->cgram[0];
  *n = w - x;
  if (!map->cov || !(fw->colOn || (fw->colFixMap && (!fw->colAddSub || subOn)))) return 0;
  int L = 1, R = 0;
  if (fw->colOn) { L = (fw->colL[line] < 0 ? 0 : fw->colL[line]) + g_fx; R = (fw->colR[line] >= CAMW ? CAMW - 1 : fw->colR[line]) + g_fx; }
  const int inside = x >= L && x <= R;
  if (inside && R + 1 < w) *n = R + 1 - x;
  if (L <= R && x < L && L < w) *n = L - x;
  *o = (CtMapHdMath){ fw->colOn && subOn, fw->colPrevent == 3 || (fw->colPrevent == 1 && !inside) || (fw->colPrevent == 2 && inside), !fw->colOn && subOn,
                      fw->colMath, (fw->colMath & 0x80) != 0, (fw->colMath & 0x40) != 0, fw->colHalf != 0, { 0 }, { 0 } };
  for (int k = 0; k < 3; k++) { const int c = (c0 >> (5 * k)) & 31; o->fix[k] = (uint8_t)fw->colFix[k]; o->back[k] = (uint8_t)(c << 3 | c >> 2); }
  return 1;
}
void fieldColWindowApply(const CtFrameWindows* fw, uint8_t* fb, int cw, int ch, const uint8_t* objPal, const CtFrameMap* map,
                                int camx, int camy, const CtFramePalette* pal) {
  if (!fieldColPassOn(fw)) return;
  const uint8_t* cov = map->cov; const int covW = map->covW, covH = map->covH;
  const uint8_t* sub = (map->subRgb && fw->colAddSub) ? map->subRgb : NULL;   // (a sub screen kept: its layer bits and the
  const uint8_t* subCov = sub ? map->subCov : NULL, *pre = sub ? map->mainPre : NULL;   //  main screen before the math are)
  const int bBlend = map->bakeBlend;
  const uint8_t* bgSub = fw->colOn ? sub : NULL;               // (the map's pixels are redone only under a window: the bake
                                                                //  did them for the whole screen)
  // With no window the map's pixels take the fixed colour where no sub pixel is their operand. A sub screen whose
  // coverage the bake did not keep leaves that unknown: not drawn, said once.
  int fixMap = fw->colFixMap && !fw->colOn;
  if (fixMap && fw->colAddSub && !sub) {
    static int said = 0;
    if (!said) { said = 1; fprintf(stderr, "colmath: the fixed colour over a map with a sub screen the bake did not keep -- not drawn\n"); }
    fixMap = 0;
  }
  uint16_t c0 = pal->cgram[0];                                          // the backdrop, CGRAM 0
  const uint8_t bd[3] = { (uint8_t)((c0 & 31) << 3 | (c0 & 31) >> 2), (uint8_t)(((c0 >> 5) & 31) << 3 | ((c0 >> 5) & 31) >> 2),
                          (uint8_t)(((c0 >> 10) & 31) << 3 | ((c0 >> 10) & 31) >> 2) };
  for (int y = 0; y < ch && y < 256; y++) {
    int L = 1, R = 0;                                             // (no window: an empty one -- every pixel outside)
    if (fw->colOn) {
      L = (fw->colL[y] < 0 ? 0 : fw->colL[y]) + g_fx; R = (fw->colR[y] >= CAMW ? CAMW - 1 : fw->colR[y]) + g_fx;
      if (R >= cw) R = cw - 1;
    }
    for (int x = 0; x < cw; x++) {
      uint8_t op = objPal[(size_t)y * g_fw + x];
      const int capObj = op == FIELD_COL_CAPTION_OBJ;
      const int cap = capObj || op == FIELD_COL_CAPTION; if (cap) op = 0xFF;
      const int inside = x >= L && x <= R;
      const int prevented = fw->colPrevent == 3 || (fw->colPrevent == 1 && !inside) || (fw->colPrevent == 2 && inside);
      // A sprite the main screen does not hold here (TM without OBJ, or a BG pixel over it) shows only through the sum with
      // the sub screen: where the window prevents the math, the pixel is the map's. field_caption_plane.md sec. 10.
      const int subObj = op != 0xFF && fw->colOn && prevented && map->rgb && covW == map->W && covH == map->H &&
                         (!fw->colObjMain || (g_objSubOn && g_objSubDone[(size_t)y * g_fw + x]));
      if (subObj) op = 0xFF;
      if (op == 0xFF ? !(fw->colOn || fixMap) : !fw->colObjMath) continue;
      // A sprite pixel drawSprite already mixed in as the SUB operand of the main BG pixel above it (g_objSubDone: BG3.1
      // over the sprite, ppu_handlePixel's main = BG3, sub = OBJ) has had the PPU's one colour math. MEASURED, the rule's
      // cartridge, playthrough leg 134 (loc 0F4's flash, `$0BE0` 17, `$0121` FF): the party under the storm's BG3 is
      // BG3 + OBJ, where the port doubled the mixed pixel again (white).
      if (op != 0xFF && g_objSubOn && g_objSubDone[(size_t)y * g_fw + x]) continue;
      int sx = (camx + x) % covW, sy = (camy + y) % covH; if (sx < 0) sx += covW; if (sy < 0) sy += covH;
      size_t bi = (size_t)sy * covW + sx;
      int lay = cap ? 4 : cov ? cov[bi] : 0;
      if (!cap && g_bgWinLayOn && y < CAMH && bgWinIn(fw, x, y)) lay = g_bgWinLay[(size_t)y * g_fw + x];   // (BG1 / BG2 windowed off)
      uint8_t* d = fb + ((size_t)y * g_fw + x) * 3;
      if (subObj) { CtMapPixel wp; const int part = bgWinPart(fw, x, y, covW, covH); if (part) bgWinPixel(fw, bi, &wp);
        memcpy(d, part ? wp.rgb : map->rgb + bi * 3, 3); }
      if (bgSub && op == 0xFF && !cap) {                                  // a map pixel: start from the main screen before the math
        int baked = (lay & bBlend) && subCov[bi];                 //   (outside the window that is all it shows: the
        if (baked) memcpy(d, pre + bi * 3, 3);                    //   math is prevented there; with no layer on top the
        else if (!lay && subCov[bi]) memcpy(d, bd, 3);           //   bake showed the sub pixel, the PPU the backdrop)
      }
      if (prevented) continue;
      int on;
      if (op != 0xFF) on = (fw->colMath & 0x10) && op >= 4;              // mainLayer 4 (palettes 4-7) / 6 (0-3, never)
      else on = lay ? (fw->colMath & lay) != 0 : (fw->colMath & 0x20) != 0;
      if (!on) continue;
      if (op == 0xFF && !fw->colOn && sub && subCov[bi]) continue;   // (no window: the bake did this one, with its sub pixel)
      if (op != 0xFF && fw->colAddSub && fw->colObjOnSub) {        // the sprite is its own sub pixel (above)
        for (int k = 0; k < 3; k++) {
          int c = d[k] >> 3, r = (fw->colMath & 0x80) ? 0 : c + c;
          if (fw->colMath & 0x40) r >>= 1;
          if (r > 31) r = 31;
          d[k] = (uint8_t)((r << 3) | (r >> 2));
        }
        continue;
      }
      int useSub = capObj || ((op == 0xFF ? bgSub : sub) && subCov[bi]);   // the sub pixel, else the fixed colour (not halved)
      const uint8_t* sp = capObj ? g_capUnder + ((size_t)y * g_fw + x) * 3 : useSub ? sub + bi * 3 : NULL;
      for (int k = 0; k < 3; k++) {
        int c = d[k] >> 3, o = useSub ? (sp[k] >> 3) : fw->colFix[k];
        int r = (fw->colMath & 0x80) ? c - o : c + o;
        if (useSub ? (fw->colMath & 0x40) : fw->colHalf) r >>= 1;
        if (r > 31) r = 31; if (r < 0) r = 0;
        d[k] = (uint8_t)((r << 3) | (r >> 2));
      }
    }
  }
}

// The window's text is four VRAM line slots: slot k shows the first n[k] typed characters of the line that starts at
// string offset pos[k] (-1 = blank), on the window's k-th text row; the field NMI is the slots' only writer. The text's
// lines are the ones HDMA channel 4 puts BG3 on (FD/C2C1 builds its TM per line from $0127: the band's inner lines TM
// 05, the edges 01). fieldHdmaWalk runs one indirect HDMA channel over the visible lines as dma_doHdma does: per fb
// row, the `unit` bytes the channel last wrote and the address they came from. disasm/notes/field_hdma_tables.md.
void fieldHdmaWalk(const uint8_t* b7f, uint16_t tbl, int unit, HdmaHeld* out, int lines) {
  int rep = b7f[tbl++], term = rep == 0, doT = 1; uint16_t ind = 0;
  if (!term) { ind = (uint16_t)(b7f[tbl] | (b7f[(uint16_t)(tbl + 1)] << 8)); tbl += 2; }
  HdmaHeld h = { { 0, 0, 0, 0 }, 0x1520, 0 };
  for (int line = 0; line < lines; line++) {
    if (!term && doT) { h.adr = ind; for (int u = 0; u < unit; u++) h.b[u] = b7f[(uint16_t)(ind + u)]; ind += unit; }
    h.live = (uint8_t)!term; out[line] = h;
    if (term) continue;
    rep--; doT = (rep & 0x80) != 0;
    if ((rep & 0x7F) == 0) {
      rep = b7f[tbl++];
      if (rep == 0) term = 1;
      else { ind = (uint16_t)(b7f[tbl] | (b7f[(uint16_t)(tbl + 1)] << 8)); tbl += 2; }
      doT = 1;
    }
  }
}
// COLDATA ($2132): bits 5 / 6 / 7 pick red / green / blue, the low five the intensity they take.
void fieldColdata(uint8_t* fix, uint8_t v) {
  if (v & 0x20) fix[0] = v & 0x1F;
  if (v & 0x40) fix[1] = v & 0x1F;
  if (v & 0x80) fix[2] = v & 0x1F;
}
// Channel 6, the box's gradient: FD/C1EE programs it DMAP 41 (mode 1 indirect: $2131 CGADSUB then $2132 COLDATA), bank
// $7F, table $7F:118A ($0153 & 0F = 0) or $7F:1442 (FD/C28B / FD/C2B5). The fixed colour each line starts from is the
// NMI's (C0/EC3D-EC45: COLDATA `E0` then $0121); every record channel 6 writes sets it again.
void fieldHdmaMathRows(const uint8_t* w128, const HdmaHeld* ch4) {
  CtFrameTextBox* tb = &g_frame.textBox;
  tb->mathOn = 0;
  if (!w128 || !(w128[FR_HDMAEN_SHADOW] & 0x40)) return;                     // HDMAEN's shadow: channel 6 off
  static HdmaHeld ch6[CAMH];
  fieldHdmaWalk(w128 + 0x10000, (w128[FR_HDMA_BUILD_FLAGS] & 0x0F) ? 0x1442 : 0x118A, 2, ch6, CAMH);
  uint8_t fix[3] = { 0, 0, 0 };
  fieldColdata(fix, 0xE0); fieldColdata(fix, w128[FR_COLDATA_SHADOW]);
  for (int line = 0; line < CAMH; line++) {
    fieldColdata(fix, ch6[line].b[1]);                             // (a held record re-applied changes nothing)
    tb->math[line] = ch6[line].b[0];
    memcpy(tb->fix[line], fix, 3);
    tb->ts[line] = ch4 ? ch4[line].b[1] : 0;
  }
  tb->cgwsel = w128[FR_CGWSEL_SHADOW]; tb->wobjsel = w128[FR_WOBJSEL_SHADOW];
  tb->winOn = (w128[FR_HDMAEN_SHADOW] & 0x20) != 0;                         // HDMAEN's shadow: channel 5, the window edges
  if (tb->winOn) fieldCh5Rows(w128, tb->winL, tb->winR, 0);   // (the box's own rows: no substitution, see the header)
  tb->mathOn = 1;
}
void fieldHdmaTmRows(const uint8_t* w128) {
  CtFrameTextBox* tb = &g_frame.textBox;
  tb->bg3On = 0; tb->mathOn = 0;
  if (!w128 || !(w128[FR_HDMAEN_SHADOW] & 0x10)) return;                     // HDMAEN's shadow: channel 4 off
  // ...and whether the line is the box's: the map's lines all point to one block, $7F:1520 (TM TS TMW TSW as FD/C1AD
  // ships them, the block the caption plane reads), the window's to its own -- `$1528` (TM 01, the band's edges) and
  // `$1524` (TM 05, the text's lines), both written by FD/C124 at the location's entry. (The window itself keeps the band
  // `mid +- $0127`: it agrees with the box's lines; what differs at a ramp's ends is the gradient, not the band.)
  static HdmaHeld ch4[CAMH];
  fieldHdmaWalk(w128 + 0x10000, (w128[FR_HDMA_BUILD_FLAGS] & 0x0F) ? 0x1394 : 0x10DC, 4, ch4, CAMH);   // FD/C26D / FD/C297
  for (int line = 0; line < CAMH; line++) {                         // (mode 4: TM TS TMW TSW)
    tb->bg3Row[line] = (uint8_t)((ch4[line].b[0] & 0x04) != 0);
    tb->boxRow[line] = (uint8_t)(ch4[line].live && ch4[line].adr != 0x1520);
  }
  tb->bg3On = 1;
  fieldHdmaMathRows(w128, ch4);
  { static int tr = -1; if (tr < 0) tr = getenv("CT_TBBG3TRACE") ? 1 : 0;     // CT_TBBG3TRACE: the BG3 rows, as ranges
    if (tr) { printf("tbbg3:"); for (int y = 0; y < CAMH; y++) if (tb->bg3Row[y] && (y == 0 || !tb->bg3Row[y - 1])) {
                int e = y; while (e + 1 < CAMH && tb->bg3Row[e + 1]) e++; printf(" %d-%d", y, e); }
              printf("\n"); } }
}
