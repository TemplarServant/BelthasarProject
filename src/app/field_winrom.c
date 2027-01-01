// The field window from the ROM (field_winrom.h): its tiles and map in the saved colour, and the NMI's map uploads.
// Moved out of field.c unchanged (docs/ROADMAP.md D8).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "rom_tables.h"
#include "battle.h"      // CtBattleRom
#include "romview.h"
#include "host_text.h"   // tbWinPx / tbWinH, g_winIdx
#include "field_winrom.h"
#include "field_ram.h"
#include "battle_ram.h"

uint8_t g_winRom[256 * 80 * 3];
int g_winRomColour = -1;
void fieldWindowFromRom(const uint8_t* s) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!s || !CtRomPtr(rom, rl, ROM_WINDOW_TILES, 8 * 0x280) || !CtRomPtr(rom, rl, ROM_WINDOW_COLOURS, 0x80)) return;   // no ROM: the lift stays
  int v = s[BR_CONFIG_CURSOR_MEMORY] & 7;
  if (v == g_winRomColour) return;
  uint16_t map[320]; fieldWin29F7(map);                           // C0/29F7
  const uint8_t* tl = CtRomPtr(rom, rl, ROM_WINDOW_TILES + (long)v * 0x280, 0x280);   // C0/6E5C's source
  const uint8_t* cw = CtRomPtr(rom, rl, ROM_WINDOW_COLOURS + (long)v * 16, 16);   // C0/70E9: colour p of row 0 = word p of the record
  for (int y = 0; y < 80; y++) {
    int ramp = (y >= 79) ? 0 : (y < 40) ? 8 - y / 5 : -((y - 40) / 5);
    for (int x = 0; x < 256; x++) {
      uint16_t e = map[(y >> 3) * 32 + (x >> 3)];
      int t = e & 0x3FF, k = (t >= 0x3FC) ? 16 + (t - 0x3FC) : t - 0xF0;
      int ty = (e & 0x8000) ? 7 - (y & 7) : (y & 7), tx = (e & 0x4000) ? 7 - (x & 7) : (x & 7), b = 7 - tx;
      const uint8_t* g = tl + k * 32 + ty * 2;
      int p = ((g[0] >> b) & 1) | (((g[1] >> b) & 1) << 1) | (((g[16] >> b) & 1) << 2) | (((g[17] >> b) & 1) << 3);
      g_winIdx[y * 256 + x] = (uint8_t)(p ? ((e >> 10) & 7) * 16 + p : 0);   // BG1, 4bpp: palette * 16 + colour
      int w = p ? (cw[2 * p] | (cw[2 * p + 1] << 8)) : 0;
      uint8_t* o = g_winRom + ((size_t)y * 256 + x) * 3;
      for (int c = 0; c < 3; c++) {
        int c5 = ((w >> (5 * c)) & 31) + ramp;
        c5 = c5 < 0 ? 0 : c5 > 31 ? 31 : c5;
        o[c] = (uint8_t)((c5 << 3) | (c5 >> 2));
      }
    }
  }
  tbWinPx = g_winRom; tbWinH = 80; g_winRomColour = v; g_winIdxOk = 1;
}
