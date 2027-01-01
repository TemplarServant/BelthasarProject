// menu_priv.h -- what menu.c shares with the menu_*.c files split out of it (D8). Not a public API (menu.h is).
#ifndef MENU_PRIV_H
#define MENU_PRIV_H
#include <stdint.h>
#include "menu.h"

const int8_t* mWinGrad(int opt);                                    // the window gradient (C2/86DD)
// How a screen draws the BG2 chrome (menu.c): the tiles and the palettes as captured, but for what the part says.
typedef struct MenuChromeLook {
  const CtMenuHost* h;                  // the ROM, which has the windows of the eight colours
  const CtFrameMenuWindows* windows;    // the windows' colours, NULL = as captured
  const CtFrameSaveSlot* slot;          // the three saves, whose buttons keep their own colours, or NULL
  const int16_t (*noMath)[2];           // each line's columns [left, right] out of the colour math, or NULL
} MenuChromeLook;
typedef struct MenuChromeArt {          // a look worked out, for the drawing of a tilemap
  const uint8_t (*window)[64];          // tiles 0x3DC-0x3EF, NULL = as captured
  const uint8_t (*slot[3])[64];         // tiles 0x300-0x313 on palettes 1-3, NULL = as any other tile
  uint8_t ink[8][16][3];                // the palettes
} MenuChromeArt;
void mChromeArt(const MenuChromeLook* look, const uint8_t (*pal)[16][3], MenuChromeArt* a);
const uint8_t* mChromeTile(const MenuChromeArt* a, int ti, int pl);   // tile `ti` (from CT_MENU_CHROME_TILE0) on palette `pl`
// Lay a tilemap under the window ramp `d5`. mode: 0 = all but the ribbon box, 1 = the ribbon box alone, 2 = everything.
void mChromeTM(const MenuChromeLook* look, uint8_t* fb, const uint16_t* tm, int mode, const uint8_t (*pal)[16][3], const int8_t* d5);
// ...a menu screen's own: screen 0 = the ribbon (opt 0..5 picks that option's layout), 1..6 = the entered screen.
void CtMenuChrome(const MenuChromeLook* look, uint8_t* fb, int screen, int opt, int mode);
void CtMenuChromeEquip(const MenuChromeLook* look, uint8_t* fb);      // ...the gear select's (three boxes on the left)
void mText(const CtMenuHost* h, uint8_t* fb, const char* s, int x, int y);      // a label: a pack may have another word for it
void mTextRaw(const CtMenuHost* h, uint8_t* fb, const char* s, int x, int y);   // a name: as it is
const char* mLabel(const CtMenuHost* h, const char* s, char* buf, int cap);     // `s`, or the pack's word written into `buf`
void mBlitRGBA(uint8_t* fb, const unsigned char* rgba, int w, int hh, int x0, int y0);
void mBlitRGBAFlipV(uint8_t* fb, const unsigned char* rgba, int w, int hh, int x0, int y0);
int mItemDesc(int id, char* out, int cap);                         // an item's stored description (CC/2EB1)
extern int mDim;                        // the dim pass the screens draw under
void mHandCursor(const CtMenuHost* h, uint8_t* fb, int x, int y);   // the hand cursor
void mNumR(const CtMenuHost* h, uint8_t* fb, int v, int xRight, int y);
void mStatCap(const CtMenuHost* h, uint8_t* fb, int v, int cap, int xRight, int y);
void mGlyph(const CtMenuHost* h, uint8_t* fb, int code, int x, int y);

void mRomWindowCells(const CtMenuHost* h, uint16_t* tm, const uint8_t* a, int d8C);   // a ROM window list (op 04) into a tilemap (menu_save.c)
uint8_t mnuRom(long off);                                          // a byte of the baked menu ROM tables
void mCodeAt(const CtMenuHost* h, uint8_t* fb, int code, int x, int y);
void mBarVwf(const CtMenuHost* h, uint8_t* fb, const char* s, int x, int y, const uint8_t tone[4][3]);

// A party sprite in its assembly frame `pose`; `weapon` = its colours 13-15 (BGR555), NULL = the init's black.
void mBlitPartySprPose(const CtMenuHost* h, uint8_t* fb, int charId, int pose, int cx, int feetY, int dim, const uint16_t* weapon);
static inline const uint16_t* mWeapon(const CtFrameMenuWeapons* w, int charId) {
  return w->on && charId >= 0 && charId < 7 ? w->colour[charId] : NULL;
}
void mHand(uint8_t* fb, const CtFrameHand* o);                      // a hand cursor (menu_pic.c)
int mPanelFill(const uint8_t* mem, int slot, CtFrameMenuPanel* o);  // roster slot `slot`'s panel (menu_pic.c); 0 = empty
void mPanelDraw(const CtMenuHost* h, uint8_t* fb, int x, int y, const CtFrameMenuPanel* o, int textInset, int dim);
void mScrollbar(uint8_t* fb, const CtFrameScrollbar* bar);          // C2/8BB8's arrows (menu_pic.c)
void mPanelAtkDefRow(const CtMenuHost* h, uint8_t* fb, int textInset, int y, int charId, int attack, int defense, int dim);
void mCharPanel(const CtMenuHost* h, uint8_t* fb, int x, int y, const CtMenuPanel* p, int textInset, int dim);
void mItemPopDigits(const CtMenuHost* h, uint8_t* fb, int value, int positions, int cx, int y, long palOff);
extern const uint8_t* mSprRowsOn;   // the menu sprite rows the screens turn on

void mBlitIcon(uint8_t* fb, const uint8_t* rgba, int x0, int y0);
extern uint8_t* mChromeZero;   // mChromeTM marks colour-0 pixels here when set
extern int mHandFlip;          // the hand cursor drawn mirrored
#define MFORM_LOCKMASK(id) ((uint8_t)(0x80u >> ((id) & 7)))   // FF/F9BB[id]

void mBlitIndexed(uint8_t* fb, const uint8_t* idx, int w, int hh, int x0, int y0, const uint32_t* pal);
const uint32_t* mDimPal(const uint32_t* pal);

#ifndef MW
#define MW 256
#define MH 224
#endif
#define MP_X   16    /* the party panel column */
#define MP_PITCH 48  /* the party panels' pitch */
#define CT_MENU_EQUIP_MARBLE_Y  (26 * 8)   /* top of the bottom marble strip */
#define MP_SPR_CX_TECH 28   /* Tech-screen sprite centre x */
const uint16_t* mChromeApplyCharSel(const uint16_t* tm, uint16_t* scratch, int selSlot);
void mChromeRowsTM(const MenuChromeLook* look, uint8_t* fb, const uint16_t* tm, int rowLo, int rowHi, int colLo, int colHi, int yShift,
                          int csDim, int clipTop, int clipBot);
const uint8_t* mEquipIcon(int itemId);
int mExp5(int c5);
void mListStripBlit(uint8_t* fb, int y0, int y1, int o);
void mListStripClear(void);
const int8_t* mWinGradEquipList(void);
extern const uint8_t kStatCap[7];
extern const int8_t* mChromeRowsGrad;   // the window ramp mChromeRowsTM paints with
extern int mClipBot;
extern int mClipTop;   // the rows the screens clip their blits to
extern uint8_t mListStrip[MH * MW * 3];   // the list strip the slides blit

// The Item screen's layout: a full-width header window across the top ([Item icon] then "Use/Move"), then a tall
// list window with one row per held item.
#define MI_HX  8
#define MI_HY  8
#define MI_HW  240
#define MI_HH  32
#define MI_LY  72                                  /* item-list window top = BG2 tile row 10 (y72) */
#define MI_ROW0 (MI_LY + 16)                       /* first item baseline y88 */
#define MI_ROWH 12                                 /* row pitch = the nav graph's list pitch (Y = 87 + 12*row) */

#define EQ_GEAR_TOP 64                 /* the gear column's top line in place (its map row 8) */
#define EQ_GEAR_Y(i) (80 + 12 * (i))   /* equip rows, 12 px pitch */
int mWindowSlot(const uint8_t* mem, int scroll, int row);   // the $2980 slot on a row of the member window; -1 = none
void mChromeMembers(const MenuChromeLook* look, uint8_t* fb, int preview, int brightRow);   // the member select's windows (menu_equip_pic.c)
int mToneDim(int tone);                                      // a previewed value's mDim (menu_equip_pic.c)
extern uint8_t mSlideTxt[MH * MW * 3];                       // the BG1 layer the column slides move (menu_equip_pic.c)
void mSlideTxtClear(void);
void mSlideTxtBlitX(uint8_t* fb, int srcOff, int y0, int y1, int x0, int x1);
int  CtMenuWindowOp04(const uint8_t* rom, long romLen, const uint8_t* a, int d8C,
                      void (*put)(void* ctx, int c, int r, uint16_t v), void* ctx);     // C2/ED31's op 04 (menu_save.c)
// New Game +'s question, text 3 of FF:CF3B, a line each.
#define CT_LOADER_ASK1 "Start using"
#define CT_LOADER_ASK2 "which data?"
void mSaveSlotsFill(const CtMenuHost* h, CtFrameSaveMenu* f);                       // the three saves (menu_save.c)
void mSaveSummaryFill(const CtMenuHost* h, int slot, CtFrameSaveSummary* o);        // one save's bottom windows
extern uint8_t mHalfBand[MH];                                      // the lines mChromeTM halves (`math=07 half=1`)

// Shared by the files divided out of menu.c.
// The windows in one of the eight colours ($0D8C = $2991 & 7, C2/983F -> C2/C511; a save's own, C2/D266): tiles
// 0x3DC-0x3EF -- a Save slot's 0x300 + 20 v, C2/9724's eight sets -- from FF/(9E10 + v * 0x280) with C2/962E's plane 3,
// C2/ED08's FF/(B210 + v * 16) for a palette's colours 8-15, and C2/A0E7's halves of those (the dim palette 4).
// Decoded once a colour. NULL without the ROM. menu2_config_toggles.md, menu2_save_rest.md.
typedef struct MenuWindowSet { uint8_t tile[20][64], row[8][3], dimRow[8][3]; } MenuWindowSet;
// ---- The Form screen's entry gate (C2/C627) and the roster builder behind it (C2/CD2B) ----
// The screen opens when $0F0B + $0F0C >= 2 (C2/C62B-C634), else `STZ $67 / INC $68` sends it back to the ribbon. $0F0B
// = the active members not locked ($7F01DF & FF/F9BB[charId]); $0F0C = the non-empty reserves, scanned only when $0D36
// == 0 (C2/CD72). menu_open_items.md sec. 3.1/3.2.
#define MFORM_INSET  56    /* the Form panel's text column: MP_X + 56 = x 72 = tile col 9 */
enum { ITEM_POWER_MEAL = 0xC9 };                                       // C2/B32A CMP #C9
#define MSPR_D     1   /* the D (facing-down) column of a {U,D,L,R,delay} record, the menu's facing */

// menu.c
const MenuWindowSet* mWindowSet(const CtMenuHost* h, int v);
// menu_use.c
void mPowerMealRoll(uint8_t* mem);
// menu_sprites.c
const uint8_t* msprFrames(const CtMenuHost* h, int c, int ai, int* n);

#endif
