// field_wide_crowd.h - a second picture for the figures the Steam margins hold still (field_wide_crowd.c, a mod, picture only).
#ifndef CT_FIELD_WIDE_CROWD_H
#define CT_FIELD_WIDE_CROWD_H
#include <stdint.h>

// Before a frame reads the margins of `loc`: their rgb and cov (field_wide.h FieldWideExtPic, W x H pixels) take the picture
// that goes with the room's own animated tiles as they stand in `vram`, by the records in the flat WRAM image `w`. `bake` names
// the bake the pixels came from: another one is taken as untouched. `on` = 0: the margins as baked.
void fieldWideCrowdStep(int loc, uint32_t bake, const uint8_t* w, const uint16_t* vram, int on, uint8_t* rgb, uint8_t* cov, int W, int H);
#endif
