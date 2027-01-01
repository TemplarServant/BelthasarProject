// menu_pic.c - the menus' drawers that read a frame part alone (docs/DECOUPLING_PLAN.md, phase P3): the Item screen
// (C2/AA34) and the lists' scroll bar. The parts (frame.h) are filled once a frame by menu.c / menu_config.c; no WRAM is
// read here. The menu's text and art helpers are menu_priv.h's.
#include <string.h>
#include "menu.h"
#include "tables/menu_icons.h"        // the ribbon's icons
#include "tables/menu_chrome.h"       // the BG2 chrome's tiles and colours
#include "tables/menu_loader.h"       // the description line's colours (ctLoaderVwfTone)
#include "tables/menu_arrow.h"        // the scroll bar's arrow
#include "tables/menu_itemoverlay.h"  // the target overlay's window cells ($FF:C0A6)
#include "tables/menu_itemdetail.h"   // the hand cursor
#include "menu_priv.h"
#include "menu_pic.h"

#define MI_BAND0 84                                /* the list's first band line (channel 3, BG1 V: 40 + 44) */
#define MI_LISTTOP 88   /* but BG1 is on from line 88 only: channel 4's TM table ($212C) is 12 (BG2 + OBJ) on lines
                          72-87 and 13 on 88-207, so the slide's first rows cut there */

void mHand(uint8_t* fb, const CtFrameHand* o) {
  if (o->on) mBlitRGBA(fb, itemCursorRGBA, ITEMCURSOR_W, ITEMCURSOR_H, o->x, o->y);
}
// One member's panel at (x, y): name, LV, HP, MP (the attack / defense row is mPanelAtkDefRow's).
void mPanelDraw(const CtMenuHost* h, uint8_t* fb, int x, int y, const CtFrameMenuPanel* o, int textInset, int dim) {
  CtMenuPanel p = { .charId = o->charId, .hp = o->hp, .hpMax = o->hpMax, .mp = o->mp, .mpMax = o->mpMax, .lv = o->lv,
                    .hpLow = o->hpLow, .hpMaxDim = mToneDim(o->hpMaxTone) };
  memcpy(p.name, o->name, sizeof p.name - 1);
  mCharPanel(h, fb, x, y, &p, textInset, dim);
}
void mScrollbar(uint8_t* fb, const CtFrameScrollbar* bar) {
  // OAM 30 (the up arrow) is in front of OAM 31 where the two overlap (the lower index wins), so it is painted last.
  if (bar->down) mBlitRGBAFlipV(fb, ctMenuArrow, 16, 16, bar->x, bar->yDown);
  if (bar->up) mBlitRGBA(fb, ctMenuArrow, 16, 16, bar->x, bar->yUp);
}
// One list row at text line y. Field-usable items (Tonic, ...) draw yellow, the rest white; only the icon and the name
// are coloured, the ":" and the count stay white.
static void mItemRow(const CtMenuHost* h, uint8_t* fb, const CtFrameItemRow* r, int y) {
  if (!r->id) return;
  mDim = r->usable ? 3 : 0;
  if (r->icon >= 0) mCodeAt(h, fb, r->icon, 40, y);
  mTextRaw(h, fb, r->name, 48, y);
  mDim = 0;
  if (h->drawGlyph) h->drawGlyph(fb, 0x2D, 128, y);       // ": count CATEGORY"; under target select the overlay covers
  mNumR(h, fb, r->count, 152, y);                         //   these columns; on C2/AF42's two build frames they are
  if (r->category[0]) mTextRaw(h, fb, r->category, 160, y);  //   still on screen
}
// C2/AFB5's offset-per-tile window ($FF:C0A6 at (2,32) 14 x 16, shown at map x = (x + 144) & 255, map y = y + 176 over
// x 128..231, y 80..207): the target overlay's and the equipment info panel's (C2/AE91 starts with the same JSR).
static void mItemOverlayWindow(const MenuChromeLook* look, uint8_t* fb) {
  MenuChromeArt art;
  mChromeArt(look, ctMenuChromePal, &art);
  const int8_t* d5 = mWinGrad(1);                           // the Item screen's window list (C2/86DD, option 1)
  for (int y = 80; y < 208; y++) {
    int my = y + 176, r = (my >> 3) - 32;
    if (r < 0 || r >= 16) continue;
    for (int x = 128; x < 232; x++) {
      int mx = (x + 144) & 255, c = (mx >> 3) - 2;
      if (c < 0 || c >= 14) continue;
      uint16_t e = ctItemOverlayWinTM[r][c];
      int ti = (e & 0x3FF) - CT_MENU_CHROME_TILE0;
      if (ti < 0 || ti >= CT_MENU_CHROME_NTILE) continue;
      const int pl = (e >> 10) & 7;
      const uint8_t* P = art.ink[pl][mChromeTile(&art, ti, pl)[(my & 7) * 8 + (mx & 7)]];
      int c0 = (P[0] >> 3) + d5[y], c1 = (P[1] >> 3) + d5[y], c2 = (P[2] >> 3) + d5[y];   // a window tile: the ramp
      c0 = c0 < 0 ? 0 : c0 > 31 ? 31 : c0; c1 = c1 < 0 ? 0 : c1 > 31 ? 31 : c1; c2 = c2 < 0 ? 0 : c2 > 31 ? 31 : c2;
      uint8_t* d = fb + ((size_t)y * MW + x) * 3;
      d[0] = (uint8_t)mExp5(c0); d[1] = (uint8_t)mExp5(c1); d[2] = (uint8_t)mExp5(c2);
    }
  }
}
// The equipment info panel over that window: string $22 of $FF:C457, the users' names, the label C2:AF3A[type] and the
// value. Map (col, row) shows at x = 8 col - 144, y = 8 row - 176 (mod 256). menu2_item_rest.md sec. 7.
#define IIX(c) ((8 * (c) - 144) & 255)
#define IIY(r) ((8 * (r) - 176) & 255)
static void mItemInfo(const CtMenuHost* h, uint8_t* fb, const CtFrameItemMenu* f) {
  mItemOverlayWindow(&(MenuChromeLook){ .h = h, .windows = &f->windows }, fb);
  mText(h, fb, "Can be used", IIX(4), IIY(2));
  mText(h, fb, "by", IIX(4), IIY(3));
  mGlyph(h, fb, 0x2D, IIX(6), IIY(3));
  for (int n = 0; n < f->userN; n++) mTextRaw(h, fb, f->user[n], IIX(4 + (n % 2) * 6), IIY(6 + n / 2));   // (05 .. FF 05: five cells and one)
  if (f->infoKind == 0) { mText(h, fb, "Attack", IIX(4), IIY(12)); mGlyph(h, fb, 0x2D, IIX(10), IIY(12)); }
  else if (f->infoKind <= 2) { mText(h, fb, "Defense", IIX(4), IIY(12)); mGlyph(h, fb, 0x2D, IIX(11), IIY(12)); }
  mNumR(h, fb, f->infoValue, IIX(15), IIY(12));           // three digits at cols 12-14
}
// ---- The target overlay (C2/B17F -> C2/AF42), offset-per-tile ----
// C2/AFB5's BG3 rows (0x6090 H, 0x60AF V) put lines 80-207 in mode 2, so screen columns 16-28 show BG1/BG2 at (x + 144,
// y + 176): the window $FF:C0A6 built and C2/AFED's three member panels. The party's sprites stand at C2:B045's words.
// menu2_item_rest.md.
static void mItemOverlay(const CtMenuHost* h, uint8_t* fb, const CtFrameItemMenu* f) {
  mItemOverlayWindow(&(MenuChromeLook){ .h = h, .windows = &f->windows }, fb);
  for (int k = 0; k < 3; k++) {                             // BG1: C2/AFED's panels
    const CtFrameMenuPanel* o = &f->member[k].panel;
    if (!o->on) continue;
    mPanelDraw(h, fb, MP_X + 112, 72 + 40 * k, o, 8, 0);
    mPanelAtkDefRow(h, fb, 120, 112 + 40 * k, o->charId, o->attack, o->defense, 0);
  }
  // OBJ: the party at C2:B045, prio 2. C2/F657 walks the blocks in their order ($1800 + 0x40 n, n = the character), and
  // the first in the OAM lies on top: where two sprites overlap (a kneeling member over the next panel's) the lower
  // character id covers the higher -- drawn here from the highest id down.
  for (int c = 6; c >= 0; c--) for (int k = 0; k < 3; k++) {
    const CtFrameItemMember* o = &f->member[k];
    if (o->panel.on && o->panel.charId == c) mBlitPartySprPose(h, fb, c, o->pose, o->cx, o->feetY, 0, mWeapon(&f->weapons, c));
  }
  for (int k = 0; k < 3; k++) mHand(fb, &f->member[k].hand);
  mHand(fb, &f->nav);                                       // the nav hand (prio 3)
  for (int k = 0; k < 3; k++) {
    const CtFrameItemMember* o = &f->member[k];
    if (o->pop >= 0) mItemPopDigits(h, fb, o->pop, f->popDigits, o->popX, o->popY, f->popPal);
  }
}
// The Item screen, its background too.
void CtMenuDrawItem(const CtMenuHost* host, uint8_t* fb, const CtFrameItemMenu* f) {
  if (!host || !fb) return;
  CtMenuHost art = *host; art.mem = NULL;                   // (the text and the art alone)
  const CtMenuHost* h = &art;
  CtMenuChrome(&(MenuChromeLook){ .h = h, .windows = &f->windows }, fb, f->preview ? 0 : 2, 1, 0);
  // The header window: the selected (orange) Item ribbon icon at (24,24) and the two action labels, "Use/Move" (the
  // list/move context) and "Organize" (the sort). Both labels stay white; the hand marks the selected one.
  mBlitIcon(fb, ctMenuIconSel[1], MI_HX + 16, MI_HY + 16);
  mText(h, fb, "Use/Move", MI_HX + 48, MI_HY + 24);
  mText(h, fb, "Organize", MI_HX + 144, MI_HY + 24);
  if (f->desc[0]) {
    if (h->vwfDraw) h->vwfDraw(fb, f->desc, 24, 60, ctLoaderVwfTone);   // C2/FA49 is a VWF render (the shop's too), lines 60-67
    else mTextRaw(h, fb, f->desc, 24, 60);
  }
  uint8_t* list = f->slide ? mListStrip : fb;               // (a slide moves the rows as one strip, cut to the bands)
  if (f->slide) mListStripClear();
  for (int k = 0; k < f->rowN; k++) mItemRow(h, list, &f->row[k], MI_ROW0 + (f->row0 + k) * MI_ROWH);
  if (f->slide) mListStripBlit(fb, MI_LISTTOP, MI_BAND0 + CT_ITEM_ROWS * MI_ROWH, f->slide);
  mHand(fb, &f->pinned);                                    // the pinned hand first: the steady nav hand wins when both
  mHand(fb, &f->nav);                                       //   land on the same row
  mScrollbar(fb, &f->bar);
  if (f->info) mItemInfo(h, fb, f);
  if (f->overlay) mItemOverlay(h, fb, f);
}

// A menu's screen, and the ribbon's box over it: every menu picture goes through here.
void CtMenuPictureDraw(uint8_t* fb, const CtFrameMenu* f) {
  const CtMenuHost* const h = &f->host;
  switch (f->kind) {
    case CT_MENU_PIC_BLACK:    memset(fb, 0, (size_t)MW * MH * 3); break;
    case CT_MENU_PIC_LOAD:     memset(fb, 0, (size_t)MW * MH * 3); CtMenuDrawLoader(h, fb, &f->save); break;
    case CT_MENU_PIC_MODE:     CtMenuDrawAtbSel(h, fb, &f->atbSel); break;
    case CT_MENU_PIC_NAME:     CtMenuDrawName(h, fb, &f->naming); break;
    case CT_MENU_PIC_SHOP:     CtMenuDrawShop(h, fb, &f->shop); break;
    case CT_MENU_PIC_EQUIP:    CtMenuDrawEquip(h, fb, &f->equip); break;
    case CT_MENU_PIC_ITEM:     CtMenuDrawItem(h, fb, &f->item); break;
    case CT_MENU_PIC_TECH:     CtMenuDrawTech(h, fb, &f->tech); break;
    case CT_MENU_PIC_CONFIG:   CtMenuDrawConfig(h, fb, &f->config); break;
    case CT_MENU_PIC_FORM:     CtMenuDrawForm(h, fb, &f->form); break;
    case CT_MENU_PIC_SAVE:     CtMenuDrawSave(h, fb, &f->save); break;
    case CT_MENU_PIC_EXCHANGE: CtMenuDrawExch(h, fb, &f->exchange); break;
    case CT_MENU_PIC_NONE:     CtMenuRenderPlaceholder(h, fb, f->screen); break;
  }
  if (f->ribbon >= 0) CtMenuDrawRibbon(fb, f->ribbon);
}
