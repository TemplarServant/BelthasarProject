// world_map.c -- the world map ($027C = 6) and the time gauge ($027C = 8), out of world.c (D8).
#include "rom_tables.h"
#include "world.h"
#include "ct_owobj.h"   // the ambient-object block ABI (offsets/class shared with the host)
#include "vwf.h"      // C2/57DF / 5823: the proportional text (the world map's era label)
#include "lz.h"       // C6/E028: the world scripts' far call into C3/0002 (ct_lz_decompress_bounded)
#include "romview.h"  // the ROM's tables from ct_assets.dat (CT_ASSET_TABLE): every read of g_owRom goes through it
#include "tables/ow_anim.h"  // ROM $C3:E000..EFFF: the anim sub-VM's pointer table + bytecode
#include <string.h>
#include <stddef.h>   // ptrdiff_t (the draw list maps a block pointer back to its index)
#include <stdio.h>      // CT_MAILTRACE only (env-gated debug trace in CtWorldSoundRequest)
#include <stdlib.h>
#include "world_epoch.h"
#include "world_dactyl.h"
#include "world_map.h"
#include "world_ram.h"
#include "menu_ram.h"
#include "battle_ram.h"
#include "bank7f_ram.h"
#include "field_ram.h"

// ---- The world map ($027C = 6: C2/258D -> C2/631F) ----
// disasm/notes/ow_world_map.md. Select aboard the Epoch or a Dactyl. A mode-7 picture of the whole world built from its own
// map: one pixel wide and two high for each 16 x 16 cell (the colour of one pixel of the cell's tiles), zoomed out from the
// party's place (class $666C), the party's and the Epoch's markers and the era's label; B zooms back in.
static void owLzTo(uint8_t* ram, uint32_t src, uint8_t bank, uint16_t dst);   // (with the time gauge, below)
static unsigned owRomW6(unsigned off) {                                // a word of bank $C6
  long o = ROM_BANK_C6 + (long)off;
  return (g_owRom && o + 1 < g_owRomLen) ? (unsigned)(owRB(o) | (owRB(o + 1) << 8)) : 0u;
}
// C2/658E: the colours the map drops (the sea's, the lava's): 0F, 2F and 24-2B; on 1F3 40-4E instead.
static uint8_t owMapFilter(const uint8_t* ram, uint8_t a) {
  if (obW(ram + MR_FIELD_LOCATION) == 0x01F3) return (a >= 0x40 && a < 0x4F) ? 0 : a;
  if (a == 0x0F || a == 0x2F || (a >= 0x24 && a < 0x2C)) return 0;
  return a;
}
// C2/653E: one cell's two pixels -- its block definition at `$0E` (8 bytes: four tile words), the tiles of words 1 and 3
// through C2/6400's table at $7E:AB25 (one colour a tile), each OR its palette ((attr & 1C) << 2), filtered, at ($05) and
// ($05) + 8 (the next row of the mode-7 char) unless the tile's colour is 0.
static void owMapCell(uint8_t* ram) {
  unsigned e = obW(ram + 0x0E), at = obW(ram + 0x05);
  ram[0x00] = (uint8_t)((ram[(e + 3) & 0xFFFF] & 0x1C) << 2); ram[0x01] = (uint8_t)((ram[(e + 7) & 0xFFFF] & 0x1C) << 2);
  uint8_t c = ram[WR_MAP_TILE_COLOUR + (obW(ram + ((e + 2) & 0xFFFF)) & 0x03FF)];
  if (c) ram[at & 0xFFFF] = owMapFilter(ram, (uint8_t)(c | ram[0x00]));
  c = ram[WR_MAP_TILE_COLOUR + (obW(ram + ((e + 6) & 0xFFFF)) & 0x03FF)];
  if (c) ram[(at + 8) & 0xFFFF] = owMapFilter(ram, (uint8_t)(c | ram[0x01]));
}
// C2/6736: the mode-7 matrix of the zoom -- +22 the angle, +24 / +26 the scales; C2/67B3 divides cos x 8 and sin x 8 by them
// (16 by 8 bits through $4204-$4206; a scale of 0 gives FFFF): M7A = cos / sx, M7B = sin / sx, M7C = -(sin / sy), M7D =
// cos / sy, signs put back after.
static unsigned owDiv16x8(unsigned a, unsigned b) { return b ? (a & 0xFFFF) / b : 0xFFFF; }
static void owMapMatrix(uint8_t* ram, uint8_t* B) {
  obPutW(ram + 0x10, 0);
  int s = owSine(obW(B + 0x22)), c = owSine((int)obW(B + 0x22) + OW_QUARTER_TURN);
  if (s < 0) { s = -s; ram[0x10]++; }
  obPutW(ram + 0x0A, (uint16_t)((s << 3) & 0xFFFF));
  if (c < 0) { c = -c; ram[0x11]++; }
  obPutW(ram + 0x08, (uint16_t)((c << 3) & 0xFFFF));
  obPutW(ram + 0x0C, obW(B + 0x24)); obPutW(ram + 0x0E, obW(B + 0x26));
  unsigned sx = ram[0x0C], sy = ram[0x0E];
  unsigned m00 = owDiv16x8(obW(ram + 0x08), sx), m02 = owDiv16x8(obW(ram + 0x0A), sx);
  unsigned q3 = owDiv16x8(obW(ram + 0x0A), sy), m06 = owDiv16x8(obW(ram + 0x08), sy);
  unsigned m04 = (0x10000 - q3) & 0xFFFF;
  if (ram[0x10]) { m02 = (0x10000 - m02) & 0xFFFF; m04 = (0x10000 - m04) & 0xFFFF; }
  if (ram[0x11]) { m00 = (0x10000 - m00) & 0xFFFF; m06 = (0x10000 - m06) & 0xFFFF; }
  obPutW(ram + 0x00, (uint16_t)m00); obPutW(ram + 0x02, (uint16_t)m02); obPutW(ram + 0x04, (uint16_t)m04); obPutW(ram + 0x06, (uint16_t)m06);
  obPutW(ram + WR_M7A_SHADOW, (uint16_t)m00); obPutW(ram + 0x2E, (uint16_t)m02); obPutW(ram + 0x30, (uint16_t)m04); obPutW(ram + WR_M7D_SHADOW, (uint16_t)m06);
}
// The controller, class $666C (states C2:6675): centre the plane on the party, zoom out (C6:F560 / F5A0, 32 steps), wait for
// B (`$00F6 & 08`), zoom back in, `$027C = 7` and away.
static int obMapCtl(uint8_t* ram, uint8_t* B) {
  for (;;) switch (B[2]) {
  case 0: {                                                            // C2/667D
    B[2]++;
    unsigned x = (obW(ram + WR_PARTY_X) >> 4) + 0x10;
    obPutW(ram + 0x34, (uint16_t)x); obPutW(ram + 0x20, (uint16_t)((0x10000 - x) & 0xFFFF));
    obPutW(ram + 0x36, (uint16_t)((obW(ram + WR_PARTY_Y) >> 3) + 0x30)); obPutW(ram + 0x26, 0);
    obPutW(B + 0x22, 0); obPutW(B + 0x28, 0);
  }  /* FALLTHROUGH */
  case 1: {                                                            // C2/66AB: the zoom out
    unsigned k = obW(B + 0x28);
    obPutW(B + 0x24, (uint16_t)owRomW6(0xF560 + k)); obPutW(B + 0x26, (uint16_t)owRomW6(0xF5A0 + k));
    obPutW(B + 0x28, (uint16_t)(k + 2));
    if (obW(B + 0x28) >= 0x40) { obPutW(B + 0x28, 0x003E); B[2]++; CtWorldSpawnVm(ram, 0xC2, 0x6A0A); }
    owMapMatrix(ram, B);
    return 0;
  }
  case 2:                                                              // C2/66E9: B
    if (obW(ram + FR_PAD_DECODED_NEW) & 0x0008) { B[2]++; CtWorldSpawnVm(ram, 0xC2, 0x69FF); }
    return 0;
  case 3: {                                                            // C2/6704: the zoom back in
    unsigned k = obW(B + 0x28);
    obPutW(B + 0x24, (uint16_t)owRomW6(0xF560 + k)); obPutW(B + 0x26, (uint16_t)owRomW6(0xF5A0 + k));
    obPutW(B + 0x28, (uint16_t)(k - 2));
    owMapMatrix(ram, B);
    if (obW(B + 0x28) == 0) { ram[MR_WORLD_LOOP_STATE] = 0x07; return 1; }         // 6728: SEC
    return 0;
  }
  default: return 0;
  }
}
// The markers, classes $67FA (the party: $0283/$0285) and $683B (the Epoch, on its world only): C2/688A's map place (x / 8 +
// 20, y / 8 + 30, each with the LSRs' carry), their blink in bank C2 (6A18 / 6A20); gone when `$1B48` (the zoom back) is set.
// $68A3, the era's label: C2:68E4[world], y C0, pose 47.
static void owMapPlace(uint8_t* B) {
  unsigned x = obW(B + OWOBJ_XPOS), y = obW(B + OWOBJ_YPOS);
  obPutW(B + OWOBJ_XPOS, (uint16_t)((x >> 3) + 0x20 + ((x >> 2) & 1)));
  obPutW(B + OWOBJ_YPOS, (uint16_t)((y >> 3) + 0x30 + ((y >> 2) & 1)));
}
static int obMapMarker(uint8_t* ram, uint8_t* B, uint16_t cls) {
  if (B[2] == 0) {
    if (cls == 0x683B && (obW(ram + MR_FIELD_LOCATION) & 0x01FF) != obW(ram + WR_EPOCH_WORLD)) return 1;   // 684F BNE -> SEC
    B[2]++; B[OWOBJ_ATTR] = 0x30; obPutW(B + 0x10, 0);
    if (cls == 0x68A3) {
      obPutW(B + OWOBJ_XPOS, (uint16_t)owRomW(0x68E4 + 2 * ((obW(ram + MR_FIELD_LOCATION) & 0x01FF) - 0x01F0)));
      obPutW(B + OWOBJ_YPOS, 0x00C0);
      leadInstall(B, 0x47);
    } else {
      unsigned a = cls == 0x67FA ? WR_PARTY_X : WR_EPOCH_X;
      obPutW(B + OWOBJ_XPOS, obW(ram + a)); obPutW(B + OWOBJ_YPOS, obW(ram + a + 2));
      owMapPlace(B);
      obPutW(B + OWOBJ_ANIM, cls == 0x67FA ? 0x6A18 : 0x6A20); B[OWOBJ_ANIMBK] = 0xC2; B[OWOBJ_DWELL] = 0;
    }
  }
  if (ram[WR_WORLD_MAP_CLOSING]) return 1;
  obAnimTick(ram, B);
  return 0;
}
// The world's VRAM image, for the routines a script calls that DMA straight to VRAM (CtWorldSetVram, the host's).
static uint8_t* g_owVramImage;
void CtWorldSetVram(uint8_t* vram) { g_owVramImage = vram; }
// C2/68F4 -- the backdrop's blue ramp: 16 shades x 7 lines at $8B56, HDMA channel 1 on $2132.
static void owMapRamp(uint8_t* ram) {
  unsigned o = WR_HDMA_LINES1_A;                                       // the second loop runs on from 10 round to 10 again: 256
  for (int v = 0; v < 16; v++) for (int k = 0; k < 7; k++) ram[o++] = (uint8_t)(v | 0x80);   // values (the HDMA reads 224 lines)
  for (int i = 0; i < 256; i++) for (int k = 0; k < 7; k++) ram[o++] = (uint8_t)(((0x10 + i) & 0xFF) | 0x80);
  ram[0x00] = 0x10;
  ram[WR_HDMA_TABLE1] = 0xF0; ram[WR_HDMA_TABLE1 + 3] = 0xF0; ram[WR_HDMA_TABLE1 + 6] = 0;
  obPutW(ram + WR_HDMA1_PTR_A, WR_HDMA_LINES1_A); obPutW(ram + WR_HDMA1_PTR_B, WR_HDMA_LINES1_A + 0x70);
  CtWorldHdmaSet(1, 0x40, 0x32, WR_HDMA_TABLE1); ram[WR_HDMAEN_SHADOW] |= 0x02;
}
// C2/27DE -- the world's seven char packets (C6:FD00[world] -> [$ED], C6:FE20) into $7F:9000 + k x 1000.
static void owMapChars(uint8_t* ram) {
  unsigned h = owRomW6(0xFD00 + 2 * ((obW(ram + MR_FIELD_LOCATION) & 0x01FF) - 0x01F0));
  for (int k = 0; k < 7; k++) {
    uint8_t pk = g_owRom ? owRB((int)ROM_BANK_C6 + h + (unsigned)k) : 0x80;
    if (pk & 0x80) continue;
    unsigned t = 0xFE20 + 3u * pk;
    uint32_t src = (uint32_t)owRomW6(t) | ((uint32_t)(owRomW6(t + 2) & 0xFF) << 16);
    owLzTo(ram, src, 0x7F, (uint16_t)(B7_WORLD_UNPACK + 0x1000 * k));
  }
}
// C2/6400 -- one colour a tile: the pixel at column 3 of row 2, its four planes (+04 +05 +14 +15), for 0x380 tiles.
static void owMapColours(uint8_t* ram) {
  for (unsigned t = 0; t < 0x380; t++) {
    const uint8_t* T = ram + B7_IMAGE(B7_WORLD_UNPACK) + 32 * t;
    unsigned c = (((T[0x15] >> 4) & 1) << 3) | (((T[0x14] >> 4) & 1) << 2) | (((T[0x05] >> 4) & 1) << 1) | ((T[0x04] >> 4) & 1);
    ram[WR_MAP_TILE_COLOUR + t] = (uint8_t)c;
  }
}
// C2/65B2 -- the mode-7 map: tiles 1..C0, 12 a row, 16 rows, at column 2, row 6 of the 32 x 32 corner (low bytes).
static void owMapPlane(uint8_t* ram, uint8_t* vram) {
  memset(ram + WR_VRAM_STAGING, 0, 0x400);
  for (unsigned r = 0; r < 16; r++) for (unsigned c = 0; c < 12; c++) ram[WR_VRAM_STAGING + (6 + r) * 0x20 + 2 + c] = (uint8_t)(1 + r * 12 + c);
  if (vram) for (unsigned r = 0; r < 32; r++) for (unsigned c = 0; c < 32; c++) vram[2 * (r * 0x80 + c)] = ram[WR_VRAM_STAGING + r * 0x20 + c];
  ram[0x00] = 0; obPutW(ram + 0x0A, (uint16_t)(WR_VRAM_STAGING + 32 * 0x20)); obPutW(ram + 0x0C, 0x1000);
}
// The same blocks called by a world's script (op 34): world 0 after the first defeat by Lavos. 0: not one of them.
// disasm/notes/lavos_defeat_map.md.
int CtWorldMapNative(uint8_t* ram, uint16_t addr) {
  switch (addr) {
    case 0x26A8: if (g_owVramImage) memset(g_owVramImage, 0, 0x10000); return 1;
    case 0x68F4: owMapRamp(ram); return 1;
    case 0x27DE: owMapChars(ram); return 1;
    case 0x6400: owMapColours(ram); return 1;
    case 0x65B2: owMapPlane(ram, g_owVramImage); return 1;
    default: return 0;
  }
}
// C6/E7FA -- C2/645C's picture of the world without its colour filter (C6/E8C7), built whole at $7F:9000 (0x3000 bytes)
// and sent to the chars' high bytes from VRAM $0040. The caller stages the four pointers at $10 / $13 / $16 / $19.
void CtWorldMapCellsWhole(uint8_t* ram) {
  uint8_t* out = ram + 0x10000;
  memset(out + B7_WORLD_UNPACK, 0, 0x3000);
  unsigned at = B7_WORLD_UNPACK;
  for (unsigned r = 0; r < 0x40; r++) {
    for (unsigned c = 0; c < 0x60; c++) {
      for (int layer = 0; layer < 2; layer++) {                        // ($10) with $16, then ($13) with $19 over it
        unsigned e = (ram[(obW(ram + (layer ? 0x13 : 0x10)) + c) & 0xFFFF] * 8 + obW(ram + (layer ? 0x19 : 0x16))) & 0xFFFF;
        for (int half = 0; half < 2; half++) {                         // C6/E8C7: the tile words at +2 and +6
          unsigned w = e + 2 + 4 * half;
          uint8_t px = ram[WR_MAP_TILE_COLOUR + (obW(ram + (w & 0xFFFF)) & 0x03FF)];
          if (px) out[(at + 8 * half) & 0xFFFF] = (uint8_t)(px | ((ram[(w + 1) & 0xFFFF] & 0x1C) << 2));
        }
      }
      at += ((c + 1) & 7) ? 1 : 0x39;
    }
    obPutW(ram + 0x10, (uint16_t)(obW(ram + 0x10) + 0x60)); obPutW(ram + 0x13, (uint16_t)(obW(ram + 0x13) + 0x60));
    at -= 0x2F0;
    if (((r + 1) & 3) == 0) at += 0x2C0;
  }
  obPutW(ram + 0x05, (uint16_t)at); ram[0x07] = 0x7F; obPutW(ram + 0x08, 0x40); obPutW(ram + 0x0A, 0x60);
  if (g_owVramImage) { const uint8_t* px = out + B7_WORLD_UNPACK; for (unsigned i = 0; i < 0x3000; i++) g_owVramImage[2 * (0x0040 + i) + 1] = px[i]; }
}
// C6/E9F5, a call a frame -- the plane in perspective: a matrix for every second line into the buffer of `$1BF5` bit 0. The
// object holds +$22 the angle, +$24 the zoom, +$26 / +$28 the distance across and down at the middle line, +$1A the tilt
// (its step a line pair from C6:EB23), +$2A / +$2C the point looked at and +$30 how far below it the centre stands.
void CtWorldMapTurn(uint8_t* ram) {
  uint8_t* B = ram + obW(ram + 0x4E);
  int co = owSine((int)obW(B + 0x22) + OW_QUARTER_TURN), si = owSine((int)obW(B + 0x22));   // C2/225A, C2/225E
  const int coNeg = co < 0, siNeg = si < 0;
  const unsigned zoom = B[0x24], zc = zoom * (unsigned)(coNeg ? -co : co), zs = zoom * (unsigned)(siNeg ? -si : si);
  obPutW(ram + 0x08, (uint16_t)zc); obPutW(ram + 0x0A, (uint16_t)zs);
  ram[WR_LINE_BUFFER_FLIP]++;
  const unsigned off = (ram[WR_LINE_BUFFER_FLIP] & 1) ? 0 : 0x02A0;    // EA58-EAD2
  for (unsigned k = 0; k < 4; k++) {
    obPutW(ram + WR_HDMA_TABLE2_PTRS + 4 * k, (uint16_t)(WR_HDMA_LINES2_A + 0x620 * k + off));
    obPutW(ram + WR_HDMA_TABLE2_PTRS + 2 + 4 * k, (uint16_t)(WR_HDMA_LINES2_A + 0xE0 + 0x620 * k + off));
  }
  const unsigned step = g_owRom ? owRB(ROM_MAP_TILT_STEPS + obW(B + 0x1A)) : 0;
  unsigned across = (B[0x26] << 8) - step * 0x38, down = (B[0x28] << 8) - step * 0x38;   // $0C, $0E: 8.8
  unsigned m[4];
  for (unsigned i = 0; i <= 0x70; i++) {
    const int middle = i == 0x70;                                      // EB82: once more at the middle, for the centre
    const unsigned dx = middle ? B[0x26] : (across >> 8) & 0xFF, dy = middle ? B[0x28] : (down >> 8) & 0xFF;   // C6/EDE1
    m[0] = owDiv16x8(zc, dx); m[1] = owDiv16x8(zs, dx); m[2] = (0x10000 - owDiv16x8(zs, dy)) & 0xFFFF; m[3] = owDiv16x8(zc, dy);
    if (coNeg) { m[0] = (0x10000 - m[0]) & 0xFFFF; m[3] = (0x10000 - m[3]) & 0xFFFF; }
    if (siNeg) { m[1] = (0x10000 - m[1]) & 0xFFFF; m[2] = (0x10000 - m[2]) & 0xFFFF; }
    if (middle) break;
    for (unsigned k = 0; k < 4; k++) {
      unsigned at = WR_HDMA_LINES2_A + 0x620 * k + off + 4 * i;
      obPutW(ram + at, (uint16_t)m[k]); obPutW(ram + at + 2, (uint16_t)m[k]);
    }
    across += step; down += step;
  }
  int shift[2];                                                        // ED4E-EDBC: M7B and M7D times +$30, over 256, rounded
  for (int k = 0; k < 2; k++) {
    const unsigned v = m[k ? 3 : 1], neg = v & 0x8000, a = neg ? 0x10000 - v : v, p = a * B[0x30];
    const int r = (int)((p >> 8) + ((p >> 7) & 1));
    shift[k] = neg ? -r : r;
  }
  obPutW(ram + 0x34, (uint16_t)(obW(B + 0x2A) + shift[0])); obPutW(ram + 0x36, (uint16_t)(obW(B + 0x2C) + shift[1]));
  obPutW(ram + 0x20, (uint16_t)(obW(ram + 0x34) - 0x80)); obPutW(ram + 0x26, (uint16_t)(obW(ram + 0x36) - 0xE0));
}
// C6/E90F -- its installer: HDMA channels 2-5 on M7A-M7D (DMAP 42, tables $8A42 / $8A4F / $8A5C / $8A69), the object's first
// values, then C6/E9F5 itself.
void CtWorldMapTurnInit(uint8_t* ram) {
  for (int k = 0; k < 4; k++) {
    uint8_t* t = ram + WR_HDMA_TABLE2 + 13 * k;
    t[0] = t[3] = 0xF0; t[6] = 0x00;
    CtWorldHdmaSet(2 + k, 0x42, (uint8_t)(0x1B + k), (uint16_t)(WR_HDMA_TABLE2 + 13 * k));
  }
  ram[WR_HDMAEN_SHADOW] |= 0x3C;
  uint8_t* B = ram + obW(ram + 0x4E);
  obPutW(B + 0x22, 0); obPutW(B + 0x24, 0x80); obPutW(B + 0x26, 0xA0); obPutW(B + 0x28, 0x60);
  obPutW(B + 0x2A, 0x40); obPutW(B + 0x2C, 0x70); obPutW(B + 0x2E, 0); obPutW(B + 0x30, 0x70); obPutW(B + 0x1A, 0);
  CtWorldMapTurn(ram);
}
// C2/631F's NMI-off half (the world stashed by C2/258D before it): BGMODE 7, OBSEL 63, CGWSEL 00 / CGADSUB 20, the VRAM
// clear (C2/26A8), C2/6965 the era's label (vwf.c), C2/68F4 the backdrop's blue ramp, C2/63DF the map, the markers'
// tiles and the controller's script C2:69F8. disasm/notes/ow_world_map.md.
void CtWorldMapEnter(uint8_t* ram, uint8_t* vram) {
  ram[WR_BGMODE_SHADOW] = 0x07; ram[WR_CGWSEL_SHADOW] = 0x00; ram[WR_CGADSUB_SHADOW] = 0x20;   // 631F; `$2101 = 63` is the host's OBSEL
  if (vram) memset(vram, 0, 0x10000);                                  // C2/26A8
  ram[0x5E] = 0; ram[0x5F] = 0; obPutW(ram + 0xE0, WR_VRAM_STAGING); ram[0xE2] = 0x7E; memset(ram + 0x60, 0, 0x80);   // C2/03EF
  obPutW(ram + 0x4E, OWOBJ_BASE);                                      // C2/0471
  for (int b = OWOBJ_BASE; b < OWOBJ_END; b += OWOBJ_STRIDE) obPutW(ram + b, 0);
  // C2/6965: the label's parameters and its (empty) buffer to VRAM $6200
  memset(ram + WR_TEXT_STRIP, 0, 0x400);                               // C2/5798: `STA $8621` + MVN 03FE -> $8621-$8A20
  unsigned w = (obW(ram + MR_FIELD_LOCATION) & 0x01FF) - 0x01F0;
  uint8_t id = (uint8_t)owRomW(0x69F0 + w);
  if (id == 0x6C && ram[WR_STORYLINE] < 0x36) id = 0x6F;
  else if (id == 0x6B && !(ram[WR_STORY_FLAGS + 6] & 0x01)) id = 0x6F;
  ram[BR_MSG_ID] = id; obPutW(ram + BR_MSG_TABLE_PTR, 0xF400); ram[BR_MSG_TABLE_PTR + 2] = 0xC6; ram[MR_VWF_MODE] = 0x02;
  obPutW(ram + BR_MSG_DEST_PTR, WR_TEXT_STRIP); ram[BR_MSG_DEST_PTR + 2] = 0x7E;
  if (g_owRom) {
    CtVwfBegin(ram, g_owRom, g_owRomLen);                              // JSL C2/57DF
    ram[BR_MSG_CHAR_QUOTA] = 0x0C; CtVwfRun(ram, g_owRom, g_owRomLen);            // twelve glyphs, JSL C2/5823 (13 would be "65000000 B.C.")
  }
  if (vram) memcpy(vram + 2 * 0x6200, ram + WR_TEXT_STRIP, 0x400);
  owMapRamp(ram);
  owMapChars(ram);                                                     // C2/63DF
  owMapColours(ram);
  // C2/645C: the cells, four rows at a time into the staging $7E:F000, sent as 12 chars to the high bytes from VRAM $0040
  { obPutW(ram + 0x10, WR_BG2_BLOCK_GRID); obPutW(ram + 0x13, WR_BG1_BLOCK_GRID); obPutW(ram + 0x16, WR_BG2_BLOCK_DEFS); obPutW(ram + 0x19, WR_BG1_BLOCK_DEFS);
    unsigned stg = obW(ram + 0xE0), vw = 0x0040;
    obPutW(ram + 0x05, (uint16_t)stg); memset(ram + stg, 0, 0x400);    // (C = 03FE: B left at 03 by C2/6400's CMP #0380)
    for (unsigned r = 0; r < 0x40; r++) {
      for (unsigned c = 0; c < 0x60; c++) {
        obPutW(ram + 0x0E, (uint16_t)(ram[(obW(ram + 0x10) + c) & 0xFFFF] * 8 + obW(ram + 0x16)));
        owMapCell(ram);
        if (obW(ram + MR_FIELD_LOCATION) != 0x01F5) {
          obPutW(ram + 0x0E, (uint16_t)(ram[(obW(ram + 0x13) + c) & 0xFFFF] * 8 + obW(ram + 0x19)));
          owMapCell(ram);
        }
        obPutW(ram + 0x05, (uint16_t)(obW(ram + 0x05) + (((c + 1) & 7) ? 1 : 0x39)));
      }
      obPutW(ram + 0x10, (uint16_t)(obW(ram + 0x10) + 0x60)); obPutW(ram + 0x13, (uint16_t)(obW(ram + 0x13) + 0x60));
      obPutW(ram + 0x05, (uint16_t)(obW(ram + 0x05) - 0x2F0));
      if (((r + 1) & 3) == 0) {
        if (vram) for (unsigned i = 0; i < 0x300; i++) vram[2 * ((vw + i) & 0x7FFF) + 1] = ram[(stg + i) & 0xFFFF];
        memset(ram + stg, 0, 0x300); obPutW(ram + 0x05, (uint16_t)stg); vw += 0x300;
      }
    }
    obPutW(ram + 0x08, 0x40); obPutW(ram + 0x0A, 0x60); obPutW(ram + 0x0C, (uint16_t)vw); }
  owMapPlane(ram, vram);
  // the markers' tiles, CGRAM 0, the markers' palette
  if (vram && g_owRom) { CtRomCopy(vram + 2 * 0x6000, g_owRom, g_owRomLen, ROM_MAP_MARKER_TILES, 0x20); CtRomCopy(vram + 2 * 0x6020, g_owRom, g_owRomLen, 0x06F520, 0x20); }
  obPutW(ram + WR_CGRAM_SHADOW, 0);
  if (g_owRom) CtRomCopy(ram + WR_CGRAM_SHADOW + 0x100, g_owRom, g_owRomLen, ROM_MAP_MARKER_COLOURS, 0x21);
  uint8_t* P = ram + OWOBJ_BASE;
  obAllocNative(ram, P, 0x666C);
  CtWorldSpawnVm(ram, 0xC2, 0x69F8);
  ram[0x4C] |= 0x03;
}

// ---- The time gauge ($027C = 8: C2/261D -> C2/6A34) ----
// A screen of the overworld's own engine, its objects in the same pass: the controller $6AC8, the swirl $6F85, seven
// era markers $7143. The controller's `+22` is the era (0..6) over the table C2:6C97 -- or C2:6CA5 once the storyline
// ($1BA6) reaches CC. disasm/notes/ow_time_gauge.md.
static unsigned owEraWorld(const uint8_t* ram, int i) {                // C2/745A
  return owRomW((ram[WR_STORYLINE] >= 0xCC ? 0x6CA5 : 0x6C97) + 2 * (unsigned)(i & 0xFF));
}
static int owEraNow(const uint8_t* ram) {                              // C2/747A: the current world's era, else 6
  unsigned cur = obW(ram + MR_FIELD_LOCATION) & 0x01FF;
  for (int k = 0; k < 7; k++) if (owEraWorld(ram, k) == cur) return k;
  return 6;
}
// C2/6F33 -- `$19..$1B` = `$0E` (16 bits) x `$07` (8 bits), both signed, through $4202/$4203 twice (the low byte, then the
// high byte shifted in): 24 bits, negated when the signs differ. Leaves `$07` and `$0E` as their magnitudes.
static void owMul6F33(uint8_t* ram) {
  int neg = ((ram[0x0F] ^ ram[0x07]) & 0x80) != 0;                     // 6F35 LDA $0F / EOR $07 / PHP
  if (ram[0x07] & 0x80) ram[0x07] = (uint8_t)(0x100 - ram[0x07]);      // 6F3C EOR #FF / INC A
  unsigned e = obW(ram + 0x0E);
  if (e & 0x8000) { e = (0x10000 - e) & 0xFFFF; obPutW(ram + 0x0E, (uint16_t)e); }
  unsigned f = ram[0x07];
  unsigned p1 = f * (e & 0xFF), p2 = f * (e >> 8);                     // 6F53-6F69
  unsigned r = p1 + (p2 << 8);                                         // $19 = p1, $1A/$1B += p2
  if (neg) r = (0x1000000 - r) & 0xFFFFFF;                             // 6F73-6F80: 0 - $19/$1A, 0 - $1B with the borrow
  ram[0x19] = (uint8_t)r; ram[0x1A] = (uint8_t)(r >> 8); ram[0x1B] = (uint8_t)(r >> 16);
}
// C2/6CC1 -- the needle: the triangle C2:6F2D turned by the angle +18 about (84, 70), rasterized into window 1's edges
// for each line (HDMA channel 1, DMAP 41 to WH0 / WH1). The two line buffers $8B56 / $8DF6 swap every call (`$1BF5` bit
// 0); `$1BB8..$1BBD` the turned vertices, `$1BC4..` the edges (active, slope, x 8.8, top, bottom, lines left).
static void owGaugeNeedle(uint8_t* ram, uint8_t* B) {
  unsigned buf;
  if (!(ram[WR_LINE_BUFFER_FLIP] & 1)) { ram[WR_LINE_BUFFER_FLIP] |= 1; obPutW(ram + WR_HDMA1_PTR_A, WR_HDMA_LINES1_B); obPutW(ram + WR_HDMA1_PTR_B, WR_HDMA_LINES1_B + 0xE0); buf = WR_HDMA_LINES1_B; }
  else { ram[WR_LINE_BUFFER_FLIP] &= (uint8_t)~1; obPutW(ram + WR_HDMA1_PTR_A, WR_HDMA_LINES1_A); obPutW(ram + WR_HDMA1_PTR_B, WR_HDMA_LINES1_A + 0xE0); buf = WR_HDMA_LINES1_A; }
  obPutW(ram + 0x16, (uint16_t)buf);
  ram[0x00] = 0x84; ram[0x01] = 0x70;
  unsigned ang = obW(B + 0x18);
  obPutW(ram + 0x08, (uint16_t)owSine((int)ang + OW_QUARTER_TURN));             // 6D10 JSL C2/225A
  obPutW(ram + 0x0A, (uint16_t)owSine((int)ang));                     // 6D17 JSL C2/225E
  ram[buf] = 0x01; ram[buf + 1] = 0x00; ram[buf + 2] = 0x00;           // 6D1E-6D25: line 0 empty (WH0 01 > WH1 00)
  for (unsigned i = 0; i < 0x9E; i++) ram[buf + 0x92 + i] = ram[buf + 0x90 + i];   // 6D27 MVN: line 72's pair onward
  obPutW(ram + 0x0C, 0);
  unsigned wp = WR_GAUGE_VERTEX;                                       // 6D3A $2181 = 1BB8 (bank 00)
  for (int v = 0; v < 3; v++) {                                        // 6D47 LDA #03 / STA $06
    unsigned c = obW(ram + 0x0C);
    ram[0x02] = (uint8_t)owRomW(0x6F2D + c); ram[0x03] = (uint8_t)owRomW(0x6F2D + c + 1);
    obPutW(ram + 0x0C, (uint16_t)(c + 2));
    obPutW(ram + 0x0E, obW(ram + 0x08)); ram[0x07] = ram[0x02]; owMul6F33(ram);   // cos x vx
    obPutW(ram + 0x04, obW(ram + 0x19));
    obPutW(ram + 0x0E, obW(ram + 0x0A)); ram[0x07] = ram[0x03]; owMul6F33(ram);   // sin x vy
    unsigned s = obW(ram + 0x19) + obW(ram + 0x04);                    // 6D79 CLC / ADC $04 / XBA / ADC $00
    ram[wp++] = (uint8_t)(((s >> 8) & 0xFF) + ram[0x00] + ((s >> 16) & 1));
    obPutW(ram + 0x0E, obW(ram + 0x0A)); ram[0x07] = ram[0x02]; owMul6F33(ram);   // sin x vx
    obPutW(ram + 0x04, obW(ram + 0x19));
    obPutW(ram + 0x0E, obW(ram + 0x08)); ram[0x07] = ram[0x03]; owMul6F33(ram);   // cos x vy
    unsigned a = obW(ram + 0x19), b = obW(ram + 0x04);                 // 6DA2 SEC / SBC $04 / XBA / ADC $01
    unsigned d = (a - b) & 0xFFFF;
    ram[wp++] = (uint8_t)(((d >> 8) & 0xFF) + ram[0x01] + (a >= b ? 1 : 0));
    ram[0x06] = (uint8_t)(2 - v);
  }
  // 6DB3: the three edges, each top (smaller y) to bottom.
  ram[0x00] = 3; obPutW(ram + 0x19, 0); obPutW(ram + 0x10, 0); obPutW(ram + 0x13, 0);
  for (;;) {
    unsigned x10 = obW(ram + 0x10);
    ram[0x08] = ram[WR_GAUGE_VERTEX + x10]; ram[0x0A] = ram[WR_GAUGE_VERTEX + 1 + x10];
    if (ram[0x00] == 1) { ram[0x0C] = ram[WR_GAUGE_VERTEX]; ram[0x0E] = ram[WR_GAUGE_VERTEX + 1]; }
    else                { ram[0x0C] = ram[WR_GAUGE_VERTEX + 2 + x10]; ram[0x0E] = ram[WR_GAUGE_VERTEX + 3 + x10]; }
    uint8_t ynext = ram[0x0E];
    if (ynext != ram[0x0A]) {                                          // 6DE8 CMP $0A / BNE
      if (ynext < ram[0x0A]) {                                         // 6DEF BCS: swap the ends
        uint8_t t = ram[0x0A]; ram[0x0E] = t; ram[0x0F] = ram[0x0B]; ram[0x0A] = ynext;   // 6DF1 LDY $0A / STY $0E (16)
        t = ram[0x08]; ram[0x08] = ram[0x0C]; ram[0x09] = ram[0x0D]; ram[0x0C] = t;        // 6DF9 LDY $0C / STY $08 (16)
      }
      ram[0x0E]--;                                                     // 6DFF DEC $0E
      ram[0x04] = (uint8_t)(ram[0x0E] - ram[0x0A]);
      uint8_t dx = (uint8_t)(ram[0x0C] - ram[0x08]); int neg = (dx & 0x80) != 0;
      ram[0x02] = neg ? (uint8_t)(0x100 - dx) : dx;
      unsigned q = ram[0x04] ? ((unsigned)ram[0x02] << 8) / ram[0x04] : 0xFFFF;   // 6E17 $4204-$4206
      unsigned x = obW(ram + 0x13);
      ram[WR_GAUGE_EDGE_ACTIVE + x] = 0;
      ram[WR_GAUGE_EDGE_X + 1 + x] = ram[0x08]; ram[WR_GAUGE_EDGE_X + x] = 0;
      ram[WR_GAUGE_EDGE_TOP + 1 + x] = ram[0x0A]; ram[WR_GAUGE_EDGE_TOP + x] = 0;
      ram[WR_GAUGE_EDGE_LINES + x] = (uint8_t)(ram[0x0E] - ram[0x0A]); ram[WR_GAUGE_EDGE_LINES + 1 + x] = 0;
      ram[WR_GAUGE_EDGE_BOTTOM + 1 + x] = ram[0x0E]; ram[WR_GAUGE_EDGE_BOTTOM + x] = 0;
      obPutW(ram + WR_GAUGE_EDGE_SLOPE + x, (uint16_t)(neg ? (0x10000 - q) & 0xFFFF : q & 0xFFFF));
      obPutW(ram + 0x19, (uint16_t)(obW(ram + 0x19) + 1));
      obPutW(ram + 0x13, (uint16_t)(x + 2));
    }
    obPutW(ram + 0x10, (uint16_t)(x10 + 2));                           // 6E67
    if (--ram[0x00] == 0) break;
  }
  unsigned n = obW(ram + 0x19) & 0xFF;
  if (!n) return;
  uint8_t ymin = ram[WR_GAUGE_EDGE_TOP + 1], ymax = ram[WR_GAUGE_EDGE_BOTTOM + 1];                      // 6E76-6EA6: the lines the edges cover
  for (unsigned k = 1; k < n; k++) {
    if (ram[WR_GAUGE_EDGE_TOP + 1 + 2 * k] < ymin) ymin = ram[WR_GAUGE_EDGE_TOP + 1 + 2 * k];
    if (ram[WR_GAUGE_EDGE_BOTTOM + 1 + 2 * k] >= ymax) ymax = ram[WR_GAUGE_EDGE_BOTTOM + 1 + 2 * k];
  }
  ram[0x08] = ymin; ram[0x0A] = ymax; ram[0x13] = (uint8_t)(ymax - ymin);
  unsigned out = buf + (unsigned)ymin * 2;                             // 6EAF $2181 = $16 + $08 * 2 (bank $18 = 7E)
  for (;;) {                                                           // 6EC3, a line
    for (unsigned k = 0; k < n; k++) if (ram[WR_GAUGE_EDGE_TOP + 1 + 2 * k] == ram[0x08]) ram[WR_GAUGE_EDGE_ACTIVE + 2 * k]++;
    unsigned y = 0;
    for (unsigned k = 0; k < n; k++) {
      unsigned x = 2 * k;
      if (!ram[WR_GAUGE_EDGE_ACTIVE + x]) continue;
      obPutW(ram + y, obW(ram + WR_GAUGE_EDGE_X + x));                 // 6EE8 STA $0000,Y
      obPutW(ram + WR_GAUGE_EDGE_X + x, (uint16_t)(obW(ram + WR_GAUGE_EDGE_X + x) + obW(ram + WR_GAUGE_EDGE_SLOPE + x)));
      y += 2;
      if ((uint8_t)(--ram[WR_GAUGE_EDGE_LINES + x]) & 0x80) ram[WR_GAUGE_EDGE_ACTIVE + x] = 0;   // 6EF9 DEC / BPL / STZ
    }
    uint8_t l = ram[0x01], r = ram[0x03];
    if (l >= r) { ram[out & 0xFFFF] = r; ram[(out + 1) & 0xFFFF] = l; }
    else        { ram[out & 0xFFFF] = l; ram[(out + 1) & 0xFFFF] = r; }
    out += 2;
    ram[0x08]++;
    if (--ram[0x13] == 0) break;
  }
}
static int g_owGaugeSound = 0;                                         // the controller's error post (see obGaugeCtl)
// The controller, class $6AC8 (states C2:6AD1). Returns 0 (CLC), or 2 when it posted to the sound driver inline.
static int obGaugeCtl(uint8_t* ram, uint8_t* B) {
  int turn = 0;
  if (B[2] == 0) {                                                     // C2/6AD7
    B[2]++;
    B[0x22] = (uint8_t)owEraNow(ram);                                  // 6ADC JSR C2/747A
    ram[WR_HDMA_TABLE1] = 0xF0; ram[WR_HDMA_TABLE1 + 3] = 0xF0; ram[WR_HDMA_TABLE1 + 6] = 0x00;
    ram[0x18] = 0x7E;
    CtWorldHdmaSet(1, 0x41, 0x26, WR_HDMA_TABLE1);                     // 6AF7 $4310 = 2641: WH0 / WH1 from $8A35
    ram[WR_HDMAEN_SHADOW] |= 0x02;
    ram[0x00] = 0x84; ram[0x01] = 0x70;
    ram[WR_HDMA_LINES1_A] = 0x01; ram[WR_HDMA_LINES1_A + 1] = 0x00; ram[WR_HDMA_LINES1_A + 2] = 0x00;        // 6B1A: `01 00` ...
    for (unsigned i = 0; i < 0x1BE; i++) ram[WR_HDMA_LINES1_A + 2 + i] = ram[WR_HDMA_LINES1_A + i];   // 6B26 MVN 8B56 -> 8B58
    memmove(ram + WR_HDMA_LINES1_B, ram + WR_HDMA_LINES1_A, 0x1C0);    // 6B32 MVN 8B56 -> 8DF6
    unsigned a = owRomW(0x6CB3 + 2 * (unsigned)B[0x22]);               // 6B49 LDA $C26CB3,X
    obPutW(B + 0x18, (uint16_t)a); obPutW(B + 0x14, (uint16_t)a);
    ram[WR_GAUGE_ERA] = B[0x22];
    owGaugeNeedle(ram, B);                                             // 6B5B JSR C2/6CC1, on into 6B5E
  }
  if (B[2] == 1) {                                                     // C2/6B5E: the pad
    unsigned pad = obW(ram + BR_JOYPAD_HELD_WORD);
    int dir = 0;
    if (pad & 0x0010) dir = -1; else if (pad & 0x0020) dir = 1;
    else if (pad & 0x0100) dir = -1; else if (pad & 0x0200) dir = 1;
    else if (pad & 0x0800) dir = -1; else if (pad & 0x0400) dir = 1;
    else if (pad & 0x0080) {                                           // C2/6BBD: A
      unsigned w = owEraWorld(ram, B[0x22]);
      if (w != (obW(ram + MR_FIELD_LOCATION) & 0x01FF)) { obPutW(ram + WR_TRIP_LOCATION, (uint16_t)w); ram[MR_WORLD_LOOP_STATE] = 0x07; return 0; }
      ram[BR_SOUND_CMD] = 0x18; ram[BR_SOUND_CMD + 1] = 0x01; ram[BR_SOUND_CMD + 2] = 0x80;      // 6BD8: the era you are in -- the buzz
      g_owGaugeSound = 1;
      return 2;
    } else if (pad & 0x0008) { obPutW(ram + WR_TRIP_LOCATION, 0xFFFF); ram[MR_WORLD_LOOP_STATE] = 0x07; return 0; }   // C2/6BEF
    if (!dir) return 0;
    if (dir < 0) { B[0x22]--; if (B[0x22] & 0x80) B[0x22] = 0; obPutW(B + 0x20, 0xFFFC); }   // 6B8E
    else { B[0x22]++; if (B[0x22] >= 7) B[0x22] = 6; obPutW(B + 0x20, 0x0004); }            // 6BA2
    obPutW(B + 0x14, (uint16_t)owRomW(0x6CB3 + 2 * (unsigned)B[0x22]));   // 6BFE
    B[2]++;
    turn = 1;
  }
  if (B[2] == 2) {                                                     // C2/6C14: the turn
    (void)turn;
    if (obW(B + 0x18) != obW(B + 0x14)) {                              // 6C86
      obPutW(B + 0x18, (uint16_t)(obW(B + 0x18) + obW(B + 0x20)));
      owGaugeNeedle(ram, B);
      return 0;
    }
    if (owEraWorld(ram, B[0x22]) != (obW(ram + MR_FIELD_LOCATION) & 0x01FF)) {   // 6C77: arrived
      ram[WR_GAUGE_ERA] = B[0x22]; B[2] = 1;
      return 0;
    }
    if (!(obW(B + 0x20) & 0x8000)) {                                   // the era you are in: on past it, bouncing
      B[0x22]++;
      if (B[0x22] >= 7) { B[0x22] = (uint8_t)(B[0x22] - 2); obPutW(B + 0x20, (uint16_t)(0x10000 - obW(B + 0x20))); }
    } else {
      B[0x22]--;
      if (B[0x22] & 0x80) { B[0x22] = (uint8_t)(B[0x22] + 2); obPutW(B + 0x20, (uint16_t)(0x10000 - obW(B + 0x20))); }
    }
    obPutW(B + 0x14, (uint16_t)owRomW(0x6CB3 + 2 * (unsigned)B[0x22]));
  }
  return 0;
}
// The swirl, class $6F85: the mode-7 matrix a line at a time -- HDMA channels 2 / 5 (M7A / M7D) from $8A42 and 3 / 4 (M7B /
// M7C) from $8A4F, `F0 p1 F0 p2 00` each; A = D = cos(t), B = C = sin(t + 80), t stepping 4 a line, the 224-line buffers
// double ($9176 / $9416 and $9796 / $9A36, `$1BF5` bit 1) and shifted a line a frame with the newest at the bottom.
static int obGaugeSwirl(uint8_t* ram, uint8_t* B) {
  if (B[2] == 0) {                                                     // C2/6F92
    B[2]++;
    obPutW(B + 0x18, 0);
    ram[WR_HDMA_TABLE2] = ram[WR_HDMA_TABLE3] = ram[WR_HDMA_TABLE2 + 3] = ram[WR_HDMA_TABLE3 + 3] = 0xF0;
    ram[WR_HDMA_TABLE2 + 6] = ram[WR_HDMA_TABLE3 + 6] = 0x00;
    CtWorldHdmaSet(2, 0x42, 0x1B, 0x8A42); CtWorldHdmaSet(5, 0x42, 0x1E, 0x8A42);
    CtWorldHdmaSet(3, 0x42, 0x1C, 0x8A4F); CtWorldHdmaSet(4, 0x42, 0x1D, 0x8A4F);
    ram[WR_HDMAEN_SHADOW] |= 0x3C;
    ram[WR_LINE_BUFFER_FLIP] &= (uint8_t)~0x02;
    obPutW(ram + WR_HDMA_TABLE2_PTRS, WR_HDMA_LINES2_A); obPutW(ram + WR_HDMA_TABLE2_PTRS + 2, WR_HDMA_LINES2_A + 0xE0);
    obPutW(ram + 0x10, WR_HDMA_LINES2_A);
    ram[WR_LINE_BUFFER_FLIP] &= (uint8_t)~0x04;
    obPutW(ram + WR_HDMA_TABLE3_PTRS, WR_HDMA_LINES3_A); obPutW(ram + WR_HDMA_TABLE3_PTRS + 2, WR_HDMA_LINES3_A + 0xE0);
    obPutW(ram + 0x13, WR_HDMA_LINES3_A);
    unsigned t = obW(B + 0x18);
    obPutW(ram + 0x08, (uint16_t)t);
    for (unsigned i = 0; i < 0xE0; i++) {
      obPutW(ram + WR_HDMA_LINES2_A + 2 * i, (uint16_t)owSine((int)t + OW_QUARTER_TURN));
      obPutW(ram + WR_HDMA_LINES3_A + 2 * i, (uint16_t)owSine((int)t + OW_QUARTER_TURN / 2));
      t = (t + 4) & 0xFFFF;
    }
    obPutW(ram + 0x10, WR_HDMA_LINES2_A + 2 * 0xE0); obPutW(ram + 0x13, WR_HDMA_LINES3_A + 2 * 0xE0);
    obPutW(ram + 0x08, (uint16_t)t); obPutW(ram + 0x00, 0);
    obPutW(B + 0x18, (uint16_t)t);
    return 0;
  }
  unsigned ad, bc;                                                     // C2/7087
  if (!(ram[WR_LINE_BUFFER_FLIP] & 0x02)) {
    ram[WR_LINE_BUFFER_FLIP] |= 0x02;
    obPutW(ram + WR_HDMA_TABLE2_PTRS, WR_HDMA_LINES2_A + 0x2A0); obPutW(ram + WR_HDMA_TABLE2_PTRS + 2, WR_HDMA_LINES2_A + 0x380); obPutW(ram + WR_HDMA_TABLE3_PTRS, WR_HDMA_LINES3_A + 0x2A0); obPutW(ram + WR_HDMA_TABLE3_PTRS + 2, WR_HDMA_LINES3_A + 0x380);
    memmove(ram + WR_HDMA_LINES2_A + 0x2A0, ram + WR_HDMA_LINES2_A + 2, 0x1BF); memmove(ram + WR_HDMA_LINES3_A + 0x2A0, ram + WR_HDMA_LINES3_A + 2, 0x1BF);
    ad = WR_HDMA_LINES2_A + 0x2A0; bc = WR_HDMA_LINES3_A + 0x2A0;
  } else {
    ram[WR_LINE_BUFFER_FLIP] &= (uint8_t)~0x02;
    obPutW(ram + WR_HDMA_TABLE2_PTRS, WR_HDMA_LINES2_A); obPutW(ram + WR_HDMA_TABLE2_PTRS + 2, WR_HDMA_LINES2_A + 0xE0); obPutW(ram + WR_HDMA_TABLE3_PTRS, WR_HDMA_LINES3_A); obPutW(ram + WR_HDMA_TABLE3_PTRS + 2, WR_HDMA_LINES3_A + 0xE0);
    memmove(ram + WR_HDMA_LINES2_A, ram + WR_HDMA_LINES2_A + 0x2A2, 0x1BF); memmove(ram + WR_HDMA_LINES3_A, ram + WR_HDMA_LINES3_A + 0x2A2, 0x1BF);
    ad = WR_HDMA_LINES2_A; bc = WR_HDMA_LINES3_A;
  }
  obPutW(ram + 0x10, (uint16_t)ad); obPutW(ram + 0x13, (uint16_t)bc);
  unsigned t = obW(B + 0x18);
  obPutW(ram + ad + 2 * (0xE0 - 1), (uint16_t)owSine((int)t + OW_QUARTER_TURN));
  obPutW(ram + bc + 2 * (0xE0 - 1), (uint16_t)owSine((int)t + OW_QUARTER_TURN / 2));
  obPutW(B + 0x18, (uint16_t)(t + 4));
  return 0;
}
// An era marker, class $7143 (+22 = its era): placed from C2:71DD; drawn only while its era is the chosen one -- C2:71EB's
// appear script on the choice, C2:71EC's going away when it changes (each held to its end: +0E back to 0).
static int obGaugeMarker(uint8_t* ram, uint8_t* B) {
  unsigned k = B[0x22];
  switch (B[2]) {
  case 0:                                                              // C2/7156
    B[2]++; B[OWOBJ_ATTR] = 0xB0; B[0x10] = 0; B[0x11] = 0;
    B[0x14] = (uint8_t)owRomW(0x71DD + 2 * k); B[0x18] = (uint8_t)owRomW(0x71DE + 2 * k);
    B[0x15] = 0; B[0x19] = 0;
    /* FALLTHROUGH */
  case 1:                                                              // C2/7181
    if (ram[WR_GAUGE_ERA] == k) { B[2]++; leadInstall(B, owRomW(0x71EB + 2 * k) & 0xFF); obAnimTick(ram, B); }
    return 0;
  case 2: if (B[OWOBJ_DWELL] == 0) B[2]++; obAnimTick(ram, B); return 0;   // C2/719F
  case 3:                                                              // C2/71AE
    if (ram[WR_GAUGE_ERA] != k) { B[2]++; leadInstall(B, owRomW(0x71EC + 2 * k) & 0xFF); }
    obAnimTick(ram, B); return 0;
  case 4: if (B[OWOBJ_DWELL] == 0) B[2] = 1; obAnimTick(ram, B); return 0;   // C2/71CC
  }
  return 0;
}
int CtWorldGaugeTakeSound(void) { int s = g_owGaugeSound; g_owGaugeSound = 0; return s; }
// C2/6A34's NMI-off half: the VRAM cleared (C2/26A8), the NMI queue reset (C2/03EF), the object array emptied (C2/0471:
// the class words only), the PPU shadows (mode 7, the windows, the colour math), `$1BF5 = 0`, C2/7389's loads and spawns,
// `TSB $4C #03`. `vram` is the host's 64 KB picture memory.
static void owLzTo(uint8_t* ram, uint32_t src, uint8_t bank, uint16_t dst) {
  uint8_t* out = ram + (bank == 0x7F ? 0x10000 : 0) + dst;
  if (g_owRom && !ct_lz_decompress_bounded(g_owRom, (size_t)g_owRomLen, out, 0x10000u - dst, ct_lz_hirom_offset(src)))
    fprintf(stderr, "owgauge: the packet at $%06X did not decompress inside $%02X:%04X-$FFFF\n", src, bank, dst);
}
static void owGaugePacket(uint8_t* ram, uint8_t bank, int i) {         // C2/71F9: C2:7220[i] = {src, dst} in $7F
  ram[WR_LZ_SRC_PTR + 2] = bank;
  unsigned s = owRomW(0x7220 + 4 * (unsigned)i), d = owRomW(0x7222 + 4 * (unsigned)i);
  obPutW(ram + WR_LZ_SRC_PTR, (uint16_t)s); obPutW(ram + WR_LZ_DEST_PTR, (uint16_t)d); ram[WR_LZ_DEST_PTR + 2] = 0x7F;
  owLzTo(ram, ((uint32_t)bank << 16) | s, 0x7F, (uint16_t)d);
}
void CtWorldGaugeEnter(uint8_t* ram, uint8_t* vram) {
  if (vram) memset(vram, 0, 0x10000);                                  // C2/26A8: DMA fixed 0 over all of VRAM
  ram[0x5E] = 0; ram[0x5F] = 0; obPutW(ram + 0xE0, WR_VRAM_STAGING); ram[0xE2] = 0x7E;   // C2/03EF
  memset(ram + 0x60, 0, 0x80);
  obPutW(ram + 0x4E, OWOBJ_BASE);                                      // C2/0471
  for (int b = OWOBJ_BASE; b < OWOBJ_END; b += OWOBJ_STRIDE) obPutW(ram + b, 0);
  ram[WR_BGMODE_SHADOW] = 0x07;                                        // 6A3D: BGMODE 7 ($2101 = 03: OBJ base $6000 words)
  obPutW(ram + 0x20, 0xFF80); obPutW(ram + 0x26, 0xFF90);              // M7HOFS / M7VOFS
  obPutW(ram + 0x22, 0); obPutW(ram + WR_BG2VOFS_SHADOW, 0); obPutW(ram + 0x24, 0); obPutW(ram + 0x2A, 0);
  obPutW(ram + 0x2E, 0); obPutW(ram + 0x30, 0); obPutW(ram + 0x34, 0); obPutW(ram + 0x36, 0);
  ram[WR_M7A_SHADOW + 1] = 0x01; ram[WR_M7D_SHADOW + 1] = 0x01; ram[WR_W12SEL_SHADOW] = 0; ram[WR_W34SEL_SHADOW] = 0; ram[WR_WOBJSEL_SHADOW] = 0x20;
  ram[WR_TMW_SHADOW] = 0x11; ram[0x44] = 0x11; ram[WR_CGWSEL_SHADOW] = 0x10; ram[WR_CGADSUB_SHADOW] = 0x17;
  ram[WR_COLDATA_BLUE_SHADOW] = ram[WR_COLDATA_RED_SHADOW] = ram[WR_COLDATA_GREEN_SHADOW] = 0x0F;
  ram[WR_LINE_BUFFER_FLIP] = 0;
  // C2/7389
  ram[0x08] = 0; owGaugePacket(ram, 0xC3, 0);                          // C3:8000 -> $7F:9000
  if (vram) memcpy(vram + 0xC800, ram + B7_IMAGE(B7_WORLD_UNPACK + 0x800), 0x800);   // VRAM $6400 <- $7F:9800 (words, $2118/9)
  obPutW(ram + 0x08, 0x6000); obPutW(ram + 0x10, 0x7321); ram[0x12] = 0xC2; obPutW(ram + 0x13, B7_WORLD_UNPACK); ram[0x15] = 0x7F;
  for (unsigned j = 0; j < 0x40; j++) {                                // C2/72D8: 64 tiles by C2:7321's list
    unsigned t = owRomW(0x7321 + j) & 0xFF;
    if (vram) memcpy(vram + 2 * (0x6000 + 0x10 * j), ram + B7_IMAGE(B7_WORLD_UNPACK) + 32 * t, 0x20);
  }
  obPutW(ram + 0x08, 0x6400); obPutW(ram + 0x10, 0x7361); obPutW(ram + 0x0A, (uint16_t)(B7_WORLD_UNPACK + 32 * (owRomW(0x7360) & 0xFF)));
  ram[0x00] = 0;
  ram[0x08] = 1; owGaugePacket(ram, 0xC6, 1);                          // C6:FB00 -> $7F:8C00, the palettes
  memcpy(ram + WR_PALETTE_FRAMES, ram + B7_IMAGE(B7_WORLD_COLOURS), 0x200);   // 73E2 MVN -> $7E:C000
  ram[B7_IMAGE(B7_WORLD_COLOURS + 2 * 0xD1)] = 0xFF; ram[B7_IMAGE(B7_WORLD_COLOURS + 2 * 0xD1 + 1)] = 0xFF;
  memcpy(ram + WR_CGRAM_SHADOW, ram + B7_IMAGE(B7_WORLD_COLOURS), 0x200);   // 73F5 MVN -> $0920 (the CGRAM shadow)
  ram[0x08] = 2; owGaugePacket(ram, 0xC6, 2);                          // C6:2000 -> $7F:9000, the mode-7 map
  for (unsigned k = 0; k < 16; k++) {                                  // C2/7254: the one 32 x 32 block, 16 times over
    unsigned va = owRomW(0x72B8 + 2 * k), src = B7_WORLD_UNPACK;       //   (27262 `LDX #9000 / STX $0A` inside the loop)
    for (unsigned r = 0; r < 32; r++, va += 0x80, src += 0x40)
      if (vram) memcpy(vram + 2 * (va & 0x7FFF), ram + 0x10000 + src, 0x40);
  }
  obPutW(ram + 0x0C, 0x0020); obPutW(ram + 0x08, 0x4060); obPutW(ram + 0x0A, B7_WORLD_UNPACK + 0x800); ram[0x00] = 0;
  for (unsigned i = 0; i < 0x400; i++) {                               // C2/7361: C6:F700's nybbles -> $7F:9000
    uint8_t b = g_owRom && ROM_TIME_GAUGE_NYBBLES + i < (unsigned)g_owRomLen ? owRB(ROM_TIME_GAUGE_NYBBLES + i) : 0;
    ram[B7_IMAGE(B7_WORLD_UNPACK) + 2 * i] = (uint8_t)(b >> 4); ram[B7_IMAGE(B7_WORLD_UNPACK) + 1 + 2 * i] = (uint8_t)(b & 0x0F);
  }
  if (vram) for (unsigned i = 0; i < 0x800; i++) vram[2 * i + 1] = ram[B7_IMAGE(B7_WORLD_UNPACK) + i];   // C2/722C: $2119 (the high bytes)
  // the spawns: parent block $0B30 (C2/0471 left $4E there), C2/048A from $0C30
  uint8_t* P = ram + OWOBJ_BASE;
  obAllocNative(ram, P, 0x6AC8);
  CtWorldSpawnVm(ram, 0xC2, 0x74B8);
  CtWorldSpawnVm(ram, 0xC2, 0x7504);
  obAllocNative(ram, P, 0x6F85);
  uint8_t keep = P[0x22]; P[0x22] = 0;
  for (int k = 0; k < 7; k++) { obAllocNative(ram, P, 0x7143); P[0x22]++; }
  P[0x22] = keep;
  CtWorldSpawnVm(ram, 0xC2, 0x74AE);
  ram[0x4C] |= 0x03;                                                   // 6A8D TSB $4C
}
// The gauge closing (C2/6AA6, the main thread once `$027C != 8`): the fade-out script; after its 18 frames the host puts the
// overworld back (C2/6AB4 `$1E = 09`, then C2/2E72 / C2/2C93).
void CtWorldGaugeLeave(uint8_t* ram) { CtWorldSpawnVm(ram, 0xC2, 0x74B3); }

static uint8_t g_owNmiEn = 0, g_owNmiWh0 = 0, g_owNmiWh1 = 0;   // the NMI's HDMAEN / WH0 / WH1 pushes (see below)
// The overworld's HDMA channels as the natives program them ($43x0 DMAP, $43x1 B-bus target, $43x2-3 the table in bank
// $7E): channel 2 is window 1's right edge (C6/E241: DMAP 40 to $2127 from $8A42) unless the Black Omen's wave took it
// (C2/7C97: DMAP 42 to $2110); channel 1 is that wave's BG2HOFS (C2/7C56). What the picture reads, with HDMAEN ($4A as
// the NMI pushed it).
static struct { uint8_t dmap, bbad; uint16_t tbl; } g_owHdma[8] = { { 0 }, { 0 }, { 0x40, 0x27, 0x8A42 } };
void CtWorldHdmaSet(int ch, uint8_t dmap, uint8_t bbad, uint16_t tbl) {
  if (ch < 0 || ch > 7) return;
  g_owHdma[ch].dmap = dmap; g_owHdma[ch].bbad = bbad; g_owHdma[ch].tbl = tbl;
}
int CtWorldHdmaGet(int ch, uint8_t* dmap, uint8_t* bbad, uint16_t* tbl) {
  if (ch < 0 || ch > 7) return 0;
  *dmap = g_owHdma[ch].dmap; *bbad = g_owHdma[ch].bbad; *tbl = g_owHdma[ch].tbl;
  return g_owHdma[ch].bbad != 0;
}
void CtWorldNmiLatch(uint8_t* en, uint8_t* wh0, uint8_t* wh1) { *en = g_owNmiEn; *wh0 = g_owNmiWh0; *wh1 = g_owNmiWh1; }
static int g_owTraceFrame = 0;                    // the host's frame number, for CT_OWVEHTRACE
void CtWorldTraceFrame(int f) { g_owTraceFrame = f; }
// CT_OWVEHTRACE=1: the vehicle machine as each pass leaves it, on change -- `$027C $027E $027F $028F $0294`, then every
// block of the lead / Epoch / shadow / boarding-manager / follower classes as `addr:class/state` (the oracle's side:
// `ct.exe --monitor 7E027C:6,7E028F:1,7E0294:1,...`) -- and again as the host frame ends (CtWorldTraceEnd), so a write of the
// main thread after the pass (`$027C = 1` after a load) is in the frame it is made, where the oracle's monitor samples it.
static void owVehTrace(const uint8_t* ram, int isPass) {
  { static int tr = -1; static char last[400]; static int pass = 0;
    if (tr < 0) { const char* e = getenv("CT_OWVEHTRACE"); tr = (e && *e) ? 1 : 0; }
    if (isPass) pass++;
    if (tr) {
      char buf[400]; int n = snprintf(buf, sizeof buf, "027C=%02X 027E=%02X 027F=%02X 028F=%02X 0294=%02X 0290=%04X,%04X 0100=%04X 02AF=%04X 1BB7=%02X 029A=%04X,%04X 029E=%02X 1BF0=%02X 02A6=%04X,%04X,%04X,%04X 0280=%02X 0283=%04X,%04X,%04X,%04X,%04X,%04X 1C=%02X%02X 1F=%02X 1B48=%02X |",
                                      ram[MR_WORLD_LOOP_STATE], ram[WR_LEAD_MODULE], ram[WR_LEAD_MODULE_SEEN], ram[WR_BOARDING_VEHICLE], ram[WR_EPOCH_FLAGS], obW(ram + WR_EPOCH_X), obW(ram + WR_EPOCH_Y),
                                      obW(ram + MR_FIELD_LOCATION), obW(ram + WR_TRIP_LOCATION), ram[WR_GAUGE_ERA], obW(ram + WR_DACTYL_X), obW(ram + WR_DACTYL_Y), ram[WR_DACTYL_FLAGS], ram[WR_DACTYL_ALOFT],
                                      obW(ram + WR_DACTYL_MATE_X), obW(ram + WR_DACTYL_MATE_Y), obW(ram + WR_DACTYL_MATE_X + 4), obW(ram + WR_DACTYL_MATE_Y + 4), ram[WR_EVENT_MODE], obW(ram + WR_PARTY_X), obW(ram + WR_PARTY_Y), obW(ram + WR_PARTY_X + 4), obW(ram + WR_PARTY_Y + 4), obW(ram + WR_PARTY_X + 8), obW(ram + WR_PARTY_Y + 8),
                                      ram[WR_FORCE_BLANK], ram[WR_BRIGHTNESS], ram[0x1F], ram[WR_WORLD_MAP_CLOSING]);
      for (int b = OWOBJ_BASE; b < OWOBJ_END && n < 380; b += OWOBJ_STRIDE) {
        uint16_t k = obW(ram + b);
        if (k == 0x3404 || k == 0x42DD || k == 0x495E || k == 0x309E || k == 0x3AE2 || k == 0x4CC5 || k == 0x504B || k == 0x5097 || k == 0x5494 || k == 0x666C)
          n += snprintf(buf + n, sizeof buf - (size_t)n, " %04X:%04X/%02X", b, k, ram[b + 2]);
      }
      if (strcmp(buf, last)) { strcpy(last, buf); printf("owveh: pass %d f%d %s\n", pass, g_owTraceFrame, buf); }
    } }
}
void CtWorldTraceEnd(const uint8_t* ram) { if (ram) owVehTrace(ram, 0); }
// The object pass C2/0527: each block's class word `$0000,X` -> `$50`, C2/053E `JSR C2/0553` = `JMP ($0050)`, the class's
// handler (carry set: the block freed, `STZ $0000,X`; clear: `INC $0003,X`).
void CtWorldAmbientFrame(uint8_t* ram, CtWorldCam* c, CtWorldStream* st) {
  // C2/02C2-02D1, in the NMI before every object pass: the indirect HDMA entries are refreshed from their pointers
  // ($8A21-$8A2C), so a frame's window comes from the previous call's table; HDMAEN ($4A) and WH0/WH1 ($3B/$3C,
  // C2/025F-0266) are pushed before the pass too. A pass the last frame's inline JSL suspended (obNative) resumes here,
  // from the suspended block, without the NMI's front half. disasm/notes/ow_objvm.md, "Source notes".
  int b0 = OWOBJ_BASE;
  if (g_owResumeBlock >= 0) { b0 = g_owResumeBlock; g_owResumeBlock = -1; }
  else {
  g_owNmiEn = ram[WR_HDMAEN_SHADOW]; g_owNmiWh0 = ram[WR_WH0_SHADOW]; g_owNmiWh1 = ram[WR_WH1_SHADOW];
  ram[WR_HDMA_TABLE1 + 1] = ram[WR_HDMA1_PTR_A]; ram[WR_HDMA_TABLE1 + 2] = ram[WR_HDMA1_PTR_A + 1];        // C2/02B2-02DE: channel 1's two entries,
  ram[WR_HDMA_TABLE1 + 4] = ram[WR_HDMA1_PTR_B]; ram[WR_HDMA_TABLE1 + 5] = ram[WR_HDMA1_PTR_B + 1];        //   channel 2's (below) and channel 3's
  ram[WR_HDMA_TABLE2 + 1] = ram[WR_HDMA_TABLE2_PTRS]; ram[WR_HDMA_TABLE2 + 2] = ram[WR_HDMA_TABLE2_PTRS + 1];
  ram[WR_HDMA_TABLE2 + 4] = ram[WR_HDMA_TABLE2_PTRS + 2]; ram[WR_HDMA_TABLE2 + 5] = ram[WR_HDMA_TABLE2_PTRS + 3];
  ram[WR_HDMA_TABLE3 + 1] = ram[WR_HDMA_TABLE3_PTRS]; ram[WR_HDMA_TABLE3 + 2] = ram[WR_HDMA_TABLE3_PTRS + 1];
  ram[WR_HDMA_TABLE3 + 4] = ram[WR_HDMA_TABLE3_PTRS + 2]; ram[WR_HDMA_TABLE3 + 5] = ram[WR_HDMA_TABLE3_PTRS + 3];
  for (int h = 0; h < 2; h++) {                                                                            // C2/02E2-02FE: channel 4's and 5's
    obPutW(ram + WR_HDMA_TABLE4 + 1 + 3 * h, obW(ram + WR_HDMA_TABLE4_PTRS + 2 * h));
    obPutW(ram + WR_HDMA_TABLE5 + 1 + 3 * h, obW(ram + WR_HDMA_TABLE5_PTRS + 2 * h));
  }
  }

  g_obStream = st;
  // Note: the draw list is not reset here. C2/032B empties it before the whole object pass, which includes the lead
  // block, whose enqueue (CtWorldLeadAnimFrame) the host runs before this function; the caller resets it before both.
  for (int b = b0; b < OWOBJ_END; b += OWOBJ_STRIDE) {
    uint8_t* B = ram + b;
    // C2/0535: the class word at +0 is the handler address (`JMP ($0050)`). After it (C2/0543-054E), a handler
    // returning CLC gets its 16-bit frame counter at +3 bumped; one returning SEC is killed.
    uint16_t cls = obW(B);
    if (cls) { ram[0x4E] = (uint8_t)b; ram[0x4F] = (uint8_t)(b >> 8); }   // C2/053C STX $4E (the live block pointer)
    if (cls == 0x2F94) {
      if (CtWorldMusicObj(ram, b)) { int v = (B[3] | (B[4] << 8)) + 1; B[3] = (uint8_t)v; B[4] = (uint8_t)(v >> 8); }
      else obPutW(B, 0);
      continue;
    }
    if (cls == 0x7849) {                            // the parallax nudge (obClass7849), C2/0543-054E's tail
      if (obClass7849(ram, B) == 0) { int v = (B[3] | (B[4] << 8)) + 1; B[3] = (uint8_t)v; B[4] = (uint8_t)(v >> 8); }
      else obPutW(B, 0);
      continue;
    }
    if (cls == 0x21F8 || cls == 0x2194) {           // the mosaic objects (ops 0x2A/0x2B), same tail
      if (obMosaic(ram, B, cls) == 0) { int v = (B[3] | (B[4] << 8)) + 1; B[3] = (uint8_t)v; B[4] = (uint8_t)(v >> 8); }
      else obPutW(B, 0);
      continue;
    }
    if (cls == 0x20A2 || cls == 0x2105) {           // the fade objects (ops 0x28/0x29), same tail
      if (obFade(ram, B, cls) == 0) { int v = (B[3] | (B[4] << 8)) + 1; B[3] = (uint8_t)v; B[4] = (uint8_t)(v >> 8); }
      else obPutW(B, 0);
      continue;
    }
    if (cls == 0x3404 && (ram[BR_PARTY_CHAR_ID] & 0x80)) {   // C2/3404-340B: no one in the first place, no visit at all
      int v = (B[3] | (B[4] << 8)) + 1; B[3] = (uint8_t)v; B[4] = (uint8_t)(v >> 8);
      continue;
    }
    // In a vehicle's modules ($027E != 0) or an event the lead's handler is obLeadModule, not the host's mover, and it
    // runs here in its slot like any block. Not on the frame an event hands the walk back (`$0280` 0 again, `$0281` still
    // 1): 3419 zeroes the phase and the dispatch (C2/3449) is the free roam's init C2/34F8, which falls into the input
    // frame. disasm/notes/ow_party_followers.md (leg 68).
    if (cls == 0x3404 && (ram[WR_LEAD_MODULE] != 0 || ram[WR_EVENT_MODE] != 0)) {   // (THE EVENT'S LAST FRAME IS THE WALK'S FIRST)
      obLeadModule(ram, B);
      int v = (B[3] | (B[4] << 8)) + 1; B[3] = (uint8_t)v; B[4] = (uint8_t)(v >> 8);
      continue;
    }
    // Free roam (module 0, `$0280` = 0: C2/3439 -> C2:345D's first row). The lead's handler runs HERE, in its slot, after
    // the blocks before it -- the world's script among them. Phase 0, the init C2/34F8, falls into the input frame; phases
    // 1 and 2, the input frame C2/3567 and the step C2/36ED, are the host's mover, called in this slot. Every visit ends
    // on the frame counter (C2/054C INC $0003,X). disasm/notes/ow_event_cells.md, "Source notes".
    if (cls == 0x3404) {
      if (ram[MR_WORLD_LOOP_STATE] > 1) obAnimTick(ram, B);                             // 3439-3448: neither 0 nor 1 -- the tick alone
      else {
        if (ram[WR_LEAD_MODULE] != ram[WR_LEAD_MODULE_SEEN]) B[2] = 0;                          // 340E-3416
        if (ram[WR_EVENT_MODE] != ram[WR_EVENT_MODE_SEEN]) B[2] = 0;                          // 3419-3421
        if (B[2] == 0) {
          B[2] = 1;                                                        // 34FC INC $0002,X
          CtWorldLeadStart(ram, B);                                        // 3515-352A
          owLeadCells(ram);                                                // 352D JSR C2/3ACB
          leadInit(ram, B);
        }
        if (g_owLeadSlot) g_owLeadSlot(g_owLeadSlotCtx);                   // 3567 / 36ED, and the tick each path ends on
        else obAnimTick(ram, B);                                           // (no host: 35E0 JSR C2/0E1D)
      }
      int v = (B[3] | (B[4] << 8)) + 1; B[3] = (uint8_t)v; B[4] = (uint8_t)(v >> 8);
      continue;
    }
    if (cls == 0x666C || cls == 0x67FA || cls == 0x683B || cls == 0x68A3) {   // the world map's controller and markers
      int r = cls == 0x666C ? obMapCtl(ram, B) : obMapMarker(ram, B, cls);
      if (r == 0) { int v = (B[3] | (B[4] << 8)) + 1; B[3] = (uint8_t)v; B[4] = (uint8_t)(v >> 8); }
      else obPutW(B, 0);
      continue;
    }
    if (cls == 0x4CC5 || cls == 0x504B || cls == 0x5097 || cls == 0x5494) {   // vehicle B: the Dactyls and their shadows
      int r = cls == 0x4CC5 ? obDactyl(ram, B) : cls == 0x504B ? obDactylShadow(ram, B)
            : cls == 0x5097 ? obDactylMate(ram, B) : obDactylMateShadow(ram, B);
      if (r == 0) { int v = (B[3] | (B[4] << 8)) + 1; B[3] = (uint8_t)v; B[4] = (uint8_t)(v >> 8); }
      else obPutW(B, 0);
      continue;
    }
    if (cls == 0x6AC8 || cls == 0x6F85 || cls == 0x7143) {      // the time gauge's controller, swirl, era markers
      int r = cls == 0x6AC8 ? obGaugeCtl(ram, B) : cls == 0x6F85 ? obGaugeSwirl(ram, B) : obGaugeMarker(ram, B);
      { int v = (B[3] | (B[4] << 8)) + 1; B[3] = (uint8_t)v; B[4] = (uint8_t)(v >> 8); }
      if (r == 2 && CtWorldGaugeTakeSound() && g_owSound.post) {      // C2/6BE9 JSL C7/0004 inside the pass (as C2/2F49)
        int n = g_owSound.post(g_owSound.ctx, ram, NULL);
        if (n > 0) { g_owSuspendNmis = n; g_owResumeBlock = b + OWOBJ_STRIDE; return; }
      }
      continue;
    }
    if (cls == 0x49CF) {                                         // the Black Omen's marker (CLC)
      obOmenMarker(ram);
      { int v = (B[3] | (B[4] << 8)) + 1; B[3] = (uint8_t)v; B[4] = (uint8_t)(v >> 8); }
      continue;
    }
    if (cls == 0x309E || cls == 0x42DD || cls == 0x495E) {      // the boarding manager, the Epoch, its shadow (CLC / SEC)
      int r = cls == 0x309E ? obBoardManager(ram) : cls == 0x42DD ? obEpoch(ram, B) : obEpochShadow(ram, B);
      if (r == 0) { int v = (B[3] | (B[4] << 8)) + 1; B[3] = (uint8_t)v; B[4] = (uint8_t)(v >> 8); }
      else obPutW(B, 0);
      continue;
    }
    // The BG3 objects run at their own slots: the drift (C2/75C3 / 75FD / 7702 / 77F2) and, after it in block order, the
    // per-line wave (C2/7759 / 7652) that reads the moved `$24`. All return CLC. Running them in the pass matters: a drift
    // object the bootstrap spawns in a later block steps its +22 in that same pass.
    if (cls == 0x75C3 || cls == 0x75FD || cls == 0x7702 || cls == 0x77F2) {
      // The deltas the visit consumes are the WRAM words `$1BF1` / `$1BF3`, whoever stored them, and the visit zeroes them
      // there (C2/75E5-75F8, 7617-7646, 7737-7754); a visit `$0294 & 10` skips leaves them standing for the next one.
      // disasm/notes/ow_bg3_animator.md (leg 131).
      if (c) owBg3Drift(c, ram, cls, B);
      int v = (B[3] | (B[4] << 8)) + 1; B[3] = (uint8_t)v; B[4] = (uint8_t)(v >> 8);
      continue;
    }
    if (cls == 0x7759 || cls == 0x7652) {
      if (c) owBg3WaveTick(c, ram, ram);
      int v = (B[3] | (B[4] << 8)) + 1; B[3] = (uint8_t)v; B[4] = (uint8_t)(v >> 8);
      continue;
    }
    if (cls == 0x1DD4 || cls == 0x1E38) {           // the palette row (op 0x04) and its fade, same tail
      if ((cls == 0x1DD4 ? obPalRow(ram, B) : obRowFade(ram, B)) == 0) {
        int v = (B[3] | (B[4] << 8)) + 1; B[3] = (uint8_t)v; B[4] = (uint8_t)(v >> 8);
      } else obPutW(B, 0);
      continue;
    }
    if (cls == 0x1CF5) {                            // the VRAM upload (op 0x03), same tail
      if (obVramUp(ram, B) == 0) { int v = (B[3] | (B[4] << 8)) + 1; B[3] = (uint8_t)v; B[4] = (uint8_t)(v >> 8); }
      else obPutW(B, 0);
      continue;
    }
    if (cls == OWOBJ_CLASS_ENTRYSCAN) {             // the scanner (obEntryScan: entrances, event cells), the same CLC tail
      obEntryScan(ram, B); { int v = (B[3] | (B[4] << 8)) + 1; B[3] = (uint8_t)v; B[4] = (uint8_t)(v >> 8); }
      continue;
    }
    if (cls == OWOBJ_CLASS_NAMEBANNER) {            // the place-name banner (obNameBanner), the same CLC tail
      obNameBanner(ram, B); { int v = (B[3] | (B[4] << 8)) + 1; B[3] = (uint8_t)v; B[4] = (uint8_t)(v >> 8); }
      continue;
    }
    if (cls == 0x3AE2) {                            // a party follower (obFollower), the same CLC tail
      if (obFollower(ram, B) == 0) { int v = (B[3] | (B[4] << 8)) + 1; B[3] = (uint8_t)v; B[4] = (uint8_t)(v >> 8); }
      continue;
    }
    if (cls != OWOBJ_CLASS_VM) continue;            // Not ported: the other native classes are not run
    if (obRun(ram, B) == 2) { g_owResumeBlock = b; return; }   // its inline JSL holds the pass (obNative)
  }
  owVehTrace(ram, 1);
}

void CtWorldEnter(uint8_t* ram, int cell8x, int cell8y) {
  const uint16_t px = (uint16_t)(cell8x * 8), py = (uint16_t)(cell8y * 8);
  // C2/2703: the party's place, the arrival cell ($0102 / $0103) in pixels.
  obPutW(ram + WR_PARTY_X, px); obPutW(ram + WR_PARTY_Y, py);
  int camX = px - 128; if (camX < 0) camX += 0x600;
  int camY = py - 112; if (camY < 0) camY += 0x400;
  for (int bg = 0; bg < 2; bg++) {
    obPutW(ram + WR_VIEW_COL + bg * 2, (uint16_t)(camX >> 3)); obPutW(ram + WR_VIEW_ROW + bg * 2, (uint16_t)(camY >> 3));
    obPutW(ram + WR_BG1HOFS_SHADOW + bg * 2, (uint16_t)camX); obPutW(ram + WR_BG1VOFS_SHADOW + bg * 2, (uint16_t)camY);
  }
}

uint16_t CtWorldEntryScan(const uint8_t* ram, int posX, int posY) {
  int cell = (((posY >> 4) & 0xFF) << 8) | ((posX >> 4) & 0xFF);   // C2/3286: (row<<8)|col
  int n = ram[WR_ENTRANCE_REC_COUNT];
  int x = 0;
  for (int i = 0; i < n; i++, x += 7) {                            // C2/32CD scan
    int w = ram[WR_ENTRANCE_REC + x] | (ram[WR_ENTRANCE_REC + 1 + x] << 8);
    if ((w & 0x80) && (w & 0x3F7F) == cell) return (uint16_t)x;
  }
  return 0xFFFF;
}

// The scanner, class $3264 (C2/3264): `$0281 = $0280`, then by `$0280` (C2:3275). 0 (3279): on a cell the lead has
// just reached (`$0282` bit 0), its 16 x 16 cell into the three tables (C2/32CD: `$1B32` / `$1B34` / `$1B36`, FFFF for
// none) and C2/3349. 1 (32B7): an event is running -- once its script sets `$1B43`, `$0280 = 0` and the three FFFF.
// disasm/notes/ow_event_cells.md sec. 2.
static void owScanTable(uint8_t* ram, uint16_t base, uint8_t count, unsigned rec, uint16_t cell, uint16_t out) {
  unsigned y = count, x = 0;                                           // 32CD LDA $1B38 / AND #00FF / TAY / LDX #0000
  do {                                                                 // (`DEY / BNE`: a count of 0 is 65536 records)
    unsigned w = obW(ram + ((base + x) & 0xFFFF));
    if ((w & 0x0080) && (w & 0x3F7F) == cell) { obPutW(ram + out, (uint16_t)x); return; }
    x = (x + rec) & 0xFFFF; y = (y - 1) & 0xFFFF;
  } while (y);
  obPutW(ram + out, 0xFFFF);
}
static void owScanName(uint8_t* ram) { ram[WR_PLACE_NAME_ID] = ram[(WR_ENTRANCE_REC + 2 + obW(ram + WR_ENTRANCE_REC_OFFSET)) & 0xFFFF]; }   // C2/6263
// C2/3349: `$1B44` = what the scan found (bit 0 an entrance, bit 1 a transition cell, bit 2 an event cell), and C2:337E by it.
static void owScanAct(uint8_t* ram, uint8_t* B) {
  ram[WR_PLACE_NAME_ID] = 0;                                                     // 334B STZ $1B58
  uint8_t f = 0;
  if (!(ram[WR_ENTRANCE_REC_OFFSET + 1] & 0x80)) f |= 1;
  if (!(ram[WR_TRANSITION_CELL_REC_OFFSET + 1] & 0x80)) f |= 2;
  if (!(ram[WR_EVENT_CELL_REC_OFFSET + 1] & 0x80)) f |= 4;
  ram[0x00] = f; ram[WR_CELL_KINDS] = f;
  if (f == 1 || f == 3) { B[2] = 1; owScanName(ram); return; }         // 338F: an entrance -- its name for the banner
  if (f == 2) {                                                        // 339A: a transition cell -- C2/6286, module 4
    B[2] = 1;
    ram[WR_TRANSITION_CELL_ARG] = ram[(WR_TRANSITION_CELL_REC + 3 + obW(ram + WR_TRANSITION_CELL_REC_OFFSET)) & 0xFFFF];
    ram[MR_WORLD_LOOP_STATE] = 0x04;
    { static int said = 0; if (!said) { said = 1; fprintf(stderr, "owscan: UNDERIVED a transition cell: `$027C = 4` (C2/250D) is not ported\n"); } }
    return;
  }
  if (f >= 4) {                                                        // 33AA / 33D4: an event cell
    if (f & 1) owScanName(ram);                                        // 33D4 JSR C2/6263
    unsigned i = ((unsigned)ram[(WR_EVENT_CELL_REC + 2 + obW(ram + WR_EVENT_CELL_REC_OFFSET)) & 0xFFFF] << 1) & 0xFF;   // C2/626E (ASL with M 8)
    ram[WR_EVENT_SCRIPT_PTR] = ram[WR_EVENT_SCRIPT_TABLE + i]; ram[WR_EVENT_SCRIPT_PTR + 1] = ram[WR_EVENT_SCRIPT_TABLE + 1 + i];
    CtWorldSpawnVm(ram, 0x7F, obW(ram + WR_EVENT_SCRIPT_PTR));                      // 33AD LDA #7F / LDX $1B45 / JSR C2/04D9
    obPutW(ram + WR_EVENT_MEMBER_SCRIPT, 0); obPutW(ram + WR_EVENT_MEMBER_SCRIPT + 2, 0); obPutW(ram + WR_EVENT_MEMBER_SCRIPT + 4, 0);
    ram[(WR_EVENT_CELL_REC + obW(ram + WR_EVENT_CELL_REC_OFFSET)) & 0xFFFF] &= 0x7F;               // 33C1-33CA: once
    ram[WR_EVENT_MODE] = 0x01;
    if (f & 1) ram[WR_EVENT_SCRIPT_DONE] = 0;                                        // 3400 STZ $1B43 (33D4's arm only)
  }
}
// C2/2417-2449, the main loop's state 3 on an entrance whose destination is 1FF: the script the record's place byte picks out of
// the event cells' table, spawned as an event cell's is (C2/33AD), and the walk again. ow_event_cells.md sec. 6.
void CtWorldEntryEvent(uint8_t* ram, uint16_t off) {
  unsigned i = (unsigned)ram[(WR_ENTRANCE_REC + 5 + off) & 0xFFFF] << 1;                 // 2417-241F
  ram[WR_EVENT_SCRIPT_PTR] = ram[WR_EVENT_SCRIPT_TABLE + i]; ram[WR_EVENT_SCRIPT_PTR + 1] = ram[WR_EVENT_SCRIPT_TABLE + 1 + i];
  CtWorldSpawnVm(ram, 0x7F, obW(ram + WR_EVENT_SCRIPT_PTR));                             // 2429 LDA #7F / LDX $1B45 / JSR C2/04D9
  obPutW(ram + WR_EVENT_MEMBER_SCRIPT, 0); obPutW(ram + WR_EVENT_MEMBER_SCRIPT + 2, 0); obPutW(ram + WR_EVENT_MEMBER_SCRIPT + 4, 0);
  ram[WR_EVENT_SCRIPT_DONE] = 0;
  ram[WR_EVENT_MODE] = 0x01;
  ram[MR_WORLD_LOOP_STATE] = 0x01;
}
int obEntryScan(uint8_t* ram, uint8_t* B) {
  ram[WR_EVENT_MODE_SEEN] = ram[WR_EVENT_MODE];                                           // 3266
  if (ram[WR_EVENT_MODE] == 0) {
    if (ram[WR_CELL_SCAN_FLAGS] & 0x01) {                                          // 3279-329C
      ram[WR_CELL_SCAN_FLAGS] &= (uint8_t)~0x01;
      obPutW(ram + 0x00, (uint16_t)(obW(ram + WR_PARTY_X) >> 4));      // 3287-3297: `STA $00` then `STA $01` (16 bits each)
      obPutW(ram + 0x01, (uint16_t)(obW(ram + WR_PARTY_Y) >> 4));
      uint16_t cell = obW(ram + 0x00);
      owScanTable(ram, WR_ENTRANCE_REC, ram[WR_ENTRANCE_REC_COUNT], 7, cell, WR_ENTRANCE_REC_OFFSET);
      owScanTable(ram, WR_EVENT_CELL_REC, ram[WR_EVENT_CELL_REC_COUNT], 3, cell, WR_EVENT_CELL_REC_OFFSET);
      owScanTable(ram, WR_TRANSITION_CELL_REC, ram[WR_TRANSITION_CELL_REC_COUNT], 3, cell, WR_TRANSITION_CELL_REC_OFFSET);
      owScanAct(ram, B);
    }
    if (!(ram[WR_CELL_SCAN_FLAGS] & 0x02)) {                                       // 329F-32B2
      ram[WR_PLACE_NAME_ID] = 0;
      obPutW(ram + WR_ENTRANCE_REC_OFFSET, 0xFFFF); obPutW(ram + WR_EVENT_CELL_REC_OFFSET, 0xFFFF); obPutW(ram + WR_TRANSITION_CELL_REC_OFFSET, 0xFFFF);
    }
  } else if (ram[WR_EVENT_MODE] == 1) {
    if (ram[WR_EVENT_SCRIPT_DONE]) {                                                 // 32B7-32C8
      ram[WR_EVENT_MODE] = 0;
      obPutW(ram + WR_ENTRANCE_REC_OFFSET, 0xFFFF); obPutW(ram + WR_EVENT_CELL_REC_OFFSET, 0xFFFF); obPutW(ram + WR_TRANSITION_CELL_REC_OFFSET, 0xFFFF);
    }
  } else {
    static int said = 0;
    if (!said) { said = 1; fprintf(stderr, "owscan: UNDERIVED `$0280 = %02X` -- past C2:3275's two entries\n", ram[WR_EVENT_MODE]); }
  }
  return 0;
}
// The place-name banner, class $5628 (C2/5628, states C2:5637 = 563F / 5663 / 5699 / 56F9): the name `$1B58` one glyph
// a frame into the strip `$7E:8621` (vwf.c), the strip's two rows queued to VRAM `$1E00` / `$1F00`, then shown every
// frame through the anim sub-VM (its script at `$7E:8600`, C2/5775). disasm/notes/vwf_engine.md sec. 5.
static void owBannerClear(uint8_t* ram) { memset(ram + WR_TEXT_STRIP, 0, 0x400); }   // C2/5798: `STA $8621` + MVN $3FE -> $8621-$8A20
int obNameBanner(uint8_t* ram, uint8_t* B) {
  switch (B[2]) {
  case 0:                                                               // 563F
    B[2]++; B[OWOBJ_ATTR] = 0xB0; B[0x10] = 0; B[0x11] = 0;
    if (g_owRom) {                                                      // C2/5775: C2:57C2 -> $7E:8600 (4), C2:57C6 -> $8604 (MVN $18)
      CtRomCopy(ram + WR_BANNER_ANIM_SCRIPT, g_owRom, g_owRomLen, ROM_BANNER_ANIM_SCRIPT, 4);
      CtRomCopy(ram + WR_BANNER_FRAME_PIECES, g_owRom, g_owRomLen, ROM_BANNER_FRAME_PIECES, 0x19);
    }
    obPutW(B + OWOBJ_ANIM, WR_BANNER_ANIM_SCRIPT); B[OWOBJ_ANIMBK] = 0x7E;   // 5656-5660
    /* fall through */
  case 1:                                                               // 5663
    if (!ram[WR_PLACE_NAME_ID]) return 0;
    B[2]++; B[OWOBJ_DWELL] = 0;                                         // 566C INC / 566F STZ $000E,X
    ram[BR_MSG_ID] = ram[WR_PLACE_NAME_ID]; obPutW(ram + BR_MSG_TABLE_PTR, 0xF400); ram[BR_MSG_TABLE_PTR + 2] = 0xC6;
    ram[MR_VWF_MODE] = 0x02; obPutW(ram + BR_MSG_DEST_PTR, WR_TEXT_STRIP); ram[BR_MSG_DEST_PTR + 2] = 0x7E;
    if (g_owRom) CtVwfBegin(ram, g_owRom, g_owRomLen);                  // 5695 JSL C2/57DF
    /* fall through */
  case 2:                                                               // 5699
    ram[BR_MSG_CHAR_QUOTA] = 0x01;
    if (g_owRom) CtVwfRun(ram, g_owRom, g_owRomLen);                    // 569E JSL C2/5823: one glyph
    if (ram[BR_MSG_ENGINE_ANSWER] == 0x10) return 0;
    B[2]++;
    { uint8_t x = ram[0x5F];                                            // 56B2-56F4: two entries on the NMI's queue
      ram[0x5E]++;
      ram[0x62 + x] = 0x7E; ram[0x6A + x] = 0x7E; ram[0x67 + x] = 0x80; ram[0x6F + x] = 0x80;
      obPutW(ram + 0x60 + x, WR_TEXT_STRIP); obPutW(ram + 0x68 + x, WR_TEXT_STRIP + 0x200);
      obPutW(ram + 0x63 + x, 0x1E00); obPutW(ram + 0x6B + x, 0x1F00);
      obPutW(ram + 0x65 + x, 0x0180); obPutW(ram + 0x6D + x, 0x0180);
      ram[0x5F] = (uint8_t)(x + 0x10); ram[0x5E] = 0; }
    /* fall through */
  default:                                                              // 56F9
    if (!ram[WR_PLACE_NAME_ID]) { B[2] = 1; owBannerClear(ram); }                // 5700: the name is gone -- still drawn this frame
    else if (ram[WR_PLACE_NAME_REDRAW]) { B[2] = 1; ram[WR_PLACE_NAME_REDRAW] = 0; owBannerClear(ram); return 0; }
    if (ram[WR_EPOCH_FLAGS] & 0x10) return 0;                                   // 571E
    if (ram[WR_LEAD_MODULE] == 2) { obPutW(B + OWOBJ_XPOS, obW(ram + WR_EPOCH_X)); obPutW(B + OWOBJ_YPOS, (uint16_t)(obW(ram + WR_EPOCH_Y) + 0x40)); }
    else { obPutW(B + OWOBJ_XPOS, obW(ram + WR_PARTY_X)); obPutW(B + OWOBJ_YPOS, obW(ram + WR_PARTY_Y)); }
    ram[WR_BANNER_FRAME_PIECES] = 0x06;                                                 // 5754
    obPutW(B + OWOBJ_XPOS, (uint16_t)(obW(B + OWOBJ_XPOS) - (ram[MR_VWF_PEN_X] >> 1)));   // 575C-576D: x less half the pen
    obAnimTick(ram, B);                                                 // 5770 JSR C2/0E1D
    return 0;
  }
}
// C2/2A44 -- the world's trigger tables: the packet C6:FFC0[header +15], decompressed into `$7F:0400`, holds the
// entrances ($7E:7E00, `$1B38`), the event cells ($7E:8300, `$1B39`), the transition cells ($7E:8180, `$1B3A`) and the
// event scripts' pointers ($7E:8480). The packet stays at $7F:0400: its tail holds the scripts the pointers name.
// Returns the packet's length (0: none written). disasm/notes/ow_event_cells.md sec. 1.
size_t CtWorldLoadTriggers(uint8_t* ram, int world) {
  static uint8_t pk[0x10000];
  if (!g_owRom || world < 0 || world > 7) return 0;
  long hp = ROM_BANK_C6 + 0xFD00 + 2 * world;
  unsigned hdr = (unsigned)(owRB(hp) | (owRB(hp + 1) << 8));
  uint8_t idx = owRB(ROM_BANK_C6 + hdr + 0x15);
  if (idx & 0x80) return 0;                                            // 2A55 BMI: no packet
  long e = ROM_BANK_C6 + 0xFFC0 + 3L * idx;
  uint32_t src = (uint32_t)(owRB(e) | (owRB(e + 1) << 8) | ((uint32_t)owRB(e + 2) << 16));
  memset(pk, 0, sizeof pk);
  size_t plen = ct_lz_decompress_bounded(g_owRom, (size_t)g_owRomLen, pk, 0xFC00u, ct_lz_hirom_offset(src));
  if (!plen) return 0;
  memcpy(ram + B7_IMAGE(B7_WORLD_SCRIPTS), pk, plen);                  // C3/0002 -> $7F:0400
  unsigned x = 1u + 7u * (pk[0] ? pk[0] : 0x10000u);                  // past the entrances (2A8B-2AC7)
  static const struct { uint16_t at, cnt; uint8_t rec; } L[3] = { { WR_EVENT_CELL_REC, WR_EVENT_CELL_REC_COUNT, 3 }, { WR_TRANSITION_CELL_REC, WR_TRANSITION_CELL_REC_COUNT, 3 },
                                                                     { WR_EVENT_SCRIPT_TABLE, 0, 2 } };
  for (int k = 0; k < 3; k++) {
    unsigned n = pk[x & 0xFFFF]; x++;
    if (L[k].cnt) ram[L[k].cnt] = (uint8_t)n;
    unsigned cnt = n ? n : 0x10000u, len = cnt * L[k].rec;
    for (unsigned i = 0; i < len; i++) ram[(L[k].at + i) & 0xFFFF] = pk[(x + i) & 0xFFFF];   // via $2180, bank $7E
    x += len;
  }
  return plen;
}
// C2/2A16 -- right after C2/2A44 (C2/2C6E / C2/2C71): the world's script packet C6:FFE0[header +16] decompressed over the
// trigger packet at $7F:0400 (`$0303 = 0400`, `$0305 = 7F`, JSL C3/0002); header +16 bit 7 = none (2A27 BMI). The VM objects
// run from it, the event scripts the pointers $7E:8480 name included (world 4's skyway at $7F:1A0D, leg 105: past the 0x1600
// bytes the asset's capture keeps). Returns the packet's length (0: none written).
size_t CtWorldLoadScripts(uint8_t* ram, int world) {
  static uint8_t pk[0x10000];
  if (!g_owRom || world < 0 || world > 7) return 0;
  long hp = ROM_BANK_C6 + 0xFD00 + 2 * world;
  unsigned hdr = (unsigned)(owRB(hp) | (owRB(hp + 1) << 8));
  uint8_t idx = owRB(ROM_BANK_C6 + hdr + 0x16);                         // 2A21-2A25
  if (idx & 0x80) return 0;                                            // 2A27 BMI
  long e = ROM_BANK_C6 + 0xFFE0 + 3L * idx;                              // 2A29-2A3C
  uint32_t src = (uint32_t)(owRB(e) | (owRB(e + 1) << 8) | ((uint32_t)owRB(e + 2) << 16));
  size_t plen = ct_lz_decompress_bounded(g_owRom, (size_t)g_owRomLen, pk, 0xFC00u, ct_lz_hirom_offset(src));
  if (plen) memcpy(ram + B7_IMAGE(B7_WORLD_SCRIPTS), pk, plen);        // 2A3F JSL C3/0002 -> $7F:0400
  return plen;
}
// C2/295E / 298C / 29BA / 29E8 (C2/2C62-2C6B, the loader's first four): the world's map packets, each named by a byte
// of its header and decompressed by C3/0002 into $7E -- C6:FF00[+10] to $3000, C6:FF20[+11] to $4000, C6:FF80[+12] to
// $7000, C6:FFA0[+13] to $7200; a set bit 7 = none. The maps are the ROM's at every load; a world script then edits
// them by the story. disasm/notes/ow_objvm.md, "The loader's maps are the ROM's packets".
void CtWorldLoadMaps(uint8_t* ram, int world) {
  static const struct { uint16_t tbl; uint8_t hoff; uint16_t dst; } K[4] = {
    { 0xFF00, 0x10, WR_BG1_BLOCK_DEFS }, { 0xFF20, 0x11, WR_BG1_BLOCK_GRID }, { 0xFF80, 0x12, WR_BLOCK_PROPS }, { 0xFFA0, 0x13, WR_REGION_GRID } };
  static uint8_t pk[0x10000];
  if (!g_owRom || world < 0 || world > 7) return;
  long hp = ROM_BANK_C6 + 0xFD00 + 2 * world;
  unsigned hdr = (unsigned)(owRB(hp) | (owRB(hp + 1) << 8));
  for (int k = 0; k < 4; k++) {
    uint8_t idx = owRB(ROM_BANK_C6 + hdr + K[k].hoff);
    if (idx & 0x80) continue;
    long e = ROM_BANK_C6 + K[k].tbl + 3L * idx;
    uint32_t src = (uint32_t)(owRB(e) | (owRB(e + 1) << 8) | ((uint32_t)owRB(e + 2) << 16));
    size_t plen = ct_lz_decompress_bounded(g_owRom, (size_t)g_owRomLen, pk, 0x10000u - K[k].dst, ct_lz_hirom_offset(src));
    if (plen) memcpy(ram + K[k].dst, pk, plen);
  }
}
int CtWorldEntryDecode(const uint8_t* ram, uint16_t off, CtWorldEntry* out) {
  if (off == 0xFFFF) return 0;
  const uint8_t* r = ram + WR_ENTRANCE_REC + off;
  uint16_t w = (uint16_t)(r[3] | (r[4] << 8));
  out->destLoc = w & 0x1FF;
  out->flags = (uint8_t)(w >> 9);
  out->destX = r[5];
  out->destY = r[6];
  out->nameId = r[2];
  return 1;
}

// C2/0405 -- the NMI's VRAM queue: nothing while `$5E` is set (an object is writing it) or `$5F` is 0; else one DMA on
// channel 0 per 8-byte entry at $60+X (source `$60,X`, bank `$62,X`, VRAM word `$63,X`, bytes `$65,X`, VMAIN `$67,X`)
// until X == $5F, then `STZ $5F`. `vram` is the world's byte image (word w at byte 2w). The tilemap streaming keeps
// its own queue (CtWorldStream.pend). disasm/notes/ow_object_natives.md.
void CtWorldNmiVramQueue(uint8_t* ram, uint8_t* vram) {
  if (!ram || !vram || ram[0x5E] || !ram[0x5F]) return;
  uint8_t n = ram[0x5F], x = 0;
  do {
    uint16_t src = (uint16_t)(ram[(uint8_t)(0x60 + x)] | (ram[(uint8_t)(0x61 + x)] << 8));
    uint8_t bank = ram[(uint8_t)(0x62 + x)];
    uint16_t w = (uint16_t)(ram[(uint8_t)(0x63 + x)] | (ram[(uint8_t)(0x64 + x)] << 8));
    unsigned len = (unsigned)(ram[(uint8_t)(0x65 + x)] | (ram[(uint8_t)(0x66 + x)] << 8));
    uint8_t vmain = ram[(uint8_t)(0x67 + x)];
    unsigned inc = (vmain & 3) == 0 ? 1 : (vmain & 3) == 1 ? 32 : 128;
    if (!len) len = 0x10000;                                         // a DMA count of 0 is 65536
    for (unsigned i = 0; i < len; i++) {
      uint16_t a = (uint16_t)(src + i);                              // the A-bus address wraps inside its bank
      uint8_t v = 0;
      if (bank == 0x7E || bank == 0x7F) v = ram[((bank & 1) << 16) | a];
      else if ((bank & 0x40) && g_owRom) { long o = ((long)(bank & 0x3F) << 16) | a; if (o < g_owRomLen) v = owRB(o); }
      else if (a < 0x2000) v = ram[a];                               // the low-RAM mirror
      unsigned word = (w + (i >> 1) * inc) & 0x7FFF;                 // VMAIN $80: the word steps after the high byte
      vram[word * 2 + (i & 1)] = v;
    }
    x = (uint8_t)(x + 8);
  } while (x != n);
  ram[0x5F] = 0;                                                     // 0446 STZ $5F
  ram[0xE0] = 0x00; ram[0xE1] = 0xF0; ram[0xE2] = 0x7E;              // 044A-0451 LDX #F000 / STX $E0 / LDA #7E / STA $E2
}
void CtWorldStreamFrame(CtWorldStream* st, uint8_t* ram, int dx, int dy) {
  CtWorldStreamNmi(st);
  CtWorldStreamApply(st, ram, dx, dy);
}
enum { SCREEN_WORDS = 32 * 32 };   // a tilemap is two screens side by side, the second one's words after the first's
void CtWorldStreamNmi(CtWorldStream* st) {
  // The NMI at the start of this frame flushes last frame's queue (the staging is untouched in
  // between; the $E0 reset comes after the flush).
  for (int q = 0; q < st->nPend; q++) {
    int bg = st->pend[q].bg, so = st->pend[q].stage, a = st->pend[q].addr;
    if (!st->pend[q].isRow) {
      for (int j = 0; j < 32; j++)
        st->tilemap[bg][a + j * 0x20] =
            (uint16_t)(st->staging[so + j * 2] | (st->staging[so + j * 2 + 1] << 8));
    } else {
      for (int j = 0; j < 32; j++) {
        st->tilemap[bg][a + j] =
            (uint16_t)(st->staging[so + j * 2] | (st->staging[so + j * 2 + 1] << 8));
        st->tilemap[bg][a + SCREEN_WORDS + j] =
            (uint16_t)(st->staging[so + 0x40 + j * 2] | (st->staging[so + 0x40 + j * 2 + 1] << 8));
      }
    }
  }
  st->nPend = 0;
  st->stageOff = 0;                                // $E0 := $F000 (reset every NMI)
}
void CtWorldStreamApply(CtWorldStream* st, uint8_t* ram, int dx, int dy) {
  // The camera apply (C2/36F7) is the lead's moving path -- C2/36E7 `INC $0002,X`, the integrate C2/0F38 and then the
  // four dispatcher calls, a zero component included; an idle lead returns before it (C2/36E5). The port's mover
  // hands a delta on exactly those frames, so the dispatchers' words are written only then.
  int apply = dx || dy;
  if (apply) owDispatchScratch(ram, 0, dx);
  owStepH(st, ram, 0, dx);                      // the camera apply order (C2/36F7): H BG1, H BG2,
  if (apply) owDispatchScratch(ram, 1, dx);
  owStepH(st, ram, 1, dx);                      // then V BG1, V BG2 -- each a C2/0568 / C2/066C call
  if (apply) owDispatchScratch(ram, 0, dy);
  owStepV(st, ram, 0, dy);
  if (apply) owDispatchScratch(ram, 1, dy);
  owStepV(st, ram, 1, dy);
}

