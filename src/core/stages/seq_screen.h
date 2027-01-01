// seq_screen.h -- the sequence stages' screen: what a stage's code writes to, with no pixel drawn. disasm/notes/seq_picture.md.
//
// A $C3 stage draws by writing the display registers ($2100-$213F) in its NMI and per line through HDMA, and by filling
// VRAM, CGRAM and OAM. Its port fills a CtSeqPic the same way (the arrays directly, the registers through CtSeqPicWrite
// with the hardware's latches). CtSeqPicStep walks the lines, the HDMA tables rewriting the registers between them, and
// keeps each line's registers; the drawing (seq_pic.h) works from that record.
#ifndef CT_SEQ_SCREEN_H
#define CT_SEQ_SCREEN_H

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
// The stage's frame: the step, after the frame's code: `w`'s HDMA tables read into sp->lines, then
// CtSeqPicStep into sp->walked. Its drawing is seq_pic.h's CtSeqStagePicDraw.
void CtSeqStagePicStep(CtSeqStagePic* sp, const uint8_t* w);

// The gate warp's tunnel past the screen's edges, in the sides and in the taller picture's lines (no sprite
// past the 256). Its rays are sprites on the sub screen, a texture over the picture: here one quarter of
// it, mirrored about the screen's centre as the sprites are: [rows from the centre][columns from it], a CGRAM index, 0 =
// clear. scale: mode 7's (M7A and M7D) on the line so many rows from the centre. While it is set window 1 is the tunnel's
// disc, round past the edges too (no curtain) and between two frames.
enum { CT_SEQ_TUNNEL_W = 272, CT_SEQ_TUNNEL_H = 224 };                // (half of the widest and of the tallest picture)
typedef struct CtSeqPicTunnel {
  uint8_t rays[CT_SEQ_TUNNEL_H][CT_SEQ_TUNNEL_W];
  int16_t scale[CT_SEQ_TUNNEL_H];
} CtSeqPicTunnel;

// ---- The sprites a line meets, as the step counts them and the drawing places them ----
static const uint8_t kObjSize[8][2] = { {8, 16}, {8, 32}, {8, 64}, {16, 32}, {16, 64}, {32, 64}, {16, 32}, {16, 32} };
// The sprite a line's evaluation starts from: the first, or under priority rotation the one at the OAM address.
static inline int oamFirst(const CtSeqPic* p) { return (p->r[0x03] & 0x80) ? (p->oamAdr & 0xFE) : 0; }
// A sprite's size and its column (-256..255), by its OAM word index.
static inline int spriteSize(const CtSeqPic* p, int objSize, int idx) { return kObjSize[objSize][(p->highOam[idx >> 3] >> ((idx & 7) + 1)) & 1]; }
static inline int spriteX(const CtSeqPic* p, int idx) {
  const int x = (p->oam[idx] & 0xFF) | (((p->highOam[idx >> 3] >> (idx & 7)) & 1) << 8);
  return x > 255 ? x - 512 : x;
}
// The sprites a line meets, from OAM word `idx` round: the first `most` into `list`. Returns how many were kept; *over = 1
// when there was one more.
static inline int spritesOnLine(const CtSeqPic* p, int objSize, int idx, int line, int most, uint8_t* list, int* over) {
  const int tallest = kObjSize[objSize][1];
  int found = 0;
  *over = 0;
  for (int i = 0; i < 128; i++) {
    const uint8_t y = (uint8_t)(p->oam[idx] >> 8), row = (uint8_t)(line - y);
    if (row < tallest) {                                               // (most sprites are far from the line: no size looked up)
      const int size = spriteSize(p, objSize, idx);
      if (row < size && spriteX(p, idx) > -size) {
        if (found == most) { *over = 1; break; }
        list[found++] = (uint8_t)idx;
      }
    }
    idx = (idx + 2) & 0xFF;
  }
  return found;
}
static inline int sliverShows(int x) { return x > -8 && x < 256; }

#endif
