// fieldnative.h -- the field's frames between, drawn natively from the map's layers and the sprites' own pixels
// (see fieldnative.c). A mod: only the frames between use it; the vanilla frame is the field compositor's.
#ifndef CT_FIELDNATIVE_H
#define CT_FIELDNATIVE_H
#include <stdint.h>
#include "motion.h"

// Draw the field at t (0..256) between `prev` and `cur` into `out` (RGB, w*k x 224*k). `fb` is the composed frame (w wide):
// its screen-fixed pixels are taken from it. cur->native must hold the map's layers (scene.h CtSceneLayers).
// Returns 0 when it cannot (no layers, another location, a jump): the caller draws the frame another way.
// What the field composes over the map's layers that the native drawer redraws too (cur->nativeFx, may be NULL):
//   - the iris window (window 1 taking BG1, BG2 or both off the screen, field_window.c fieldBgWindowRows): its rows, in view columns,
//     and which of the two (TMW's bits 0 and 1; `FF 9E`'s circle takes BG1 alone);
//   - the same window on BG3 (fieldBg3WindowRows): its mask, a byte per picture pixel;
//   - the colour window (fieldColWindowRows): its rows and the math it applies inside them;
//   - the sprites' colour math, window or not (fieldColWindowApply): the light over a figure;
//   - the caption plane (BG3 as text, fieldBg3PlaneRow): its picture per priority, one period of its map, at the
//     frame's bg3X / bg3Y; the back cells show where the map shows its backdrop, the front ones over everything.
typedef struct CtFieldNativeFx {
  int viewX;                                   // the view's column 0 in the picture (the widescreen's left side)
  int irisOn, irisOff; int16_t irisL[224], irisR[224];
  int circOn, circX, circY, circR, circBox;    // the circle those rows are (frame.h CtFrameCircle) and the text box's run in them
  const uint8_t* bg3M;                         // (NULL: none)
  int colOn, colMath, colHalf, colObjSub; uint8_t colFix[3]; int16_t colL[224], colR[224];
  int objMath, objSub, objSelf, objPrevent;    // the sprites': on; the operand the sub screen's pixel, or their own; CGWSEL's prevent mode
  int capOn, capW, capH; uint8_t* capRgb[2]; uint8_t* capOpq[2];
} CtFieldNativeFx;

int CtFieldRasterNative(const CtMotFrame* cur, const CtMotFrame* prev, const uint8_t* fb, int w, int t, int k, uint8_t* out);

#endif
