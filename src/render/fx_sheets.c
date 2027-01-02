// fx_sheets.c - the effect sheets' own art, by the engine's own builders (CD/1368, CD/11E4) on a page of its own. See
// fx_sheets.h. Of a fight only CtFxBgTiles reads, and nothing is written in one.
#include <stdlib.h>
#include <string.h>
#include "fx_sheets.h"
#include "battle.h"
#include "battle_internal.h"
#include "battle_effects.h"
#include "battle_ram.h"
#include "romview.h"

enum { BUILT = 0x2D00, BG_WORDS = 0x8000,                  // (where the builders leave a sheet; bank CF's words of the background's)
       BLOCKS = 0xD000, BLOCK = 0x200, BLOCK_MAX = 24, TILE = 16, IN_SHEET = 32, CELL_CLEAR = 0xEE };   // (the blocks CD/107D builds; a 2bpp tile's bytes)
static CtBattleHost* s_host;                               // the builders' own, never a fight's
static int hostReady(void) {
  static uint8_t* page; long len = 0;
  if (!CtBattleRom(&len)) return 0;
  if (!s_host && !(s_host = (CtBattleHost*)calloc(1, sizeof *s_host))) return 0;
  if (!page && !(page = (uint8_t*)calloc(1, 0x10000))) return 0;
  s_host->mem = page;
  return 1;
}

int CtFxSheetPixels(int bg, int id, uint8_t px[CT_FX_SHEET_W * CT_FX_SHEET_H]) {
  const long words = bg ? ROM_BANK_CF + BG_WORDS + id * 64L : (long)ROM_OBJSHEET_WORDS + id * 64L;
  const int bytes = bg ? TILE : 32;
  if (id < 0 || id >= (bg ? CT_FX_BG_SHEETS : CT_FX_OBJ_SHEETS) || !hostReady()) return 0;
  if (CtRomViewOn() && (!CtRomViewHas(words) || !CtRomViewHas(words + 63))) return 0;
  const uint8_t* const page = s_host->mem;
  if (bg) battleFxSheetBuild(s_host, id); else battleFxObjSheetBuild(s_host, id);   // (the background's builds 64 tiles: this number's and the next's)
  for (int t = 0; t < 32; t++)
    for (int i = 0; i < 64; i++) {
      const uint8_t* row = page + BUILT + t * bytes + (i >> 3) * 2; const int b = 7 - (i & 7);
      int v = (row[0] >> b & 1) | (row[1] >> b & 1) << 1;
      if (!bg) v |= (row[16] >> b & 1) << 2 | (row[17] >> b & 1) << 3;
      px[((t >> 4) * 8 + (i >> 3)) * CT_FX_SHEET_W + (t & 15) * 8 + (i & 7)] = (uint8_t)v;
    }
  return 1;
}

// The cells an effect leaves clear are four tiles the load empties, whatever the sheet has there (CD/0FB3-0FC3): nobody draws in them.
static int tileClear(int t) { t &= ~0x10; return t == CELL_CLEAR || t == CELL_CLEAR + 1; }
static int layoutSheet(int program) {                      // (CD/0F75-0F82)
  const long at = ROM_FX_LAYOUT_ROW + program * 6L;
  return CtRomViewOn() && !CtRomViewHas(at + 1) ? -1 : CtRomByte(NULL, 0, at + 1) | (CtRomByte(NULL, 0, at) >> 6 & 1) << 8;
}
int CtFxBgTiles(const struct CtBattleHost* h, int16_t sheet[256]) {
  static uint8_t chr[sizeof h->fxBg3Chr]; static int16_t of[256]; static int turn;
  if (!turn || memcmp(chr, h->fxBg3Chr, sizeof chr)) {     // (the program's id goes when the effect ends, its tiles later: the sheets stay known)
    const int first = hostReady() ? layoutSheet(h->mem[BR_FX_PROGRAM_ID]) : -1;
    turn++;
    for (int k = 0; k < 8; k++) {
      const int id = first < 0 || first + k >= CT_FX_BG_SHEETS ? -1 : first + k;
      if (id >= 0 && !(k & 1)) battleFxSheetBuild(s_host, id);   // (64 tiles: two sheets)
      for (int t = k * IN_SHEET; t < (k + 1) * IN_SHEET; t++)
        of[t] = (int16_t)(tileClear(t) ? -1 : id >= 0 && !memcmp(s_host->mem + BUILT + t % (2 * IN_SHEET) * TILE, h->fxBg3Chr + t * TILE, TILE) ? id :
                          turn > 1 && !memcmp(chr + t * TILE, h->fxBg3Chr + t * TILE, TILE) ? of[t] : -1);   // (the effect before's, until the next sheet comes)
    }
    memcpy(chr, h->fxBg3Chr, sizeof chr);
  }
  memcpy(sheet, of, sizeof of);
  return turn;
}
int CtFxBgProgram(int program, int* first, uint8_t drawn[8], int* palette) {
  CtBattleHost* const h = hostReady() ? s_host : NULL;
  if (!h || !battleFxHasGraphics(program) || (*first = layoutSheet(program)) < 0) return 0;
  const long row = ROM_FX_LAYOUT_ROW + program * 6L; uint8_t* const s = h->mem; const int blocks = CtRomByte(NULL, 0, row) & 0x3F;
  for (int k = 0; k < 6; k++) if (CtRomViewOn() && !CtRomViewHas(row + k)) return 0;
  memset(s, 0, 0x10000); memset(drawn, 0, 8);
  battleFxLoadHead(h, program);
  for (int i = 0; i < 4; i++) battleFxLoadSheet(h, i);
  battleFxLoadFill(h); battleFxLoadEnd(h);
  *palette = s[BR_FX_PALETTE_ID];
  for (int at = BLOCKS; at < BLOCKS + blocks * BLOCK && at < 0x10000; at += 2) {
    const int cell = s[at] | (s[at + 1] & 3) << 8;         // (a tile of 16 x 16: four of the sheet's)
    for (int q = 0; q < 4; q++) {
      const int t = cell + (q & 1) + (q >> 1) * 16; static const uint8_t none[TILE];
      if (t < 256 && !tileClear(t) && memcmp(h->fxBg3Chr + t * TILE, none, TILE)) drawn[t / IN_SHEET] = 1;
    }
  }
  return 1;
}
