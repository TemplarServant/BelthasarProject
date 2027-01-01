// menu_form_pic.c - the drawers of the Form screen (menu screen 5) and the exchange (screen $07)
// (docs/DECOUPLING_PLAN.md, phase P3). They read their frame parts (frame.h) alone, filled once a frame by menu_form.c.
#include <string.h>
#include "menu.h"
#include "scene.h"         // CT_SPR_OX / CT_SPR_OY: the sprite composer's canvas origin (the exchange's figure)
#include "tables/menu_icons.h"    // the ribbon's icons (the Form's Exchange widget)
#include "tables/menu_chrome.h"   // the BG2 chrome's tilemaps and colours
#include "menu_priv.h"

// C2/CC4F's per-panel dim (2CC78 `LDA $0F02,X / AND #00C0`: locked 0x40 or empty 0x80): C2/ECC2 rewrites only the
// attribute byte, the palette nibble, of panel r's tile rows 2 + 6r .. 7 + 6r, columns txLo..txHi. The live roster
// decides, not the capture. menu2_form_screen.md.
static void mFormWindows(const uint16_t* tm, uint16_t* scratch, const CtFrameFormMember* o, int txLo, int txHi) {
  memcpy(scratch, tm, sizeof(uint16_t) * CT_MENU_CHROME_TMW * CT_MENU_CHROME_TMH);
  for (int r = 0; r < 3; r++) {
    int dim = o[r].dim;
    for (int ty = 2 + 6 * r; ty < 8 + 6 * r && ty < CT_MENU_CHROME_TMH; ty++)
      for (int tx = txLo; tx <= txHi; tx++) {
        uint16_t* e = &scratch[ty * CT_MENU_CHROME_TMW + tx];
        int t = *e & 0x3FF;
        // Only the window's own tiles: the ribbon box (0x3A4-0x3AC) and the marble are laid over this map afterwards
        // and keep their palettes (C2/ECC2 writes the attribute blindly; the ROM restores the box on top).
        if (!((t >= 0x3DC && t <= 0x3EF) || (t >= 0x300 && t <= 0x313))) continue;
        *e = (uint16_t)((*e & ~0x1C00) | (dim ? (4 << 10) : 0));
      }
  }
}
// One member's panel, its text at x `tx`: the four rows (the attack / defense one is tile row 6n+6).
static void mFormPanel(const CtMenuHost* h, uint8_t* fb, const CtFrameFormMember* o, int row, int tx) {
  int y = 8 + row * MP_PITCH;
  mPanelDraw(h, fb, MP_X, y, &o->panel, tx - MP_X, o->dim);
  mPanelAtkDefRow(h, fb, tx - MP_X, y + 40, o->panel.charId, o->panel.attack, o->panel.defense, o->dim);
}
// Screen $07: BG2 the captured chrome (ctMenuChromeExchTM) under the ramp of list 0 with C2/CC4F's dim on the three
// active panels, and the wave where it is transparent; BG1 the prompt's text and each panel at C2/C784's (column, row);
// OBJ the members at C2/CDE3's places (C2/CE6E), the prompt's figure and the hands. menu2_form_screen.md.
#define MEXCH_FIG_SPR 0x4F   /* the prompt's figure: C2/F422 record 0x48 of the type-1 table ($E4:F000 index 0x4F) */
static void mExchWave(uint8_t* fb, const CtFrameExchMenu* f, const uint8_t* zero) {
  // Where BG2's windows leave colour 0; line y shows the plane's line y + 1. (TMW = 04 masks BG3 by window 2 alone,
  // which is empty here, 255..0; window 1, 16..239, is the colour math's.)
  for (int y = 0; y < MH; y++) {
    int hofs = f->waveH[y & 15];
    int by = (y + 1 + f->waveV) & 0xFF;                               // (the PPU fetches line y + 1 of the BG)
    for (int x = 0; x < MW; x++) {
      if (!zero[y * MW + x]) continue;
      uint8_t* d = fb + (y * MW + x) * 3;
      d[0] = d[1] = d[2] = 0;                                  // the backdrop (CGRAM 0) unless BG3 has a colour here
      int bx = (x + hofs) & 0xFF;
      const uint8_t* cell = f->waveMap + ((by >> 3) * 32 + (bx >> 3)) * 2;
      int e = cell[0] | (cell[1] << 8);
      int t = e & 0x3FF, pl = (e >> 10) & 7, fx = bx & 7, fy = by & 7;
      if (e & 0x4000) fx = 7 - fx;
      if (e & 0x8000) fy = 7 - fy;
      if (t * 16 + 16 > CT_EXCH_WAVE_CHR_BYTES) continue;
      const uint8_t* g = f->waveChr + t * 16 + fy * 2;
      int ci = ((g[0] >> (7 - fx)) & 1) | (((g[1] >> (7 - fx)) & 1) << 1);
      if (!ci) continue;
      int cw = f->wavePal[pl][ci], r5 = cw & 31, g5 = (cw >> 5) & 31, b5 = (cw >> 10) & 31;
      d[0] = (uint8_t)((r5 << 3) | (r5 >> 2)); d[1] = (uint8_t)((g5 << 3) | (g5 >> 2));
      d[2] = (uint8_t)((b5 << 3) | (b5 >> 2));
    }
  }
}
// The prompt's cells at BG1 (6..13, 21..24) whose tile is the strip's ($0100-$013F), in BG1's palette (CGRAM 0 on: the
// menu's palettes).
static void mExchPrompt(const CtMenuHost* h, uint8_t* fb, const CtFrameExchMenu* f) {
  for (int l = 0; l < 2; l++)                                         // (a pack's line: the strip's glyphs stand four rows into its tiles)
    if (f->promptLine[l][0]) mBarVwf(h, fb, f->promptLine[l], 48, (21 + 2 * l) * 8 + 4, ctMenuChromePal[(f->promptCell[2 * l][0] >> 10) & 7]);
  for (int r = 21; r <= 24; r++) {
    if (f->promptLine[(r - 21) >> 1][0]) continue;
    for (int c = 6; c <= 13; c++) {
      int e = f->promptCell[r - 21][c - 6], t = e & 0x3FF, pl = (e >> 10) & 7;
      if (t < 0x100 || t >= 0x100 + CT_EXCH_PROMPT_TILES) continue;
      const uint8_t* g = f->promptChr + (t - 0x100) * 32;
      for (int yy = 0; yy < 8; yy++)
        for (int xx = 0; xx < 8; xx++) {
          int fy = (e & 0x8000) ? 7 - yy : yy, fx = (e & 0x4000) ? xx : 7 - xx;
          int ci = ((g[fy * 2] >> fx) & 1) | (((g[fy * 2 + 1] >> fx) & 1) << 1) | (((g[16 + fy * 2] >> fx) & 1) << 2) |
                   (((g[17 + fy * 2] >> fx) & 1) << 3);
          if (!ci) continue;
          uint8_t* d = fb + ((r * 8 + yy) * MW + c * 8 + xx) * 3;
          memcpy(d, ctMenuChromePal[pl][ci], 3);
        }
    }
  }
}
// The prompt's figure at y 202, x 32, attr 20 (C2/F871): OBJ, priority 2, over BG1 and BG2.
static void mExchFigure(const CtMenuHost* h, uint8_t* fb) {
  if (!h->anySprFrame) return;
  int cx = 0, cy = 0; const uint8_t* b = h->anySprFrame(MEXCH_FIG_SPR, 0, &cx, &cy);
  if (!b) return;
  int bw = b[0], bh = b[1], x0 = 32 - CT_SPR_OX + cx, y0 = 202 - CT_SPR_OY + cy;
  for (int yy = 0; yy < bh; yy++)
    for (int xx = 0; xx < bw; xx++) {
      const uint8_t* s = b + 2 + ((size_t)yy * bw + xx) * 4;
      int px = x0 + xx, py = y0 + yy;
      if (!s[3] || px < 0 || px >= MW || py < 0 || py >= MH) continue;
      memcpy(fb + (py * MW + px) * 3, s, 3);
    }
}
static void mExchHand(const CtMenuHost* h, uint8_t* fb, const CtFrameHand* o, int flip) {
  if (!o->on) return;
  mHandFlip = flip;
  mHandCursor(h, fb, o->x, o->y);
  mHandFlip = 0;
}
void CtMenuDrawExch(const CtMenuHost* host, uint8_t* fb, const CtFrameExchMenu* f) {
  if (!host || !fb) return;
  CtMenuHost art = *host; art.mem = NULL;                             // (the text and the art alone)
  const CtMenuHost* h = &art;
  { static uint16_t scratch[CT_MENU_CHROME_TMW * CT_MENU_CHROME_TMH];
    mFormWindows(ctMenuChromeExchTM, scratch, f->active, 2, 15);
    static uint8_t zero[MW * MH];
    memset(zero, 1, sizeof zero); mChromeZero = zero;                 // (a cell BG2 does not draw is transparent too)
    mChromeTM(&(MenuChromeLook){ .h = h, .windows = &f->windows }, fb, scratch, 0, ctMenuChromePal, mWinGrad(0));
    mChromeZero = NULL;
    if (f->wave) mExchWave(fb, f, zero); }
  mExchPrompt(h, fb, f);
  if (f->figure) mExchFigure(h, fb);
  for (int r = 0; r < 3; r++) {                                       // the actives, C2/C784 column 3
    const CtFrameFormMember* o = &f->active[r];
    if (!o->panel.on) continue;
    mFormPanel(h, fb, o, r, 3 * 8);
    mBlitPartySprPose(h, fb, o->panel.charId, o->pose, 116, 56 + r * MP_PITCH, o->dim, mWeapon(&f->weapons, o->panel.charId));   // C2/CE6E[0 + 2r]
  }
  for (int k = 0; k < 4; k++) {                                       // the reserves, column 0x13
    const CtFrameFormMember* o = &f->reserve[k];
    if (!o->panel.on) continue;
    mFormPanel(h, fb, o, k, 0x13 * 8);
    mBlitPartySprPose(h, fb, o->panel.charId, o->pose, 140, 56 + k * MP_PITCH, o->dim, mWeapon(&f->weapons, o->panel.charId));   // C2/CE6E[6 + 2k]
  }
  // The second hand is the OAM entry behind the cursor's ($0774 after $0770), so it is drawn first.
  mExchHand(h, fb, &f->picked, f->pickedFlip);
  mExchHand(h, fb, &f->nav, f->navFlip);
}

// The Form's windows (C2/CC4F's columns 8..23), under option 4's window list on the ribbon and entered alike.
static void mFormChrome(const CtMenuHost* h, uint8_t* fb, const CtFrameFormMenu* f) {
  static uint16_t scratch[CT_MENU_CHROME_TMW * CT_MENU_CHROME_TMH];
  const uint16_t* tm = f->preview ? ctMenuChromeRibbonTM[4] : ctMenuChromeEnteredTM[4];
  mFormWindows(tm, scratch, f->member, 8, 23);
  mChromeTM(&(MenuChromeLook){ .h = h, .windows = &f->windows }, fb, scratch, 0, ctMenuChromePal, mWinGrad(4));
}
void CtMenuDrawForm(const CtMenuHost* host, uint8_t* fb, const CtFrameFormMenu* f) {
  if (!host || !fb) return;
  CtMenuHost art = *host; art.mem = NULL;                             // (the text and the art alone)
  const CtMenuHost* h = &art;
  // The Form frame is the ribbon's opt-4 hover minus the icon box. The panel text starts at x 72 (tile col 9) on every
  // panel, the hand left of it; a locked member's is palette 4 (C2/CC4F).
  mFormChrome(h, fb, f);
  for (int r = 0; r < 3; r++) {
    if (!f->member[r].panel.on) continue;                             // empty panel: nothing drawn
    int tx; CtMenuFormGeom(r, &tx, NULL, NULL);
    mFormPanel(h, fb, &f->member[r], r, tx);
  }
  for (int r = 0; r < 3; r++) {                                       // the standing sprites, at C2/CE6E's own anchor
    const CtFrameFormMember* o = &f->member[r];
    if (!o->panel.on) continue;
    int feet, cx; CtMenuFormGeom(r, NULL, &feet, &cx);
    mBlitPartySprPose(h, fb, o->panel.charId, o->pose, cx, feet, o->dim, mWeapon(&f->weapons, o->panel.charId));
  }
  // The Exchange icon is the highlight variant of the ribbon's swap-arrows icon (tile base + 0x20), the coloured one.
  // It is a BG widget, at tile column 11 (MI_HX + 80), flush against the text at column 13.
  mBlitIcon(fb, ctMenuIconSel[4], MI_HX + 80, 176);
  mText(h, fb, "Exchange", MI_HX + 96, 184);
  if (f->picked.on) mHandCursor(h, fb, f->picked.x, f->picked.y);
  if (f->nav.on) mHandCursor(h, fb, f->nav.x, f->nav.y);
}
