// fx_sheets.h - the effect sheets' own art (fx_sheets.c): the 32 tiles of 8x8 a tech, an item or an attack loads, as colour
// numbers. For the art packs, which show and write them.
#ifndef CT_FX_SHEETS_H
#define CT_FX_SHEETS_H
#include <stdint.h>

// The background's 128: their words run from CF:8000 to CF:A000, where the sprites' begin.
enum { CT_FX_OBJ_SHEETS = 256, CT_FX_BG_SHEETS = 128, CT_FX_SHEET_W = 128, CT_FX_SHEET_H = 16 };
// The sheet `id` of the sprites (0-255), or of the background (`bg`: 0-127, 32 tiles a number), 16 tiles a row. 0: the data has
// none of that number, or there is no data yet (battle.h CtBattleUseEmptyRom, where no game runs).
int CtFxSheetPixels(int bg, int id, uint8_t px[CT_FX_SHEET_W * CT_FX_SHEET_H]);
#endif
