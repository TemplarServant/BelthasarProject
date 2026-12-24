// world_pic.h - the overworld's drawers (world_pic.c). They take the frame's parts (frame.h) and nothing of the engine's.
// Private to the Belthasar program.
#ifndef CT_WORLD_PIC_H
#define CT_WORLD_PIC_H
#include "frame.h"
#include "motion.h"

// The world map's fixed-colour ramp: screen row y takes its table's entry y + this.
#define OW_MAP_FIXLINE 0

// The overworld's frames between, drawn natively (a mod: settings.h interpolate) -- what owRasterNative needs of a composed
// frame: the map's part and the view it was drawn on, the layer/math registers, and the OBJ layer's
// pixels (each the line's winning sprite pixel, before the map covered it) with the object they belong to.
#define OW_NAT_MAX 49152

typedef struct { int16_t x, y; uint8_t ci, pri, tag; } OwNatSpx;

typedef struct OwNat {
  const CtFrameWorldMap* map; CtFrameWorldView view;
  const CtFramePalette* pal;          // the frame's palette part (g_owFramePalette)
  const CtFrameLines* lines;          // the frame's line records (g_owFrameLines): the registers it is drawn with
  int n; OwNatSpx s[OW_NAT_MAX];
} OwNat;

extern OwNat g_owNat[2];
extern OwNat* g_owNatRec;

// The curtain a wide picture draws at its assembly: into the frame's windows, once a frame after the line records and the map.
void owWipeRowsFill(CtFrameWindows* fw, const CtFrameWorldMap* mp, const CtFramePalette* fp, const CtFrameLines* fl);
void worldComposeAt(uint8_t* fb, const CtFrameWorldView* vw, const CtFrameWorldMap* mp, const CtFramePalette* fp, const CtFrameLines* fl,
                    const CtFrameWindows* fw, const CtFrameWorldObjs* fo);
// the mode-7 pictures, W wide with the view's column 0 at X0 (the widescreen's sides: the plane goes on)
void worldComposeGauge(uint8_t* fb, const CtFrameWorldM7* m7, const CtFramePalette* fp, const CtFrameLines* fl, int W, int X0);
void worldComposeMap(uint8_t* fb, const CtFrameWorldM7* m7, const CtFramePalette* fp, const CtFrameLines* fl, int W, int X0);
int owRasterNative(const CtMotFrame* cur, const CtMotFrame* prev, const uint8_t* fb, int w1, int t, int k, uint8_t* out);

#endif
