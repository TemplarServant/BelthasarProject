// hdraster.h - a field figure drawn from other art than its tiles, on the enlarged picture (hdraster.c). A mod: off, nothing
// here runs and nothing is allocated. docs/DECOUPLING_PLAN.md, "P6, step by step", step 3.
//
// The frame is composed at 256x224 as always. A frame that shows a replaced figure also keeps, beside the picture, what
// lies behind every sprite (`under`: the same picture with none of them), what lies in front of them (`cover`), and where
// each sprite entry would show if all its pixels were opaque (`vis`). Once the picture is enlarged, CtHdDraw paints the
// figures' boxes again at its scale: per block the top opaque sprite pixel, by those three, or what is behind.
//
// Between two frames each figure stands where its object is at that moment. The two drawers of those frames (fieldnative.c, the
// map from its layers; motion.c, the picture moved about) take the art from CtHdEach, a pixel at a time.
//
// The art comes from the player's art pack (artpack.h), or from one of three test sources. Each is checked against the same
// art drawn by the vanilla pass at 256x224 (CT_HDART / CT_HDART_REF; tools/hdart_check.py, tools/artpack_check.py).
#ifndef CT_HDRASTER_H
#define CT_HDRASTER_H
#include <stdint.h>
#include "artpack.h"
#include "frame.h"
#include "motion.h"

// The unit's own pixels / the ones it leaves clear / none / the art pack's.
typedef enum { CT_HD_SAME = 1, CT_HD_INVERTED, CT_HD_CLEAR, CT_HD_PACK } CtHdSource;
// CtHdFrame.vis: the pixel does not show; it shows; a map layer wins it, and shows instead; it shows mixed with the sub screen.
enum { CT_HDV_NONE, CT_HDV_SHOWS, CT_HDV_HOLE, CT_HDV_MIXED };
// CtHdFrame.cover, bits 0-2: BG1 / BG2's priority tiles; BG3's; what covers every sprite (a caption, the backdrop where a
// window took BG3 off). A sprite shows over it from that priority up. Bit 3: priority tiles lie under BG3's there too.
enum { CT_HDC_FG = 3, CT_HDC_BG3 = 4, CT_HDC_TOP = 5, CT_HDC_LEVEL = 7, CT_HDC_FG_UNDER = 8 };
// Why a figure keeps the ROM's art (fieldHdDecide), for the census.
enum { CT_HDR_NONE, CT_HDR_SHEET, CT_HDR_PIXELS, CT_HDR_MATH, CT_HDR_ART, CT_HDR_FRAME, CT_HDR_N };

// An entry's art: 16 x scale pixels each way, colour indexes of its palette (0 = clear), as they stand on the screen (no
// flips). `cell`: the game's pixels it draws (NULL: all of them).
// `rgba`: its own colours, drawn for the palette `pal` (NULL: the entry's palette alone).
typedef struct CtHdPiece { const uint8_t* px; int stride, scale; const uint8_t* cell; const uint8_t* rgba, * pal; } CtHdPiece;
typedef struct CtHdMix { const uint8_t* rgb; int both, sub, half; } CtHdMix;   // the screen a sprite's pixel is mixed into (RGB, 256 wide)
typedef struct CtHdFrame {
  CtHdSource source;
  int ref;                                 // the reference: the vanilla pass draws the art, CtHdDraw nothing
  int lo, hi;                              // the sheets replaced
  int phaseX, phaseY;                      // (the reference of a pack: which pixel of its art stands for the game's one)
  int on;                                  // this frame shows a replaced figure
  int live;                                // ...and its art is still there (a change of pack drops it)
  const CtFrameObjs* fo; int viewY;        // the frame's sprites, and the picture's line their line 0 is on
  uint8_t hd[128];                         // the entry is a replaced figure's
  CtHdPiece piece[128];                    // ...its art
  uint8_t art[128][256];                   // ...the entry's own pixels, a test source's, and the reference's
  uint8_t vis[128][256];
  uint8_t under[256 * 224 * 3], cover[256 * 224];
  CtHdMix mix;
  uint8_t own[256 * 224];                  // what each pixel of `under` moves with (motion.h)
  uint8_t tag[128];                        // the entry's own owner in the picture's record
  int8_t of[CT_MOT_MAXSPR];                // ...and by draw index, the replaced entry (-1: none)
  int mixed;                               // art is mixed into the main screen's pixels
  uint8_t plain[256 * 224 * 3], plainOwn[256 * 224]; int plainK;          // CtHdWithout's
  uint8_t tryFb[256 * 224 * 3], tryFront[256 * 224], tryAll[256 * 224];   // (fieldHdMask's scratch picture)
  long frames, framesOn, figures, refused[CT_HDR_N], px[7];               // the census
} CtHdFrame;

CtHdFrame* CtHdGet(void);                  // NULL: off. It follows the options: a change of pack is taken here
int CtHdScale(void);                       // the enlargement the art asks for (1: none)
int CtHdHasSheet(const CtHdFrame* h, int sheet);           // the source has art for the sheet
// The art of entry e, which shows (sheet, frame, unit) and whose own pixels are in h->art[e]. 0: the source has none.
int CtHdArt(CtHdFrame* h, int e, const uint8_t* blob, uint32_t len);
int CtHdOpaque(const CtHdFrame* h, int e, int i);          // does the entry's art draw anything on its pixel i?
// The replaced figures of the frame `m` over its enlarged picture `out` (RGB, 256k x 224k). A pixel an overlay owns stays.
void CtHdDraw(CtHdFrame* h, const CtMotFrame* m, int k, uint8_t* out);

// ---- for the frames between ----
static inline int CtHdEntry(const CtHdFrame* h, int own) {   // the replaced entry whose pixel it is, or -1
  const int i = (own & 0x7F) - CT_MOT_SPR;
  return i >= 0 && i < CT_MOT_MAXSPR ? h->of[i] : -1;
}
// The frame `fb` (256 wide) without the replaced figures, and its owners: h->plain, h->plainOwn. CT_HD_AWAY: nothing is known to
// be there, as their art covers the whole pixel.
enum { CT_HD_AWAY = 0xFE };
void CtHdWithout(CtHdFrame* h, const CtMotFrame* m, const uint8_t* fb, int k);
// Every pixel of a replaced entry's art, covered or not, on the picture k times the size, where the frame has it. `hole`: the
// map's pixel, which wins over the entry and over the sprites behind it.
typedef struct CtHdDot { int X, Y, alpha, own, hole; const uint8_t* rgb; } CtHdDot;
void CtHdEach(const CtHdFrame* h, int e, int k, void (*put)(void* to, const CtHdDot* d), void* to);
#endif
