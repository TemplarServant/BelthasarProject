// field_maphd.h - the frame's map drawn again with an art pack's scenery (field_maphd.c, a mod: maphd.h). Private to
// the Belthasar program; after field_main.h.
#ifndef CT_FIELD_MAPHD_H
#define CT_FIELD_MAPHD_H
#include "field_host.h"
#include "frame.h"
#include "maphd.h"
#include "field_main.h"   // FieldMain

// A line of a picture: the canvas pixel under its column 0, and the view's line whose windows it takes.
typedef struct CtMapHdLine { int x, y, win; } CtMapHdLine;

// The field's frame, once it is composed (before what stands on the screen: a box, the wipe): fm->mot->map, NULL without art.
void fieldMapHdFrame(FieldMain* fm, const CtFrameMap* map, const CtFrameWindows* fw);
// A fight's, `w` wide with the view's column 0 at x0: its arena by the lines' scroll (BG1's dx, dy, `step` apart).
void fieldMapHdFight(FieldMain* fm, const CtFrameMap* map, int w, int x0, const int16_t* rowD, int step, int mosaic);
// The extra lines above (side 0) and below of a picture w wide (field_tall.c): canvas pixel (x, y) under the first one's first.
void fieldMapHdExtra(FieldMain* fm, const CtFrameMap* map, const CtFrameWindows* fw, int side, int w, int rows, int x, int y);
// ...where the fight finished the arena's own pixels under BG3's front tiles, after the sprites (`before`, `fb`: the picture; `objPal`:
// 0xFF where no sprite is): the map's still, though they stand before everything.
void fieldMapHdFront(FieldMain* fm, const uint8_t* before, const uint8_t* fb, const uint8_t* objPal);
void fieldMapHdExtraOver(const FieldMain* fm, int side, int x, int y);   // something stands over that pixel of them
#endif
