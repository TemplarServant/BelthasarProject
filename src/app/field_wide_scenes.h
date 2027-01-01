// field_wide_scenes.h - the widescreen's adjustments scene by scene (field_wide_scenes.c, a mod, picture only). A script that
// places, shows or hides an object just past the 256 columns does it off the original screen; in the widescreen's sides it
// is seen, and the object popped. (The extra lines of "The display's" do not read the scenes: none here reaches them. They do
// read the recoloured objects, fieldWideSceneTint, by way of fieldWideObjRow.)
#ifndef CT_FIELD_WIDE_SCENES_H
#define CT_FIELD_WIDE_SCENES_H
#include "ct_vm.h"

typedef struct {
  int loc, frame;                // the location, the frame's number
  int camx, wideX, wideW;        // the wide picture's left edge in the map, the 256 view's place in it, its width
  int camy;                      // the view's first line in the map
} WideSceneView;
typedef struct {
  int out;                       // 1: no picture past the view this frame
  int x, y, moving, facing;      // else: where its picture stands, whether it walks, and how it faces ($1600,X)
  int whole;                     // 1: that is its only picture, in the view too: the ROM's own sprites of it are left out
  int wx;                        // ...and its place in sixteenths of a pixel, for the frames between
} WideScenePic;

void fieldWideScenesReset(void);                              // a location's load
// Every frame, before the sides (`rom[o]`: the ROM draws the object this frame).
void fieldWideScenesStep(const CtScene* vm, const WideSceneView* v, const int* rom);
const uint8_t* fieldWideSceneTint(int loc, int o);            // the op 0x88 (its five bytes) of object `o`'s own loop, or NULL
int fieldWideSceneFront(int loc);                             // a room open at both sides: the map column its front ends at; 0: none
const WideScenePic* fieldWideScenePic(int o);                 // object `o` this frame; NULL: its own state is its picture
#endif
