// arttech.h - the art packs' part for the effects of the techs, items and attacks (arttech.c; docs/ART_PACKS.md), beside the
// figures' (artpack.h) and the scenery's (artmap.h).
//
//   packs/<name>/tech/obj/<sheet>.png     an effect's sprite sheet, 000-255: 32 tiles of 8x8, 16 a row
//   packs/<name>/tech/bg/<sheet>.png      32 tiles of an effect's background, 000-127
//   packs/<name>/tech/list.txt            written by the export, never read
//
// A picture is the sheet at the pack's scale: 128 x 16 of the game's pixels. It is indexed, 0-15 (the background's 0-3), 0
// clear, and only the numbers are read: the colour is the live palette's of whatever shows the tile, through every load, cycle
// and fade of the effect. The file's own palette is for the artist's eyes. A sheet the pack does not have shows the game's art.
// Several effects load the same sheet: it changes in all of them.
#ifndef CT_ARTTECH_H
#define CT_ARTTECH_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

// The pack that is on has sheets of sprites (bg 0) or of the background (1). It takes a change of pack (artpack.h
// CtArtPackSync), so ask it first in a frame.
int CtTechArtHas(int bg);
// The sheet's colour numbers at the pack's scale, CtArtPackScale() * 128 a row; read the first time it is asked for. NULL: the
// pack has none, or a bad one. Not for several cores at once.
const uint8_t* CtTechArt(int bg, int id);
void CtTechArtStatus(char* out, size_t n);        // "" = the pack has no effects
int CtTechArtIn(const char* folder);              // the folder holds effects
// The game's own sheets lo..hi, of sprites (0-255) or of the backgrounds (`bg`: 0-127), enlarged, written to `folder` as a pack's, with
// tech/list.txt: which techs, items, weapons and enemies use each. Those nothing uses are left out. `scale`, `kept` and what is returned: as artpack.h CtArtExport.
int CtTechArtExport(const char* folder, int bg, int lo, int hi, int scale, int* kept);
// Every sheet of a pack read, the refused ones named, and the files the game never looks for. Returns how many of both, -1: no data
// file, or no pack.
int CtTechArtCheck(const char* folder);
#ifdef __cplusplus
}
#endif
#endif
