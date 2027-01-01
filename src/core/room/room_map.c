// room_map.c - a room's map into WRAM and what stands on it (room_map.h).
#include "room_map.h"
#include "vram_image.h"
#include "window_map.h"
#include "map_known.h"
#include "rom_tables.h"
#include "romview.h"     // CtRomByte
#include "lz.h"          // ct_lz_map_to_wram
#include "field_vm.h"
#include "move.h"
#include "battle.h"      // CtBattleRom
#include "tileanim.h"    // FD/DE98
#include "objslot.h"     // FD/E292, FD/E39C
#include "field_ram.h"
#include "battle_ram.h"
#include "menu_ram.h"
#include "bank7f_ram.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// A byte of the room's ROM tables (each user has `rom` / `rl` from CtBattleRom).
#define FR(o) CtRomByte(rom, rl, (long)(o))


int fieldLocationSong(int loc) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  long rec = ROM_LOCATION_RECS + (long)loc * 14;              // HiROM: bank $F6 -> file (0xF6-0xC0)<<16
  if (!rom || rec >= rl) return -1;                   // no ROM -> same as "declined": leave $29AE alone
  uint8_t song = FR(rec);
  return (song & 0x80) ? -1 : song;                   // C0/1B7D BMI
}
void fieldLzImageKnown(int lo, int hi) { CtVmBgWramMark(lo, hi, 1); }
// The palette pages: C0/7084 puts the location's BG palette (`$F6:24C0 + rec[3] * $D2`) at $7E:2022.., C0/70E9 the
// text palette `$FF:B210 + ($2991 & 7) * 16 + 2` at $2002, the fixed words $0C63 / $18C6 / $739C at $2012.., and
// copies the base page $2000 onto the live page $2200.
// C0/7084 and C0/70E9 are two steps with the location's scripts between them: C0/7084 is the load's C0/00F4 leg (0100
// JSR; the menu reload's 01C9), C0/70E9 is C0/286C's (2887 JSR), so what the scripts write into the base page reaches
// the screen through C0/70E9's copy (textbox.md, "Source notes").
// A byte of the location's ROM tables: the container's named table when one covers it (CT_ASSET_TABLE, romview.h),
// else the ROM's. (Each user has `rom` / `rl` from CtBattleRom.)
// (FR: field_scene.h)
void fieldPaletteRows(uint8_t* s, int loc) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!s || !rom || loc < 0 || loc > 511) return;
  const size_t REC = ROM_LOCATION_RECS + (size_t)loc * 14;
  size_t src = ROM_LOCATION_PALETTES + (size_t)FR(REC + 3) * 0xD2;                         // 7084-709E
  for (int r = 0; r < 7; r++, src += 0x1E) {                                   // (the scene palettes: CT_ASSET_TABLE)
    const uint8_t* p = CtRomPtr(rom, rl, (long)src, 0x1E);
    if (p) memcpy(s + BR_CGRAM_BASE + 0x22 + r * 0x20, p, 0x1E); }
}

// (fieldExitPlaneWram, C0/A66B: field_load.c)
// C0/0960's six character packets in WRAM: C0/099E-09D5 call C0/6D2F for the tileset's list bytes 0-5 (`$F6:1C00` +
// 8 x the record's byte +1; FF = empty), each decompressed (`JSL C3/0002`, packet `$F6:2220` + 3 x the byte) to
// $7E:3000 over the one before. C0/A33B then writes the map's own cells only, so the cells past each layer's width
// keep the packets' bytes (room_bg.c bgRec). field_bg_tilemap.md, "Source notes".
void fieldTilePacketsWram(const uint8_t* rimg, long rl, int loc, uint8_t* s) {
  int ts = CtRomByte(rimg, rl, ROM_LOCATION_RECS + (long)loc * 14 + 1);
  if (ts == 0xFF) return;                                                      // C0/0966 `CMP #FF / BNE / RTS`
  for (int i = 0; i < 6; i++) {
    int idx = CtRomByte(rimg, rl, ROM_TILESET_PACKETS + (long)ts * 8 + i);
    if (idx == 0xFF) continue;
    long pe = ROM_TILE_PACKET_PTRS + (long)idx * 3;
    unsigned a = (unsigned)CtRomByte(rimg, rl, pe) | ((unsigned)CtRomByte(rimg, rl, pe + 1) << 8) | ((unsigned)CtRomByte(rimg, rl, pe + 2) << 16);
    size_t n = ct_lz_decompress_bounded(rimg, (size_t)rl, s + FR_TILE_PACKET, 0x10000 - FR_TILE_PACKET, ct_lz_hirom_offset(a));
    for (size_t k = 0; k < n && k < sizeof g_ctMapVouch; k++) g_ctMapVouch[k] = 1;
    CtVmBgWramMark(FR_TILE_PACKET, FR_TILE_PACKET + (int)n, 1);              // (and its bytes past $7E:C800, if any)
  }
}

// The entry's tilemap fill, C0/0A50-0AC0 (after the object pass C0/5709-58AA and the camera entry C0/74A6): $1D7C /
// $1D7E / $1D80 = $6000 / $6800 / $7000, each layer's 32x32 tilemap built in $7E:C800 and DMA'd, before the main
// loop's first tick.
// FD/C124's tail, `STZ $27 / JSR FD/D52D` (D = $0100, B = $7F): the window's gradient records (CGADSUB, COLDATA) HDMA
// channel 6 reads; 90 records at $7F:1538..$15EB, then `MVN $7F,$7F` of $1538..$1637 onto $1600..$16FF. textbox.md.
void fieldWindowGradientD52D(uint8_t* w7) {
  uint8_t* dp = w7 + FV_DIRECT_PAGE;
  uint8_t* b7f = w7 + 0x10000;
  dp[0x27] = 0;                                                    // C1E7 STZ $27
  uint8_t q = 0x28 / 8, r = 0x28 % 8, x = 0, a;                    // D52D-D545: $4214 / $4216
  dp[0xDB] = dp[0xDD] = (uint8_t)(q << 1);                         // D54A-D551
  dp[0xDF] = (uint8_t)(r << 1);                                    // D553-D558
  a = 0xE8;                                                        // D55A
  for (;;) {
    dp[0xE1] = a;                                                  // D55C
    while (x != dp[0xDB]) { b7f[B7_FIELD_HDMA_GRADIENT + 1 + x] = dp[0xE1]; b7f[B7_FIELD_HDMA_GRADIENT + x] = 0x01; x += 2; }   // D55E-D56E
    dp[0xDB] = (uint8_t)(dp[0xDB] + dp[0xDD]);                     // D570-D575
    a = (uint8_t)(dp[0xE1] - 1);                                   // D577-D57E
    if (a == 0xE0) break;
  }
  dp[0xDB] = (uint8_t)(dp[0xDB] + dp[0xDF]);                       // D580-D585
  while (x != dp[0xDB]) { b7f[B7_FIELD_HDMA_GRADIENT + 1 + x] = 0xE0; b7f[B7_FIELD_HDMA_GRADIENT + x] = 0x81; x += 2; }         // D587-D597
  dp[0xE1] = 0xE0;                                                 // D599-D59D
  for (;;) {
    dp[0xDB] = (uint8_t)(dp[0xDB] + dp[0xDD]);                     // D5B3-D5B8
    a = dp[0xE1];                                                  // D5BA-D5C1
    if (a == 0xE9) break;
    dp[0xE1] = ++a;                                                // D59F
    while (x != dp[0xDB]) { b7f[B7_FIELD_HDMA_GRADIENT + 1 + x] = dp[0xE1]; b7f[B7_FIELD_HDMA_GRADIENT + x] = 0x81; x += 2; }   // D5A1-D5B1
  }
  for (int i = 0; i < 0x100; i++) b7f[B7_FIELD_HDMA_GRADIENT_B + i] = b7f[B7_FIELD_HDMA_GRADIENT + i];                         // D5C3-D5CE MVN
}
// C0/A66B-A70F, the exit plane, the last leg of C0/A33B's map build: `$7E:7080` filled with $80, then each exit record
// ($E5:0000, seven bytes) stores its index into its cells -- the tile word & `$1E` and `+2`'s count: bit 7 clear a
// row of count + 1 (A6BE-A6DA, the column wraps inside the row), set a column of (count & 7F) + 1 (A6DC-A6FF).
// field_exit_scan_guard.md, "Source notes".
void fieldExitPlaneWram(uint8_t* s, int loc) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!s || !rom || loc < 0 || loc > 511) return;
  const long BASE = ROM_EXIT_PTRS;
  if (BASE + 1026 > rl) return;
  for (int row = 0; row < 0x40; row++) memset(s + FR_EXIT_PLANE + row * 0x100, 0x80, 0x40);   // A66B-A693
  int beg = FR(BASE + loc * 2) | (FR(BASE + loc * 2 + 1) << 8);                       // A695-A6A9 ($04, $56)
  int end = FR(BASE + loc * 2 + 2) | (FR(BASE + loc * 2 + 3) << 8);
  int mask = s[FR_MAP_MASK_X] | (s[FR_MAP_MASK_Y] << 8);
  uint8_t k = 0;                                                                        // A6AD STZ $54
  for (int off = beg; off < end; off += 7, k++) {                                       // A6AF CPX $56 / BCS
    long r = BASE + off;
    if (r + 3 > rl) break;
    int w = FR(r) | (FR(r + 1) << 8), cnt = FR(r + 2);
    int x = w & mask;                                                                   // A6C7 / A6E7 (16-bit)
    if (!(cnt & 0x80)) {                                                                // A6BC BMI
      for (int y = cnt;; y--) {
        s[FR_EXIT_PLANE + x] = k;                                                              // A6CE STA $7E7080,X
        if (!y) break;                                                                  // A6D2 CPY #0000 / BEQ
        x = (x & 0xFF00) | (((x + 1) & 0xFF) & s[FR_MAP_MASK_X]);                              // A6D8 INX / TXA / AND $1E / TAX
      }
    } else {
      for (int y = cnt & 0x7F;; y--) {
        s[FR_EXIT_PLANE + x] = k;                                                              // A6EE
        if (!y) break;
        x = (x + 0x100) & mask;                                                         // A6FA-A6FF, A6E7 AND $1E
      }
    }
  }
}
// C0/0112 / C0/0116, the location load's last two legs (C0/0100-0119, after C0/56D4 and before C0/008E's object init):
// FD/DE98 lays the animated tiles' records and tables, FD/E292 the colour animation's records 0-5. A load runs them
// (fieldLoad); the menu's reload does not, so the animations run on from the same values after a menu.
// disasm/notes/field_bg_anim.md.
void fieldBgAnimLoad(uint8_t* s, int loc, int frameNo) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!s || !rom) return;
  CtTileAnimLoad(s, rom, rl, loc);
  CtObjSlotLoad(s, rom, rl, loc);
  if (getenv("CT_TILEANIMTRACE")) {
    printf("tileanim load f%d loc %03X 051D=%02X 0153=%02X 05B0=", frameNo, loc, s[FR_TILEANIM_TICK], s[FR_HDMA_BUILD_FLAGS]);
    for (int k = 0; k < 15; k++) printf("%02X", s[FR_TILEANIM_REC + k]);
    printf(" 7F0400=");
    for (int k = 0; k < 16; k++) printf("%02X", s[B7_IMAGE(B7_TILEANIM_STEPS) + k]);
    printf("\n");
  }
}

// C0/28E1 at one of its sites: C0/286C's first JSR (a load's C0/2848; the menus' reload through C0/2824) and C0/18C4
// after a battle, each after a fresh map in WRAM. CT_DOORLIST=1 prints a line per call (field_door_list.md).
void fieldDoorListPrint(const uint8_t* s) {
  const uint8_t* w = s + B7_IMAGE(B7_OPENED_DOORS);   // $7F:1CC8 in the flat image
  printf(" list");
  if (w[1] & 0x80) printf(" -");
  for (int k = 0; k < 16 && !(w[k * 2 + 1] & 0x80); k++) printf(" %02X%02X", w[k * 2 + 1], w[k * 2]);
}

void fieldDoorListApply(CtWram* wram, const char* site, int frameNo) {
  int n = CtWramDoorListApply(wram);
  if (getenv("CT_DOORLIST")) {
    printf("doorlist: f%d C0/28E1 %s", frameNo, site);
    fieldDoorListPrint(CtWramSys(wram));
    printf(" reopened %d\n", n);
  }
}

// C0/2872 `JSR C0/6F79`: C0/286C frees the 30 OBJ slots $0B88-$0BA5 again (0x80 through the $2180 port) after every
// script's fn0 has run. The location load did it once already (C0/56B3, before them); the PC loaders' `STX $0B89` /
// `$0B8A` / `$0B8B` (C0/42C4, 4339, 43EC) and the monster loaders' claims (C0/47AC) land in between.
void fieldPassObjSlots(uint8_t* s) {
  if (s) memset(s + FV_OBJ_SLOT_OWNER, 0x80, 0x1E);         // 6F8D LDX #1E / 6F8F LDA #80 / STA $2180 / DEX / BNE
}

// C0/A33B, the location's map into WRAM: `JSL C3/0002` lays the image at $7E:B500, C0/A36A-A4FD decodes its six header bytes
// from there, C0/7399 the masks and bounds, C0/A521 the cells and C0/A66B the exit plane. The location load (C0/0106), the
// menus' reload (C0/01CF) and a fight's return (C0/0316) each run all of it, so each writes over what the location's scripts
// put in the same cells: op F1's colour math ($0BE0), op 29's detached BG3 ($1D35 / $1D36). battle_forest_return.md.
// Its two halves, for the return that runs all at once (fieldBattleResume): `part` 1 the header's decode, with the masks and
// the bounds; 2 the image, the cells and the exit plane; 3 the routine.
void fieldMapBuildA33B(uint8_t* s, int loc) { fieldMapBuildPart(s, loc, 3); }

static void fieldMapHeaderA36A(uint8_t* s, int loc, const uint8_t* rimg, long rl, const uint8_t* h);
void fieldMapBuildPart(uint8_t* s, int loc, int part) {
  long rl = 0; const uint8_t* rimg = CtBattleRom(&rl);
  if (!s || !rimg) return;
  if (part & 2) {
    g_ctLzMapVouch = g_ctMapVouch; g_ctLzMapImageHook = fieldLzImageKnown;
    int ok = ct_lz_map_to_wram(rimg, (size_t)rl, loc, s);                       // the image, and C0/A521's cells
    g_ctLzMapVouch = NULL; g_ctLzMapImageHook = NULL;
    if (!ok) return;
    if (part & 1) fieldMapHeaderA36A(s, loc, rimg, rl, s + FR_MAP_IMAGE);
    fieldExitPlaneWram(s, loc);                                                // A503 JSR C0/A66B
  } else {
    uint8_t h[6];
    for (int i = 0; i < 6; i++) { int b = ct_lz_map_header_byte(rimg, (size_t)rl, loc, i); if (b < 0) return; h[i] = (uint8_t)b; }
    fieldMapHeaderA36A(s, loc, rimg, rl, h);
  }
}

static void fieldMapHeaderA36A(uint8_t* s, int loc, const uint8_t* rimg, long rl, const uint8_t* h) {
  s[FR_MAP_BG1_WIDTH + 1] = s[FR_MAP_BG1_HEIGHT + 1] = s[FR_MAP_BG2_WIDTH + 1] =
    s[FR_MAP_BG2_HEIGHT + 1] = s[FR_MAP_BG3_WIDTH + 1] = s[FR_MAP_BG3_HEIGHT + 1] = 0;   // A373-A382
  s[FR_MAP_BG3_WIDTH] = (uint8_t)(((h[1] & 0x03) + 1) << 4);                   // A3C1-A3CA
  s[FR_MAP_BG3_HEIGHT] = (uint8_t)(((h[1] & 0x0C) + 4) << 2);                  // A3CD-A3D6
  s[FR_MAP_BG1_WIDTH] = (uint8_t)(((h[0] & 0x03) + 1) << 4);                   // A3D9-A3E6
  s[FR_MAP_BG1_HEIGHT] = (uint8_t)(((h[0] & 0x0C) + 4) << 2);                  // A3E9-A3F2
  s[FR_MAP_BG2_WIDTH] = (uint8_t)((h[0] & 0x30) + 0x10);                       // A3F5-A3FC
  s[FR_MAP_BG2_HEIGHT] = (uint8_t)(((h[0] & 0xC0) >> 2) + 0x10);               // A3FF-A408
  s[FR_MAP_CGADSUB] = s[FR_CGADSUB_SHADOW] = h[5];                             // A40B-A412: the colour math (CGADSUB)
  uint8_t d7 = (uint8_t)((h[4] & 0x07) | ((h[4] & 0x08) << 1));                // A41B-A426
  uint8_t d8 = (uint8_t)(((h[4] & 0x70) >> 4) | ((h[4] & 0x80) >> 3));         // A436-A449
  if (s[FR_NO_BG3_TILESET]) { d7 &= 0x13; d8 &= 0x13; }                        // A429-A433 / A44C-A456
  s[FR_TM_SHADOW] = d7; s[FR_TS_SHADOW] = d8;
  CtWramLayerScrollDecode(s, h[1], h[2], h[3]);                                // A385-A3BF, A459-A4FB: $0BC9 / $0BCA, $1D35-$1D3A
  // C0/7399: each layer size's tile mask, $1D1E-$1D23, which C0/ACFD's cell (`AND $1D1E`), C0/9AA1 and C0/9D35 index the
  // property planes with...
  static const int size[6] = { FR_MAP_BG1_WIDTH, FR_MAP_BG1_HEIGHT, FR_MAP_BG2_WIDTH, FR_MAP_BG2_HEIGHT, FR_MAP_BG3_WIDTH, FR_MAP_BG3_HEIGHT };
  for (int k = 0; k < 6; k++) {
    int v = s[size[k]];
    s[FR_MAP_MASK_X + k] = (uint8_t)((v == 0x40 || v == 0x30) ? 0x3F : (v == 0x20) ? 0x1F : 0x0F);
  }
  // ...and its tail C0/7477-74A5: the scroll mask's bounds in 16-px tiles, the location record's bytes 10-13 as they are; bit
  // 7 of byte 10 selects the whole map (the camera law C0/7506 / 7553 and the edge tests C0/9175, C0/99DE read them).
  const long rec = ROM_LOCATION_RECS + (long)loc * 14;
  uint8_t b10 = CtRomByte(rimg, rl, rec + 10);
  int whole = (b10 & 0x80) != 0;                                               // 747E BMI
  s[FR_SCROLL_BOUND_LEFT] = whole ? 0 : b10;
  s[FR_SCROLL_BOUND_TOP] = whole ? 0 : CtRomByte(rimg, rl, rec + 11);
  s[FR_SCROLL_BOUND_RIGHT] = whole ? (uint8_t)(s[FR_MAP_BG1_WIDTH] - 1) : CtRomByte(rimg, rl, rec + 12);
  s[FR_SCROLL_BOUND_BOTTOM] = whole ? (uint8_t)(s[FR_MAP_BG1_HEIGHT] - 1) : CtRomByte(rimg, rl, rec + 13);
}
// ---- The picture follows the ROM's tilemap uploads, not the WRAM map (disasm/notes/field_tile_copy_e4.md) ----
// Op 0xE4 (C0/3D97) schedules no upload; the VRAM changes with the load's fill (C0/0A50), op 0xE5's rebuild
// (C0/179A), the streamer's edges (C0/93E1 -> C0/979B-9918, C0/EB91) and the door / chest handlers.
// fieldPicWindow: the layer's streamed window (chips, inclusive) from the field page `pg` and its map's chip masks
// ($1D1E.. are metatile masks: C0/7612 `LSR / AND $1E`); 0 = built from the map (`$1D35` bit 1 / 2), never streamed.
// field_bg_tilemap.md, "Source notes".
int fieldPicWindow(const uint8_t* pg, int L, int win[4], int* cmx, int* cmy) {
  *cmx = (pg[FR_MAP_MASK_X + L * 2] << 1) | 1; *cmy = (pg[FR_MAP_MASK_Y + L * 2] << 1) | 1;
  if (L && (pg[FR_LAYER_MAP_BUILT] & (L == 1 ? 0x02 : 0x04))) return 0;
  int b = (L == 1 && (pg[FR_BG2_HALF_CAMERA] & 0x80)) ? FV_BG2_HALF_CAM_LEFT : FR_CAM_LEFT;          // C0/8385 / 8405 / 8285 / 8305: $12-$18
  win[0] = pg[b]; win[1] = pg[b + 4]; win[2] = pg[b + 2]; win[3] = pg[b + 6];
  return 1;
}

// FD/E39C from a caller other than the VM pass (the fades' C0/0CE1 / C0/00E6): the whole table, colour modes on.
void fieldColourRecords(uint8_t* w) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  CtObjSlotIo io = { w, NULL, NULL, NULL, 0, 1, rom, rl };
  CtObjSlotService(&io);
}
// C0/EC60's head, `LDA $0158 / INC A / AND #83FF / STA $0158`: the field frame's wait counts the lead's idle frames. The
// main loop's call is in the frame loop below; the menu's two field loops (the fade before it, the resume) call it too.
void fieldWaitEC60(uint8_t* w) {
  if (!w) return;
  int c = ((w[BR_FIELD_IDLE_COUNTER] | (w[BR_FIELD_IDLE_COUNTER + 1] << 8)) + 1) & 0x83FF;
  w[BR_FIELD_IDLE_COUNTER] = (uint8_t)c; w[BR_FIELD_IDLE_COUNTER + 1] = (uint8_t)(c >> 8);
}
void CtActorScreenCoords(const uint8_t* r, int idx, int* outScreenX, int* outScreenY) {
  int camX = (r[FR_CAM_LEFT] << 3) + (r[BR_FIELD_SCROLL_COUNTERS] & 7);          // X: tile scroll * 8 + fine scroll
  int camY = (r[FR_CAM_TOP] << 3) + (r[BR_FIELD_SCROLL_COUNTERS + 2] & 7);          // Y
  int wX = r[MR_FIELD_OBJ_X + idx] | (r[MR_FIELD_OBJ_X + 1 + idx] << 8);       // actor world X (sub-pixel)
  int wY = r[MR_FIELD_OBJ_Y + idx] | (r[MR_FIELD_OBJ_Y + 1 + idx] << 8);
  *outScreenX = ((wX >> 4) - camX) & 0x1FF;               // >> 4 = sub-pixel -> pixel, minus camera
  *outScreenY = ((wY >> 4) - camY) & 0x1FF;
}

// The bytes of the WRAM map's page ($7E:3000-$7FFF) the port vouches for (room_bg.c g_ctMapVouch, which bgRec reads for a
// cell outside its layer's own map): none once another program has had the RAM.
// ...and move.c's provenance of $7E:C800-$DFFF (the column tails, CtVmBgWramMark): the same writers the port does not
// follow -- a fight (the boot), a menu (the open), the overworld, a stage -- leave it not known; the load's packets and
// map image, and a seed, make it known again.
void fieldMapVouchForget(void) { memset(g_ctMapVouch, 0, sizeof g_ctMapVouch); CtVmBgWramMark(0xC800, 0xE000, 0); }
int fieldPaletteText(uint8_t* s) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!s) return 0;
  { long t = ROM_WINDOW_COLOURS + (long)(s[BR_CONFIG_CURSOR_MEMORY] & 7) * 16 + 2;                       // 70E9-7107
    const uint8_t* src = CtRomPtr(rom, rl, t, 0x1E);
    if (!src) return 0;
    memcpy(s + BR_CGRAM_BASE + 2, src, 0x1E); }
  s[BR_CGRAM_BASE + 0x12] = 0x63; s[BR_CGRAM_BASE + 0x13] = 0x0C; s[BR_CGRAM_BASE + 0x14] = 0xC6; s[BR_CGRAM_BASE + 0x15] = 0x18; s[BR_CGRAM_BASE + 0x16] = 0x9C; s[BR_CGRAM_BASE + 0x17] = 0x73;   // 7108-7119
  memcpy(s + BR_CGRAM_LIVE, s + BR_CGRAM_BASE, 0x200);                         // 711D-712A: `LDA #01FF / MVN $7E,$7E`, the whole page (the OBJ rows carry C2/834D's weapon colours)
  return 1;
}

void fieldMapHeaderStage(uint8_t* s, int loc, const uint8_t* hand) {
  long rl = 0; const uint8_t* rimg = CtBattleRom(&rl);
  fieldPaletteRows(s, loc);                                                    // C0/7084 (C0/70E9 is C0/286C's)
  if (rimg) {
    ct_lz_load_tiles(rimg, (size_t)rl, loc, (uint8_t*)g_fieldVram);          // C0/0960 / C0/6D2F / C0/6DCF -> C0/2DC8
    // C0/6DCF's FF arm: `LDX $FE / LDA $F60002,X / CMP #FF / BEQ 6E22` -> 6E22 `LDA #01 / STA $BB`: a location with no
    // BG3 tileset (record byte +2 = FF) sets $01BB, which C0/0BE8 cleared at the load's init (ct_vm.c memLoadInit0B86).
    // Readers: C0/A429 / A44C below (`AND #13` on $0BD7/$0BD8, copied to $2C66/$2C67 by C0/0691 for CD/0453's bit-2
    // test), C0/0A14 and the BG3 tilemap gate.
    if (s && CtRomByte(rimg, rl, ROM_LOCATION_RECS + (long)loc * 14 + 2) == 0xFF) s[FR_NO_BG3_TILESET] = 1;   // (the record: romview.h)
    if (s) fieldTilePacketsWram(rimg, rl, loc, s);                             // C0/6D2F's scratch, $7E:3000
    if (s) ct_lz_load_anim_tiles(rimg, (size_t)rl, loc, s);                    // C0/6D65 / 6D97: packets 6-7 -> $7F:6000 / 7000
    if (s && ct_lz_load_bg3_chars(rimg, (size_t)rl, loc, s)) {                 // C0/6DCF -> $7F:5080 -> VRAM $5000, $1000 bytes:
      for (int k = 0; k < 0x800; k++)                                          //   past the file, what that WRAM held
        g_fieldVram[CT_VRAM_BG3_CHARS + k] = (uint16_t)(s[FV_BG3_CHARS_STAGE + 2 * k] | (s[FV_BG3_CHARS_STAGE + 1 + 2 * k] << 8));
      if (hand) {                                                          // C0/289E -> 6F5E: the hand's four, $FF:9260
        for (int k = 0; k < 0x20; k++) g_fieldVram[CT_VRAM_BG3_HAND + k] = (uint16_t)(hand[2 * k] | (hand[2 * k + 1] << 8));
      }
      fieldLowKnown(CT_VRAM_BG3_CHARS, 0x800, 1);
    }
    fieldMapBuildA33B(s, loc);                                                 // C0/A33B: the map at $7E:3000..30C0/7000 and its header
    if (s) ct_lz_load_assembly(rimg, (size_t)rl, loc, s + FR_BG12_METATILES);   // C0/09DD -> $7E:B000, kept when FF: after
    if (s) ct_lz_load_assembly3(rimg, (size_t)rl, loc, s + FR_BG3_METATILES);   // C0/0A14 -> $7E:C000 (the BG3 assembly)
                                                                                 //   the race 1B1's fill reads the credits'
                                                                                 //   text the race program left there
    g_fieldVramFillPending = 1;
  }
}
// The entry's tilemap fill, C0/0A73-0AF9 (after the object pass C0/5709-58AA and the camera entry C0/74A6), from the map in
// WRAM, and C0/286C's tail: the HDMA tables' records (FD/C124).
void roomEntryFill(uint8_t* w7) {
  const uint8_t* const s7 = w7;
  // C0/0A73-0A93 (D = $1D00): the tilemaps' VRAM words and the BGnSC size bytes the HDMA records OR in (FD/C129-C147).
  w7[FR_TILEMAP_VRAM_ADDR] = 0x00; w7[FR_TILEMAP_VRAM_ADDR + 1] = 0x60;                  // 0A73 LDX #6000 / STX $1D7C   BG1
  w7[FR_TILEMAP_VRAM_ADDR + 2] = 0x00; w7[FR_TILEMAP_VRAM_ADDR + 3] = 0x68;                  // 0A79 LDX #6800 / STX $1D7E   BG2
  w7[FR_TILEMAP_VRAM_ADDR + 4] = 0x00; w7[FR_TILEMAP_VRAM_ADDR + 5] = 0x70;                  // 0A7F LDX #7000 / STX $1D80   BG3
  w7[FR_TILEMAP_VRAM_BACK] = 0x00; w7[FR_TILEMAP_VRAM_BACK + 1] = 0x78;                  // 0A85 LDX #7800 / STX $1D82   the back buffer (style 3)
  w7[FR_TILEMAP_SIZE_BITS] = w7[FR_TILEMAP_SIZE_BITS + 1] = w7[FR_TILEMAP_SIZE_BITS + 2] = 0x01;           // 0A8B-0A93 LDA #01: 64x32 each
  // C0/0A96-0AF3, the ROM's own fill from the WRAM map (room_bg.c CtVmBgEntryFill): each layer's 32x32 window at the
  // camera (both halves for a layer built from the map) through fieldVramSink, then C0/87F1's right columns.
  // C0/74C7-74D1, the tail of C0/74A6: `STZ $99 / STZ $9B / STZ $9D / BRL 7F9A` -- each tilemap's origin back at 0, 0.
  w7[FR_TILEMAP_ORIGIN] = w7[FR_TILEMAP_ORIGIN + 1] = w7[FR_TILEMAP_ORIGIN + 2] = w7[FR_TILEMAP_ORIGIN + 3] = w7[FR_TILEMAP_ORIGIN + 4] = w7[FR_TILEMAP_ORIGIN + 5] = 0;
  if (g_ringForeign) fieldRingForget(); g_ringForeign = 0;   // (whatever ran since the last fill -- the overworld, a stage, a
  CtVmBgEntryFill(w7);                                   //  fight's effects -- left its own words past this fill's halves)
  CtVmBgEdgeNmi(w7);                                     // the first NMI after it: C0/87F1's right columns ($1D7A), the flags spent
  if ((s7[FR_MAP_HAS_BG3] & 1) && !s7[FR_NO_BG3_TILESET]) g_bg3Plane = 0;    // C0/0AD8-0AF0: BG3's tilemap is the map's again (7F62 rewrites
                                                          //   only $7000 when $1D35 bit 2 is clear; the plane is one flag)
  if (s7[FR_BG3_SIZE_REQUEST]) w7[FR_TILEMAP_SIZE_BITS + 2] = s7[FR_BG3_SIZE_REQUEST];                // 0AF6 LDA $0BE9 / BEQ / STA $1D86: op 0x29's 1 (64x32) or 2 (32x64)
  // C0/286C's tail (no script between): C0/28A1 JSR C0/0B28 -> JSL FD/C124, the HDMA tables' records. `$7F:14F2 =
  // $1D81 | $1D86` (BG3SC, FD/C13F-C147), `$7F:1520 / 1521 = $0BD7 / $0BD8` (TM / TS, FD/C1AD-C1B8), channel 4's window
  // blocks `$1524` = 05 00 00 00 and `$1528` = 01 00 00 00, and the tail FD/D52D (fieldWindowGradientD52D).
  // textbox.md, "Source notes".
  w7[B7_IMAGE(B7_FIELD_HDMA_BGSC)] = (uint8_t)(s7[FR_TILEMAP_VRAM_ADDR + 1] | s7[FR_TILEMAP_SIZE_BITS]);            // C129-C131 BG1SC
  w7[B7_IMAGE(B7_FIELD_HDMA_BGSC) + 1] = (uint8_t)(s7[FR_TILEMAP_VRAM_ADDR + 3] | s7[FR_TILEMAP_SIZE_BITS + 1]);            // C134-C13C BG2SC
  w7[B7_IMAGE(B7_FIELD_HDMA_BGSC) + 2] = (uint8_t)(s7[FR_TILEMAP_VRAM_ADDR + 5] | s7[FR_TILEMAP_SIZE_BITS + 2]);            // C13F-C147 BG3SC
  w7[B7_IMAGE(B7_FIELD_HDMA_BGSC) + 3] = 0x00; w7[B7_IMAGE(B7_FIELD_HDMA_BOX_BGSC)] = 0x1C;                      // C14A-C151
  w7[B7_IMAGE(B7_FIELD_HDMA_BOX_BGSC) + 1] = (uint8_t)(s7[FR_TILEMAP_VRAM_ADDR + 3] | 0x01); w7[B7_IMAGE(B7_FIELD_HDMA_BOX_BGSC) + 2] = 0x1C; w7[B7_IMAGE(B7_FIELD_HDMA_BOX_BGSC) + 3] = 0x00;   // C154-C164
  { static const uint16_t W16[][2] = { { 0x14F8, 0x0000 }, { 0x14FA, 0x0037 }, { 0x14FC, 0x0000 }, { 0x14FE, 0xFFF1 },
                                       { 0x1500, 0x0000 }, { 0x1502, 0xFFBC }, { 0x1504, 0x0000 }, { 0x1506, 0xFF76 },
                                       { 0x1534, 0xFF00 }, { 0x1536, 0xFF00 } };          // C168-C1A0 (REP #20)
    for (size_t k = 0; k < sizeof W16 / sizeof W16[0]; k++) {
      w7[B7_IMAGE(W16[k][0])] = (uint8_t)W16[k][1]; w7[B7_IMAGE(W16[k][0]) + 1] = (uint8_t)(W16[k][1] >> 8); } }
  w7[B7_IMAGE(B7_FIELD_HDMA_BOX_END_MATH) + 1] = 0xE0; w7[B7_IMAGE(B7_FIELD_HDMA_BOX_END_MATH) + 3] = 0xE0;                      // C1A5-C1AA
  w7[B7_IMAGE(B7_FIELD_HDMA_TM)] = s7[FR_TM_SHADOW]; w7[B7_IMAGE(B7_FIELD_HDMA_TM) + 1] = s7[FR_TS_SHADOW];          // C1AD-C1B8 TM / TS
  w7[B7_IMAGE(B7_FIELD_HDMA_TM) + 2] = w7[B7_IMAGE(B7_FIELD_HDMA_TM) + 3] = 0x00;                            // C1BB-C1C0 TMW / TSW
  w7[B7_IMAGE(B7_FIELD_HDMA_BOX_TM)] = 0x05; w7[B7_IMAGE(B7_FIELD_HDMA_BOX_TM) + 1] = w7[B7_IMAGE(B7_FIELD_HDMA_BOX_TM) + 2] = w7[B7_IMAGE(B7_FIELD_HDMA_BOX_TM) + 3] = 0x00;   // C1C3-C1D2 the text's lines
  w7[B7_IMAGE(B7_FIELD_HDMA_BOX_EDGE_TM)] = 0x01; w7[B7_IMAGE(B7_FIELD_HDMA_BOX_EDGE_TM) + 1] = w7[B7_IMAGE(B7_FIELD_HDMA_BOX_EDGE_TM) + 2] = w7[B7_IMAGE(B7_FIELD_HDMA_BOX_EDGE_TM) + 3] = 0x00;  // C1D5-C1E4 the band's edges
  fieldWindowGradientD52D(w7);                               // C1E7-C1E9 `STZ $27 / JSR FD/D52D`
}
