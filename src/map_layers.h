// map_layers.h -- the field's map as its layers (docs/DECOUPLING_PLAN.md, phase P3): three grids of 8x8 cells with their
// scroll, characters and palette, and what a canvas pixel of the bake is, worked out from them instead of read from the
// composed canvas -- with some layers taken away, or one alone. The rules are the bake's own (scene.c CtComposeScene:
// draw_layer, draw_ring, the still backdrop, the glow band, the PPU's colour math), one pixel at a time. The windows'
// pixels, the split rows and the fight's layer alone are drawn from it; the map itself is still the bake's canvas, and
// CT_LAYERCHECK compares every plane with it (CtMapLayersCheck).
#ifndef CT_MAP_LAYERS_H
#define CT_MAP_LAYERS_H
#include <stdint.h>
#include "scene.h"
#include "frame.h"

// A cell: the character it shows, its colours' base in the palette, its flips and its priority; 0 = nothing to draw.
#define CT_CELL_ON       0x80000000u
#define CT_CELL_LOW      0x40000000u        // the character is one of the OBJ's second name table (CtMapRing.low)
#define CT_CELL_PRIO     0x00080000u
#define CT_CELL_FY       0x00040000u
#define CT_CELL_FX       0x00020000u
#define CT_CELL_BASE(c)  (((c) >> 10) & 0x7F)
#define CT_CELL_CHAR(c)  ((c) & 0x3FF)

// The tilemap's own cells on the screen, where they are not the map's (scene.c RingOv): 64 x 32 of them, `cell[row * 64 +
// col]` (0 = the word draws nothing), and the tilemap pixel under the screen's first.
typedef struct CtMapRing {
  const uint8_t* mask;          // the canvas pixels they draw instead of the map, or NULL: none
  const uint32_t* cell;
  const uint8_t* low;           // characters 0-255 of BG1 / BG2, 64 bytes each, or NULL
  int hx, vy, tall, narrow;     // tall: 32 x 64, columns 32-63 are its rows 32-63; narrow: 32 x 32
  const int16_t* lh; const int16_t* lv;    // a scroll of its own for each of the 224 lines, or NULL
} CtMapRing;
typedef struct CtMapLayers {
  CtSceneLayers s;              // the screens' setup as the bake took it (its pictures are not used: NULL)
  int W, H;                     // the bake's canvas
  const uint32_t* grid[3];      // BG1, BG2, BG3: one period of the layer in cells, gw x gh, or NULL
  int gw[3], gh[3];
  const uint8_t* chr[3]; const uint8_t (*pal)[3];   // the characters, 64 colour numbers each, and the palette
  int ox[3], oy[3];             // each layer's offset from BG1 (BG1's 0)
  const int16_t* rowDx; int rowN, rowY0;     // BG3's scroll a line at a time (CtFieldSceneSetBg3Rows), 0 rows = none
  CtMapRing ring[3];
  int ringCx, ringCy;           // the canvas pixel under the screen's first
  int still, stillVx, stillVw;  // the still backdrop's layers (a mod, CtFieldSceneSetStill)
  int glow;                     // the glow's lowest row is the band's (a mod, CtFieldSceneSetGlowBand)
  int vramOff;                  // layers no screen here has: the host draws them from its VRAM image (CtFieldSceneSetVramLayers)
} CtMapLayers;
// The layers of the scene's last bake (borrowed, until its next one); 0 = none.
int CtFieldSceneMapLayers(void* scene, CtMapLayers* out);

typedef struct CtMapPixel {
  uint8_t rgb[3], pre[3], sub[3];   // the picture; the main screen before the math; the sub screen
  uint8_t cov, subCov;              // each screen's top layer (BG1 1, BG2 2, BG3 4), 0 = none
  uint8_t mainLvl, subLvl;          // ...against the sprites (CtFrameMap.mainLvl / subLvl)
  uint8_t fgPrio, motCov;           // CtFrameMap's planes of the same names
} CtMapPixel;
// Canvas pixel (x, y), wrapped, with the layers `off` (bits) taken off both screens.
void CtMapPixelAt(const CtMapLayers* m, int off, int x, int y, CtMapPixel* out);

// One layer's own picture (its bit), whatever the screens carry: no other layer, no math, over the backdrop.
void CtMapLayersAlone(const CtMapLayers* m, int layer, CtMapLayers* out);

// CT_LAYERCHECK: the frame's visible crop, every plane against the bake's; a line for each of the first frames that
// differ, the totals at the run's end (docs/DEBUG_SURFACE.md).
void CtMapLayersCheck(const CtMapLayers* m, const CtFrameMap* map, int frameNo, int scene);
#endif
