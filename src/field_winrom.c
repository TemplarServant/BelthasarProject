// The field window from the ROM (field_winrom.h): its tiles and map in the saved colour, and the NMI's map uploads.
// Moved out of field.c unchanged (docs/ROADMAP.md D8).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "scene.h"
#include "assets.h"
#include "ct_vm.h"
#include "battle.h"      // CtBattleRom
#include "romview.h"
#include "motion.h"
#include "audio.h"
#include "field_host.h"
#include "host_text.h"   // tbWinPx / tbWinH / tbWinGen, g_winIdx
#include "field_winrom.h"
#include "field_ram.h"
#include "battle_ram.h"

// The field window in the saved colour v = $2991 & 7: C0/6E5C's 20 tiles FF/(9E10 + v * 0x280), C0/29F7's ten map
// rows through $7E:F000 (C0/6EB0 -> $1D00). fieldWin29F7 = C0/29F7's 320 words, write for write. textbox.md.
void fieldWin29F7(uint16_t* map) {
  int n = 0;
#define W29F7(t, a) (map[n++] = (uint16_t)((t) | ((a) << 8)))
  W29F7(0xF0, 0x20); for (int k = 0; k < 15; k++) { W29F7(0xF1, 0x20); W29F7(0xF2, 0x20); } W29F7(0xF3, 0x20);
  for (int y = 0; y < 2; y++) {                                   // LDY #0002 ... DEY / BRL
    W29F7(0xF4, 0x20);
    for (int k = 0; k < 7; k++) { W29F7(0xFC, 0x20); W29F7(0xFD, 0x20); W29F7(0xFC, 0x23); W29F7(0xFD, 0x23); }
    W29F7(0xFC, 0x20); W29F7(0xFD, 0x20); W29F7(0xF5, 0x20);
    W29F7(0xF6, 0x20);
    for (int k = 0; k < 7; k++) { W29F7(0xFE, 0x20); W29F7(0xFF, 0x20); W29F7(0xFE, 0x23); W29F7(0xFF, 0x23); }
    W29F7(0xFE, 0x20); W29F7(0xFF, 0x20); W29F7(0xF7, 0x20);
    W29F7(0xF4, 0x20);
    for (int k = 0; k < 7; k++) { W29F7(0xFC, 0x23); W29F7(0xFD, 0x23); W29F7(0xFC, 0x20); W29F7(0xFD, 0x20); }
    W29F7(0xFC, 0x23); W29F7(0xFD, 0x23); W29F7(0xF5, 0x20);
    W29F7(0xF6, 0x20);
    for (int k = 0; k < 7; k++) { W29F7(0xFE, 0x23); W29F7(0xFF, 0x23); W29F7(0xFE, 0x20); W29F7(0xFF, 0x20); }
    W29F7(0xFE, 0x23); W29F7(0xFF, 0x23); W29F7(0xF7, 0x20);
  }
  W29F7(0xF8, 0x20); for (int k = 0; k < 15; k++) { W29F7(0xF9, 0x20); W29F7(0xFA, 0x20); } W29F7(0xFB, 0x20);
#undef W29F7
}
// C0/2B78's text map (256 words through the WRAM port into $7E:F000): sixteen runs of C0/2C32 -- `STA $80 / STY $80 /
// INC A / CMP $01D9 / BNE`, then the last tile -- with Y = 29, the tiles 00-0F, 20-2F, 10-1F, 30-3F, 40-4F, 60-6F,
// 50-5F, 70-7F, 80-8F, A0-AF, 90-9F, B0-BF, C0-CF, E0-EF, D0-DF, F0-FF (C0/2B8C-2C2B).
void fieldWin2B78(uint16_t* map) {
  static const uint8_t run[16] = { 0x00, 0x20, 0x10, 0x30, 0x40, 0x60, 0x50, 0x70, 0x80, 0xA0, 0x90, 0xB0, 0xC0, 0xE0, 0xD0, 0xF0 };
  for (int r = 0; r < 16; r++) for (int k = 0; k < 16; k++) map[r * 16 + k] = (uint16_t)((run[r] + k) | 0x2900);
}
// The window's two map uploads of the field NMI, C0/EA92's `$47` bits: bit 0 -> C0/6EB0, `$7E:F000` x $0280 to VRAM
// word $1D00 (C0/29F7's rows); bit 1 -> C0/6EF1, `$7E:F000` x $0200 to $1C00 (C0/2B78's text map). A fight's return
// makes both again (C0/031C, C0/0343). textbox.md, "Source notes".
void fieldWinMapUpload(uint8_t* s, int text) {
  uint16_t map[320]; int n = text ? 256 : 320, vw = text ? 0x1C00 : 0x1D00;
  if (text) fieldWin2B78(map); else fieldWin29F7(map);
  for (int k = 0; k < n; k++) {
    s[FR_VRAM_STAGING + 2 * k] = (uint8_t)map[k]; s[FR_VRAM_STAGING + 1 + 2 * k] = (uint8_t)(map[k] >> 8);
    g_fieldVram[vw + k] = map[k];
  }
  fieldLowKnown(vw, n, 1);
}
uint8_t g_winRom[256 * 80 * 3];
int g_winRomColour = -1;
void fieldWindowFromRom(const uint8_t* s) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!s || !CtRomPtr(rom, rl, 0x3F9E10L, 8 * 0x280) || !CtRomPtr(rom, rl, 0x3FB210L, 0x80)) return;   // no ROM: the lift stays
  int v = s[BR_CONFIG_CURSOR_MEMORY] & 7;
  if (v == g_winRomColour) return;
  uint16_t map[320]; fieldWin29F7(map);                           // C0/29F7
  const uint8_t* tl = CtRomPtr(rom, rl, 0x3F9E10L + (long)v * 0x280, 0x280);   // C0/6E5C's source
  const uint8_t* cw = CtRomPtr(rom, rl, 0x3FB210L + (long)v * 16, 16);   // C0/70E9: colour p of row 0 = word p of the record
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
  tbWinPx = g_winRom; tbWinH = 80; tbWinGen++; g_winRomColour = v; g_winIdxOk = 1;
}
