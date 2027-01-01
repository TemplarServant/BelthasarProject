// sheet.c - a sprite sheet's frames as the ROM packs them. See sheet.h.
#include "sheet.h"
#include <string.h>

enum { SHEET_TILES = 4 + 48 };                             // (after the header and the palette)

// The frame's chips (8 bytes a unit) and, after them, its units' offsets; NULL where the sheet has no such frame.
static const uint8_t* sheetFrame(const uint8_t* blob, uint32_t len, int frame, int* units, int* ntiles) {
  static const int UNITS[4] = { 4, 8, 12, 24 };
  if (!blob || len < SHEET_TILES) return NULL;
  *units = UNITS[blob[0] & 3]; *ntiles = blob[2] | (blob[3] << 8);
  const uint32_t frames = SHEET_TILES + (uint32_t)*ntiles * 64, framesz = (uint32_t)*units * 10;
  if (frame < 0 || frame >= blob[1] || len < frames + framesz * (uint32_t)(frame + 1)) return NULL;
  return blob + frames + (uint32_t)frame * framesz;
}

int ctSheetFrames(const uint8_t* blob, uint32_t len) { return blob && len >= SHEET_TILES ? blob[1] : 0; }
int ctSheetWeapon(const uint8_t* blob, uint32_t len) {
  if (!blob || len < SHEET_TILES) return 0;
  const uint32_t end = SHEET_TILES + (uint32_t)(blob[2] | (blob[3] << 8)) * 64;
  for (uint32_t i = SHEET_TILES; i < end && i < len; i++) if (blob[i] > 12) return 1;
  return 0;
}

int ctSheetUnitPixels(const uint8_t* blob, uint32_t len, int frame, int unit, uint8_t out[256]) {
  int units, ntiles;
  const uint8_t* f = sheetFrame(blob, len, frame, &units, &ntiles);
  memset(out, 0, 256);
  if (!f || unit < 0 || unit >= units) return 0;
  const uint8_t* chips = f + (uint32_t)unit * 8;
  for (int q = 0; q < 4; q++) {                            // TL, TR, BL, BR
    const int chip = chips[q * 2] | (chips[q * 2 + 1] << 8), src = chip & 0x7FF;
    if (src >= ntiles) continue;
    const uint8_t* t = blob + SHEET_TILES + (uint32_t)src * 64;
    for (int y = 0; y < 8; y++)
      for (int x = 0; x < 8; x++)
        out[((q >> 1) * 8 + y) * 16 + (q & 1) * 8 + x] = t[y * 8 + ((chip & 0x4000) ? 7 - x : x)];   // (the ROM flips on
                                                           //  bit 14 alone, C0/CC5F: bit 15, set in some frames, it never reads)
  }
  return units;
}

int ctSheetFrameBox(const uint8_t* blob, uint32_t len, int frame, int box[4], uint8_t at[CT_SHEET_UNITS][2]) {
  int units, ntiles, x0 = 127, y0 = 127, x1 = -128, y1 = -128;
  const uint8_t* f = sheetFrame(blob, len, frame, &units, &ntiles);
  if (!f) return 0;
  const int8_t* off = (const int8_t*)f + units * 8;
  for (int u = 0; u < units; u++) {
    const int x = off[u * 2], y = off[u * 2 + 1];
    if (x < x0) x0 = x; if (x > x1) x1 = x;
    if (y < y0) y0 = y; if (y > y1) y1 = y;
  }
  for (int u = 0; u < units; u++) { at[u][0] = (uint8_t)(off[u * 2] - x0); at[u][1] = (uint8_t)(off[u * 2 + 1] - y0); }
  box[0] = x0; box[1] = y0; box[2] = x1 - x0 + 16; box[3] = y1 - y0 + 16;
  return units;
}

int ctSheetUnitHalf(const uint8_t* blob, int unit, int y) {
  const int size = blob[0] & 3;
  return size == 3 ? 2 : size ? unit >= 4 : (uint8_t)y >= 0xE8;
}
