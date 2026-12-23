// png.h - PNG pictures of up to 16 colours, read and written (the art packs' files, artpack.h). Written here from the format's
// specification (PNG, zlib, deflate), so that no library is needed. A pack may come from anywhere: every size, index and
// length in a file is checked before it is used.
#ifndef CT_PNG_H
#define CT_PNG_H
#include <stdint.h>
#include <stdio.h>

// Reads an indexed picture of exactly w x h into `px`, a colour index a byte. NULL, or why the file is refused; `got`
// receives the picture's own size where that is the reason (else 0 x 0).
const char* CtPngRead(FILE* f, int w, int h, uint8_t* px, int got[2]);
// Writes `px` (indexes 0-15) with the palette `rgb` (16 RGB); index 0 is transparent. 1 = written.
int CtPngWrite(FILE* f, int w, int h, const uint8_t* px, const uint8_t rgb[48]);
#endif
