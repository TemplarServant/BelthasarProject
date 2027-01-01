// title_figs.h -- the figures the title's sprites are (frame.h CtTitleFigId): which package each one is and the sprites it
// gives. The machine (title_intro.c) draws them into the OAM, the drawer (title_pic.c) reads them from the frame's list.
#ifndef CT_TITLE_FIGS_H
#define CT_TITLE_FIGS_H
#include "frame.h"

uint8_t  CtTitlePkgByte(uint16_t addr);  // a byte of the overlay's sprite packages ($7E:603F..)
uint16_t CtTitleFigPkg(int id);          // a figure's package: [count+1][tile, attr, dx, dy] x n
int      CtTitleFigLarge(int id);        // 1: its sprites are 16x16 (C3/0D5E), else 8x8 (C3/0D0E)
const char* CtTitleFigName(int id);
void     CtTitleFigAdd(CtFrameTitleFigs* f, int id, int first, int x, int y);

typedef struct CtTitleSprite { int16_t x; uint8_t y, tile, attr, size; int8_t fig; } CtTitleSprite;   // (fig -1: text)
// The sprites a list of figures stands for, in the OAM's order. Returns how many.
int CtTitleFigSprites(const CtFrameTitleFigs* f, CtTitleSprite out[128]);
#endif
