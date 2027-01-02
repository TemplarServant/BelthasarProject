// oggfile.h - an OGG Vorbis song read from the disk as it plays (oggfile.c; the decoder is vorbis/minivorbis.h, xiph.org's, unmodified).
#ifndef CT_OGGFILE_H
#define CT_OGGFILE_H
#include <stdint.h>
#include <stdio.h>
typedef struct CtOgg CtOgg;
typedef struct CtOggHead {
  uint32_t frames, rate; int channels;
  int loop; uint32_t from, to;     // LOOPSTART with LOOPLENGTH or LOOPEND: 1 a loop (`to` is the frame after its last), 0 none...
  const char* loopBad;             // ...or why the tags make none
} CtOggHead;
const char* CtOggOpen(FILE* f, CtOgg** o, CtOggHead* h);           // NULL, or why it cannot be played (good until the next call). It reads the whole file. The file stays the caller's, open until CtOggClose
int  CtOggRead(CtOgg* o, uint32_t at, uint32_t n, float* lr);      // n frames from `at`, left and right, 32768 the loudest; past the end zeros. 0 = it cannot be read
void CtOggClose(CtOgg* o);
#endif
