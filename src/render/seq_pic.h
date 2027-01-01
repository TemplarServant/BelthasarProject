// seq_pic.h -- the sequence stages' picture, drawn from their screen (seq_screen.h): a native compositor rather than the
// vendored PPU (src/verify/seq_ppu.c remains for the translated stages). disasm/notes/seq_picture.md.
//
// CtSeqPicDraw draws the lines from the step's record and changes nothing. The composition follows snes/ppu.c, the oracle's
// PPU (layer order by mode, 2/4/8 bpp, offset per tile, mode 7, windows, colour math, the sprites' 32 / 34 limits), over the
// register bytes with no bus and no clock.
#ifndef CT_SEQ_PIC_H
#define CT_SEQ_PIC_H

#include <stdint.h>
#include "seq_screen.h"   // CtSeqPic, the lines' record and CtSeqStagePic

// The frame's pixels, from p's memories (VRAM, CGRAM, OAM) and `walked`. rgb is 256 x 224 RGB888 (NULL: only the mods'
// buffers below are drawn).
void CtSeqPicDraw(const CtSeqPic* p, const CtSeqPicWalked* walked, uint8_t* rgb);
// The widescreen (a host mod, src/platform/settings.h; never set by a grading harness): g_seqPicWideSide > 0 draws that many
// columns each side of the 256 into g_seqPicWideOut (RGB, 256 + 2 * side wide, row = line - 1; its middle is left to the
// caller), as snes/ppu.c's g_ppuWideSide does for the vendored PPU: the layers at their own place past the screen's edge (BG
// at x + scroll, mode 7 along its matrix), no sprite of their own, and every window read as ppu.c's ppu_winTest reads it
// while the sides are drawn (a curtain crosses the whole picture). 0 = the hardware's picture, byte for byte.
extern int g_seqPicWideSide;
// The layers (bit n = BG n+1) the sides leave out: a stage's scene layer, whose map is one screen wide, would show the same
// picture again past each edge (entry 3's BG1, the machinery over the ocean, BG1SC 00) -- a background layer runs on.
extern int g_seqPicWideSkip;
// ... in the BG modes whose bits are set (bit n = mode n), 0 = in every mode: a stage whose phases change mode (the endings:
// the world in mode 7 and the clouds in mode 1 go on into the sides, the planet and the credits in mode 4 do not).
extern int g_seqPicWideSkipModes;
extern uint8_t* g_seqPicWideOut;
// The taller picture (a host mod, the display's picture: settings.h; never set by a grading harness): g_seqPicTallTop rows
// above line 1 and g_seqPicTallBottom below line 224 drawn into g_seqPicTallOut (RGB, as wide as the sides' picture -- 256 +
// 2 * g_seqPicWideSide when g_seqPicWideOut is set, else 256 --, the top rows first, then the bottom ones): the layers at
// their own place past the screen's top and bottom under the nearest line's registers, no sprite. NULL = none.
extern int g_seqPicTallTop, g_seqPicTallBottom;
extern uint8_t* g_seqPicTallOut;
// The gate warp's tunnel past the screen's edges (seq_screen.h), NULL: every other native stage.
extern const CtSeqPicTunnel* g_seqPicTunnel;
// A scene's new art past its edge (the scene adjustments, a mod: scene_art.h; never set by a grading harness): while the sides
// are drawn, a BG layer's pixel (modes 0-4) is asked of g_seqPicArt first, at the layer's own place before it wraps -- mx = x
// + its H scroll as a signed 10-bit value, my = y + its V scroll (0-1023), the mosaic applied -- and pri the pass's priority.
// It returns a CGRAM index (0 = nothing there at that priority), 0x10000 | a BGR15 colour (art of its own colours, still under
// the colour math and the brightness) or -1: the layer's own pixel, at *mx (which it may move to
// another place of the layer). Called once with layer -1 at each frame's start, and with layer -2 at each line in the line's
// order, the line's registers standing (*mx = the line) -- the lines' pixels may then be drawn at once, in any order.
typedef int (*CtSeqPicArtFn)(const CtSeqPic* p, int layer, int* mx, int my, int pri);
extern CtSeqPicArtFn g_seqPicArt;

// The frames between for a stage's picture (a host mod, settings.h interpolate; never set by a grading harness). While
// g_seqPicRec is set, CtSeqPicDraw records what the frame drew from: each line's registers as that line was drawn (the HDMA's
// writes in) and the sprites. CtSeqPicBetween redraws the frame of `cur` from p's memories (as CtSeqPicDraw read them) at
// t / 256 of the way from `prev`'s frame: on a line whose picture is the same in both (the mode, the maps, the screens) the
// layers' scroll, mode 7's matrix, centre and scroll and the windows' edges stand between the two frames' values, and a
// sprite that kept its entry and its cell stands between its two places -- whole pixels; a change past g_seqPicBetweenReach
// (a cut, a wrap) is not a movement and takes the frame's value. t = 256 is the frame as drawn, byte for byte. `out` is
// (256 + 2 * cur->side) x 224 RGB. A stage's art past the edge (g_seqPicArt) is asked as the frame asked it -- each line in
// order, then the pixels -- under the registers between, so it stands with the layer it belongs to; what it keeps from the
// lines is the frame's again when the call returns (the next frame may have no line that sets it). Returns 0 when it cannot
// draw the frame (no record).
typedef struct CtSeqPicRec {
  int valid, side, skip, skipModes;
  const CtSeqPicTunnel* tunnel;
  CtSeqPicArtFn art;                                                   // (the art the frame drew with, NULL = none)
  CtSeqPicRecLine line[225];
  uint16_t oam[256]; uint8_t highOam[32];
} CtSeqPicRec;
extern CtSeqPicRec* g_seqPicRec;
extern int g_seqPicBetweenReach;
extern long g_seqPicBetweenStat[3];   // (probe) lines: still, moved between, changed past the reach
int CtSeqPicBetween(const CtSeqPic* p, const CtSeqPicRec* cur, const CtSeqPicRec* prev, int t, uint8_t* out);
// ...and the same frame at k x (k 1..4; `out` (256 + 2 * cur->side) * k x 224 * k RGB) with the places finer than a pixel:
// the layers' scroll and the sprites stand k times finer between the two frames (each sub-sample of a pixel drawn whole from
// the places it sees; mode 7, the windows, the brightness as in CtSeqPicBetween). At t = 256 it is the frame, each pixel
// k x k. g_seqPicBetweenPics: how many whole-pixel pictures the last call drew.
int CtSeqPicBetweenK(const CtSeqPic* p, const CtSeqPicRec* cur, const CtSeqPicRec* prev, int t, int k, uint8_t* out);
extern int g_seqPicBetweenPics;
// (measurement) 1: the frames between stand mode 7's centre and scroll in whole steps, as before 2026-12-14 (CT_SEQBETWEEN_WHOLE).
extern int g_seqPicBetweenWhole;
extern int g_seqPicBetweenFixStill;   // (measurement) 1: the fixed colour stays the frame's between, as before 2026-12-15

// A stepped stage's picture. It sees no WRAM and leaves sp as it was; a frame may go undrawn.
void CtSeqStagePicDraw(const CtSeqStagePic* sp, uint8_t* rgb);

#endif
