// png.h - PNG pictures, read; and those of up to 16 colours, written (the art packs' files, artpack.h). Written here from the
// format's specification (PNG, zlib, deflate), so that no library is needed. A pack may come from anywhere: every size,
// index and length in a file is checked before it is used.
#ifndef CT_PNG_H
#define CT_PNG_H
#include <stdint.h>
#include <stdio.h>

typedef struct CtPng {                     // a picture; CtPngFree
  uint8_t* rgba;                           // its colours, four bytes a pixel (16-bit samples: their high byte)
  uint8_t* index;                          // an indexed picture's own indexes, a byte each; NULL for the other kinds
  uint8_t plte[256 * 3]; int colours;      // ...and its palette
  int clears;                              // the file says what is transparent (else nothing is)
} CtPng;
// Reads a picture of exactly w x h, of any kind but interlaced. NULL, or why the file is refused; `got` receives the
// picture's own size where that is the reason (else 0 x 0).
const char* CtPngRead(FILE* f, int w, int h, CtPng* out, int got[2]);
void CtPngFree(CtPng* p);
// Writes `px`, a byte each, with a palette of `colours` (256 at most); every `clear`-th entry, the first one on, is transparent.
int CtPngWriteMany(FILE* f, int w, int h, const uint8_t* px, const uint8_t* rgb, int colours, int clear);
// Writes `px` (indexes 0-15) with the palette `rgb` (16 RGB); index 0 is transparent. 1 = written.
int CtPngWrite(FILE* f, int w, int h, const uint8_t* px, const uint8_t rgb[48]);
// For the .zip files too (packzip.c): the deflate stream `in`, which must come out at exactly `cap` bytes (1 = it did); the CRC
// of zip and PNG, going on from `c` (0 at the start).
int ctInflate(const uint8_t* in, size_t n, uint8_t* out, size_t cap);
uint32_t ctCrc32(uint32_t c, const uint8_t* p, size_t n);
#endif
