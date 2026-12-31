// field_wide.h - the field's picture past the game's view (field_wide.c, mods: the widescreen and the taller picture,
// docs/ROADMAP.md R1-R6): the map's wrap, the wide view's mask and place, the layers hidden behind others, the Steam
// data's own art past a room's edge (FieldWideExtPic), the still layers and the BG3 row scroll, and the pixel the
// picture shows beyond the view (fieldPastEdge). Moved out of field.c (docs/ROADMAP.md D8). Private to Belthasar.
#ifndef CT_FIELD_WIDE_H
#define CT_FIELD_WIDE_H
#include <stddef.h>
#include <stdint.h>
#include "scene.h"
#include "field_host.h"
#include "field_collide.h"
#include "frame.h"
#include "motion.h"

// The canvas pixel the screen shows at map pixel (x, y): the BG tilemap repeats the map (C0/7612 `AND $1E` / `AND $1F`
// over the metatile column and row), so a camera whose screen runs past the canvas reads the map again from its start.
static inline size_t fieldBaseAt(const Field* f, int x, int y) {
  x %= f->W; if (x < 0) x += f->W;
  y %= f->H; if (y < 0) y += f->H;
  return (size_t)y * (size_t)f->W + (size_t)x;
}

typedef struct FieldWideExtPic { void* sd; int loc, w, h, xo, fill, fillInk, mx0, mx1, my1; uint8_t* rgb; uint8_t* cov; uint8_t* rgb2; uint8_t* cov2;
                 uint8_t* rgb3; uint8_t* cov3; int bg3Flags; uint32_t bake; } FieldWideExtPic;

extern int g_wideStill, g_wideStillVx, g_wideStillVw;   // this frame's still layers, the 256 view's map
extern int16_t g_bg3RowDx[CAMH];
extern int g_bg3RowOn, g_bg3RowY0;
extern int g_wideBg;

const FieldWideExtPic* fieldWideExtPic(const Field* f);
const FieldWideExtPic* fieldWideExtFrame(const Field* f);      // ...as this frame shows it: its crowd moved with the room's
int fieldWideGlowBand(const Field* f);                       // the room's glow gives its lowest row to the band (fieldWideExtGlowEnd)
void fieldWideMask(const Field* f, int w, int* x0, int* x1);
int fieldWideViewX(const Field* f, int w, int camx);
int fieldWideBg2Dy(void);
int fieldHiddenBg(const Field* f, int bits, int still);
int fieldSteamCovers(int loc);
void fieldBackdropRgb(uint8_t* out);
void fieldWideExtCols(const FieldWideExtPic* p, int* lo, int* hi);
int fieldWideExtInCols(const FieldWideExtPic* p, int mx);
int fieldWideExtSpan(const Field* f, int* lo, int* hi);
int fieldWideStillBits(const uint8_t* pg);
int fieldStillCol(int bit, int mx);
int fieldWideExtGlowEnd(const FieldWideExtPic* p, int mx, int my);
int fieldBeyondLayers(void);
// A pixel past the room's edge (fieldPastEdge): its colour on the main screen and on the sub screen, before the math.
typedef struct FieldPastPx {
  uint8_t rgb[3], sub[3];
  uint8_t lay, fixLay;          // the main pixel's layer (BG1 1, BG2 2, BG3 4, the backdrop 20) for the sub screen's math, and
                                //   for the fixed colour's: the void's is the backdrop where the room itself ends in it
  uint8_t subLay;               // ...the sub pixel's (0 the void's)
  uint8_t hasSub;               // 1 the sub screen has a pixel, 2 both screens show the void: nothing to add, no fixed colour
  uint8_t from;                 // PAST_*
} FieldPastPx;
enum { PAST_VOID, PAST_BACKDROP,            // nothing: black, or the backdrop under the margins' own columns
       PAST_LIVE, PAST_GOING,               // a background going on by itself; the room's BG2 going on under the margins
       PAST_LOW, PAST_LOW2, PAST_HIGH };    // the margins: under the sprites (LOW2: BG2's plane), over them
void fieldFightDark(const uint8_t* pal, int fight, uint8_t* out);   // that black in a fight whose arena flashes
int fieldPastEdgeLayer(const CtFrameMap* m, int mx, int my);   // the layer of the room's own last pixel on that row (0 the backdrop)
void fieldPastVoid(const CtFrameEdge* e, uint8_t* out);
int fieldPastEdge(const CtFrameMap* map, const int o[4], int mx, int my, int backs, int inY, FieldPastPx* q);
void fieldPastEdgeMath(const CtFrameMap* map, const CtFrameWindows* fw, int x, int line, FieldPastPx* q);
#endif
