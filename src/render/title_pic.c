// title_pic.c -- the title sequence's picture and the credits', drawn from the frame part CtFrameTitle (frame.h) alone; the
// machine that fills it is title_intro.c. It follows LakeSnes's PPU fetch for mode 7 (the pendulum), mode 2 with
// offset-per-tile (the logo) and mode 0 (the credits). Neither sequence uses HDMA, a window, the fixed colour or half
// colour, so a frame has one set of registers for all its lines.
// The options' renderer CtTitleIntroRenderEx lives in title_intro_mods.c, included at the end of this file.
// Note (title_intro.md sec. 3): the scanline is 1-based (lines 1..224 enter the mode-7 matrix).
#include <string.h>
#include <stdlib.h>
#include "obj_limits.h"
#include "title_pic.h"
#include "title_figs.h"
#include "tables/title_intro.h"

#define CT_M7_FIELD 1024                 // the mode-7 field is 128 tiles x 8 px on each axis
#define CT_TI_HOFS  0xFF40               // $210F/$210D's constant during the swing ($7E:5A94)

// ---- the render: LakeSnes' own fetch for the two configurations the sequence uses ----------------
static uint16_t tiVram(const CtFrameTitle* t, int word) {
  word &= 0x7FFF;
  if (word >= 0x7000 && word < 0x7040) return t->offs[word - 0x7000];  // BG3's map, which the hook $6212 uploads
  return t->vram[word];
}

static int tiM7Tile(int row, int col) {
  row -= CT_TITLE_M7_MAP_R0; col -= CT_TITLE_M7_MAP_C0;
  if (row < 0 || row >= CT_TITLE_M7_MAP_H || col < 0 || col >= CT_TITLE_M7_MAP_W) return 0;
  return ctTitleM7Map[row * CT_TITLE_M7_MAP_W + col];
}

typedef struct { int sx, sy; } TiM7Start;

// What a picture is drawn with: the part's own values, or -- in the options' renderer -- a place between two frames.
typedef struct TiLine {
  uint8_t  mode, tm, ts, mathOn, addSub, bg1sc, bg2sc, bg12nba;
  uint16_t bg1h, bg1v, bg3h;
  int16_t  m7[4];
  int bg1Wide, bg1WinLo;                 // (host mod) BG1 in the widescreen's sides (a slide): only its 512 columns from WinLo
                                         // (unwrapped) -- the period around the slide's end, so the logo never wraps round
} TiLine;
static TiLine tiLineOf(const CtFrameTitle* t) {
  TiLine L;
  memset(&L, 0, sizeof L);
  L.mode = t->mode; L.tm = t->tm; L.ts = t->ts; L.mathOn = t->mathOn; L.addSub = t->addSub;
  L.bg1sc = t->bg1sc; L.bg2sc = t->bg2sc; L.bg12nba = t->bg12nba;
  L.bg1h = t->at.bg1h; L.bg1v = t->at.bg1v; L.bg3h = t->bg3h;
  memcpy(L.m7, t->at.m7, sizeof L.m7);
  return L;
}

// $210D/$210E feed both the mode-7 scroll (13 bits, signed) and the BG layer scroll (10 bits), from
// the same latched word -- so the two readings below are two views of one register, not two sources.
static int s13(uint16_t v) { return ((int16_t)((v & 0x1FFF) << 3)) >> 3; }

static TiM7Start tiM7Starts(const TiLine* L, int y) {
  int A = L->m7[0], B = L->m7[1], C = L->m7[2], D = L->m7[3];
  int cH = s13(L->bg1h) - CT_TITLE_M7_X, cV = s13(L->bg1v) - CT_TITLE_M7_Y;
  cH = (cH & 0x2000) ? (cH | ~1023) : (cH & 1023);
  cV = (cV & 0x2000) ? (cV | ~1023) : (cV & 1023);
  TiM7Start s;
  s.sx = ((A * cH) & ~63) + ((B * y) & ~63) + ((B * cV) & ~63) + (CT_TITLE_M7_X << 8);
  s.sy = ((C * cH) & ~63) + ((D * y) & ~63) + ((D * cV) & ~63) + (CT_TITLE_M7_Y << 8);
  return s;
}

static int tiM7Pixel(const CtFrameTitle* t, const TiLine* L, const TiM7Start* s, int x) {
  int xp = (s->sx + L->m7[0] * x) >> 8, yp = (s->sy + L->m7[2] * x) >> 8;
  // M7SEL = $80 -> largeField: outside the 1024x1024 field the layer is transparent.
  int outside = xp < 0 || xp >= CT_M7_FIELD || yp < 0 || yp >= CT_M7_FIELD;
  if (outside) return 0;
  xp &= 0x3FF; yp &= 0x3FF;
  int tile = tiM7Tile(yp >> 3, xp >> 3);
  if (tile >= CT_TITLE_M7_TILES) return 0;
  return ctTitleM7Chr[tile * 64 + (yp & 7) * 8 + (xp & 7)];
}

// BG1 is the only layer the offset table applies to (its entries carry bit 13); BG2 never does.
static uint16_t tiOffsetValue(const CtFrameTitle* t, const TiLine* L, int col, int row) {
  int ox = col * 8 + (L->bg3h & 0x3FF);            // BG3SC = $70: a 32x32 map at word $7000
  int oy = row * 8;                                  // BG3VOFS is never written by this sequence
  return tiVram(t, 0x7000 + ((((oy >> 3) & 0x1F) << 5) | ((ox >> 3) & 0x1F)));
}

static void tiOPT(const CtFrameTitle* t, const TiLine* L, int layer, int* lx, int* ly) {
  int x = *lx, y = *ly;
  int hScroll = (layer == 0 ? L->bg1h : CT_TI_HOFS) & 0x3FF;
  int column = ((x - (x & 7)) - (hScroll & ~7)) >> 3;
  if (column <= 0) return;
  int valid = layer == 0 ? 0x2000 : 0x4000;          // bit 13 = "for BG1", bit 14 = "for BG2"
  uint16_t hOff = tiOffsetValue(t, L, column - 1, 0);
  uint16_t vOff = tiOffsetValue(t, L, column - 1, 1);
  if (hOff & valid) *lx = ((hOff & 0x3F8) + (column * 8)) | (x & 7);
  if (vOff & valid) *ly = (vOff & 0x3FF) + (y - ((layer == 0 ? L->bg1v : 0) & 0x3FF));
}

// BG fetch, transliterated from snes/ppu.c ppu_getPixelForBgLayer for the two bit depths the
// sequences use: bitDepthsPerMode says mode 2 is 4bpp on BG1/BG2 and mode 0 is 2bpp on all four --
// and mode 0 alone shifts each layer's palette block by eight (`paletteNum += 8 * layer`).
// Not ported: BG3/BG4's registers ($2109/$210A/$210C). Mode 0 puts them in the layer order, but no ported
// stage enables them in $212C; a stage that does needs them read off its own setup.
static int tiBgPixel(const CtFrameTitle* t, const TiLine* L, int x, int y, int layer, int priority) {
  int sc = layer == 0 ? L->bg1sc : L->bg2sc;
  int adr = ((sc & 0xFC) << 8) + (((y >> 3) & 0x1F) << 5 | ((x >> 3) & 0x1F));
  if ((x & 0x100) && (sc & 1)) adr += 0x400;         // BG1SC = $65: a 64x32 map
  if ((y & 0x100) && (sc & 2)) adr += (sc & 1) ? 0x800 : 0x400;
  uint16_t tile = tiVram(t, adr);
  if (((tile & 0x2000) != 0) != priority) return 0;
  int pal = (tile & 0x1C00) >> 10;
  int row = (tile & 0x8000) ? 7 - (y & 7) : (y & 7);
  int col = (tile & 0x4000) ? (x & 7) : 7 - (x & 7);
  int num = tile & 0x3FF;
  int depth = L->mode == 0 ? 2 : 4;
  int chr = (layer == 0 ? (L->bg12nba & 0x0F) : (L->bg12nba >> 4)) << 12;
  if (L->mode == 0) pal += 8 * layer;
  uint16_t p1 = tiVram(t, chr + num * 4 * depth + row);
  int px = ((p1 >> col) & 1) | (((p1 >> (8 + col)) & 1) << 1);
  if (depth == 2) return px ? 4 * pal + px : 0;
  uint16_t p2 = tiVram(t, chr + num * 4 * depth + 8 + row);
  px |= (((p2 >> col) & 1) << 2) | (((p2 >> (8 + col)) & 1) << 3);
  return px ? 16 * pal + px : 0;
}

// The frame's sprites, in the OAM's order: the title's from its figures, the credits' letters from the OAM.
static int tiSprites(const CtFrameTitle* t, CtTitleSprite s[128]) {
  if (!t->text) return CtTitleFigSprites(&t->figs, s);
  for (int i = 0; i < 128; i++) {
    const uint8_t* o = t->oam + i * 4;
    const int hi = t->oam[CT_FRAME_OAM_HIGH + (i >> 2)] >> ((i & 3) * 2);
    const int x = o[0] | ((hi & 1) << 8);
    s[i] = (CtTitleSprite){ (int16_t)(x > 255 ? x - 512 : x), o[1], o[2], o[3], (hi & 2) ? 16 : 8, -1 };
  }
  return 128;
}

// ppu_evaluateSprites over one line: 8x8/16x16 (OBSEL = 0) and both hardware limits -- 32 sprites and 34 8x1 slivers per line
// (the title never reaches them: at most 20 sprites a line), which a mod drops (obj_limits.h). pix/prio are w1 columns wide
// (the view's column xv at xv + x0; the ROM's own picture: 256, 0). Every sprite stays where the PPU puts it, inside the
// view's 256 columns -- except the copyright block's, which the widescreen moves by the right side's width so that the block
// keeps its place against the screen's right end.
static void tiEvalSprites(const CtFrameTitle* t, const CtTitleSprite* spr, int n, int line, uint8_t* pix, uint8_t* prio, int w1, int x0) {
  uint8_t found[CT_OBJ_ALL];
  const int maxObj = CtObjLineMax(), maxSliver = CtObjSliverMax();
  int nfound = 0, ntiles = 0;
  memset(pix, 0, (size_t)w1);
  for (int i = 0; i < n; i++) {
    if ((uint8_t)(line - spr[i].y) >= spr[i].size || spr[i].x <= -spr[i].size) continue;
    if (++nfound > maxObj) { nfound = maxObj; break; }
    found[nfound - 1] = (uint8_t)i;
  }
  for (int k = nfound; k > 0; k--) {
    const CtTitleSprite* s = &spr[found[k - 1]];
    const int size = s->size, x = s->x, attr = s->attr, pal = (attr >> 1) & 7, hFlip = attr & 0x40;
    const int edge = s->fig == CT_TITLE_FIG_COPYRIGHT;
    const int lo = edge ? -x0 : 0, hi = edge ? w1 - x0 : 256, move = edge ? w1 - 256 - x0 : 0;
    uint8_t row = (uint8_t)(line - s->y);
    if (attr & 0x80) row = (uint8_t)(size - 1 - row);
    for (int c = 0; c < size; c += 8) {
      if (c + x <= -8 || c + x >= 256) continue;
      if (++ntiles > maxSliver) break;
      int usedCol = hFlip ? size - 1 - c : c;
      uint8_t used = (uint8_t)((((s->tile >> 4) + (row / 8)) << 4) | (((s->tile & 0xF) + (usedCol / 8)) & 0xF));
      // OBSEL: `objTileAdr1 = (val & 7) << 13` and `objTileAdr2 = objTileAdr1 + (((val & 0x18) +
      // 8) << 9)` -- $02 for the title ($4000 / $5000), $00 for the credits ($0000 / $1000).
      int adr1 = (t->obsel & 7) << 13;
      int base = (attr & 1) ? adr1 + (((t->obsel & 0x18) + 8) << 9) : adr1;
      uint16_t p1 = tiVram(t, base + used * 16 + (row & 7));
      uint16_t p2 = tiVram(t, base + used * 16 + 8 + (row & 7));
      for (int px = 0; px < 8; px++) {
        int sh = hFlip ? px : 7 - px;
        int v = ((p1 >> sh) & 1) | (((p1 >> (8 + sh)) & 1) << 1) |
                (((p2 >> sh) & 1) << 2) | (((p2 >> (8 + sh)) & 1) << 3);
        int sc = c + x + px + move;
        if (v > 0 && sc >= lo && sc < hi) {
          pix[sc + x0] = (uint8_t)(0x80 + 16 * pal + v);
          prio[sc + x0] = (uint8_t)((attr & 0x30) >> 4);
        }
      }
    }
    if (ntiles > maxSliver) break;
  }
}

// ppu_getPixel for the sequence's two modes. Returns the LakeSnes layer id (0-3 BG, 4/6 OBJ,
// 5 backdrop) so the colour math below can ask whether $2131 enables it.
static int tiGetPixel(const CtFrameTitle* t, const TiLine* L, int x, int y, int sub,
                      const TiM7Start* m7, const uint8_t* objPix, const uint8_t* objPrio,
                      int* r, int* g, int* b) {
  // snes/ppu.c layersPerMode / prioritysPerMode / layerCountPerMode, the three rows the sequences
  // use. Mode 0 puts BG3 and BG4 in the order too; the credits leave them off in $212C.
  static const int lay0[12] = { 4, 0, 1, 4, 0, 1, 4, 2, 3, 4, 2, 3 };
  static const int pri0[12] = { 3, 1, 1, 2, 0, 0, 1, 1, 1, 0, 0, 0 };
  static const int lay2[8] = { 4, 0, 4, 1, 4, 0, 4, 1 }, pri2[8] = { 3, 1, 2, 1, 1, 0, 0, 0 };
  static const int lay7[5] = { 4, 4, 4, 0, 4 }, pri7[5] = { 3, 2, 1, 0, 0 };
  const int* lay = L->mode == 7 ? lay7 : L->mode == 0 ? lay0 : lay2;
  const int* pri = L->mode == 7 ? pri7 : L->mode == 0 ? pri0 : pri2;
  int n = L->mode == 7 ? 5 : L->mode == 0 ? 12 : 8;
  int screen = sub ? L->ts : L->tm;
  int layer = 5, pixel = 0;
  for (int i = 0; i < n; i++) {
    int cur = lay[i], curPri = pri[i];
    int bit = cur == 4 ? 0x10 : (1 << cur);
    if (!(screen & bit)) continue;                   // $212C/$212D (no layer is clipped: neither sequence writes a window)
    if (cur < 4) {
      if (L->mode == 7) {
        pixel = tiM7Pixel(t, L, m7, x);
      } else {
        if (cur > 1) continue;                       // see tiBgPixel: BG3/BG4 have no registers here
        int lx = x + ((cur == 0 ? L->bg1h : CT_TI_HOFS) & 0x3FF);
        int ly = y + ((cur == 0 ? L->bg1v : 0) & 0x3FF);
        if (L->mode == 2) tiOPT(t, L, cur, &lx, &ly);  // offset-per-tile is modes 2/4/6, not 0
        pixel = tiBgPixel(t, L, lx & 0x3FF, ly & 0x3FF, cur, curPri);
      }
    } else {
      pixel = (objPrio[x] == curPri) ? objPix[x] : 0;
    }
    if (pixel > 0) { layer = cur; break; }
  }
  uint16_t c = t->cgram[pixel & 0xFF];
  *r = c & 31; *g = (c >> 5) & 31; *b = (c >> 10) & 31;
  if (layer == 4 && pixel < 0xC0) layer = 6;
  return layer;
}

// ppu_handlePixel, as far as the sequences go: the sub screen is added where $2131 asks for the main screen's layer. An
// empty sub screen adds the fixed colour, which is never written (black); nothing subtracts or halves.
static int tiAdds(const TiLine* L, int main) { return L->addSub && main < 6 && ((L->mathOn >> main) & 1); }

void CtTitleIntroRender(const CtFrameTitle* t, unsigned char* fb, int w, int h) {
  // CGWSEL = $02 / CGADSUB = $21 for the title: no clipping, add, no halving, fixed colour (0,0,0), and the
  // math enabled for BG1 and the backdrop. During the swing TS = OBJ, so the copyright block and the clock are
  // added onto the mode-7 pendulum in 5-bit space; once $5C98 writes $212C the subscreen is empty and the add
  // is a no-op. $2131's low six bits are the per-layer enables, so the credits' $00 turns the math off.
  uint8_t objPix[256], objPrio[256];
  memset(objPrio, 0, sizeof objPrio);
  memset(fb, 0, (size_t)w * h * 3);
  // $2100: bit 7 is forced blank (the whole screen is black, sprites are not evaluated) and the low
  // nibble scales every component on the way out -- `* brightness / 15`, after the 5->8 expansion,
  // where snes/ppu.c ppu_putPixels does it. This is the fade $7E:34C2 walks down.
  int bri = t->bri & 0x0F;
  if (t->bri & 0x80) return;
  const TiLine L = tiLineOf(t);
  CtTitleSprite spr[128];
  const int nspr = tiSprites(t, spr);
  for (int y = 0; y < h; y++) {
    int line = y + 1;                                // the SNES renders scanlines 1..224
    tiEvalSprites(t, spr, nspr, line - 1, objPix, objPrio, 256, 0);
    TiM7Start m7 = tiM7Starts(&L, line & 0xFF);
    unsigned char* row = fb + (size_t)y * w * 3;
    for (int x = 0; x < w; x++) {
      int r, g, b, r2 = 0, g2 = 0, b2 = 0;
      int main = tiGetPixel(t, &L, x, line, 0, &m7, objPix, objPrio, &r, &g, &b);
      if (tiAdds(&L, main) && tiGetPixel(t, &L, x, line, 1, &m7, objPix, objPrio, &r2, &g2, &b2) != 5) {
        r += r2; if (r > 31) r = 31;
        g += g2; if (g > 31) g = 31;
        b += b2; if (b > 31) b = 31;
      }
      // 5-bit -> 8-bit last, as the PPU does it on the way out, then the brightness.
      row[x * 3 + 0] = (unsigned char)((((r << 3) | (r >> 2)) * bri) / 15);
      row[x * 3 + 1] = (unsigned char)((((g << 3) | (g >> 2)) * bri) / 15);
      row[x * 3 + 2] = (unsigned char)((((b << 3) | (b >> 2)) * bri) / 15);
    }
  }
}

// ---- The host's options (mods): wider, sharper, between two frames -- title_intro_mods.c ----
// Compiled here, as part of this file: the mod's renderer draws with the static compositor above.
#define CT_TITLE_INTRO_MODS_HOST
#include "title_intro_mods.c"
