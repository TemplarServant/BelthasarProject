// map_layers.h -- the field's map as its layers (docs/DECOUPLING_PLAN.md, phase P3): what a canvas pixel of the bake is,
// worked out from the six layer pictures instead of read from the composed canvas -- with some layers taken away, or one alone. The rules are the bake's own
// (scene.c CtComposeScene: draw_layer, draw_ring, the still backdrop, the glow band, the PPU's colour math), one pixel at
// a time. The windows' pixels, the split rows and the fight's layer alone are drawn from it; the map itself is still the
// bake's canvas, and CT_LAYERCHECK compares every plane with it (CtMapLayersCheck).
#ifndef CT_MAP_LAYERS_H
#define CT_MAP_LAYERS_H
#include <stdint.h>
#include "scene.h"
#include "frame.h"

// The tilemap's own cells (scene.c RingOv) as pictures: the screen and 16 pixels around it.
enum { CT_MAP_RING_M = 16, CT_MAP_RING_W = 256 + 2 * CT_MAP_RING_M, CT_MAP_RING_H = 224 + 2 * CT_MAP_RING_M };
typedef struct CtMapLayers {
  CtSceneLayers s;              // the six layers, one period each, and the screens' setup, as the bake took them
  int W, H;                     // the bake's canvas
  int ox[3], oy[3];             // each layer's offset from BG1 (BG1's 0)
  const int16_t* rowDx; int rowN, rowY0;     // BG3's scroll a line at a time (CtFieldSceneSetBg3Rows), 0 rows = none
  const uint8_t* ringMask[3];   // canvas pixels the tilemap's cells draw instead of the map, or NULL: none
  const uint8_t* ringRgb[6]; const uint8_t* ringCov[6];   // ...their pixels, by CtSceneLayers' order
  int ringCx, ringCy;           // the canvas pixel under the screen's first
  int ringLines;                // BG2's cells follow its scroll a line at a time (CtFieldSceneSetBg2Lines)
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
