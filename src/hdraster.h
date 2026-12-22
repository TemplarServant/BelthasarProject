// hdraster.h - a field figure drawn from other art than its tiles, on the enlarged picture (hdraster.c). A mod: off, nothing
// here runs and nothing is allocated. docs/DECOUPLING_PLAN.md, "P6, step by step", step 3.
//
// The frame is composed at 256x224 as always. A frame that shows a replaced figure also keeps, beside the picture, what
// lies behind every sprite (`under`: the same picture with none of them), what lies in front of them (`cover`), and where
// each sprite entry would show if all its pixels were opaque (`vis`). Once the picture is enlarged, CtHdDraw paints the
// figures' boxes again at its scale: per block the top opaque sprite pixel, by those three, or what is behind.
//
// There is no pack yet. The art is one of three test sources, each checked against the same art drawn by the vanilla pass
// at 256x224 and then enlarged (CT_HDART / CT_HDART_REF, tools/port_ab.py --uploaded).
#ifndef CT_HDRASTER_H
#define CT_HDRASTER_H
#include <stdint.h>
#include "frame.h"
#include "motion.h"

typedef enum { CT_HD_SAME = 1, CT_HD_INVERTED, CT_HD_CLEAR } CtHdSource;   // the unit's own pixels / the ones it leaves clear / none
// CtHdFrame.vis: the pixel does not show; it shows; a map layer wins it, and shows instead; it shows mixed with the sub screen.
enum { CT_HDV_NONE, CT_HDV_SHOWS, CT_HDV_HOLE, CT_HDV_MIXED };
// CtHdFrame.cover, bits 0-2: BG1 / BG2's priority tiles; BG3's; what covers every sprite (a caption, the backdrop where a
// window took BG3 off). A sprite shows over it from that priority up. Bit 3: priority tiles lie under BG3's there too.
enum { CT_HDC_FG = 3, CT_HDC_BG3 = 4, CT_HDC_TOP = 5, CT_HDC_LEVEL = 7, CT_HDC_FG_UNDER = 8 };
// Why a figure keeps the ROM's art (fieldHdDecide), for the census.
enum { CT_HDR_NONE, CT_HDR_SHEET, CT_HDR_PIXELS, CT_HDR_MATH, CT_HDR_FRAME, CT_HDR_N };

typedef struct CtHdMix { const uint8_t* rgb; int both, sub, half; } CtHdMix;   // the screen a sprite's pixel is mixed into (RGB, 256 wide)
typedef struct CtHdFrame {
  CtHdSource source;
  int ref;                                 // the reference: the vanilla pass draws the art, CtHdDraw nothing
  int lo, hi;                              // the sheets replaced
  int on;                                  // this frame shows a replaced figure
  const CtFrameObjs* fo; int viewY;        // the frame's sprites, and the picture's line their line 0 is on
  uint8_t hd[128];                         // the entry is a replaced figure's
  uint8_t art[128][256];                   // ...its pixels as colour indexes of its palette, as they stand on the screen (no flips)
  uint8_t vis[128][256];
  uint8_t under[256 * 224 * 3], cover[256 * 224];
  CtHdMix mix;
  uint8_t tryFb[256 * 224 * 3], tryFront[256 * 224], tryAll[256 * 224];   // (fieldHdMask's scratch picture)
  long frames, framesOn, figures, refused[CT_HDR_N], px[7];               // the census
} CtHdFrame;

CtHdFrame* CtHdGet(void);                  // NULL: off
void CtHdArt(CtHdSource s, int e, uint8_t px[256]);        // a sheet unit's pixels into the source's
// The replaced figures of the frame `m` over its enlarged picture `out` (RGB, 256k x 224k). A pixel an overlay owns stays.
void CtHdDraw(CtHdFrame* h, const CtMotFrame* m, int k, uint8_t* out);
#endif
