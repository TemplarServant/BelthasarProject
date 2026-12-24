// tile_ids_check.h -- CT_TILECHECK (tile_ids_check.c; docs/DEBUG_SURFACE.md).
#ifndef CT_TILE_IDS_CHECK_H
#define CT_TILE_IDS_CHECK_H
#include "map_layers.h"
int CtTileIdCheckOn(void);
void CtTileIdCheck(const CtMapLayers* m, const CtFrameMap* map, int frameNo, int loc);
#endif
