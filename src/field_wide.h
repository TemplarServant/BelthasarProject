// field_wide.h - the field's picture past the game's view (field_wide.c, mods: the widescreen and the taller picture,
// docs/ROADMAP.md R1-R6): the map's wrap, the wide view's mask and place, the layers hidden behind others, the Steam
// data's own art past a room's edge (FieldWideExtPic), the still layers and the BG3 row scroll, and the pixel the
// picture shows beyond the view (fieldBeyondPixel). Moved out of field.c (docs/ROADMAP.md D8). Private to Belthasar.
#ifndef CT_FIELD_WIDE_H
#define CT_FIELD_WIDE_H
#include <stddef.h>
#include <stdint.h>
#include "scene.h"
#include "field_host.h"
#include "field_collide.h"

// The canvas pixel the screen shows at map pixel (x, y): the BG tilemap repeats the map (C0/7612 `AND $1E` / `AND $1F`
// over the metatile column and row), so a camera whose screen runs past the canvas reads the map again from its start.
static inline size_t fieldBaseAt(const Field* f, int x, int y) {
  x %= f->W; if (x < 0) x += f->W;
  y %= f->H; if (y < 0) y += f->H;
  return (size_t)y * (size_t)f->W + (size_t)x;
}

typedef struct FieldWideExtPic { void* sd; int loc, w, h, xo, fill, mx0, mx1; uint8_t* rgb; uint8_t* cov; uint8_t* rgb2; uint8_t* cov2;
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
int fieldHiddenCovered(const CtSceneLayers* L, int front, int mx, int my, int o2x, int o2y);
int fieldHiddenBg(const Field* f, int bits);
int fieldSteamCovers(int loc);
void fieldBackdropRgb(uint8_t* out);
void fieldWideExtCols(const FieldWideExtPic* p, int* lo, int* hi);
int fieldWideExtInCols(const FieldWideExtPic* p, int mx);
int fieldWideExtSpan(const Field* f, int* lo, int* hi);
int fieldWideExtPixel(const FieldWideExtPic* p, int mx, int my, int o2x, int o2y, int bg2, int o3x, int o3y, int bg3,
                      uint8_t* out);
int fieldWideStillBits(const uint8_t* pg);
int fieldStillCol(int bit, int mx);
void fieldWideExtBg3(const CtSceneLayers* L, int mx, int my, int o3x, int o3y, uint8_t* d);
int fieldWideExtBg3Px(const FieldWideExtPic* p, int mx, int my, int o3x, int o3y, uint8_t* out);
int fieldWideExtGlowEnd(const FieldWideExtPic* p, int mx, int my);
void fieldWideExtBg3Under(const CtSceneLayers* L, const uint8_t* under, int ul, const uint8_t* bg3, uint8_t* d);
int fieldBeyondLayers(void);
int fieldBeyondPixel(const CtSceneLayers* L, int det, int mx, int my, int o2x, int o2y, int o3x, int o3y, uint8_t* out);
#endif
