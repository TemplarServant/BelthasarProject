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

#endif
