// map_layers.h -- the field's map as its layers (docs/DECOUPLING_PLAN.md, phase P3): three grids of 8x8 cells with their
// scroll, characters and palette, and what a canvas pixel of the bake is, worked out from them instead of read from the
// composed canvas -- with some layers taken away, or one alone. The rules are the bake's own (scene.c CtComposeScene:
// draw_layer, draw_ring, the still backdrop, the glow band, the PPU's colour math), one pixel at a time. The windows'
// pixels, the split rows and the fight's layer alone are drawn from it, and so is the map: a canvas of the room's size,
// composed a block at a time where the frame needs it. CT_LAYERCHECK compares both with the bake (CtMapLayersCheck).
#ifndef CT_MAP_LAYERS_H
#define CT_MAP_LAYERS_H
#include <stdint.h>
#include "scene.h"
#include "frame.h"
#include "tile_ids.h"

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
  int nchr[3];                  // ...how many characters
  const int16_t* meta[3];       // the map's metatile each cell of `grid` is a corner of (corner = row & 1, column & 1), -1 = none
  const CtTileIds* ids;         // the characters' ids; by the cell: CtMapCellId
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

// What a picture made from a layer was made of, so the next one draws only the cells that look different now: most of a room's
// animation is a few colours or characters, many of them on no cell of the map.
enum { CT_CELL_CHARS = CT_CELL_CHAR(~0u) + 1 };   // the characters a cell can name: BG3 has room for all of them
typedef struct CtMapSeen {
  uint32_t* grid; int gw, gh;
  uint8_t chr[CT_CELL_CHARS * 64], pal[128][3];
  uint16_t used[CT_CELL_CHARS]; // the colour numbers each character has (a bit each)
  uint8_t stale[CT_CELL_CHARS];           // ...and whether it has changed
  uint16_t tint[128];           // from each palette entry, which of the 16 have changed
} CtMapSeen;
// Layer L as it is now against `s`, which takes it: 0 it looks the same, 1 the cells CtMapSeenStale says do not, 2 draw it all.
int CtMapSeenLook(CtMapSeen* s, const CtMapLayers* m, int L);
int CtMapSeenSame(const CtMapSeen* s, const CtMapLayers* m, int L);
static inline int CtMapSeenStale(const CtMapSeen* s, uint32_t cell) {
  return (cell & CT_CELL_ON) && (s->stale[CT_CELL_CHAR(cell)] || (s->used[CT_CELL_CHAR(cell)] & s->tint[CT_CELL_BASE(cell)]));
}

// The id of layer L's cell (tile_ids.h); CT_TILE_NONE for one of the sprites' characters, and for any cell of a layer whose
// characters are no longer the location's (vramOff: the caption's font).
static inline int32_t CtMapCellId(const CtMapLayers* m, int L, uint32_t cell) {
  const int c = CT_CELL_CHAR(cell);
  if (!(cell & CT_CELL_ON) || (cell & CT_CELL_LOW) || (m->vramOff & (1 << L)) || c >= (L == 2 ? 256 : 768)) return CT_TILE_NONE;
  return L == 2 ? m->ids->bg3[c] : m->ids->bg12[c];
}

// Other art for the cells (a mod: artmap.h): one point of the n x n a pixel of the game has in it. `tile`: a character's art,
// 8 x n pixels each way as it lies in the packet; 0 = the game's. `base`: the cell's colours. `meta`, `corner`: the metatile
// it stands in there (CtMapCellAt), for art drawn for a whole one -- nothing uses them yet.
// px: colour numbers, 0 = clear. rgb: the art has colours of its own, 3 bytes a pixel; what each shows in the cell's palette row
// is in `tone`, [its number][red, green, blue][its value] (tone.h). NULL: the numbers are all.
typedef struct CtMapTile { const uint8_t* px; int stride; const uint8_t* rgb; const uint8_t (*tone)[3][256]; } CtMapTile;
typedef struct CtMapSub { int n, i, j; int (*tile)(int32_t id, int base, int meta, int corner, CtMapTile* out); } CtMapSub;

// The colour of layer L's cell at the pixel (px, py) of it, as it lies on the screen; with `sub`, of the art `t` at its point. 0: clear.
int CtMapCellColour(const CtMapLayers* m, const CtMapSub* sub, const CtMapTile* t, int L, uint32_t cell, int px, int py, uint8_t rgb[3]);

// ...of `n` points of a row inside that cell: at the pixel col[i] & 7 and the point pt[i] of the k it is enlarged to, on the art's
// line sub->j. `cov`: 1 where one is not clear; its colour in `rgb` (or NULL).
void CtMapCellColours(const CtMapLayers* m, const CtMapSub* sub, const CtMapTile* t, int L, uint32_t cell, int py, const int* col, const uint8_t* pt, int k,
                      int n, uint8_t* rgb, uint8_t* cov);

typedef struct CtMapPixel {
  uint8_t rgb[3], pre[3], sub[3];   // the picture; the main screen before the math; the sub screen
  uint8_t cov, subCov;              // each screen's top layer (BG1 1, BG2 2, BG3 4), 0 = none
  uint8_t mainLvl, subLvl;          // ...against the sprites (CtFrameMap.mainLvl / subLvl)
  uint8_t fgPrio, motCov;           // CtFrameMap's planes of the same names
} CtMapPixel;
// Layer L's cell at canvas pixel (x, y), wrapped, whatever its priority (0 = none), the pixel inside it, and which
// corner (0-3, two a row) of which metatile it is (-1: a word of the tilemap's own, or none).
uint32_t CtMapCellAt(const CtMapLayers* m, int L, int x, int y, int* px, int* py, int* meta, int* corner);
// ...past the room's edge, where a background goes on by itself (a mod, field_wide.c fieldPastEdge): the layer's own map,
// repeated, with no tilemap words and no scroll a line at a time.
uint32_t CtMapCellBeyond(const CtMapLayers* m, int L, int x, int y, int* px, int* py, int* meta, int* corner);
// Canvas pixel (x, y), wrapped, with the layers `off` (bits) taken off both screens.
void CtMapPixelAt(const CtMapLayers* m, int off, int x, int y, CtMapPixel* out);
// ...n of them along a row, the same fields as planes, with other art (`sub`; NULL: the game's). `art`: 1 where a layer's cell
// has some (cleared by the caller; not NULL with `sub`).
typedef struct CtMapRow { uint8_t* rgb, * pre, * sub, * cov, * subCov, * mainLvl, * subLvl, * prio, * mot, * art; } CtMapRow;
void CtMapRowAt(const CtMapLayers* m, const CtMapSub* sub, int off, int x, int y, int n, const CtMapRow* out);
// The same row of the art `sub` gives, at all its points: n * sub->n of them on the art's line sub->j (sub->i counts for nothing),
// the colours alone. `inks`: the frame's colours made ready, CtMapHdInksMake -- 0: this map's rows are CtMapRowAt's. `art` (or NULL)
// as in CtMapRow, a pixel each; `cov` (or NULL) as there, a point each.
// `after` (or NULL): what the frame's own pass does to these pixels once the map is drawn (field_window.c fieldColMapSpan).
typedef struct CtMapHdMath {
  int sub;                       // it starts from the main screen before the math, and the sub screen is its operand
  int kept, held;                // no math here; the map's own stays where it has a sub pixel
  int on;                        // the layers that take it (BG1 1, BG2 2, BG3 4, the backdrop 20)
  int subOp, half, halfFix;      // subtract; halved with a sub pixel, and with the fixed colour
  uint8_t fix[3], back[3];       // the fixed colour (five bits each) and the backdrop
} CtMapHdMath;
typedef struct CtMapHdInks { uint32_t ink[3][2][128]; } CtMapHdInks;
int CtMapHdInksMake(const CtMapLayers* m, CtMapHdInks* o);
void CtMapRowHd(const CtMapLayers* m, const CtMapHdInks* inks, const CtMapSub* sub, int off, const CtMapHdMath* after, int x, int y, int n, uint8_t* rgb, uint8_t* cov, uint8_t* art);
// The probe: from here on the game's own picture, at its own size, takes that art -- the point `sub` of each pixel (the canvas,
// CtMapPixelAt, and the layers' pictures `o` of the same bake) --, for an enlarged one to be compared with. NULL: the game's.
void CtMapArtWhole(const CtMapSub* sub);
void CtMapArtLayers(const CtMapLayers* m, CtSceneLayers* o);

// One layer's own picture (its bit), whatever the screens carry: no other layer, no math, over the backdrop.
void CtMapLayersAlone(const CtMapLayers* m, int layer, CtMapLayers* out);

// The map's canvas: the room's pictures (CtFrameMap's planes), composed in blocks of 32 x 32 from the layers when a frame
// first needs them. There is one, the field's.
typedef struct CtMapCanvas {
  CtMapLayers m; uint32_t gen;                  // what it is composed from: the scene's last bake
  int W, H;
  uint8_t* rgb; uint8_t* pre; uint8_t* sub;     // the picture; the main screen before the math; the sub screen
  uint8_t* cov; uint8_t* subCov; uint8_t* mainLvl; uint8_t* subLvl; uint8_t* prio; uint8_t* mot;
  uint8_t* done;                                // a block each (2: composed after the scene moved on from its bake)
} CtMapCanvas;
int CtMapCanvasBake(void* scene);               // the scene as it stands is the map from here on (1 = it is; no pixel yet)
const CtMapCanvas* CtMapCanvasOf(void* scene);  // the canvas of that scene's last bake, or NULL
void CtMapCanvasNeed(int x, int y, int w, int h);   // canvas pixels (x, y) to (x + w, y + h), wrapped, are about to be read
void CtMapCanvasNeedAll(void);
void CtMapCanvasBlock(int block, const CtMapRow* to);   // that block composed into other planes of the canvas's size
extern long gMapBlocks[2], gMapCells[2];         // since the start: kept over a bake, composed again -- blocks, layers' cells

// CT_MAPVERIFY (map_verify.c): what the bakes kept against the whole drawn from nothing, and that no pass writes on it.
void CtMapVerifyStart(void);                           // the game starts: the layers' pictures are looked at each time they are made
extern void (*gMapLayersMade)(void* scene, const CtSceneLayers* o);   // (scene.c calls it; NULL: nobody looks)
void CtMapVerify(void* scene, int frameNo, int loc);   // the frame's map is ready
void CtMapVerifyBake(void);                            // ...and a bake is about to change it, or its scene to close
void CtMapCanvasForget(void);                   // the scene is about to close: its cells are gone

// scene.c's own part of a bake, and what a sprite on the sub screen takes (CtFieldSceneObjSub's decision).
uint32_t CtFieldSceneCommit(void* scene);
uint32_t CtFieldSceneBakeGen(void* scene);
int CtFieldSceneObjSub(void* scene, int* blendEn, int* subOp, int* half, int* objBoth);

// CT_LAYERCHECK: the frame's visible crop, every plane of the canvas and of CtMapPixelAt against the whole map composed
// layer over layer (scene.c CtFieldSceneBake); a line for each of the first frames that differ, the totals at the run's
// end (docs/DEBUG_SURFACE.md).
void CtMapLayersCheck(void* scene, const CtMapLayers* m, const CtFrameMap* map, int frameNo, int loc);
#endif
