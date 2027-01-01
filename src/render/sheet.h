// sheet.h - a sprite sheet's frames as the ROM packs them (CT_ASSET_SPRITE): 16x16 units at offsets from the object's
// position. The blob: [size u8][frames u8][tiles u16] palette (16 RGB), the tiles (64 colour indexes each), then per frame its
// units' four chips each and their offsets (scene.c CtComposeSpriteHalves composes one).
#ifndef CT_SHEET_H
#define CT_SHEET_H
#include <stdint.h>

int ctSheetFrames(const uint8_t* blob, uint32_t len);      // the sheet's frames (0: not a sheet)
int ctSheetWeapon(const uint8_t* blob, uint32_t len);      // its art has the last three colours of the palette, the weapon's (13-15)
// One unit of a frame as colour indexes, row by row. Returns the frame's number of units, 0 where the sheet has no such unit.
int ctSheetUnitPixels(const uint8_t* blob, uint32_t len, int frame, int unit, uint8_t out[256]);
// The frame's box: the units' 16x16 squares together, from the object's position (x, y, w, h), and each unit's corner in it.
// Returns the number of units, 0 where the sheet has no such frame.
enum { CT_SHEET_UNITS = 24 };
int ctSheetFrameBox(const uint8_t* blob, uint32_t len, int frame, int box[4], uint8_t at[CT_SHEET_UNITS][2]);
// Whose priority a unit `y` below the object's position takes (scene.c CtComposeSpriteHalves): 0 the upper half's, 1 the
// lower's, 2 always priority 2.
int ctSheetUnitHalf(const uint8_t* blob, int unit, int y);
#endif
