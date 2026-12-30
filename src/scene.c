// scene.c -- the field scene renderer. Split into load (gather a scene's data, from the
// ROM or from ct_assets.dat) and compose (turn it into pixels); both sources feed the
// same compose path, so a .dat render equals a ROM render.
//
// scene header -> tileset L12 (8 chipsets of LZ 4bpp chips + 512 16x16 metatiles,
// + chip animation) and L3 (2bpp + 256 metatiles) + scene palette (+ palette
// animation) -> tilemap (LZ: header, L1, L2, L3, RLE props, +256 upper bank) ->
// composite L3p0,L2p0,L1p0,L2p1,L1p1,L3p1 with SNES main/sub color-math, BG layers
// wrapping to fill -> crop to the scroll mask.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "scene.h"
#include "ct_need.h"
#include "field_vm.h"
#include "lz.h"
#include "assets.h"
#include "widext.h"
#include "map_layers.h"
#include "field_ram.h"

#define SCENE_HDR 0x360000
#define SCENE_TS  0x361C00
#define SCENE_PAL 0x3624C0
#define MAP_PTRS  0x361E00
#define TS_PTRS   0x362220
#define ASM_PTRS  0x362100
#define ASM3_PTRS 0x3621C0
#define ANIM_PTRS 0x3DF290
#define ANIM_REL  0x3DF310
#define ANIM_END  0x3DF9CC
#define PAL_ADDR  0x3DF9C7
#define PAL_ANIM  0x3DFA77
#define PAL_COLOR 0x367380
#define BL1 0x01
#define BL2 0x02
#define BL3 0x04

static uint16_t rd16(const uint8_t* d, size_t o) { return (uint16_t)(d[o] | (d[o + 1] << 8)); }

static uint32_t ptr3(const uint8_t* rom, uint32_t table, int i) {
  uint32_t o = table + (uint32_t)i * 3;
  uint16_t p = rd16(rom, o);
  uint8_t bank = rom[o + 2];
  return (bank == 0 && p == 0) ? 0 : 0x10000u * (bank - 0xC0) + p;
}

static void snes_rgb(uint16_t w, uint8_t* out) {
  int r = w & 0x1F, g = (w >> 5) & 0x1F, b = (w >> 10) & 0x1F;
  out[0] = (uint8_t)((r << 3) | (r >> 2));
  out[1] = (uint8_t)((g << 3) | (g >> 2));
  out[2] = (uint8_t)((b << 3) | (b >> 2));
}

static void decode_tile(const uint8_t* d, int bpp, uint8_t* out) {
  int pairs = bpp / 2;
  for (int y = 0; y < 8; y++)
    for (int x = 0; x < 8; x++) {
      int v = 0, bit = 7 - x;
      for (int p = 0; p < pairs; p++) {
        uint8_t lo = d[p * 16 + y * 2], hi = d[p * 16 + y * 2 + 1];
        v |= ((lo >> bit) & 1) << (2 * p);
        v |= ((hi >> bit) & 1) << (2 * p + 1);
      }
      out[y * 8 + x] = (uint8_t)v;
    }
}

typedef struct { uint16_t chip; uint8_t base, fx, fy, prio; } Corner;
typedef struct { Corner c[4]; } Meta;

static void load_chips(const uint8_t* rom, uint32_t off, int bpp, int n, int base,
                       uint8_t* chips, uint8_t* present) {
  uint8_t* buf = CtNeed(0x20000);
  size_t len = ct_lz_decompress(rom, buf, off);
  int avail = (int)(len / (8 * bpp));
  if (n > avail) n = avail;
  for (int j = 0; j < n; j++) {
    decode_tile(buf + (size_t)j * (8 * bpp), bpp, chips + (size_t)(base + j) * 64);
    present[base + j] = 1;
  }
  free(buf);
}

static void parse_metas(const uint8_t* a, size_t alen, int count, int pal_mul, int sub256, Meta* out) {
  size_t p = 0;
  for (int t = 0; t < count; t++)
    for (int k = 0; k < 4; k++) {
      Corner* c = &out[t].c[k];
      if (p + 1 >= alen) { c->chip = 0; c->base = c->fx = c->fy = c->prio = 0; continue; }
      uint16_t v = (uint16_t)(a[p] | (a[p + 1] << 8)); p += 2;
      uint16_t chip = v & 0x3FF;
      // rebase to the scene chip space; non-scene words map to the 0xFFFF sentinel
      if (sub256) chip = (chip >= 256) ? (uint16_t)(chip - 256) : 0xFFFF;
      else if (chip == 0) chip = 0xFFFF;
      c->chip = chip;
      c->base = (uint8_t)(((v >> 10) & 7) * pal_mul);
      c->fx = (v & 0x4000) ? 1 : 0; c->fy = (v & 0x8000) ? 1 : 0; c->prio = (v & 0x2000) ? 1 : 0;
    }
}

// Read `count` metatiles from a ct_assets.dat blob (4 corners x {chip u16, base u8,
// flags u8: fx|fy<<1|prio<<2}), the inverse of extract_assets.py's _ser_metas.
static void deserialize_metas(const uint8_t* b, int count, Meta* out) {
  for (int t = 0; t < count; t++)
    for (int k = 0; k < 4; k++) {
      const uint8_t* e = b + ((size_t)t * 4 + k) * 4;
      Corner* c = &out[t].c[k];
      c->chip = (uint16_t)(e[0] | (e[1] << 8));
      c->base = e[2];
      c->fx = e[3] & 1; c->fy = (e[3] >> 1) & 1; c->prio = (e[3] >> 2) & 1;
    }
}

// Apply a chip animation set (already-decoded animated chips + descriptors) onto the
// static chips for 60Hz tick `frame`. Pure: no ROM access; used by both data paths.
static void apply_chip_anim_data(uint8_t* chips, uint8_t* present, const uint8_t* animchips,
                                 int anim_chips, const uint8_t* desc, int desc_len, int frame) {
  int p = 0;
  while (p + 2 < desc_len) {
    uint8_t fc = desc[p++];
    if (fc == 0 || fc == 0x80) break;
    int dest = desc[p] | (desc[p + 1] << 8); p += 2;
    int durs[128], total = 0;
    for (int f = 0; f < fc; f++) { durs[f & 127] = desc[p + f]; total += desc[p + f]; }
    p += fc;
    int sel = 0;
    if (total > 0) { int t = frame % total, acc = 0; for (int f = 0; f < fc; f++) { acc += durs[f & 127]; if (t < acc) { sel = f; break; } } }
    int src = 0;
    for (int f = 0; f < fc; f++) { int sc = desc[p] | (desc[p + 1] << 8); p += 2; if (f == sel) src = sc; }
    for (int k = 0; k < 4; k++)
      if (dest + k >= 0 && dest + k < 768 && src + k >= 0 && src + k < anim_chips) {
        memcpy(chips + (size_t)(dest + k) * 64, animchips + (size_t)(src + k) * 64, 64);
        present[dest + k] = 1;
      }
  }
}

// Serialize a tileset's chip-animation descriptors from the ROM into a flat byte
// stream consumed by apply_chip_anim_data: per anim [fc, dest_lo, dest_hi,
// fc*dur_byte, fc*(src_lo,src_hi)], terminated by fc==0. Returns bytes written.
static int build_chip_anim_desc(const uint8_t* rom, uint32_t ts_index, uint8_t* out) {
  uint32_t a = rd16(rom, ANIM_PTRS + ts_index * 2) + ANIM_REL, nearest = ANIM_END;
  for (int i = 0; i < 64; i++) { uint32_t b = rd16(rom, ANIM_PTRS + i * 2) + ANIM_REL; if (b > a && b < nearest) nearest = b; }
  uint32_t p = a; int o = 0;
  while (p < nearest && p + 2 < ANIM_END) {
    uint8_t fc = rom[p++];
    if (fc == 0 || fc == 0x80) break;
    int dest = (rd16(rom, p) - 0x2000) / 16; p += 2;
    out[o++] = fc; out[o++] = (uint8_t)(dest & 0xFF); out[o++] = (uint8_t)(dest >> 8);
    for (int f = 0; f < fc; f++) {
      int nib = rom[p + f] & 0xF0;
      out[o++] = (uint8_t)(nib == 0x10 ? 16 : nib == 0x20 ? 12 : nib == 0x40 ? 8 : nib == 0x80 ? 4 : 0);
    }
    p += fc;
    for (int f = 0; f < fc; f++) { int sc = (rd16(rom, p) - 0x6000) / 32; p += 2; out[o++] = (uint8_t)(sc & 0xFF); out[o++] = (uint8_t)(sc >> 8); }
  }
  out[o++] = 0;
  return o;
}

// Apply a palette animation set (descriptors built by build_pal_anim_desc) at tick
// `frame`, mutating the 128-color palette. Pure. Descriptor per anim:
// [typ, ci, cc, delay, fc, fc*frame_byte, ncolors_lo,hi, ncolors*3 RGB], end typ==0.
static void apply_pal_anim_data(uint8_t pal[128][3], const uint8_t* desc, int desc_len, int frame) {
  int p = 0;
  while (p < desc_len) {
    uint8_t typ = desc[p++];
    if (typ == 0) break;
    int ci = desc[p], cc = desc[p + 1], delay = desc[p + 2], fc = desc[p + 3]; p += 4;
    int frames[256];
    for (int f = 0; f < fc && f < 256; f++) frames[f] = desc[p + f];
    p += fc;
    int ncol = desc[p] | (desc[p + 1] << 8); p += 2;
    const uint8_t* colors = desc + p; p += ncol * 3;
    int step = frame / (delay < 1 ? 1 : delay);
    if (typ == 0x30 || typ == 0x20) {
      int n = cc + 1;
      if (n <= 0 || ci + n > 128) continue;
      uint8_t tmp[129][3];
      for (int i = 0; i < n; i++) memcpy(tmp[i], pal[ci + i], 3);
      int steps = step % n;
      for (int s = 0; s < steps; s++) {
        if (typ == 0x30) {
          uint8_t last[3]; memcpy(last, tmp[n - 1], 3);
          for (int i = n - 1; i > 0; i--) memcpy(tmp[i], tmp[i - 1], 3);
          memcpy(tmp[0], last, 3);
        } else {
          uint8_t first[3]; memcpy(first, tmp[0], 3);
          for (int i = 0; i < n - 1; i++) memcpy(tmp[i], tmp[i + 1], 3);
          memcpy(tmp[n - 1], first, 3);
        }
      }
      for (int i = 0; i < n; i++) memcpy(pal[ci + i], tmp[i], 3);
    } else if (fc > 0 && ncol > 0) {
      int sel = frames[step % fc];
      int src = sel * cc;
      for (int i = 0; i < cc && ci + i < 128 && src + i < ncol; i++) memcpy(pal[ci + i], colors + (size_t)(src + i) * 3, 3);
    }
  }
}

// Serialize a scene's palette-animation set from the ROM into the flat stream that
// apply_pal_anim_data consumes. Returns bytes written.
static int build_pal_anim_desc(const uint8_t* rom, int index, uint8_t* out) {
  int o = 0;
  if (index * 2 + 1 < 0xB6) {
    uint32_t p = PAL_ANIM + rd16(rom, PAL_ADDR + index * 2), end = PAL_ANIM + 0x56E;
    while (p < end) {
      uint8_t idb = rom[p++];
      if (idb == 0) break;
      int typ = idb & 0xF0;
      if (typ != 0x80 && typ != 0x30 && typ != 0x20 && typ != 0x10) continue;
      int ci = rom[p], cc = rom[p + 1], delay = rom[p + 2]; p += 3;
      int fc = 0, frames[256], ncol = 0; uint8_t colbuf[256 * 3];
      if (typ == 0x80 || typ == 0x10) {
        uint32_t addr = (uint32_t)(rd16(rom, p) - 0x7380); p += 3;
        fc = (idb & 0x0F) + 1;
        int maxf = 0;
        for (int f = 0; f < fc && f < 256; f++) { frames[f] = (typ == 0x80) ? rom[p++] : f; if (frames[f] > maxf) maxf = frames[f]; }
        ncol = (maxf + 1) * cc;
        if (ncol > 256) ncol = 256;
        uint32_t cp = PAL_COLOR + addr;
        for (int i = 0; i < ncol; i++) snes_rgb(rd16(rom, cp + i * 2), colbuf + (size_t)i * 3);
      }
      out[o++] = (uint8_t)typ; out[o++] = (uint8_t)ci; out[o++] = (uint8_t)cc; out[o++] = (uint8_t)delay; out[o++] = (uint8_t)fc;
      for (int f = 0; f < fc; f++) out[o++] = (uint8_t)frames[f];
      out[o++] = (uint8_t)(ncol & 0xFF); out[o++] = (uint8_t)(ncol >> 8);
      for (int i = 0; i < ncol * 3; i++) out[o++] = colbuf[i];
    }
  }
  out[o++] = 0;
  return o;
}

// The top BG pixel's level against the sprites, per pixel of the screen that is being drawn (CtFieldSceneObjLevels):
// the pass marks each pixel it writes, so the last layer written decides. The field's BGMODE is 09 on every frame
// (C0/EA7B `LDA #09 / STA $2105`: mode 1 with BG3's priority bit), so the order is BG3.1 > OBJ3 > BG1.1 > BG2.1 > OBJ2
// > BG1.0 > BG2.0 > OBJ1 > BG3.0 > OBJ0 and a level is the lowest OBJ priority that still wins the pixel: BG3.1 4
// (none does), BG1.1 / BG2.1 3, BG1.0 / BG2.0 2, BG3.0 1, no BG pixel 0. NULL = not asked for.
static uint8_t* gDrawLvl;
#define BG_OBJ_LVL(bit, prio) ((uint8_t)((bit) == BL3 ? ((prio) ? 4 : 1) : ((prio) ? 3 : 2)))
// A layer whose scroll HDMA gives a line at a time (CtFieldSceneSetBg3Rows): canvas row gDrawRowY0 + r shows the layer
// gDrawRowDx[r] pixels further along than the layer's own offset, for r < gDrawRowN. NULL = one offset for every row.
static const int16_t* gDrawRowDx; static int gDrawRowN, gDrawRowY0;
// The canvas pixels a layer's VRAM tilemap draws instead of its map (CtFieldSceneSetRing): draw_layer leaves them out
// and draw_ring puts the tilemap's cells there. NULL = none.
static const uint8_t* gDrawSkip;
static const uint8_t* gDrawAway;         // CtFieldSceneSetAway's cells for the layer being drawn (NULL: none), and the metatile there
static int gDrawAwayTile;
// A map-built layer is the tilemap C0/794E (BG2) / C0/7CB5 (BG3) fill, not the map: its first 32x32 half is the map's
// metatiles (0..15, 0..15) and its second half (+$400 words) is, when the map is wider than 16, its columns 16..31 of rows
// 0..15 (C0/7991 / 7D28, the half to the right: 64x32); else when it is taller, its rows 16..31 of columns 0..15 (C0/79AE /
// 7D45: chip rows $20-$3F, then `LDA #02 / STA $85` / `$86` -- BG2SC / BG3SC size 2, the half BELOW: 32x64); else the
// first block again (C0/7976 / 7D0D). MEASURED, the rule's cartridge, playthrough leg 119 (the Geno Dome elevator, a 16x32
// BG2): channel 0 ships BG2SC = `$6A` (`$1D7F | $1D85`, $7F:14F1), and the shaft's rows below the 256th line are the
// map's rows 16-31 -- the port drew the second half to the right and repeated the shaft every 256 lines (1110 px at f16100).
static void mapRingDims(int lw, int lh, int* LW, int* LH) {
  if (lw != 16)      { *LW = 512; *LH = 256; }
  else if (lh != 16) { *LW = 256; *LH = 512; }
  else               { *LW = 256; *LH = 256; }
}
static int mapRingTall(int lw, int lh) { return lw == 16 && lh != 16; }
// The map cell under the tilemap's metatile (mx, my) (any integers: the tilemap wraps).
static void mapRingCell(int lw, int lh, int mx, int my, int* mr, int* mc) {
  if (lw != 16)      { *mr = ((my % 16) + 16) % 16; *mc = ((mx % 32) + 32) % 32; }
  else if (lh != 16) { *mr = ((my % 32) + 32) % 32; *mc = ((mx % 16) + 16) % 16;
                       if (*mr >= lh) *mr %= lh; }       // (a map under 32 rows: C0/79CF reads past it; bounds only)
  else               { *mr = ((my % 16) + 16) % 16; *mc = ((mx % 16) + 16) % 16; }
}
enum { AWAY_CELLS = 128 };   // (the largest map, 64 metatiles a side, in 8-px cells)
static void draw_layer(uint8_t* px, uint8_t* cov, int W, int H, const uint16_t* tiles, int lw, int lh,
                       const Meta* metas, int nmeta, const uint8_t* chips, const uint8_t* present,
                       int nchips, uint8_t pal[128][3], int prio, uint8_t bit, uint8_t* priomask,
                       const uint8_t* tprio, int tpw, int tph, int sox, int soy, int mapRing, const uint16_t* held) {
  if (!tiles || !metas || !chips) return;
  // SNES BG layers wrap: a layer smaller than the canvas tiles to fill it, so the canvas is walked in
  // metatiles and the layer sampled modulo its own size.
  // (sox,soy) = this layer's sample offset: canvas pixel p shows layer pixel p + (sox,soy), wrapped. This draws
  // a layer that scrolls on its own (C0/9252/928E) on a canvas the field crops at BG1's camera.
  int cwm = W / 16, chm = H / 16;
  int LW = lw * 16, LH = lh * 16;
  // A map-built layer wraps at its 64x32 tilemap (FD/C0D7), not at its map: C0/794E (BG2) / C0/7CE7 (BG3) fill the
  // second 32x32 half with columns 16..31 when the layer is wider than 16 (C0/7991 / 7D28), else rows 16..31 when it
  // is taller (C0/79AE / 7D45), else the first half again. So the picture repeats every 256 px down.
  // disasm/notes/field_bg_tilemap.md.
  if (mapRing) mapRingDims(lw, lh, &LW, &LH);
  int ox = ((sox % LW) + LW) % LW, oy = ((soy % LH) + LH) % LH;
  int mx0 = ox / 16, my0 = oy / 16, fx0 = ox % 16, fy0 = oy % 16;
  const int16_t* rowDx = gDrawRowDx;                    // (a row's shift is under 16 px either way: one metatile of slack)
  for (int cy = 0; cy <= chm; cy++)
    for (int cx = rowDx ? -1 : 0; cx <= cwm + (rowDx ? 1 : 0); cx++) {
      if (cy * 16 - fy0 >= H || (!rowDx && cx * 16 - fx0 >= W)) continue;
      int mr, mc;                                        // the map cell this metatile shows
      if (!mapRing) { mr = (cy + my0) % lh; mc = ((cx + mx0) % lw + lw) % lw; }
      else mapRingCell(lw, lh, cx + mx0, cy + my0, &mr, &mc);
      int ti = tiles[mr * lw + mc];
      (void)tprio; (void)tpw; (void)tph;
      // The priority is each corner's P bit (as the VRAM tilemap holds it), not the metatile bank.
      for (int k = 0; k < 4; k++) {
        // A chip the VRAM still holds from an earlier upload (CtFieldScenePicHold) shows that metatile's corner.
        int tk = ti;
        if (held) { uint16_t hv = held[(mr * 2 + k / 2) * (lw * 2) + mc * 2 + (k & 1)]; if (hv != 0xFFFF) tk = hv; }
        if (gDrawAway && gDrawAway[(mr * 2 + k / 2) * AWAY_CELLS + mc * 2 + (k & 1)]) tk = gDrawAwayTile;
        if (tk >= nmeta) continue;
        const Corner* c = &metas[tk].c[k];
        if (c->chip >= nchips || !present[c->chip]) continue;
        if ((int)c->prio != (prio == 1)) continue;
        const uint8_t* tile = chips + (size_t)c->chip * 64;
        int kox = (k % 2) * 8, koy = (k / 2) * 8;
        for (int y = 0; y < 8; y++) {
          int py = cy * 16 - fy0 + koy + y; if (py >= H) break;
          if (py < 0) continue;
          int rdx = (rowDx && py >= gDrawRowY0 && py - gDrawRowY0 < gDrawRowN) ? rowDx[py - gDrawRowY0] : 0;
          for (int x = 0; x < 8; x++) {
            uint8_t v = tile[(c->fy ? 7 - y : y) * 8 + (c->fx ? 7 - x : x)];
            if (v == 0) continue;
            int pxx = cx * 16 - fx0 + kox + x - rdx; if (pxx >= W) break;
            if (pxx < 0) continue;
            int idx = py * W + pxx;
            if (gDrawSkip && gDrawSkip[idx]) continue;   // (the tilemap's cell, not the map's: draw_ring)
            memcpy(px + (size_t)idx * 3, pal[c->base + v], 3);
            cov[idx] = bit;
            if (gDrawLvl) gDrawLvl[idx] = BG_OBJ_LVL(bit, prio);   // (the layer on top so far)
            // BG1/BG2 priority-1 tiles draw OVER field sprites of priority 2 or less (the player walks behind
            // them): record those pixels for the field to overlay. BG3's priority-1 pixels are above every sprite
            // (BGMODE 09); the field re-draws those from the level map (gDrawLvl 4), not from this mask.
            if (prio == 1 && priomask && (bit == BL1 || bit == BL2)) priomask[idx] = 1;
          }
        }
      }
    }
}

// ---- The picture is the VRAM tilemap's where it is not the map's (disasm/notes/field_bg_tilemap.md sec. 7) ----
// A field BG is a 64x32 tilemap the ROM fills at the load and then only edits at the edges the camera crosses (C0/93E1 ->
// the builders C0/8243-8442 -> the NMI's twelve uploaders C0/8445-87EF). BG2 and BG3 take the CAMERA's window in those
// edits, so a layer a script moved away from the camera gets the camera's columns where its own would be, and what no
// edit reaches stays as it was. The field hands in the cells of each tilemap that are on the screen and whose word is
// not the one the map puts there (CtFieldSceneSetRing); those are drawn from the word. Cell i = row * 64 + col; (hx, vy)
// = the tilemap pixel the screen's first pixel shows (the layer's scroll).
// (mx, my): the margin past the screen's edges the cells are kept for too. A line whose scroll an HDMA record moves (a
// fight's wave, a shake) shows the tilemap's cells past the staged view -- the tilemap wraps, so they are there. MEASURED
// on the rule's cartridge, the end's fight (loc 1DF, a program's era background: every cell is the tilemap's own): BG2's
// line records at -2 on lines 1-5, the picture's rows 0-1 the tilemap's rows 254-255; the port read the map there
// (496 px a picture). The margin is the caller's: as far as this frame's line records move a layer from its staged
// scroll (0 when none does), at most 16, and only where the canvas has room for it beside the screen (a canvas as wide
// as the screen has none: its margin would be the screen's other side), so every tilemap pixel still stands at one place.
// tall: the tilemap is 32x64 (size 2, mapRingDims): cell i's columns 32-63 are its rows 32-63 -- the same VRAM word.
// lines: the layer's scroll is one pair a screen line (CtFieldSceneSetBg2Lines) -- screen pixel (x, y) shows the tilemap's
// pixel (x + lh[y], y + lv[y]); every known cell is the tilemap's own then (there is no one place the map would put a
// word), and the whole screen is the tilemap's. narrow: the tilemap is 32x32 (BGnSC's size bits clear): it wraps every 256
// pixels and its columns 32-63 are its columns 0-31 -- one scroll or a line at a time (ring_cell_screens: a cell at one
// edge shows again in the margin past the other).
// low: a BG1 / BG2 word's characters 0-255. FD/C0D7 sets `$210B` = 11 (C0/0A5D's JSL), so BG1's and BG2's character t is
// at VRAM `$1000 + 16 t`: 256 and up are the room's own characters ($2000.., the scene's chips), 0-255 are `$1000-$1FFF`,
// the OBJ's second name table (OBSEL), whatever the sprites' uploads left there -- not a blank. The PPU draws them like any
// other: MEASURED, the rule's cartridge, playthrough leg 93 (loc 0B0, the tower's pan, f54706 / f54722): BG2's stale left
// column (word 0000, before its column upload lands a frame later) shows at x = 0 its character 0's pixel 7 -- rows 6-7
// of `$1000` = colours 3 / 2 of palette 0 (scroll 391 / 383: `--hdma`, the VRAM and CGRAM rendered back); the port drew
// the word as nothing (52 px each). lowOn: low holds those 256 characters, 4bpp decoded, as the VRAM image held them when
// the cells were set (only when a cell uses one: the sprites' uploads change them every frame). A character whose words
// the image does not know (g_ctRingLowKnown, the host's: another program wrote them) leaves the word not known either:
// the map draws there, as under any word the ring does not know.
typedef struct { uint16_t w[64 * 32]; uint8_t on[64 * 32]; int n, hx, vy, mx, my, ml, mr, tall;
                 int lines, narrow; int16_t lh[224], lv[224]; int lowOn; uint8_t low[256 * 64]; } RingOv;
static void ring_corner(uint16_t v, int bg3, Corner* c) {      // a tilemap word, as parse_metas reads a record's
  uint16_t chip = v & 0x3FF;
  if (!bg3) chip = (chip >= 256) ? (uint16_t)(chip - 256) : 0xFFFF;
  else if (chip == 0) chip = 0xFFFF;
  c->chip = chip; c->base = (uint8_t)(((v >> 10) & 7) * (bg3 ? 4 : 16));
  c->fx = (v & 0x4000) ? 1 : 0; c->fy = (v & 0x8000) ? 1 : 0; c->prio = (v & 0x2000) ? 1 : 0;
}
static int ring_low(uint16_t v, int bg3) { return !bg3 && (v & 0x3FF) < 256; }   // (a character of `$1000-$1FFF`)
// The host's flags over VRAM words $1000-$1FFF (one byte a word, 1 = the image holds the cartridge's word); NULL: none of
// them is known. Set by field.c (g_lowKnown).
const uint8_t* g_ctRingLowKnown = NULL;
// The 8x8 pixels a cell's word draws (its corner in *c), or NULL: none, or not on this priority.
static const uint8_t* ring_tile(const RingOv* o, uint16_t v, int bg3, const uint8_t* chips, const uint8_t* present,
                                int nchips, int prio, Corner* c) {
  ring_corner(v, bg3, c);
  if ((int)c->prio != (prio == 1)) return NULL;
  if (ring_low(v, bg3)) return o->lowOn ? o->low + (size_t)(v & 0xFF) * 64 : NULL;
  if (c->chip >= nchips || !present[c->chip]) return NULL;
  return chips + (size_t)c->chip * 64;
}
// Decode the VRAM image's characters 0-255 of BG1 / BG2 (`$1000-$1FFF`, 4bpp) into out[256 * 64], and ok[t] = 1 when the
// image knows all 16 words of character t; 1 if any known character has a pixel set.
static int ring_low_decode(const uint16_t* vram, uint8_t* out, uint8_t* ok) {
  int any = 0;
  for (int t = 0; t < 256; t++) {
    ok[t] = g_ctRingLowKnown != NULL;
    for (int k = 0; ok[t] && k < 16; k++) if (!g_ctRingLowKnown[t * 16 + k]) ok[t] = 0;
    for (int y = 0; y < 8; y++) {
      uint16_t p01 = vram[0x1000 + t * 16 + y], p23 = vram[0x1000 + t * 16 + 8 + y];
      for (int x = 0; x < 8; x++) {
        int b = 7 - x;
        uint8_t v = (uint8_t)(((p01 >> b) & 1) | (((p01 >> (8 + b)) & 1) << 1) | (((p23 >> b) & 1) << 2) |
                              (((p23 >> (8 + b)) & 1) << 3));
        out[t * 64 + y * 8 + x] = v; if (ok[t]) any |= v;
      }
    }
  }
  return any != 0;
}
static int ring_low_blank(const uint8_t* low, uint16_t v) {      // the character draws no pixel
  const uint8_t* p = low + (size_t)(v & 0xFF) * 64;
  for (int k = 0; k < 64; k++) if (p[k]) return 0;
  return 1;
}
// Where cell i stands on the 256x224 screen and its margin (its top-left pixel, -7.. when the edge cuts it); 0 = not on it.
static int ring_cell_screen(const RingOv* o, int i, int* sx, int* sy) {
  int x, y;
  if (o->tall) {                                             // 32 x 64: the +$400 half below
    x = ((i & 31) * 8 - o->hx) & 255; y = (((i >> 6) + ((i & 32) ? 32 : 0)) * 8 - o->vy) & 511;
    if (x >= 256 + o->mx) x -= 256;
    if (y >= 224 + o->my) y -= 512;
  } else {
    x = ((i & 63) * 8 - o->hx) & 511; y = ((i >> 6) * 8 - o->vy) & 255;
    if (x >= 256 + o->mx) x -= 512;
    if (y >= 224 + o->my) y -= 256;
  }
  if (x <= -8 - o->ml || x >= 256 + o->mr || y <= -8 - o->my) return 0;
  *sx = x; *sy = y;
  return 1;
}
// Every place cell i stands on the screen and its margin (sx[0..n-1], sy), n returned (0-2). A narrow tilemap (32x32)
// repeats every 256 pixels across, so a cell near one edge shows again in the margin past the other.
static int ring_cell_screens(const RingOv* o, int i, int sx[3], int* sy) {
  if (!o->narrow || o->tall) return ring_cell_screen(o, i, &sx[0], sy);
  int x = ((i & 31) * 8 - o->hx) & 255, y = ((i >> 6) * 8 - o->vy) & 255, n = 0;
  if (y >= 224 + o->my) y -= 256;
  if (y <= -8 - o->my) return 0;
  for (int k = -1; k <= 1; k++)
    if (x + k * 256 > -8 - o->ml && x + k * 256 < 256 + o->mr) sx[n++] = x + k * 256;
  *sy = y;
  return n;
}
// Are such cells inside the screen, past the columns and rows at its edges that may only be late, and more than the few
// metatiles a script left behind another layer (16 cells at most, as in the hall of Guardia Castle)? Drawing them costs the
// frames between their layers.
static int ring_inside(const RingOv* o) {
  int sx[3], sy, inside = 0;
  for (int i = 0; i < 64 * 32; i++)
    if (o->on[i])
      for (int n = ring_cell_screens(o, i, sx, &sy); n > 0; n--)
        if (sx[n - 1] >= 16 && sx[n - 1] < 256 - 24 && sy >= 16 && sy < 224 - 24 && ++inside > 16) return 1;
  return 0;
}
// The cells' pixels on a canvas whose pixel (ocx, ocy) is the screen's first (the canvas wraps, as the field reads it).
static void draw_ring(uint8_t* px, uint8_t* cov, int W, int H, const RingOv* o, int ocx, int ocy, const uint8_t* chips,
                      const uint8_t* present, int nchips, uint8_t pal[128][3], int prio, uint8_t bit, uint8_t* priomask) {
  if (!o || !o->n || !chips) return;
  if (o->lines) {                                          // a line at a time: each screen pixel asks the tilemap
    const int wm = o->narrow ? 255 : 511;
    for (int qy = 0; qy < 224; qy++) {
      int py = ((ocy + qy) % H + H) % H, ty = (qy + o->lv[qy]) & 255;
      for (int qx = 0; qx < 256; qx++) {
        int tx = (qx + o->lh[qy]) & wm, i = (ty >> 3) * 64 + (tx >> 3); Corner c;
        if (!o->on[i]) continue;
        const uint8_t* tile = ring_tile(o, o->w[i], bit == BL3, chips, present, nchips, prio, &c);
        if (!tile) continue;
        uint8_t v = tile[(c.fy ? 7 - (ty & 7) : (ty & 7)) * 8 + (c.fx ? 7 - (tx & 7) : (tx & 7))];
        if (v == 0) continue;
        int idx = py * W + ((ocx + qx) % W + W) % W;
        memcpy(px + (size_t)idx * 3, pal[c.base + v], 3);
        cov[idx] = bit;
        if (gDrawLvl) gDrawLvl[idx] = BG_OBJ_LVL(bit, prio);
        if (prio == 1 && priomask && (bit == BL1 || bit == BL2)) priomask[idx] = 1;
      }
    }
    return;
  }
  for (int i = 0; i < 64 * 32; i++) {
    int sxs[3], sy, ns; Corner c;
    if (!o->on[i] || !(ns = ring_cell_screens(o, i, sxs, &sy))) continue;
    const uint8_t* tile = ring_tile(o, o->w[i], bit == BL3, chips, present, nchips, prio, &c);
    if (!tile) continue;
    for (int s = 0; s < ns; s++)
    for (int y = 0; y < 8; y++) {
      int qy = sy + y; if (qy < -o->my || qy >= 224 + o->my) continue;
      int py = ((ocy + qy) % H + H) % H;
      for (int x = 0; x < 8; x++) {
        int qx = sxs[s] + x; if (qx < -o->ml || qx >= 256 + o->mr) continue;
        uint8_t v = tile[(c.fy ? 7 - y : y) * 8 + (c.fx ? 7 - x : x)];
        if (v == 0) continue;
        int idx = py * W + ((ocx + qx) % W + W) % W;
        memcpy(px + (size_t)idx * 3, pal[c.base + v], 3);
        cov[idx] = bit;
        if (gDrawLvl) gDrawLvl[idx] = BG_OBJ_LVL(bit, prio);
        if (prio == 1 && priomask && (bit == BL1 || bit == BL2)) priomask[idx] = 1;
      }
    }
  }
}

typedef struct { const uint16_t* tiles; int lw, lh; const Meta* metas; int nmeta;
                 const uint8_t* chips; const uint8_t* present; int nchips;
                 const uint8_t* tprio; int tpw, tph; int sox, soy; int mapRing; const uint16_t* held;
                 const RingOv* ov; const uint8_t* ovMask; int ovCx, ovCy;
                 const uint8_t* away; int awayTile; } LInfo;

// The canvas column a still backdrop's column c shows (CtFieldSceneSetStill): the 256 columns from vw show the view's
// [vx, vx + 256) -- the same columns when the view is in the picture's middle -- and a column past either edge the one
// mirrored at that edge (period 512). The canvas is a ring of W columns: a column is on the nearer side.
static int stillCol(int c, int vx, int vw, int W) {
  int s = ((c - vw) % W + W) % W;
  if (s >= 256 + (W - 256) / 2) s -= W;
  s = (s % 512 + 512) % 512;
  if (s >= 256) s = 511 - s;
  return ((vx + s) % W + W) % W;
}

static void draw_pass(uint8_t* px, uint8_t* cov, int W, int H, int targets, uint8_t pal[128][3],
                      LInfo* l1, LInfo* l2, LInfo* l3, uint8_t* priomask, int still, int stillVx, int stillVw) {
  int order_bit[6] = { BL3, BL2, BL1, BL2, BL1, BL3 };
  int order_prio[6] = { 0, 0, 0, 1, 1, 1 };
  LInfo* order_l[6] = { l3, l2, l1, l2, l1, l3 };
  for (int i = 0; i < 6; i++) {
    if (!(targets & order_bit[i])) continue;
    LInfo* L = order_l[i];
    // a still backdrop (a mod): drawn apart, then every canvas column takes the one stillCol gives it
    uint8_t* tp = NULL; uint8_t* tc = NULL; uint8_t* tm = NULL;
    if ((still & order_bit[i]) && W > 256) {
      tp = (uint8_t*)CtSpare((size_t)W * H * 3, "still"); tc = (uint8_t*)CtSpare((size_t)W * H, "still");
      tm = priomask ? (uint8_t*)CtSpare((size_t)W * H, "still") : NULL;
      if (!tp || !tc || (priomask && !tm)) { free(tp); free(tc); free(tm); tp = tc = tm = NULL; }
      if (tc) memset(tc, 0, (size_t)W * H);
      if (tm) memset(tm, 0, (size_t)W * H);
    }
    uint8_t* lvl = gDrawLvl;
    if (tp) gDrawLvl = NULL;                           // (the still canvas is not the screen: the copy below marks)
    const int16_t* rows = gDrawRowDx;
    if (order_bit[i] != BL3 || tp) gDrawRowDx = NULL;  // (the rows are BG3's; a still backdrop keeps one offset)
    const uint8_t* skip = (!tp && L->ov && L->ov->n) ? L->ovMask : NULL;   // (a still backdrop, a mod: the map's)
    gDrawSkip = skip; gDrawAway = L->away; gDrawAwayTile = L->awayTile;
    draw_layer(tp ? tp : px, tp ? tc : cov, W, H, L->tiles, L->lw, L->lh, L->metas, L->nmeta,
               L->chips, L->present, L->nchips, pal, order_prio[i], (uint8_t)order_bit[i], tp ? tm : priomask,
               L->tprio, L->tpw, L->tph, L->sox, L->soy, L->mapRing, L->held);
    gDrawSkip = NULL; gDrawAway = NULL;
    if (skip) draw_ring(px, cov, W, H, L->ov, L->ovCx, L->ovCy, L->chips, L->present, L->nchips, pal, order_prio[i],
                        (uint8_t)order_bit[i], priomask);
    gDrawLvl = lvl;
    gDrawRowDx = rows;
    if (!tp) continue;
    for (int x = 0; x < W; x++) {
      int sx = stillCol(x, stillVx, stillVw, W);
      for (int y = 0; y < H; y++) {
        size_t s = (size_t)y * W + sx, d = (size_t)y * W + x;
        if (!tc[s]) continue;
        memcpy(px + d * 3, tp + s * 3, 3); cov[d] = tc[s];
        if (lvl) lvl[d] = BG_OBJ_LVL(order_bit[i], order_prio[i]);
        if (tm && tm[s]) priomask[d] = 1;
      }
    }
    free(tp); free(tc); free(tm);
  }
}

// A scene's render-ready data: decoded tilesets, palette (anim baked), tilemaps
// (+256 baked), flags, scroll mask. Populated from the ROM or from ct_assets.dat.
typedef struct {
  uint8_t* chips12; uint8_t* pres12; Meta* meta12;
  uint8_t* chips3;  uint8_t* pres3;  Meta* meta3; int nchips3;
  int nfile3;                  // BG3's characters 0 .. nfile3-1 are the room's file's; the others (to nchips3: a tilemap
                               // word names 1024) are what VRAM holds there, present while it is known (CtFieldSceneBg3Chars)
  uint16_t chr3[CT_BG3_CHARS][8];     // each character as chips3 has it, in VRAM's words
  uint16_t (*file3)[8];               // ...and as the file has it, while VRAM holds another there (NULL: none yet)
  uint8_t swap3[CT_BG3_CHARS];        // 1: a character of the file VRAM no longer holds (op 29's font), drawn from VRAM
  uint8_t pal[128][3];
  uint16_t *l1t, *l2t, *l3t;
  uint8_t* tprio;              // per-tile props prio: bit0 = upper half (prop1&0x40),
  int tpw, tph;                // bit1 = lower half (prop2&0x40); dims = max(L1,L2)
  int w1, h1, w2, h2, w3, h3, has_l3;
  int screen_flags, effect_flags;
  int scrOn, scrCGWSEL, scrCGADSUB;   // CtFieldSceneSetScreen: a battle's own colour math
  int scrLive, scrLiveOn;              // CtFieldSceneSetScreenLive: the field's live TM / TS ($0BD7 / $0BD8), in the header byte's shape
  int fxLive, fxLiveOn;                // CtFieldSceneSetEffect: the field's live CGADSUB ($0BE0), over the header's byte
  int scrTM, scrTS;                   // ...and its layer designations (BL1/BL2/BL3 bits)
  int scrObjM, scrObjS;               // ...and OBJ's ($212C/$212D bit 4)
  // The map header's layer-scroll bytes md[1..3] (C0/A385-A4FB decodes them; see
  // CtSceneLayerScrollLoad) and whether this map carried them (older packs do not).
  uint8_t md1, md2, md3; int haveMdScroll;
  // Per-layer sample offset in pixels, relative to BG1 (the camera): the canvas is cropped at the
  // camera, so a layer scrolling on its own is drawn sampled at +offset. 0 = locked to the camera.
  int l2ox, l2oy, l3ox, l3oy;
  uint8_t mapBuilt;            // $1D35 & 6 as the field last passed it: bit1 BG2, bit2 BG3 built from the map (see draw_layer)
  uint8_t vramOff;             // CtFieldSceneSetVramLayers: layers whose VRAM tilemap is no longer the map's (BL3: the caption plane)
  uint8_t glowBand;             // CtFieldSceneSetGlowBand (a mod): BG1's lowest row over BG3 shows BG2 + BG3
  uint8_t stillBits; int stillVx, stillVw;   // CtFieldSceneSetStill (a mod, the widescreen): the still backdrop's layers,
                                             //   the view's canvas column and the one its middle 256 stand at
  int sm_l, sm_t, sm_r, sm_b, sm_full;
  // retained chip/palette animation source: lets the field re-apply the BG animation for
  // any frame (flags waving, water, fire) instead of freezing it at the load-time frame.
  uint8_t basePal[128][3];                 // palette before palette-anim (apply mutates in place)
  uint8_t* animChips; int nAnimChips;      // decoded animated chips (nAnimChips * 64)
  uint8_t* chipAnimDesc; int chipAnimDescLen;
  uint8_t* palAnimDesc;  int palAnimDescLen;
  uint8_t* prevChips;                      // shadow of chips12 to detect when a re-bake is needed
  int animFrame;                           // last frame applied to chips12/pal
  uint8_t* bakeMain;                       // the last bake's main screen before the colour math (CtFieldSceneMainScreen)
  uint8_t* bakeMainLvl; uint8_t* bakeSubLvl;   // ...and each screen's top BG pixel against the sprites (CtFieldSceneObjLevels)
  int16_t l3RowDx[448]; int l3RowN, l3RowY0;   // BG3's scroll a line at a time (CtFieldSceneSetBg3Rows), 0 rows = none (448: the
                                              //   display's taller picture, a mod, up to 447 lines)
  int16_t l2LineH[224], l2LineV[224]; int l2LineOn, l2Narrow;   // BG2's (CtFieldSceneSetBg2Lines): its tilemap's pixel under each line's first
  uint8_t* bakeSub; uint8_t* bakeSubCov;   // ...and its sub screen (pixels, layer bits; NULL with no sub screen) and the
  int bakeBlend, bakeSubOp, bakeHalf;      //   math the bake applied with it (CtFieldSceneScreens)
  uint8_t* bakeCov; int bakeCovW, bakeCovH; // the last CtFieldSceneBake's main-screen coverage: per pixel the layer bit
                                           //   (L1 1, L2 2, L3 4) of the pixel on top, 0 = backdrop
  uint8_t* layRgb[6]; uint8_t* layCov[6]; int layW[6], layH[6], layDirty;   // CtFieldSceneLayers, built on demand
  CtMapSeen* laySeen[3]; int layAll;       // ...what they were made of; 1: all of them again (CtFieldSceneLayersForget)
  uint32_t* grid[3]; int16_t* meta[3]; CtTileIds ids; uint8_t rec[14]; int gridW[3], gridH[3]; uint8_t gridOk[3];   // CtFieldSceneMapLayers' cells, built on demand
  int bakedO[4];                           // the layer offsets the last bake drew at (l2ox l2oy l3ox l3oy then)
  uint32_t bakeGen;                        // which bake the bake* planes are (CtFieldSceneBakeGen): 0 before the first
  uint8_t* bakeMotCov;                     // ...and the layer the pixel's picture comes from: the main screen's, else the
                                           //   sub screen's where only it shows (motion.h: what the pixel moves with)
  // The chips the VRAM still holds from an earlier upload (CtFieldScenePicHold): per layer, (2 w) x (2 h) chips, the
  // metatile id whose corner that chip shows, 0xFFFF = the layer's own cell (l1t..). NULL until a chip is held.
  uint16_t* held[3]; int heldN[3];
  // The tilemap cells on the screen that are not the map's (CtFieldSceneSetRing), the canvas pixel the screen's first
  // one is, and per layer the canvas pixels those cells cover (rovW x rovH, the bake's canvas).
  RingOv rov[3]; int rovCx, rovCy; uint8_t* rovMask[3]; int rovW, rovH;
  // A fight's line records move the arena past the screen's edges (CtFieldSceneSetRing's margin). A canvas no wider
  // than the screen + the margins (a 16x16 room: 256 px) has no pixel of its own for them, so while a fight asks for a
  // margin the canvas is the map twice along that side (the layers wrap, as on any canvas larger than a layer): the
  // screen's pixels are the same ones, and the margin's are the tilemap's hidden columns. MEASURED, the rule's cartridge
  // in GATO's room (16x16): the dual 4A's wave shows at x = 0-4 the tilemap's columns 62-63 (words 1E5D 1E5E.., what an
  // earlier upload left there), where the port drew the screen's right edge (240 px at f1125).
  int ringPad;
  // A layer whose tilemap is 32 columns wide as this frame's lines read it (CtFieldSceneSetRingSize); 0: 64x32.
  int ringNarrow[3], ringWide;
  // The cells the picture leaves out (CtFieldSceneSetAway, a mod), AWAY_CELLS a side: these layers (BL1..) show the metatile
  // of the empty cell (awayX, awayY) there. `awayKey` names what is in it, 0: none.
  uint8_t* away; uint32_t awayKey; int awayLayers, awayX, awayY;
} SceneData;
// What layer L (0..2) shows in those cells: the metatile, or -1: the layer goes on (it is not one of theirs, or its map is not
// BG1's size, so its cells are not the same places).
static int sceneAwayTile(const SceneData* sd, int L) {
  const uint16_t* t = L == 0 ? sd->l1t : L == 1 ? sd->l2t : sd->l3t;
  const int w = L == 0 ? sd->w1 : L == 1 ? sd->w2 : sd->w3, h = L == 0 ? sd->h1 : L == 1 ? sd->h2 : sd->h3;
  if (!sd->awayKey || !t || !(sd->awayLayers >> L & 1) || w != sd->w1 || h != sd->h1 || w > AWAY_CELLS / 2 || h > AWAY_CELLS / 2 ||
      sd->awayX >= w || sd->awayY >= h) return -1;
  return t[sd->awayY * w + sd->awayX];
}
// BG3's characters, empty: the file's `n` first, then room up to the 1024 a tilemap word names.
static void sceneBg3Room(SceneData* sd, int n) {
  sd->nfile3 = n; sd->nchips3 = n > 0x400 ? n : 0x400;
  sd->chips3 = CtNeedZero(sd->nchips3, 64); sd->pres3 = CtNeedZero(sd->nchips3, 1);
}

// The canvas in metatiles: the largest layer's, and twice that along a side whose margin a fight asked for and the
// canvas has no room for (SceneData.ringPad).
static void sceneCanvasCells(const SceneData* sd, int* cw, int* ch) {
  int CW = sd->w1 > sd->w2 ? sd->w1 : sd->w2; if (sd->has_l3 && sd->w3 > CW) CW = sd->w3;
  int CH = sd->h1 > sd->h2 ? sd->h1 : sd->h2; if (sd->has_l3 && sd->h3 > CH) CH = sd->h3;
  if (sd->ringPad && CW > 0 && CW * 16 < 256 + 32) CW *= 2;
  if (sd->ringPad && CH > 0 && CH * 16 < 224 + 32) CH *= 2;
  *cw = CW; *ch = CH;
}
static void CtFreeSceneData(SceneData* sd) {
  free(sd->chips12); free(sd->pres12); free(sd->meta12);
  free(sd->chips3); free(sd->pres3); free(sd->meta3); free(sd->file3);
  free(sd->l1t); free(sd->l2t); free(sd->l3t); free(sd->tprio); free(sd->away); sd->away = NULL; sd->awayKey = 0;
  for (int i = 0; i < 3; i++) { free(sd->held[i]); sd->held[i] = NULL; sd->heldN[i] = 0; }
  for (int i = 0; i < 3; i++) { free(sd->rovMask[i]); sd->rovMask[i] = NULL; sd->rov[i].n = 0; }
  free(sd->animChips); free(sd->chipAnimDesc); free(sd->palAnimDesc); free(sd->prevChips); free(sd->bakeCov); free(sd->bakeMotCov); free(sd->bakeMain); free(sd->bakeMainLvl); free(sd->bakeSubLvl); free(sd->bakeSub); free(sd->bakeSubCov);
  for (int i = 0; i < 6; i++) { free(sd->layRgb[i]); free(sd->layCov[i]); sd->layRgb[i] = sd->layCov[i] = NULL; }
  for (int i = 0; i < 3; i++) { free(sd->grid[i]); sd->grid[i] = NULL; free(sd->meta[i]); sd->meta[i] = NULL;
                                if (sd->laySeen[i]) free(sd->laySeen[i]->grid); free(sd->laySeen[i]); sd->laySeen[i] = NULL; }
}

// Build a scene's render data from the ROM (decode tilesets/map/palette, bake the
// +256 props and the chip/palette animation for `frame`).
static void CtLoadSceneFromRom(const uint8_t* rom, int index, int frame,
                               const uint8_t* pal_override, SceneData* sd) {
  memset(sd, 0, sizeof(*sd));
  const uint8_t* h = rom + SCENE_HDR + index * 14;
  int ts_l12 = h[1], ts_l3 = h[2], pal_i = h[3], map_i = h[4] | (h[5] << 8);
  sd->sm_full = (h[10] == 0x80);
  sd->sm_l = h[10]; sd->sm_t = h[11]; sd->sm_r = h[12]; sd->sm_b = h[13];

  sd->chips12 = CtNeedZero(768, 64);
  sd->pres12 = CtNeedZero(768, 1);
  const uint8_t* chipsets = rom + SCENE_TS + ts_l12 * 8;
  for (int slot = 0; slot < 6; slot++) {
    uint8_t cs = chipsets[slot];
    if (cs == 0xFF || cs >= 204) continue;
    load_chips(rom, ptr3(rom, TS_PTRS, cs), 4, 128, slot * 128, sd->chips12, sd->pres12);
  }
  uint8_t cs6 = chipsets[6];
  if (cs6 != 0xFF && cs6 < 204) {
    uint8_t* anim = CtNeed(0x20000);
    size_t al = ct_lz_decompress(rom, anim, ptr3(rom, TS_PTRS, cs6));
    int nac = (int)(al / 32);
    uint8_t* achips = CtNeed((size_t)(nac > 0 ? nac : 1) * 64);
    for (int j = 0; j < nac; j++) decode_tile(anim + (size_t)j * 32, 4, achips + (size_t)j * 64);
    free(anim);
    uint8_t* desc = CtNeed(0x4000);
    int dl = build_chip_anim_desc(rom, ts_l12, desc);
    apply_chip_anim_data(sd->chips12, sd->pres12, achips, nac, desc, dl, frame);
    free(achips); free(desc);
  }

  uint8_t* abuf = CtNeed(0x20000);
  size_t alen = ct_lz_decompress(rom, abuf, ptr3(rom, ASM_PTRS, ts_l12 % 64));
  sd->meta12 = CtNeedZero(512, sizeof(Meta));
  parse_metas(abuf, alen, 512, 16, 1, sd->meta12);
  free(abuf);

  if (pal_override) memcpy(sd->pal, pal_override, sizeof(sd->pal));
  else {
    uint32_t pp = SCENE_PAL + pal_i * 210; int pi = 16;
    for (int s = 0; s < 7; s++) { pi++; for (int c = 0; c < 15; c++) { snes_rgb(rd16(rom, pp), sd->pal[pi++]); pp += 2; } }
  }
  uint8_t* pdesc = CtNeed(0x4000);
  int pdl = build_pal_anim_desc(rom, pal_i, pdesc);
  apply_pal_anim_data(sd->pal, pdesc, pdl, frame);
  free(pdesc);

  uint8_t* md = CtNeed(0x20000);
  size_t mdlen = ct_lz_decompress(rom, md, ptr3(rom, MAP_PTRS, map_i));
  int size = md[0], bits = md[1];
  sd->screen_flags = md[4]; sd->effect_flags = md[5];
  sd->md1 = md[1]; sd->md2 = md[2]; sd->md3 = md[3]; sd->haveMdScroll = 1;
  int w1 = ((size >> 0) & 3) * 16 + 16, h1 = ((size >> 2) & 3) * 16 + 16;
  int w2 = ((size >> 4) & 3) * 16 + 16, h2 = ((size >> 6) & 3) * 16 + 16;
  int w3 = ((bits >> 0) & 3) * 16 + 16, h3 = ((bits >> 2) & 3) * 16 + 16;
  int has_l3 = (bits & 0x80) != 0;
  sd->w1 = w1; sd->h1 = h1; sd->w2 = w2; sd->h2 = h2; sd->w3 = w3; sd->h3 = h3; sd->has_l3 = has_l3;
  size_t mp = 6;
  sd->l1t = CtNeed((size_t)w1 * h1 * 2);
  sd->l2t = CtNeed((size_t)w2 * h2 * 2);
  sd->l3t = has_l3 ? CtNeed((size_t)w3 * h3 * 2) : NULL;
  for (int i = 0; i < w1 * h1; i++) sd->l1t[i] = md[mp + i];
  mp += (size_t)w1 * h1;
  for (int i = 0; i < w2 * h2; i++) sd->l2t[i] = md[mp + i];
  mp += (size_t)w2 * h2;
  if (has_l3) { for (int i = 0; i < w3 * h3; i++) sd->l3t[i] = md[mp + i]; mp += (size_t)w3 * h3; }

  int sw = w1 > w2 ? w1 : w2, shh = h1 > h2 ? h1 : h2;
  uint8_t* a1 = CtNeedZero((size_t)sw * shh, 1);
  uint8_t* a2 = CtNeedZero((size_t)sw * shh, 1);
  sd->tprio = CtNeedZero((size_t)sw * shh, 1); sd->tpw = sw; sd->tph = shh;
  { int n = sw * shh, cnt = 0; size_t i = mp;
    while (cnt < n && i + 2 < mdlen) {
      uint8_t b0 = md[i], b1 = md[i + 1], b2 = md[i + 2]; i += 3; int rep = 1;
      if (b0 & 0x80) { rep = (i < mdlen) ? md[i] : 0; i++; if (rep == 0) rep = 256; }
      uint8_t tp = (uint8_t)(((b1 & 0x40) ? 1 : 0) | ((b2 & 0x40) ? 2 : 0));
      for (int r = 0; r < rep && cnt < n; r++) { a1[cnt] = b0 & 1; a2[cnt] = (b0 >> 1) & 1; sd->tprio[cnt] = tp; cnt++; }
    } }
  for (int y = 0; y < h1; y++) for (int x = 0; x < w1; x++) if (a1[y * sw + x]) sd->l1t[y * w1 + x] |= 256;
  for (int y = 0; y < h2; y++) for (int x = 0; x < w2; x++) if (a2[y * sw + x]) sd->l2t[y * w2 + x] |= 256;
  free(a1); free(a2); free(md);

  if (has_l3 && ts_l3 < 204 && ptr3(rom, TS_PTRS, ts_l3) != 0) {
    uint8_t* b3 = CtNeed(0x20000);
    size_t l3len = ct_lz_decompress(rom, b3, ptr3(rom, TS_PTRS, ts_l3));
    int n = (int)(l3len / 16); sceneBg3Room(sd, n);
    for (int j = 0; j < n; j++) { decode_tile(b3 + (size_t)j * 16, 2, sd->chips3 + (size_t)j * 64); sd->pres3[j] = 1; }
    free(b3);
    if (ts_l3 < 19 && ptr3(rom, ASM3_PTRS, ts_l3) != 0) {
      uint8_t* a3 = CtNeed(0x20000);
      size_t a3len = ct_lz_decompress(rom, a3, ptr3(rom, ASM3_PTRS, ts_l3));
      sd->meta3 = CtNeedZero(256, sizeof(Meta));
      parse_metas(a3, a3len, 256, 4, 0, sd->meta3);
      free(a3);
    }
  }
}

// Compose loaded scene data into a fresh RGB image (animation already baked in). If outPrio
// is non-NULL, also returns a 1-byte/pixel mask of BG1/BG2 priority-1 pixels (the foreground
// tiles a field engine should draw over sprites), cropped to match the returned image.
// The field's colour math is $0BE0, not the header's byte: the load copies header byte 5 there (C0/A40B-A412, the
// byte effect_flags holds) and channel 6's rows take it every frame (FD/C6F6); op 0xF1 (C0/3D2C-3D74) and C0/21E1's
// entry 9 (C0/25AE) rewrite it. CtFieldSceneSetEffect hands the bake the live byte.
static int sceneEffect(const SceneData* sd) { return sd->fxLiveOn ? sd->fxLive : sd->effect_flags; }
// ...and so are its screens: the load makes $0BD7 / $0BD8 from header byte 4 (C0/A41B-A456) and channel 4's rows ship them
// every frame (FD/C1AD `$7F:1520` / `$7F:1521`), but a script may rewrite them -- the poke ops write the shadows
// themselves (C0/67D7: loc 15B's `4A D7 0B 7E 17` / `4A D8 0B 7E 13` put BG1 / BG2 / OBJ on the sub screen under Lavos's
// shell, the ending route's e13 f993). CtFieldSceneSetScreenLive hands the bake the live pair in the header byte's shape.
static int sceneScreen(const SceneData* sd) { return sd->scrLiveOn ? sd->scrLive : sd->screen_flags; }
// How the two screens are set up: the map header's bytes or their live values, or a fight's screen (CtFieldSceneSetScreen): its
// TM / TS, CGWSEL bit 1 = add the sub screen (clear: the fixed colour, the battle compositor's), and CGADSUB. A BG3 on the
// effect's tilemap is not in scrTM / scrTS: it is the effect's layer (CtBattleFxLayerCompose draws it), not the field's.
static void sceneSetup(const SceneData* sd, CtSceneLayers* o) {
  const int scr = sceneScreen(sd), ef = sd->scrOn ? sd->scrCGADSUB : sceneEffect(sd);
  o->mainT = sd->scrOn ? sd->scrTM : scr & 0x07; o->subT = sd->scrOn ? sd->scrTS : (scr >> 4) & 0x07;
  if (sd->scrOn && !(sd->scrCGWSEL & 0x02)) o->subT = 0;
  o->mainT &= ~sd->vramOff; o->subT &= ~sd->vramOff;       // CtFieldSceneSetVramLayers: the host draws them from VRAM
  // CT_SCENEISO=<hex>: compose only these layers (1 = L1, 2 = L2, 4 = L3), main screen, sub off.
  // The field counterpart of the oracle's PEEK_ISOBG.
  { static int iso = -2; if (iso == -2) { const char* e = getenv("CT_SCENEISO"); iso = e ? (int)strtol(e, NULL, 16) : -1; }
    if (iso >= 0) { o->mainT = iso & 0x07; o->subT = 0; } }
  o->blendEn = ef & 0x07; o->subOp = (ef & 0x80) != 0; o->half = (ef & 0x40) != 0;
  o->backEn = (ef & 0x20) != 0;                            // CGADSUB bit 5: the backdrop is in the math
  o->objMain = sd->scrOn ? sd->scrObjM != 0 : (scr & 0x08) != 0;
  memcpy(o->backdrop, sd->pal[0], 3);
}
// CT_SCENEDBG=1: the scene's layer setup, once per bake. main_t/sub_t are the TM/TS designations the screen_flags byte
// carries (bits 0-2 main, 4-6 sub; BL1=1 BL2=2 BL3=4), and has_l3 says whether the map packs an L3.
static void sceneSetupTrace(const SceneData* sd, const CtSceneLayers* s) {
  static int t = -1; if (t < 0) { const char* e = getenv("CT_SCENEDBG"); t = (e && *e) ? 1 : 0; }
  if (t) fprintf(stderr, "scenedbg: screen=%02X effect=%02X -> main_t=%X sub_t=%X blend_en=%X "
                         "half=%d sub_op=%d | has_l3=%d L1=%dx%d L2=%dx%d L3=%dx%d | md=%02X %02X %02X "
                         "off2=(%d,%d) off3=(%d,%d)\n",
                 sd->screen_flags, sd->effect_flags, s->mainT, s->subT, s->blendEn, s->half, s->subOp,
                 sd->has_l3, sd->w1, sd->h1, sd->w2, sd->h2, sd->w3, sd->h3,
                 sd->md1, sd->md2, sd->md3, sd->l2ox, sd->l2oy, sd->l3ox, sd->l3oy);
}
static uint8_t* gSceneMotCov;     // CtComposeScene's motion coverage, when it is asked for the coverage (CtFieldSceneBake)
static uint8_t* gSceneMainPre;    // ...and its main screen before the colour math (the same crop)
static uint8_t* gSceneMainLvl;    // ...and the two screens' top BG pixels against the sprites (BG_OBJ_LVL, the same crop)
static uint8_t* gSceneSubLvl;
static uint8_t* gSceneSubPx;      // ...and its sub screen, pixels and layer bits (NULL with none), and the math it took
static uint8_t* gSceneSubCov;
static int gSceneBlend, gSceneSubOp, gSceneHalf;
static uint8_t* CtComposeScene(const SceneData* sd, int blend, int full, int* outW, int* outH, uint8_t** outPrio,
                               uint8_t** outCov) {
  CtSceneLayers su; sceneSetup(sd, &su);
  int main_t = su.mainT, sub_t = su.subT;
  const int blend_en = su.blendEn, sub_op = su.subOp, half = su.half, back_en = su.backEn;
  if (!blend) { main_t |= sub_t; sub_t = 0; }
  sceneSetupTrace(sd, &su);

  int CW, CH; sceneCanvasCells(sd, &CW, &CH);
  int W = CW * 16, H = CH * 16;
  uint8_t* main_px = CtNeedZero((size_t)W * H, 3);
  uint8_t* main_cov = CtNeedZero((size_t)W * H, 1);
  uint8_t* sub_px = CtNeedZero((size_t)W * H, 3);
  uint8_t* sub_cov = CtNeedZero((size_t)W * H, 1);
  uint8_t* priomask = outPrio ? CtNeedZero((size_t)W * H, 1) : NULL;
  uint8_t palc[128][3]; memcpy(palc, sd->pal, sizeof(palc));

  LInfo li1 = { sd->l1t, sd->w1, sd->h1, sd->meta12, 512, sd->chips12, sd->pres12, 768, NULL, 1, 1, 0, 0, 0, sd->held[0] };
  LInfo li2 = { sd->l2t, sd->w2, sd->h2, sd->meta12, 512, sd->chips12, sd->pres12, 768, NULL, 1, 1, sd->l2ox, sd->l2oy, (sd->mapBuilt & 0x02) != 0, sd->held[1] };
  LInfo li3 = { sd->l3t, sd->w3, sd->h3, sd->meta3, 256, sd->chips3, sd->pres3, sd->nchips3, NULL, 1, 1, sd->l3ox, sd->l3oy, (sd->mapBuilt & 0x04) != 0, sd->held[2] };
  { LInfo* lis[3] = { &li1, &li2, &li3 };                 // the tilemap's own cells (CtFieldSceneSetRing)
    for (int L = 0; L < 3; L++) { lis[L]->awayTile = sceneAwayTile(sd, L); lis[L]->away = lis[L]->awayTile >= 0 ? sd->away : NULL; }
    for (int L = 0; L < 3; L++)
      if (sd->rov[L].n && sd->rovMask[L] && sd->rovW == CW * 16 && sd->rovH == CH * 16) {
        lis[L]->ov = &sd->rov[L]; lis[L]->ovMask = sd->rovMask[L]; lis[L]->ovCx = sd->rovCx; lis[L]->ovCy = sd->rovCy;
      } }
  // The priority mask follows layer order, not the main screen: the SNES priority ladder (OBJ prio 3 > BG1.1 >
  // BG2.1 > OBJ prio 2 > ...) does not depend on TM/TS, so both passes feed it (a scene may put BG1/BG2 on the sub
  // screen alone; disasm/notes/field_sprite_prio_and_player_gate.md).
  uint8_t* mlvl = outCov ? CtNeedZero((size_t)W * H, 1) : NULL;   // each screen's top BG pixel against the sprites
  uint8_t* slvl = outCov ? CtNeedZero((size_t)W * H, 1) : NULL;
  gDrawLvl = mlvl;
  gDrawRowDx = sd->l3RowN ? sd->l3RowDx : NULL; gDrawRowN = sd->l3RowN; gDrawRowY0 = sd->l3RowY0;
  draw_pass(main_px, main_cov, W, H, main_t, palc, &li1, &li2, &li3, priomask, sd->stillBits, sd->stillVx, sd->stillVw);
  gDrawLvl = slvl;
  draw_pass(sub_px, sub_cov, W, H, sub_t, palc, &li1, &li2, &li3, priomask, sd->stillBits, sd->stillVx, sd->stillVw);
  gDrawLvl = NULL;
  gDrawRowDx = NULL;
  if (sd->glowBand && (main_t & BL1) && (sub_t & BL3)) {   // (CtFieldSceneSetGlowBand: the glow's lowest row, the band's)
    uint8_t* gp = CtNeedZero((size_t)W * H, 3); uint8_t* gc = CtNeedZero((size_t)W * H, 1);
    uint8_t* up = CtNeedZero((size_t)W * H, 3); uint8_t* uc = CtNeedZero((size_t)W * H, 1);
    if (gp && gc && up && uc) {
      draw_pass(gp, gc, W, H, BL1, palc, &li1, &li2, &li3, NULL, sd->stillBits, sd->stillVx, sd->stillVw);   // BG1 alone
      draw_pass(up, uc, W, H, main_t & ~BL1, palc, &li1, &li2, &li3, NULL, sd->stillBits, sd->stillVx, sd->stillVw);
      for (int y = 0; y + 1 < H; y++)                  // (...and what the main screen holds under it)
        for (int x = 0; x < W; x++) {
          size_t i = (size_t)y * W + x;
          if (main_cov[i] != BL1 || gc[i + (size_t)W] || !(sub_cov[i] & BL3)) continue;
          memcpy(main_px + i * 3, up + i * 3, 3); main_cov[i] = uc[i];
          if (priomask) priomask[i] = 0;
        }
    }
    free(gp); free(gc); free(up); free(uc);
  }

  // The colour math is the PPU's, in 5 bits (snes/ppu.c ppu_handlePixel): add or subtract the sub-screen colour,
  // halve, then clamp to 0..31. The palette holds conv5 values, so >> 3 recovers each channel's 5 bits exactly.
  uint8_t* pre = outCov ? CtNeed((size_t)W * H * 3) : NULL;   // the main screen as it stands before the math
  int keepSub = outCov && sub_t;                               // (and the sub screen, for a window that limits the math)
  gSceneBlend = blend_en; gSceneSubOp = sub_op; gSceneHalf = half;
  if (pre) memcpy(pre, main_px, (size_t)W * H * 3);
  if (sub_t) {
    static const uint8_t BLACK[3] = { 0, 0, 0 };
    for (int i = 0; i < W * H; i++) {
      int o = i * 3, mc = main_cov[i], sc = sub_cov[i];
      const uint8_t* inp = sc ? (sub_px + o) : BLACK;
      if ((mc & blend_en) && sc) {
        for (int k = 0; k < 3; k++) {
          int d = main_px[o + k] >> 3, s = inp[k] >> 3;
          int r = sub_op ? d - s : d + s;
          if (half) r >>= 1;
          if (r < 0) r = 0; if (r > 31) r = 31;
          main_px[o + k] = (uint8_t)((r << 3) | (r >> 2));
        }
      } else if (mc == 0 && sc && back_en) {
        // No main layer here: the main pixel is the backdrop, CGRAM 0, and it takes the sub pixel only when the
        // backdrop is in the math (CGADSUB bit 5), as a layer does (ppu_handlePixel: layer 5's mathEnabled).
        for (int k = 0; k < 3; k++) {
          int d = palc[0][k] >> 3, s = inp[k] >> 3;
          int r = sub_op ? d - s : d + s;
          if (half) r >>= 1;
          if (r < 0) r = 0; if (r > 31) r = 31;
          main_px[o + k] = (uint8_t)((r << 3) | (r >> 2));
        }
      }
    }
  }
  // A main-screen pixel no layer covers, where the backdrop takes no sub pixel, is the backdrop itself, CGRAM 0, as in
  // ppu_handlePixel. Scripts can paint it (loc 0FE's iris: disasm/notes/field_quad_window.md). MEASURED, the rule's
  // cartridge, loc 1A7 (playthrough leg 130 f2531: TM 13, TS 04, CGWSEL 02, CGADSUB 02, W12SEL 22, TMW 17): inside
  // window 1 BG1 and BG2 are off the main screen and the disc is solid black -- BG3, on the sub screen alone, does not
  // show through a backdrop that is not in the math.
  for (int i = 0; i < W * H; i++)
    if (!main_cov[i] && !(sub_t && sub_cov[i] && back_en)) memcpy(main_px + (size_t)i * 3, palc[0], 3);
  uint8_t* mot = NULL;
  if (outCov && (mot = CtNeed((size_t)W * H)))
    for (int i = 0; i < W * H; i++) mot[i] = main_cov[i] ? main_cov[i] : (sub_t && sub_cov[i] && back_en) ? sub_cov[i] : 0;

  // crop to the scroll mask (metatiles; sm_full => whole layer 1)
  int cx0, cy0, cx1, cy1;
  if (full) { cx0 = 0; cy0 = 0; cx1 = W; cy1 = H; }
  else if (sd->sm_full) { cx0 = 0; cy0 = 0; cx1 = sd->w1 * 16; cy1 = sd->h1 * 16; }
  else { cx0 = sd->sm_l * 16; cy0 = sd->sm_t * 16; cx1 = (sd->sm_r + 1) * 16; cy1 = (sd->sm_b + 1) * 16; }
  if (cx0 < 0) cx0 = 0; if (cy0 < 0) cy0 = 0;
  if (cx1 > W) cx1 = W; if (cy1 > H) cy1 = H;
  int cw = cx1 - cx0, ch = cy1 - cy0;
  uint8_t* out;
  if (cw > 0 && ch > 0 && (cw != W || ch != H)) {
    out = CtNeed((size_t)cw * ch * 3);
    for (int y = 0; y < ch; y++)
      memcpy(out + (size_t)y * cw * 3, main_px + ((size_t)(cy0 + y) * W + cx0) * 3, (size_t)cw * 3);
    *outW = cw; *outH = ch;
    free(main_px);
    if (outPrio) {                                     // crop the priority mask to match
      uint8_t* pm = CtNeed((size_t)cw * ch);
      for (int y = 0; y < ch; y++) memcpy(pm + (size_t)y * cw, priomask + (size_t)(cy0 + y) * W + cx0, (size_t)cw);
      free(priomask); *outPrio = pm;
    }
    if (outCov) {                                      // ...and the main-screen coverage
      uint8_t* cm = CtNeed((size_t)cw * ch);
      for (int y = 0; y < ch; y++) memcpy(cm + (size_t)y * cw, main_cov + (size_t)(cy0 + y) * W + cx0, (size_t)cw);
      *outCov = cm;
      uint8_t* mm = mot ? CtNeed((size_t)cw * ch) : NULL;
      if (mm) for (int y = 0; y < ch; y++) memcpy(mm + (size_t)y * cw, mot + (size_t)(cy0 + y) * W + cx0, (size_t)cw);
      free(mot); mot = mm;
      uint8_t* pp = pre ? CtNeed((size_t)cw * ch * 3) : NULL;
      if (pp) for (int y = 0; y < ch; y++) memcpy(pp + (size_t)y * cw * 3, pre + ((size_t)(cy0 + y) * W + cx0) * 3, (size_t)cw * 3);
      free(pre); pre = pp;
      for (int q = 0; q < 2; q++) {
        uint8_t** lv = q ? &slvl : &mlvl;
        uint8_t* t = *lv ? CtNeed((size_t)cw * ch) : NULL;
        if (t) for (int y = 0; y < ch; y++) memcpy(t + (size_t)y * cw, *lv + (size_t)(cy0 + y) * W + cx0, (size_t)cw);
        free(*lv); *lv = t;
      }
      if (keepSub) {
        uint8_t* sp = CtNeed((size_t)cw * ch * 3); uint8_t* sc = CtNeed((size_t)cw * ch);
        if (sp && sc)
          for (int y = 0; y < ch; y++) {
            memcpy(sp + (size_t)y * cw * 3, sub_px + ((size_t)(cy0 + y) * W + cx0) * 3, (size_t)cw * 3);
            memcpy(sc + (size_t)y * cw, sub_cov + (size_t)(cy0 + y) * W + cx0, (size_t)cw);
          }
        free(sub_px); free(sub_cov); sub_px = sp; sub_cov = sc;
      }
    }
  } else {
    out = main_px; *outW = W; *outH = H;
    if (outPrio) *outPrio = priomask;
    if (outCov) { *outCov = main_cov; main_cov = NULL; }
  }
  free(main_cov);
  free(gSceneSubPx); free(gSceneSubCov); gSceneSubPx = gSceneSubCov = NULL;
  if (keepSub) { gSceneSubPx = sub_px; gSceneSubCov = sub_cov; } else { free(sub_px); free(sub_cov); }
  free(gSceneMotCov); gSceneMotCov = mot;
  free(gSceneMainPre); gSceneMainPre = pre;
  free(gSceneMainLvl); gSceneMainLvl = mlvl;
  free(gSceneSubLvl); gSceneSubLvl = slvl;
  return out;
}

uint8_t* CtRenderScene(const uint8_t* rom, int romlen, int index, int frame, int blend, int full,
                       const uint8_t* pal_override, int* outW, int* outH) {
  (void)romlen;
  SceneData sd;
  CtLoadSceneFromRom(rom, index, frame, pal_override, &sd);
  uint8_t* out = CtComposeScene(&sd, blend, full, outW, outH, NULL, NULL);
  CtFreeSceneData(&sd);
  return out;
}

// Build a scene's render data entirely from ct_assets.dat (no ROM): fetch the
// pre-decoded tilesets / map / palette / anim descriptors and apply the chip and
// palette animation for `frame`. The deserialized data feeds the same compose path.
static void CtLoadSceneFromAssets(const CtAssets* a, int index, int frame, SceneData* sd, int bakeAnim) {
  memset(sd, 0, sizeof(*sd));
  uint32_t n;
  const uint8_t* h = CtAssetGet(a, CT_ASSET_SCENE_HEADER, (uint32_t)index, &n);
  if (!h || n < 14) return;
  memcpy(sd->rec, h, 14); CtTileIdsLoad(&sd->ids, h);
  int ts12 = h[1], ts3 = h[2], pal_i = h[3], map_i = h[4] | (h[5] << 8);
  sd->sm_full = (h[10] == 0x80);
  sd->sm_l = h[10]; sd->sm_t = h[11]; sd->sm_r = h[12]; sd->sm_b = h[13];

  // tileset L12
  sd->chips12 = CtNeedZero(768, 64); sd->pres12 = CtNeedZero(768, 1); sd->meta12 = CtNeedZero(512, sizeof(Meta));
  const uint8_t* ts = CtAssetGet(a, CT_ASSET_TILESET12, (uint32_t)ts12, &n);
  if (ts) {
    const uint8_t* q = ts;
    memcpy(sd->chips12, q, 768 * 64); q += 768 * 64;
    memcpy(sd->pres12, q, 768); q += 768;
    deserialize_metas(q, 512, sd->meta12); q += 512 * 16;
    int nanim = q[0] | (q[1] << 8); q += 2;
    const uint8_t* animchips = q; q += (size_t)nanim * 64;
    int dl = q[0] | (q[1] << 8); q += 2;
    if (bakeAnim) apply_chip_anim_data(sd->chips12, sd->pres12, animchips, nanim, q, dl, frame);
    if (nanim > 0 && dl > 0) {                          // retain for per-frame re-bake (field anim)
      sd->nAnimChips = nanim;
      sd->animChips = CtNeed((size_t)nanim * 64); memcpy(sd->animChips, animchips, (size_t)nanim * 64);
      sd->chipAnimDescLen = dl;
      sd->chipAnimDesc = CtNeed((size_t)dl); memcpy(sd->chipAnimDesc, q, (size_t)dl);
      sd->prevChips = CtNeed(768 * 64); memcpy(sd->prevChips, sd->chips12, 768 * 64);
    }
  }

  // palette (+ palette animation)
  const uint8_t* p = CtAssetGet(a, CT_ASSET_SCENE_PALETTE, (uint32_t)pal_i, &n);
  if (p && n >= 128 * 3) memcpy(sd->pal, p, 128 * 3);
  memcpy(sd->basePal, sd->pal, sizeof sd->basePal);     // snapshot before anim (re-apply needs the base)
  const uint8_t* pa = CtAssetGet(a, CT_ASSET_PAL_ANIM, (uint32_t)pal_i, &n);
  if (pa) {
    if (bakeAnim) apply_pal_anim_data(sd->pal, pa, (int)n, frame);
    sd->palAnimDescLen = (int)n;
    sd->palAnimDesc = CtNeed((size_t)n); memcpy(sd->palAnimDesc, pa, (size_t)n);
  }
  sd->animFrame = frame;

  // map (dims + flags + tilemaps, +256 already baked)
  const uint8_t* m = CtAssetGet(a, CT_ASSET_MAP, (uint32_t)map_i, &n);
  if (m) {
    sd->w1 = m[0]; sd->h1 = m[1]; sd->w2 = m[2]; sd->h2 = m[3]; sd->w3 = m[4]; sd->h3 = m[5];
    sd->has_l3 = m[6]; sd->screen_flags = m[7]; sd->effect_flags = m[8];
    const uint8_t* t = m + 9;
    int n1 = sd->w1 * sd->h1, n2 = sd->w2 * sd->h2, n3 = sd->has_l3 ? sd->w3 * sd->h3 : 0;
    sd->l1t = CtNeed((size_t)n1 * 2);
    for (int i = 0; i < n1; i++) sd->l1t[i] = (uint16_t)(t[i * 2] | (t[i * 2 + 1] << 8));
    t += (size_t)n1 * 2;
    sd->l2t = CtNeed((size_t)n2 * 2);
    for (int i = 0; i < n2; i++) sd->l2t[i] = (uint16_t)(t[i * 2] | (t[i * 2 + 1] << 8));
    t += (size_t)n2 * 2;
    if (sd->has_l3) {
      sd->l3t = CtNeed((size_t)n3 * 2);
      for (int i = 0; i < n3; i++) sd->l3t[i] = (uint16_t)(t[i * 2] | (t[i * 2 + 1] << 8));
      t += (size_t)n3 * 2;
    }
    // trailing per-tile props-prio plane (newer packs; bit0 = upper half, bit1 = lower)
    int sw = sd->w1 > sd->w2 ? sd->w1 : sd->w2, shh = sd->h1 > sd->h2 ? sd->h1 : sd->h2;
    sd->tpw = sw; sd->tph = shh;
    if ((size_t)(t - m) + (size_t)sw * shh <= n) {
      sd->tprio = CtNeed((size_t)sw * shh);
      memcpy(sd->tprio, t, (size_t)sw * shh);
      // ...then the layer-scroll bytes md[1..3], when the pack carries them (extract_assets.py).
      const uint8_t* ms = t + (size_t)sw * shh;
      if ((size_t)(ms - m) + 3 <= n) { sd->md1 = ms[0]; sd->md2 = ms[1]; sd->md3 = ms[2]; sd->haveMdScroll = 1; }
    } else sd->tprio = CtNeedZero((size_t)sw * shh, 1);
    if (getenv("CT_SCNDBG")) {
      int nz = 0; for (int i = 0; i < sw * shh; i++) nz += sd->tprio[i] != 0;
      fprintf(stderr, "[scn] map dims L1 %dx%d L2 %dx%d blobLen=%u used=%d tprio nz=%d l2t[8*64+24]=%03X\n",
              sd->w1, sd->h1, sd->w2, sd->h2, n, (int)(t - m), nz, sd->l2t[8 * sd->w2 + 24]);
    }
  }

  // tileset L3
  const uint8_t* t3 = CtAssetGet(a, CT_ASSET_TILESET3, (uint32_t)ts3, &n);
  if (sd->has_l3 && t3) {
    const uint8_t* q = t3;
    int nc = q[0] | (q[1] << 8); q += 2;
    sceneBg3Room(sd, nc);
    memcpy(sd->chips3, q, (size_t)nc * 64); q += (size_t)nc * 64;
    memcpy(sd->pres3, q, nc); q += nc;
    int has_metas = q[0]; q += 1;
    if (has_metas) { sd->meta3 = CtNeedZero(256, sizeof(Meta)); deserialize_metas(q, 256, sd->meta3); }
  }
}

uint8_t* CtRenderSceneFromAssets(const CtAssets* a, int index, int frame, int blend, int full,
                                 int* outW, int* outH) {
  SceneData sd;
  CtLoadSceneFromAssets(a, index, frame, &sd, 1);
  if (sd.w1 == 0) { CtFreeSceneData(&sd); *outW = 0; *outH = 0; return CtNeedZero(1, 3); }
  uint8_t* out = CtComposeScene(&sd, blend, full, outW, outH, NULL, NULL);
  CtFreeSceneData(&sd);
  return out;
}

// Render a field scene from ct_assets.dat (blended, full, no crop) AND return a malloc'd
// priority mask (*outPrioMask, 1 byte/pixel: BG1/BG2 priority-1 = a foreground tile the
// player walks behind). The field draws the base, then sprites, then re-draws the masked
// foreground pixels from the base on top. Caller frees both buffers.
uint8_t* CtRenderFieldBase(const CtAssets* a, int index, int frame, int* outW, int* outH, uint8_t** outPrioMask) {
  SceneData sd;
  CtLoadSceneFromAssets(a, index, frame, &sd, 1);
  if (sd.w1 == 0) { CtFreeSceneData(&sd); *outW = 0; *outH = 0; if (outPrioMask) *outPrioMask = NULL; return CtNeedZero(1, 3); }
  uint8_t* out = CtComposeScene(&sd, 1, 1, outW, outH, outPrioMask, NULL);
  CtFreeSceneData(&sd);
  return out;
}

// ---- mutable scene handle: lets the field engine apply scripted tile copies (event ops
// 0xE4/0xE5 -- curtains, doors, switches) and re-bake. The ROM worker C0/AF4E copies an
// inclusive tile rect between map positions, per layer-select flag bits (low+high tile
// bytes; our layers are u16 so one copy each). Collision props (flag bit 3) are not
// mutated here (the viewer's collision stays the load-time snapshot). ----
void* CtFieldSceneOpen(const CtAssets* a, int index, int frame) {
  SceneData* sd = CtNeed(sizeof(SceneData));
  if (!sd) return NULL;
  CtLoadSceneFromAssets(a, index, frame, sd, 0);
  if (sd->w1 == 0) { CtFreeSceneData(sd); free(sd); return NULL; }
  return sd;
}
void CtFieldSceneClose(void* h) {
  if (!h) return;
  CtFreeSceneData((SceneData*)h);
  free(h);
}
// (every handle's bakes draw from one count, so a generation names one bake of one handle: a handle opened where a
//  closed one was never repeats its numbers)
static uint32_t gSceneBakeGen;
// The scene as it stands is the picture's from here on: a new generation, the offsets it is drawn at. The pixels are
// composed where a frame needs them (map_layers.h CtMapCanvasBake).
uint32_t CtFieldSceneCommit(void* h) {
  SceneData* sd = (SceneData*)h;
  if (!sd) return 0;
  if (++gSceneBakeGen == 0) gSceneBakeGen = 1;
  sd->bakeGen = gSceneBakeGen; sd->layDirty = 1;
  sd->bakedO[0] = sd->l2ox; sd->bakedO[1] = sd->l2oy; sd->bakedO[2] = sd->l3ox; sd->bakedO[3] = sd->l3oy;
  { CtSceneLayers s; sceneSetup(sd, &s); sceneSetupTrace(sd, &s); }
  return sd->bakeGen;
}
// The whole map composed layer over layer: the reference the frame's own map is checked against (map_layers.h
// CtMapLayersCheck). Its planes are read through the calls below. The caller frees both pictures.
uint8_t* CtFieldSceneBake(void* h, int* outW, int* outH, uint8_t** outPrioMask) {
  SceneData* sd = (SceneData*)h;
  uint8_t* cov = NULL;
  uint8_t* out = CtComposeScene(sd, 1, 1, outW, outH, outPrioMask, &cov);
  if (out) { free(sd->bakeCov); sd->bakeCov = cov; sd->bakeCovW = *outW; sd->bakeCovH = *outH;
             free(sd->bakeMotCov); sd->bakeMotCov = gSceneMotCov; gSceneMotCov = NULL;
             free(sd->bakeMain); sd->bakeMain = gSceneMainPre; gSceneMainPre = NULL;
             free(sd->bakeMainLvl); sd->bakeMainLvl = gSceneMainLvl; gSceneMainLvl = NULL;
             free(sd->bakeSubLvl); sd->bakeSubLvl = gSceneSubLvl; gSceneSubLvl = NULL;
             free(sd->bakeSub); free(sd->bakeSubCov); sd->bakeSub = gSceneSubPx; sd->bakeSubCov = gSceneSubCov;
             gSceneSubPx = gSceneSubCov = NULL;
             sd->bakeBlend = gSceneBlend; sd->bakeSubOp = gSceneSubOp; sd->bakeHalf = gSceneHalf; }
  else free(cov);
  return out;
}
// The last bake's main screen before the colour math (same size as the bake), for a sprite that is the SUB pixel under
// a main pixel with colour math. The bake holds both screens already mixed, which is right for a sprite only where the
// sprite is the main pixel. Two setups make it the sub pixel:
//   * OBJ on the sub screen only: the PPU (ppu_handlePixel) takes the main pixel and, when its layer has colour math,
//     adds or subtracts the sub pixel -- the sprite, where it wins the sub screen (Manoria, loc 081);
//   * OBJ on both screens, under a BG pixel that beats it: the main pixel is that BG's and, with its layer in the
//     math, it takes the sub pixel -- the sprite again, where the sprite wins the SUB screen's own BG pixels. Death
//     Peak's snow (loc 0F6: TM 17, TS 13, CGWSEL 02, CGADSUB 44; BG3's priority-1 pixels, above every OBJ) half-adds
//     the party and the Poyozos under it; the End of Time's pillars of light (loc 1D0: TM 17, TS 12; BG priority-1
//     pixels over an OBJ of priority 2) add the character who stands in one. `*objBoth` = 1 says so: which pixels is
//     CtFieldSceneObjLevels' two maps.
// The bake's main screen before its colour math, whatever the setup (NULL with no bake), and the math it took.
const uint8_t* CtFieldSceneMainPre(void* h, int* blendEn, int* subOp, int* half) {
  SceneData* sd = (SceneData*)h;
  if (!sd || !sd->bakeMain) return NULL;
  int ef = sd->scrOn ? sd->scrCGADSUB : sceneEffect(sd);
  if (blendEn) *blendEn = ef & 0x07;
  if (subOp) *subOp = (ef & 0x80) != 0;
  if (half) *half = (ef & 0x40) != 0;
  return sd->bakeMain;
}
// 1 when one of them is the setup, with the math (blend layers, subtract, half).
int CtFieldSceneObjSub(void* h, int* blendEn, int* subOp, int* half, int* objBoth) {
  SceneData* sd = (SceneData*)h;
  if (!sd) return 0;
  int objM = (sceneScreen(sd) & 0x08) != 0, objS = (sceneScreen(sd) & 0x80) != 0;
  int ef = sceneEffect(sd);
  int be = ef & 0x07, so = (ef & 0x80) != 0, hf = (ef & 0x40) != 0;
  if (sd->scrOn) {
    objM = sd->scrObjM; objS = sd->scrObjS && (sd->scrCGWSEL & 0x02);
    be = sd->scrCGADSUB & 0x07; so = (sd->scrCGADSUB & 0x80) != 0; hf = (sd->scrCGADSUB & 0x40) != 0;
  }
  if (objBoth) *objBoth = 0;
  if (!objS || !be) return 0;
  if (objM && objBoth) *objBoth = 1;                   // the sprite is the main pixel but where a BG pixel beats it
  if (blendEn) *blendEn = be; if (subOp) *subOp = so; if (half) *half = hf;
  return 1;
}
const uint8_t* CtFieldSceneMainScreen(void* h, int* blendEn, int* subOp, int* half, int* objBoth) {
  return CtFieldSceneObjSub(h, blendEn, subOp, half, objBoth) ? ((SceneData*)h)->bakeMain : NULL;
}
// ...and that bake's top BG pixel against the sprites on each screen (the bake's size; BG_OBJ_LVL: the lowest OBJ
// priority that wins the pixel, 4 = none, 0 = no BG pixel). Returns 0 before a bake.
int CtFieldSceneObjLevels(void* h, const uint8_t** mainLvl, const uint8_t** subLvl) {
  SceneData* sd = (SceneData*)h;
  if (!sd || !sd->bakeMainLvl || !sd->bakeSubLvl) return 0;
  if (mainLvl) *mainLvl = sd->bakeMainLvl;
  if (subLvl) *subLvl = sd->bakeSubLvl;
  return 1;
}
// The last bake's two screens, for a colour window that limits the math (field.c fieldColWindowApply): the sub screen's
// pixels (NULL when the bake had no sub screen) and its layer bits (0 = transparent), the main screen before the math, and
// the math the bake applied everywhere (blend layers, subtract, half) -- what a pixel outside the window must lose.
const uint8_t* CtFieldSceneScreens(void* h, const uint8_t** subCov, const uint8_t** mainPre, int* blendEn, int* subOp,
                                   int* half) {
  SceneData* sd = (SceneData*)h;
  if (!sd || !sd->bakeSub || !sd->bakeSubCov || !sd->bakeMain) return NULL;
  if (subCov) *subCov = sd->bakeSubCov; if (mainPre) *mainPre = sd->bakeMain;
  if (blendEn) *blendEn = sd->bakeBlend; if (subOp) *subOp = sd->bakeSubOp; if (half) *half = sd->bakeHalf;
  return sd->bakeSub;
}
// A mod's picture (widext.h, settings.h wideSteamMargins; docs/WIDESCREEN.md "Past a room's edge"): a w x h metatile
// map in five planes drawn with this scene's palette and the Steam release's tiles -- its chip sets where slotChips
// names one, its metatile definitions for metaIds (4 corners of u16 chip, u8 palette row, u8 flags H 1 / V 2 /
// priority 4 at metaCorners + 16 i) and its pixel sheets in pageSheet (256 x 256 CGRAM indices, 0 = nothing).
// A cell v is tile v - 1, page (v - 1) >> 8 (the Steam drawer 0x54FD5C); 0 draws nothing. Drawn bottom up: planes 3
// (BG2 low) and 2 (BG1 low) mark cov BL1, under the sprites; planes 1 and 0 (priority 1) mark BL2, over them; plane 4,
// BG3's, marks BL3 (| 8 for a priority-1 tile, over BG1/BG2): its rows stop at BG3's height (0x54FD35; none without a BG3,
// 0x4DE38D), and with bg3Flags' CT_WIDEXT_BG3_OPAQUE a cell is drawn opaque (colour 0 first, 0x550260: cov 1), with
// CT_WIDEXT_BG3_WIDTH only in BG3's own columns (0x550190). Its page 2, where no sheet stands for it, is the room's own BG3
// metatiles: 091's plane is the ROM's BG3 map going on (739 of its 836 cells the same). Only planes in planeMask are drawn;
// rgb and cov are cleared first.
// A pixel's first byte is its CGRAM index (0..127), which the caller colours with the live palette.
// The sheets' indices as the room's (steamPal): the sheets were painted with the Steam palette, which can make two
// ROM indices one colour. At the room's edge columns, a sheet pixel beside a room pixel of the same Steam colour
// names that room index; each sheet index takes the room index named most, and one never beside the room stays.
static int roomIndexAt(const SceneData* sd, const uint16_t* t, int lw, int lh, int prio, int x, int y) {
  if (!t || lw <= 0 || lh <= 0) return 0;
  int mc = ((x >> 4) % lw + lw) % lw, mr = ((y >> 4) % lh + lh) % lh, ti = t[mr * lw + mc];
  if (ti >= 512) return 0;
  const Corner* c = &sd->meta12[ti].c[((y >> 3) & 1) * 2 + ((x >> 3) & 1)];
  if (c->chip >= 768 || !sd->pres12[c->chip] || (int)c->prio != prio) return 0;
  int v = sd->chips12[(size_t)c->chip * 64 + (c->fy ? 7 - (y & 7) : y & 7) * 8 + (c->fx ? 7 - (x & 7) : x & 7)];
  return v && c->base + v < 128 ? c->base + v : 0;
}
static int roomLayerIndex(const SceneData* sd, int plane, int x, int y) {
  if (plane == 3) return roomIndexAt(sd, sd->l2t, sd->w2, sd->h2, 0, x, y);
  if (plane == 2) return roomIndexAt(sd, sd->l1t, sd->w1, sd->h1, 0, x, y);
  int v = roomIndexAt(sd, sd->l1t, sd->w1, sd->h1, 1, x, y);
  return v ? v : roomIndexAt(sd, sd->l2t, sd->w2, sd->h2, 1, x, y);
}
static int sheetIndexAt(const uint16_t* pl, int w, int hgt, const uint8_t* const pageSheet[8], int X, int Y) {
  if (X < 0 || Y < 0 || X >= w * 16 || Y >= hgt * 16) return 0;
  int v = pl[(Y >> 4) * w + (X >> 4)], pg = (v - 1) >> 8;
  if (!v || pg < 2 || pg >= 8 || !pageSheet[pg]) return 0;
  int tt = (v - 1) & 255, ci = pageSheet[pg][((tt >> 4) * 16 + (Y & 15)) * 256 + (tt & 15) * 16 + (X & 15)];
  return ci < 128 ? ci : 0;
}
static void extIndexMap(const SceneData* sd, const uint16_t* pl, int w, int hgt, const uint8_t* const pageSheet[8],
                        const uint8_t* steamPal, int plane, uint8_t map[128]) {
  for (int i = 0; i < 128; i++) map[i] = (uint8_t)i;
  if (!steamPal || !pageSheet || plane > 3) return;
  const int full = (sd->sm_l & 0x80) != 0, mx0 = full ? 0 : sd->sm_l * 16, mx1 = full ? sd->w1 * 16 : (sd->sm_r + 1) * 16;
  const int xo = (w - mx1 / 16) / 2;
  static int votes[128][128]; memset(votes, 0, sizeof votes);
  for (int y = 0; y < hgt * 16; y++)
    for (int side = 0; side < 2; side++) {
      const int mo = side ? mx1 : mx0 - 1, mi = side ? mx1 - 1 : mx0;   // (the art's column and the room's beside it)
      int a = sheetIndexAt(pl, w, hgt, pageSheet, mo + xo * 16, y), b = roomLayerIndex(sd, plane, mi, y);
      if (a && b && steamPal[2 * a] == steamPal[2 * b] && steamPal[2 * a + 1] == steamPal[2 * b + 1]) votes[a][b]++;
    }
  // An index the room itself shows beside the art keeps its own colour: there the art goes on with the room's pixel.
  // Otherwise the majority. 01B: 0x5A (101008 on Steam) meets the room's own 0x5A, the floor's navy 181828, on both
  // planes (and 0x6A, 181818, on BG2's more often) -- by the majority BG2's plane took 0x6A, a grey block beside the
  // navy floor. 06B plane 2: 0x2A (080808), never beside itself, takes 0x6A, the body's 000000.
  for (int i = 1; i < 128; i++) {
    int best = i;
    if (!votes[i][i])
      for (int j = 1; j < 128; j++) if (votes[i][j] > votes[i][best]) best = j;
    map[i] = (uint8_t)best;
  }
}
int CtFieldSceneBakeExt(void* h, const uint16_t* planes, int w, int hgt, const uint8_t* const slotChips[6], int nMeta,
                        const uint16_t* metaIds, const uint8_t* metaCorners, const uint8_t* const pageSheet[8],
                        const uint8_t* steamPal, int bg3Flags, int planeMask, uint8_t* rgb, uint8_t* cov) {
  SceneData* sd = (SceneData*)h;
  if (!sd || !sd->meta12 || !sd->chips12 || !planes || w <= 0 || hgt <= 0) return 0;
  int W = w * 16, H = hgt * 16, n = w * hgt;
  memset(rgb, 0, (size_t)W * H * 3); memset(cov, 0, (size_t)W * H);
  uint16_t* t = (uint16_t*)CtSpare(sizeof(uint16_t) * (size_t)n, "margins");
  uint8_t* chips = (uint8_t*)CtSpare(768 * 64, "margins"); uint8_t* pres = (uint8_t*)CtSpare(768, "margins");
  Meta* metas = (Meta*)CtSpare(512 * sizeof(Meta), "margins");
  if (!t || !chips || !pres || !metas) { free(t); free(chips); free(pres); free(metas); return 0; }
  memcpy(chips, sd->chips12, 768 * 64); memcpy(pres, sd->pres12, 768); memcpy(metas, sd->meta12, 512 * sizeof(Meta));
  for (int sl = 0; sl < 6; sl++)
    if (slotChips && slotChips[sl]) { memcpy(chips + (size_t)sl * 128 * 64, slotChips[sl], 128 * 64); memset(pres + sl * 128, 1, 128); }
  for (int m = 0; m < nMeta; m++) {
    if (metaIds[m] >= 512) continue;
    for (int k = 0; k < 4; k++) {
      const uint8_t* e = metaCorners + (size_t)m * 16 + k * 4;
      Corner* c = &metas[metaIds[m]].c[k];
      c->chip = (uint16_t)(e[0] | e[1] << 8); c->base = (uint8_t)(e[2] * 16);
      c->fx = e[3] & 1; c->fy = (e[3] >> 1) & 1; c->prio = (e[3] >> 2) & 1;
    }
  }
  uint8_t ipal[128][3]; memset(ipal, 0, sizeof ipal);   // (the index palette: colour i is (i, 0, 0))
  for (int i = 0; i < 128; i++) ipal[i][0] = (uint8_t)i;
  static const int order[5] = { 3, 2, 1, 0, 4 };
  for (int o = 0; o < 5; o++) {
    int k = order[o]; uint8_t bit = k >= 2 && k < 4 ? BL1 : k < 2 ? BL2 : BL3;
    if (!(planeMask & (1 << k))) continue;
    const uint16_t* pl = planes + (size_t)k * n;
    uint8_t imap[128]; extIndexMap(sd, pl, w, hgt, pageSheet, steamPal, k, imap);
    const int ownBg3 = k == 4 && sd->has_l3 && sd->meta3 && !(pageSheet && pageSheet[2]);   // (page 2: the room's BG3)
    for (int i = 0; i < n; i++) {
      int v = pl[i];
      if (k == 4 && (!sd->has_l3 || i / w >= sd->h3 || ((bg3Flags & CT_WIDEXT_BG3_WIDTH) && i % w >= sd->w3))) v = 0;
      int pg = (v - 1) >> 8;
      t[i] = (v == 0 || pg >= 2 || (pageSheet && pageSheet[pg])) ? 0xFFFF : (uint16_t)(v - 1);
      if (v == 0) continue;
      int x0 = (i % w) * 16, y0 = (i / w) * 16;
      if (k == 4 && (bg3Flags & CT_WIDEXT_BG3_OPAQUE))   // opaque: colour 0 under the tile
        for (int y = 0; y < 16; y++)
          for (int x = 0; x < 16; x++) { size_t q = (size_t)(y0 + y) * W + x0 + x; memcpy(rgb + q * 3, ipal[0], 3); cov[q] = 1; }
      const uint8_t* s = pageSheet && pg < 8 ? pageSheet[pg] : NULL;
      if (!s) continue;
      int tt = (v - 1) & 255, sx = (tt & 15) * 16, sy = (tt >> 4) * 16;
      for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
          int ci = s[(sy + y) * 256 + sx + x];
          if (!ci || ci >= 128) continue;
          size_t q = (size_t)(y0 + y) * W + x0 + x;
          memcpy(rgb + q * 3, ipal[imap[ci]], 3); cov[q] = bit;
        }
    }
    for (int prio = 0; prio < 2; prio++)
      draw_layer(rgb, cov, W, H, t, w, hgt, metas, 512, chips, pres, 768, ipal, prio, bit, NULL, NULL, 0, 0, 0, 0, 0, NULL);
    if (!ownBg3) continue;
    for (int i = 0; i < n; i++) t[i] = pl[i] && (pl[i] - 1) >> 8 == 2 && i / w < sd->h3 ? (uint16_t)((pl[i] - 1) & 255) : 0xFFFF;
    for (int prio = 0; prio < 2; prio++)
      draw_layer(rgb, cov, W, H, t, w, hgt, sd->meta3, 256, sd->chips3, sd->pres3, sd->nchips3, ipal, prio,
                 (uint8_t)(prio ? bit | 8 : bit), NULL, NULL, 0, 0, 0, 0, 0, NULL);
  }
  free(t); free(chips); free(pres); free(metas);
  return 1;
}

const uint8_t* CtFieldScenePalette(void* h) { SceneData* sd = (SceneData*)h; return sd ? &sd->pal[0][0] : NULL; }
// The main-screen coverage of the last bake (see SceneData.bakeCov); NULL before the first.
const uint8_t* CtFieldSceneCoverage(void* h, int* w, int* hgt) {
  SceneData* sd = (SceneData*)h;
  if (!sd || !sd->bakeCov) return NULL;
  if (w) *w = sd->bakeCovW; if (hgt) *hgt = sd->bakeCovH;
  return sd->bakeCov;
}
uint32_t CtFieldSceneBakeGen(void* h) { SceneData* sd = (SceneData*)h; return sd ? sd->bakeGen : 0; }
int CtFieldSceneLayerOffsetsBaked(void* h, int* o2x, int* o2y, int* o3x, int* o3y) {
  SceneData* sd = (SceneData*)h;
  if (!sd) return 0;
  *o2x = sd->bakedO[0]; *o2y = sd->bakedO[1]; *o3x = sd->bakedO[2]; *o3y = sd->bakedO[3];
  return 1;
}
// One period of layer L in cells (map_layers.h): what draw_layer reads at each 8x8 corner.
static uint32_t cornerCell(const Corner* c, const uint8_t* present, int nchips) {
  if (c->chip >= nchips || !present[c->chip]) return 0;
  return CT_CELL_ON | c->chip | (uint32_t)c->base << 10 | (c->fx ? CT_CELL_FX : 0) | (c->fy ? CT_CELL_FY : 0) | (c->prio ? CT_CELL_PRIO : 0);
}
// Its size, 0 when the scene has no such layer.
static int gridSize(const SceneData* sd, int L, int* gw, int* gh) {
  const uint16_t* tiles = L == 0 ? sd->l1t : L == 1 ? sd->l2t : sd->l3t;
  const int lw = L == 0 ? sd->w1 : L == 1 ? sd->w2 : sd->w3, lh = L == 0 ? sd->h1 : L == 1 ? sd->h2 : sd->h3;
  *gw = *gh = 0;
  if (!tiles || !(L == 2 ? sd->meta3 : sd->meta12) || !(L == 2 ? sd->pres3 : sd->pres12) || lw <= 0 || lh <= 0 || (L == 2 && !sd->has_l3)) return 0;
  int LW = lw * 16, LH = lh * 16;
  if (L && (sd->mapBuilt & (1 << L))) mapRingDims(lw, lh, &LW, &LH);
  *gw = LW / 8; *gh = LH / 8;
  return 1;
}
// ...as the room's tables stand now; `meta` NULL: not asked for.
static void gridFill(const SceneData* sd, int L, int gw, int gh, uint32_t* grid, int16_t* meta) {
  const uint16_t* tiles = L == 0 ? sd->l1t : L == 1 ? sd->l2t : sd->l3t;
  const int lw = L == 0 ? sd->w1 : L == 1 ? sd->w2 : sd->w3, lh = L == 0 ? sd->h1 : L == 1 ? sd->h2 : sd->h3;
  const Meta* metas = L == 2 ? sd->meta3 : sd->meta12; const uint8_t* present = L == 2 ? sd->pres3 : sd->pres12;
  const int nmeta = L == 2 ? 256 : 512, nchips = L == 2 ? sd->nchips3 : 768, mapRing = L && (sd->mapBuilt & (1 << L)), awayTile = sceneAwayTile(sd, L);
  for (int y = 0; y < gh; y++)
    for (int x = 0; x < gw; x++) {
      int mr = y / 2, mc = x / 2; const int k = (y & 1) * 2 + (x & 1);
      if (mapRing) mapRingCell(lw, lh, mc, mr, &mr, &mc);
      int tk = tiles[mr * lw + mc];
      if (sd->held[L]) { const uint16_t hv = sd->held[L][(mr * 2 + k / 2) * (lw * 2) + mc * 2 + (k & 1)]; if (hv != 0xFFFF) tk = hv; }
      if (awayTile >= 0 && sd->away[(mr * 2 + k / 2) * AWAY_CELLS + mc * 2 + (k & 1)]) tk = awayTile;
      grid[(size_t)y * gw + x] = tk < nmeta ? cornerCell(&metas[tk].c[k], present, nchips) : 0;
      if (meta) meta[(size_t)y * gw + x] = (int16_t)(tk < nmeta ? tk : -1);
    }
}
static int sceneGrid(SceneData* sd, int L) {
  int gw, gh;
  if (!gridSize(sd, L, &gw, &gh)) return 0;
  if (sd->gridW[L] != gw || sd->gridH[L] != gh || !sd->grid[L]) {
    free(sd->grid[L]); sd->grid[L] = (uint32_t*)CtNeed((size_t)gw * gh * sizeof(uint32_t)); sd->gridW[L] = gw; sd->gridH[L] = gh;
    free(sd->meta[L]); sd->meta[L] = (int16_t*)CtNeed((size_t)gw * gh * sizeof(int16_t));
    if (!sd->grid[L] || !sd->meta[L]) { sd->gridW[L] = 0; return 0; }
  }
  gridFill(sd, L, gw, gh, sd->grid[L], sd->meta[L]);
  return 1;
}
// The last bake's layers (map_layers.h): the three grids, the tilemap's own cells, and what else decided each pixel.
int CtFieldSceneMapLayers(void* h, CtMapLayers* o) {
  SceneData* sd = (SceneData*)h;
  static uint32_t ringCells[3][64 * 32];
  static const SceneData* builtOf; static uint32_t builtGen;
  if (!sd || !o || !sd->bakeGen) return 0;
  memset(o, 0, sizeof *o);
  sceneSetup(sd, &o->s);
  int CW, CH; sceneCanvasCells(sd, &CW, &CH);
  o->W = CW * 16; o->H = CH * 16;
  o->ox[1] = sd->l2ox; o->oy[1] = sd->l2oy; o->ox[2] = sd->l3ox; o->oy[2] = sd->l3oy;
  o->rowDx = sd->l3RowDx; o->rowN = sd->l3RowN; o->rowY0 = sd->l3RowY0;
  o->still = sd->stillBits; o->stillVx = sd->stillVx; o->stillVw = sd->stillVw; o->glow = sd->glowBand; o->vramOff = sd->vramOff;
  o->ids = &sd->ids;
  o->ringCx = sd->rovCx; o->ringCy = sd->rovCy; o->pal = (const uint8_t (*)[3])sd->pal;
  const int fresh = builtOf != sd || builtGen != sd->bakeGen;
  for (int L = 0; L < 3; L++) {
    const uint8_t* present = L == 2 ? sd->pres3 : sd->pres12; const int nchips = L == 2 ? sd->nchips3 : 768;
    if (fresh) sd->gridOk[L] = (uint8_t)sceneGrid(sd, L);
    if (!sd->gridOk[L]) continue;
    o->grid[L] = sd->grid[L]; o->meta[L] = sd->meta[L]; o->gw[L] = sd->gridW[L]; o->gh[L] = sd->gridH[L]; o->chr[L] = L == 2 ? sd->chips3 : sd->chips12; o->nchr[L] = nchips;
    const RingOv* rv = &sd->rov[L];
    if (!rv->n || !sd->rovMask[L] || sd->rovW != o->W || sd->rovH != o->H) continue;
    if (fresh)
      for (int i = 0; i < 64 * 32; i++) {
        Corner c; ring_corner(rv->w[i], L == 2, &c);
        ringCells[L][i] = !rv->on[i] ? 0 : !ring_low(rv->w[i], L == 2) ? cornerCell(&c, present, nchips) : !rv->lowOn ? 0 :
          CT_CELL_ON | CT_CELL_LOW | (rv->w[i] & 0xFFu) | (uint32_t)c.base << 10 | (c.fx ? CT_CELL_FX : 0) | (c.fy ? CT_CELL_FY : 0) | (c.prio ? CT_CELL_PRIO : 0);
      }
    o->ring[L] = (CtMapRing){ sd->rovMask[L], ringCells[L], rv->lowOn ? rv->low : NULL, rv->hx, rv->vy, rv->tall, rv->narrow,
                              rv->lines ? rv->lh : NULL, rv->lines ? rv->lv : NULL };
  }
  builtOf = sd; builtGen = sd->bakeGen;
  return 1;
}
static int seenChars(const CtMapLayers* m, int L) { return m->nchr[L] < CT_CELL_CHARS ? m->nchr[L] : CT_CELL_CHARS; }   // (a file may have more: no cell shows them)
int CtMapSeenLook(CtMapSeen* s, const CtMapLayers* m, int L) {
  static int again = -1; if (again < 0) again = getenv("CT_MAPAGAIN") != NULL;   // (a check's: everything is drawn after every bake)
  const int gw = m->grid[L] ? m->gw[L] : 0, gh = m->grid[L] ? m->gh[L] : 0, n = seenChars(m, L); const size_t bytes = (size_t)gw * gh * sizeof *s->grid;
  int look = 0;
  if (gw != s->gw || gh != s->gh || (bytes && !s->grid)) {
    free(s->grid); s->grid = bytes ? (uint32_t*)CtSpare(bytes, "seen") : NULL; s->gw = s->gh = 0;
    if (bytes && !s->grid) { s->gw = -1; return 2; }      // (no memory: all of it, now and the next time)
    s->gw = gw; s->gh = gh; look = 2;
  }
  if (!bytes) return look;
  if (look || memcmp(s->grid, m->grid[L], bytes)) { memcpy(s->grid, m->grid[L], bytes); look = 2; }
  for (int c = 0; c < n; c++) {
    const uint8_t* now = m->chr[L] + c * 64;
    s->stale[c] = memcmp(s->chr + c * 64, now, 64) != 0;
    if (!s->stale[c] && look < 2) continue;
    memcpy(s->chr + c * 64, now, 64); s->used[c] = 0; look |= 1;
    for (int i = 0; i < 64; i++) s->used[c] |= now[i] < 16 ? (uint16_t)(1u << now[i]) : 0xFFFF;
    s->used[c] &= 0xFFFE;                                  // (0: clear)
  }
  if (memcmp(s->pal, m->pal, sizeof s->pal)) {
    uint8_t moved[128 + 16] = { 0 };
    for (int i = 0; i < 128; i++) moved[i] = memcmp(s->pal[i], m->pal[i], 3) != 0;
    for (int i = 0; i < 128; i++) { s->tint[i] = 0; for (int v = 1; v < 16; v++) s->tint[i] |= (uint16_t)(moved[i + v] << v); }
    memcpy(s->pal, m->pal, sizeof s->pal); look |= 1;
  } else memset(s->tint, 0, sizeof s->tint);
  return look > 2 || again ? 2 : look;
}
// ...without taking it: 1 it is what the last look saw.
int CtMapSeenSame(const CtMapSeen* s, const CtMapLayers* m, int L) {
  if (!m->grid[L]) return !s->gw;
  return s->grid && s->gw == m->gw[L] && s->gh == m->gh[L] && !memcmp(s->pal, m->pal, sizeof s->pal) &&
         !memcmp(s->chr, m->chr[L], (size_t)seenChars(m, L) * 64) && !memcmp(s->grid, m->grid[L], (size_t)s->gw * s->gh * sizeof *s->grid);
}
void (*gMapLayersMade)(void* scene, const CtSceneLayers* o);
long gMapCells[2];                                        // (CT_MAPVERIFY: the layers' cells kept, and drawn)
// Row gy of layer L's cells in its two pictures, `lo` its priority 0 and `hi` its priority 1: every cell, or the stale ones.
static void layerCells(SceneData* sd, const CtMapLayers* m, int L, int gy, int lo, int hi, int all) {
  static const uint8_t bitOf[3] = { BL1, BL2, BL3 };
  const int gw = m->gw[L], W = gw * 8;
  for (int gx = 0; gx < gw; gx++) {
    const uint32_t c = m->grid[L][(size_t)gy * gw + gx];
    if (!(c & CT_CELL_ON) || !(all || CtMapSeenStale(sd->laySeen[L], c))) continue;
    const int i = c & CT_CELL_PRIO ? hi : lo; const uint8_t* const chr = m->chr[L] + (size_t)CT_CELL_CHAR(c) * 64;
    const uint8_t (*const pal)[3] = m->pal + CT_CELL_BASE(c);
    for (int y = 0; y < 8; y++) {
      const uint8_t* const s = chr + (c & CT_CELL_FY ? 7 - y : y) * 8; const size_t q = (size_t)(gy * 8 + y) * W + gx * 8;
      uint8_t* const rgb = sd->layRgb[i] + q * 3, * const cov = sd->layCov[i] + q;
      memset(rgb, 0, 24); memset(cov, 0, 8);
      for (int x = 0; x < 8; x++) { const int v = s[c & CT_CELL_FX ? 7 - x : x]; if (v) { memcpy(rgb + x * 3, pal[v], 3); cov[x] = bitOf[L]; } }
    }
  }
}
int CtFieldSceneLayers(void* h, CtSceneLayers* o) {
  SceneData* sd = (SceneData*)h;
  if (!sd || !o) return 0;
  const int made = sd->layDirty || !sd->layRgb[0];
  if (made) {
    // The cells as they are now, not the last bake's (CtFieldSceneMapLayers): a script's tile copy, or a new room's map, may
    // stand in the tables before the bake that shows it, and who asks then (field_wide.c fieldHiddenBg) asks about them.
    static uint32_t* cells[3]; static size_t room[3];
    CtMapLayers m; memset(&m, 0, sizeof m); m.pal = (const uint8_t (*)[3])sd->pal;
    for (int L = 0; L < 3; L++) {
      if (!gridSize(sd, L, &m.gw[L], &m.gh[L])) continue;
      const size_t n = (size_t)m.gw[L] * m.gh[L];
      if (n > room[L]) { free(cells[L]); cells[L] = (uint32_t*)CtSpare(n * sizeof(uint32_t), "cells"); room[L] = cells[L] ? n : 0; }
      if (!cells[L]) { sd->layAll = 1; return 0; }
      gridFill(sd, L, m.gw[L], m.gh[L], cells[L], NULL);
      m.grid[L] = cells[L]; m.chr[L] = L == 2 ? sd->chips3 : sd->chips12; m.nchr[L] = L == 2 ? sd->nchips3 : 768;
    }
    static const int ordLay[6] = { 2, 1, 0, 1, 0, 2 };
    int all[3] = { sd->layAll, sd->layAll, sd->layAll }, looks[3];
    for (int i = 0; i < 6; i++) {
      const int L = ordLay[i], lw = L == 0 ? sd->w1 : L == 1 ? sd->w2 : sd->w3, lh = L == 0 ? sd->h1 : L == 1 ? sd->h2 : sd->h3;
      int LW = lw * 16, LH = lh * 16;
      if (L && (sd->mapBuilt & (1 << L))) mapRingDims(lw, lh, &LW, &LH);
      if (LW <= 0 || LH <= 0) { LW = LH = 16; }
      if (sd->layW[i] != LW || sd->layH[i] != LH || !sd->layRgb[i] || !sd->layCov[i]) {
        free(sd->layRgb[i]); free(sd->layCov[i]);
        sd->layRgb[i] = CtSpare((size_t)LW * LH * 3, "layers"); sd->layCov[i] = CtSpare((size_t)LW * LH, "layers");
        sd->layW[i] = LW; sd->layH[i] = LH; all[L] = 1;
      }
      if (!sd->layRgb[i] || !sd->layCov[i]) { sd->layAll = 1; return 0; }
    }
    for (int L = 0; L < 3; L++) {
      static const int lo[3] = { 2, 1, 0 }, hi[3] = { 4, 3, 5 };
      if (!sd->laySeen[L] && (sd->laySeen[L] = (CtMapSeen*)CtSpare(sizeof(CtMapSeen), "seen")) != NULL) memset(sd->laySeen[L], 0, sizeof(CtMapSeen));   // (none: all of it, every time)
      const int look = sd->laySeen[L] ? CtMapSeenLook(sd->laySeen[L], &m, L) : 2, whole = all[L] || look == 2;
      looks[L] = look;
      if (whole)
        for (int i = 0; i < 6; i++) if (ordLay[i] == L) { memset(sd->layRgb[i], 0, (size_t)sd->layW[i] * sd->layH[i] * 3); memset(sd->layCov[i], 0, (size_t)sd->layW[i] * sd->layH[i]); }
      if ((!whole && !look) || !m.grid[L]) continue;
      int y;
      #pragma omp parallel for schedule(static)
      for (y = 0; y < m.gh[L]; y++) layerCells(sd, &m, L, y, lo[L], hi[L], whole);
    }
    sd->layDirty = sd->layAll = 0;
    static int count = -1; if (count < 0) count = getenv("CT_MAPVERIFY") != NULL;
    for (int L = 0; count && L < 3; L++)
      for (int q = 0; m.grid[L] && q < m.gw[L] * m.gh[L]; q++)
        if (m.grid[L][q] & CT_CELL_ON) gMapCells[all[L] || !sd->laySeen[L] || looks[L] == 2 || CtMapSeenStale(sd->laySeen[L], m.grid[L][q])]++;
  }
  for (int i = 0; i < 6; i++) { o->rgb[i] = sd->layRgb[i]; o->cov[i] = sd->layCov[i]; o->w[i] = sd->layW[i]; o->h[i] = sd->layH[i]; }
  sceneSetup(sd, o);
  if (made && gMapLayersMade) gMapLayersMade(sd, o);
  return 1;
}
// Picture i of the six from the room's own tables, tile by tile, into `rgb` and `cov` (its size): what CT_MAPVERIFY compares them with.
void CtFieldSceneLayerWhole(void* h, int i, uint8_t* rgb, uint8_t* cov) {
  SceneData* sd = (SceneData*)h; static const int ordLay[6] = { 2, 1, 0, 1, 0, 2 };
  const int L = ordLay[i], W = sd->layW[i], H = sd->layH[i], mapRing = L && (sd->mapBuilt & (1 << L));
  memset(rgb, 0, (size_t)W * H * 3); memset(cov, 0, (size_t)W * H);
  gDrawAwayTile = sceneAwayTile(sd, L); gDrawAway = gDrawAwayTile >= 0 ? sd->away : NULL;
  if (L == 2 ? sd->has_l3 : 1)
    draw_layer(rgb, cov, W, H, L == 0 ? sd->l1t : L == 1 ? sd->l2t : sd->l3t, L == 0 ? sd->w1 : L == 1 ? sd->w2 : sd->w3, L == 0 ? sd->h1 : L == 1 ? sd->h2 : sd->h3,
               L == 2 ? sd->meta3 : sd->meta12, L == 2 ? 256 : 512, L == 2 ? sd->chips3 : sd->chips12, L == 2 ? sd->pres3 : sd->pres12,
               L == 2 ? sd->nchips3 : 768, sd->pal, i >= 3, L == 0 ? BL1 : L == 1 ? BL2 : BL3, NULL, NULL, 0, 0, 0, 0, mapRing, sd->held[L]);
  gDrawAway = NULL;
}
// CT_MAPVERIFY=3 (map_verify.c mapStir): the scene changed as the game may, by `n`: a cell, a colour, a character, a layer's place.
// 1, 2 and 3 are put back by the same call again (they swap).
void CtFieldSceneStir(void* h, int kind, unsigned n) {
  SceneData* sd = (SceneData*)h; const int L = n % 3;
  uint16_t* const t = L == 0 ? sd->l1t : L == 1 ? sd->l2t : sd->l3t; const int cells = L == 0 ? sd->w1 * sd->h1 : L == 1 ? sd->w2 * sd->h2 : sd->w3 * sd->h3;
  uint8_t* const chips = L == 2 ? sd->chips3 : sd->chips12; const int nchips = L == 2 ? sd->nchips3 : 768;
  n /= 3;
  if (kind == 1 && t && cells > 1) { uint16_t* a = &t[n % cells]; uint16_t* b = &t[n / 7 % cells]; const uint16_t v = *a; *a = *b; *b = v; }
  if (kind == 2) { uint8_t* c = sd->pal[n % 128]; const uint8_t v = c[0]; c[0] = c[1]; c[1] = c[2]; c[2] = v; if (c[0] == c[1] && c[1] == c[2]) c[n % 3] ^= 0x80; }
  if (kind == 3 && chips && nchips > 1) for (int i = 0; i < 64; i++) { uint8_t* a = &chips[n % nchips * 64 + i]; uint8_t* b = &chips[n / 11 % nchips * 64 + i]; const uint8_t v = *a; *a = *b; *b = v; }
  if (kind == 4) { sd->l2ox += n % 5 - 2; sd->l3oy += n / 5 % 5 - 2; }
}
void CtFieldSceneLayersForget(void* h) { SceneData* sd = (SceneData*)h; if (sd) sd->layAll = 1; }
// The layer each pixel of the last bake moves with (SceneData.bakeMotCov), the coverage's size; NULL before the first.
const uint8_t* CtFieldSceneMotionCoverage(void* h) {
  SceneData* sd = (SceneData*)h;
  return sd ? sd->bakeMotCov : NULL;
}
// The map header's layer-scroll bytes md[1..3]. Returns 0 (and zeros) for a pack that predates them.
int CtFieldSceneMapHeader(void* h, uint8_t* md1, uint8_t* md2, uint8_t* md3) {
  SceneData* sd = (SceneData*)h;
  int ok = sd && sd->haveMdScroll;
  if (md1) *md1 = ok ? sd->md1 : 0;
  if (md2) *md2 = ok ? sd->md2 : 0;
  if (md3) *md3 = ok ? sd->md3 : 0;
  return ok;
}
int CtFieldSceneBg1Size(void* h, int* w, int* hgt) {
  SceneData* sd = (SceneData*)h;
  if (!sd) return 0;
  if (w) *w = sd->w1;
  if (hgt) *hgt = sd->h1;
  return 1;
}
// The layers (BL1/BL2/BL3 bits) whose VRAM tilemap no longer holds this map -- the field's NMI uploaded WRAM over it (the
// caption plane, C0/EB46-EB77) -- so the bake leaves them out and the host draws them from its VRAM image. Returns 1 when
// that changes (re-bake). And the screen designations the bake composes with (TM / TS as the scene's flags give them).
int CtFieldSceneSetVramLayers(void* h, int layers) {
  SceneData* sd = (SceneData*)h;
  if (!sd || sd->vramOff == (uint8_t)(layers & 0x07)) return 0;
  sd->vramOff = (uint8_t)(layers & 0x07);
  return 1;
}
// The whole CGADSUB the bake takes (the backdrop's bit 5 too, which CtFieldSceneScreenLayers' mask leaves out).
int CtFieldSceneMathByte(void* h) {
  SceneData* sd = (SceneData*)h;
  if (!sd) return 0;
  return sd->scrOn ? sd->scrCGADSUB : sceneEffect(sd);
}
int CtFieldSceneScreenLayers(void* h, int* mainT, int* subT, int* mathEn) {
  SceneData* sd = (SceneData*)h;
  if (!sd) return 0;
  if (mainT) *mainT = sd->scrOn ? sd->scrTM : sceneScreen(sd) & 0x07;
  // The sub screen the bake composes with: a battle's TS only when CGWSEL bit 1 adds it (clear: the fixed colour, as
  // CtComposeScene takes it). MEASURED on the rule's cartridge, playthrough leg 159 (the Core's effect, f68475-f68700,
  // f74875-f75100, f80325-f80550): TM 15 TS 02 CGWSEL 00 CGADSUB 81 -- BG1's green rays less the fixed colour 0, BG2 and its
  // line wave nowhere; the arena's "apart" mix read TS 02 and subtracted BG2 at its own wave (12000-22000 px a picture).
  if (subT) *subT = sd->scrOn ? ((sd->scrCGWSEL & 0x02) ? sd->scrTS : 0) : (sceneScreen(sd) >> 4) & 0x07;
  if (mathEn) *mathEn = sd->scrOn ? (sd->scrCGADSUB & 0x07) : (sceneEffect(sd) & 0x07);
  return 1;
}
// The field's VRAM tilemaps against the map (RingOv, above). `vram` = the VRAM image's words, `known[a - $6000]` set
// for each word of $6000-$77FF the port's own uploads wrote (the others are not known and stay the map's), base[L] = the
// layer's tilemap word ($1D7C / $1D7E / $1D80; 64x32, the second 32 columns at +$400), scr[L * 2] / [L * 2 + 1] = the
// tilemap pixel the screen's first pixel shows, (cx, cy) = the canvas pixel it is. Call after the layer offsets of the
// frame are set. on = 0: none (another program's picture, a mod's wider one). margin: how far past the screen's edges
// this frame's line records reach (0: none; < 0: not in a fight -- the canvas is the map's own size again, ringPad);
// marginL / marginR (both >= 0) narrow it across to each side's own reach, -1: the margin on both.
// The layers' tilemap sizes come from CtFieldSceneSetRingSize (below).
// Returns 1 when the cells or where they stand changed (re-bake).
int CtFieldSceneSetRing(void* h, const uint16_t* vram, const uint8_t* known, const int* base, const int* scr,
                        int cx, int cy, int on, int margin, int marginL, int marginR) {
  SceneData* sd = (SceneData*)h;
  if (!sd) return 0;
  int CW, CH, CW0, CH0; sceneCanvasCells(sd, &CW0, &CH0);
  sd->ringPad = margin > 0 ? 1 : margin < 0 ? 0 : sd->ringPad;   // (a fight's first margin pads; margin < 0: no fight)
  sceneCanvasCells(sd, &CW, &CH);
  int W = CW * 16, H = CH * 16, changed = (CW != CW0 || CH != CH0), any = 0;   // (the canvas itself changed: re-bake)
  static RingOv nv;                                       // (34 KB: not the stack's)
  static uint8_t lowNow[256 * 64], lowOk[256];             // (BG1 / BG2's characters 0-255 as the VRAM image holds them)
  memset(lowOk, 0, sizeof lowOk);
  int lowAny = (on && vram) ? ring_low_decode(vram, lowNow, lowOk) : 0;
  for (int L = 0; L < 3; L++) {
    memset(&nv, 0, sizeof nv);
    const uint16_t* t = L == 0 ? sd->l1t : L == 1 ? sd->l2t : sd->l3t;
    int lw = L == 0 ? sd->w1 : L == 1 ? sd->w2 : sd->w3, lh = L == 0 ? sd->h1 : L == 1 ? sd->h2 : sd->h3;
    const Meta* metas = L == 2 ? sd->meta3 : sd->meta12;
    const uint8_t* present = L == 2 ? sd->pres3 : sd->pres12;
    int nmeta = L == 2 ? 256 : 512, nchips = L == 2 ? sd->nchips3 : 768;
    int ok = on && vram && known && base && scr && t && metas && present && lw > 0 && lh > 0 && W > 0 && H > 0;
    // BG3 from the VRAM image whole (the caption plane) or scrolled a line at a time is the host's own drawing
    if (L == 2 && (!sd->has_l3 || (sd->vramOff & BL3) || sd->l3RowN)) ok = 0;
    // BG2 scrolled a line at a time (CtFieldSceneSetBg2Lines): the whole screen is its tilemap's, every known word of it
    if (L == 1 && sd->l2LineOn && on && vram && known && base && present && W >= 256 && H >= 224 &&
        !((sd->mapBuilt & 0x02) && lw > 0 && lh > 0 && mapRingTall(lw, lh))) {
      ok = 0;
      nv.lines = 1; nv.narrow = sd->l2Narrow;
      memcpy(nv.lh, sd->l2LineH, sizeof nv.lh); memcpy(nv.lv, sd->l2LineV, sizeof nv.lv);
      for (int i = 0; i < 64 * 32; i++) {
        int col = i & 63, row = i >> 6;
        if (nv.narrow && col >= 32) continue;
        int a = base[L] + ((col & 32) ? 0x400 : 0) + row * 32 + (col & 31);
        if (a < 0x6000 || a >= 0x7800 || !known[a - 0x6000]) continue;
        if (ring_low(vram[a], 0) && !lowOk[vram[a] & 0xFF]) continue;   // (its character not known: nor is the word)
        nv.on[i] = 1; nv.w[i] = vram[a]; nv.n++;
        if (lowAny && ring_low(vram[a], 0)) nv.lowOn = 1;
      }
    }
    if (ok) {
      int mapRing = L == 1 ? (sd->mapBuilt & 0x02) != 0 : L == 2 ? (sd->mapBuilt & 0x04) != 0 : 0;
      int sox = L == 1 ? sd->l2ox : L == 2 ? sd->l3ox : 0, soy = L == 1 ? sd->l2oy : L == 2 ? sd->l3oy : 0;
      int LW = lw * 16, LH = lh * 16;
      if (mapRing) mapRingDims(lw, lh, &LW, &LH);
      nv.tall = mapRing && mapRingTall(lw, lh);             // (a 32x64 tilemap: its +$400 half is below, C0/79AE)
      nv.hx = scr[L * 2]; nv.vy = scr[L * 2 + 1];
      if (margin > 16) margin = 16;                       // (the tilemap's 32 hidden lines, half on each side)
      nv.mx = (margin > 0 && W >= 256 + 32) ? margin : 0; nv.my = (margin > 0 && H >= 224 + 32) ? margin : 0;
      nv.ml = nv.mr = nv.mx;                               // (the widescreen's fight, a mod: a side the lines do not
      if (nv.mx && marginL >= 0 && marginR >= 0) {          //  move the view towards is not on the screen, and its
        nv.ml = marginL < 16 ? marginL : 16;                //  cells are columns the tilemap has not streamed -- the
        nv.mr = marginR < 16 ? marginR : 16;                //  sides show the map there)
        nv.mx = nv.ml > nv.mr ? nv.ml : nv.mr; }
      // A tilemap 32 columns wide (size bit 0 clear) wraps every 256 pixels across: its columns 32-63 are its columns
      // 0-31, and a cell at one edge shows again past the other. MEASURED, the rule's cartridge, playthrough leg 159
      // (the Lavos Core, loc 1DF, f76200): `$BC85-$BC88` = 61 68 71 00 -- BG2SC $68, 32x32 -- and the wave's edge
      // columns are the tilemap's own columns 31 / 0, not the hidden half (+$400) a 64-wide BG2 would show (GATO's
      // room: 61 69 71, battle_dual_triple_techs.md). field_bg_tilemap.md, "The cells past the screen's edge".
      nv.narrow = !nv.tall && sd->ringNarrow[L];
      for (int i = 0; i < 64 * 32; i++) {
        int sx[3], sy, ns, col = i & 63, row = i >> 6, differs = 0;
        if (nv.narrow && col >= 32) continue;
        if (!(ns = ring_cell_screens(&nv, i, sx, &sy))) continue;
        int a = base[L] + ((col & 32) ? 0x400 : 0) + row * 32 + (col & 31);
        if (a < 0x6000 || a >= 0x7800 || !known[a - 0x6000]) continue;
        Corner r; ring_corner(vram[a], L == 2, &r);
        int rLow = ring_low(vram[a], L == 2);                // (a character of `$1000-$1FFF`: the map has none such)
        if (rLow && !lowOk[vram[a] & 0xFF]) continue;       // (its character not known: nor is the word)
        int rNone = rLow ? ring_low_blank(lowNow, vram[a]) : r.chip >= nchips || !present[r.chip];
        for (int s = 0; s < ns && !differs; s++) {
          // the corner the map draws on the cell's first pixel on the screen (draw_layer's law)
          int qx = sx[s] < -nv.ml ? -nv.ml : sx[s], qy = sy < -nv.my ? -nv.my : sy;
          int px = ((cx + qx) % W + W) % W, py = ((cy + qy) % H + H) % H;
          int lx = ((px + sox) % LW + LW) % LW, ly = ((py + soy) % LH + LH) % LH;
          int k = ((ly % 16) / 8) * 2 + (lx % 16) / 8, mr, mc;
          if (!mapRing) { mr = (ly / 16) % lh; mc = (lx / 16) % lw; }
          else mapRingCell(lw, lh, lx / 16, ly / 16, &mr, &mc);
          int ti = t[mr * lw + mc];
          if (sd->held[L]) { uint16_t hv = sd->held[L][(mr * 2 + k / 2) * (lw * 2) + mc * 2 + (k & 1)]; if (hv != 0xFFFF) ti = hv; }
          const Corner* e = ti < nmeta ? &metas[ti].c[k] : NULL;
          int eNone = !e || e->chip >= nchips || !present[e->chip];
          if (eNone && rNone) continue;
          if (!eNone && !rNone && !rLow && e->chip == r.chip && e->base == r.base && e->fx == r.fx && e->fy == r.fy &&
              e->prio == r.prio) continue;
          differs = 1;
        }
        if (!differs) continue;
        nv.on[i] = 1; nv.w[i] = vram[a]; nv.n++;
        if (rLow && !rNone) nv.lowOn = 1;
      }
    }
    if (nv.n && sd->ringWide && (nv.lines || !ring_inside(&nv))) memset(&nv, 0, sizeof nv);
    if (nv.lowOn) memcpy(nv.low, lowNow, sizeof nv.low);
    RingOv* cur = &sd->rov[L];
    if (nv.n != cur->n) changed = 1;
    else if (nv.n && (nv.hx != cur->hx || nv.vy != cur->vy || nv.mx != cur->mx || nv.my != cur->my || nv.ml != cur->ml || nv.mr != cur->mr || nv.tall != cur->tall ||
                      nv.lines != cur->lines || nv.narrow != cur->narrow || nv.lowOn != cur->lowOn ||
                      (nv.lowOn && memcmp(nv.low, cur->low, sizeof nv.low)) ||
                      memcmp(nv.lh, cur->lh, sizeof nv.lh) || memcmp(nv.lv, cur->lv, sizeof nv.lv) ||
                      memcmp(nv.on, cur->on, sizeof nv.on) ||
                      memcmp(nv.w, cur->w, sizeof nv.w))) changed = 1;
    if (nv.n || cur->n) *cur = nv;
    if (nv.n) any = 1;
  }
  if (any && (cx != sd->rovCx || cy != sd->rovCy || W != sd->rovW || H != sd->rovH)) changed = 1;
  sd->rovCx = cx; sd->rovCy = cy;
  if (!changed) return 0;
  if (sd->rovW != W || sd->rovH != H)                     // (a mask of another canvas is no mask)
    for (int L = 0; L < 3; L++) { free(sd->rovMask[L]); sd->rovMask[L] = NULL; }
  sd->rovW = W; sd->rovH = H;
  for (int L = 0; L < 3; L++) {                           // the canvas pixels the cells cover (the screen's only)
    const RingOv* o = &sd->rov[L];
    if (!o->n) continue;
    if (!sd->rovMask[L] && !(sd->rovMask[L] = (uint8_t*)CtSpare((size_t)W * H, "ring"))) { sd->rov[L].n = 0; continue; }
    memset(sd->rovMask[L], 0, (size_t)W * H);
    if (o->lines) {                                       // (a line at a time: the screen, whole)
      for (int qy = 0; qy < 224; qy++)
        for (int qx = 0; qx < 256; qx++) sd->rovMask[L][(size_t)(((cy + qy) % H + H) % H) * W + ((cx + qx) % W + W) % W] = 1;
      continue;
    }
    for (int i = 0; i < 64 * 32; i++) {
      int sxs[3], sy, ns;
      if (!o->on[i] || !(ns = ring_cell_screens(o, i, sxs, &sy))) continue;
      for (int s = 0; s < ns; s++)
      for (int y = 0; y < 8; y++) {
        int qy = sy + y; if (qy < -o->my || qy >= 224 + o->my) continue;
        int py = ((cy + qy) % H + H) % H;
        for (int x = 0; x < 8; x++) {
          int qx = sxs[s] + x; if (qx < -o->ml || qx >= 256 + o->mr) continue;
          sd->rovMask[L][(size_t)py * W + ((cx + qx) % W + W) % W] = 1;
        }
      }
    }
  }
  return 1;
}
// The widescreen's (a mod): BG1 has nothing from map column `x1` on (fieldWideSceneFront). Returns 1 when it had (re-bake).
int CtFieldSceneCutFront(void* h, int x1) {
  SceneData* sd = (SceneData*)h; const int c0 = x1 / 16;
  if (!sd || !sd->l1t || c0 >= sd->w1 || sd->l1t[c0] == 0xFFFF) return 0;   // (no such metatile: draw_layer passes it over)
  for (int y = 0; y < sd->h1; y++) for (int x = c0; x < sd->w1; x++) sd->l1t[y * sd->w1 + x] = 0xFFFF;
  return 1;
}
// The widescreen's (a mod): a layer's cells are drawn only when they stand inside the screen (ring_inside). A column or a row that is
// late at the 256 view's edge would stand in the middle of its picture, where the map goes on past it.
void CtFieldSceneSetRingWide(void* h, int on) { if (h) ((SceneData*)h)->ringWide = on; }
// The layers' tilemap sizes for CtFieldSceneSetRing (field_vm.h): size[L] = the BGnSC size bits as this frame's lines
// read them, or NULL / -1: 64x32 (the field's FD/C0D7). A fight ships its own (HDMA channel 0 from `$BC85`: CD/0CA1-0CBF,
// `$2A21` bit 0 clears BG2SC's bit 0); size bit 0 clear is a tilemap 32 columns wide (RingOv narrow). Returns 1 when a
// size changed.
int CtFieldSceneSetRingSize(void* h, const int* size) {
  SceneData* sd = (SceneData*)h;
  if (!sd) return 0;
  int changed = 0;
  for (int L = 0; L < 3; L++) {
    const int v = size && size[L] >= 0 && !(size[L] & 1);
    if (sd->ringNarrow[L] != v) { sd->ringNarrow[L] = v; changed = 1; }
  }
  return changed;
}
// The number of such cells per layer (out[3], may be NULL); returns their sum.
int CtFieldSceneRingCells(void* h, int* out) {
  SceneData* sd = (SceneData*)h;
  if (out) for (int L = 0; L < 3; L++) out[L] = sd ? sd->rov[L].n : 0;
  return sd ? sd->rov[0].n + sd->rov[1].n + sd->rov[2].n : 0;
}
// ...and cell number `k` of layer L in tilemap order (CT_RINGDBG=2): its column, row and word; 0 past the last.
int CtFieldSceneRingCell(void* h, int L, int k, int* col, int* row, int* word) {
  SceneData* sd = (SceneData*)h;
  if (!sd || L < 0 || L > 2) return 0;
  for (int i = 0; i < 64 * 32; i++)
    if (sd->rov[L].on[i] && k-- == 0) { *col = i & 63; *row = i >> 6; *word = sd->rov[L].w[i]; return 1; }
  return 0;
}
// BG2/BG3 sample offsets relative to BG1, in pixels. Returns 1 when they changed (re-bake needed).
int CtFieldSceneSetLayerOffsets(void* h, int bg2x, int bg2y, int bg3x, int bg3y, int mapBuilt) {
  SceneData* sd = (SceneData*)h;
  if (!sd) return 0;
  mapBuilt &= 0x06;
  if (sd->l2ox == bg2x && sd->l2oy == bg2y && sd->l3ox == bg3x && sd->l3oy == bg3y && sd->mapBuilt == mapBuilt) return 0;
  sd->l2ox = bg2x; sd->l2oy = bg2y; sd->l3ox = bg3x; sd->l3oy = bg3y; sd->mapBuilt = (uint8_t)mapBuilt;
  return 1;
}

// BG2's scroll a line at a time, as HDMA channel 2 hands it out (field.c reads the channel's table; FD/C2C1 points it at
// the window wave while `$1DFD` is set, hdma_table.c ch2): screen line y shows the tilemap's pixel (x + hofs[y],
// y + vofs[y]), y < 224. narrow = the tilemap is 32x32 (BG2SC's size bits clear). The layer is then drawn from the
// tilemap's known words alone (CtFieldSceneSetRing, called after this). hofs = NULL: one scroll for the screen, as the
// layer offsets give it. Returns 1 when that changed (re-bake).
int CtFieldSceneSetBg2Lines(void* h, const int16_t* hofs, const int16_t* vofs, int narrow) {
  SceneData* sd = (SceneData*)h;
  if (!sd) return 0;
  if (!hofs || !vofs) { if (!sd->l2LineOn) return 0; sd->l2LineOn = 0; return 1; }
  if (sd->l2LineOn && sd->l2Narrow == (narrow != 0) && !memcmp(sd->l2LineH, hofs, sizeof sd->l2LineH) &&
      !memcmp(sd->l2LineV, vofs, sizeof sd->l2LineV)) return 0;
  memcpy(sd->l2LineH, hofs, sizeof sd->l2LineH); memcpy(sd->l2LineV, vofs, sizeof sd->l2LineV);
  sd->l2LineOn = 1; sd->l2Narrow = narrow != 0;
  return 1;
}
// BG3's horizontal scroll a line at a time, as HDMA channel 3 hands it out (field.c reads the channel's table): canvas
// row y0 + r shows BG3 `dx[r]` pixels further along than its offset (CtFieldSceneSetLayerOffsets), r < n. n = 0: one
// offset for every row. Returns 1 when that changed (re-bake).
int CtFieldSceneSetBg3Rows(void* h, const int16_t* dx, int n, int y0) {
  SceneData* sd = (SceneData*)h;
  if (!sd) return 0;
  if (!dx || n <= 0) { if (!sd->l3RowN) return 0; sd->l3RowN = 0; return 1; }
  if (n > (int)(sizeof sd->l3RowDx / sizeof sd->l3RowDx[0])) n = (int)(sizeof sd->l3RowDx / sizeof sd->l3RowDx[0]);
  if (sd->l3RowN == n && sd->l3RowY0 == y0 && !memcmp(sd->l3RowDx, dx, (size_t)n * sizeof dx[0])) return 0;
  memcpy(sd->l3RowDx, dx, (size_t)n * sizeof dx[0]); sd->l3RowN = n; sd->l3RowY0 = y0;
  return 1;
}
// The widescreen's still backdrop (a mod: field.c fieldWideStill): the layers (BL2 2 / BL3 4) the bake holds to the wide
// picture -- the 256 view's columns (canvas column vx on) drawn from canvas column vw, the picture's middle -- and mirrors
// past them instead of repeating; 0 = none, the bake as the PPU repeats a layer. Returns 1 when that changed (re-bake).
// The glow's lowest row gives way to the air's band (a mod, field_wide.c fieldWideExtGlowEnd, the room's side of it): a
// BG1 pixel with no BG1 under it, over BG3 on the sub screen, shows the main screen's other layers there
// (and the math adds BG3 as it does to them). 06B with the Steam margins on: its last row of the glow over the band.
// Returns 1 when that changed (re-bake).
int CtFieldSceneSetGlowBand(void* h, int on) {
  SceneData* sd = (SceneData*)h;
  if (!sd || sd->glowBand == (on != 0)) return 0;
  sd->glowBand = (uint8_t)(on != 0);
  return 1;
}
int CtFieldSceneSetAway(void* h, const uint8_t* cells, uint32_t key, int layers, int emptyX, int emptyY) {
  SceneData* sd = (SceneData*)h;
  if (!sd || sd->awayKey == key) return 0;
  if (key && !sd->away && !(sd->away = (uint8_t*)CtSpare(AWAY_CELLS * AWAY_CELLS, "away"))) return 0;
  if (key) memcpy(sd->away, cells, AWAY_CELLS * AWAY_CELLS);
  sd->awayKey = key; sd->awayLayers = layers; sd->awayX = emptyX; sd->awayY = emptyY;
  return 1;
}
int CtFieldSceneSetStill(void* h, int bits, int vx, int vw) {
  SceneData* sd = (SceneData*)h;
  if (!sd) return 0;
  bits &= BL2 | BL3; if (!bits) vx = vw = 0;
  if (sd->stillBits == bits && sd->stillVx == vx && sd->stillVw == vw) return 0;
  sd->stillBits = (uint8_t)bits; sd->stillVx = vx; sd->stillVw = vw;
  return 1;
}

// A DMA into the BG1/BG2 characters: VRAM words $2000-$4FFF are what chips12 holds (chip c = word $2000 + c*16 -- the
// metatiles' chip numbers are the tile numbers minus 256, parse_metas's sub256), so `n` bytes of 4bpp planar
// characters replace n/32 chips from `vramWord` on. FD/E022's $80 bytes are four. Returns 1 when a chip changed.
int CtFieldSceneTileDma(void* h, int vramWord, const uint8_t* bytes, int n) {
  SceneData* sd = (SceneData*)h;
  if (!sd || !sd->chips12 || !bytes || vramWord < 0x2000 || ((vramWord - 0x2000) & 15)) return 0;
  int c0 = (vramWord - 0x2000) >> 4, changed = 0;
  CtTileIdsDma(&sd->ids, vramWord, n, -1);
  for (int j = 0; j < n / 32 && c0 + j < 768; j++) {
    uint8_t t[64];
    decode_tile(bytes + j * 32, 4, t);
    uint8_t* d = sd->chips12 + (size_t)(c0 + j) * 64;
    if (!sd->pres12[c0 + j] || memcmp(d, t, 64)) { memcpy(d, t, 64); sd->pres12[c0 + j] = 1; changed = 1; }
  }
  return changed;
}
// Where the last such DMA's bytes came from, for the characters' ids: $7F:src; -1 = the location's packets, loaded again.
void CtFieldSceneTileFrom(void* h, int vramWord, int n, int src) {
  SceneData* sd = (SceneData*)h;
  if (sd && src < 0) CtTileIdsLoad(&sd->ids, sd->rec);
  if (!sd || src < 0) return;
  CtTileIdsDma(&sd->ids, vramWord, n, src);
  // A picture an earlier location left in $7F:6000: other programs write there too (a world map, the gate's), so the id
  // stands only while the character is still the packet's.
  if (!sd->ids.animKept[0] && !sd->ids.animKept[1]) return;
  for (int c = (vramWord - 0x2000) >> 4, e = c + n / 32; c < e; c++) {
    uint8_t b[32], px[64];
    if (c < 0 || c >= 768 || sd->ids.bg12[c] == CT_TILE_NONE) continue;
    if (CtTileIdBytes(sd->ids.bg12[c], 32, b)) { decode_tile(b, 4, px); if (!memcmp(px, sd->chips12 + (size_t)c * 64, 64)) continue; }
    sd->ids.bg12[c] = CT_TILE_NONE;
  }
}
// ...by a fight's era background `era` (D1/ECF3).
void CtFieldSceneTileEra(void* h, int vramWord, int n, int era) {
  SceneData* sd = (SceneData*)h;
  if (sd) CtTileIdsEra(&sd->ids, vramWord, n, era);
}
// BG3's characters from the VRAM image ($5000 + 8 words each). The load ships $1000 bytes whatever the file's length
// (C0/6E19), the window's text lines stand at $5800 (C0/6ECB), and a word can name the tilemaps ($6000 on); op 29 writes its
// font over 000-03F (C0/6E27) and C0/6F5E its own over 0FC-0FF, the map's tilemap standing. `charKnown` answers for
// $5000-$5FFF, `mapKnown` for $6000-$77FF: a character with a word not known is the file's, past the file absent. One of the
// file's that VRAM holds no more has no id either: an art pack's picture is the old character's. Returns 1 when one the
// map names changed (the bake's input). disasm/notes/field_bg3_chars_past_file.md.
static int bg3FileWords(SceneData* sd) {                        // the file's characters as VRAM's words, once
  if (sd->file3) return 1;
  sd->file3 = calloc(CT_BG3_CHARS, sizeof *sd->file3); if (!sd->file3) return 0;
  for (int j = 0; j < sd->nfile3 && j < CT_BG3_CHARS; j++)
    for (int y = 0; y < 8; y++) {
      unsigned w = 0;
      for (int x = 0; x < 8; x++) { const uint8_t v = sd->chips3[(size_t)j * 64 + y * 8 + x]; w |= (unsigned)(v & 1) << (7 - x) | (unsigned)(v >> 1 & 1) << (15 - x); }
      sd->file3[j][y] = sd->chr3[j][y] = (uint16_t)w;
    }
  return 1;
}
int CtFieldSceneBg3Chars(void* h, const uint16_t* vram, const uint8_t* charKnown, const uint8_t* mapKnown) {
  SceneData* sd = (SceneData*)h;
  static const uint8_t yes[8] = { 1, 1, 1, 1, 1, 1, 1, 1 };
  uint8_t moved[CT_BG3_CHARS]; int any = 0;
  if (!sd || !sd->has_l3 || !sd->chips3 || !sd->pres3 || !vram || !bg3FileWords(sd)) return 0;
  for (int j = 0; j < CT_BG3_CHARS; j++) {
    const int a = 0x5000 + j * 8, known = !memcmp(a < 0x6000 ? charKnown + a - 0x5000 : mapKnown + a - 0x6000, yes, 8);
    const int file = j < sd->nfile3, on = known || file;
    const uint16_t* w = known ? vram + a : sd->file3[j];
    moved[j] = 0;
    if (file) {
      sd->swap3[j] = known && memcmp(w, sd->file3[j], 16) != 0;
      if (j < 256) sd->ids.bg3[j] = sd->swap3[j] || sd->ids.set3 < 0 ? CT_TILE_NONE : CT_TILE_ID(sd->ids.set3, j);
    }
    if (on == sd->pres3[j] && (!on || !memcmp(sd->chr3[j], w, 16))) continue;
    if (on) {
      uint8_t b[16];
      for (int k = 0; k < 8; k++) { b[2 * k] = (uint8_t)w[k]; b[2 * k + 1] = (uint8_t)(w[k] >> 8); }
      memcpy(sd->chr3[j], w, 16); decode_tile(b, 2, sd->chips3 + (size_t)j * 64);
    }
    sd->pres3[j] = (uint8_t)on; moved[j] = 1; any = 1;
  }
  if (!any) return 0;
#define MOVED3(c) ((c) < CT_BG3_CHARS && moved[c])
  for (int i = 0; i < 0x800; i++) if (MOVED3(vram[CT_VRAM_BG3_MAP + i] & 0x3FF)) return 1;       // BG3's tilemap (the ring's cells)
  if (sd->l3t && sd->meta3)
    for (int i = 0; i < sd->w3 * sd->h3; i++)
      if (sd->l3t[i] < 256) for (int k = 0; k < 4; k++) if (MOVED3(sd->meta3[sd->l3t[i]].c[k].chip)) return 1;
#undef MOVED3
  return 0;
}
// The field's live CGADSUB ($0BE0, see sceneEffect). Returns 1 when it changes the bake's input.
int CtFieldSceneSetEffect(void* h, int cgadsub) {
  SceneData* sd = (SceneData*)h;
  if (!sd) return 0;
  int ef = cgadsub & 0xFF, ch = !sd->fxLiveOn ? ef != sd->effect_flags : ef != sd->fxLive;
  sd->fxLive = ef; sd->fxLiveOn = 1;
  return ch;
}
int CtFieldSceneSetScreenLive(void* h, int tm, int ts) {
  SceneData* sd = (SceneData*)h;
  if (!sd) return 0;
  int b = (tm & 0x07) | ((tm & 0x10) >> 1) | ((ts & 0x07) << 4) | ((ts & 0x10) << 3);
  int ch = !sd->scrLiveOn ? b != sd->screen_flags : b != sd->scrLive;
  sd->scrLive = b; sd->scrLiveOn = 1;
  return ch;
}
int CtFieldSceneSetScreen(void* h, int on, int cgwsel, int cgadsub, int tm, int ts) {
  SceneData* sd = (SceneData*)h;
  if (!sd) return 0;
  if (!on) { int ch = sd->scrOn != 0; sd->scrOn = 0; return ch; }
  int om = (tm & 0x10) != 0, os = (ts & 0x10) != 0;
  tm &= 0x07; ts &= 0x07;
  if (sd->scrOn && sd->scrCGWSEL == cgwsel && sd->scrCGADSUB == cgadsub && sd->scrTM == tm && sd->scrTS == ts
      && sd->scrObjM == om && sd->scrObjS == os) return 0;
  sd->scrOn = 1; sd->scrCGWSEL = cgwsel; sd->scrCGADSUB = cgadsub; sd->scrTM = tm; sd->scrTS = ts;
  sd->scrObjM = om; sd->scrObjS = os;
  return 1;
}
// The BG colours: CGRAM 0-127 as the NMI uploads them, from the live page $7E:2200 (BGR555 words). Every writer of the
// field's colours meets there -- C0/7084's load, FD/E39C's animation records, op 0x88 -- so the bake reads the page, not
// a palette of its own. Returns 1 when a colour changed.
int CtFieldSceneSetCgram(void* h, const uint8_t* page) {
  SceneData* sd = (SceneData*)h;
  if (!sd || !page) return 0;
  uint8_t np[128][3];
  for (int i = 0; i < 128; i++) snes_rgb((uint16_t)(page[i * 2] | (page[i * 2 + 1] << 8)), np[i]);
  if (!memcmp(np, sd->pal, sizeof np)) return 0;
  memcpy(sd->pal, np, sizeof np);
  return 1;
}
// The three maps as WRAM holds them (C0/A521-A66B's layout, lz.c ct_lz_map_to_wram): BG1 cells at $7E:3000, BG2 at
// $3040, BG3 at $3080, each row $100 bytes apart, and the +256 bits in $30C0 (bit 0 BG1, bit 1 BG2). A door or a chest
// opens by incrementing a cell there (C0/0D4C, C0/1705), so a WRAM image that came from somewhere else -- a seed --
// carries its open doors only in these bytes. Returns 1 when a cell changed.
int CtFieldSceneMapFromWram(void* h, const uint8_t* s7e) {
  return CtFieldSceneMapFromWramRect(h, s7e, 0, 0, 63, 63, 7);
}
// ...the same over a rect of chosen layers (bit 0/1/2 = BG1/BG2/BG3): what op 0xE5's style branch re-uploads -- C0/75E9 /
// 78EC / 7CB5 build the tilemaps from this WRAM map, after C0/1790's AF4E moved the rect in it. It reads the map rather
// than copying inside the render's layers, because a copy can park rects in rows the layers do not have (loc 002's
// curtain at rows $12-$1C and $32-$3C of a 64-row map).
int CtFieldSceneMapFromWramRect(void* h, const uint8_t* s7e, int x0, int y0, int x1, int y1, int layers) {
  SceneData* sd = (SceneData*)h;
  if (!sd || !s7e) return 0;
  int changed = 0;
  for (int L = 0; L < 3; L++) {
    if (!(layers & (1 << L))) continue;
    uint16_t* t = L == 0 ? sd->l1t : L == 1 ? sd->l2t : sd->l3t;
    int w = L == 0 ? sd->w1 : L == 1 ? sd->w2 : sd->w3, hh = L == 0 ? sd->h1 : L == 1 ? sd->h2 : sd->h3;
    if (!t || w > 64 || hh > 64) continue;
    for (int y = y0 < 0 ? 0 : y0; y <= y1 && y < hh; y++)
      for (int x = x0 < 0 ? 0 : x0; x <= x1 && x < w; x++) {
        int o = y * 256 + x;
        uint16_t v = (uint16_t)(s7e[FR_MAP_BG1_CELLS + L * 0x40 + o] | ((L < 2 && (s7e[FR_TILE_PROP0 + o] >> L) & 1) ? 0x100 : 0));
        if (t[y * w + x] != v) { t[y * w + x] = v; changed = 1; }
      }
  }
  return changed;
}
// The picture is the VRAM's, not the WRAM map's. The tilemaps are rebuilt from the WRAM map only at the ROM's uploads:
// the load's fill (C0/0A50), op 0xE5's style branch (C0/179A), the camera streamer's edges (C0/93E1 -> C0/979B..9918
// -> builders C0/8243-8442, uploaded by the NMI's C0/EB91 -> C0/8445..), and the door / chest handlers' writes. Op 0xE4
// (C0/3D97) only runs C0/AF4E on the WRAM map, so a chip the VRAM holds keeps its old metatile until one of those
// rewrites it. The layers (l1t..) follow the WRAM map; a held chip shows the metatile it had when the copy came.
// disasm/notes/field_tile_copy_e4.md.
static int picInWin(int c, int lo, int hi, int cm) {   // chip c inside [lo..hi] on a map that wraps at cm + 1 chips
  int span = (hi - lo) & 0xFF;
  return span >= cm || ((c - lo) & cm) <= span;
}
static uint16_t* picHeld(SceneData* sd, int L, int* w, int* hh) {
  *w = L == 0 ? sd->w1 : L == 1 ? sd->w2 : sd->w3; *hh = L == 0 ? sd->h1 : L == 1 ? sd->h2 : sd->h3;
  return L == 0 ? sd->l1t : L == 1 ? sd->l2t : sd->l3t;
}
// Before a copy lands on the layers: the chips of the metatile rect (x0..x1, y0..y1) that the VRAM holds -- inside the
// chip window win[0..3] (left, top, right, bottom, inclusive; the map wraps at cmx + 1 / cmy + 1 chips), or every chip
// when win is NULL (a layer built from the map, which no streamer rewrites) -- keep the metatile they show now.
int CtFieldScenePicHold(void* h, int layer, int x0, int y0, int x1, int y1, const int* win, int cmx, int cmy) {
  SceneData* sd = (SceneData*)h;
  if (!sd || layer < 0 || layer > 2) return 0;
  int w, hh; const uint16_t* t = picHeld(sd, layer, &w, &hh);
  if (!t || w <= 0 || hh <= 0) return 0;
  int n = 0;
  for (int y = y0 < 0 ? 0 : y0; y <= y1 && y < hh; y++)
    for (int x = x0 < 0 ? 0 : x0; x <= x1 && x < w; x++)
      for (int k = 0; k < 4; k++) {
        int cx = x * 2 + (k & 1), cy = y * 2 + k / 2;
        if (win && !(picInWin(cx, win[0], win[2], cmx) && picInWin(cy, win[1], win[3], cmy))) continue;
        if (!sd->held[layer]) {
          sd->held[layer] = (uint16_t*)CtSpare((size_t)w * hh * 4 * sizeof(uint16_t), "held");
          if (!sd->held[layer]) return n;
          memset(sd->held[layer], 0xFF, (size_t)w * hh * 4 * sizeof(uint16_t));
        }
        uint16_t* p = &sd->held[layer][cy * (w * 2) + cx];
        if (*p == 0xFFFF) { *p = t[y * w + x]; sd->heldN[layer]++; n++; }
      }
  return n;
}
// An upload rewrote chips from the WRAM map: release the held ones outside the chip window (the streamer builds every
// chip that enters it, C0/8243-8442; what lies outside is not on the screen), or all of them when win is NULL (a rebuild).
// Returns the number released (the picture changed).
int CtFieldScenePicRelease(void* h, int layer, const int* win, int cmx, int cmy) {
  SceneData* sd = (SceneData*)h;
  if (!sd || layer < 0 || layer > 2 || !sd->held[layer] || !sd->heldN[layer]) return 0;
  int w, hh; picHeld(sd, layer, &w, &hh);
  int n = 0;
  for (int cy = 0; cy < hh * 2; cy++)
    for (int cx = 0; cx < w * 2; cx++) {
      uint16_t* p = &sd->held[layer][cy * (w * 2) + cx];
      if (*p == 0xFFFF) continue;
      if (win && picInWin(cx, win[0], win[2], cmx) && picInWin(cy, win[1], win[3], cmy)) continue;
      *p = 0xFFFF; n++;
    }
  sd->heldN[layer] -= n;
  return n;
}
// ...the same over a metatile rect: a handler that writes its block to VRAM itself (the doors' C0/0D78..1454, the chest's
// C0/1705) shows the WRAM's cells there at once.
int CtFieldScenePicReleaseRect(void* h, int layer, int x0, int y0, int x1, int y1) {
  SceneData* sd = (SceneData*)h;
  if (!sd || layer < 0 || layer > 2 || !sd->held[layer] || !sd->heldN[layer]) return 0;
  int w, hh; picHeld(sd, layer, &w, &hh);
  int n = 0;
  for (int y = y0 < 0 ? 0 : y0; y <= y1 && y < hh; y++)
    for (int x = x0 < 0 ? 0 : x0; x <= x1 && x < w; x++)
      for (int k = 0; k < 4; k++) {
        uint16_t* p = &sd->held[layer][(y * 2 + k / 2) * (w * 2) + x * 2 + (k & 1)];
        if (*p != 0xFFFF) { *p = 0xFFFF; n++; }
      }
  sd->heldN[layer] -= n;
  return n;
}
void CtFieldSceneDumpTiles(void* h, int x0, int y0, int x1, int y1) {
  SceneData* sd = (SceneData*)h;
  fprintf(stderr, "[tiles] L1 (%d..%d, %d..%d):\n", x0, x1, y0, y1);
  for (int y = y0; y <= y1; y++) {
    fprintf(stderr, "  y=%2d:", y);
    for (int x = x0; x <= x1; x++) fprintf(stderr, " %03X", sd->l1t[y * sd->w1 + x]);
    fprintf(stderr, "\n");
  }
  fprintf(stderr, "[tiles] L2:\n");
  for (int y = y0; y <= y1; y++) {
    fprintf(stderr, "  y=%2d:", y);
    for (int x = x0; x <= x1; x++) fprintf(stderr, " %03X", sd->l2t[y * sd->w2 + x]);
    fprintf(stderr, "\n");
  }
}

// C0/0D3E, the door machine: when the collision commit reports a door underfoot ($0117 bit 4, C0/9D47), it clears the
// bit, reads the L1 metatile at the latched tile $015B and dispatches on its value (0xE6 C0/0D78, 0xEC 0E5F, 0xEE
// 1014, 0xFA 11C9, 0xFC 1454, else C0/16DC). Each handler runs `INC A / STA $7E3000,X` over a fixed block of tiles
// (DOOR below), so "open" is "closed + 1". The bumped ids match no case, so a second step is inert and the door stays
// open until the location reloads; the collision planes do not change. disasm/notes/field_doors_occluders_decisionbox.md.
// The +256 bank bit is the top byte of the l1t word, and the ROM's INC is 8-bit on the plane byte, so it must not
// carry into it.
int CtFieldSceneDoorOpen(void* h, int tx, int ty) {
  SceneData* sd = (SceneData*)h;
  if (!sd || !sd->l1t || tx < 0 || ty < 0 || tx >= sd->w1 || ty >= sd->h1) return 0;
  int id = sd->l1t[ty * sd->w1 + tx] & 0xFF;
  static const struct { uint8_t id; int8_t n; int8_t dc[6], dr[6]; } DOOR[5] = {
    { 0xE6, 2, { 0, 0, 0, 0, 0, 0 },  {  0, -1,  0,  0,  0,  0 } },   // C0/0D78
    { 0xEC, 4, { 0, 1, 1, 0, 0, 0 },  {  0,  0, -1, -1,  0,  0 } },   // C0/0E5F
    { 0xEE, 4, { 0,-1,-1, 0, 0, 0 },  {  0,  0, -1, -1,  0,  0 } },   // C0/1014
    { 0xFA, 6, { 0, 1, 1, 0, 0, 1 },  {  0,  0, -1, -1, -2, -2 } },   // C0/11C9
    { 0xFC, 6, { 0,-1,-1, 0, 0,-1 },  {  0,  0, -1, -1, -2, -2 } },   // C0/1454
  };
  for (int k = 0; k < 5; k++) {
    if (DOOR[k].id != id) continue;
    for (int u = 0; u < DOOR[k].n; u++) {
      int cx = tx + DOOR[k].dc[u], cy = ty + DOOR[k].dr[u];
      if (cx < 0 || cy < 0 || cx >= sd->w1 || cy >= sd->h1) continue;
      uint16_t* t = &sd->l1t[cy * sd->w1 + cx];
      *t = (uint16_t)((*t & 0xFF00) | ((*t + 1) & 0xFF));   // 8-bit INC of the plane byte only
    }
    return 1;
  }
  return 0;                                              // C0/16DC: not a door metatile
}

// C0/16DC, the treasure chest (the door dispatcher falls into it, C0/0D75 BRL). A chest is requested by the A-button
// treasure probe C0/1E4C ($0117 bit 1 + $015D):
//   16DC LDA $17 / BIT #02 / BNE ->16E5 / BRL ->1770      ; the request bit
//   16E5 STZ $61 / LDA #02 / TRB $17 / JSR C0/1BA7
//   16EE LDX $5D / LDA $7E3000,X                          ; the L1 metatile at the requested tile
//   16F4 CMP #FE / BEQ ->1700 ; INC $61 ; CMP #E0 / BEQ ->1700 ; BRA ->1770
//   1700 INC A / STA $7E3000,X / [1705..] re-upload the metatile to VRAM
// Two closed-chest ids exist, $FE and $E0; "open" is "closed + 1" on one metatile, and a second request is inert.
// $0161 (0 for $FE, 1 for $E0) is read only by the SFX/animation arm. disasm/notes/field_treasure_chests.md.
int CtFieldSceneChestOpen(void* h, int tx, int ty) {
  SceneData* sd = (SceneData*)h;
  if (!sd || !sd->l1t || tx < 0 || ty < 0 || tx >= sd->w1 || ty >= sd->h1) return 0;
  uint16_t* t = &sd->l1t[ty * sd->w1 + tx];
  int id = *t & 0xFF;
  if (id != 0xFE && id != 0xE0) return 0;                // 16F4/16F8: neither chest family
  *t = (uint16_t)((*t & 0xFF00) | ((id + 1) & 0xFF));    // 1700 INC A (8-bit, the +256 bank bit stays)
  return 1;
}

void CtFieldSceneCopyTiles(void* h, int sl, int st, int el, int eb, int dl, int dt, int flags) {
  SceneData* sd = (SceneData*)h;
  int rw = el - sl + 1, rh = eb - st + 1;
  if (rw <= 0 || rh <= 0) return;
  for (int pass = 0; pass < 3; pass++) {
    uint16_t* L; int lw, lh, bit;
    // C0/AF4E flag dispatch: bit0/1/2 = tile planes $3000/$3040/$3080 (L1/L2/L3); bits
    // 3/4/5 = the prop planes $30C0/$7000/$7040 (bit3's full-byte copy carries the prio bits
    // 0-1 = tprio below; the shape/z part lands in the field's collision planes, field.c).
    // Not ported here: bits 6/7, the partial $30C0 bit0/bit1-only copies.
    if (pass == 0) { L = sd->l1t; lw = sd->w1; lh = sd->h1; bit = flags & 0x01; }
    else if (pass == 1) { L = sd->l2t; lw = sd->w2; lh = sd->h2; bit = flags & 0x02; }
    else { L = sd->l3t; lw = sd->w3; lh = sd->h3; bit = flags & 0x04; }
    if (!bit || !L) continue;
    for (int y = 0; y < rh; y++)
      for (int x = 0; x < rw; x++) {
        int sx = sl + x, sy = st + y, dx = dl + x, dy = dt + y;
        if (sx < 0 || sx >= lw || sy < 0 || sy >= lh) continue;
        if (dx < 0 || dx >= lw || dy < 0 || dy >= lh) continue;
        L[dy * lw + dx] = L[sy * lw + sx];
      }
  }
  if ((flags & 0x08) && sd->tprio) {                    // $30C0 full-byte copy: the half-tile
    int lw = sd->tpw, lh = sd->tph;                     // BG-prio bits travel with the room
    for (int y = 0; y < rh; y++)                        // state (the shape part = field.c
      for (int x = 0; x < rw; x++) {                    // fieldCollFromWramRect)
        int sx = sl + x, sy = st + y, dx = dl + x, dy = dt + y;
        if (sx < 0 || sx >= lw || sy < 0 || sy >= lh) continue;
        if (dx < 0 || dx >= lw || dy < 0 || dy >= lh) continue;
        sd->tprio[dy * lw + dx] = sd->tprio[sy * lw + sx];
      }
  }
}

// Sprite compositor: ports assets/sprites.py compose_frame. The packed blob is
// [size u8][nframes u8][ntiles u16] palette(16*RGB) tiles(ntiles*64) then per frame
// units*4 chip u16 + units*2 signed offset bytes. Each of the 4 chips per unit is a
// quadrant (TL/TR/BL/BR); chip low 11 bits = source tile, 0x4000 flip-x. (Bit 15,
// set in some frames' records, is read by nobody: the drain tests `BIT #4000` alone, C0/CC5F and 14 other places.)
// (Eleven: the anim drain's two copiers mask the record's word with `AND #07FF`, C0/E687 and C0/E534, and take the
// tile from $CF:($CD + tile*32). Ayla's pack has 1120 tiles and 29 of her frames use tiles $400-$45F; with ten bits they
// were drawn from the tiles 1024 below -- playthrough leg 126's end, her frames 1D / 1E.)
int CtComposeSprite(const uint8_t* blob, uint32_t blobLen, int frame, uint8_t* out, uint8_t* outPal) {
  return CtComposeSpriteHalves(blob, blobLen, frame, out, outPal, NULL, NULL);
}
int CtComposeSpriteBox(const uint8_t* blob, uint32_t blobLen, int frame, uint8_t* out, uint8_t* outPal, int* box) {
  return CtComposeSpriteHalves(blob, blobLen, frame, out, outPal, box, NULL);
}
// Which priority byte each unit takes -- the anim drain's attr fill, read off the four class bodies (bank C0):
//   class 0 (4 units), C0/CD47-CDBB and its twin C0/CE77..: per unit, `LDA $7F4804,X` (the unit's Y offset, the frame
//     record's +0x21 + 2k byte) / `CMP #E8` / `BCC` -> `ORA $0C00,Y` (the top byte) when the offset is below E8
//     unsigned (-128..-25 and every non-negative one), else `ORA $0C01,Y` (the bottom byte): a unit whose offset is
//     -24..-1, the one at the anchor's foot.
//   class 1 (8 units), C0/D0F0-D114 / C0/D257-D27B / C0/D4C6..: units 0-3 `ORA $0C00,Y`, units 4-7 `ORA $0C01,Y`.
//   class 2 (12 units), C0/DA23-DA5C / C0/DCE2.. / C0/DEE7-DF20 / C0/E0E2..: units 0-3 $0C00, units 4-11 $0C01.
//   class 3 (24 units), C0/E4D1-E52F: `LDA #22` into all 24 attrs -- OBJ priority 2, neither byte read.
// `half` (may be NULL) receives, per opaque pixel, the source of the unit that owns it: 0 = $0C00, 1 = $0C01, 2 = the
// fixed priority 2. disasm/notes/field_obj_unit_priority.md.
int CtComposeSpriteHalves(const uint8_t* blob, uint32_t blobLen, int frame, uint8_t* out, uint8_t* outPal, int* box,
                          uint8_t* half) {
  int bx0 = CT_SPR_W, by0 = CT_SPR_H, bx1 = -1, by1 = -1;
  if (box) { box[0] = bx0; box[1] = by0; box[2] = bx1; box[3] = by1; }
  if (!blob || blobLen < 4 + 48) return 0;
  int size = blob[0] & 3, nframes = blob[1];
  int ntiles = blob[2] | (blob[3] << 8);
  if (frame < 0 || frame >= nframes) return 0;
  static const int UNITS[4] = { 4, 8, 12, 24 };          // groups*tpg for size 0..3
  int units = UNITS[size];
  const uint8_t* pal = blob + 4;
  const uint8_t* tiles = pal + 48;
  uint32_t framesz = (uint32_t)units * 10;               // units*4*2 chips + units*2 offsets
  uint32_t need = 4 + 48 + (uint32_t)ntiles * 64 + framesz * (uint32_t)(frame + 1);
  if (blobLen < need) return 0;
  const uint8_t* fr = tiles + (uint32_t)ntiles * 64 + (uint32_t)frame * framesz;
  const uint8_t* offs = fr + (uint32_t)units * 8;        // after units*4 u16 chips
  memcpy(outPal, pal, 48);
  memset(out, 0, CT_SPR_W * CT_SPR_H);
  for (int k = 0; k < units * 4; k++) {
    int chip = fr[k * 2] | (fr[k * 2 + 1] << 8);
    int src = chip & 0x7FF;
    if (src >= ntiles) continue;
    int fx = chip & 0x4000;
    int lx = (k & 1) ? 8 : 0, ly = (k & 2) ? 8 : 0;      // k%4: 0 TL,1 TR,2 BL,3 BR
    int ox = (int8_t)offs[(k / 4) * 2], oy = (int8_t)offs[(k / 4) * 2 + 1];
    int u = k / 4;                                       // the unit = the ROM's OBJ tile t
    uint8_t hs = size == 3 ? 2 : size ? (u < 4 ? 0 : 1) : (offs[u * 2 + 1] >= 0xE8 ? 1 : 0);
    const uint8_t* tile = tiles + (uint32_t)src * 64;
    for (int y = 0; y < 8; y++)
      for (int x = 0; x < 8; x++) {
        uint8_t v = tile[y * 8 + (fx ? 7 - x : x)];
        if (!v) continue;
        int px = ox + lx + x + CT_SPR_OX, py = oy + ly + y + CT_SPR_OY;
        // The first unit is in front: unit k is the ROM's OBJ tile t = k, the OAM build copies the tiles in t order
        // into ascending slots (oam.md, C0/CC22 decoder + C0/B330 copy), and a lower OAM slot wins. So a pixel
        // already drawn is kept.
        if (px >= 0 && px < CT_SPR_W && py >= 0 && py < CT_SPR_H && !out[py * CT_SPR_W + px]) {
          out[py * CT_SPR_W + px] = v;
          if (half) half[py * CT_SPR_W + px] = hs;
          if (px < bx0) bx0 = px; if (px > bx1) bx1 = px;
          if (py < by0) by0 = py; if (py > by1) by1 = py;
        }
      }
  }
  if (box) { box[0] = bx0; box[1] = by0; box[2] = bx1; box[3] = by1; }
  return 1;
}

// The field's VRAM tilemaps as the ROM writes them (C0/794E BG2, C0/7CE7 BG3, and BG1's twin), for a host that has to
// hand a translated stage the VRAM the field left: entry 3 ($7E:671F) DMA-reads BG1's tilemap rows at $6140 and keeps
// the field's characters. FD/C0D7 gives every field BG a 64x32 tilemap ($6000 / $6800 / $7000 in words); the two
// 32x32 halves are filled by the law draw_layer already follows (the first with metatiles (0..15, 0..15), the second
// with columns 16..31 when the layer is wider than 16, else rows 16..31 when taller, else the first again). The
// word writer C0/79CF: per metatile `$7E:B000 + id*8` holds the four corner words, TL TR on the even row and BL BR
// on the odd, each `chip | pal << 10 | prio << 13 | fx << 14 | fy << 15` -- the pack's Corner is that word decoded
// (chip, base = pal*16, fx, fy, prio), and the map's +256 prio variants are baked into the tile ids.
static void vram_tilemap_layer(uint16_t* vram, int base, const uint16_t* tiles, int lw, int lh, const uint8_t* asm8, int nmeta, int halves) {
  if (!tiles || !asm8) return;
  // The builders walk all 64 rows into $7E:C800 (C0/794E: rows 0-31, then C0/7976 / 7991 / 79AE for the second
  // half); the entry uploads one half (C0/7F62, $0800 bytes) or both (C0/7F77, $1000) -- BG1 always one (C0/0A9F),
  // BG2 both with $1D35 bit1 (C0/0AB4), BG3 both with bit2 (C0/0AE1). A half not uploaded keeps what VRAM held (the
  // credits' text tilemap on the attract's 06B) until the streamer's rows reach it.
  for (int half = 0; half < halves; half++)
    for (int my = 0; my < 16; my++)
      for (int mx = 0; mx < 16; mx++) {
        int ti;
        if (half == 0)          ti = tiles[(my % lh) * lw + (mx % lw)];
        else if (lw != 16)      ti = tiles[(my % lh) * lw + ((mx + 16) % lw)];              // C0/7991
        else if (lh != 16)      ti = tiles[((my + 16) % lh) * lw + mx];                     // C0/79AE
        else                    ti = tiles[(my % lh) * lw + mx];                            // C0/7976
        if (ti >= nmeta) continue;
        for (int k = 0; k < 4; k++) {                                    // C0/79FC B000,X / B002,X (even row) and
          const uint8_t* e = asm8 + (size_t)ti * 8 + (size_t)k * 2;      // C0/7AE5 B004,X / B006,X (odd row)
          int row = my * 2 + (k / 2), col = mx * 2 + (k % 2);
          vram[base + half * 0x400 + row * 32 + col] = (uint16_t)(e[0] | (e[1] << 8));
        }
      }
}
// `asm12` = the tileset's assembly as C0/09DD put it at $7E:B000 (ct_lz_load_assembly), `asm3` = the BG3 assembly
// at $7E:C000 (C0/0A14) or NULL. The ids in the pack's tilemaps carry the ROM's +256 prio variant already.
// `d35` = $1D35 (the detached-layer bits, A4A5/A4F5), `bg3` = C0/0ACC-0AD6's gate (`$0BCA & 1` and `$01BB == 0`).
int CtFieldSceneVramTilemaps(void* h, uint16_t* vram, const uint8_t* asm12, const uint8_t* asm3, int d35, int bg3) {
  SceneData* sd = (SceneData*)h;
  if (!sd || !vram || !asm12) return 0;
  vram_tilemap_layer(vram, 0x6000, sd->l1t, sd->w1, sd->h1, asm12, 512, 1);                       // C0/0A9F: 7F62
  vram_tilemap_layer(vram, 0x6800, sd->l2t, sd->w2, sd->h2, asm12, 512, (d35 & 0x02) ? 2 : 1);   // C0/0AB4-0AC0
  if (bg3 && sd->has_l3 && asm3)
    vram_tilemap_layer(vram, 0x7000, sd->l3t, sd->w3, sd->h3, asm3, 256, (d35 & 0x04) ? 2 : 1);   // C0/0AE1-0AED
  return 1;
}
