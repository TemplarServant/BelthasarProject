// seq_pic.c -- see seq_pic.h.
#include "seq_pic.h"
#include "obj_limits.h"   // the PPU's sprite limits of a line
#include <string.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef _OPENMP
#include <omp.h>
#endif

// The layer order of each mode, front to back (0-3 the BGs, 4 the OBJ, 5 none), with the priority each entry takes; 8 is mode
// 1 with BG3's priority bit ($2105 bit 3), 9 mode 7 with EXTBG ($2133 bit 6). The bit depth of each BG by mode (5 = none).
static const uint8_t kLayers[10][12] = {
  {4, 0, 1, 4, 0, 1, 4, 2, 3, 4, 2, 3}, {4, 0, 1, 4, 0, 1, 4, 2, 4, 2, 5, 5}, {4, 0, 4, 1, 4, 0, 4, 1, 5, 5, 5, 5},
  {4, 0, 4, 1, 4, 0, 4, 1, 5, 5, 5, 5}, {4, 0, 4, 1, 4, 0, 4, 1, 5, 5, 5, 5}, {4, 0, 4, 1, 4, 0, 4, 1, 5, 5, 5, 5},
  {4, 0, 4, 4, 0, 4, 5, 5, 5, 5, 5, 5}, {4, 4, 4, 0, 4, 5, 5, 5, 5, 5, 5, 5}, {2, 4, 0, 1, 4, 0, 1, 4, 4, 2, 5, 5},
  {4, 4, 1, 4, 0, 4, 1, 5, 5, 5, 5, 5}
};
static const uint8_t kPrio[10][12] = {
  {3, 1, 1, 2, 0, 0, 1, 1, 1, 0, 0, 0}, {3, 1, 1, 2, 0, 0, 1, 1, 0, 0, 5, 5}, {3, 1, 2, 1, 1, 0, 0, 0, 5, 5, 5, 5},
  {3, 1, 2, 1, 1, 0, 0, 0, 5, 5, 5, 5}, {3, 1, 2, 1, 1, 0, 0, 0, 5, 5, 5, 5}, {3, 1, 2, 1, 1, 0, 0, 0, 5, 5, 5, 5},
  {3, 1, 2, 1, 0, 0, 5, 5, 5, 5, 5, 5}, {3, 2, 1, 0, 0, 5, 5, 5, 5, 5, 5, 5}, {1, 3, 1, 1, 2, 0, 0, 1, 0, 0, 5, 5},
  {3, 2, 1, 1, 0, 0, 0, 5, 5, 5, 5, 5}
};
static const uint8_t kCount[10] = { 12, 10, 8, 8, 8, 8, 6, 5, 10, 7 };
static const uint8_t kDepth[10][4] = {
  {2, 2, 2, 2}, {4, 4, 2, 5}, {4, 4, 5, 5}, {8, 4, 5, 5}, {8, 2, 5, 5}, {4, 2, 5, 5}, {4, 5, 5, 5}, {8, 5, 5, 5},
  {4, 4, 2, 5}, {8, 7, 5, 5}
};
static const uint8_t kObjSize[8][2] = { {8, 16}, {8, 32}, {8, 64}, {16, 32}, {16, 64}, {32, 64}, {16, 32}, {16, 32} };

void CtSeqPicReset(CtSeqPic* p) { memset(p, 0, sizeof *p); p->r[0x00] = 0x80; p->mosaicStart = 1; }

void CtSeqPicWrite(CtSeqPic* p, uint8_t adr, uint8_t val, int line) {
  adr &= 0x3F;
  switch (adr) {
    case 0x0D: p->m7[6] = (int16_t)(((val << 8) | p->m7prev) & 0x1FFF); p->m7prev = val;    /* FALLTHROUGH: BG1's too */
    case 0x0F: case 0x11: case 0x13:
      p->hofs[(adr - 0x0D) / 2] = (uint16_t)(((val << 8) | (p->scrollPrev & 0xF8) | (p->scrollPrev2 & 7)) & 0x3FF);
      p->scrollPrev = val; p->scrollPrev2 = val; break;
    case 0x0E: p->m7[7] = (int16_t)(((val << 8) | p->m7prev) & 0x1FFF); p->m7prev = val;    /* FALLTHROUGH */
    case 0x10: case 0x12: case 0x14:
      p->vofs[(adr - 0x0E) / 2] = (uint16_t)(((val << 8) | p->scrollPrev) & 0x3FF);
      p->scrollPrev = val; break;
    case 0x1B: case 0x1C: case 0x1D: case 0x1E: p->m7[adr - 0x1B] = (int16_t)((val << 8) | p->m7prev); p->m7prev = val; break;
    case 0x1F: case 0x20: p->m7[adr - 0x1B] = (int16_t)(((val << 8) | p->m7prev) & 0x1FFF); p->m7prev = val; break;
    case 0x32:
      if (val & 0x20) p->fix[0] = val & 0x1F;
      if (val & 0x40) p->fix[1] = val & 0x1F;
      if (val & 0x80) p->fix[2] = val & 0x1F;
      break;
    case 0x06: p->r[adr] = val; p->mosaicStart = (uint8_t)line; break;
    case 0x02: p->r[adr] = val; p->oamAdr = p->oamAdrWritten = val; p->oamInHigh = p->oamInHighWritten; p->oamSecond = 0; break;
    case 0x03: p->r[adr] = val; p->oamInHigh = p->oamInHighWritten = val & 1; p->oamAdr = p->oamAdrWritten; p->oamSecond = 0; break;
    case 0x04:                                                         // OAM data: the low table a word at a time, then the high
      if (p->oamInHigh) {
        p->highOam[((p->oamAdr & 0x0F) << 1) | p->oamSecond] = val;
        if (p->oamSecond && ++p->oamAdr == 0) p->oamInHigh = 0;
      } else if (!p->oamSecond) p->oamBuffer = val;
      else { p->oam[p->oamAdr] = (uint16_t)((val << 8) | p->oamBuffer); if (++p->oamAdr == 0) p->oamInHigh = 1; }
      p->oamSecond ^= 1;
      break;
    case 0x18: case 0x19: case 0x22: {                                 // the data ports: a stage's native code fills the
      static int said = 0;                                             // arrays itself (no stage measured writes them by HDMA)
      if (!said) { said = 1; fprintf(stderr, "seqpic: a write to the data port $21%02X -- not modelled\n", adr); }
      break;
    }
    default: p->r[adr] = val; break;
  }
}

uint8_t CtSeqPicReg(CtSeqPic* p, uint8_t adr) {
  switch (adr & 0x3F) {
    case 0x38: {                                                       // OAM data: the address the writes and reads share
      uint8_t v;
      if (p->oamInHigh) {
        v = p->highOam[((p->oamAdr & 0x0F) << 1) | p->oamSecond];
        if (p->oamSecond && ++p->oamAdr == 0) p->oamInHigh = 0;
      } else if (!p->oamSecond) v = (uint8_t)p->oam[p->oamAdr];
      else { v = (uint8_t)(p->oam[p->oamAdr] >> 8); if (++p->oamAdr == 0) p->oamInHigh = 1; }
      p->oamSecond ^= 1; p->ppu1OpenBus = v;
      return v;
    }
    case 0x3E: {                                                       // STAT77: the version 1, the open bus' bit 4, the flags
      uint8_t v = (uint8_t)(0x01 | (p->ppu1OpenBus & 0x10) | (p->rangeOver << 6) | (p->timeOver << 7));
      p->ppu1OpenBus = v;
      return v;
    }
  }
  { static int said = 0; if (!said) { said = 1; fprintf(stderr, "seqpic: a read of $21%02X -- not modelled\n", adr & 0x3F); } }
  return 0;
}

typedef struct {
  int mode, actMode, bright, blank;
  int mosaic, mosaicOn[4];
  int big[4], wide[4], high[4], map[4], chr[4];
  int objSize, objAdr1, objAdr2, oamIndex;
  int m7large, m7fill, m7xflip, m7yflip;
  int main[5], sub[5], mainWin[5], subWin[5];
  int w1en[6], w2en[6], w1inv[6], w2inv[6], logic[6];
  int clip, prevent, addSub, direct, subtract, half, math[6];
  int m7sx, m7sy;
  uint8_t objPix[256], objPri[256];
  uint8_t lum[32];                  // a 5-bit channel at the line's brightness, as 8 bits (shade)
  int m7Fine, m7Part[4];            // (the frames between, a mod) mode 7's centre and scroll finer than a step: + m7Part / 256
  double discRadius;                // the tunnel's disc (g_seqPicTunnel), 0 = none
  int fixFine, fixLo[3], fixFrac[3]; // (the frames between, a mod) the fixed colour part of the way: fixLo + fixFrac / 256
} Line;

// The sprite a line's evaluation starts from: the first, or under priority rotation the one at the OAM address.
static int oamFirst(const CtSeqPic* p) { return (p->r[0x03] & 0x80) ? (p->oamAdr & 0xFE) : 0; }
static void decode(const CtSeqPic* p, Line* L) {
  const uint8_t* r = p->r;
  L->blank = (r[0x00] & 0x80) != 0; L->bright = r[0x00] & 0x0F;
  for (int v = 0; v < 32; v++) L->lum[v] = (uint8_t)(((v << 3) | (v >> 2)) * L->bright / 15);
  L->objSize = r[0x01] >> 5; L->objAdr1 = (r[0x01] & 7) << 13; L->objAdr2 = L->objAdr1 + (((r[0x01] & 0x18) + 8) << 9);
  L->oamIndex = oamFirst(p);
  L->mode = r[0x05] & 7;
  L->actMode = L->mode == 1 && (r[0x05] & 8) ? 8 : L->mode == 7 && (r[0x33] & 0x40) ? 9 : L->mode;
  for (int i = 0; i < 4; i++) {
    L->big[i] = (r[0x05] >> (4 + i)) & 1;
    L->mosaicOn[i] = (r[0x06] >> i) & 1;
    L->wide[i] = r[0x07 + i] & 1; L->high[i] = (r[0x07 + i] >> 1) & 1; L->map[i] = (r[0x07 + i] & 0xFC) << 8;
  }
  L->mosaic = (r[0x06] >> 4) + 1;
  L->chr[0] = (r[0x0B] & 0x0F) << 12; L->chr[1] = (r[0x0B] & 0xF0) << 8;
  L->chr[2] = (r[0x0C] & 0x0F) << 12; L->chr[3] = (r[0x0C] & 0xF0) << 8;
  L->m7large = (r[0x1A] >> 7) & 1; L->m7fill = (r[0x1A] >> 6) & 1; L->m7yflip = (r[0x1A] >> 1) & 1; L->m7xflip = r[0x1A] & 1;
  for (int i = 0; i < 5; i++) {
    L->main[i] = (r[0x2C] >> i) & 1; L->sub[i] = (r[0x2D] >> i) & 1;
    L->mainWin[i] = (r[0x2E] >> i) & 1; L->subWin[i] = (r[0x2F] >> i) & 1;
  }
  for (int i = 0; i < 6; i++) {
    uint8_t s = r[0x23 + i / 2] >> ((i & 1) * 4);
    L->w1inv[i] = s & 1; L->w1en[i] = (s >> 1) & 1; L->w2inv[i] = (s >> 2) & 1; L->w2en[i] = (s >> 3) & 1;
    L->logic[i] = i < 4 ? (r[0x2A] >> (i * 2)) & 3 : (r[0x2B] >> ((i - 4) * 2)) & 3;
  }
  L->clip = (r[0x30] >> 6) & 3; L->prevent = (r[0x30] >> 4) & 3; L->addSub = (r[0x30] >> 1) & 1; L->direct = r[0x30] & 1;
  L->subtract = (r[0x31] >> 7) & 1; L->half = (r[0x31] >> 6) & 1;
  for (int i = 0; i < 6; i++) L->math[i] = (r[0x31] >> i) & 1;
}

int g_seqPicWideSide = 0, g_seqPicWideSkip = 0, g_seqPicWideSkipModes = 0;
uint8_t* g_seqPicWideOut = NULL;
int g_seqPicTallTop = 0, g_seqPicTallBottom = 0;
uint8_t* g_seqPicTallOut = NULL;
CtSeqPicArtFn g_seqPicArt = NULL;
const CtSeqPicTunnel* g_seqPicTunnel = NULL;
// x inside the window's span [l, r]: the hardware's test, or -- while the widescreen's sides are drawn -- snes/ppu.c
// ppu_winTest's (a narrow band at an edge is no window; a wide span's edge within 16 columns of the screen's runs on to the
// picture's; a curtain, one edge on the screen's edge, has its moving edge scaled to the picture).
static int winTest(int x, int l, int r) {
  if (g_seqPicWideSide <= 0) return x >= l && x <= r;
  if (g_seqPicTunnel) return (x >= l && x <= r) || (l <= 0 && r >= 255);   // (the gate warp's disc stays round)
  if ((r >= 255 && l >= 240) || (l <= 0 && r <= 15)) return 0;
  if (r - l < 16) return x >= l && x <= r;
  if ((r >= 255) != (l <= 0)) {
    int w = 256 + 2 * g_seqPicWideSide, xp = x + g_seqPicWideSide;
    int lo = l <= 0 ? -(1 << 20) : (l * (w - 1) + 127) / 255, hi = r >= 255 ? (1 << 20) : (r * (w - 1) + 127) / 255;
    return xp >= lo && xp <= hi;
  }
  int lo = l <= 16 ? -(1 << 20) : l, hi = r >= 239 ? (1 << 20) : r;
  return x >= lo && x <= hi;
}

// The tunnel's disc: its radius, from the line through its centre, and window 1 as its edges on the picture's row.
static int discRadius(const CtSeqPicRecLine* line) {
  const uint8_t* r = line[113].r;
  return r[0x27] > r[0x26] && (r[0x23] & 0x02) ? r[0x27] - 128 : 0;
}
static void discEdges(uint8_t* r, double radius, int row) {
  const double dy = row - 112, h2 = radius * radius - dy * dy;
  const int h = h2 >= 0 ? (int)sqrt(h2) : -1;
  r[0x26] = (uint8_t)(h < 0 ? 255 : 128 - h); r[0x27] = (uint8_t)(h < 0 ? 0 : h > 127 ? 255 : 128 + h);
}

static int winState(const CtSeqPic* p, const Line* L, int layer, int x) {
  if (!L->w1en[layer] && !L->w2en[layer]) return 0;
  int t1 = winTest(x, p->r[0x26], p->r[0x27]), t2 = winTest(x, p->r[0x28], p->r[0x29]);
  if (L->w1en[layer] && !L->w2en[layer]) return L->w1inv[layer] ? !t1 : t1;
  if (!L->w1en[layer] && L->w2en[layer]) return L->w2inv[layer] ? !t2 : t2;
  if (L->w1inv[layer]) t1 = !t1;
  if (L->w2inv[layer]) t2 = !t2;
  switch (L->logic[layer]) { case 0: return t1 || t2; case 1: return t1 && t2; case 2: return t1 != t2; default: return t1 == t2; }
}

// A sprite's size and its column (-256..255), by its OAM word index.
static int spriteSize(const CtSeqPic* p, int objSize, int idx) { return kObjSize[objSize][(p->highOam[idx >> 3] >> ((idx & 7) + 1)) & 1]; }
static int spriteX(const CtSeqPic* p, int idx) {
  const int x = (p->oam[idx] & 0xFF) | (((p->highOam[idx >> 3] >> (idx & 7)) & 1) << 8);
  return x > 255 ? x - 512 : x;
}
// The sprites a line meets, from OAM word `idx` round: the first `most` into `list`. Returns how many were kept; *over = 1
// when there was one more.
static int spritesOnLine(const CtSeqPic* p, int objSize, int idx, int line, int most, uint8_t* list, int* over) {
  const int tallest = kObjSize[objSize][1];
  int found = 0;
  *over = 0;
  for (int i = 0; i < 128; i++) {
    const uint8_t y = (uint8_t)(p->oam[idx] >> 8), row = (uint8_t)(line - y);
    if (row < tallest) {                                               // (most sprites are far from the line: no size looked up)
      const int size = spriteSize(p, objSize, idx);
      if (row < size && spriteX(p, idx) > -size) {
        if (found == most) { *over = 1; break; }
        list[found++] = (uint8_t)idx;
      }
    }
    idx = (idx + 2) & 0xFF;
  }
  return found;
}
static int sliverShows(int x) { return x > -8 && x < 256; }
// STAT77's flags as the PPU raises them on a line, whatever the mod "No sprite limits" draws: C3/02DD's seed reads them.
static void spriteFlags(CtSeqPic* p, int line) {
  if (p->r[0x00] & 0x80) return;
  const int objSize = p->r[0x01] >> 5;
  uint8_t list[CT_OBJ_LINE];
  int over, slivers = 0;
  const int found = spritesOnLine(p, objSize, oamFirst(p), line, CT_OBJ_LINE, list, &over);
  for (int i = 0; i < found; i++) {
    const int size = spriteSize(p, objSize, list[i]), x = spriteX(p, list[i]);
    for (int col = 0; col < size; col += 8) slivers += sliverShows(col + x);
  }
  if (over) p->rangeOver = 1;                                          // bit 6
  if (slivers > CT_OBJ_SLIVERS) p->timeOver = 1;                       // bit 7
}

static void sprites(const CtSeqPic* p, Line* L, int line) {
  memset(L->objPix, 0, sizeof L->objPix);
  if (L->blank) return;
  int tiles = 0, over;
  uint8_t list[CT_OBJ_ALL];
  const int found = spritesOnLine(p, L->objSize, L->oamIndex, line, CtObjLineMax(), list, &over);
  for (int i = found; i > 0; i--) {
    const int idx = list[i - 1], size = spriteSize(p, L->objSize, idx), x = spriteX(p, idx);
    uint8_t y = (uint8_t)(p->oam[idx] >> 8), row = (uint8_t)(line - y);
    uint16_t at = p->oam[idx + 1];
    int tile = at & 0xFF, pal = (at & 0xE00) >> 9, hf = (at & 0x4000) != 0;
    if (at & 0x8000) row = (uint8_t)(size - 1 - row);
    for (int col = 0; col < size; col += 8) {
      if (!sliverShows(col + x)) continue;
      if (++tiles > CtObjSliverMax()) break;
      int uc = hf ? size - 1 - col : col;
      uint8_t t = (uint8_t)((((tile >> 4) + (row / 8)) << 4) | (((tile & 0xF) + (uc / 8)) & 0xF));
      int base = (at & 0x100) ? L->objAdr2 : L->objAdr1;
      uint16_t p1 = p->vram[(base + t * 16 + (row & 7)) & 0x7FFF], p2 = p->vram[(base + t * 16 + 8 + (row & 7)) & 0x7FFF];
      for (int px = 0; px < 8; px++) {
        int sh = hf ? px : 7 - px;
        int v = ((p1 >> sh) & 1) | (((p1 >> (8 + sh)) & 1) << 1) | (((p2 >> sh) & 1) << 2) | (((p2 >> (8 + sh)) & 1) << 3);
        int sc = col + x + px;
        if (v && sc >= 0 && sc < 256) { L->objPix[sc] = (uint8_t)(0x80 + 16 * pal + v); L->objPri[sc] = (uint8_t)((at & 0x3000) >> 12); }
      }
    }
    if (tiles > CtObjSliverMax()) break;
  }
}

static int bgPixel(const CtSeqPic* p, const Line* L, int x, int y, int layer, int pri) {
  int wideT = L->big[layer] || L->mode == 5 || L->mode == 6;
  int bx = wideT ? 4 : 3, hx = wideT ? 0x200 : 0x100, by = L->big[layer] ? 4 : 3, hy = L->big[layer] ? 0x200 : 0x100;
  unsigned ta = (unsigned)L->map[layer] + ((((unsigned)y >> by) & 0x1F) << 5 | (((unsigned)x >> bx) & 0x1F));
  if ((x & hx) && L->wide[layer]) ta += 0x400;
  if ((y & hy) && L->high[layer]) ta += L->wide[layer] ? 0x800 : 0x400;
  uint16_t tile = p->vram[ta & 0x7FFF];
  if (((tile & 0x2000) != 0) != pri) return 0;
  int pal = (tile & 0x1C00) >> 10;
  int row = (tile & 0x8000) ? 7 - (y & 7) : (y & 7), col = (tile & 0x4000) ? (x & 7) : 7 - (x & 7);
  int tn = tile & 0x3FF;
  if (wideT && (((x & 8) != 0) ^ ((tile & 0x4000) != 0))) tn += 1;
  if (L->big[layer] && (((y & 8) != 0) ^ ((tile & 0x8000) != 0))) tn += 0x10;
  int depth = kDepth[L->mode][layer];
  if (L->mode == 0) pal += 8 * layer;
  unsigned base = (unsigned)L->chr[layer] + (unsigned)((tn & 0x3FF) * 4 * depth);
  uint16_t a = p->vram[(base + row) & 0x7FFF];
  int v = ((a >> col) & 1) | (((a >> (8 + col)) & 1) << 1), size = 4;
  if (depth > 2) {
    size = 16; uint16_t b = p->vram[(base + 8 + row) & 0x7FFF];
    v |= (((b >> col) & 1) << 2) | (((b >> (8 + col)) & 1) << 3);
  }
  if (depth > 4) {
    size = 256; uint16_t c = p->vram[(base + 16 + row) & 0x7FFF], d = p->vram[(base + 24 + row) & 0x7FFF];
    v |= (((c >> col) & 1) << 4) | (((c >> (8 + col)) & 1) << 5) | (((d >> col) & 1) << 6) | (((d >> (8 + col)) & 1) << 7);
  }
  return v ? size * pal + v : 0;
}

static uint16_t optValue(const CtSeqPic* p, const Line* L, int col, int row) {
  int x = col * 8 + p->hofs[2], y = row * 8 + p->vofs[2];
  int bits = L->big[2] ? 4 : 3, hb = L->big[2] ? 0x200 : 0x100;
  unsigned ta = (unsigned)L->map[2] + ((((unsigned)y >> bits) & 0x1F) << 5 | (((unsigned)x >> bits) & 0x1F));
  if ((x & hb) && L->wide[2]) ta += 0x400;
  if ((y & hb) && L->high[2]) ta += L->wide[2] ? 0x800 : 0x400;
  return p->vram[ta & 0x7FFF];
}
static void opt(const CtSeqPic* p, const Line* L, int layer, int* lx, int* ly) {   // offset per tile (modes 2, 4, 6)
  int x = *lx, y = *ly, column;
  if (L->mode == 6) column = ((x - (x & 0xF)) - ((p->hofs[layer] * 2) & 0xFFF0)) >> 4;
  else column = ((x - (x & 7)) - (p->hofs[layer] & 0xFFF8)) >> 3;
  if (column <= 0) return;
  int valid = layer == 0 ? 0x2000 : 0x4000;
  uint16_t h = optValue(p, L, column - 1, 0), v = 0;
  if (L->mode == 4) { if (h & 0x8000) { v = h; h = 0; } }
  else v = optValue(p, L, column - 1, 1);
  if (L->mode == 6) { if (h & valid) *lx = (((h & 0x3F8) + (column * 8)) * 2) | (x & 0xF); }
  else if (h & valid) *lx = ((h & 0x3F8) + (column * 8)) | (x & 7);
  if (v & valid) *ly = (v & 0x3FF) + (y - p->vofs[layer]);
}

// Offset per tile past the screen's edge (mode 2; the widescreen mod): the offsets row is read past the 32 columns as the
// hardware reads it in the middle, at the column's place in BG3's map (which wraps at 32 entries), so a wave scrolled
// through BG3's hofs (entry 3's FF 23, the attract's FF 63) goes on into the sides. x is the screen column, y the line;
// *mx / *my the layer's place (unwrapped, as g_seqPicArt takes it). Returns 1 when an offset applied.
static int floorDiv8(int v) { return v >= 0 ? v / 8 : -((7 - v) / 8); }
static int optSigned(uint16_t v) { int s = v & 0x3FF; return s >= 512 ? s - 1024 : s; }
static int optSide(const CtSeqPic* p, const Line* L, int layer, int x, int y, int* mx, int* my) {
  int hs = p->hofs[layer] & 0x3FF, valid = layer == 0 ? 0x2000 : 0x4000, done = 0;
  int column = floorDiv8(x + (hs & 7));
  uint16_t h = optValue(p, L, column - 1, 0), v = optValue(p, L, column - 1, 1);
  if (h & valid) { *mx = (optSigned(h) & ~7) + column * 8 + ((x + hs) & 7); done = 1; }
  if (v & valid) { *my = (optSigned(v) + y) & 0x3FF; done = 1; }
  return done;
}

static void m7Start(const CtSeqPic* p, Line* L, int y) {
  int h = ((int16_t)(p->m7[6] << 3)) >> 3, v = ((int16_t)(p->m7[7] << 3)) >> 3;
  int xc = ((int16_t)(p->m7[4] << 3)) >> 3, yc = ((int16_t)(p->m7[5] << 3)) >> 3;
  int ch = h - xc, cv = v - yc;
  ch = (ch & 0x2000) ? (ch | ~1023) : (ch & 1023);
  cv = (cv & 0x2000) ? (cv | ~1023) : (cv & 1023);
  if (L->mosaicOn[0] && L->mosaic > 1) y -= (y - p->mosaicStart) % L->mosaic;
  int ry = L->m7yflip ? 255 - y : y;                                   // (0-255 on the screen's lines; past them, a taller picture's)
  if (L->m7Fine) {                                                     // (the frames between: the centre and the scroll part
    const int chF = ch * 256 + L->m7Part[2] - L->m7Part[0], cvF = cv * 256 + L->m7Part[3] - L->m7Part[1];   // of the way,
    const long long a = p->m7[0], b = p->m7[1], c = p->m7[2], d = p->m7[3];                                 // in 1/256)
    L->m7sx = (int)((a * chF + b * cvF) >> 8) + p->m7[1] * ry + (xc << 8) + L->m7Part[0];
    L->m7sy = (int)((c * chF + d * cvF) >> 8) + p->m7[3] * ry + (yc << 8) + L->m7Part[1];
    return;
  }
  L->m7sx = ((p->m7[0] * ch) & ~63) + ((p->m7[1] * ry) & ~63) + ((p->m7[1] * cv) & ~63) + (xc << 8);
  L->m7sy = ((p->m7[2] * ch) & ~63) + ((p->m7[3] * ry) & ~63) + ((p->m7[3] * cv) & ~63) + (yc << 8);
}
static int m7Pixel(const CtSeqPic* p, const Line* L, int x, int layer, int pri) {
  int rx = L->m7xflip ? 255 - x : x;
  int xp = (L->m7sx + p->m7[0] * rx) >> 8, yp = (L->m7sy + p->m7[2] * rx) >> 8;
  int out = xp < 0 || xp >= 1024 || yp < 0 || yp >= 1024;
  xp &= 0x3FF; yp &= 0x3FF;
  if (!L->m7large) out = 0;
  uint8_t tile = out ? 0 : (uint8_t)(p->vram[(yp >> 3) * 128 + (xp >> 3)] & 0xFF);
  uint8_t px = out && !L->m7fill ? 0 : (uint8_t)(p->vram[tile * 64 + (yp & 7) * 8 + (xp & 7)] >> 8);
  if (layer == 1) { if (((px & 0x80) != 0) != pri) return 0; return px & 0x7F; }
  return px;
}

// One BG layer's pixel at x of the line (y), at the priority cp: the stage's art, offset per tile, mode 7, the fetch.
static int bgLayer(const CtSeqPic* p, const Line* L, int x, int y, int cl, int cp, int sub) {
  int px = 0;
  int lx = x, ly = y;
  if (L->mosaicOn[cl] && L->mosaic > 1) { lx -= lx % L->mosaic; ly -= (ly - p->mosaicStart) % L->mosaic; }
  int art = -1, artOn = g_seqPicArt && g_seqPicWideSide > 0 && L->mode < 5, optOut = 0, amx = 0, amy = 0;
  if (artOn) {                                                       // (a stage's art past its edge, a mod)
    int hs = p->hofs[cl] & 0x3FF;
    if (hs >= 512) hs -= 1024;
    amx = lx + hs; amy = (ly + p->vofs[cl]) & 0x3FF;
    if ((x < 0 || x > 255) && L->mode == 2) optOut = optSide(p, L, cl, x, ly, &amx, &amy);
    art = g_seqPicArt(p, cl, &amx, amy, cp);
    lx = amx - hs;                                                  // (it may send the layer to another of its places)
  }
  if (art >= 0) px = art;
  else if (optOut) px = bgPixel(p, L, amx & 0x3FF, amy & 0x3FF, cl, cp);
  else if (L->mode == 7) px = m7Pixel(p, L, lx, cl, cp);
  else {
    lx += p->hofs[cl];
    if (L->mode == 5 || L->mode == 6) { lx *= 2; lx += (sub || L->mosaicOn[cl]) ? 0 : 1; }
    ly += p->vofs[cl];
    if ((L->mode == 2 || L->mode == 4 || L->mode == 6) && !(artOn && (x < 0 || x > 255))) opt(p, L, cl, &lx, &ly);
    px = bgPixel(p, L, lx & 0x3FF, ly & 0x3FF, cl, cp);
  }
  return px;
}
// The texture past the screen, at the picture's column and row (row 0 is line 1).
static int tunnelRay(const CtSeqPicTunnel* t, int col, int row) {
  const int dx = col < 128 ? 127 - col : col - 128, dy = row < 112 ? 111 - row : row - 112;
  return dx < CT_SEQ_TUNNEL_W && dy < CT_SEQ_TUNNEL_H ? t->rays[dy][dx] : 0;
}
// The colour of one screen (main or sub) at x: the first opaque layer in the mode's order; returns its layer (0-3 a BG, 4 an
// OBJ of palettes 4-7, 6 one of palettes 0-3, 5 the backdrop).
static int pixel(const CtSeqPic* p, const Line* L, int x, int y, int sub, int* rr, int* gg, int* bb) {
  int layer = 5, px = 0;
  for (int i = 0; i < kCount[L->actMode]; i++) {
    int cl = kLayers[L->actMode][i], cp = kPrio[L->actMode][i];
    int on = sub ? L->sub[cl] && (!L->subWin[cl] || !winState(p, L, cl, x))
                 : L->main[cl] && (!L->mainWin[cl] || !winState(p, L, cl, x));
    if ((x < 0 || x > 255 || y < 1 || y > 224) && (g_seqPicWideSkip >> cl & 1) && (!g_seqPicWideSkipModes || (g_seqPicWideSkipModes >> L->mode & 1)))
      on = 0;                                                          // (a scene layer: no copy of it in the sides, nor
                                                                       //  past the top and bottom)
    if (!on) continue;
    if (cl < 4) {
      px = bgLayer(p, L, x, y, cl, cp, sub);
    } else {                                                           // (a widescreen column has no sprite: ppu.c's rule;
      if (x >= 0 && x <= 255 && y >= 1 && y <= 224) px = L->objPri[x] == cp ? L->objPix[x] : 0;   // the sub screen's texture)
      else px = sub && !L->main[4] && g_seqPicTunnel ? tunnelRay(g_seqPicTunnel, x, y - 1) : 0;
    }
    if (px > 0) { layer = cl; break; }
  }
  if (px >= 0x10000) {                                                // (a stage's art in direct colour: BGR15)
    *rr = px & 0x1F; *gg = (px >> 5) & 0x1F; *bb = (px >> 10) & 0x1F;
  } else if (L->direct && layer < 4 && kDepth[L->actMode][layer] == 8) {
    *rr = ((px & 7) << 2) | ((px & 0x100) >> 7); *gg = ((px & 0x38) >> 1) | ((px & 0x200) >> 8); *bb = ((px & 0xC0) >> 3) | ((px & 0x400) >> 8);
  } else {
    uint16_t c = p->cgram[px & 0xFF];
    *rr = c & 0x1F; *gg = (c >> 5) & 0x1F; *bb = (c >> 10) & 0x1F;
  }
  if (layer == 4 && px < 0xC0) layer = 6;
  return layer;
}

static void shade(CtSeqPic* p, Line* L, int x, int line, uint8_t* o);
// What a line's pixels start from, under its registers: the layers' setup, its sprites, mode 7's start.
static void linePrep(const CtSeqPic* p, Line* L, int line) {
  decode(p, L);
  L->m7Fine = 0; L->fixFine = 0;
  if (p->r[0x33] & 0x0B) {                                             // pseudo-hires / interlace / overscan
    static int said = 0;
    if (!said) { said = 1; fprintf(stderr, "seqpic: SETINI $%02X asks for hires / interlace -- drawn as the plain picture\n", p->r[0x33]); }
  }
  sprites(p, L, line - 1);
  if (L->mode == 7) m7Start(p, L, line);
}
// The taller picture's extra lines (a mod, the display's picture: seq_pic.h g_seqPicTallTop): above line 1 and below line
// 224, the layers at their own place past the screen's top and bottom, under the nearest line's registers (its scroll, mode,
// windows, colour math and brightness -- what an HDMA table set for it), as wide as the sides; no sprite, as in the sides
// (but a sub-screen texture, g_seqPicTunnel).
static void tallRows(CtSeqPic* p, const Line* L, int line) {
  const int side = g_seqPicWideOut ? g_seqPicWideSide : 0, w = 256 + 2 * side;
  const int n = line == 1 ? g_seqPicTallTop : g_seqPicTallBottom;
  Line B = *L; memset(B.objPix, 0, sizeof B.objPix);
  for (int r = 0; r < n; r++) {
    const int y = line == 1 ? r - n + 1 : 225 + r;                       // (the line it would be: <= 0 above, >= 225 below)
    uint8_t* row = g_seqPicTallOut + (size_t)(line == 1 ? r : g_seqPicTallTop + r) * w * 3;
    if (g_seqPicTunnel) {                                                // (the tunnel goes on: its own scale, its disc)
      const int fromCentre = y - 1 < 112 ? 112 - y : y - 113;
      if (fromCentre < CT_SEQ_TUNNEL_H) p->m7[0] = p->m7[3] = g_seqPicTunnel->scale[fromCentre];
      if (L->discRadius > 0) discEdges(p->r, L->discRadius, y - 1);
    }
    if (B.mode == 7) m7Start(p, &B, y);
    for (int x = -side; x < 256 + side; x++) shade(p, &B, x, y, row + (x + side) * 3);
  }
}
static void linePixels(CtSeqPic* p, Line* L, int line, uint8_t* out) {
  for (int x = 0; x < 256; x++) shade(p, L, x, line, out + x * 3);
  if (g_seqPicWideSide > 0 && g_seqPicWideOut && line >= 1 && line <= 224) {   // the widescreen's sides (a mod)
    uint8_t* row = g_seqPicWideOut + (size_t)(line - 1) * (256 + 2 * g_seqPicWideSide) * 3;
    for (int c = 0; c < g_seqPicWideSide; c++) {
      shade(p, L, c - g_seqPicWideSide, line, row + c * 3);
      shade(p, L, 256 + c, line, row + (g_seqPicWideSide + 256 + c) * 3);
    }
  }
  if (g_seqPicTallOut && ((line == 1 && g_seqPicTallTop > 0) || (line == 224 && g_seqPicTallBottom > 0)))
    tallRows(p, L, line);                                              // (the taller picture's lines past the edges, a mod)
}
// One column of the line: the main screen, the colour window's clip, the colour math, the brightness.
static void shade(CtSeqPic* p, Line* L, int x, int line, uint8_t* o) {
  {
    int r = 0, g = 0, b = 0;
    if (!L->blank) {
      int ml = pixel(p, L, x, line, 0, &r, &g, &b);
      int cw = winState(p, L, 5, x);
      if (L->clip == 3 || (L->clip == 2 && cw) || (L->clip == 1 && !cw)) r = g = b = 0;
      int sl = 5, r2 = 0, g2 = 0, b2 = 0;
      int math = ml < 6 && L->math[ml] && !(L->prevent == 3 || (L->prevent == 2 && cw) || (L->prevent == 1 && !cw));
      if (math && L->addSub) sl = pixel(p, L, x, line, 1, &r2, &g2, &b2);
      if (math && L->fixFine && !(L->addSub && sl != 5)) {
        // (the frames between, a mod) the fixed colour part of the way: each channel's sum taken at the two whole
        // steps either side and its shade blended by the fraction, so the whole step draws as the plain sum below
        const int c[3] = { r, g, b }, half = L->half && (sl != 5 || !L->addSub);
        for (int i = 0; i < 3; i++) {
          int v[2];
          for (int j = 0; j < 2; j++) {
            int f = L->fixLo[i] + j; if (f > 31) f = 31;
            int s = L->subtract ? c[i] - f : c[i] + f;
            if (half) s >>= 1;
            v[j] = L->lum[s > 31 ? 31 : s < 0 ? 0 : s];
          }
          o[i] = (uint8_t)(v[0] + (((v[1] - v[0]) * L->fixFrac[i] + 128) >> 8));
        }
        return;
      }
      if (math) {
        int useSub = L->addSub && sl != 5;
        int dr = useSub ? r2 : p->fix[0], dg = useSub ? g2 : p->fix[1], db = useSub ? b2 : p->fix[2];
        if (L->subtract) { r -= dr; g -= dg; b -= db; } else { r += dr; g += dg; b += db; }
        if (L->half && (sl != 5 || !L->addSub)) { r >>= 1; g >>= 1; b >>= 1; }
        r = r > 31 ? 31 : r < 0 ? 0 : r; g = g > 31 ? 31 : g < 0 ? 0 : g; b = b > 31 ? 31 : b < 0 ? 0 : b;
      }
    }
    o[0] = L->lum[r]; o[1] = L->lum[g]; o[2] = L->lum[b];
  }
}

// ---- HDMA: the hardware's walk over the stage's tables (the init at the frame's start, a transfer at each line's end) ----
static const uint8_t kBOff[8][4] = { {0,0,0,0}, {0,1,0,1}, {0,0,0,0}, {0,0,1,1}, {0,1,2,3}, {0,1,0,1}, {0,0,0,0}, {0,0,1,1} };
static const uint8_t kLen[8] = { 1, 2, 2, 4, 4, 4, 2, 4 };
typedef struct { uint16_t table, size; uint8_t rep, doTransfer, done; } Walk;

static void hdmaInit(const CtSeqPicHdma ch[8], uint8_t en, Walk* w, CtSeqPicRead rd, void* ctx) {
  for (int i = 0; i < 8; i++) {
    w[i].doTransfer = 0; w[i].done = 0;
    if (!((en >> i) & 1)) continue;
    w[i].table = ch[i].aAdr;
    w[i].rep = rd(ctx, ((uint32_t)ch[i].aBank << 16) | w[i].table++);
    if (!w[i].rep) w[i].done = 1;
    if (ch[i].dmap & 0x40) {
      w[i].size = rd(ctx, ((uint32_t)ch[i].aBank << 16) | w[i].table++);
      w[i].size |= (uint16_t)(rd(ctx, ((uint32_t)ch[i].aBank << 16) | w[i].table++) << 8);
    }
    w[i].doTransfer = 1;
  }
}
static void hdmaRun(CtFrameStageLines* out, const CtSeqPicHdma ch[8], uint8_t en, Walk* w, CtSeqPicRead rd, void* ctx, int line) {
  int any = 0, last = 0;
  for (int i = 0; i < 8; i++) if ((en >> i) & 1) { any = 1; if (!w[i].done) last = i; }
  if (!any) return;
  for (int i = 0; i < 8; i++) {
    if (!((en >> i) & 1) || w[i].done || !w[i].doTransfer) continue;
    int m = ch[i].dmap & 7;
    for (int j = 0; j < kLen[m]; j++) {
      uint8_t v = (ch[i].dmap & 0x40) ? rd(ctx, ((uint32_t)ch[i].indBank << 16) | w[i].size++)
                                      : rd(ctx, ((uint32_t)ch[i].aBank << 16) | w[i].table++);
      uint8_t b = (uint8_t)(ch[i].bAdr + kBOff[m][j]);
      if (b < 0x40) { const int k = out->n[line]++; out->reg[line][k] = b; out->val[line][k] = v; }
    }
  }
  for (int i = 0; i < 8; i++) {
    if (!((en >> i) & 1) || w[i].done) continue;
    w[i].rep--;
    w[i].doTransfer = (w[i].rep & 0x80) != 0;
    uint8_t next = rd(ctx, ((uint32_t)ch[i].aBank << 16) | w[i].table);
    if ((w[i].rep & 0x7F) == 0) {
      w[i].rep = next; w[i].table++;
      if (ch[i].dmap & 0x40) {
        if (w[i].rep == 0 && i == last) w[i].size = 0;
        else w[i].size = rd(ctx, ((uint32_t)ch[i].aBank << 16) | w[i].table++);
        w[i].size |= (uint16_t)(rd(ctx, ((uint32_t)ch[i].aBank << 16) | w[i].table++) << 8);
      }
      if (!w[i].rep) w[i].done = 1;
      w[i].doTransfer = 1;
    }
  }
}
// The tables, read once: nothing after this reads the WRAM. HDMA cannot write it, so what one line's transfer hands out does not
// depend on the lines before having been drawn.
void CtSeqPicLinesFill(CtFrameStageLines* out, const CtSeqPicHdma ch[8], uint8_t en, CtSeqPicRead rd, void* ctx) {
  Walk w[8];
  memset(w, 0, sizeof w); memset(out->n, 0, sizeof out->n);
  hdmaInit(ch, en, w, rd, ctx);
  for (int line = 0; line <= 224; line++) hdmaRun(out, ch, en, w, rd, ctx, line);
}
// One line's transfer, from the record.
static void lineWrites(CtSeqPic* p, const CtFrameStageLines* t, int line) {
  for (int k = 0; k < t->n[line]; k++) CtSeqPicWrite(p, t->reg[line][k], t->val[line][k], line);
}

// The record of a frame (the frames between, a mod): each line's registers as the line was drawn, and the sprites.
CtSeqPicRec* g_seqPicRec = NULL;
static void recLine(const CtSeqPic* p, CtSeqPicRecLine* q) {
  memcpy(q->r, p->r, sizeof p->r); memcpy(q->hofs, p->hofs, sizeof p->hofs);
  memcpy(q->vofs, p->vofs, sizeof p->vofs); memcpy(q->m7, p->m7, sizeof p->m7);
  memcpy(q->fix, p->fix, sizeof p->fix); q->mosaicStart = p->mosaicStart; q->oamAdr = p->oamAdr;
}
static void regsPut(CtSeqPic* q, const CtSeqPicRecLine* g) {
  memcpy(q->r, g->r, sizeof q->r); memcpy(q->hofs, g->hofs, sizeof q->hofs);
  memcpy(q->vofs, g->vofs, sizeof q->vofs); memcpy(q->m7, g->m7, sizeof q->m7);
  memcpy(q->fix, g->fix, sizeof q->fix); q->mosaicStart = g->mosaicStart; q->oamAdr = g->oamAdr;
}
void CtSeqPicStep(CtSeqPic* p, const CtFrameStageLines* t, CtSeqPicWalked* walked) {
  walked->blankFrom = 224;
  p->mosaicStart = 1;                                                  // (the frame's start: a vblank write counts from line 1)
  p->rangeOver = p->timeOver = 0;                                      // (and the sprite flags cleared: ppu.c handleFrameStart)
  recLine(p, &walked->line[0]);
  if (t) lineWrites(p, t, 0);
  for (int line = 1; line <= 224; line++) {
    spriteFlags(p, line - 1);
    recLine(p, &walked->line[line]);
    if (t) lineWrites(p, t, line);
  }
  if (!(p->r[0x00] & 0x80)) { p->oamAdr = p->oamAdrWritten; p->oamInHigh = p->oamInHighWritten; p->oamSecond = 0; }   // the vblank
}
// The pixels of the walked lines, up to `workers` lines at once, each worker on its own copy of the picture (the memories
// copied once a frame, a line's registers before its pixels). HDMA writes registers only (no data port), so the memories
// after the walk are every line's. rgb NULL: only the mods' own buffers are written.
static void linesDraw(const CtSeqPic* p, Line* Ls, const CtSeqPicRecLine* regs, uint8_t* rgb, int workers) {
  enum { kMaxWorkers = 64 };
  static CtSeqPic* copies[kMaxWorkers];
  static CtSeqPic one;                                                 // (the first worker's: always there)
  static uint8_t scratch[256 * 3];
  if (workers > kMaxWorkers) workers = kMaxWorkers;
  copies[0] = &one;
  for (int k = 0; k < workers; k++) {
    if (!copies[k] && !(copies[k] = (CtSeqPic*)malloc(sizeof(CtSeqPic)))) { workers = k; break; }
    memcpy(copies[k], p, sizeof(CtSeqPic));
  }
  int line;
  #pragma omp parallel for schedule(dynamic, 4) num_threads(workers) if(workers > 1)
  for (line = 1; line <= 224; line++) {
    int k = 0;
#ifdef _OPENMP
    k = omp_get_thread_num();
#endif
    CtSeqPic* q = copies[k];
    regsPut(q, &regs[line]);
    linePixels(q, &Ls[line], line, rgb ? rgb + (size_t)(line - 1) * 256 * 3 : scratch);
  }
}

static int everyCore(void) {
#ifdef _OPENMP
  return omp_get_max_threads();
#else
  return 1;
#endif
}

void CtSeqPicDraw(const CtSeqPic* p, const CtSeqPicWalked* walked, uint8_t* rgb) {
  static Line Ls[225]; static CtSeqPic q;                              // (q: the memories, under each line's registers in turn)
  if (g_seqPicRec) {                                                   // (the frames between, a mod: what this frame drew from)
    CtSeqPicRec* rc = g_seqPicRec;
    rc->valid = rgb != NULL; rc->side = g_seqPicWideOut ? g_seqPicWideSide : 0; rc->skip = g_seqPicWideSkip;
    rc->skipModes = g_seqPicWideSkipModes; rc->tunnel = g_seqPicTunnel; rc->art = g_seqPicWideSide > 0 ? g_seqPicArt : NULL;
    memcpy(rc->line, walked->line, sizeof rc->line);
    memcpy(rc->oam, p->oam, sizeof p->oam); memcpy(rc->highOam, p->highOam, sizeof p->highOam);
  }
  const int sides = g_seqPicWideSide > 0 && g_seqPicWideOut, art = g_seqPicArt && g_seqPicWideSide > 0;
  if (!rgb && !sides && !g_seqPicTallOut) return;
  memcpy(&q, p, sizeof q);
  if (art) { int z = 0; regsPut(&q, &walked->line[0]); g_seqPicArt(&q, -1, &z, 0, 0); }   // (the scene adjustments' art: a new frame, a mod)
  for (int line = 1; line <= 224; line++) {
    regsPut(&q, &walked->line[line]);
    linePrep(&q, &Ls[line], line);
    if (art) { int z = line; g_seqPicArt(&q, -2, &z, 0, 0); }          // (the art sees the line's registers in order)
  }
  if (g_seqPicTunnel) Ls[1].discRadius = Ls[224].discRadius = discRadius(walked->line);   // (the taller picture's lines)
  linesDraw(p, Ls, walked->line, rgb, sides && rgb ? everyCore() : 1); // (every core for the widescreen's picture, a mod)
  if (walked->blankFrom < 224) {                                       // (it runs on below the picture; the sides keep their lines)
    const size_t tallRow = (size_t)(256 + (sides ? 2 * g_seqPicWideSide : 0)) * 3;
    if (rgb) memset(rgb + (size_t)walked->blankFrom * 256 * 3, 0, (size_t)(224 - walked->blankFrom) * 256 * 3);
    if (g_seqPicTallOut) memset(g_seqPicTallOut + g_seqPicTallTop * tallRow, 0, g_seqPicTallBottom * tallRow);
  }
}

// ---- The frames between (a mod; seq_pic.h) ----
static int wrapDiff(int c, int p, int bits) { int m = (1 << bits) - 1, d = (c - p) & m; return d > (m >> 1) ? d - m - 1 : d; }
static int lerpBack(int d, int t) { int n = d * (256 - t); return n >= 0 ? (n + 128) >> 8 : -((-n + 128) >> 8); }   // what is left to go
long g_seqPicBetweenStat[3];
int g_seqPicBetweenPics, g_seqPicBetweenWhole, g_seqPicBetweenFixStill;
int g_seqPicBetweenReach = 32;
static int floorDiv(int a, int k) { return a >= 0 ? a / k : -((-a + k - 1) / k); }
// The frame of `cur` at t / 256 of the way from `prev`, the places counted in 1 / k of a pixel: the picture's sub-sample
// (fx, fy) of each pixel (0..k-1 across and down) -- a layer scrolled V / k pixels shows, at that sub-sample, the whole-pixel
// scroll floor((V + fx) / k); a sprite at P / k pixels stands at ceil((P - fx) / k). k = 1 is the whole-pixel frame. With
// `sig`, the places it drew from (every line's registers and the sprites) as a hash; `out` NULL draws nothing.
static int betweenAt(const CtSeqPic* p, const CtSeqPicRec* cur, const CtSeqPicRec* prev, int t, int k, int fx, int fy,
                     uint8_t* out, uint64_t* sig) {
  static CtSeqPic* q; static Line Ls[225]; static CtSeqPicRecLine regs[225];
  static uint8_t mid[224 * 256 * 3];
  if (!cur || !cur->valid || (!out && !sig)) return 0;
  if (!q && !(q = (CtSeqPic*)malloc(sizeof *q))) return 0;
  if (!prev || !prev->valid || prev->side != cur->side || prev->art != cur->art) prev = NULL;
  if (t < 0) t = 0; if (t > 256) t = 256;
  const int reach = g_seqPicBetweenReach;
  memcpy(q, p, sizeof *q);
  memcpy(q->oam, cur->oam, sizeof q->oam); memcpy(q->highOam, cur->highOam, sizeof q->highOam);
  if (prev && t < 256) {
    for (int i = 0; i < 128; i++) {                                    // a sprite: the same entry, the same cell, a step away
      int hc = (cur->highOam[i >> 2] >> ((i & 3) * 2)) & 3, hp = (prev->highOam[i >> 2] >> ((i & 3) * 2)) & 3;
      if (cur->oam[i * 2 + 1] != prev->oam[i * 2 + 1] || (hc & 2) != (hp & 2)) continue;
      int xc = (cur->oam[i * 2] & 0xFF) | ((hc & 1) << 8), xp = (prev->oam[i * 2] & 0xFF) | ((hp & 1) << 8);
      int yc = cur->oam[i * 2] >> 8, yp = prev->oam[i * 2] >> 8;
      if (yc >= 224 && yc < 240) continue;                             // (parked under the picture: not shown)
      if (yp >= 224 && yp < 240) continue;
      int dx = wrapDiff(xc, xp, 9), dy = wrapDiff(yc, yp, 8);
      if (!dx && !dy) continue;
      if (dx > reach || dx < -reach || dy > reach || dy < -reach) { g_seqPicBetweenStat[2]++; continue; }
      int x = floorDiv(xc * k - lerpBack(dx * k, t) - fx + k - 1, k) & 0x1FF, y = floorDiv(yc * k - lerpBack(dy * k, t) - fy + k - 1, k) & 0xFF;
      q->oam[i * 2] = (uint16_t)((y << 8) | (x & 0xFF));
      q->highOam[i >> 2] = (uint8_t)((q->highOam[i >> 2] & ~(1 << ((i & 3) * 2))) | ((x >> 8) << ((i & 3) * 2)));
    }
  }
  const int saveSide = g_seqPicWideSide, saveSkip = g_seqPicWideSkip, saveModes = g_seqPicWideSkipModes;
  const CtSeqPicTunnel* const saveTex = g_seqPicTunnel;
  uint8_t* const saveOut = g_seqPicWideOut; const CtSeqPicArtFn saveArt = g_seqPicArt; CtSeqPicRec* const saveRec = g_seqPicRec;
  uint8_t* const saveTall = g_seqPicTallOut; g_seqPicTallOut = NULL;   // (the extra lines stay the drawn frame's)
  double disc = 0;                                                     // (the tunnel's disc part of the way: a circle again)
  if (prev && cur->tunnel && t < 256 && discRadius(prev->line)) {
    disc = discRadius(cur->line);
    if (disc > 0) disc += (discRadius(prev->line) - disc) * (256 - t) / 256.0;
  }
  g_seqPicWideSide = cur->side; g_seqPicWideSkip = cur->skip; g_seqPicWideSkipModes = cur->skipModes;
  g_seqPicTunnel = cur->tunnel; g_seqPicWideOut = cur->side > 0 ? out : NULL; g_seqPicArt = cur->art; g_seqPicRec = NULL;
  for (int line = 1; line <= 224; line++) {
    CtSeqPicRecLine g = cur->line[line];
    const CtSeqPicRecLine* h = prev ? &prev->line[line] : NULL;
    int bri256 = -1, m7Part[4] = { 0, 0, 0, 0 }, fix256[3] = { -1, -1, -1 };                                                   // (the brightness part of the way: a fade's step)
    // the same picture on this line in both frames (the mode, the layers' maps and art, the screens): only then is a
    // register's change a movement
    if (h && t < 256 && g.r[0x05] == h->r[0x05] && !memcmp(g.r + 0x07, h->r + 0x07, 6) && g.r[0x1A] == h->r[0x1A] &&
        g.r[0x2C] == h->r[0x2C] && g.r[0x2D] == h->r[0x2D] && !((g.r[0x00] | h->r[0x00]) & 0x80)) {
      int moved = 0, cut = 0;
      for (int i = 0; i < 4; i++) {                                    // the layers' scroll (10 bits)
        int dh = wrapDiff(g.hofs[i], h->hofs[i], 10), dv = wrapDiff(g.vofs[i], h->vofs[i], 10);
        if (dh > reach || dh < -reach || dv > reach || dv < -reach) { if (dh || dv) cut = 1; continue; }
        if (dh || dv) moved = 1;
        g.hofs[i] = (uint16_t)(floorDiv((g.hofs[i] & 0x3FF) * k - lerpBack(dh * k, t) + fx, k) & 0x3FF) | (g.hofs[i] & ~0x3FF);
        g.vofs[i] = (uint16_t)(floorDiv((g.vofs[i] & 0x3FF) * k - lerpBack(dv * k, t) + fy, k) & 0x3FF) | (g.vofs[i] & ~0x3FF);
      }
      if ((g.r[0x05] & 7) == 7) {                                      // mode 7: the matrix, its centre and its scroll (13 bits)
        int ok = 1, d[8];
        for (int i = 0; i < 8; i++) {
          d[i] = i < 4 ? g.m7[i] - h->m7[i] : wrapDiff(g.m7[i], h->m7[i], 13);
          int lim = i < 4 ? 0x100 : reach;
          if (d[i] > lim || d[i] < -lim) ok = 0;
        }
        if (ok) for (int i = 0; i < 8; i++) {
          if (d[i]) moved = 1;
          if (i >= 4 && d[i] && !g_seqPicBetweenWhole) {               // (the centre and the scroll finer than a step)
            const int F = g.m7[i] * 256 - lerpBack(d[i] * 256, t), w = floorDiv(F, 256);
            g.m7[i] = (int16_t)w; m7Part[i - 4] = F - w * 256;
          } else g.m7[i] = (int16_t)(g.m7[i] - lerpBack(d[i], t));
        }
        else cut = 1;
      }
      if (disc > 0) { moved = 1; discEdges(g.r, disc, line - 1); }
      else for (int i = 0x26; i <= 0x29; i++) {                        // the windows' edges
        int d = g.r[i] - h->r[i];
        if (d && d <= reach && d >= -reach) { moved = 1; g.r[i] = (uint8_t)(g.r[i] - lerpBack(d, t)); }
      }
      {                                                                // the screen's brightness (INIDISP's 4 bits): a fade
        const int bc = g.r[0x00] & 0x0F, bp = h->r[0x00] & 0x0F;      //  moves it a step a frame or so, drawn between
        if (bc != bp) { moved = 1; bri256 = bc * 256 - lerpBack((bc - bp) * 256, t); }
      }
      for (int i = 0; i < 3; i++)                                      // the fixed colour (COLDATA's 5 bits a channel): a
        if (g.fix[i] != h->fix[i] && !g_seqPicBetweenFixStill) {       //  tint or a flash moving a step or so, drawn between
          moved = 1; fix256[i] = g.fix[i] * 256 - lerpBack((g.fix[i] - h->fix[i]) * 256, t);
        }
      g_seqPicBetweenStat[cut ? 2 : moved ? 1 : 0]++;
    }
    regs[line] = g;
    regsPut(q, &g);
    linePrep(q, &Ls[line], line);
    if (bri256 >= 0)                                                   // (its channels at that brightness, finer than a step)
      for (int v = 0; v < 32; v++) Ls[line].lum[v] = (uint8_t)(((v << 3) | (v >> 2)) * bri256 / (15 * 256));
    if (fix256[0] >= 0 || fix256[1] >= 0 || fix256[2] >= 0) {         // (the fixed colour part of the way)
      Ls[line].fixFine = 1;
      for (int i = 0; i < 3; i++) {
        const int f = fix256[i] >= 0 ? fix256[i] : g.fix[i] * 256;
        Ls[line].fixLo[i] = f >> 8; Ls[line].fixFrac[i] = f & 0xFF;
      }
    }
    if (m7Part[0] | m7Part[1] | m7Part[2] | m7Part[3]) {             // (mode 7's centre and scroll part of the way)
      Ls[line].m7Fine = 1; memcpy(Ls[line].m7Part, m7Part, sizeof m7Part);
      if (Ls[line].mode == 7) m7Start(q, &Ls[line], line);
    }
    if (cur->art) { int z = line; cur->art(q, -2, &z, 0, 0); }         // (the art past the edge sees the line's registers, as in CtSeqPicDraw)
  }
  if (sig) {                                                          // (FNV-1a over the places)
    uint64_t hsh = 1469598103934665603ull;
    const uint8_t* parts[3] = { (const uint8_t*)(regs + 1), (const uint8_t*)q->oam, q->highOam };
    const size_t lens[3] = { sizeof regs[0] * 224, sizeof q->oam, sizeof q->highOam };
    for (int j = 0; j < 3; j++) for (size_t i = 0; i < lens[j]; i++) hsh = (hsh ^ parts[j][i]) * 1099511628211ull;
    *sig = hsh;
  }
  if (out) {
    linesDraw(q, Ls, regs, mid, everyCore());
    const int W = 256 + 2 * cur->side;
    for (int y = 0; y < 224; y++) memcpy(out + ((size_t)y * W + cur->side) * 3, mid + (size_t)y * 256 * 3, 256 * 3);
  }
  if (cur->art)                                                        // (what the art keeps from the lines: the frame's again)
    for (int line = 1; line <= 224; line++) { int z = line; regsPut(q, &cur->line[line]); cur->art(q, -2, &z, 0, 0); }
  g_seqPicWideSide = saveSide; g_seqPicWideSkip = saveSkip; g_seqPicWideSkipModes = saveModes; g_seqPicTunnel = saveTex;
  g_seqPicWideOut = saveOut; g_seqPicArt = saveArt; g_seqPicRec = saveRec; g_seqPicTallOut = saveTall;
  return 1;
}
int CtSeqPicBetween(const CtSeqPic* p, const CtSeqPicRec* cur, const CtSeqPicRec* prev, int t, uint8_t* out) {
  return betweenAt(p, cur, prev, t, 1, 0, 0, out, NULL);
}
int CtSeqPicBetweenK(const CtSeqPic* p, const CtSeqPicRec* cur, const CtSeqPicRec* prev, int t, int k, uint8_t* out) {
  enum { KMAX = 4 };
  static uint8_t* pics[KMAX * KMAX]; static size_t picN;
  if (!cur || !cur->valid || !out || k < 1 || k > KMAX) return 0;
  const int W = 256 + 2 * cur->side; const size_t n = (size_t)W * 224 * 3;
  if (picN < n) {
    picN = 0;
    for (int i = 0; i < KMAX * KMAX; i++) { free(pics[i]); if (!(pics[i] = (uint8_t*)malloc(n))) return 0; }
    picN = n;
  }
  // the sub-samples that stand every line and sprite at the same whole-pixel places draw one picture (a pan of one layer
  // a / k of a pixel along: two pictures across, the columns before k - a and from it)
  int cls[KMAX * KMAX], nd = 0; uint64_t sigs[KMAX * KMAX];
  long stat[3];
  for (int i = 0; i < k * k; i++) {
    uint64_t sg = 0;
    if (!betweenAt(p, cur, prev, t, k, i % k, i / k, NULL, &sg)) return 0;
    if (!i) memcpy(stat, g_seqPicBetweenStat, sizeof stat);              // (the probe's counts: the frame's once)
    cls[i] = -1;
    for (int j = 0; j < nd; j++) if (sigs[j] == sg) { cls[i] = j; break; }
    if (cls[i] < 0) {
      if (!betweenAt(p, cur, prev, t, k, i % k, i / k, pics[nd], NULL)) return 0;
      sigs[nd] = sg; cls[i] = nd++;
    }
  }
  memcpy(g_seqPicBetweenStat, stat, sizeof stat);
  g_seqPicBetweenPics = nd;
  const size_t rowK = (size_t)W * k * 3;
  for (int y = 0; y < 224; y++)
    for (int fy = 0; fy < k; fy++) {
      uint8_t* o = out + ((size_t)y * k + fy) * rowK;
      for (int x = 0; x < W; x++)
        for (int fx = 0; fx < k; fx++) memcpy(o + ((size_t)x * k + fx) * 3, pics[cls[fy * k + fx]] + ((size_t)y * W + x) * 3, 3);
    }
  return 1;
}

// ---- A stage's data ports ----
static void vramPortWrite(CtSeqStagePic* sp, int high, uint8_t v) {
  if (sp->vmain & 0x0C) {
    static int said = 0;
    if (!said) { said = 1; fprintf(stderr, "seqpic: VMAIN $%02X remaps the VRAM address -- not modelled\n", sp->vmain); }
  }
  unsigned a = sp->vaddr & 0x7FFF;
  if (high) sp->p.vram[a] = (uint16_t)((sp->p.vram[a] & 0x00FF) | (v << 8));
  else sp->p.vram[a] = (uint16_t)((sp->p.vram[a] & 0xFF00) | v);
  int inc = (sp->vmain & 3) == 0 ? 1 : (sp->vmain & 3) == 1 ? 32 : 128;
  if (((sp->vmain & 0x80) != 0) == high) sp->vaddr = (uint16_t)(sp->vaddr + inc);
}
void CtSeqStagePicVramWrite(CtSeqStagePic* sp, int high, uint8_t v) { vramPortWrite(sp, high, v); }
void CtSeqStagePicDma(CtSeqStagePic* sp, const uint8_t* w, uint8_t dmap, uint8_t bbad, uint32_t src, unsigned n) {
  int mode = dmap & 7, fixed = (dmap & 0x08) != 0, step = (dmap & 0x10) ? -1 : 1;
  unsigned oamAdr = 0, second = 0; uint8_t buf = 0;                  // ($2102 = 0 and $2121 written just before, in every stage)
  for (unsigned i = 0, j = 0; i < n; i++, j = (j + 1) % kLen[mode]) {
    uint8_t v = w[src & 0x1FFFF];
    if (!fixed) src = (src & 0x10000) | ((src + (unsigned)step) & 0xFFFF);
    uint8_t b = (uint8_t)(bbad + kBOff[mode][j]);
    if (b == 0x18 || b == 0x19) vramPortWrite(sp, b == 0x19, v);
    else if (b == 0x22) {                                              // CGRAM: the low byte buffered, the pair on the high
      if (!second) buf = v; else sp->p.cgram[sp->cgadd++] = (uint16_t)((v << 8) | buf);
      second ^= 1;
    } else if (b == 0x04) {                                            // OAM: 256 words, then the 32 bytes of the high table
      CtSeqPicWrite(&sp->p, 0x04, v, 0);                                // (through the OAM address the stage set)
    } else {
      static int said = 0;
      if (!said) { said = 1; fprintf(stderr, "seqpic: a DMA to $21%02X -- not modelled\n", b); }
    }
  }
}
// $2139: the word the read buffer holds (filled when $2116/$2117 were written), then the buffer refilled from the port's address
// and the address stepped -- with VMAIN bit 7 clear, as on the low byte (ppu.c `case 0x39`). A DMA of mode 0 from $2139 reads the
// low byte n times, the first word twice.
void CtSeqStagePicVramRead(CtSeqStagePic* sp, uint8_t* w, uint32_t dst, unsigned n) {
  uint16_t bufw = sp->p.vram[sp->vaddr & 0x7FFF];
  int inc = (sp->vmain & 3) == 0 ? 1 : (sp->vmain & 3) == 1 ? 32 : 128;
  for (unsigned i = 0; i < n; i++) {
    w[(dst + i) & 0x1FFFF] = (uint8_t)bufw;
    if (!(sp->vmain & 0x80)) { bufw = sp->p.vram[sp->vaddr & 0x7FFF]; sp->vaddr = (uint16_t)(sp->vaddr + inc); }
  }
}
void CtSeqStagePicVramReadWords(CtSeqStagePic* sp, uint8_t* w, uint32_t dst, unsigned n) {
  uint16_t bufw = sp->p.vram[sp->vaddr & 0x7FFF];
  int inc = (sp->vmain & 3) == 0 ? 1 : (sp->vmain & 3) == 1 ? 32 : 128;
  for (unsigned i = 0; i < n; i++) {
    int hi = (int)(i & 1);
    w[(dst + i) & 0x1FFFF] = (uint8_t)(hi ? bufw >> 8 : bufw);
    if (hi == ((sp->vmain & 0x80) != 0)) { bufw = sp->p.vram[sp->vaddr & 0x7FFF]; sp->vaddr = (uint16_t)(sp->vaddr + inc); }
  }
}
static uint8_t stageRead(void* ctx, uint32_t adr) {
  const uint8_t* w = (const uint8_t*)ctx;
  uint8_t bank = (uint8_t)(adr >> 16);
  return w[(((uint32_t)bank & 1) << 16) | (adr & 0xFFFF)];
}
// CT_STAGELINES=1: how many frames were stepped from records the tables no longer give once the step is done (somebody wrote
// them meanwhile: the moment of the reading would matter), and how many from other records than the frame before (what reading
// them a frame early would get wrong).
static int linesSame(const CtFrameStageLines* a, const CtFrameStageLines* b) {
  if (memcmp(a->n, b->n, sizeof a->n)) return 0;
  for (int y = 0; y <= 224; y++) if (memcmp(a->reg[y], b->reg[y], a->n[y]) || memcmp(a->val[y], b->val[y], a->n[y])) return 0;
  return 1;
}
static long ckFrames, ckLate, ckMoved, ckWrites; static int ckMost;
static void linesTotals(void) {
  printf("stagelines: %ld frames, %ld writes (%d on a line at most), %ld frames whose tables changed under the picture, %ld unlike the frame before\n",
         ckFrames, ckWrites, ckMost, ckLate, ckMoved);
}
static int linesCheckOn(void) {
  static int on = -1;
  if (on < 0) { on = getenv("CT_STAGELINES") != NULL; if (on) atexit(linesTotals); }
  return on;
}
static void linesCheck(const CtSeqStagePic* sp, const uint8_t* w) {
  static CtFrameStageLines now, last;
  CtSeqPicLinesFill(&now, sp->ch, sp->hdmaen, stageRead, (void*)w);
  ckFrames++; ckLate += !linesSame(&now, &sp->lines); ckMoved += !linesSame(&last, &sp->lines);
  for (int y = 0; y <= 224; y++) { ckWrites += sp->lines.n[y]; if (sp->lines.n[y] > ckMost) ckMost = sp->lines.n[y]; }
  last = sp->lines;
}
void CtSeqStagePicStep(CtSeqStagePic* sp, const uint8_t* w) {
  CtSeqPicLinesFill(&sp->lines, sp->ch, sp->hdmaen, stageRead, (void*)w);
  CtSeqPicStep(&sp->p, &sp->lines, &sp->walked);
  if (linesCheckOn()) linesCheck(sp, w);
}
void CtSeqStagePicDraw(const CtSeqStagePic* sp, uint8_t* rgb) { CtSeqPicDraw(&sp->p, &sp->walked, rgb); }
