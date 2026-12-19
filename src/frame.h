// frame.h -- the picture seam (docs/DECOUPLING_PLAN.md, seam 2, phase P3): what the core publishes for a backend to
// draw. A backend reads these structs and nothing else -- not the WRAM image, not the VRAM image, not the scene.
// The parts arrive one at a time; each one replaces the reads a compositor made of the engine's state, and the
// picture stays pixel-identical.
//
// First part: the field's sprites, cut AFTER the OAM placement (C0/B271's walk and C0/B309's copy, move.c
// CtAnimDrawPass). That is the hardware's list, not yet the plan's object list (cut before C0/B276): the walk, the
// release gate C0/B701 and the copy run inside the tick and write bytes the oracle compares, so lifting the cut above
// them is its own step. Until then the list is the 128 entries the ROM placed, in its order.
#ifndef CT_FRAME_H
#define CT_FRAME_H
#include <stdint.h>

// One placed sprite piece. Its index in CtFrameObjs.e is the ROM's draw order (a lower index is in front).
typedef struct CtFrameObj {
  int16_t x;            // screen X, signed 9-bit (-256..255)
  uint8_t y;            // screen Y as placed: the piece shows from the line after it; 224 and up wraps onto the top
  uint8_t size;         // 8 or 16
  uint16_t tile;        // its first 8x8 tile in CtFrameObjs.tilePx (0..511); a 16x16 piece takes the 2x2 block from it
  uint8_t hflip, vflip;
  uint8_t pal;          // row of CtFrameObjs.pal (0..7)
  uint8_t prio;         // 0..3 against the map's layers
  int16_t owner;        // the field object it belongs to, or -1 (no tag, or a fight's boot)
  int16_t ownerX, ownerY;   // that object's position (the frames between follow it)
  uint8_t gated;        // the object takes the colour window's clip
} CtFrameObj;

typedef struct CtFrameObjs {
  CtFrameObj e[128];
  uint8_t tilePx[512][64];   // the OBJ tiles as colour indexes (0 = clear), row by row
  uint8_t pal[8][16 * 3];    // the OBJ palettes as RGB888
  uint8_t boot;              // a fight's boot picture: the pieces stamp their priority for the fight's foreground pass
} CtFrameObjs;

// The field's windows this frame, as the ROM's tables hand them out line by line: window 1 on the map's layers (the
// iris C0/21E1 through HDMA channel 5) and window 1 as the colour math's window (C0/2409). Still the per-line rows,
// not yet the plan's intent ("an iris at (x, y), radius r"): that cut is at the circle's builder, a later step.
typedef struct CtFrameWindows {
  int16_t bgL[256], bgR[256];   // window 1's edges per line
  int bgOn;                     // it masks map layers on the main screen
  int bgMask;                   // which: TMW's bits 0 (BG1) and 1 (BG2)
  int bg3On;                    // it masks BG3 on the main screen
  int16_t colL[256], colR[256]; // the colour window's edges per line
  int colOn;                    // the colour window is drawn (window 1, math inside it)
  int colHalf;                  // the math halves (CGADSUB bit 6, the sub screen not added)
  int colAddSub;                // the sub pixel is added (CGWSEL bit 1 with a sub screen)
  int colPrevent;               // the prevent mode: 0 never, 1 outside, 2 inside, 3 always
  uint8_t colMath;              // CGADSUB as shipped
  uint8_t colFix[3];            // the fixed colour (COLDATA)
  int colObjMath;               // sprites on the main screen take the math
  int colFixMap;                // the map's pixels take the fixed colour where no sub layer covers them
  int colObjOnSub;              // a sprite pixel is its own sub pixel
  uint8_t objOffRow[224];       // per line: the sprites are on neither screen (TM / TS / CGADSUB as HDMA hands them out)
  int objOff;                   // ...on some line
  uint8_t wipeOn[224];          // per line: the screen wipe (C3/01E4) is drawn on it
  int16_t wipeL[224], wipeR[224];   // ...its open span
  uint8_t wipeBd[3];            // ...and the colour outside it (RGB)
} CtFrameWindows;

#endif
