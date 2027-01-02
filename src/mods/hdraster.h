// hdraster.h - a field figure drawn from other art than its tiles, on the enlarged picture (hdraster.c). A mod: off, nothing
// here runs and nothing is allocated. docs/DECOUPLING_PLAN.md, "P6, step by step", step 3.
//
// The frame is composed at the game's resolution as always (256x224, or the widescreen's width). A frame that shows a replaced figure also keeps, beside the picture, what
// lies behind every sprite (`under`: the same picture with none of them), what lies in front of them (`cover`), and where
// each sprite entry would show if all its pixels were opaque (`vis`). Once the picture is enlarged, CtHdDraw paints the
// figures' boxes again at its scale: per block the top opaque sprite pixel, by those three, or what is behind.
//
// Between two frames each figure stands where its object is at that moment. The two drawers of those frames (fieldnative.c, the
// map from its layers; motion.c, the picture moved about) take the art from CtHdEach, a pixel at a time.
//
// The display's picture has lines above and below the game's 224 (field_tall.c). Each of the two is a picture of its own here
// (`extra`), drawn from the sheets, with what is behind and in front of its sprites; its figures are the frame's, and a figure
// takes its art in all of the picture's parts or in none.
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
// CtHdSprite.vis: the pixel does not show; it shows; a map layer wins it, and shows instead; it shows mixed with the sub screen; each of its
// points has its own (CtHdFrame.points).
enum { CT_HDV_NONE, CT_HDV_SHOWS, CT_HDV_HOLE, CT_HDV_MIXED, CT_HDV_POINTS };
// CtHdFrame.cover, bits 0-2: BG1 / BG2's priority tiles; BG3's; what covers every sprite (a caption, the backdrop where a
// window took BG3 off). A sprite shows over it from that priority up. Bit 3: priority tiles lie under BG3's there too.
enum { CT_HDC_FG = 3, CT_HDC_BG3 = 4, CT_HDC_TOP = 5, CT_HDC_LEVEL = 7, CT_HDC_FG_UNDER = 8 };
// Why a figure keeps the ROM's art (fieldHdDecide), for the census.
enum { CT_HDR_NONE, CT_HDR_SHEET, CT_HDR_PIXELS, CT_HDR_MATH, CT_HDR_ART, CT_HDR_FRAME, CT_HDR_N };

// An entry's art: 16 x scale pixels each way, colour indexes of its palette (0 = clear), as they stand on the screen (no
// flips). `cell`: the game's pixels it draws (NULL: all of them).
// `rgba`: its own colours, drawn for the palette `pal` (NULL: the entry's palette alone); `keep`: what the palette's change
// since leaves of their distance from each of its colours (tone.h).
typedef struct CtHdPiece { const uint8_t* px; int stride, scale; const uint8_t* cell; const uint8_t* rgba, * pal; uint16_t keep[16]; } CtHdPiece;
typedef struct CtHdMix { const uint8_t* rgb; int both, sub, half; } CtHdMix;   // the screen a sprite's pixel is mixed into (RGB)
// The frame's sprites, the front one first: the OAM's 128 entries, then the units of the figures the widescreen's sides draw
// themselves (CtFrameSheetObj; behind the OAM's).
enum { CT_HD_OAM = 128, CT_HD_SPRITES = CT_HD_OAM + 256 };
typedef struct CtHdSprite {
  int16_t x, y;                            // where its first pixel is on the picture
  uint8_t prio, hd;                        // its OBJ priority; it is a replaced figure's
  uint8_t tag;                             // its owner in the picture's record (motion.h)
  uint8_t lit;                             // (CtHdWithout: points of one of its pixels in a replaced figure's box differ)
  uint8_t palOf;                           // its OBJ palette, 0-7 (0xFF: the sheet's own colours)
  const uint8_t* pal;                      // ...its colours
  CtHdPiece piece;                         // a replaced figure's art
  uint8_t px[256];                         // the ROM's pixels as they stand on the screen (a test source's: its art)
  uint8_t vis[256], low[256];              // (low: motion.h, CtMotFrame.spx's)
} CtHdSprite;
// A sprite's pixel under a fight's effect in the pack's art: the number of each of the art's points there (two bits, row k and column i at
// 2 * (k * 4 + i)), and by that number what it shows as and its math.
typedef struct CtHdPoints { uint32_t num; uint8_t vis[4]; CtFrameMix mix[4]; } CtHdPoints;
enum { CT_HD_PIXELS = CT_MOT_W * CT_MOT_H };
typedef struct CtHdFrame {
  CtHdSource source;
  int ref;                                 // the reference: the vanilla pass draws the art, CtHdDraw nothing
  int lo, hi;                              // the sheets replaced
  int phaseX, phaseY;                      // (the reference of a pack: which pixel of its art stands for the game's one)
  int on;                                  // this frame shows a replaced figure
  int live;                                // ...and its art is still there (a change of pack drops it)
  int w, rows;                             // the picture's size (rows: CT_MOT_H, or the extra lines')
  CtHdSprite s[CT_HD_SPRITES]; int n;
  int16_t sideAt[64]; uint8_t sideN[64];   // figure k of the sides (of the extra lines): its first sprite, and how many
  uint8_t row[64][48];                     // ...its colours, where a script gave it others than its sheet's
  struct CtHdFrame* extra[2];              // the extra lines above and below (NULL: there were none yet)
  uint8_t under[CT_HD_PIXELS * 3], cover[CT_HD_PIXELS];
  const struct CtMapHdPic* map;            // the scenery's other art on the same picture (maphd.h), or NULL
  CtHdMix mix;
  CtFrameMix (*math)[256];                 // a fight: the math per sprite and pixel instead, where vis is CT_HDV_MIXED (NULL: `mix`)
  const CtHdPoints (*points)[256]; int pointsN;   // ...per sprite and pixel, where vis is CT_HDV_POINTS: pointsN each way
  uint8_t own[CT_HD_PIXELS], world[CT_HD_PIXELS];   // what each pixel of `under` moves with (motion.h)
  uint8_t of[CT_MOT_MAXSPR];               // by draw index: the sprite is a replaced figure's
  int mixed;                               // art is mixed into the main screen's pixels
  uint8_t plain[CT_HD_PIXELS * 3], plainOwn[CT_HD_PIXELS], plainWorld[CT_HD_PIXELS]; int plainK;   // CtHdWithout's
  uint8_t tryFb[CT_HD_PIXELS * 3], tryFront[CT_HD_PIXELS], tryAll[CT_HD_PIXELS];   // (fieldHdMask's scratch picture)
  long effects, effectsPlain, tiles[2];    // ...of a fight's effects: the pieces drawn from the pack, those kept for their math or for want
                                           //  of an owner; the tiles met whose sheet is known, and those of none
  long frames, framesOn, figures, sides, lines, refused[CT_HDR_N], px[7], dots;   // the census (sides, lines: figures the sides
                                           //  and the extra lines draw; dots: CtHdEach's)
} CtHdFrame;

CtHdFrame* CtHdGet(void);                  // NULL: off. It follows the options: a change of pack is taken here
int CtHdScale(void);                       // the enlargement the art asks for (1: none)
int CtHdHasSheet(const CtHdFrame* h, int sheet);           // the source has art for the sheet
// The art of the sprite s, which shows (sheet, frame, unit). 0: the source has none.
int CtHdArt(const CtHdFrame* h, CtHdSprite* s, int sheet, int frame, int unit, const uint8_t* blob, uint32_t len);
void CtHdTake(const CtHdFrame* h, CtHdSprite* s, int salt);   // its figure takes it: a test source's art, the reference's, into s->px
int CtHdOpaque(const CtHdSprite* s, int i);                // does its art draw anything on its pixel i?
// The replaced figures over the frame's enlarged picture `out` (RGB, k times its size), at its brightness (0-15). `own`, `world`:
// what each of its pixels moves with (CtMotFrame.own, .world). A pixel an overlay owns stays.
void CtHdDraw(CtHdFrame* h, const uint8_t* own, const uint8_t* world, int bright, int k, uint8_t* out);
// Which pixels it draws again with every sprite on them, if no overlay owns them: `in`, W x H, column 0 and row 0 of it at (x, y) of the picture. 0: none.
int CtHdBoxes(const CtHdFrame* h, uint8_t* in, int W, int H, int x, int y);
// The extra lines' part of `h`, made where it is asked for the first time (NULL: no memory).
CtHdFrame* CtHdExtra(CtHdFrame* h, int below);

// ---- for the frames between ----
static inline int CtHdTakes(const CtHdFrame* h, int own) {   // is it a pixel of a replaced figure's sprite?
  const int i = (own & 0x7F) - CT_MOT_SPR;
  return i >= 0 && i < CT_MOT_MAXSPR && h->of[i];
}
// The frame `fb` without the replaced figures, and its owners: h->plain, h->plainOwn, h->plainWorld (CtMotFrame.own, .world).
// CT_HD_AWAY: nothing is known to be there, as their art covers the whole pixel.
enum { CT_HD_AWAY = 0xFE };
void CtHdWithout(CtHdFrame* h, const CtMotFrame* m, const uint8_t* fb, int k);
// Every pixel of a sprite's art (a replaced one's; the ROM's of another), covered or not, on the picture k times the size, where the frame has it. `hole`: the
// map's pixel, which wins over the sprite and over those behind it (2: where the priority foreground covers it too). `low`: seen inside the iris alone
// (CtMotFrame.spx's), `art` its own colour, hole or not.
typedef struct CtHdDot { int X, Y, alpha, own, hole; const uint8_t* rgb; int low; const uint8_t* art; } CtHdDot;
void CtHdEach(CtHdFrame* h, const CtHdSprite* s, int k, void (*put)(void* to, const CtHdDot* d), void* to);
#endif
