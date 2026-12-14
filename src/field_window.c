// The iris window (field_window.h): window 1 on BG1/BG2 and on BG3, from HDMA channel 5's table. Moved out of field.c
// unchanged (docs/ROADMAP.md D8).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "scene.h"
#include "assets.h"
#include "ct_vm.h"
#include "field_vm.h"
#include "motion.h"
#include "audio.h"
#include "field_host.h"
#include "host_text.h"   // g_tallBoxOn
#include "field_window.h"

// ---- The iris window: window 1 on BG1/BG2, from the ROM's own table (disasm/notes/field_iris_window.md) ----
// C0/21E1's entries 1/2 (ct_vm.c ctIrisFrame) rebuild the circle through C3/0077 into the buffer $0356/$0358 names, and
// HDMA channel 5 (`E4 <buf> F0 <buf+200> 00`: 212 lines, then held) hands row y entry y; the displayed window is the
// table written in the same frame. It masks BG1 and BG2 where W12SEL ($0BD9) gives them window 1 and TMW ($7F:1522)
// masks them on the main screen, while HDMA channel 5 runs ($0128 bit 5). The iris's set is $22 / $17; a different one
// is reported once and not drawn.
int16_t g_bgWinL[256], g_bgWinR[256];
int g_bgWinOn = 0;
// The layers it takes off the main screen there (BL1 1 / BL2 2): TMW's bits 0 / 1. C0/21E1's entry 0C (C0/264F, `FF
// 9E`; ctEntry0CFrame) hands window 1 to both (W12SEL 22) and masks BG1 alone (TMW 11): BG2 stands inside the circle.
// For such a set the compose without the masked layer is kept for the frame (g_bgWinPic, g_bgWinPrio; NULL with both
// layers off).
int g_bgWinMask = 0;
uint8_t* g_bgWinPic = NULL; uint8_t* g_bgWinPrio = NULL; int g_bgWinPicW, g_bgWinPicH;
// (the extra lines of the display's picture, a mod -- fieldTallRows: the compose window 1 shows inside it, whichever layers
//  it takes; this frame's, owned here when g_bgWinPic does not keep it)
uint8_t* g_tallWinOwn = NULL; const uint8_t* g_tallWinPic = NULL;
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
//  .. $18CA`), as every line of mode 0's table does.)
void fieldCh5Rows(const uint8_t* w128, int16_t* L, int16_t* R) {
  const uint8_t* b7f = w128 + 0x10000;
  const int setB = (w128[0x0153] & 0x01) != 0;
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
      if ((g_fillBoxOn || g_tallBoxOn) && a == boxW && buf && buf != boxW && line < 212) {   // (the mod: the picture's window, not the box's)
        unsigned q = buf + 2 * line; L[line] = b7f[q & 0xFFFF]; R[line] = b7f[(q + 1) & 0xFFFF]; continue; }
      L[line] = (int16_t)l; R[line] = (int16_t)r;
    }
  }
  for (; line < 256; line++) { L[line] = (int16_t)l; R[line] = (int16_t)r; }
}
// ...and with the picture's origin held at a room's bottom (`hold` lines, the same mod: fillHold in the compose) the map and
// the objects are that many lines lower than the SNES's, so the window rows the ROM placed on the screen move down with
// them -- the iris stood above the gate it opens round. The lines above take the table's first.
void fillWinRowsHold(int16_t* L, int16_t* R, int hold) {
  if (hold <= 0 || hold >= CAMH) return;
  memmove(L + hold, L, (size_t)(256 - hold) * sizeof *L);
  memmove(R + hold, R, (size_t)(256 - hold) * sizeof *R);
  for (int y = 1; y < hold; y++) { L[y] = L[0]; R[y] = R[0]; }
}
void fieldBgWindowRows(const uint8_t* w128) {
  g_bgWinOn = 0;
  if (!w128) return;
  uint8_t w12 = w128[0x0BD9], tmw = (uint8_t)CtVmHdmaAhead(w128, 0x1522);   // (ct_vm.c: TMW as this picture's lines read it)
  if (!(w128[0x0128] & 0x20) || !(w12 & 0x22) || !(tmw & 0x03)) return;
  if ((w12 & 0x33) != 0x22) {
    static int said = 0;
    if (!said) { said = 1; fprintf(stderr, "bgwindow: W12SEL=%02X TMW=%02X -- not window 1 on BG1 and BG2, not drawn\n", w12, tmw); }
    return;
  }
  fieldCh5Rows(w128, g_bgWinL, g_bgWinR);
  g_bgWinOn = 1; g_bgWinMask = tmw & 0x03;
}
// ...and window 1 on BG3 (W34SEL $0BDA's low nibble), C0/21E1's fixed circles (C0/2514 / 2589): it takes BG3 off the
// main screen where TMW ($7F:1522) has bit 2, inside the circle or -- inverted, W34SEL bit 0 -- outside it. The map
// there is the compose without BG3 (g_bgWinPic), per picture pixel g_bg3WinM. disasm/notes/field_iris_window.md.
int g_bg3WinOn = 0;
uint8_t* g_bg3WinPicCov = NULL;           // (the compose without BG3: its main-screen layer per map pixel, 0 = backdrop)
uint8_t g_bg3WinM[FIELD_WMAX * CAMH];
void fieldBg3WindowRows(const uint8_t* w128, int cw, int ch) {
  g_bg3WinOn = 0;
  if (!w128 || g_bgWinOn) return;
  const uint8_t w34 = w128[0x0BDA], tmw = (uint8_t)CtVmHdmaAhead(w128, 0x1522), tsw = (uint8_t)CtVmHdmaAhead(w128, 0x1523);
  const uint8_t ts = (uint8_t)CtVmHdmaAhead(w128, 0x1521);
  if (!(w128[0x0128] & 0x20) || !(w34 & 0x02) || !(tmw & 0x04)) return;   // channel 5 off, BG3 not in window 1, or TMW keeps it
  if ((w34 & 0x08) || ((ts & 0x04) && !(tsw & 0x04))) {                   // (window 2 too, or BG3 kept on the sub screen)
    static int said = 0;
    if (!said) { said = 1; fprintf(stderr, "bg3window: W34SEL=%02X TS=%02X TSW=%02X -- not window 1 alone on both screens, not drawn\n",
                                   w34, ts, tsw); }
    return;
  }
  int16_t L[256], Rr[256];
  fieldCh5Rows(w128, L, Rr);
  const int inv = w34 & 0x01;
  memset(g_bg3WinM, 0, sizeof g_bg3WinM);
  for (int y = 0; y < ch && y < CAMH; y++)
    for (int x = 0; x < cw && x < g_fw; x++) {
      const int vx = x - g_fx, in = vx >= L[y] && vx <= Rr[y];
      g_bg3WinM[(size_t)y * g_fw + x] = (uint8_t)(in ^ inv);
    }
  g_bg3WinOn = 1;
}
