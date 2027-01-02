// fx_sheets.c - the effect sheets' own art, by the engine's own builders (CD/1368, CD/11E4) on a page of its own. See
// fx_sheets.h. No fight is read or written.
#include <stdlib.h>
#include <string.h>
#include "fx_sheets.h"
#include "battle.h"
#include "battle_internal.h"
#include "romview.h"

enum { BUILT = 0x2D00, BG_WORDS = 0x8000 };                // (where the builders leave a sheet; bank CF's words of the background's)

int CtFxSheetPixels(int bg, int id, uint8_t px[CT_FX_SHEET_W * CT_FX_SHEET_H]) {
  static CtBattleHost* h; static uint8_t* page;
  const long words = bg ? ROM_BANK_CF + BG_WORDS + id * 64L : (long)ROM_OBJSHEET_WORDS + id * 64L;
  const int bytes = bg ? 16 : 32; long len = 0;
  if (id < 0 || id >= (bg ? CT_FX_BG_SHEETS : CT_FX_OBJ_SHEETS) || !CtBattleRom(&len)) return 0;
  if (CtRomViewOn() && (!CtRomViewHas(words) || !CtRomViewHas(words + 63))) return 0;
  if (!h && !(h = (CtBattleHost*)calloc(1, sizeof *h))) return 0;
  if (!page && !(page = (uint8_t*)calloc(1, 0x10000))) return 0;
  h->mem = page;
  if (bg) battleFxSheetBuild(h, id); else battleFxObjSheetBuild(h, id);   // (the background's builds 64 tiles: this number's and the next's)
  for (int t = 0; t < 32; t++)
    for (int i = 0; i < 64; i++) {
      const uint8_t* row = page + BUILT + t * bytes + (i >> 3) * 2; const int b = 7 - (i & 7);
      int v = (row[0] >> b & 1) | (row[1] >> b & 1) << 1;
      if (!bg) v |= (row[16] >> b & 1) << 2 | (row[17] >> b & 1) << 3;
      px[((t >> 4) * 8 + (i >> 3)) * CT_FX_SHEET_W + (t & 15) * 8 + (i & 7)] = (uint8_t)v;
    }
  return 1;
}
