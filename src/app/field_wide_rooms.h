// field_wide_rooms.h - the other rooms of a map (mods: the widescreen's sides, the filled bottom lines, the taller picture).
// A map packs several rooms the SNES never shows together; a larger picture draws the ones its room does not go with as the
// map's empty cells. The picture only: the map in the WRAM, the collision and the ROM's camera are untouched. Private to
// Belthasar. docs/WIDESCREEN.md, "The other rooms of a map".
#ifndef CT_FIELD_WIDE_ROOMS_H
#define CT_FIELD_WIDE_ROOMS_H
#include <stdint.h>
#include "scene.h"
#include "ct_vm.h"
#include "field_collide.h"

enum { ROOMS_ALL, ROOMS_LINES, ROOMS_PICTURE };   // no mod draws past the SNES's lines; the bottom lines alone; more picture
// For the ROM's camera (camx, camy), before the map is baked; `page`: the field's direct page image ($1D35 / $1D36). 1 = bake.
int fieldRoomsApply(const Field* f, const uint8_t* page, int camx, int camy, int how);
int fieldRoomsAwayAt(int x, int y);        // map pixel (x, y) stands in a room the picture leaves out: 1
#endif
