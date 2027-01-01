// field_window.h - the field's windows (field_window.c): the iris window: window 1 on BG1/BG2 (C0/21E1's circle through HDMA channel 5) and
// on BG3 (C0/2514 / 2589), as the compositor reads it. Private to the Belthasar program. disasm/notes/field_iris_window.md.
#ifndef CT_FIELD_WINDOW_H
#define CT_FIELD_WINDOW_H
#include <stdint.h>
#include "field_host.h"
#include "frame.h"
#include "map_layers.h"

// (g_frame.windows, field_host.h: this frame's windows, filled by the *Rows functions below)
extern uint8_t g_bgWinLay[FIELD_WMAX * CAMH]; extern int g_bgWinLayOn;
extern uint8_t g_bg3WinM[FIELD_WMAX * CAMH];

// Window 1's edges, row by row, as channel 5's table hands them out this frame. `sub` = the fill_bottom_lines
// mod's box-run substitution (the picture's window on the `dy` lines the lowered box leaves): 0 for the box's own
// rows, which it draws at ROM lines before fillBoxEnd lowers them.
void fieldCh5Rows(const uint8_t* w128, int16_t* L, int16_t* R, int sub);
// ...moved `hold` lines down (the bottom lines' hold, a mod).
void fillWinRowsHold(int16_t* L, int16_t* R, int hold);
// This frame's window on BG1/BG2 (g_frame.windows.bgOn, g_frame.windows.bgL/R, g_frame.windows.bgMask) and on BG3 (g_frame.windows.bg3On, g_bg3WinM).
void fieldBgWindowRows(const uint8_t* w128);
void fieldBg3WindowRows(const uint8_t* w128, int cw, int ch, int hold);
// Where window 1 took BG3 off a main screen that has no OBJ, and no other main layer is left, the pixel is the backdrop:
// with CGADSUB's bit 5 clear it takes no math, so no sprite of the sub screen shows through it (C0/2589's disc: TM 04,
// TS 13, CGADSUB 04 -- CGRAM 0). 1 = this frame's window does that.
int fieldBg3WindowBare(const CtFrameWindows* fw, const uint8_t* w128);

// (fw: the frame's windows the pass reads, the caller's &g_frame.windows)
static inline int bgWinIn(const CtFrameWindows* fw, int x, int y) {
  if (fw->line) y = fw->line - 1;
  if (!fw->bgOn && fw->bg3On) return y >= 0 && y < CAMH && x >= 0 && x < g_fw && g_bg3WinM[(size_t)y * g_fw + x];
  x -= g_fx;                                     // (the widescreen picture's x -> the view's)
  return fw->bgOn && y >= 0 && y < CAMH && x >= fw->bgL[y] && x <= fw->bgR[y];
}
// ...where it takes BG1 AND BG2 away: nothing of them is left for a sprite to lose to.
static inline int bgWinAt(const CtFrameWindows* fw, int x, int y) { return !fw->mapPart && bgWinIn(fw, x, y); }
// ...where it takes one of them and the other stands: the map there is bgWinPixel's.
// (W x H: the map the caller reads, which the window's must be)
static inline int bgWinPart(const CtFrameWindows* fw, int x, int y, int W, int H) { return fw->mapPart && fw->map->W == W && fw->map->H == H && bgWinIn(fw, x, y); }
// The map inside the window at canvas pixel i (y * W + x): its layers less the ones the window takes.
static inline void bgWinPixel(const CtFrameWindows* fw, size_t i, CtMapPixel* o) {
  CtMapPixelAt(fw->map, fw->mapOff, (int)(i % (size_t)fw->map->W), (int)(i / (size_t)fw->map->W), o);
}

// ---- The colour window (C0/2409, ct_vm.c ctLineStep): window 1 as the colour math's window, CGWSEL / CGADSUB / COLDATA ----
extern uint8_t g_fieldCgram[0x200];                  // (the host: what C0/712E last uploaded)
extern uint8_t g_objSubOn, g_objSubSub, g_objSubHalf; // (the host: the sprites' colour math this frame)
extern int g_objSubMixed;                           // (the host: sprite pixels mixed)
extern uint8_t g_objSubMask[FIELD_WMAX * CAMH], g_objSubRgb[FIELD_WMAX * CAMH * 3];
extern uint8_t g_objSubTop[FIELD_WMAX * CAMH], g_objSubDone[FIELD_WMAX * CAMH], g_objSubBoth;
static inline int fieldColPassOn(const CtFrameWindows* fw) { return fw->colOn || fw->colObjMath || fw->colFixMap; }
uint8_t fieldShippedMath(const uint8_t* w128, uint8_t* fix);
void fieldColWindowRows(const uint8_t* w128);
// (map: the frame's map part -- its coverage, the bake's sub screen and its math; (camx, camy): the canvas pixel under the
//  rows' (0, 0), the map's crop or a band's own; pal: the frame's palette, for the backdrop)
#define FIELD_COL_CAPTION 0xFE   // `objPal`: a letter of the caption plane (BG3, not in the bake)
#define FIELD_COL_CAPTION_OBJ 0xFD   // ...with a sprite of the sub screen under it: g_capUnder holds the sprite's colour
extern uint8_t g_capUnder[FIELD_WMAX * CAMH * 3];
int fieldColMapSpan(const CtFrameWindows* fw, const CtFrameMap* map, const CtFramePalette* pal, int line, int x, int w, int* n, struct CtMapHdMath* o);
void fieldColWindowApply(const CtFrameWindows* fw, uint8_t* fb, int cw, int ch, const uint8_t* objPal, const CtFrameMap* map,
                         int camx, int camy, const CtFramePalette* pal);

// ---- The text box's HDMA rows (disasm/notes/field_hdma_tables.md) ----
// One indirect HDMA channel run over `lines` lines as dma_doHdma does: per row, the `unit` bytes it last wrote and their
// address. live: the table not yet ended.
typedef struct { uint8_t b[4]; uint16_t adr; uint8_t live; } HdmaHeld;
void fieldHdmaWalk(const uint8_t* b7f, uint16_t tbl, int unit, HdmaHeld* out, int lines);
void fieldColdata(uint8_t* fix, uint8_t v);                  // COLDATA ($2132) into fix[3]
void fieldHdmaMathRows(const uint8_t* w128, const HdmaHeld* ch4);   // channel 6, the box's gradient (g_frame.textBox's math rows)
void fieldHdmaTmRows(const uint8_t* w128);                   // channel 4, the box's BG3 lines (g_frame.textBox.bg3Row / boxRow)

#endif
