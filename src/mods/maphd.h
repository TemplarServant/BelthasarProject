// maphd.h - the field's scenery in an art pack's drawing, on the enlarged picture (maphd.c; the pack's files: artmap.h). A
// mod: with no pack that has scenery nothing here runs and nothing is allocated. docs/ART_PACKS.md.
//
// The frame is composed at the game's resolution as always. Beside it, field_maphd.c composes the map again at the pack's
// scale, by the same steps (the layers, the windows, the colour math, a fight's effects) -- `hi` -- and once more with the
// game's own art -- `lo`. Where the finished frame shows the pixel `lo` has, the enlarged picture takes `hi`'s; anything drawn
// over the map since -- a sprite, a box, a flash -- keeps the pixel it has.
#ifndef CT_MAPHD_H
#define CT_MAPHD_H
#include <stdint.h>
#include <string.h>
#include "map_layers.h"

// A picture of the map, w x rows of the game's pixels: `hi` n times larger each way, `lo` as the game has it (both RGB, before
// the screen's brightness), `has` = the pack has a part in that pixel (2: whoever owns it, field_maphd.h fieldMapHdFront).
typedef struct CtMapHdPic { int w, rows, n; uint8_t* hi, * lo, * has; size_t cap; } CtMapHdPic;
typedef struct CtMapHd {
  CtMapHdPic part[3];                      // the frame's 224 lines, and the extra ones above and below (field_tall.c); w 0: none
  int n;                                   // the pack's scale
  CtMapLayers m;                           // the layers, for the frames between (CtMapHdLayerRow); borrowed as they are
} CtMapHd;

int CtMapHdRoom(CtMapHdPic* p, int w, int rows, int n);   // makes it that size, with nothing in it. 0: no memory

// The art's point, of n in a pixel, at point i of the k the pixel is enlarged to.
static inline int CtMapHdPoint(int i, int n, int k) { return (2 * i + 1) * n / (2 * k); }
// The picture's own point (i, j) of the k x k its pixel q is enlarged to, where the frame shows `shown` there; NULL: the pack
// has nothing there, or something else does.
static inline const uint8_t* CtMapHdDot(const CtMapHdPic* p, size_t q, const uint8_t* shown, int k, int i, int j) {
  if (!p->has[q] || memcmp(p->lo + q * 3, shown, 3)) return NULL;
  const int n = p->n, x = (int)(q % (size_t)p->w) * n + CtMapHdPoint(i, n, k), y = (int)(q / (size_t)p->w) * n + CtMapHdPoint(j, n, k);
  return p->hi + ((size_t)y * p->w * n + x) * 3;
}
static inline int CtMapHdOurs(const CtMapHdPic* p, size_t q, int isMap) { return isMap || p->has[q] == 2; }   // (isMap: its owner is, motion.h)
// ...with `shown` as it is after the screen's brightness (0-15).
int CtMapHdShows(const CtMapHdPic* p, size_t q, const uint8_t* shown, int bright);
// The map's pixels of the enlarged picture `out` (RGB, k times w x rows). `fb`: the frame; `own`: whose each pixel is
// (motion.h), or `spr`: 0xFF where no sprite is; either may be NULL.
void CtMapHdDraw(const CtMapHdPic* p, const uint8_t* fb, const uint8_t* own, const uint8_t* spr, int bright, int k, uint8_t* out);

// The frames between: layer picture i (scene.h CtSceneLayers) along its row ly, at point sy of the k its pixel is enlarged to,
// W points: point sub[X] of column col[X], whose cell has the points up to end[X]. The colours (NULL: not asked) and what is covered.
void CtMapHdLayerRow(const CtMapHd* h, int i, int ly, int sy, const int* col, const int* end, const uint8_t* sub, int k, int W, uint8_t* rgb, uint8_t* cov);
// The probe (CT_HDART_REF=pack): the game's own picture drawn with one point of the art, from the scene's bake on; its layers.
void CtMapHdRef(void* scene, CtSceneLayers* layers);
#endif
