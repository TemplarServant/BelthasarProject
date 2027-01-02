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
// ...and before its first line: the pack's art for the background of the effect that stands over the arena (fx: one does).
void fieldMapHdEffect(const CtBattleHost* h, int fx);
const CtBattleFxArt* fieldMapHdEffectArt(const FieldMain* fm);   // ...once the arena is drawn: that art, where the picture shows it (NULL: nowhere)
// ...and the frame's lines from `from` on are black: no art on them.
void fieldMapHdBlank(FieldMain* fm, int from);
// The extra lines above (side 0) and below of a picture w wide (field_tall.c): canvas pixel (x, y) under the first one's first.
void fieldMapHdExtra(FieldMain* fm, const CtFrameMap* map, const CtFrameWindows* fw, int side, int w, int rows, int x, int y);
// ...where the fight finished the arena's own pixels under BG3's front tiles, after the sprites (`before`, `fb`: the picture; `objPal`:
// 0xFF where no sprite is): the map's still, though they stand before everything.
void fieldMapHdFront(FieldMain* fm, const uint8_t* before, const uint8_t* fb, const uint8_t* objPal);
// ...and what the effect's background makes of the sprites under it, in the pack's art: once the fight's picture is finished (`bare`: before its sprites; `before`: with them,
// before the effect's front; `fb` after it, and after their own math; objPrio: theirs, cov: the arena's layers). Not where CtHdDraw draws every
// sprite again with the same points (hdraster.h).
void fieldMapHdSprites(FieldMain* fm, const uint8_t* bare, const uint8_t* before, const uint8_t* fb, const uint8_t* objPal, const uint8_t* objPrio, const uint8_t* cov);
void fieldMapHdExtraOver(const FieldMain* fm, int side, int x, int y);   // something stands over that pixel of them
#endif
