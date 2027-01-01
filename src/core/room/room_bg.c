// room_bg.c - the room's background tilemaps: built whole, and their edges as the camera moves.
#include <string.h>      // memcpy (CtVmMoveStatics)
#include "battle_ram.h"
#include "field_ram.h"
#include "menu_ram.h"
#include "map_known.h"
#include "move_priv.h"

// C0/75A0 -- the caption buffer's fill: seven MVNs in a doubling ladder, 0x20 bytes from $D2:0000 into $7E:C800, then
// each block copied onto its own tail (0x20, 0x40, 0x80, 0x100, 0x200, 0x400) until $C800-$CFFF are covered. $D2:0000-001F
// is thirty-two zero bytes, so this is a 2048-byte zero fill, read from that source.

// ============================================================================================================
// The field's BG tilemaps in VRAM: the entry's fill and the camera's edge streamer
// (disasm/notes/field_bg_tilemap.md sec. 7)
// ============================================================================================================
// The entry fills a 32x32 window at the camera (C0/75E9 / 78EC / 7CB5, DMA'd by C0/7F62); then each layer crossing an
// 8-pixel boundary gets one row or column built from the WRAM map and DMA'd at the next NMI into its own ring
// ($1D99-$1D9E), the map cells being the camera window's. D = $1D00 (`d`; DPG() is a name's place in it); the scratch and the $74-$F7 cells
// are listed in the note.
#define DPG(cell) ((cell) - MR_FIELD_WINDOW_PAGE)         // a named cell's place in the direct page $1D00
// The scratch of the builders (C0/7612 ..) and of C0/7F9A, by what it holds; the lead's step uses the same bytes (FR_PROBE_*).
enum {
  TMP_BUILD_META_COL     = 0x1D52,   // the metatile column: the chip column / 2 under the layer's mask (C0/7612's head)
  TMP_BUILD_META_ROW     = 0x1D54,   // the metatile row: the chip row / 2 under the mask
  TMP_BUILD_CHIP_COL     = 0x1D58,   // the first chip column (a column's: the column)
  TMP_BUILD_CHIP_ROW     = 0x1D5A,   // the chip row (a column's: the first)
  TMP_BUILD_METATILES    = 0x1D5C,   // the metatiles left to write (`DEC $5C`)
  TMP_BUILD_ROWS_LEFT    = 0x1D5E,   // the chip rows left of a whole tilemap, from 20 (C0/75F8, 7915, 7CCD)
  TMP_ADDR_ROW_WORDS     = 0x1D52,   // word: the tilemap row * 20 (C0/8145, 81A9, 81E0, 8220)
  TMP_ADDR_COL           = 0x1D62,   // word: the tilemap column, 0..3F (C0/813D, 81A1, 81D6, 8218)
  TMP_ADDR_ROW           = 0x1D64,   // word: the tilemap row (C0/81D9)
  TMP_ADDR_BYTES1        = 0x1D6C,   // word: the first run's bytes, words until they are doubled (C0/815F, 818A; 820A, 8215)
  TMP_ADDR_BYTES2        = 0x1D6E,   // word: the second run's (C0/8188, 819A, 8213)
  TMP_ADDR_BYTES3        = 0x1D6A,   // word: the third run's, 2 or 0 (C0/818F, 819E)
  TMP_ADDR_RUN3          = 0x1D5E,   // word: where the third run goes, from the tilemap's start (C0/8196)
};
uint8_t* gBgW;                                    // $2180's cursor ($2181-$2183 = the buffer, bank $7E)
int g_ctVramMapDma = 0;                                  // 1 while the sink is handed tilemap words built from the WRAM map,
                                                         //   2 for the words of a column's DMA past what its builder wrote
// A word read from a cell OUTSIDE the layer's own map ($0BCB-$0BD5, under a mask that reaches further, $1D1E..) is
// whatever earlier rooms left in $7E:3000 there, not the cartridge's in the port's WRAM: such words go to the image
// marked (g_ctVramMapDma 2), one flag a buffer word. field_bg_tilemap.md.
uint8_t gBgOut[FV_TILEMAP_STAGE_BYTES / 2];       // per word of $7E:C800-$DFFF
uint8_t gBgCellOut;                               // the cell bgRec last read is outside the layer's map
// Which words of $7E:C800-$DFFF the port's WRAM holds as the cartridge's (one flag a word; a static, since a CtScene
// member would break every saved state): 1 where the last writer was one the port follows, 0 where it was not (a
// fight, a menu, the overworld, a stage, the caption plane's C0/75A0 / C0/278F). A column's DMA ships 32 words, more
// than its builder wrote: the rest are known exactly when this flag says so. field_bg_tilemap.md.
uint8_t gBgKnownW[FV_TILEMAP_STAGE_BYTES / 2];
// A fight: the host forgets every word at the boot (fieldMapVouchForget) and keeps, at the ack, those the fight left as
// they were (the port's battle writes this RAM as the cartridge's does: CD/1052's fill, CD/107D's blocks).
// field_bg_tilemap.md.
static uint8_t gBgKnownFight[FV_TILEMAP_STAGE_BYTES / 2], gBgWramFight[FV_TILEMAP_STAGE_BYTES];
void CtVmBgKnownFightEnter(const uint8_t* r) { memcpy(gBgKnownFight, gBgKnownW, sizeof gBgKnownW); memcpy(gBgWramFight, r + FV_TILEMAP_STAGE, sizeof gBgWramFight); }
void CtVmBgKnownFightLeave(const uint8_t* r) {
  for (int i = 0; i < FV_TILEMAP_STAGE_BYTES / 2; i++)
    if (gBgKnownFight[i] && r[FV_TILEMAP_STAGE + i * 2] == gBgWramFight[i * 2] && r[FV_TILEMAP_STAGE + 1 + i * 2] == gBgWramFight[i * 2 + 1]) gBgKnownW[i] = 1;
  memset(gBgKnownFight, 0, sizeof gBgKnownFight);
}
void CtVmBgWramMark(int lo, int hi, int known) {                // bytes [lo, hi) of bank $7E: a word is marked known
  for (int a = FV_TILEMAP_STAGE; a < FV_TILEMAP_STAGE + FV_TILEMAP_STAGE_BYTES; a += 2) {                    //   when both its bytes are in the range, not known
    int in = a >= lo && a + 2 <= hi, touch = a + 2 > lo && a < hi;   //   when either is
    if (known ? in : touch) gBgKnownW[(a - FV_TILEMAP_STAGE) >> 1] = (uint8_t)(known != 0);
  }
}
// ...unless the host has seen every writer of that byte since a moment its WRAM was the cartridge's: one flag a byte of
// $7E:3000-$7FFF (the host fieldMapVouch*: a seed's whole image; the load's six character packets, which C0/6D2F
// decompresses to $7E:3000 one over the other before C0/A33B lays the map's own cells; the cells themselves -- and none
// after a fight, a menu, the overworld or a stage, which use that RAM for their own). All zero = no byte vouched for.
uint8_t g_ctMapVouch[FV_MAP_CELLS_BYTES];
static void bgPutW(const uint8_t* r, int a) {
  gBgOut[(gBgW - (r + FV_TILEMAP_STAGE)) >> 1] = gBgCellOut;
  gBgKnownW[(gBgW - (r + FV_TILEMAP_STAGE)) >> 1] = (uint8_t)!gBgCellOut;
  *gBgW++ = r[a]; *gBgW++ = r[a + 1];
}
// `bytes` of the buffer at $7E:<buf> to the VRAM word `word`, the marked words apart.
static void bgDma(const uint8_t* r, int word, int buf, int bytes) {
  const uint8_t* o = gBgOut + ((buf - FV_TILEMAP_STAGE) >> 1);
  for (int i = 0, n = bytes / 2; i < n; ) {
    int j = i + 1;
    while (j < n && o[j] == o[i]) j++;
    g_ctVramMapDma = o[i] ? 2 : 1;
    g_ctVramSink(word + i, r + buf + i * 2, (j - i) * 2);
    i = j;
  }
  g_ctVramMapDma = 1;
}
// A metatile's record: four words, TL TR BL BR. The cell is `$7E:3000,X` with X = row << 8 | col (XBA), the layer's
// plane +$00 / +$40 / +$80; BG1 and BG2 take a ninth bit from the plane at +$C0 (bit 0 / bit 1) and index $7E:B000,
// BG3 is eight bits (`AND #00FF`) into $7E:C000.
static int bgRec(const uint8_t* r, int L, int row, int col) {
  int X = ((row & 0xFF) << 8) | (col & 0xFF);
  gBgCellOut = (uint8_t)((col & 0xFF) >= r[FR_MAP_BG1_WIDTH + L * 4] || (row & 0xFF) >= r[FR_MAP_BG1_HEIGHT + L * 4]);
  if (gBgCellOut && X + 0xC0 < FV_MAP_CELLS_BYTES && g_ctMapVouch[X + L * 0x40] && (L == 2 || g_ctMapVouch[X + 0xC0])) gBgCellOut = 0;
  if (L == 0) return FR_BG12_METATILES + (((r[FR_TILE_PROP0 + X] & 1) << 8) | r[FR_MAP_BG1_CELLS + X]) * 8;
  if (L == 1) return FR_BG12_METATILES + ((((r[FR_TILE_PROP0 + X] >> 1) & 1) << 8) | r[FR_MAP_BG2_CELLS + X]) * 8;
  return FR_BG3_METATILES + r[FR_MAP_BG3_CELLS + X] * 8;
}
// C0/7612 (BG1) / C0/79CF (BG2) / C0/7D66 (BG3) -- one chip row: $5A the chip row, $58 the first chip column, $5C the
// metatiles, under the layer's masks ($1E,$1F / $20,$21 / $22,$23). From an odd column BG1 and BG2 end on the next
// metatile's RIGHT chip again (C0/76DB), BG3 goes on with all $5C metatiles (7DBB). field_bg_tilemap.md.
static void bgRow(uint8_t* r, int L) {
  uint8_t* d = r + MR_FIELD_WINDOW_PAGE;
  int mc = d[DPG(FR_MAP_MASK_X) + L * 2], mr = d[DPG(FR_MAP_MASK_Y) + L * 2];
  int bot = (d[DPG(TMP_BUILD_CHIP_ROW)] & 1) ? 4 : 0;
  d[DPG(TMP_BUILD_META_ROW)] = (uint8_t)((d[DPG(TMP_BUILD_CHIP_ROW)] >> 1) & mr);
  int odd = d[DPG(TMP_BUILD_CHIP_COL)] & 1;
  d[DPG(TMP_BUILD_META_COL)] = (uint8_t)((d[DPG(TMP_BUILD_CHIP_COL)] >> 1) & mc);
  if (odd) {
    bgPutW(r, bgRec(r, L, d[DPG(TMP_BUILD_META_ROW)], d[DPG(TMP_BUILD_META_COL)]) + bot + 2);
    if (L != 2) d[DPG(TMP_BUILD_METATILES)]--;                                           // 7690 / 7774 (BG3: none)
    d[DPG(TMP_BUILD_META_COL)] = (uint8_t)((d[DPG(TMP_BUILD_META_COL)] + 1) & mc);
  }
  for (;;) {
    int a = bgRec(r, L, d[DPG(TMP_BUILD_META_ROW)], d[DPG(TMP_BUILD_META_COL)]) + bot;
    bgPutW(r, a); bgPutW(r, a + 2);
    d[DPG(TMP_BUILD_META_COL)] = (uint8_t)((d[DPG(TMP_BUILD_META_COL)] + 1) & mc);
    if (--d[DPG(TMP_BUILD_METATILES)] == 0) break;
  }
  if (odd && L != 2) bgPutW(r, bgRec(r, L, d[DPG(TMP_BUILD_META_ROW)], d[DPG(TMP_BUILD_META_COL)]) + bot + 2);   // 76DB / 77BF
}
// C0/77E4 (BG1) / C0/7BA9 (BG2) / C0/7E60 (BG3) -- one chip column: $5A the first chip row, $58 the chip column, $5C
// the metatiles (top chip, bottom chip). From an odd row the first metatile's bottom chip comes first and all $5C
// metatiles follow (C0/787E `BRL ->77FE`): 2 x $5C + 1 words.
static void bgCol(uint8_t* r, int L) {
  uint8_t* d = r + MR_FIELD_WINDOW_PAGE;
  int mc = d[DPG(FR_MAP_MASK_X) + L * 2], mr = d[DPG(FR_MAP_MASK_Y) + L * 2];
  int right = (d[DPG(TMP_BUILD_CHIP_COL)] & 1) ? 2 : 0;
  d[DPG(TMP_BUILD_META_ROW)] = (uint8_t)((d[DPG(TMP_BUILD_CHIP_ROW)] >> 1) & mr);
  d[DPG(TMP_BUILD_META_COL)] = (uint8_t)((d[DPG(TMP_BUILD_CHIP_COL)] >> 1) & mc);
  if (d[DPG(TMP_BUILD_CHIP_ROW)] & 1) {
    bgPutW(r, bgRec(r, L, d[DPG(TMP_BUILD_META_ROW)], d[DPG(TMP_BUILD_META_COL)]) + 4 + right);
    d[DPG(TMP_BUILD_META_ROW)] = (uint8_t)((d[DPG(TMP_BUILD_META_ROW)] + 1) & mr);
  }
  for (;;) {
    int a = bgRec(r, L, d[DPG(TMP_BUILD_META_ROW)], d[DPG(TMP_BUILD_META_COL)]) + right;
    bgPutW(r, a); bgPutW(r, a + 4);
    if (--d[DPG(TMP_BUILD_METATILES)] == 0) break;
    d[DPG(TMP_BUILD_META_ROW)] = (uint8_t)((d[DPG(TMP_BUILD_META_ROW)] + 1) & mr);
  }
}
// The twelve edge builders, C0/8243-8442. A row is 18 metatiles from the chip left of the window, at the window's top
// ($0E) or bottom ($10) row; a column 15 metatiles from the chip row above the window, at its left ($0A) or right ($0C)
// column. BG2's half-camera twins (8285 / 8305 / 8385 / 8405) read its own window $12 / $14 / $16 / $18.
static void bgEdgeRow(uint8_t* r, int L, int up, int half) {
  uint8_t* d = r + MR_FIELD_WINDOW_PAGE;
  int own = (L == 1 && half);
  gBgW = r + FV_TILEMAP_STAGE + L * 0x800;
  d[DPG(TMP_BUILD_CHIP_COL)] = (uint8_t)(d[own ? DPG(FV_BG2_HALF_CAM_LEFT) : DPG(FR_CAM_LEFT)] - 1);
  d[DPG(TMP_BUILD_METATILES)] = 0x12;
  d[DPG(TMP_BUILD_CHIP_ROW)] = own ? d[up ? DPG(FV_BG2_HALF_CAM_TOP) : DPG(FV_BG2_HALF_CAM_BOTTOM)] : d[up ? DPG(FR_CAM_TOP) : DPG(FR_CAM_BOTTOM)];
  bgRow(r, L);
  d[up ? DPG(FR_EDGE_BUILT_UP) : DPG(FR_EDGE_BUILT_DOWN)] |= (uint8_t)(1 << L);
}
static void bgEdgeCol(uint8_t* r, int L, int left, int half) {
  uint8_t* d = r + MR_FIELD_WINDOW_PAGE;
  int own = (L == 1 && half);
  gBgW = r + FV_TILEMAP_STAGE + 0x80 + L * 0x800;
  d[DPG(TMP_BUILD_CHIP_COL)] = own ? d[left ? DPG(FV_BG2_HALF_CAM_LEFT) : DPG(FV_BG2_HALF_CAM_RIGHT)] : d[left ? DPG(FR_CAM_LEFT) : DPG(FR_CAM_RIGHT)];
  d[DPG(TMP_BUILD_METATILES)] = 0x0F;
  d[DPG(TMP_BUILD_CHIP_ROW)] = (uint8_t)(d[own ? DPG(FV_BG2_HALF_CAM_TOP) : DPG(FR_CAM_TOP)] - 1);
  bgCol(r, L);
  d[left ? DPG(FR_EDGE_BUILT_LEFT) : DPG(FR_EDGE_BUILT_RIGHT)] |= (uint8_t)(1 << L);
}

static int  bgG16(const uint8_t* d, int a) { return d[a] | (d[a + 1] << 8); }
static void bgP16(uint8_t* d, int a, int v) { d[a] = (uint8_t)v; d[a + 1] = (uint8_t)(v >> 8); }
// C0/7F9A -- where this tick's rows and columns go, for the three layers alike (A = 16 bits): 813D the row at the
// origin's row ($9F / $A1 / $A3, bytes $DB / $DD / $DF), 81A1 the same 28 rows down ($A5 / $A7 / $A9), 81D6 the column
// at the origin ($AB / $AD, $E1 / $E3), C0/8218 the same 32 columns on ($AF / $B1). field_bg_tilemap.md.
static void bgAddr(uint8_t* d, int org, int base, int up, int rowLen, int down, int left, int colLen, int right) {
  int bs = bgG16(d, base);
  // 7F9C-7FC9
  int row = bgG16(d, org + 1) & 0x1F, col = (bgG16(d, org) - 1) & 0x3F, X, Y;
  bgP16(d, DPG(TMP_ADDR_COL), col); bgP16(d, DPG(TMP_ADDR_ROW_WORDS), row << 5);
  if (col < 0x20) { X = col + (row << 5); Y = (row << 5) + 0x400; bgP16(d, DPG(TMP_ADDR_BYTES1), 0x20 - col); }
  else { X = col - 0x20 + (row << 5) + 0x400; Y = row << 5; bgP16(d, DPG(TMP_ADDR_BYTES1), 0x40 - col); }
  { int a = (0x22 - bgG16(d, DPG(TMP_ADDR_BYTES1))) & 0xFFFF;
    if (a >= 0x21) { bgP16(d, DPG(TMP_ADDR_BYTES2), 0x40); bgP16(d, DPG(TMP_ADDR_BYTES1), bgG16(d, DPG(TMP_ADDR_BYTES1)) << 1); bgP16(d, DPG(TMP_ADDR_BYTES3), 2); bgP16(d, DPG(TMP_ADDR_RUN3), X - 0x1F); }
    else { bgP16(d, DPG(TMP_ADDR_BYTES2), a << 1); bgP16(d, DPG(TMP_ADDR_BYTES1), bgG16(d, DPG(TMP_ADDR_BYTES1)) << 1); bgP16(d, DPG(TMP_ADDR_BYTES3), 0); } }
  bgP16(d, up, X + bs); bgP16(d, up + 2, Y + bs); bgP16(d, up + 4, bgG16(d, DPG(TMP_ADDR_RUN3)) + bs);
  bgP16(d, rowLen, bgG16(d, DPG(TMP_ADDR_BYTES1))); bgP16(d, rowLen + 2, bgG16(d, DPG(TMP_ADDR_BYTES2))); bgP16(d, rowLen + 4, bgG16(d, DPG(TMP_ADDR_BYTES3)));
  // 7FCB-7FE8
  { int a;
    row = (bgG16(d, org + 1) + 0x1C) & 0x1F;
    bgP16(d, DPG(TMP_ADDR_COL), col); bgP16(d, DPG(TMP_ADDR_ROW_WORDS), row << 5);
    if (col < 0x20) { X = col + (row << 5); a = (row << 5) + 0x400; }
    else { X = col - 0x20 + (row << 5) + 0x400; a = row << 5; }
    Y = X - 0x1F;
    bgP16(d, down + 2, a + bs); bgP16(d, down, X + bs); bgP16(d, down + 4, Y + bs); }
  // 7FEA-800C
  row = (bgG16(d, org + 1) - 1) & 0x1F; col = bgG16(d, org) & 0x3F;
  bgP16(d, DPG(TMP_ADDR_COL), col); bgP16(d, DPG(TMP_ADDR_ROW), row); bgP16(d, DPG(TMP_ADDR_ROW_WORDS), row << 5);
  if (col < 0x20) { X = col + (row << 5); Y = col; }
  else { X = col - 0x20 + (row << 5) + 0x400; Y = col + 0x3E0; }
  bgP16(d, DPG(TMP_ADDR_BYTES1), 0x20 - row); bgP16(d, DPG(TMP_ADDR_BYTES2), (0x20 - bgG16(d, DPG(TMP_ADDR_BYTES1))) << 1); bgP16(d, DPG(TMP_ADDR_BYTES1), bgG16(d, DPG(TMP_ADDR_BYTES1)) << 1);
  bgP16(d, left, X + bs); bgP16(d, left + 2, Y + bs);
  bgP16(d, colLen, bgG16(d, DPG(TMP_ADDR_BYTES1))); bgP16(d, colLen + 2, bgG16(d, DPG(TMP_ADDR_BYTES2)));
  // 800E-8024
  { int a;
    col = (bgG16(d, org) + 0x20) & 0x3F;
    bgP16(d, DPG(TMP_ADDR_COL), col); bgP16(d, DPG(TMP_ADDR_ROW_WORDS), row << 5);
    if (col < 0x20) { X = col + (row << 5); a = col; }
    else { X = col - 0x20 + (row << 5) + 0x400; a = col + 0x3E0; }
    bgP16(d, right + 2, a + bs); bgP16(d, right, X + bs); }
}
void CtVmBgAddr7F9A(uint8_t* r) {
  uint8_t* d = r + MR_FIELD_WINDOW_PAGE;
  bgAddr(d, DPG(FR_TILEMAP_ORIGIN), DPG(FR_TILEMAP_VRAM_ADDR), DPG(FR_EDGE_ROW_UP_WORD), DPG(FR_EDGE_ROW_BYTES), DPG(FR_EDGE_ROW_DOWN_WORD), DPG(FR_EDGE_COL_LEFT_WORD), DPG(FR_EDGE_COL_BYTES), DPG(FR_EDGE_COL_RIGHT_WORD));
  bgAddr(d, DPG(FR_TILEMAP_ORIGIN + 2), DPG(FR_TILEMAP_VRAM_ADDR + 2), DPG(FR_EDGE_ROW_UP_WORD + 0x14), DPG(FR_EDGE_ROW_BYTES + 0xA), DPG(FR_EDGE_ROW_DOWN_WORD + 0x14), DPG(FR_EDGE_COL_LEFT_WORD + 0x14), DPG(FR_EDGE_COL_BYTES + 0xA), DPG(FR_EDGE_COL_RIGHT_WORD + 0x14));
  bgAddr(d, DPG(FR_TILEMAP_ORIGIN + 4), DPG(FR_TILEMAP_VRAM_ADDR + 4), DPG(FR_EDGE_ROW_UP_WORD + 0x28), DPG(FR_EDGE_ROW_BYTES + 0x14), DPG(FR_EDGE_ROW_DOWN_WORD + 0x28), DPG(FR_EDGE_COL_LEFT_WORD + 0x28), DPG(FR_EDGE_COL_BYTES + 0x14), DPG(FR_EDGE_COL_RIGHT_WORD + 0x28));
}

// C0/9420-9448, the tail of the camera's commit (C0/93E1): the crossings the committers left in $74-$77 become rows and
// columns -- up (98C1), down (985F), left (97FD), right (979B); BG1, BG2, BG3 in each, the layer's origin stepped after
// its builder -- then C0/7F9A.
void CtVmBgEdgeStream(uint8_t* r) {
  uint8_t* d = r + MR_FIELD_WINDOW_PAGE;
  int half = (r[FR_BG2_HALF_CAMERA] & 0x80) != 0;
  d[DPG(FR_EDGE_BUILT_DOWN)] = d[DPG(FR_EDGE_BUILT_UP)] = d[DPG(FR_EDGE_BUILT_RIGHT)] = d[DPG(FR_EDGE_BUILT_LEFT)] = 0;
  for (int L = 0; L < 3; L++) if (d[DPG(FV_EDGE_CROSS_UP)] & (1 << L)) { bgEdgeRow(r, L, 1, half); d[DPG(FR_TILEMAP_ORIGIN + 1) + L * 2] = (uint8_t)((d[DPG(FR_TILEMAP_ORIGIN + 1) + L * 2] - 1) & 0x1F); }
  for (int L = 0; L < 3; L++) if (d[DPG(FV_EDGE_CROSS_DOWN)] & (1 << L)) { bgEdgeRow(r, L, 0, half); d[DPG(FR_TILEMAP_ORIGIN + 1) + L * 2] = (uint8_t)((d[DPG(FR_TILEMAP_ORIGIN + 1) + L * 2] + 1) & 0x1F); }
  for (int L = 0; L < 3; L++) if (d[DPG(FV_EDGE_CROSS_LEFT)] & (1 << L)) { bgEdgeCol(r, L, 1, half); d[DPG(FR_TILEMAP_ORIGIN) + L * 2] = (uint8_t)((d[DPG(FR_TILEMAP_ORIGIN) + L * 2] - 1) & 0x3F); }
  for (int L = 0; L < 3; L++) if (d[DPG(FV_EDGE_CROSS_RIGHT)] & (1 << L)) { bgEdgeCol(r, L, 0, half); d[DPG(FR_TILEMAP_ORIGIN) + L * 2] = (uint8_t)((d[DPG(FR_TILEMAP_ORIGIN) + L * 2] + 1) & 0x3F); }
  CtVmBgAddr7F9A(r);
}

// The NMI's twelve uploaders, C0/EB91-EC13 -> C0/8445..87BF: a row is up to three DMAs a word apart (VMAIN $80,
// C0/84A7), a column two DMAs 32 words apart (VMAIN $81, C0/86DD). A column's words past what its builder wrote, and
// any word the port does not vouch for (gBgKnownW), go to the image marked g_ctVramMapDma 2. field_bg_tilemap.md.
static void bgNmiRow(const uint8_t* r, const uint8_t* d, int buf, int len, int adr) {
  int n0 = bgG16(d, len), n1 = bgG16(d, len + 2), n2 = bgG16(d, len + 4);
  if (n0) bgDma(r, bgG16(d, adr), buf, n0);
  if (n1) bgDma(r, bgG16(d, adr + 2), buf + n0, n1);
  if (n2) bgDma(r, bgG16(d, adr + 4), buf + n0 + n1, n2);
}
static void bgNmiCol(const uint8_t* r, const uint8_t* d, int buf, int len, int adr) {
  int n0 = bgG16(d, len), n1 = bgG16(d, len + 2);
  const uint8_t* o = gBgKnownW + ((buf - FV_TILEMAP_STAGE) >> 1);
  for (int i = 0; i < n0 / 2; i++) {
    g_ctVramMapDma = o[i] ? 1 : 2;
    g_ctVramSink(bgG16(d, adr) + i * 32, r + buf + i * 2, 2);
  }
  for (int i = 0; i < n1 / 2; i++) {
    g_ctVramMapDma = o[n0 / 2 + i] ? 1 : 2;
    g_ctVramSink(bgG16(d, adr + 2) + i * 32, r + buf + n0 + i * 2, 2);
  }
  g_ctVramMapDma = 1;
}
// ...and the NMI's `EC03 REP #20 / EC05 STZ $78 / EC07 STZ $7A` after them: the four flag bytes are spent, so a later
// NMI does not send the buffers again (they are other builds' scratch by then: a style's C0/75E9 fills $7E:C800 whole).
void CtVmBgEdgeNmi(uint8_t* r) {
  uint8_t* d = r + MR_FIELD_WINDOW_PAGE;
  if (!g_ctVramSink) { d[DPG(FR_EDGE_BUILT_DOWN)] = d[DPG(FR_EDGE_BUILT_UP)] = d[DPG(FR_EDGE_BUILT_RIGHT)] = d[DPG(FR_EDGE_BUILT_LEFT)] = 0; return; }
  g_ctVramMapDma = 1;
  static const int rowLen[3] = { DPG(FR_EDGE_ROW_BYTES), DPG(FR_EDGE_ROW_BYTES + 0xA), DPG(FR_EDGE_ROW_BYTES + 0x14) },
                  dn[3] = { DPG(FR_EDGE_ROW_DOWN_WORD), DPG(FR_EDGE_ROW_DOWN_WORD + 0x14), DPG(FR_EDGE_ROW_DOWN_WORD + 0x28) },
                  up[3] = { DPG(FR_EDGE_ROW_UP_WORD), DPG(FR_EDGE_ROW_UP_WORD + 0x14), DPG(FR_EDGE_ROW_UP_WORD + 0x28) };
  static const int colLen[3] = { DPG(FR_EDGE_COL_BYTES), DPG(FR_EDGE_COL_BYTES + 0xA), DPG(FR_EDGE_COL_BYTES + 0x14) },
                  rt[3] = { DPG(FR_EDGE_COL_RIGHT_WORD), DPG(FR_EDGE_COL_RIGHT_WORD + 0x14), DPG(FR_EDGE_COL_RIGHT_WORD + 0x28) },
                  lf[3] = { DPG(FR_EDGE_COL_LEFT_WORD), DPG(FR_EDGE_COL_LEFT_WORD + 0x14), DPG(FR_EDGE_COL_LEFT_WORD + 0x28) };
  for (int L = 0; L < 3; L++) if (d[DPG(FR_EDGE_BUILT_DOWN)] & (1 << L)) bgNmiRow(r, d, FV_TILEMAP_STAGE + L * 0x800, rowLen[L], dn[L]);   // 8445 84C1 8523
  for (int L = 0; L < 3; L++) if (d[DPG(FR_EDGE_BUILT_UP)] & (1 << L)) bgNmiRow(r, d, FV_TILEMAP_STAGE + L * 0x800, rowLen[L], up[L]);   // 8585 85E7 8649
  for (int L = 0; L < 3; L++) if (d[DPG(FR_EDGE_BUILT_RIGHT)] & (1 << L)) bgNmiCol(r, d, FV_TILEMAP_STAGE + 0x80 + L * 0x800, colLen[L], rt[L]);   // 86AB 86F7 8729
  for (int L = 0; L < 3; L++) if (d[DPG(FR_EDGE_BUILT_LEFT)] & (1 << L)) bgNmiCol(r, d, FV_TILEMAP_STAGE + 0x80 + L * 0x800, colLen[L], lf[L]);   // 875B 878D 87BF
  g_ctVramMapDma = 0;
  d[DPG(FR_EDGE_BUILT_DOWN)] = d[DPG(FR_EDGE_BUILT_UP)] = d[DPG(FR_EDGE_BUILT_RIGHT)] = d[DPG(FR_EDGE_BUILT_LEFT)] = 0;                          // EC05 STZ $78 / EC07 STZ $7A (16 bits each)
}

// A layer's whole tilemap into $7E:C800: C0/75E9 (BG1), C0/78EC (BG2), C0/7CB5 (BG3): from the camera, 32 chip rows
// of 16 metatiles from the window's top-left ($0A, $0E); the half-camera BG2 (C0/792F) and the from-the-map arms
// ($1D35 bit 1 / 2) are in field_bg_tilemap.md. Returns the bytes the entry DMAs.
int CtVmBgBuildLayer(uint8_t* r, int L) {
  uint8_t* d = r + MR_FIELD_WINDOW_PAGE;
  gBgW = r + FV_TILEMAP_STAGE;
  if (L == 0 || !(d[DPG(FR_LAYER_MAP_BUILT)] & (1 << L))) {
    if (L == 1 && (r[FR_BG2_HALF_CAMERA] & 0x80)) {                               // 792F
      d[DPG(TMP_BUILD_CHIP_COL)] = d[DPG(FV_BG2_HALF_CAM_LEFT)]; d[DPG(TMP_BUILD_CHIP_ROW)] = d[DPG(FV_BG2_HALF_CAM_TOP)];
      for (;;) { d[DPG(TMP_BUILD_METATILES)] = 0x10; bgRow(r, L); d[DPG(TMP_BUILD_CHIP_COL)] = d[DPG(FV_BG2_HALF_CAM_LEFT)];
                 int a = (d[DPG(TMP_BUILD_CHIP_ROW)] + 1) & 0xFF; if (a > d[DPG(FV_BG2_HALF_CAM_BOTTOM)]) break; d[DPG(TMP_BUILD_CHIP_ROW)] = (uint8_t)a; }
      return 0x800;
    }
    d[DPG(TMP_BUILD_CHIP_ROW)] = d[DPG(FR_CAM_TOP)]; d[DPG(TMP_BUILD_ROWS_LEFT)] = 0x20;                                // 75F8 / 7915 / 7CCD
    do { d[DPG(TMP_BUILD_CHIP_COL)] = d[DPG(FR_CAM_LEFT)]; d[DPG(TMP_BUILD_METATILES)] = 0x10; bgRow(r, L); d[DPG(TMP_BUILD_CHIP_ROW)]++; } while (--d[DPG(TMP_BUILD_ROWS_LEFT)]);
    return 0x800;
  }
  int wide = r[L == 1 ? FR_MAP_BG2_WIDTH : FR_MAP_BG3_WIDTH] != 0x10, tall = r[L == 1 ? FR_MAP_BG2_HEIGHT : FR_MAP_BG3_HEIGHT] != 0x10;
  d[DPG(TMP_BUILD_CHIP_COL)] = 0;                                                       // 794E / 7CE7
  for (int a = 0;; ) { d[DPG(TMP_BUILD_CHIP_ROW)] = (uint8_t)a; d[DPG(TMP_BUILD_METATILES)] = 0x10; bgRow(r, L); d[DPG(TMP_BUILD_CHIP_COL)] = 0; a = d[DPG(TMP_BUILD_CHIP_ROW)] + 1; if (a > 0x1F) break; }
  if (wide) {                                                        // 7991 / 7D28
    d[DPG(TMP_BUILD_CHIP_COL)] = 0x20;
    for (int a = 0;; ) { d[DPG(TMP_BUILD_CHIP_ROW)] = (uint8_t)a; d[DPG(TMP_BUILD_METATILES)] = 0x10; bgRow(r, L); d[DPG(TMP_BUILD_CHIP_COL)] = 0x20; a = d[DPG(TMP_BUILD_CHIP_ROW)] + 1; if (a > 0x1F) break; }
  } else if (tall) {                                                 // 79AE / 7D45
    d[DPG(TMP_BUILD_CHIP_COL)] = 0;
    for (int a = 0x20;; ) { d[DPG(TMP_BUILD_CHIP_ROW)] = (uint8_t)a; d[DPG(TMP_BUILD_METATILES)] = 0x10; bgRow(r, L); d[DPG(TMP_BUILD_CHIP_COL)] = 0; a = d[DPG(TMP_BUILD_CHIP_ROW)] + 1; if (a > 0x3F) break; }
    d[L == 1 ? DPG(FR_TILEMAP_SIZE_BITS + 1) : DPG(FR_TILEMAP_SIZE_BITS + 2)] = 0x02;
  } else {                                                           // 7976 / 7D0D
    d[DPG(TMP_BUILD_CHIP_COL)] = 0;
    for (int a = 0;; ) { d[DPG(TMP_BUILD_CHIP_ROW)] = (uint8_t)a; d[DPG(TMP_BUILD_METATILES)] = 0x10; bgRow(r, L); d[DPG(TMP_BUILD_CHIP_COL)] = 0; a = d[DPG(TMP_BUILD_CHIP_ROW)] + 1; if (a > 0x1F) break; }
  }
  return 0x1000;
}
// C0/7F62 (`$0800` bytes) / C0/7F77 (`$1000`): the layer CtVmBgBuildLayer just built, $7E:C800 on, to the VRAM word
// `word` -- the entry's fill and the NMI's `$46` arms (a style's tilemap).
void CtVmBgTilemapDma(const uint8_t* r, int word, int bytes) {
  if (!g_ctVramSink) return;
  bgDma(r, word, FV_TILEMAP_STAGE, bytes);
  g_ctVramMapDma = 0;
}
// C0/87F1: the right edge's columns for the layers that follow the camera, and C0/7F9A -- the entry's last step (and
// op 0xE5's styles'), so the first NMI lays the 33rd column down beside the window.
void CtVmBgRightCols87F1(uint8_t* r) {
  uint8_t* d = r + MR_FIELD_WINDOW_PAGE;
  bgEdgeCol(r, 0, 0, 0);
  if (!(d[DPG(FR_LAYER_MAP_BUILT)] & 0x02)) bgEdgeCol(r, 1, 0, (r[FR_BG2_HALF_CAMERA] & 0x80) != 0);
  if (!(d[DPG(FR_LAYER_MAP_BUILT)] & 0x04)) bgEdgeCol(r, 2, 0, 0);
  CtVmBgAddr7F9A(r);
}
// C0/0A96-0AF3, the entry: BG1 (one half, C0/7F62), BG2 (both halves when it is built from the map, C0/7F77), BG3 when
// the room has one and no stage holds it (`$0BCA & 1`, `$01BB == 0`), each into the tilemap its word names
// ($1D7C / $1D7E / $1D80), then C0/87F1.
void CtVmBgEntryFill(uint8_t* r) {
  uint8_t* d = r + MR_FIELD_WINDOW_PAGE;
  int n = CtVmBgBuildLayer(r, 0);
  CtVmBgTilemapDma(r, bgG16(d, DPG(FR_TILEMAP_VRAM_ADDR)), n);
  n = CtVmBgBuildLayer(r, 1);
  CtVmBgTilemapDma(r, bgG16(d, DPG(FR_TILEMAP_VRAM_ADDR + 2)), n);
  if ((r[FR_MAP_HAS_BG3] & 1) && !r[FR_NO_BG3_TILESET]) {
    n = CtVmBgBuildLayer(r, 2);
    CtVmBgTilemapDma(r, bgG16(d, DPG(FR_TILEMAP_VRAM_ADDR + 4)), n);
  }
  CtVmBgRightCols87F1(r);
}
