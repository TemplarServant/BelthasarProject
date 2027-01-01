// world_pic.h - the overworld's drawers (world_pic.c). They take the frame's parts (frame.h) and nothing of the engine's.
// Private to the Belthasar program.
#ifndef CT_WORLD_PIC_H
#define CT_WORLD_PIC_H
#include "frame.h"
#include "motion.h"

// The world map's fixed-colour ramp: screen row y takes its table's entry y + this.
#define OW_MAP_FIXLINE 0

// The overworld's frames between, drawn natively (a mod: settings.h interpolate) -- what owRasterNative needs of a composed
// frame: the world's frame and the view it was drawn on, and the OBJ layer's
// pixels (each the line's winning sprite pixel, before the map covered it) with the object they belong to.
#define OW_NAT_MAX 49152

typedef struct { int16_t x, y; uint8_t ci, pri, tag; } OwNatSpx;

typedef struct OwNat {
  const CtFrameWorld* world; CtFrameWorldView view;
  int n; OwNatSpx s[OW_NAT_MAX];
} OwNat;

extern OwNat g_owNat[2];
extern OwNat* g_owNatRec;

// The curtain a wide picture draws at its assembly: into the frame's windows, once a frame after the line records and the map.
void owWipeRowsFill(CtFrameWindows* fw, const CtFrameWorld* fr);
int CtWorldLineScrambled(const CtFrameWorldLand* ld, int bg, uint16_t h);   // a line of the record's static: the streamed cells'
void worldComposeAt(uint8_t* fb, const CtFrameWorld* fr, const CtFrameWorldView* vw);   // the land, on one of the frame's views
void worldComposeGauge(uint8_t* fb, const CtFrameWorld* fr);
void worldComposeMap(uint8_t* fb, const CtFrameWorld* fr);
int owRasterNative(const CtMotFrame* cur, const CtMotFrame* prev, const uint8_t* fb, int w1, int t, int k, uint8_t* out);

#endif
