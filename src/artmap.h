// artmap.h - the art packs' part for the scenery of the field (artmap.c; docs/ART_PACKS.md), beside the figures' (artpack.h).
//
//   packs/<name>/map/<sheet>.png     one graphics packet of the ROM (tile_ids.h), its 8x8 characters in rows of 16
//   packs/<name>/map/<sheet>.txt     (for the artist: what uses the sheet, and in which palette rows each character appears)
//   packs/<name>/map/list.txt        (...every sheet with its locations, every location with its sheets)
//
// <sheet> is the packet's number, three decimal digits; the picture is 128 pixels of the game's wide, at the pack's scale. A
// packet the pack does not have shows the game's art, and so does a character whose packet nobody knows (CT_TILE_NONE).
//
// Its colours. A character takes the palette row of the cell it stands in, one or several over the game. The exported picture
// is indexed: its palette is the first location's that uses the sheet, eight rows of 16 (BG3's: of 4), and a pixel's index
// names the colour in its row. Only that is read: the cell gives the row, and the live palette the colour.
#ifndef CT_ARTMAP_H
#define CT_ARTMAP_H
#include <stdint.h>
#include "map_layers.h"
#ifdef __cplusplus
extern "C" {
#endif

// The sheets of the pack that is on, for the characters `ids`: read where they were not yet. Returns the pack's scale, 0 = it
// has none for any of them. To be called before a frame's cells are asked for; CtMapArtTile alone may run on several cores.
int CtMapArtFor(const CtTileIds* ids);
int CtMapArtTile(int32_t id, int base, int meta, int corner, CtMapTile* out);   // CtMapSub.tile
void CtMapArtStatus(char* out, size_t n);         // "" = the pack has no scenery

// The files an artist works on (as artpack.h's). The sheets of the locations lo..hi, or the sheets lo..hi, written to the
// pack in `folder` with their lists. Returns the pictures written, -1 on an error.
int CtMapArtExport(const char* folder, int byLocation, int lo, int hi, int scale, int* kept);
int CtMapArtIn(const char* folder);               // the folder holds scenery
int CtMapArtCheck(const char* folder);            // every sheet read, the refused ones named: how many are bad, -1: no such data file or pack
#ifdef __cplusplus
}
#endif
#endif
