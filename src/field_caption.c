// The caption plane (field_caption.h): BG3 drawn from the VRAM image the endings' staff roll and the story's captions
// write through WRAM. Moved out of field.c unchanged (docs/ROADMAP.md D8).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "scene.h"
#include "assets.h"
#include "ct_vm.h"
#include "field_vm.h"
#include "move.h"
#include "motion.h"
#include "audio.h"
#include "fieldnative.h"
#include "field_host.h"
#include "field_window.h"   // g_fieldCgram
#include "field_caption.h"
#include "field_ram.h"

// ---- Caption plane (disasm/notes/field_caption_plane.md) ----
// The endings' staff roll writes BG3 through WRAM (ops 0x2A/0x2B: C0/274D, $7E:C800; op 0x32: C0/278F, $7E:D800,
// uploaded by C0/EC77 at $0BE5; op 0x29: the font at $5000). From the first such upload the bake leaves BG3 out and
// the compose draws it from this image (fieldBg3PlaneRow), until a build from the map replaces it.
int g_bg3Plane = 0;
void fieldVramSink(int word, const uint8_t* src, int bytes) {
  if (getenv("CT_CAPTIONTRACE")) printf("caption: f%d DMA VRAM $%04X <- %d bytes\n", g_sndTraceFrame, word & 0xFFFF, bytes);
  { static int vlo = -2, vhi = 0; if (vlo == -2) { const char* e = getenv("CT_VRAMSINKTRACE"); vlo = -1;   // probe: lo-hi (hex words)
      if (e && sscanf(e, "%x-%x", &vlo, &vhi) != 2) vlo = -1; }
    if (vlo >= 0 && (word & 0x7FFF) <= vhi && (word & 0x7FFF) + bytes / 2 > vlo)
      fprintf(stderr, "vramsink: f%d VRAM $%04X <- %d bytes (%02X %02X ..)\n", g_sndTraceFrame, word & 0x7FFF, bytes, src[0], src[1]); }
  for (int i = 0; i < bytes / 2; i++) {
    int a = (word + i) & 0x7FFF;
    g_fieldVram[a] = (uint16_t)(src[2 * i] | (src[2 * i + 1] << 8));
    if (a >= 0x6000 && a < 0x7800) g_ringKnown[a - 0x6000] = (uint8_t)(g_ctVramMapDma != 2);   // (2: a column's leftover words)
  }
  fieldLowKnown(word, bytes / 2, 1);
  const uint8_t* s = CtWramSys(fieldWram());
  int map3 = s ? ((s[FR_TILEMAP_VRAM_ADDR + 4] | (s[FR_TILEMAP_VRAM_ADDR + 5] << 8)) & 0x7C00) : 0x7000;   // BG3's tilemap: $1D80 (C0/0A7F `LDX #7000`)
  int lo = word & 0x7FFF, hi = lo + bytes / 2;
  if (!g_ctVramMapDma && lo < map3 + 0x800 && hi > map3) g_bg3Plane = 1;   // two 32x32 halves (BG3SC size 1 or 2): words
                                                                         //   that are not the map's (the streamer's are)
}
// The frame's caption part (frame.h CtFrameCaption): filled by fieldBg3PlaneFrame (field_frames.c), read below.
CtFrameCaption g_frameCaption;
// One screen row of BG3 from the VRAM image, priority `pr` (0 / 1), into `fb` row y at BG3 line cap->vofs + y and scroll
// cap->hofs: BG3SC = cap->bg3sc, channel 0's byte $7F:14F2 (FD/C124: $1D81 | $1D86), 2bpp characters at $5000 (FD/C0E8
// `LDA #05 / STA $210C`), the colours from the CGRAM image (palette p = CGRAM 4p..4p+3). `cov` (NULL = every pixel) limits
// it to the bake's backdrop.
void fieldBg3PlaneRow(uint8_t* fb, int y, int pr, const CtFrameCaption* cap, const CtFramePalette* pal,
                             const uint8_t* covRow, int covW, int covX0) {
  const int line = cap->vofs + y, hofs = cap->hofs;
  int sc = cap->bg3sc, base = (sc & 0xFC) << 8, wide = sc & 1, high = (sc >> 1) & 1;   // $7F:14F2 (FD/C13F)
  int ty = (line >> 3) & (high ? 63 : 31), fine = line & 7;
  for (int x = g_fx; x < g_fx + CAMW && x < g_fw; x++) {   // (the view's columns: the plane is 256 wide and wraps)
    if (covRow) { int cx = (covX0 + x) % covW; if (cx < 0) cx += covW; if (covRow[cx]) continue; }
    int bx = hofs + x, tx = (bx >> 3) & (wide ? 63 : 31);
    int a = base + (ty & 31) * 32 + (tx & 31);
    if (tx >= 32) a += 0x400;
    if (ty >= 32) a += wide ? 0x800 : 0x400;
    uint16_t w = g_fieldVram[a & 0x7FFF];
    if (((w >> 13) & 1) != pr) continue;
    int fy = (w & 0x8000) ? 7 - fine : fine, px = bx & 7, bit = (w & 0x4000) ? px : 7 - px;
    uint16_t pl = g_fieldVram[(0x5000 + (w & 0x3FF) * 8 + fy) & 0x7FFF];
    int v = ((pl >> bit) & 1) | (((pl >> (8 + bit)) & 1) << 1);
    if (!v) continue;
    int ci = ((w >> 10) & 7) * 4 + v;
    uint16_t c = pal->cgram[ci];
    uint8_t* d = fb + ((size_t)y * g_fw + x) * 3;
    int r5 = c & 31, g5 = (c >> 5) & 31, b5 = (c >> 10) & 31;
    d[0] = (uint8_t)((r5 << 3) | (r5 >> 2)); d[1] = (uint8_t)((g5 << 3) | (g5 >> 2)); d[2] = (uint8_t)((b5 << 3) | (b5 >> 2));
    CtMotTag(g_mot, x, y, pr ? CT_MOT_CAPF : CT_MOT_CAPB);
  }
}
// The caption plane's whole picture for the native frames between (fieldnative.h CtFieldNativeFx): one period of its map,
// each priority apart -- fieldBg3PlaneRow's sample at every pixel.
void fieldCaptionPlaneImage(const CtFrameCaption* cap, const CtFramePalette* pal, CtFieldNativeFx* fx) {
  int sc = cap->bg3sc, base = (sc & 0xFC) << 8, wide = sc & 1, high = (sc >> 1) & 1;
  int W = wide ? 512 : 256, H = high ? 512 : 256;
  if (fx->capW != W || fx->capH != H || !fx->capRgb[0]) {
    for (int p = 0; p < 2; p++) { free(fx->capRgb[p]); free(fx->capOpq[p]);
      fx->capRgb[p] = (uint8_t*)malloc((size_t)W * H * 3); fx->capOpq[p] = (uint8_t*)malloc((size_t)W * H); }
    fx->capW = W; fx->capH = H;
  }
  if (!fx->capRgb[0] || !fx->capRgb[1] || !fx->capOpq[0] || !fx->capOpq[1]) { fx->capOn = 0; return; }
  memset(fx->capOpq[0], 0, (size_t)W * H); memset(fx->capOpq[1], 0, (size_t)W * H);
  for (int line = 0; line < H; line++) {
    int ty = (line >> 3) & (high ? 63 : 31), fine = line & 7;
    for (int bx = 0; bx < W; bx++) {
      int tx = (bx >> 3) & (wide ? 63 : 31);
      int a = base + (ty & 31) * 32 + (tx & 31);
      if (tx >= 32) a += 0x400;
      if (ty >= 32) a += wide ? 0x800 : 0x400;
      uint16_t w = g_fieldVram[a & 0x7FFF];
      int pr = (w >> 13) & 1;
      int fy = (w & 0x8000) ? 7 - fine : fine, px = bx & 7, bit = (w & 0x4000) ? px : 7 - px;
      uint16_t pl = g_fieldVram[(0x5000 + (w & 0x3FF) * 8 + fy) & 0x7FFF];
      int v = ((pl >> bit) & 1) | (((pl >> (8 + bit)) & 1) << 1);
      if (!v) continue;
      int ci = ((w >> 10) & 7) * 4 + v;
      uint16_t c = pal->cgram[ci];
      size_t o = (size_t)line * W + bx;
      int r5 = c & 31, g5 = (c >> 5) & 31, b5 = (c >> 10) & 31;
      fx->capRgb[pr][o * 3] = (uint8_t)((r5 << 3) | (r5 >> 2)); fx->capRgb[pr][o * 3 + 1] = (uint8_t)((g5 << 3) | (g5 >> 2));
      fx->capRgb[pr][o * 3 + 2] = (uint8_t)((b5 << 3) | (b5 >> 2));
      fx->capOpq[pr][o] = 1;
    }
  }
}
