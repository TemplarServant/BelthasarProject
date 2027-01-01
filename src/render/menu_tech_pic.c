// menu_tech_pic.c - the drawer of the Tech screen (menu screen 3) (docs/DECOUPLING_PLAN.md, phase P3). It reads its
// frame part (frame.h) alone, filled once a frame by the screen's own file; no WRAM is read here.
#include <string.h>
#include "rom_tables.h"
#include "menu.h"
#include "romview.h"
#include "tables/menu_chrome.h"   // the BG2 chrome's tilemap, for the column's slide
#include "tables/menu_loader.h"   // the bar's colours (ctLoaderVwfTone)
#include "tables/menu_tech.h"     // the Single/Dual/Triple category tabs (BG1 tiles 0x164-0x16F)
#include "menu_priv.h"

// The Tech screen's lines without OBJ: HDMA channel 2 writes TM from $7E:9100, the record at FF/BBDA ([lines, TM]: `10
// 02 | 70 17 | 20 17 | 30 06 | 10 02 | 00`), so a sprite's rows above line 16 or under the list are not on the main
// screen. menu2_tech_screen.md.
#define ROM_TECH_TM_F 0x3FBBDAL
static const uint8_t* mTechObjRows(const CtMenuHost* h) {
  static uint8_t on[MH]; static int built;
  if (!h || !h->rom || h->romLen <= ROM_TECH_TM_F + 12) return NULL;
  if (!built) {
    const int n = CtRomByte(h->rom, 0x400000L, ROM_TECH_TM_F);
    int y = 0;
    for (int i = 0; i + 1 < n && y < MH; i += 2) {             // a direct table: `lines` of one byte
      const int cnt = CtRomByte(h->rom, 0x400000L, ROM_TECH_TM_F + 1 + i);
      const int tm = CtRomByte(h->rom, 0x400000L, ROM_TECH_TM_F + 2 + i);
      if (!cnt) break;
      for (int k = 0; k < (cnt & 0x7F) && y < MH; k++) on[y++] = (uint8_t)((tm & 0x10) != 0);
    }
    const uint8_t last = y ? on[y - 1] : 1;                    // (past the end the register keeps its last byte)
    while (y < MH) on[y++] = last;
    built = 1;
  }
  return on;
}
// The Tech screen's Single/Dual/Triple tabs (top right, BG1 tiles 0x164-0x16F). Tab `active` (0/1/2) is drawn in the
// cream selected palette, the others grey. Each tab is a 2x2 group of 8x8 tiles.
static void mTechTabs(uint8_t* fb, int active) {
  for (int t = 0; t < 3; t++) {
    int sel = (t == active) ? 0 : 1;
    for (int q = 0; q < 4; q++) {                    // TL,TR,BL,BR
      const uint8_t* g = techTabTiles[t * 4 + q];
      int ox = (q & 1) * 8, oy = (q >> 1) * 8;
      for (int yy = 0; yy < 8; yy++)
        for (int xx = 0; xx < 8; xx++) {
          int v = g[yy * 8 + xx]; if (!v) continue;  // index 0 transparent
          const uint8_t* c = techTabPal[sel][v & 15];
          int dx = techTabX[t] + ox + xx, dy = TECH_TAB_Y + oy + yy;
          if (dx >= 0 && dx < MW && dy >= 0 && dy < MH) {
            uint8_t* d = fb + ((size_t)dy * MW + dx) * 3; d[0] = c[0]; d[1] = c[1]; d[2] = c[2];
          }
        }
    }
  }
}
static void mTechSprite(const CtMenuHost* h, uint8_t* fb, const CtFrameTechMenu* f, const CtFrameTechSprite* o, int up) {
  if (o->on) mBlitPartySprPose(h, fb, o->charId, o->pose, o->cx, o->feetY - up, 0, mWeapon(&f->weapons, o->charId));
}
// One panel's "MP Used" row (string 0x20's last row; the 4th text row: name/HP/MP at +16/+24/+32): the label and, when
// a tech is highlighted, that participant's own cost $9890 (C2/BC22, per panel). C2/BA2F sets $0D5E = 4 (BG1 palette 1,
// red) when the member's MP $9A97 is below the cost. menu2_tech_screen.md.
static void mTechMpUsed(const CtMenuHost* h, uint8_t* fb, const CtFrameTechMember* o, int y) {
  if (!o->panel.on) return;
  mText(h, fb, "MP Used", 40, y + 40);
  if (o->mpUsed >= 0) {
    if ((o->panel.mp & 0xFF) < (o->mpUsed & 0xFF)) mDim = 6;
    mNumR(h, fb, o->mpUsed, 120, y + 40);
    mDim = 0;
  }
}
static void mTechPanel(const CtMenuHost* h, uint8_t* fb, const CtFrameTechMember* o, int y) {
  if (o->panel.on) mPanelDraw(h, fb, MP_X, y, &o->panel, 24, 0);   // (every panel is bright: the Tech screen dims none)
}
// The three panels at rest; a slide's old picture under it, at the window it slides to.
static void mTechColumn(const CtMenuHost* h, uint8_t* fb, const CtFrameTechMenu* f) {
  const CtFrameTechMember* m = f->member + (f->slide > 0 ? 1 : 0);
  const int up = f->slide > 0 ? MP_PITCH : 0;
  if (f->entered) {
    for (int k = 0; k < 3; k++) {
      mTechPanel(h, fb, &m[k], 8 + k * MP_PITCH);
      mTechMpUsed(h, fb, &m[k], 8 + k * MP_PITCH);
      mTechSprite(h, fb, f, &m[k].spr, 0);
    }
    return;
  }
  for (int k = 0; k < 3; k++) mTechPanel(h, fb, &m[k], 8 + k * MP_PITCH);
  for (int k = 0; k < 3; k++) mTechSprite(h, fb, f, &m[k].spr, up);
  for (int k = 0; k < 3; k++) mTechMpUsed(h, fb, &m[k], 8 + k * MP_PITCH);
}
// The column's one-member slide (C2/B5C8): its text (BG1 only: the offset-per-tile words are 20xx) and the sprites
// ($0D30) move; the boxes (BG2) stay.
static void mTechColumnSlide(const CtMenuHost* h, uint8_t* fb, const CtFrameTechMenu* f) {
  const MenuChromeLook look = { .h = h, .windows = &f->windows };
  const uint16_t* tm = ctMenuChromeEnteredTM[2];
  // The layers' band narrows for the slide: C2/B5C8 switches the HDMA set ($0D13 = 6B), and the TM table it enables
  // shows BG1 and OBJ on lines 24-151 only (TM 17 there, 02 -- BG2 alone -- above and below, against 17 on lines 16-160
  // when settled). So lines 16-23 and 152-159 are the boxes alone, and in between the boxes carry the moved text and
  // sprites.
  const int8_t* gk = mChromeRowsGrad; mChromeRowsGrad = mWinGrad(2);   // (the Tech screen's window ramp: option 2's)
  mChromeRowsTM(&look, fb, tm, 2, 2, 0, 31, 0, -1, 16, 24);
  mChromeRowsTM(&look, fb, tm, 18, 19, 0, 31, 0, -1, 152, 160);
  mChromeRowsTM(&look, fb, tm, 2, 19, 2, 14, 0, -1, 24, 152);
  mChromeRowsGrad = gk;
  // BG1 (columns 3-14: $5D44's twelve words, bit 13 = BG1 only) and the sprites ($0D30 on their OAM Y) move together:
  // the four members, drawn apart
  mListStripClear();
  for (int k = 0; k < 4; k++) {
    mTechPanel(h, mListStrip, &f->member[k], 8 + k * MP_PITCH);
    mTechMpUsed(h, mListStrip, &f->member[k], 8 + k * MP_PITCH);
    mTechSprite(h, mListStrip, f, &f->member[k].spr, 0);
  }
  const int off = f->slide + (f->slide < 0 ? MP_PITCH : 0);        // (an Up's incoming member is the strip's first row)
  for (int y = 24; y < 152; y++)
    for (int x = 16; x < 120; x++) {
      const uint8_t* s = mListStrip + ((size_t)(y + off) * MW + x) * 3;
      if (s[0] == 1 && s[1] == 2 && s[2] == 3) continue;
      memcpy(fb + ((size_t)y * MW + x) * 3, s, 3);
    }
}
// The list's rows at x144, y = 60 + 12*row. The next-to-learn tech is present but dim (C2/BDC0's $0C). Names only: the
// cost is in the panels' "MP Used".
static void mTechRow(const CtMenuHost* h, uint8_t* fb, const CtFrameTechRow* r, int y) {
  mDim = r->dim ? 2 : r->usable ? 3 : 0;
  if (r->magic) mCodeAt(h, fb, 0x2F, 144, y);
  mTextRaw(h, fb, r->name, r->magic ? 152 : 144, y);
  mDim = 0;
}
// The Tech screen, its background too.
void CtMenuDrawTech(const CtMenuHost* host, uint8_t* fb, const CtFrameTechMenu* f) {
  if (!host || !fb) return;
  CtMenuHost art = *host; art.mem = NULL;                          // (the text and the art alone)
  const CtMenuHost* h = &art;
  CtMenuChrome(&(MenuChromeLook){ .h = h, .windows = &f->windows }, fb, f->preview ? 0 : 3, 2, 0);
  if (f->overlay) mSprRowsOn = mTechObjRows(h);                    // (the screen's TM lines, for every sprite below)
  mTechColumn(h, fb, f);
  if (f->need >= 0) {
    mText(h, fb, "Skill Pts", 40, 72);
    mText(h, fb, "Need", 40, 88);
    mNumR(h, fb, f->need, 120, 88);
  }
  mTechTabs(fb, f->tab);
  uint8_t* list = f->listSlide ? mListStrip : fb;                  // (a slide moves the rows as one strip, cut to the bands:
  if (f->listSlide) mListStripClear();                             //   $7E:9300's eight of 12 lines from line 56)
  for (int i = 0; i < f->rowN; i++) mTechRow(h, list, &f->row[i], 60 + (f->row0 + i) * 12);
  if (f->listSlide) mListStripBlit(fb, 56, 56 + 12 * CT_TECH_ROWS, f->listSlide);
  for (int k = 0; k < 3; k++)                                      // the target overlay, in the list's window
    if (f->target[k].panel.on) mPanelDraw(h, fb, MP_X + 112, 48 + 32 * k, &f->target[k].panel, 8, 0);
  // the sprites, the OAM's order (C2/F657: the lowest character id on top, as the Item overlay's)
  for (int c = 6; c >= 0; c--) for (int k = 0; k < 3; k++)
    if (f->target[k].spr.charId == c) mTechSprite(h, fb, f, &f->target[k].spr, 0);
  mSprRowsOn = NULL;
  if (f->hand.on) mHandCursor(h, fb, f->hand.x, f->hand.y);
  for (int k = 0; k < 3; k++) {
    const CtFrameTechTarget* o = &f->target[k];
    if (o->pop >= 0) mItemPopDigits(h, fb, o->pop, f->popDigits, o->popX, o->popY, ROM_RESTORE_POPUP_COLOURS);   // C2/8F55's colours
  }
  if (f->bar[0]) mBarVwf(h, fb, f->bar, f->barX, 180, ctLoaderVwfTone);
  if (f->slide) {
    mTechColumnSlide(h, fb, f);
    if (f->hand.on) mHandCursor(h, fb, f->hand.x, f->hand.y);
  }
  mScrollbar(fb, &f->scrollbar);
}
