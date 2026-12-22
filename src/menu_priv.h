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

void mBlitPartySprPose(const CtMenuHost* h, uint8_t* fb, int charId, int pose, int cx, int feetY, int dim);
const uint8_t* mChromeGlyph(int ti);                               // a chrome tile's pixels, in the loaded window colour
void mScrollbar(uint8_t* fb, const CtFrameScrollbar* bar);          // C2/8BB8's arrows (menu_pic.c)
void mPanelAtkDefRow(const CtMenuHost* h, uint8_t* fb, int textInset, int y, int charId, int attack, int defense, int dim);
void mCharPanel(const CtMenuHost* h, uint8_t* fb, int x, int y, const CtMenuPanel* p, int textInset, int dim);
void mItemPopDigits(const CtMenuHost* h, uint8_t* fb, int value, int positions, int cx, int y, long palOff);
void mPartyPanels(const CtMenuHost* h, uint8_t* fb, int textInset, int focusChar);
void mPartySprites(const CtMenuHost* h, uint8_t* fb);
void mTechMpUsed(const CtMenuHost* h, uint8_t* fb, int mpSlot, int mpUsed);
void mTechMpUsedOne(const CtMenuHost* h, uint8_t* fb, int panel, int mpUsed, int curMp);
const uint8_t* mTechObjRows(const CtMenuHost* h);
void mTechTabs(uint8_t* fb, int active);
extern const uint8_t* mSprRowsOn;   // the menu sprite rows the screens turn on

void mBlitIcon(uint8_t* fb, const uint8_t* rgba, int x0, int y0);
void mChromeTMPal2L(uint8_t* fb, const uint16_t* tm, int mode, const uint8_t (*pal)[16][3],
                           const int8_t* d5, int csTone);
void mFormSprites(const CtMenuHost* h, uint8_t* fb, const uint8_t* pan);
void mPanelAtkDefOne(const CtMenuHost* h, uint8_t* fb, int textInset, int y, int charId, int dim);
extern uint8_t* mChromeZero;   // mChromeTMPal2L marks colour-0 pixels here when set
extern int mHandFlip;          // the hand cursor drawn mirrored
#define MFORM_LOCKMASK(id) ((uint8_t)(0x80u >> ((id) & 7)))   // FF/F9BB[id]

void mBlitIndexed(uint8_t* fb, const uint8_t* idx, int w, int hh, int x0, int y0, const uint32_t* pal);
const uint32_t* mDimPal(const uint32_t* pal);
void mDetailRight(const CtMenuHost* h, uint8_t* fb, int charId, int equipSel);   // the opt0 detail (menu_equip.c)
void mPanelAtkDef(const CtMenuHost* h, uint8_t* fb, int textInset, int focusChar);   // the party panel's 4th row

#ifndef MW
#define MW 256
#define MH 224
#endif
#define MP_X   16    /* the party panel column */
#define MP_PITCH 48  /* the party panels' pitch */
#define CT_MENU_EQUIP_MARBLE_Y  (26 * 8)   /* top of the bottom marble strip */
#define MP_SPR_CX_TECH 28   /* Tech-screen sprite centre x */
const uint16_t* mChromeApplyCharSel(const uint16_t* tm, uint16_t* scratch, int selSlot);
void mChromeRowsTM(uint8_t* fb, const uint16_t* tm, int rowLo, int rowHi, int colLo, int colHi, int yShift,
                          int csDim, int clipTop, int clipBot);
int mEqPrevDim(int k);
void mEqPrevSet(const CtMenuHost* h, int charId, int gearSlot, int candId);
int mEqPrevVal(const uint8_t* sh, int k);
const uint8_t* mEquipIcon(int itemId);
int mExp5(int c5);
void mListStripBlit(uint8_t* fb, int y0, int y1, int o);
void mListStripClear(void);
int mPanelRowSlot(const uint8_t* mem, int row);
int mRowChar(const uint8_t* mem, int row, int fallback);
void mTimeGoldOf(const CtMenuHost* h, uint8_t* fb);
const int8_t* mWinGradEquipList(void);
extern const uint8_t kStatCap[7];
extern const int8_t* mChromeRowsGrad;   // the window ramp mChromeRowsTM paints with
extern int mClipBot;
extern int mClipTop;   // the rows the screens clip their blits to
extern uint8_t mEqPrevNew[11], mEqPrevOld[11];   // the Equip preview (CtMenuRecalcDerived's 11 bytes)
extern int mEqPrevOn;
extern uint8_t mListStrip[MH * MW * 3];   // the list strip the slides blit
extern int mPanelHpMaxDim;
extern int mPanelScroll;

// The Item screen's layout: a full-width header window across the top ([Item icon] then "Use/Move"), then a tall
// list window with one row per held item.
#define MI_HX  8
#define MI_HY  8
#define MI_HW  240
#define MI_HH  32
#define MI_LY  72                                  /* item-list window top = BG2 tile row 10 (y72) */
#define MI_ROW0 (MI_LY + 16)                       /* first item baseline y88 */
#define MI_ROWH 12                                 /* row pitch = the nav graph's list pitch (Y = 87 + 12*row) */

#endif
