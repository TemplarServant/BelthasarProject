// seq_pic.h -- the sequence stages' picture: a native compositor rather than the vendored PPU (src/seq_ppu.c remains for
// the translated stages). disasm/notes/seq_picture.md.
//
// A $C3 stage draws by writing the display registers ($2100-$213F) in its NMI and per line through HDMA, and by filling
// VRAM, CGRAM and OAM. Its port fills a CtSeqPic the same way (the arrays directly, the registers through CtSeqPicWrite
// with the hardware's latches). CtSeqPicStep walks the lines, the HDMA tables rewriting the registers between them, and
// keeps each line's registers; CtSeqPicDraw draws the lines from that record and changes nothing. The composition follows snes/ppu.c, the oracle's PPU (layer order by mode, 2/4/8 bpp, offset per tile, mode 7,
// windows, colour math, the sprites' 32 / 34 limits), over the register bytes with no bus and no clock.
#ifndef CT_SEQ_PIC_H
#define CT_SEQ_PIC_H

#include <stdint.h>
#include "frame.h"   // CtFrameStageLines

typedef struct CtSeqPic {
  uint16_t vram[0x8000];
  uint16_t cgram[256];
  uint16_t oam[256];        // the 512-byte table as 256 words (x / y, then tile / attributes)
  uint8_t  highOam[32];
  uint8_t  r[0x40];         // the last byte written to each register $2100-$213F
  uint16_t hofs[4], vofs[4];
  uint8_t  scrollPrev, scrollPrev2;
  int16_t  m7[8];           // M7A M7B M7C M7D M7X M7Y M7HOFS M7VOFS
  uint8_t  m7prev;
  uint8_t  fix[3];          // COLDATA: red, green, blue
  uint8_t  mosaicStart;     // the line the last $2106 write took effect on (1 when written in the vblank)
  // OAM's address as the PPU keeps it ($2102 / $2103, advanced by $2104 writes and $2138 reads, put back at each vblank that is
  // not forced blank) -- sprite evaluation starts there under priority rotation, and a stage's code reads OAM through $2138 --
  // and what the last frame's sprite evaluation found (STAT77's range-over / time-over), with PPU1's open bus.
  uint8_t  oamAdr, oamAdrWritten, oamInHigh, oamInHighWritten, oamSecond, oamBuffer;
  uint8_t  rangeOver, timeOver, ppu1OpenBus;
} CtSeqPic;

// One HDMA channel as the stage programmed it ($43x0-$43x7).
typedef struct CtSeqPicHdma {
  uint8_t  dmap;            // $43x0: bit 6 indirect, bits 0-2 the transfer mode
  uint8_t  bAdr;            // $43x1
  uint16_t aAdr;            // $43x2/$43x3
  uint8_t  aBank;           // $43x4
  uint8_t  indBank;         // $43x7
} CtSeqPicHdma;

typedef uint8_t (*CtSeqPicRead)(void* ctx, uint32_t adr);   // a byte of WRAM, as HDMA reads its tables

void CtSeqPicReset(CtSeqPic* p);
// A register write ($21xx, adr = xx), in the vblank (line 0) or by HDMA at a line's end (line = the line just drawn).
void CtSeqPicWrite(CtSeqPic* p, uint8_t adr, uint8_t val, int line);
// A register read the stage's code makes ($2138 OAM data, $213E STAT77): the PPU's answer, its side effects (the OAM address, the
// open bus) kept.
uint8_t CtSeqPicReg(CtSeqPic* p, uint8_t adr);
// The HDMA tables as they stand now, turned into what each line writes. The only reader of the tables.
void CtSeqPicLinesFill(CtFrameStageLines* out, const CtSeqPicHdma ch[8], uint8_t hdmaen, CtSeqPicRead rd, void* ctx);
// The registers a line is drawn with (the HDMA's writes of the lines above in).
typedef struct CtSeqPicRecLine {
  uint8_t r[0x40]; uint16_t hofs[4], vofs[4]; int16_t m7[8]; uint8_t fix[3], mosaicStart, oamAdr;
} CtSeqPicRecLine;
// What one frame's step hands to its drawing: line 0 = the registers before the HDMA's first transfer, then lines 1-224.
typedef struct CtSeqPicWalked {
  CtSeqPicRecLine line[225];
  int blankFrom;            // the picture's first row (0-223) an interrupt blanked, down to the last; 224 = none
} CtSeqPicWalked;
// The frame's step, no pixels: the HDMA's first transfer, then lines 1..224, each with its sprites counted and followed by
// its transfer, all from `lines` (NULL: no HDMA). It leaves p as the stage's code reads it (the registers, STAT77's flags,
// the OAM address) and the lines' registers in `walked`.
void CtSeqPicStep(CtSeqPic* p, const CtFrameStageLines* lines, CtSeqPicWalked* walked);
// The frame's pixels, from p's memories (VRAM, CGRAM, OAM) and `walked`. rgb is 256 x 224 RGB888 (NULL: only the mods'
// buffers below are drawn).
void CtSeqPicDraw(const CtSeqPic* p, const CtSeqPicWalked* walked, uint8_t* rgb);
// The widescreen (a host mod, src/settings.h; never set by a grading harness): g_seqPicWideSide > 0 draws that many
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
// The gate warp's tunnel past the screen's edges, in the sides and in the taller picture's lines (NULL: every other native
// stage; no sprite past the 256). Its rays are sprites on the sub screen, a texture over the picture: here one quarter of
// it, mirrored about the screen's centre as the sprites are: [rows from the centre][columns from it], a CGRAM index, 0 =
// clear. scale: mode 7's (M7A and M7D) on the line so many rows from the centre. While it is set window 1 is the tunnel's
// disc, round past the edges too (no curtain) and between two frames.
enum { CT_SEQ_TUNNEL_W = 272, CT_SEQ_TUNNEL_H = 224 };                // (half of the widest and of the tallest picture)
typedef struct CtSeqPicTunnel {
  uint8_t rays[CT_SEQ_TUNNEL_H][CT_SEQ_TUNNEL_W];
  int16_t scale[CT_SEQ_TUNNEL_H];
} CtSeqPicTunnel;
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

// A stage's picture: the compositor's state plus what the stage's code sets around it -- the HDMA channels it programmed, HDMAEN,
// and the data ports' addresses ($2116 / $2115 VRAM, $2121 CGRAM) its DMAs go through.
typedef struct CtSeqStagePic {
  CtSeqPic p;
  CtSeqPicHdma ch[8];
  uint8_t hdmaen;           // $420C (the stage NMI writes it from $038C, C3/08FD)
  CtFrameStageLines lines;  // ...and what they wrote in the last frame stepped, line by line
  CtSeqPicWalked walked;    // that frame's step, for its drawing
  uint16_t vaddr;           // $2116
  uint8_t vmain;            // $2115
  uint8_t cgadd;            // $2121
  uint16_t joy;             // $4218 / $4219, the pad's auto-read (the race's 16-bit `SBC $4217` reads $4218 with it)
  uint8_t thread;           // where the stage's main thread waits (the stage's own numbering; 0 = its idle loop)
} CtSeqStagePic;
// A DMA from WRAM into the PPU's data ports, as a stage's code issues it ($43x0 / $43x1 = dmap / bbad, from WRAM byte `src`,
// `n` bytes; DMAP bit 3 = the fixed source): $2118 / $2119 (VRAM through the port's address and VMAIN), $2122 (CGRAM), $2104
// (OAM, from the address the stage set -- 0 in every stage measured). Reads `w` as the 128 KB WRAM ($7E at 0).
void CtSeqStagePicDma(CtSeqStagePic* sp, const uint8_t* w, uint8_t dmap, uint8_t bbad, uint32_t src, unsigned n);
// One byte the CPU stores to $2118 (`high` 0) or $2119 (`high` 1): through the port's address, stepped as VMAIN says.
void CtSeqStagePicVramWrite(CtSeqStagePic* sp, int high, uint8_t v);
// ...and `$2139 / $213A` into WRAM: VRAM read back through the port (its read buffer's one-word lag, VMAIN's step).
void CtSeqStagePicVramRead(CtSeqStagePic* sp, uint8_t* w, uint32_t dst, unsigned n);
// The same through $2139 / $213A in turn (a DMA in mode 1 from $2139: low, high, low, ...): the buffer -- loaded from the word at
// the address when $2116 was written -- refills and the address steps on the read VMAIN bit 7 names ($213A when set, $2139 when
// clear), so with VMAIN $80 the first word comes twice.
void CtSeqStagePicVramReadWords(CtSeqStagePic* sp, uint8_t* w, uint32_t dst, unsigned n);
// The stage's frame, in two calls. The step, after the frame's code: `w`'s HDMA tables read into sp->lines, then
// CtSeqPicStep into sp->walked. The drawing sees no WRAM and leaves sp as it was; a frame may go undrawn.
void CtSeqStagePicStep(CtSeqStagePic* sp, const uint8_t* w);
void CtSeqStagePicDraw(const CtSeqStagePic* sp, uint8_t* rgb);

#endif
