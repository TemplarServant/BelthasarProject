// artpack.h - art packs, a mod: a folder of pictures shown in place of the game's own (artpack.c; docs/ART_PACKS.md).
//
//   packs/<name>/pack.ini                 `scale=<1..4>`: the pictures' pixels to one of the game's, each way
//   packs/<name>/field/<sheet>/<frame>.png    one frame of a figure of the field
//
// <sheet> is the sprite sheet's id (CT_ASSET_SPRITE) and <frame> its frame, three decimal digits each. A picture is the
// frame's box (sheet.h ctSheetFrameBox) at the pack's scale. A frame the pack does not have shows the game's art.
//
// Its colours. An indexed picture that kept the sheet's own palette says places in it: the figure's live palette colours it.
// Any other picture has colours of its own, as many as it likes, and may be part transparent. The game changes the live
// palette (a fade, a tint, a figure in other clothes), so each pixel follows one of the sheet's twelve colours, the nearest
// of those the game's art of that frame has: where that one went darker or lighter, the pixel goes with it (hdraster.c).
// The palette's last three are black in every sheet: they are the weapon's, and come from elsewhere. A pixel follows one
// of them only where the game's art has it and the picture left it black.
#ifndef CT_ARTPACK_H
#define CT_ARTPACK_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct CtArt {                     // a frame's picture
  int units, stride;                       // the frame's units; the picture's width in its own pixels
  uint8_t* px;                             // colour indexes (0 = clear): the pixel's, or the one it follows
  uint8_t* rgba;                           // the picture's own colours, four bytes a pixel; NULL: the indexes are all
  uint8_t pal[48];                         // the sheet's palette, for which it was drawn (16 RGB)
  uint8_t at[24][2];                       // each unit's corner in the box, in the game's pixels
  uint8_t cell[24][256];                   // the box's pixels a unit draws
} CtArt;

// Takes the pack the options name (settings.h artPack; CT_ART_PACK=<folder> over it). Returns a number that changes with
// the pack: the pictures of the one before are freed then.
int  CtArtPackSync(void);
int  CtArtPackScale(void);                 // the scale of the pack that is on; 0 = none
int  CtArtPackHas(int sheet);              // the pack has a folder for the sheet
const CtArt* CtArtFrame(int sheet, int frame, const uint8_t* blob, uint32_t len);   // `blob`: the sheet; NULL = no picture
// What the F1 overlay shows: the packs there are, and what became of the pictures of the one that is on.
enum { CT_ART_NAME = 64 };
int  CtArtPackList(char names[][CT_ART_NAME], int max);
void CtArtPackStatus(char* out, size_t n);

// The game's own art of the sheets lo..hi (0-6: the party), from the player's data file `dat`, enlarged `scale` times and
// written to `folder` as a pack: what an artist starts from. Returns the pictures written, -1 on an error.
int  CtArtExport(const char* dat, const char* folder, int lo, int hi, int scale);
// Every picture of a pack read, the refused ones named. Returns the number refused, -1: no such data file or pack.
int  CtArtCheck(const char* dat, const char* folder);
#ifdef __cplusplus
}
#endif
#endif
