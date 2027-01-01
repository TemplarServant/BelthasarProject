// world_pic.c - the overworld's picture (docs/DECOUPLING_PLAN.md, phase P3): the drawers of the map's view, the time
// gauge and the world map, and the frames between. They read the frame's parts (frame.h) alone, which host_world.c
// fills once a frame: no World, no WRAM, no VRAM.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include "obj_limits.h"
#include "frame.h"
#include "motion.h"
#include "field_canvas.h"
#include "world_pic.h"
#include "fieldnative.h"

// The SNES shows BG line vScroll + 1 on the first visible scanline (snes/ppu.c: scanline y lands on output row y - 1,
// after vScroll is added); the field composite's `camy += 1` is the same rule. OBJ does not share it: sprites are
// evaluated for line - 1, so OAM y = N first appears on row N, and the overworld's sprite anchors (C2/0D08) need no
// shift. disasm/notes/ow_bg_vline.md.
#define OW_BG_VLINE 1
// "The display's" taller picture (a mod, X13 R6): the world's lines above and below the view are composed by the same
// pass with the picture moved by the view's y0 lines (row y shows the 224 lines' row y + y0: the map's rows past them,
// from the whole world), `band` set: no state is kept and nothing is recorded. A per-line
// table (HDMA, the windows, the fixed colour) takes the nearest view line's entry; an object is drawn from its uncut
// pieces (the widescreen's), never from OAM past the view's lines (a parked entry would show there).
static inline int owRowY(const CtFrameWorldView* vw, int y) { return y + vw->y0; }   // (the view's line, past its edges too)
static inline int owLineY(const CtFrameWorldView* vw, int y) { int l = y + vw->y0; return l < 0 ? 0 : l > CAMH - 1 ? CAMH - 1 : l; }   // (its table line)
static inline int owMosY(const CtFrameWorldView* vw, int y, int n) { int l = y + vw->y0; return l - ((l % n) + n) % n; }
#define OW_WMAX 544                         // (the widest picture the world composes, in pixels)
// The map's one sampler: a line of a layer at a time, BG1 (bg 0), BG2 (1) or BG3 (2), n pixels from layer pixel (wx, wy).
// A byte a pixel: its colour (a CGRAM entry, 0 = clear), and OW_PRI where its tile has the priority bit (BG3 in mode 1 with
// BG3 priority: a priority tile is a cloud drawn above everything). What is one thing for the whole line (the cells' row, the
// tile's row) or for a tile (its word, the turn at the map's edge) is worked out once, never at a pixel. `buf` holds
// OW_ROWMAX; the line is where the return points. overworld.md, "Host drawing notes".
#define OW_PRI 0x80
// Does scroll `h` send a line of BG1 / BG2 farther off the camera than the ROM streams cells for? The waves stay within a few
// pixels; the record's static (C2/7A56) takes any place of the 512, and such a line shows the streamed cells in the sides too.
int CtWorldLineScrambled(const CtFrameWorldLand* ld, int bg, uint16_t h) {
  enum { NEAR_CAMERA = 64 };
  const int d = ((h - ld->camX[bg] + 256) & 511) - 256;
  return d > NEAR_CAMERA || d < -NEAR_CAMERA;
}
#define OW_ROWMAX (OW_WMAX + 32)            // (a mosaic's pixels before the line, and a tile cut at each end)
_Static_assert(OW_WMAX == CT_MOT_W, "a line holds the widest picture there is");
static uint8_t* owMapRow(const CtFrameWorldMap* mp, const CtFrameWorldLand* ld, int bg, int wx, int wy, int n, uint8_t* buf) {
  const uint8_t (*px)[64] = bg < 2 ? mp->px : mp->px3;
  int c = wx >> 3, r = wy >> 3, cols = 64;
  const uint16_t* row = NULL; const uint8_t* blocks = NULL; const uint16_t* defs = NULL;
  if (ld) {                                         // (the whole world, a torus)
    cols = CT_LAND_COLS;
    if ((unsigned)c >= CT_LAND_COLS) c = (c % CT_LAND_COLS + CT_LAND_COLS) % CT_LAND_COLS;
    if ((unsigned)r >= CT_LAND_ROWS) r = (r % CT_LAND_ROWS + CT_LAND_ROWS) % CT_LAND_ROWS;
    blocks = ld->block[bg] + (r >> 1) * (CT_LAND_COLS / 2); defs = ld->def[bg][0] + (r & 1) * 2;
  } else { c &= 0x3F; row = (bg < 2 ? mp->cell[bg] : mp->cell3) + (r & 0x1F) * 64; }
  const int fine = wx & 7;
  for (uint8_t* d = buf, * end = buf + fine + n; d < end; d += 8) {
    const uint16_t e = ld ? defs[blocks[c >> 1] * 4 + (c & 1)] : row[c];
    if (++c == cols) c = 0;
    const uint8_t* s = px[e & 0x3FF] + ((e & 0x8000) ? 7 - (wy & 7) : wy & 7) * 8;
    const uint8_t base = (uint8_t)(((e >> 10) & 7) << (bg < 2 ? 4 : 2) | ((e & 0x2000) ? OW_PRI : 0));
    if (e & 0x4000) for (int i = 0; i < 8; i++) d[i] = s[7 - i] ? (uint8_t)(s[7 - i] | base) : 0;
    else            for (int i = 0; i < 8; i++) d[i] = s[i] ? (uint8_t)(s[i] | base) : 0;
  }
  return buf + fine;
}
// A layer's scroll on a line as the view's map wants it. The register counts pixels of the 64 x 32 cells the ROM streams
// round the camera, 512 x 256 that repeat; on the whole world the same line starts at the place nearest the camera.
// NULL in `*land`: the line shows the streamed cells instead (CtWorldLineScrambled); a taller picture's own lines, which no
// table entry is for, stay at the camera's place.
static inline int owLandH(const CtFrameWorldView* vw, int bg, int y, uint16_t h, const CtFrameWorldLand** land) {
  const CtFrameWorldLand* ld = *land = vw->land;
  if (ld && CtWorldLineScrambled(ld, bg, h)) {
    if (owRowY(vw, y) != owLineY(vw, y)) return ld->camX[bg];
    *land = ld = NULL;
  }
  return ld ? ld->camX[bg] + ((h - ld->camX[bg] + 256) & 511) - 256 : h;
}
static inline int owLandV(const CtFrameWorldLand* ld, int bg, uint16_t v) {
  return ld ? ld->camY[bg] + ((v - ld->camY[bg] + 128) & 255) - 128 : v;
}
// The row of an OAM entry a line shows: the PPU's 8-bit difference, so an entry near line 255 comes in at the top. A placard's
// piece moved placardDy lower has its place in the picture, not in the OAM: no wrap (issue #446).
static inline int owObjRow(int oamY, int line, int plc, int placardDy) { return plc ? line - oamY - placardDy : (uint8_t)(line - oamY); }
// ---- The OBJ layer: snes/ppu.c's ppu_evaluateSprites over the OAM the raster shows ----
// What C2/0CEA put in the OAM shadow one frame earlier, from the VRAM the loader filled, with OBSEL $60 (C2/0048).
// An OAM y of N first shows on fb row N. The widescreen draws the era placard's pieces placardDx further left; the
// display's taller picture (R6) placardDy lower: screen-fixed at the bottom left, it keeps its place against the
// picture's left and bottom edges.
// overworld.md, "Host drawing notes".
// `W` columns with the 256-wide view at `X0` (the widescreen's sides: an OAM X from 256 up to the right side's end is to the
// right of the view, not 512 to its left); `oi` (if any) gets each pixel's OAM index.
// One OBJ line from the frame's sprite part alone: ppu_evaluateSprites' range and time limits.
static void worldObjLine(const CtFrameWorldObjs* fw, int y, uint8_t* pix, uint8_t* pri, uint8_t* oi, int W, int X0) {
  const CtFrameObjs* fo = &fw->o;
  memset(pix, 0, (size_t)W);
  int line = y, found[CT_OBJ_ALL], nf = 0, tiles = 0;
  const int maxObj = CtObjLineMax(), maxSliver = CtObjSliverMax();
  for (int i = 0; i < 128; i++) {
    const CtFrameObj* q = &fo->e[i];
    int size = q->size;
    const int plc = fw->fig[i] == fw->placard;
    int row = owObjRow(q->y, line, plc, fw->placardDy);
    if (row < 0 || row >= size) continue;
    int x = q->x < 0 ? q->x + 512 : q->x;
    if (x > 255 && !(X0 > 0 && x < W - X0 + 32)) x -= 512;
    if (plc) x += fw->placardDx;
    if (x + X0 <= -size) continue;
    if (++nf > maxObj) { nf = maxObj; break; }
    found[nf - 1] = i;
  }
  for (int k = nf; k > 0; k--) {
    int i = found[k - 1];
    const CtFrameObj* q = &fo->e[i];
    int size = q->size;
    const int plc = fw->fig[i] == fw->placard;
    int row = owObjRow(q->y, line, plc, fw->placardDy);
    int x = q->x < 0 ? q->x + 512 : q->x;
    if (x > 255 && !(X0 > 0 && x < W - X0 + 32)) x -= 512;
    if (plc) x += fw->placardDx;
    int tile = q->tile & 0xFF, palette = q->pal, prio = q->prio, hflip = q->hflip;
    if (q->vflip) row = size - 1 - row;
    for (int col = 0; col < size; col += 8) {
      if (!(col + x + X0 > -8 && col + x + X0 < W)) continue;
      if (++tiles > maxSliver) break;
      int usedCol = hflip ? size - 1 - col : col;
      uint8_t usedTile = (uint8_t)((((tile >> 4) + (row / 8)) << 4) | (((tile & 0xF) + (usedCol / 8)) & 0xF));
      const uint8_t* tp = fo->tilePx[(q->tile & 0x100) | usedTile] + (row & 7) * 8;
      for (int px = 0; px < 8; px++) {
        int v = tp[hflip ? 7 - px : px];
        int sc = col + x + X0 + px;
        if (v && sc >= 0 && sc < W) { pix[sc] = (uint8_t)(0x80 + 16 * palette + v); pri[sc] = (uint8_t)prio; if (oi) oi[sc] = (uint8_t)i; }
      }
    }
  }
}

// The widescreen's OBJ layer: the build's own pieces with no X cut (CtWorldOamWide), drawn as the PPU would at their X --
// the first piece in front -- with no 32-sprite / 34-sliver line limit (they are the view's; its middle is the view's own
// OAM, composed apart). `oi` gets the piece's index in the part.
static void worldObjLinePieces(const CtFrameWorldObjs* fw, int y, uint8_t* pix, uint8_t* pri, int16_t* oi, int W, int X0) {
  memset(pix, 0, (size_t)W);
  for (int k = fw->pieceN - 1; k >= 0; k--) {
    const CtFrameObjFree* q = &fw->piece[k];
    const int size = q->size, x = q->x;
    int row = y - q->y; if (row < 0 || row >= size) continue;
    if (x + X0 <= -size || x + X0 >= W) continue;
    const int tile = q->tile & 0xFF;
    if (q->vflip) row = size - 1 - row;
    for (int col = 0; col < size; col += 8) {
      int usedCol = q->hflip ? size - 1 - col : col;
      uint8_t usedTile = (uint8_t)((((tile >> 4) + (row / 8)) << 4) | (((tile & 0xF) + (usedCol / 8)) & 0xF));
      const uint8_t* tp = fw->o.tilePx[(q->tile & 0x100) | usedTile] + (row & 7) * 8;
      for (int px = 0; px < 8; px++) {
        int v = tp[q->hflip ? 7 - px : px];
        int sc = col + x + X0 + px;
        if (v && sc >= 0 && sc < W) { pix[sc] = (uint8_t)(0x80 + 16 * q->pal + v); pri[sc] = q->prio; if (oi) oi[sc] = (int16_t)k; }
      }
    }
  }
}

// An OBJ line of the picture: the 224 lines' row y + y0 (R6). The widescreen's main pass draws the uncut pieces
// (`pieces`), the rest the OAM -- which past the view's lines draws nothing: there the pieces, at any width.
static void owObjLineAt(const CtFrameWorldObjs* fo, const CtFrameWorldView* vw, int y, uint8_t* pix, uint8_t* pri, uint8_t* oi, int16_t* pi, int pieces) {
  const int W = vw->W, X0 = vw->X0, line = y + vw->y0, out = line < 0 || line >= CAMH;
  static int16_t pscratch[OW_WMAX];
  if (out || (pieces && X0 > 0)) { worldObjLinePieces(fo, line, pix, pri, pi ? pi : pscratch, W, X0); return; }
  worldObjLine(fo, line, pix, pri, oi, W, X0);
}
#define OW_HDMA_LINE 0
// Mode 7 (the gauge, the world map): the screen Y of the formula is y + 1 (screen row y is line y + 1), from the pictures
// of ow-epoch-gauge and the map checks.
#define OW_M7_LINE 1
// ...but a matrix table's entry for screen row y is y, as every other HDMA table's (snes/snes.c: HDMA inits at line 0
// with no transfer, and a line's transfer is what the next line renders with). overworld.md, "Host drawing notes".
#define OW_M7_HDMA_LINE 0
static inline int owLn(const CtFrameLines* fl, int k, int line, uint16_t* v) {   // a line's word of the part, if it has one
  if (line < 0 || line >= CAMH || !(fl->have[line] & (1u << k))) return 0;
  *v = fl->word[k][line];
  return 1;
}
static inline int owLnWin1(const CtFrameLines* fl, int line, int* l, int* r) {   // owWin1Line's edges on `line`, from the part
  if (!fl->on) return 0;
  int i = line - 1; if (i < 0) i = 0; if (i > CAMH - 1) i = CAMH - 1;
  *l = fl->win1L[i]; *r = fl->win1R[i];
  return 1;
}
// The fixed colour on a line: a channel aimed at $2132 rewrites the components its byte's bits 5 / 6 / 7 name (red / green /
// blue), the others standing as the line before left them -- the Blackbird's dawn on 1F4, C6/E170's ramp on channel 2.
static inline void owFixLine(const CtFrameLines* fl, int y, int fix[3]) {
  uint16_t v;
  if (!fl->hdmaen || !fl->on || !owLn(fl, CT_OWLN_FIX, y + OW_HDMA_LINE, &v)) return;
  if (v & 0x20) fix[0] = v & 0x1F;
  if (v & 0x40) fix[1] = v & 0x1F;
  if (v & 0x80) fix[2] = v & 0x1F;
}
// The colour window on line y, column x of the view: WOBJSEL $3A bit 5 window 1 (bit 4 inverts), bit 7 window 2 (bit 6), WOBJLOG
// $40 bits 2-3 the join of both (0 OR, 1 AND, 2 XOR, 3 XNOR); window 1's edges owWin1Line's, window 2's the pushed $3D / $3E.
// From the line records (CtFrameLines): the registers the NMI pushed and the HDMA tables' words on the line.
static int owColorWin(const CtFrameLines* fl, int y, int x) {
  const int sel = fl->wobjsel, lg = (fl->wobjlog >> 2) & 3, e1 = sel & 0x20, e2 = sel & 0x80;
  if (!e1 && !e2) return 0;
  int in1 = 0, in2 = 0;
  if (e1) { int l = fl->wh0, r = fl->wh1; owLnWin1(fl, y + 1, &l, &r); in1 = (x >= l && x <= r) ^ ((sel & 0x10) != 0); }
  if (e2) { int l = fl->wh2, r = fl->wh3; uint16_t v;
            if ((fl->hdmaen & 0x04) && owLn(fl, CT_OWLN_WIN2, y, &v)) { l = v & 0xFF; r = v >> 8; }   // ($C6:E470's)
            in2 = (x >= l && x <= r) ^ ((sel & 0x40) != 0); }
  if (!e2) return in1;
  if (!e1) return in2;
  return lg == 0 ? (in1 | in2) : lg == 1 ? (in1 & in2) : lg == 2 ? (in1 ^ in2) : !(in1 ^ in2);
}
// Which main-screen layers window 1 takes off (TMW with W12SEL / W34SEL / WOBJSEL).
typedef struct { int bg1, bg2, bg3, obj; } OwWin1Mask;
static OwWin1Mask owWin1Mask(const CtFrameLines* fl) {
  OwWin1Mask m = { (fl->w12sel & 0x02) && (fl->tmw & 0x01), (fl->w12sel & 0x20) && (fl->tmw & 0x02),
                   (fl->w34sel & 0x02) && (fl->tmw & 0x04), (fl->wobjsel & 0x02) && (fl->tmw & 0x10) };
  return m;
}
// The widescreen: a window over the backdrop (nothing inside it but CGRAM 0, as the flyover's) is drawn across the whole
// width at the assembly, scaled as the field's curtain is: its rows go into the frame's windows here, once a frame after
// the line records, and owWindow1Pass leaves those rows alone. (The taller picture's bands take the nearest row, R6.)
void owWipeRowsFill(CtFrameWindows* fw, const CtFrameWorld* fr) {
  const CtFrameWorldMap* mp = &fr->map; const CtFrameLines* fl = &fr->lines;
  int l = 0, r = 0;
  memset(fw->wipeOn, 0, sizeof fw->wipeOn);
  if (!mp->wide || !owLnWin1(fl, 1, &l, &r)) return;
  const OwWin1Mask m = owWin1Mask(fl);
  if (!(m.bg1 || m.bg2 || m.bg3 || m.obj) || (mp->haveBg3 && (fl->tm & 0x04) && !m.bg3)) return;
  memcpy(fw->wipeBd, fr->pal->rgb[0], 3);
  for (int y = 0; y < CAMH; y++) {
    if (!owLnWin1(fl, y + 1, &l, &r) || l > r || (l <= 0 && r < 8)) continue;
    fw->wipeOn[y] = 1; fw->wipeL[y] = (int16_t)l; fw->wipeR[y] = (int16_t)r;
  }
}
static void owWindow1Pass(uint8_t* fb, const uint8_t* sub, const CtFrameWorldView* vw, const CtFrameWorldMap* mp, const CtFramePalette* fp, const CtFrameLines* fl,
                          const CtFrameWindows* fw) {
  const int W = vw->W, X0 = vw->X0;
  int l = 0, r = 0;
  if (!owLnWin1(fl, 1, &l, &r)) return;
  const OwWin1Mask m = owWin1Mask(fl); const int mBg3 = m.bg3;
  if (!(m.bg1 || m.bg2 || m.bg3 || m.obj)) return;
  { static int said = 0;
    if (!(m.bg1 && m.bg2 && m.obj && !m.bg3) && !said) { said = 1;
      fprintf(stderr, "owwindow: W12SEL=%02X W34SEL=%02X WOBJSEL=%02X TMW=%02X -- not the measured 1F/13 set; drawn as BG3-over-backdrop\n", fl->w12sel, fl->w34sel, fl->wobjsel, fl->tmw); } }
  const int cgadsub = fl->cgadsub, cgwsel = fl->cgwsel;
  const int mathBg3 = (cgadsub & 0x04) != 0, mathHalf = (cgadsub & 0x40) != 0, mathSub = (cgadsub & 0x80) != 0;
  const int mathFix = !(cgwsel & 0x02);
  for (int y = 0; y < CAMH; y++) {
    if (!owLnWin1(fl, owLineY(vw, y) + 1, &l, &r) || l > r) continue;
    if (mp->wide && l <= 0 && r < 8) continue;
    if (mp->wide && vw->band) continue;              // (the taller picture's lines: the view's recorded curtain, R6)
    if (fw->wipeOn[y]) continue;                     // (the assembly draws it: owWipeRowsFill)
    if (r >= CAMW) r = X0 > 0 ? W - X0 - 1 : CAMW - 1;
    if (X0 > 0 && l <= 0) l = -X0;
    uint8_t rowBuf[OW_ROWMAX]; const uint8_t* row3 = NULL;
    if (!mBg3 && mp->haveBg3 && (fl->tm & 0x04)) row3 = owMapRow(mp, NULL, 2, fl->bg3h[owLineY(vw, y)] + l, mp->bg3v + owRowY(vw, y) + OW_BG_VLINE, r - l + 1, rowBuf) - l;
    uint8_t* dst = fb + ((size_t)y * W + X0) * 3; const uint8_t* sb = sub + ((size_t)y * W + X0) * 3;
    for (int x = l; x <= r; x++) {
      if (g_mot && x + X0 >= 0 && x + X0 < W) g_mot->own[y * W + x + X0] = CT_MOT_FIXED;   // (a window: screen-fixed)
      const int c3 = row3 ? row3[x] & ~OW_PRI : 0;
      if (c3) {
        for (int ch = 0; ch < 3; ch++) {
          int m5 = fp->rgb[c3][ch] >> 3, o5 = m5;
          if (mathBg3 && !mathFix) { int s5 = sb[x * 3 + ch] >> 3; o5 = mathSub ? m5 - s5 : m5 + s5; if (mathHalf) o5 >>= 1; }
          if (o5 > 31) o5 = 31; if (o5 < 0) o5 = 0;
          dst[x * 3 + ch] = (uint8_t)((o5 << 3) | (o5 >> 2));
        }
      } else { dst[x * 3] = fp->rgb[0][0]; dst[x * 3 + 1] = fp->rgb[0][1]; dst[x * 3 + 2] = fp->rgb[0][2]; }
    }
  }
}
OwNat g_owNat[2];
OwNat* g_owNatRec;                        // (set while the frame's picture is composed: its OBJ layer is recorded)

// The sub screen, when it is not "the main screen under BG3" (TS's BG1/BG2/OBJ differ from TM's): the layers $0042 names, in
// mode 1's order (BG1p1 > BG2p1 > OBJ2 > BG1p0 > BG2p0 > OBJ1/0; OBJ3 above both), BG2 on its HDMA lines, and where none is
// opaque the fixed colour ($2132 -- the sub screen's backdrop). The Black Omen's rising on 1F6 is that case: TM = 15, TS = 12,
// the silhouette on BG3 added (CGADSUB 04) to BG2's waved sea (C2:0632's `13 41 00 15 / 13 42 00 12`; --ppuregs / --hdma).
static uint8_t owSubScr[OW_WMAX * CAMH * 3];
// ...and where it is not its backdrop: ppu.c ppu_handlePixel adds the fixed colour there, never halved (`secondLayer != 5`).
static uint8_t owSubOpq[OW_WMAX * CAMH];
// The mosaic ($2106, the shadow `$1F`: the size - 1 in the high nybble, BG1-BG4 in bits 0-3), ppu.c's: a covered
// layer takes the pixel at x - x % size (columns from the SNES screen's left edge, X0) and row y - y % size.
static inline int owMosaicSize(const CtFrameLines* fl) { return fl->on ? (fl->mosaic >> 4) + 1 : 1; }
static inline int owMosaicOn(const CtFrameLines* fl, int bg) { return fl->on && (fl->mosaic & (1 << bg)) && (fl->mosaic >> 4); }
static inline int owMosaicX(int x, int X0, int n) { int s = x - X0; return x - ((s % n) + n) % n; }
// A layer's line of the picture (row y, W pixels), its mosaic with it: scroll h, v. The mosaic takes the line's own scroll and
// the block's first pixel.
static uint8_t* owLayerRow(const CtFrameWorldView* vw, const CtFrameWorldMap* mp, const CtFrameWorldLand* ld, const CtFrameLines* fl, int bg, int h, int v, int y, uint8_t* buf) {
  const int n = owMosaicOn(fl, bg) ? owMosaicSize(fl) : 1;
  uint8_t* p = owMapRow(mp, ld, bg, h - vw->X0 - (n - 1), v + (n > 1 ? owMosY(vw, y, n) : owRowY(vw, y)) + OW_BG_VLINE, vw->W + n - 1, buf) + (n - 1);
  if (n > 1) for (int x = vw->W - 1; x >= 0; x--) p[x] = p[owMosaicX(x, vw->X0, n)];   // (from the end: its sources stand before it)
  return p;
}
static const uint8_t owNoRow[OW_WMAX + 1];   // a layer that is off
static void owComposeSub(const CtFrameWorldView* vw, const CtFrameWorldMap* mp, const CtFramePalette* fp, const CtFrameLines* fl, const CtFrameWorldObjs* fo) {
  const int W = vw->W;
  const uint8_t hdmaEn = fl->hdmaen;
  const int tsub = fl->on ? fl->ts : 0x13;
  int fix[3] = { fl->on ? fl->fixR : 0, fl->on ? fl->fixG : 0, fl->on ? fl->fixB : 0 };   // R, G, B
  uint8_t opix[OW_WMAX], opri[OW_WMAX], oidx[OW_WMAX];
  for (int y = 0; y < CAMH; y++) {
    uint16_t h2 = mp->bg2h, v2 = mp->bg2v, v1 = mp->bg1v, h1 = mp->bg1h, hv;
    const int ly = owLineY(vw, y);
    owFixLine(fl, ly, fix);
    if (hdmaEn & 0x06) {
      if (owLn(fl, CT_OWLN_BG1H, ly + OW_HDMA_LINE, &hv)) h1 = hv;
      if (owLn(fl, CT_OWLN_BG2H, ly + OW_HDMA_LINE, &hv)) h2 = hv;
      if (owLn(fl, CT_OWLN_BG2V, ly + OW_HDMA_LINE, &hv)) v2 = hv;
    }
    if ((hdmaEn & 0x08) && owLn(fl, CT_OWLN_BG1V, ly + OW_HDMA_LINE, &hv)) v1 = hv;
    const CtFrameWorldLand* land[2];
    const int lineH[2] = { owLandH(vw, 0, y, h1, &land[0]), owLandH(vw, 1, y, h2, &land[1]) }, lineV[2] = { owLandV(land[0], 0, v1), owLandV(land[1], 1, v2) };
    if (tsub & 0x10) owObjLineAt(fo, vw, y, opix, opri, oidx, NULL, 0); else memset(opix, 0, (size_t)W);
    uint8_t* d = owSubScr + (size_t)y * W * 3;
    uint8_t rowBuf[3][OW_ROWMAX]; const uint8_t* row[3] = { owNoRow, owNoRow, owNoRow };
    for (int bg = 0; bg < 2; bg++) if (tsub & (1 << bg)) row[bg] = owLayerRow(vw, mp, land[bg], fl, bg, lineH[bg], lineV[bg], y, rowBuf[bg]);
    if ((tsub & 0x04) && mp->haveBg3) row[2] = owLayerRow(vw, mp, NULL, fl, 2, fl->bg3h[ly], mp->bg3v, y, rowBuf[2]);
    for (int x = 0; x < W; x++) {
      int ci[2][2] = { { -1, -1 }, { -1, -1 } };                     // [bg][prio]
      for (int bg = 0; bg < 2; bg++) { const int v = row[bg][x]; if (v) ci[bg][v >> 7] = v & ~OW_PRI; }
      // BG3 ($0042 bit 2) at its mode-1 places with the BG3 priority bit ($1E = 09; ppu.c layersPerMode[8]): its priority
      // tiles above everything, the others under everything. 1F7's record: TS = 04, the green grid added to BG1 / BG2.
      int c3[2] = { -1, -1 };
      { const int v = row[2][x]; if (v) c3[v >> 7] = v & ~OW_PRI; }
      int o = opix[x] ? opri[x] : -1, c = -1;
      if (c3[1] >= 0) c = c3[1];
      else if (o == 3) c = opix[x];
      else if (ci[0][1] >= 0) c = ci[0][1];
      else if (ci[1][1] >= 0) c = ci[1][1];
      else if (o == 2) c = opix[x];
      else if (ci[0][0] >= 0) c = ci[0][0];
      else if (ci[1][0] >= 0) c = ci[1][0];
      else if (o >= 0) c = opix[x];
      else if (c3[0] >= 0) c = c3[0];
      owSubOpq[(size_t)y * W + x] = (uint8_t)(c >= 0);
      for (int ch = 0; ch < 3; ch++) d[x * 3 + ch] = c >= 0 ? fp->rgb[c][ch] : (uint8_t)((fix[ch] << 3) | (fix[ch] >> 2));
    }
  }
}
// The time gauge's picture (C2/6A34: BGMODE 7). BG1 is the mode-7 plane, its matrix a line at a time from HDMA (the
// swirl, C2/6F85) or the shadows $2C-$33; the era markers are OBJ (OBSEL 03); the needle is window 1 (C2/6CC1).
// ow_time_gauge.md; overworld.md, "Host drawing notes".
static int owS13(unsigned v) { return ((int16_t)((v & 0x1FFF) << 3)) >> 3; }
void worldComposeGauge(uint8_t* fb, const CtFrameWorld* fr) {
  if (g_picUnseen) return;
  const CtFrameWorldM7* m7 = &fr->m7; const CtFramePalette* fp = fr->pal; const CtFrameLines* fl = &fr->lines;
  const uint8_t wh0 = fl->wh0, wh1 = fl->wh1;                      // (the NMI's shadows: the last pass's)
  const int cgwsel = fl->cgwsel, cgadsub = fl->cgadsub, tm = fl->tm;
  const int fix[3] = { fl->fixR, fl->fixG, fl->fixB };            // R, G, B
  const int xc = owS13(fl->m7x), yc = owS13(fl->m7y);
  const int hs = owS13(fl->m7hofs), vs = owS13(fl->m7vofs);
  uint8_t opix[OW_WMAX], opri[OW_WMAX], oidx[OW_WMAX];
  for (int y = 0; y < CAMH; y++) {
    int line = y + OW_M7_LINE;
    uint16_t v;
    int A = (int16_t)fl->m7a, B = (int16_t)fl->m7b;
    int C = (int16_t)fl->m7c, D = (int16_t)fl->m7d;
    if (owLn(fl, CT_OWLN_M7A, y + OW_M7_HDMA_LINE, &v)) A = (int16_t)v;   // (the table's entry y: OW_M7_HDMA_LINE)
    if (owLn(fl, CT_OWLN_M7B, y + OW_M7_HDMA_LINE, &v)) B = (int16_t)v;
    if (owLn(fl, CT_OWLN_M7C, y + OW_M7_HDMA_LINE, &v)) C = (int16_t)v;
    if (owLn(fl, CT_OWLN_M7D, y + OW_M7_HDMA_LINE, &v)) D = (int16_t)v;
    int l = wh0, r = wh1;
    if (owLn(fl, CT_OWLN_WIN1PAIR, y, &v)) { l = v & 0xFF; r = v >> 8; }   // a window's edges: entry y (owWin1Line's; the matrix entry y + 1)
    int cH = hs - xc, cV = vs - yc;
    cH = (cH & 0x2000) ? (cH | ~1023) : (cH & 1023);
    cV = (cV & 0x2000) ? (cV | ~1023) : (cV & 1023);
    int sx = ((A * cH) & ~63) + ((B * line) & ~63) + ((B * cV) & ~63) + (xc << 8);
    int sy = ((C * cH) & ~63) + ((D * line) & ~63) + ((D * cV) & ~63) + (yc << 8);
    if (tm & 0x10) worldObjLine(&m7->objs, y, opix, opri, oidx, CAMW, 0); else memset(opix, 0, CAMW);
    uint8_t* dst = fb + (size_t)y * CAMW * 3;
    for (int x = 0; x < CAMW; x++) {
      int bg = 0;
      if (tm & 0x01) {
        int xp = ((sx + A * x) >> 8) & 0x3FF, yp = ((sy + C * x) >> 8) & 0x3FF;
        bg = m7->px[m7->cell[(yp >> 3) * 128 + (xp >> 3)]][(yp & 7) * 8 + (xp & 7)];
      }
      int ci = 0, layer = 5;                                         // 5 = the backdrop
      if (opix[x] && opri[x] >= 1) { ci = opix[x]; layer = 4; }
      else if (bg) { ci = bg; layer = 0; }
      else if (opix[x]) { ci = opix[x]; layer = 4; }
      int math = (layer == 0 && (cgadsub & 0x01)) || (layer == 4 && (cgadsub & 0x10) && (((ci - 0x80) >> 4) & 7) >= 4)
                 || (layer == 5 && (cgadsub & 0x20));
      int inWin = l <= r && x >= l && x <= r;
      int prevent = (cgwsel >> 4) & 3;
      if (prevent == 3 || (prevent == 1 && !inWin) || (prevent == 2 && inWin)) math = 0;
      for (int ch = 0; ch < 3; ch++) {
        int c5 = fp->rgb[ci][ch] >> 3;
        if (math && !(cgwsel & 0x02)) {
          c5 = (cgadsub & 0x80) ? c5 - fix[ch] : c5 + fix[ch];
          if (cgadsub & 0x40) c5 >>= 1;
          if (c5 > 31) c5 = 31; if (c5 < 0) c5 = 0;
        }
        dst[x * 3 + ch] = (uint8_t)((c5 << 3) | (c5 >> 2));
      }
    }
  }
}
void worldComposeMap(uint8_t* fb, const CtFrameWorld* fr) {
  if (g_picUnseen) return;
  const CtFrameWorldM7* m7 = &fr->m7; const CtFramePalette* fp = fr->pal; const CtFrameLines* fl = &fr->lines;
  const uint8_t wh0 = fl->wh0, wh1 = fl->wh1;                      // (the NMI's shadows: the last pass's)
  const int cgwsel = fl->cgwsel, cgadsub = fl->cgadsub, tm = fl->tm;
  int fix[3] = { fl->fixR, fl->fixG, fl->fixB };                  // R, G, B
  const int xc = owS13(fl->m7x), yc = owS13(fl->m7y);
  const int hs = owS13(fl->m7hofs), vs = owS13(fl->m7vofs);
  const int mz = owMosaicSize(fl), mo = owMosaicOn(fl, 0);
  uint8_t opix[OW_WMAX], opri[OW_WMAX], oidx[OW_WMAX];
  for (int y = 0; y < CAMH; y++) {
    uint16_t v;
    if (owLn(fl, CT_OWLN_FIX, y + OW_MAP_FIXLINE, &v)) {              // a $2132 write: bits 5 / 6 / 7 pick red / green / blue
      if (v & 0x20) fix[0] = v & 0x1F;
      if (v & 0x40) fix[1] = v & 0x1F;
      if (v & 0x80) fix[2] = v & 0x1F;
    }
    int A = (int16_t)fl->m7a, B = (int16_t)fl->m7b, C = (int16_t)fl->m7c, D = (int16_t)fl->m7d;
    if (owLn(fl, CT_OWLN_M7A, y + OW_M7_HDMA_LINE, &v)) A = (int16_t)v;   // (world 0's turning map: C6/E9F5's tables)
    if (owLn(fl, CT_OWLN_M7B, y + OW_M7_HDMA_LINE, &v)) B = (int16_t)v;
    if (owLn(fl, CT_OWLN_M7C, y + OW_M7_HDMA_LINE, &v)) C = (int16_t)v;
    if (owLn(fl, CT_OWLN_M7D, y + OW_M7_HDMA_LINE, &v)) D = (int16_t)v;
    int line = (mo ? y - y % mz : y) + OW_M7_LINE;
    int cH = hs - xc, cV = vs - yc;
    cH = (cH & 0x2000) ? (cH | ~1023) : (cH & 1023);
    cV = (cV & 0x2000) ? (cV | ~1023) : (cV & 1023);
    int sx = ((A * cH) & ~63) + ((B * line) & ~63) + ((B * cV) & ~63) + (xc << 8);
    int sy = ((C * cH) & ~63) + ((D * line) & ~63) + ((D * cV) & ~63) + (yc << 8);
    if (tm & 0x10) worldObjLine(&m7->objs, y, opix, opri, oidx, CAMW, 0); else memset(opix, 0, CAMW);
    uint8_t* dst = fb + (size_t)y * CAMW * 3;
    for (int x = 0; x < CAMW; x++) {
      int bg = 0;
      if (tm & 0x01) {
        int xm = mo ? x - x % mz : x;
        int xp = ((sx + A * xm) >> 8) & 0x3FF, yp = ((sy + C * xm) >> 8) & 0x3FF;
        bg = m7->px[m7->cell[(yp >> 3) * 128 + (xp >> 3)]][(yp & 7) * 8 + (xp & 7)];
      }
      int ci = 0, layer = 5;                                         // 5 = the backdrop
      if (opix[x] && opri[x] >= 1) { ci = opix[x]; layer = 4; }
      else if (bg) { ci = bg; layer = 0; }
      else if (opix[x]) { ci = opix[x]; layer = 4; }
      int math = (layer == 0 && (cgadsub & 0x01)) || (layer == 4 && (cgadsub & 0x10) && (((ci - 0x80) >> 4) & 7) >= 4)
                 || (layer == 5 && (cgadsub & 0x20));
      int inWin = wh0 <= wh1 && x >= wh0 && x <= wh1;
      int prevent = (cgwsel >> 4) & 3, clip = (cgwsel >> 6) & 3;
      if (prevent == 3 || (prevent == 1 && !inWin) || (prevent == 2 && inWin)) math = 0;
      int black = clip == 3 || (clip == 1 && !inWin) || (clip == 2 && inWin);
      for (int ch = 0; ch < 3; ch++) {
        int c5 = black ? 0 : fp->rgb[ci][ch] >> 3;
        if (math && !(cgwsel & 0x02)) {
          c5 = (cgadsub & 0x80) ? c5 - fix[ch] : c5 + fix[ch];
          if (cgadsub & 0x40) c5 >>= 1;
          if (c5 > 31) c5 = 31; if (c5 < 0) c5 = 0;
        }
        dst[x * 3 + ch] = (uint8_t)((c5 << 3) | (c5 >> 2));
      }
    }
  }
}
// The overworld's picture on one view (CtFrameWorldView). A pass changes no state; while g_mot is set every pixel's
// owner is recorded (motion.h).
void worldComposeAt(uint8_t* fb, const CtFrameWorld* fr, const CtFrameWorldView* vw) {
  if (g_picUnseen) return;
  const CtFrameWorldMap* mp = &fr->map; const CtFramePalette* fp = fr->pal; const CtFrameLines* fl = &fr->lines;
  const CtFrameWindows* fw = fr->win; const CtFrameWorldObjs* fo = &fr->objs;
  const int W = vw->W, X0 = vw->X0;
  // The colour math is per world: the CGADSUB shadow $0046, pushed to $2131 every frame (C2/0296) and set by each
  // world's load script (op 0x13 at $7F:0405). Every register below is the shadow as the NMI pushed it before this
  // frame's pass (C2/0240-02AD, then C2/0333 JSR C2/051D). ow_colour_math_per_world.md; overworld.md.
  const int zp = fl->on;                                   // (the registers: the line records' as the NMI pushed them)
  const int cgadsub  = zp ? fl->cgadsub : 0x44;
  const int mathBg3  = (cgadsub & 0x04) != 0;           // $2131 bit2 = colour math on BG3
  const int mathHalf = (cgadsub & 0x40) != 0;           // bit6 = halve the result
  const int mathSub  = (cgadsub & 0x80) != 0;           // bit7 = subtract instead of add
  // ...and the main-screen layers: the same NMI block's `LDA $41 / STA $212C` (C2/027D). World scripts change it (the
  // attract's world-5 flyover turns BG3 off with $0041 = $13, C2:1290).
  const int tmain    = zp ? fl->tm : 0x17;
  // ...and the operand: CGWSEL from $45 and the fixed colour from $47 / $49 / $48 (C2/029B: blue | 80, green | 40,
  // red | 20). CGWSEL bit 1 set = the sub screen, clear = the fixed colour (snes/ppu.c ppu_handlePixel's arm, applied
  // after the painters below from the layer each pixel ended on).
  const int cgwsel   = zp ? fl->cgwsel : 0x02;
  const int mathFix  = !(cgwsel & 0x02);
  static uint8_t mlayer[CAMH * OW_WMAX];                   // ppu.c's mainLayer: 0-3 BG, 4 OBJ pal 4-7, 6 OBJ pal 0-3, 5 backdrop
  // Which BG1/BG2 pixels are opaque, and at which priority: bit0 BG1p1, bit1 BG2p1, bit2 BG1p0, bit3 BG2p0 -- what an OBJ
  // pixel is measured against (ppu.c layersPerMode[8], mode 1 with the BG3 priority bit, $1E = $09: BG3p1 / OBJ3 / BG1p1 /
  // BG2p1 / OBJ2 / BG1p0 / BG2p0 / OBJ1 / OBJ0 / BG3p0).
  static uint8_t bgCover[CAMH * OW_WMAX];
  const uint8_t hdmaEn = fl->hdmaen;
  const int subOwn = zp && ((fl->ts & 0x13) != (tmain & 0x13)) && mathBg3 && !mathFix;   // owComposeSub
  // ...and the sub screen as the operand of every other layer CGADSUB enables (BG1, BG2, OBJ palettes 4-7, the backdrop):
  // ppu_handlePixel's `mathEnabled && addSubscreen` arm, applied below from the layer each pixel ended on.
  const int subGen = zp && !mathFix && (cgadsub & 0x33);
  if (subOwn || subGen) owComposeSub(vw, mp, fp, fl, fo);
  for (int y = 0; y < CAMH; y++) {
    uint8_t* dst = fb + (size_t)y * W * 3;
    uint16_t bg2hL = mp->bg2h, bg2vL = mp->bg2v;                 // BG2's scroll on this line: HDMA's when a channel feeds it
    uint16_t bg1vL = mp->bg1v;                                     // and BG1's VOFS (1F5's wave: $C6:E595's channel 3)
    uint16_t bg1hL = mp->bg1h;                                     // and BG1's HOFS (1F7's static: C2/7A56's channel 1)
    const int ly = owLineY(vw, y);                                     // (the table line: the view's nearest, R6)
    if (hdmaEn & 0x06) { uint16_t hv;
      if (owLn(fl, CT_OWLN_BG1H, ly + OW_HDMA_LINE, &hv)) bg1hL = hv;
      if (owLn(fl, CT_OWLN_BG2H, ly + OW_HDMA_LINE, &hv)) bg2hL = hv;
      if (owLn(fl, CT_OWLN_BG2V, ly + OW_HDMA_LINE, &hv)) bg2vL = hv; }
    if (hdmaEn & 0x08) { uint16_t hv; if (owLn(fl, CT_OWLN_BG1V, ly + OW_HDMA_LINE, &hv)) bg1vL = hv; }
    const CtFrameWorldLand* land[2];
    const int lineH[2] = { owLandH(vw, 0, y, bg1hL, &land[0]), owLandH(vw, 1, y, bg2hL, &land[1]) }, lineV[2] = { owLandV(land[0], 0, bg1vL), owLandV(land[1], 1, bg2vL) };
    uint8_t rowBuf[3][OW_ROWMAX]; const uint8_t* row[3] = { owNoRow, owNoRow, owNoRow };
    for (int bg = 0; bg < 2; bg++) {
      if (!(tmain & (1 << bg))) continue;             // $212C bit0 BG1 / bit1 BG2
      uint8_t* p = owLayerRow(vw, mp, land[bg], fl, bg, lineH[bg], lineV[bg], y, rowBuf[bg]);
      row[bg] = p;
      // Window 2 masks the layer on the main screen: W12SEL $38 (bit 3 / 7: window 2 on BG1 / BG2, bit 2 / 6 inverts it)
      // and TMW $43 (bit 0 / 1). Its edges: channel 2's WH2 / WH3 (C2/7957's DMAP 41 over $2128) on line y, else the
      // pushed $3D / $3E. overworld.md, "Host drawing notes".
      if (zp && (fl->tmw & (1 << bg)) && (fl->w12sel & (0x08 << (4 * bg))) && !(fl->w12sel & (0x02 << (4 * bg)))) {
        int l2 = fl->wh2, r2 = fl->wh3; uint16_t v2;
        if ((hdmaEn & 0x04) && owLn(fl, CT_OWLN_WIN2, ly, &v2)) { l2 = v2 & 0xFF; r2 = v2 >> 8; }
        for (int x = 0; x < W; x++) {
          int sx = x - X0, in2 = (sx >= l2 && sx <= r2) ^ ((fl->w12sel & (0x04 << (4 * bg))) != 0);
          if (in2) p[x] = 0;
        }
      }
    }
    if (mp->haveBg3 && (tmain & 0x04)) row[2] = owLayerRow(vw, mp, NULL, fl, 2, fl->bg3h[ly], mp->bg3v, y, rowBuf[2]);   // ($212C bit2)
    for (int x = 0; x < W; x++) {
      int p0 = -1, p1 = -1, p0bg = 5, p1bg = 5;
      bgCover[y * W + x] = 0;
      for (int bg = 0; bg < 2; bg++) {                 // BG1 over BG2 (both transparent at idx 0)
        if (!row[bg][x]) continue;
        const int pr = row[bg][x] >> 7, v = row[bg][x] & ~OW_PRI;
        bgCover[y * W + x] |= (uint8_t)(pr ? (1 << bg) : (4 << bg));
        if (pr) { if (p1 < 0) { p1 = v; p1bg = bg; } }     // priority-1 = foreground
        else if (p0 < 0) { p0 = v; p0bg = bg; }            // priority-0 = background
      }
      int ci = (p1 >= 0) ? p1 : p0;                    // background = topmost visible (p1 over p0)
      if (g_mot) g_mot->own[y * W + x] = (uint8_t)(p1 >= 0 ? (p1bg ? CT_MOT_BG2F : CT_MOT_BG1F) : p0 >= 0 ? (p0bg ? CT_MOT_BG2 : CT_MOT_BG1)
                                                    : CT_MOT_BG1);
      mlayer[y * W + x] = (uint8_t)((p1 >= 0) ? p1bg : (p0 >= 0) ? p0bg : 5);
      int bg3Math = 0;
      if (ci < 0 && row[2][x]) {                       // BG3 under: the drifting ocean texture
        ci = row[2][x] & ~OW_PRI; bg3Math = 1; mlayer[y * W + x] = 2; if (g_mot) g_mot->own[y * W + x] = CT_MOT_BG3;
      }
      if (ci < 0) ci = 0;                              // backdrop (CGRAM 0)
      // The priority-0 BG3 texture is mathed too, not only the clouds (saves/ow_w0.state: CGADSUB = 0x44, half add on
      // BG3 only; CGWSEL = 0x02, operand = the sub screen, TS = $13). This branch is reached only where BG1 and BG2 are
      // transparent, so the sub screen is its backdrop, the fixed colour $2132 = (0,0,0), and the half-add reduces to
      // the BG3 colour halved in 5-bit space.
      if (bg3Math && subOwn) {                         // the sub screen of its own (owComposeSub)
        const uint8_t* sp = owSubScr + ((size_t)y * W + x) * 3;
        for (int ch = 0; ch < 3; ch++) {
          int m5 = fp->rgb[ci][ch] >> 3, s5 = sp[ch] >> 3, o5 = mathSub ? m5 - s5 : m5 + s5;
          if (mathHalf) o5 >>= 1;
          if (o5 > 31) o5 = 31; if (o5 < 0) o5 = 0;
          dst[x * 3 + ch] = (uint8_t)((o5 << 3) | (o5 >> 2));
        }
      } else if (bg3Math && mathBg3 && !mathFix) {
        for (int ch = 0; ch < 3; ch++) {                // the sub screen here is its backdrop, the fixed
          int o5 = fp->rgb[ci][ch] >> 3;                 // colour $2132 = (0,0,0) in every world, so add or
          if (mathHalf) o5 >>= 1;                       //   subtract is a no-op and only the half applies
          dst[x * 3 + ch] = (uint8_t)((o5 << 3) | (o5 >> 2));
        }
      } else {
        dst[x * 3] = fp->rgb[ci][0]; dst[x * 3 + 1] = fp->rgb[ci][1]; dst[x * 3 + 2] = fp->rgb[ci][2];
      }
    }
  }
  { static uint8_t owBgOnly[OW_WMAX * CAMH * 3];       // the picture before any sprite: what a moving one uncovers
    if (g_mot) { memcpy(owBgOnly, fb, (size_t)W * CAMH * 3);
                 // ...under the world's fixed-colour math as the frame will be (1999 A.D. subtracts 16 a channel from the
                 // whole map): an uncovered pixel lit brighter than its neighbours read as an outline round each sprite
                 if (mathFix) {
                   const int clip = (cgwsel >> 6) & 3, prevent = (cgwsel >> 4) & 3;
                   const int fx[3] = { zp ? fl->fixR : 0, zp ? fl->fixG : 0, zp ? fl->fixB : 0 };
                   for (int i = 0; i < W * CAMH; i++) {
                     uint8_t* d = owBgOnly + (size_t)i * 3; int L = mlayer[i];
                     if (clip == 3) d[0] = d[1] = d[2] = 0;
                     if (L >= 6 || !(cgadsub & (1 << L)) || prevent == 3) continue;
                     for (int ch = 0; ch < 3; ch++) {
                       int o5 = d[ch] >> 3; o5 = mathSub ? o5 - fx[ch] : o5 + fx[ch];
                       if (mathHalf) o5 >>= 1; if (o5 > 31) o5 = 31; if (o5 < 0) o5 = 0;
                       d[ch] = (uint8_t)((o5 << 3) | (o5 >> 2));
                     }
                   }
                 }
                 g_mot->canvas = owBgOnly; g_mot->cW = W; g_mot->cH = CAMH; g_mot->canvasX0 = 0; g_mot->canvasY0 = 0;
                 g_mot->mx0 = 0; g_mot->mx1 = W; } }
  if (tmain & 0x10) {                             // $212C bit4: the OBJ layer, under BG3's priority-1 clouds
    uint8_t opix[OW_WMAX], opri[OW_WMAX], oidx[OW_WMAX]; int16_t pidx[OW_WMAX];
    static int oamTag[CT_FRAME_FREE_MAX]; for (int i = 0; i < CT_FRAME_FREE_MAX; i++) oamTag[i] = -1;
    for (int y = 0; y < CAMH; y++) {
      owObjLineAt(fo, vw, y, opix, opri, oidx, pidx, X0 > 0);      // (the widescreen: the uncut pieces)
      uint8_t* dst = fb + (size_t)y * W * 3;
      for (int x = 0; x < W; x++) {
        if (!opix[x]) continue;
        int tag = 0;
        if (g_mot) {                                                    // its piece: an object of the motion record, keyed
          int i = X0 > 0 ? pidx[x] : oidx[x];                           //   by the object it comes from (not the OAM slot)
          if (oamTag[i] < 0) {
            int ox, oy, key;
            // (an object's pieces move together: its place, not the piece's -- an animation's frames list other pieces)
            const int g = X0 > 0 ? fo->piece[i].fig : fo->fig[i];
            if (g != CT_FRAME_NO_FIG) { const CtFrameWorldFig* q = &fr->figs.e[g]; ox = q->x; oy = q->y; key = q->key; }
            else { ox = fo->o.e[i].x; oy = fo->o.e[i].y; key = 0x10000 + i; }   // (an entry no figure of this world made)
            oamTag[i] = CtMotSprite(g_mot, key, ox + mp->bg1h, oy + mp->bg1v);
          }
          tag = oamTag[i];
        }
        if (g_owNatRec && tag >= CT_MOT_SPR && g_owNatRec->n < OW_NAT_MAX) {   // (the native frames between: the OBJ layer,
          OwNatSpx* q = &g_owNatRec->s[g_owNatRec->n++];                       //  covered or not, at its object's place)
          q->x = (int16_t)x; q->y = (int16_t)y; q->ci = opix[x]; q->pri = opri[x]; q->tag = (uint8_t)tag;
        }
        uint8_t cov = bgCover[y * W + x];
        if (opri[x] == 2 && (cov & 0x03)) continue;                     // OBJ2 is under BG1p1 / BG2p1
        if (opri[x] < 2 && (cov & 0x0F)) continue;                      // OBJ1 / OBJ0 under every BG1/BG2 pixel
        dst[x * 3] = fp->rgb[opix[x]][0]; dst[x * 3 + 1] = fp->rgb[opix[x]][1]; dst[x * 3 + 2] = fp->rgb[opix[x]][2];
        mlayer[y * W + x] = (uint8_t)((((opix[x] - 0x80) >> 4) & 7) >= 4 ? 4 : 6);   // ppu.c: OBJ palettes 0-3 never math
        if (g_mot) g_mot->own[y * W + x] = (uint8_t)(tag | (opri[x] == 3 ? CT_MOT_FRONT : 0));
      }
    }
  }
  // The sub screen as window 1's mask sees it (owWindow1Pass): BG1 + BG2 + OBJ before the clouds' math.
  static uint8_t owSubFb[OW_WMAX * CAMH * 3];
  memcpy(owSubFb, fb, (size_t)W * CAMH * 3);
  // The clouds: BG3 priority-1 tiles are the topmost layer in mode 1 with BG3 priority. With CGADSUB ($46) = 0x44 they
  // half-add with the sub screen (BG1+BG2+OBJ, TS=$13), which is what the framebuffer holds underneath.
  if (mp->haveBg3 && (tmain & 0x04))                    // $212C bit2
    for (int y = 0; y < CAMH; y++) {
      uint8_t* dst = fb + (size_t)y * W * 3;
      uint8_t rowBuf[OW_ROWMAX]; const uint8_t* row = owLayerRow(vw, mp, NULL, fl, 2, fl->bg3h[owLineY(vw, y)], mp->bg3v, y, rowBuf);
      for (int x = 0; x < W; x++) {
        if (row[x] < OW_PRI) continue;
        const int v3 = row[x] & ~OW_PRI;
        // ...in 5-bit space, as the SNES does: out5 = (main5 + sub5) >> 1 per channel, then back to 8-bit (checked
        // against the oracle's frame of saves/ow_w0.state). fp->rgb[] is (v5<<3)|(v5>>2), so >>3 recovers v5.
        mlayer[y * W + x] = 2;
        // (owners: an opaque cloud moves with BG3; a translucent one -- the half-add over the map, 600 A.D.'s mist over the
        //  whole world -- keeps the map's: the picture is mostly the map's, and BG3's own drift moved it all.)
        if (g_mot && (!mathBg3 || mathFix)) g_mot->own[y * W + x] = CT_MOT_CAPF;
        if (!mathBg3 || mathFix) {                    // math off for BG3 (or against the fixed colour, below): opaque
          for (int ch = 0; ch < 3; ch++) dst[x * 3 + ch] = fp->rgb[v3][ch];
          continue;
        }
        for (int ch = 0; ch < 3; ch++) {
          int m5 = fp->rgb[v3][ch] >> 3, s5 = (subOwn ? owSubScr[((size_t)y * W + x) * 3 + ch] : dst[x * 3 + ch]) >> 3;
          int o5 = mathSub ? m5 - s5 : m5 + s5;         // $2131 bit7 = subtract
          if (mathHalf) o5 >>= 1;                       // bit6 = half (600 A.D. has it clear: full add)
          if (o5 > 31) o5 = 31; if (o5 < 0) o5 = 0;     // the PPU clamps in 5-bit space
          dst[x * 3 + ch] = (uint8_t)((o5 << 3) | (o5 >> 2));
        }
      }
    }
  // The sub-screen operand (CGWSEL bit 1 set) on the layers the painters above left unmathed (BG1, BG2, OBJ palettes
  // 4-7, the backdrop): the main pixel plus or minus the sub screen's, halved on bit 6; where the sub screen is its
  // backdrop, the fixed colour and no half. overworld.md, "Host drawing notes".
  if (subGen) {
    const int prevent = (cgwsel >> 4) & 3;
    int fix[3] = { fl->fixR, fl->fixG, fl->fixB };   // R, G, B
    for (int y = 0; y < CAMH; y++) {
      uint8_t* dst = fb + (size_t)y * W * 3;
      owFixLine(fl, owLineY(vw, y), fix);
      for (int x = 0; x < W; x++) {
        int L = mlayer[y * W + x];
        if (L == 2 || L >= 6 || !(cgadsub & (1 << L)) || prevent == 3) continue;
        if (prevent == 1 || prevent == 2) {
          int inWin = zp ? owColorWin(fl, owLineY(vw, y), x - X0) : 0;
          if ((prevent == 1 && !inWin) || (prevent == 2 && inWin)) continue;
        }
        const int opq = owSubOpq[(size_t)y * W + x];
        const uint8_t* sp = owSubScr + ((size_t)y * W + x) * 3;
        for (int ch = 0; ch < 3; ch++) {
          int m5 = dst[x * 3 + ch] >> 3, s5 = opq ? sp[ch] >> 3 : fix[ch], o5 = mathSub ? m5 - s5 : m5 + s5;
          if (mathHalf && opq) o5 >>= 1;
          if (o5 > 31) o5 = 31; if (o5 < 0) o5 = 0;
          dst[x * 3 + ch] = (uint8_t)((o5 << 3) | (o5 >> 2));
        }
      }
    }
  }
  // The fixed-colour operand (CGWSEL bit 1 clear), ppu_handlePixel's arm: the main pixel on a layer CGADSUB enables,
  // plus or minus the fixed colour, halved on bit 6, clamped to 0..31. CGWSEL's clip (bits 6-7) and prevent (bits 4-5)
  // modes 1 and 2 test the colour window (owColorWin). overworld.md, "Host drawing notes".
  if (mathFix) {
    const int clip = (cgwsel >> 6) & 3, prevent = (cgwsel >> 4) & 3;
    int fix[3] = { zp ? fl->fixR : 0, zp ? fl->fixG : 0, zp ? fl->fixB : 0 };   // R, G, B
    for (int y = 0; y < CAMH; y++) {
      uint8_t* dst = fb + (size_t)y * W * 3;
      owFixLine(fl, owLineY(vw, y), fix);
      for (int x = 0; x < W; x++) {
        int L = mlayer[y * W + x];
        int inWin = (clip == 1 || clip == 2 || prevent == 1 || prevent == 2) && zp ? owColorWin(fl, owLineY(vw, y), x - X0) : 0;
        if (clip == 3 || (clip == 1 && !inWin) || (clip == 2 && inWin)) { dst[x * 3] = dst[x * 3 + 1] = dst[x * 3 + 2] = 0; }
        if (L >= 6 || !(cgadsub & (1 << L)) || prevent == 3 || (prevent == 1 && !inWin) || (prevent == 2 && inWin)) continue;
        for (int ch = 0; ch < 3; ch++) {
          int o5 = dst[x * 3 + ch] >> 3;
          o5 = mathSub ? o5 - fix[ch] : o5 + fix[ch];
          if (mathHalf) o5 >>= 1;
          if (o5 > 31) o5 = 31; if (o5 < 0) o5 = 0;
          dst[x * 3 + ch] = (uint8_t)((o5 << 3) | (o5 >> 2));
        }
      }
    }
  }
  // Window 1 (the attract's world-5 left-edge wipe, op 4E): masks the main screen's BG1/BG2/OBJ inside it, last.
  owWindow1Pass(fb, owSubFb, vw, mp, fp, fl, fw);
}

// The frame between two overworld frames at `t` (/256), k x k output pixels a picture pixel, drawn from what the
// frame is made of (OwNat) in worldComposeAt's own order; the screen-fixed pixels come from the frame. 0 = cannot
// (the caller reprojects). overworld.md, "Host drawing notes".
// Does the frame hold what owRasterNative does not draw: a line table that moves BG1 or BG2 (the record's static, the waves),
// or a sub screen added to more than BG3 (the record's green grid) or unlike the main one (the Black Omen's rising)?
static int owRasterCannot(const CtFrameWorldMap* mp, const CtFrameLines* fl) {
  if ((fl->cgwsel & 0x02) && ((fl->cgadsub & 0x33) || ((fl->cgadsub & 0x04) && ((fl->ts ^ fl->tm) & 0x13)))) return 1;
  static const uint8_t scroll[4] = { CT_OWLN_BG1H, CT_OWLN_BG2H, CT_OWLN_BG2V, CT_OWLN_BG1V };
  const uint16_t plain[4] = { mp->bg1h, mp->bg2h, mp->bg2v, mp->bg1v };
  if (fl->hdmaen & 0x0E)
    for (int k = 0; k < 4; k++) {
      if (!(fl->hdmaen & (k == 3 ? 0x08 : 0x06))) continue;
      for (int y = 0; y < CAMH; y++)
        if ((fl->have[y] & (1u << scroll[k])) && ((fl->word[scroll[k]][y] ^ plain[k]) & 0x3FF)) return 1;
    }
  return 0;
}
static long owFdiv(long a, long b) { long q = a / b; if ((a % b) && ((a < 0) != (b < 0))) q--; return q; }
static int owWrapD(int d, int n) { d %= n; if (d > n / 2) d -= n; if (d < -n / 2) d += n; return d; }
int owRasterNative(const CtMotFrame* cur, const CtMotFrame* prev, const uint8_t* fb, int w1, int t, int k, uint8_t* out) {
  const OwNat* N = (const OwNat*)cur->owNative;
  if (!N || !N->world || !N->world->lines.on || !cur->valid || !prev || !prev->valid || cur->scene != prev->scene || cur->w != w1 ||
      prev->w != w1 || N->view.W != w1 || k < 1) return 0;
  const CtFrameWorldMap* mp = &N->world->map; const CtFrameWorldView* vw = &N->view; const CtFramePalette* fp = N->world->pal;
  int dcx = owWrapD(cur->camX - prev->camX, 1536), dcy = owWrapD(cur->camY - prev->camY, 1024);
  if (abs(dcx) > 32 || abs(dcy) > 32) return 0;
  // (a mosaic's blocks are the screen's, not the map's: this drawer has none, so the caller moves the frame as it was drawn)
  if (owMosaicOn(&N->world->lines, 0) || owMosaicOn(&N->world->lines, 1) || owMosaicOn(&N->world->lines, 2)) return 0;
  if (owRasterCannot(mp, &N->world->lines)) return 0;               // (...nor these)
  const double tt = t / 256.0, back = 1.0 - tt;
  const int W = w1 * k, H = CAMH * k, X0k = vw->X0 * k;
  double o2x = cur->o2x - back * (cur->o2x - prev->o2x), o2y = cur->o2y - back * (cur->o2y - prev->o2y);
  double o3x = cur->o3x - back * (cur->o3x - prev->o3x), o3y = cur->o3y - back * (cur->o3y - prev->o3y);
  if (cur->qFrac && prev->qFrac && !g_ctMotNoFrac) {
    o2x = prev->q2x + (cur->q2x - prev->q2x) * tt; o2y = prev->q2y + (cur->q2y - prev->q2y) * tt;
    o3x = prev->q3x + (cur->q3x - prev->q3x) * tt; o3y = prev->q3y + (cur->q3y - prev->q3y) * tt;
  }
  if (fabs(o2x - cur->o2x) > 32 || fabs(o2y - cur->o2y) > 32) { o2x = cur->o2x; o2y = cur->o2y; }
  if (fabs(o3x - cur->o3x) > 32 || fabs(o3y - cur->o3y) > 32) { o3x = cur->o3x; o3y = cur->o3y; }
  // each layer's scroll at t, in 1/k pixels (at t = 256 the frame's own: the camera's whole pixel, the offsets' floor) --
  // each the floor of its whole sum, camera and offset together, as fieldnative.c does: a layer held to the screen lands
  // exactly, never a quarter pixel off with a column of its other side at the edge
  #define FLK(p) ((long)floor((p) * k + 1e-9))
  double cdx, cdy; CtMotCamShift(cur, prev, tt, dcx, dcy, &cdx, &cdy);   // (its continuous place: CtMotFit)
  const double camXt = mp->bg1h + cdx, camYt = mp->bg1v + cdy;
  const long c1x = FLK(camXt), c1y = FLK(camYt);
  const long c2x = FLK(camXt + o2x) + (long)(mp->bg2h - mp->bg1h - cur->o2x) * k;
  const long c2y = FLK(camYt + o2y) + (long)(mp->bg2v - mp->bg1v - cur->o2y) * k;
  const long c3x = FLK(camXt + o3x) + (long)(mp->bg3h - mp->bg1h - cur->o3x) * k;
  const long c3y = FLK(camYt + o3y) + (long)(mp->bg3v - mp->bg1v - cur->o3y) * k;
  // the registers, as worldComposeAt reads them (the frame's line records)
  const CtFrameLines* fl = &N->world->lines;
  const int cgadsub = fl->cgadsub, tmain = fl->tm, cgwsel = fl->cgwsel;
  const int mathBg3 = (cgadsub & 0x04) != 0, mathHalf = (cgadsub & 0x40) != 0, mathSub = (cgadsub & 0x80) != 0;
  const int mathFix = !(cgwsel & 0x02), clip = (cgwsel >> 6) & 3, prevent = (cgwsel >> 4) & 3;
  const int fix[3] = { fl->fixR, fl->fixG, fl->fixB };
  const int bg3On = mp->haveBg3 && (tmain & 0x04);
  // each object's shift at t (its place at t against where this frame drew it), in 1/k pixels: its own step floored as the
  // camera's, less the camera's
  int sx[256], sy[256];
  memset(sx, 0, sizeof sx); memset(sy, 0, sizeof sy);
  for (int i = 0; i < cur->nspr && CT_MOT_SPR + i < 256; i++) {
    int j = 0; while (j < prev->nspr && prev->sprKey[j] != cur->sprKey[i]) j++;
    sx[CT_MOT_SPR + i] = (int)-FLK(cdx); sy[CT_MOT_SPR + i] = (int)-FLK(cdy);   // (new, or a jump: its map place at t)
    if (j < prev->nspr) {                             // (new, or a jump: where this frame has it on the screen)
      int wx = owWrapD(cur->sprX[i] - prev->sprX[j], 1536), wy = owWrapD(cur->sprY[i] - prev->sprY[j], 1024);
      if (abs(wx) <= 32 && abs(wy) <= 32) {
        double sdx, sdy; CtMotSprShift(cur, i, prev, j, tt, wx, wy, &sdx, &sdy);
        sx[CT_MOT_SPR + i] = (int)(FLK(sdx) - FLK(cdx)); sy[CT_MOT_SPR + i] = (int)(FLK(sdy) - FLK(cdy)); }
    }
  }
  #undef FLK
  // the OBJ layer at t: colour index (0 = none) and priority
  static uint8_t* sci; static uint8_t* spr; static size_t sN;
  if (sN < (size_t)W * H) {
    free(sci); free(spr); sci = (uint8_t*)malloc((size_t)W * H); spr = (uint8_t*)malloc((size_t)W * H);
    sN = (sci && spr) ? (size_t)W * H : 0;
  }
  if (!sN) return 0;
  memset(sci, 0, (size_t)W * H);
  if (tmain & 0x10)
    for (int n = 0; n < N->n; n++) {
      const OwNatSpx* q = &N->s[n];
      int Xs = q->x * k + sx[q->tag], Ys = q->y * k + sy[q->tag];
      for (int j = 0; j < k; j++) {
        int Y = Ys + j; if ((unsigned)Y >= (unsigned)H) continue;
        for (int i = 0; i < k; i++) {
          int X = Xs + i; if ((unsigned)X >= (unsigned)W) continue;
          sci[(size_t)Y * W + X] = q->ci; spr[(size_t)Y * W + X] = q->pri;
        }
      }
    }
  const int bright = cur->bright;
  int Y;
  #pragma omp parallel for schedule(dynamic, 16)
  for (Y = 0; Y < H; Y++) {
    const int y1 = Y / k;
    const uint8_t* ownRow = cur->own + (size_t)y1 * w1; const uint8_t* fbRow = fb + (size_t)y1 * w1 * 3;
    uint8_t* o = out + (size_t)Y * W * 3;
    const int wy1 = (int)owFdiv(c1y + Y, k) + OW_BG_VLINE, wy2 = (int)owFdiv(c2y + Y, k) + OW_BG_VLINE;
    const int wy3 = (int)owFdiv(c3y + Y, k) + OW_BG_VLINE, wave = fl->bg3h[y1] - mp->bg3h;   // (row y1's own word)
    // each layer's line from its pixel at the left edge, which `cut` of the k output pixels have left behind
    uint8_t rowBuf[3][OW_ROWMAX]; const uint8_t* row[3] = { owNoRow, owNoRow, owNoRow }; int cut[3] = { 0, 0, 0 };
    for (int bg = 0; bg < 3; bg++) {
      if (bg < 2 ? !(tmain & (1 << bg)) : !bg3On) continue;
      const long left = (bg == 0 ? c1x : bg == 1 ? c2x : c3x) - X0k; const int wx = (int)owFdiv(left, k);
      cut[bg] = (int)(left - (long)wx * k);
      row[bg] = owMapRow(mp, bg < 2 ? vw->land : NULL, bg, wx + (bg == 2 ? wave : 0), bg == 0 ? wy1 : bg == 1 ? wy2 : wy3, w1 + 1, rowBuf[bg]);
    }
    for (int x1 = 0; x1 < w1; x1++) for (int i = 0; i < k; i++, o += 3) {
      const int X = x1 * k + i;
      if (ownRow[x1] == CT_MOT_FIXED) { memcpy(o, fbRow + x1 * 3, 3); continue; }
      int p0 = -1, p1 = -1, p0bg = 5, p1bg = 5, cov = 0;
      for (int bg = 0; bg < 2; bg++) {
        const int e = row[bg][x1 + (i + cut[bg] >= k)];
        if (!e) continue;
        const int pr = e >> 7, v = e & ~OW_PRI;
        cov |= pr ? (1 << bg) : (4 << bg);
        if (pr) { if (p1 < 0) { p1 = v; p1bg = bg; } }
        else if (p0 < 0) { p0 = v; p0bg = bg; }
      }
      int ci = p1 >= 0 ? p1 : p0, ml = p1 >= 0 ? p1bg : p0 >= 0 ? p0bg : 5;
      const int e3 = row[2][x1 + (i + cut[2] >= k)], v3 = e3 & ~OW_PRI, pr3 = e3 >> 7;
      uint8_t c[3];
      if (ci < 0 && v3) {
        ci = v3; ml = 2;
        if (mathBg3 && !mathFix)
          for (int ch = 0; ch < 3; ch++) { int o5 = fp->rgb[ci][ch] >> 3; if (mathHalf) o5 >>= 1; c[ch] = (uint8_t)((o5 << 3) | (o5 >> 2)); }
        else memcpy(c, fp->rgb[ci], 3);
      } else { if (ci < 0) ci = 0; memcpy(c, fp->rgb[ci], 3); }
      const size_t si = (size_t)Y * W + X;
      if (sci[si]) {
        int pri = spr[si];
        if (!((pri == 2 && (cov & 0x03)) || (pri < 2 && (cov & 0x0F)))) {
          memcpy(c, fp->rgb[sci[si]], 3); ml = (((sci[si] - 0x80) >> 4) & 7) >= 4 ? 4 : 6;
        }
      }
      if (v3 && pr3) {                                 // the clouds, over everything
        ml = 2;
        if (!mathBg3 || mathFix) memcpy(c, fp->rgb[v3], 3);
        else for (int ch = 0; ch < 3; ch++) {
          int m5 = fp->rgb[v3][ch] >> 3, s5 = c[ch] >> 3, o5 = mathSub ? m5 - s5 : m5 + s5;
          if (mathHalf) o5 >>= 1;
          if (o5 > 31) o5 = 31;
          if (o5 < 0) o5 = 0;
          c[ch] = (uint8_t)((o5 << 3) | (o5 >> 2));
        }
      }
      if (mathFix) {
        if (clip == 3) c[0] = c[1] = c[2] = 0;
        if (ml < 6 && (cgadsub & (1 << ml)) && prevent != 3)
          for (int ch = 0; ch < 3; ch++) {
            int o5 = c[ch] >> 3; o5 = mathSub ? o5 - fix[ch] : o5 + fix[ch];
            if (mathHalf) o5 >>= 1;
            if (o5 > 31) o5 = 31;
            if (o5 < 0) o5 = 0;
            c[ch] = (uint8_t)((o5 << 3) | (o5 >> 2));
          }
      }
      for (int ch = 0; ch < 3; ch++) o[ch] = bright >= 15 ? c[ch] : bright <= 0 ? 0 : (uint8_t)(c[ch] * bright / 15);
    }
  }
  return 1;
}
