// field_window.h - the field's windows (field_window.c): the iris window: window 1 on BG1/BG2 (C0/21E1's circle through HDMA channel 5) and
// on BG3 (C0/2514 / 2589), as the compositor reads it. Private to the Belthasar program. disasm/notes/field_iris_window.md.
#ifndef CT_FIELD_WINDOW_H
#define CT_FIELD_WINDOW_H
#include <stdint.h>
#include "field_host.h"

extern int16_t g_bgWinL[256], g_bgWinR[256];
extern int g_bgWinOn, g_bgWinMask;
extern uint8_t* g_bgWinPic; extern uint8_t* g_bgWinPrio; extern int g_bgWinPicW, g_bgWinPicH;
extern uint8_t* g_tallWinOwn; extern const uint8_t* g_tallWinPic;
extern uint8_t g_bgWinLay[FIELD_WMAX * CAMH]; extern int g_bgWinLayOn;
extern int g_bg3WinOn; extern uint8_t* g_bg3WinPicCov; extern uint8_t g_bg3WinM[FIELD_WMAX * CAMH];

// Window 1's edges, row by row, as channel 5's table hands them out this frame.
void fieldCh5Rows(const uint8_t* w128, int16_t* L, int16_t* R);
// ...moved `hold` lines down (the bottom lines' hold, a mod).
void fillWinRowsHold(int16_t* L, int16_t* R, int hold);
// This frame's window on BG1/BG2 (g_bgWinOn, g_bgWinL/R, g_bgWinMask) and on BG3 (g_bg3WinOn, g_bg3WinM).
void fieldBgWindowRows(const uint8_t* w128);
void fieldBg3WindowRows(const uint8_t* w128, int cw, int ch);

static inline int bgWinIn(int x, int y) {
  if (!g_bgWinOn && g_bg3WinOn) return y >= 0 && y < CAMH && x >= 0 && x < g_fw && g_bg3WinM[(size_t)y * g_fw + x];
  x -= g_fx;                                     // (the widescreen picture's x -> the view's)
  return g_bgWinOn && y >= 0 && y < CAMH && x >= g_bgWinL[y] && x <= g_bgWinR[y];
}
// ...where it takes BG1 AND BG2 away: nothing of them is left for a sprite to lose to.
static inline int bgWinAt(int x, int y) { return !g_bgWinPic && bgWinIn(x, y); }
// ...where it takes one of them and the other stands (g_bgWinPic): the map there is that compose.
// (W x H: the map the caller reads, which the kept compose must be)
static inline int bgWinPart(int x, int y, int W, int H) { return g_bgWinPic && g_bgWinPicW == W && g_bgWinPicH == H && bgWinIn(x, y); }

// ---- The colour window (C0/2409, ct_vm.c ctLineStep): window 1 as the colour math's window, CGWSEL / CGADSUB / COLDATA ----
extern int16_t g_colWinL[256], g_colWinR[256];
extern int g_colWinOn, g_colWinHalf, g_colWinAddSub, g_colWinPrevent, g_colObjMath, g_colFixMap, g_colObjOnSub;
extern uint8_t g_colWinMath, g_colWinFix[3];
extern uint8_t g_fieldCgram[0x200];                  // (field.c: what C0/712E last uploaded)
extern uint8_t g_objSubOn, g_objSubSub, g_objSubHalf; // (field.c: the sprites' colour math this frame)
extern int g_objNoScreen, g_objSubMixed;            // (field.c: OBJ on no screen; sprite pixels mixed)
extern uint8_t g_objNoScreenRow[CAMH], g_objSubMask[FIELD_WMAX * CAMH], g_objSubRgb[FIELD_WMAX * CAMH * 3];
extern uint8_t g_objSubTop[FIELD_WMAX * CAMH], g_objSubDone[FIELD_WMAX * CAMH], g_objSubBoth;
static inline int fieldColPassOn(void) { return g_colWinOn || g_colObjMath || g_colFixMap; }
uint8_t fieldShippedMath(const uint8_t* w128, uint8_t* fix);
void fieldColWindowRows(const uint8_t* w128);
void fieldColWindowApply(uint8_t* fb, int cw, int ch, const uint8_t* objPal, const uint8_t* cov, int covW, int covH,
                         int camx, int camy, void* sd);

// ---- The text box's HDMA rows (disasm/notes/field_hdma_tables.md) ----
// One indirect HDMA channel run over `lines` lines as dma_doHdma does: per row, the `unit` bytes it last wrote and their
// address. live: the table not yet ended.
typedef struct { uint8_t b[4]; uint16_t adr; uint8_t live; } HdmaHeld;
void fieldHdmaWalk(const uint8_t* b7f, uint16_t tbl, int unit, HdmaHeld* out, int lines);
void fieldColdata(uint8_t* fix, uint8_t v);                  // COLDATA ($2132) into fix[3]
void fieldHdmaMathRows(const uint8_t* w128, const HdmaHeld* ch4);   // channel 6, the box's gradient (g_tbMath...)
void fieldHdmaTmRows(const uint8_t* w128);                   // channel 4, the box's BG3 lines (g_tbBg3Row, g_tbBoxRow)

#endif
