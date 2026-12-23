// artpack.h - art packs, a mod: a folder of pictures shown in place of the game's own (artpack.c; docs/ART_PACKS.md).
//
//   packs/<name>/pack.ini                 `scale=<1..4>`: the pictures' pixels to one of the game's, each way
//   packs/<name>/field/<sheet>/<frame>.png    one frame of a figure of the field
//
// <sheet> is the sprite sheet's id (CT_ASSET_SPRITE) and <frame> its frame, three decimal digits each. A picture is the
// frame's box (sheet.h ctSheetFrameBox) at the pack's scale, in the 16 colours of the figure's palette: the game's fades,
// tints and palette changes apply to it. A frame the pack does not have shows the game's art.
#ifndef CT_ARTPACK_H
#define CT_ARTPACK_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct CtArt {                     // a frame's picture
  int units, stride;                       // the frame's units; the picture's width in its own pixels
  uint8_t* px;                             // colour indexes (0 = clear)
  uint8_t at[24][2];                       // each unit's corner in the box, in the game's pixels
  uint8_t cell[24][256];                   // the box's pixels a unit draws: the ones its own art has, and those no unit's has
} CtArt;

// Takes the pack the options name (settings.h artPack; CT_ART_PACK=<folder> over it). Returns a number that changes with
// the pack: the pictures of the one before are freed then.
int  CtArtPackSync(void);
void CtArtPackAgain(void);                 // the pack was picked (again): its files are read anew
int  CtArtPackScale(void);                 // the scale of the pack that is on; 0 = none
int  CtArtPackHas(int sheet);              // the pack has a folder for the sheet
const CtArt* CtArtFrame(int sheet, int frame, const uint8_t* blob, uint32_t len);   // `blob`: the sheet; NULL = no picture
// What the F1 overlay shows: the packs there are, and what became of the pictures of the one that is on.
enum { CT_ART_NAME = 64 };
int  CtArtPackList(char names[][CT_ART_NAME], int max, char* note, size_t noteN);   // `note`: what of packs/ is not listed, and why
void CtArtPackStatus(char* out, size_t n);

// The player's data file, which the two below read ("ct_assets.dat" until it is said).
void CtArtData(const char* dat);
// The game's own art of the sheets lo..hi (0-6: the party), enlarged `scale` times and written to `folder` as a pack: what an
// artist starts from. `scale` 0: that of the pack already there, else 4. A picture that is there already is left as it is
// (`kept` counts them). Returns the pictures written, -1 on an error.
int  CtArtExport(const char* folder, int lo, int hi, int scale, int* kept);
// Every picture of a pack read, the refused ones named, and the files the game never looks for. Returns the number of both,
// -1: no such data file or pack.
int  CtArtCheck(const char* folder);
#ifdef __cplusplus
}
#endif
#endif
