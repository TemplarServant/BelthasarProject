// menu_priv.h -- what menu.c shares with the menu_*.c files split out of it (D8). Not a public API (menu.h is).
#ifndef MENU_PRIV_H
#define MENU_PRIV_H
#include <stdint.h>
#include "menu.h"

const int8_t* mWinGrad(int opt);                                    // the window gradient (C2/86DD)
void mChromeTMPal2(uint8_t* fb, const uint16_t* tm, int mode, const uint8_t (*pal)[16][3], const int8_t* d5);
void mText(const CtMenuHost* h, uint8_t* fb, const char* s, int x, int y);
void mBlitRGBA(uint8_t* fb, const unsigned char* rgba, int w, int hh, int x0, int y0);
void mBlitRGBAFlipV(uint8_t* fb, const unsigned char* rgba, int w, int hh, int x0, int y0);
void mBlitPartySpr(const CtMenuHost* h, uint8_t* fb, int charId, int cx, int feetY, int dim);
int mItemDesc(int id, char* out, int cap);                         // an item's stored description (CC/2EB1)
extern int mDim;                        // the dim pass the screens draw under
extern const uint16_t* mSprWpn;         // the party sprites' weapon page
const uint8_t* mSlotGlyph(const uint8_t (*pal)[16][3], int ti, int pl);
const uint8_t* mChromeInk(const uint8_t (*pal)[16][3], int pl, int v);
void mHandCursor(const CtMenuHost* h, uint8_t* fb, int x, int y);   // the hand cursor
void mNumR(const CtMenuHost* h, uint8_t* fb, int v, int xRight, int y);
void mStatCap(const CtMenuHost* h, uint8_t* fb, int v, int cap, int xRight, int y);
void mBlit16(uint8_t* fb, const uint32_t blob[16][16], int x0, int y0);
void mGlyph(const CtMenuHost* h, uint8_t* fb, int code, int x, int y);

void mRomWindowCells(const CtMenuHost* h, uint16_t* tm, const uint8_t* a, int d8C);   // a ROM window list (op 04) into a tilemap (menu_save.c)
uint8_t mnuRom(long off);                                          // a byte of the baked menu ROM tables
void mCodeAt(const CtMenuHost* h, uint8_t* fb, int code, int x, int y);
void mBarVwf(const CtMenuHost* h, uint8_t* fb, const char* s, int x, int y, const uint8_t tone[4][3]);

#endif
