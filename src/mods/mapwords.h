// mapwords.h - a pack's words on the overworld, a mod (mapwords.c): the name over a place, and the world map's label.
#ifndef CT_MAPWORDS_H
#define CT_MAPWORDS_H
#include <stdint.h>
#include "game_frame.h"
// The overworld's frame with the pack's words in its sprites' tiles, once a frame when its parts are filled. `mem`: the world's $7E as
// the pass left it; `vram`: the characters the picture shows.
void CtMapWords(CtFrameWorld* fr, const uint8_t* mem, const uint8_t* vram);
#endif
