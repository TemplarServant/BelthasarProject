// tile_ids_check.h -- CT_TILECHECK (tile_ids_check.c; docs/DEBUG_SURFACE.md).
#ifndef CT_TILE_IDS_CHECK_H
#define CT_TILE_IDS_CHECK_H
#include "map_layers.h"
int CtTileIdCheckOn(void);
// `box` (x0, x1, y0, y1): what the picture shows, from map->camX / camY; the 256 view starts at its column viewX, line 0.
void CtTileIdCheck(const CtMapLayers* m, const CtFrameMap* map, int frameNo, int loc, int viewX, const int box[4]);
#endif
