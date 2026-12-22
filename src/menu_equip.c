// menu_equip.c -- the Equip/Status screen (menu screen 1), the gear list and the gear panel's slides, out of menu.c (D8).
#include <string.h>
#include "romview.h"
#include <stdio.h>
#include <stdlib.h>   // atoi (config number-strip values)
#include "menu.h"
#include "lz.h"            // ct_lz_decompress_bounded: the exchange's BG3 characters (FF/F677's C3/0002)
#include "scene.h"         // CT_SPR_OX / CT_SPR_OY: the sprite composer's canvas origin (the exchange's figure)
#include "vwf.h"           // CtVwfBegin / CtVwfRun: C2/57DF / C2/5823, the exchange prompt's proportional text
#include "tables/menu_icons.h"   // captured OBJ ribbon icons (6 base + 6 selected-highlight, 16x16 RGBA)
#include "tables/menu_chrome.h"  // BG2 chrome: marble desktop + dark-blue window panels + ribbon box
#include "tables/menu_shop.h"    // the SHOP screen ($0C): its BG2 chrome, narrow digits and text palettes (captured)
#include "tables/menu_loader.h"  // the LOAD screen (mode 0 / screen 0x0E): its BG2 plane + the two ROM
#include "tables/menu_wingrad.h"  // the ROM's window-gradient lists ($FF:BBF2), run through C2/86DD below
#include "tables/menu_desc.h"   // the ROM's stored item/equip description strings (CC/2EB1, C2/F2F3)
#include "tables/menu_arrow.h"   // the ribbon selection cursor arrow (OBJ tile 0x22, 16x16, pal7)
#include "tables/menu_saveform.h" // Save-screen (opt5) BG palette: the slot buttons' grey-marble CGRAM
#include "tables/menu_opt0.h"     // opt0 Equip/Status detail: element plaques + 48x48 portrait + equip icons
#include "tables/menu_configgrid.h" // Config screen icon grid: 10 setting icons + checkboxes + speed faces (RGBA)
#include "tables/menu_itemoverlay.h" // the Item target overlay's BG2 window cells ($FF:C0A6, captured from VRAM)
#include "tables/menu_itemdetail.h" // Item screen: the grey selection hand cursor (OBJ tile 0x20, pal0, RGBA)
#include "tables/menu_tech.h"     // Tech screen Single/Dual/Triple category tabs (BG1 tiles 0x164-0x16F)
#include "tables/menu_romdata.h" // baked menu ROM data (item/tech names, tech tables, config, categories)
#include "tables/menu_itemuse.h" // baked item-menu Use/Organize data ($7700 props + $CC effect tables)
#include "tables/menu_equip.h"   // baked equip data: the $7A00/$7B00/$7C00 item pages + the bonus/stat tables
#include "tables/menu_techrom.h" // baked tech data: the 37-group boundary/mask tables + the MP index page
#include "ct_vm.h"   // CtGetName (the engine's $7E2C23 name-buffer analogue)
#include "menu_priv.h"   // the helpers menu.c shares with the menu_*.c files
#include "menu_priv.h"
#include "menu_ram.h"
#include "battle_ram.h"

// ------------------------------------------------------- Screen 1 = Equip/Status
// Char sheet $7E2600 + charId*0x50.
#define SH_STRIDE   0x50
#define SH_STATS    0x36   /* 7 effective stats (base + equipment), Power,Stamina,Speed,Magic,Hit,Evade,M.Def --
                            * the derived block the status page displays (0x0B is the base). e.g. Crono 0x38
                            * SPD = 13 (base 12 + Wood Sword +1). Recomputed by C2/916E (CtMenuRecalcDerived). */
#define SH_LEVEL    0x12
#define SH_XP       0x13   /* EXP, 3-byte LE */
#define SH_HELM     0x27   /* equipped Helm id      (name-record icon byte 0x27) */
#define SH_ARMOR    0x28   /* equipped Armor/body   (icon byte 0x28) */
#define SH_WEAPON   0x29   /* equipped Weapon       (icon byte 0x20-0x26) */
#define SH_ACCESSORY 0x2A  /* equipped Accessory    (icon byte 0x29) */
#define SH_NEXT     0x2B   /* XP to next level, word (Crono/Marle LV1=20, Lucca LV2=40 = displayed NEXT) */

// stat indices within +0x0B: 0 Power, 1 Stamina, 2 Speed, 3 Magic, 4 Hit, 5 Evade, 6 M.Def
enum { ST_PWR = 0, ST_STAM, ST_SPD, ST_MAG, ST_HIT, ST_EV, ST_MDEF };

// The party-panel selection cursor: the ROM hand sprite ($FF/9CF0), the same hand the name-entry grid uses
// (h->handCursor, [w u8][h u8] + RGBA; alpha 0 = transparent). (x,y) = the sprite's top left. A plain white triangle
// stands in only when the asset is absent. (mHandFlip: the same 16 x 16 OBJ with its attribute's H flip, bit 6.)
int mHandFlip;
void mHandCursor(const CtMenuHost* h, uint8_t* fb, int x, int y) {
  const uint8_t* s = h ? h->handCursor : NULL;
  if (s) {
    int w = s[0], hh = s[1]; const uint8_t* px = s + 2;
    for (int j = 0; j < hh; j++)
      for (int i = 0; i < w; i++) {
        const uint8_t* p = px + ((size_t)j * w + (mHandFlip ? w - 1 - i : i)) * 4;
        int dx = x + i, dy = y + j;
        if (p[3] && dx >= 0 && dx < MW && dy >= 0 && dy < MH)
          memcpy(fb + ((size_t)dy * MW + dx) * 3, p, 3);
      }
    return;
  }
  for (int j = 0; j < 11; j++) {                      // fallback triangle (no asset)
    int wgt = j <= 5 ? j : 10 - j;
    for (int i = 0; i <= wgt; i++) {
      int dx = x + i, dy = y + j;
      if (dx >= 0 && dx < MW && dy >= 0 && dy < MH) {
        uint8_t* d = fb + ((size_t)dy * MW + dx) * 3;
        d[0] = d[1] = d[2] = 255;
      }
    }
  }
}

// (a) Character select (the entered Equip/Status screen): the opt0 layout without the ribbon box -- party panels,
// ATK/DEF, TIME/G and the selected member's full right detail (element plaque, portrait, name/level, 4 equips, 7
// stats, EXP/NEXT) -- plus the hand on the selected active-party slot (0..2). The cursor is $0054/$0412.
void CtMenuRenderCharSelect(const CtMenuHost* h, uint8_t* fb, int selSlot, int dimSlot, int hand) {
  if (!h || !fb) return;
  // the background (the BG2 chrome) is laid by the caller (CtMenuChrome)
  // selSlot / dimSlot are window ROWS ($0412): the member is the window's (mPanelRowSlot)
  int selChar = (h->mem && selSlot >= 0 && selSlot < 3) ? mRowChar(h->mem, selSlot, 0) : 0;
  // The panels' dim is C2/9E76's (BG1 AND BG2), which reads $0412 BEFORE C2/9D17 stores the new cursor: it follows the
  // hand one frame late. The detail (C2/A22F) is drawn after the store: the new member at once.
  int dimChar = (h->mem && dimSlot >= 0 && dimSlot < 3) ? mRowChar(h->mem, dimSlot, selChar) : selChar;
  mPartyPanels(h, fb, 8, dimChar);                     // $0412's member is bright, the others dim
  mPanelAtkDef(h, fb, 8, dimChar);                     // the ATK/DEF 4th panel row (Equip main screen)
  // The select's own frames end in C2/9D58 `JMP C2/A22F`, whose first call is C2/F28D: the clock of this frame. The
  // frames that keep the last one (CtMenuClockCells) do not get there: C2/A2CD's (C2/9C9F `JSR C2/A85C / JMP C2/A2CD`, the way back's landing; the next
  // frame's handler draws the minute, leg 92 f31229 / f31230), the A frame (C2/9C4C -> C2/A71E's setup) and the
  // screen's build frame (C2/9C31 -> C2/A11A).
  mTimeGoldOf(h, fb);
  mDetailRight(h, fb, selChar, -1);                    // the selected member's full detail (all equips bright)
  if (hand && selSlot >= 0 && selSlot < 3)             // the hand at (8,35) for slot 0, pitch 48
    mHandCursor(h, fb, 8, 8 + selSlot * MP_PITCH + 27);
}

// Alpha-blit an indexed [w x hh] bitmap (index 0 = transparent) through a 16-entry 0xAABBGGRR palette.
void mBlitIndexed(uint8_t* fb, const uint8_t* idx, int w, int hh, int x0, int y0, const uint32_t* pal) {
  for (int j = 0; j < hh; j++)
    for (int i = 0; i < w; i++) {
      uint32_t c = pal[idx[j * w + i] & 15];
      if (!(c >> 24)) continue;                        // alpha 0 = transparent
      int dx = x0 + i, dy = y0 + j;
      if (dx >= 0 && dx < MW && dy >= mClipTop && dy < mClipBot && dy < MH) {   // clip to the box window
        uint8_t* d = fb + ((size_t)dy * MW + dx) * 3;
        d[0] = c & 0xFF; d[1] = (c >> 8) & 0xFF; d[2] = (c >> 16) & 0xFF;   // 0xAABBGGRR -> R,G,B
      }
    }
}
// C2/EC38 + C2/A273: the detail's portrait and element plaque, from the ROM. The portrait: tile 0x200 + FF:CE70[id]
// (FF/0000 on, 36 tiles a character), 6x6 from (120,24), palette at FF:CE78[id]. The plaque: the word at FF:CE88 +
// C2:A2C6[id] (FF/D5E4 on, 12 tiles each), 6x2 from (176,24), palette at FF:CE92+x; word 0000 = no plaque.
// menu2_equip_change.md.
static void mRomTiles4(uint8_t* fb, const CtMenuHost* h, long src, int cols, int rows, int x0, int y0, long palSrc) {
  if (!h->rom || src < 0 || src + 32L * cols * rows > h->romLen || palSrc < 0 || palSrc + 32 > h->romLen) return;
  uint8_t pal[16][3];
  for (int i = 0; i < 16; i++) {
    int c = CtRomByte(h->rom, 0x400000L, (long)(palSrc + 2 * i)) | (CtRomByte(h->rom, 0x400000L, (long)(palSrc + 2 * i + 1)) << 8);
    pal[i][0] = (uint8_t)mExp5(c & 31); pal[i][1] = (uint8_t)mExp5((c >> 5) & 31); pal[i][2] = (uint8_t)mExp5((c >> 10) & 31);
  }
  for (int t = 0; t < cols * rows; t++) {
    const uint8_t* b = CtRomPtr(h->rom, h->romLen, src + 32L * t, 32);
    for (int r = 0; r < 8; r++)
      for (int x = 0; x < 8; x++) {
        int bit = 7 - x;
        int v = ((b[2 * r] >> bit) & 1) | (((b[2 * r + 1] >> bit) & 1) << 1) |
                (((b[16 + 2 * r] >> bit) & 1) << 2) | (((b[16 + 2 * r + 1] >> bit) & 1) << 3);
        if (!v) continue;
        int dx = x0 + (t % cols) * 8 + x, dy = y0 + (t / cols) * 8 + r;
        if (dx < 0 || dx >= MW || dy < mClipTop || dy >= mClipBot || dy >= MH) continue;
        memcpy(fb + ((size_t)dy * MW + dx) * 3, pal[v], 3);
      }
  }
}
static void mDetailArt(const CtMenuHost* h, uint8_t* fb, int charId) {
  if (!h->rom || h->romLen < 0x3FD5E4L + 4 * 0x180) return;
  const long FF = 0x3F0000L;
  int id = charId & 7;
  int tile = CtRomByte(h->rom, 0x400000L, (long)(FF + 0xCE70 + id));                                      // + 0x200
  long pp = CtRomByte(h->rom, 0x400000L, (long)(FF + 0xCE78 + 2 * id)) | (CtRomByte(h->rom, 0x400000L, (long)(FF + 0xCE79 + 2 * id)) << 8);
  mRomTiles4(fb, h, FF + 32L * (tile - 1), 6, 6, 120, 24, FF + pp);       // tile 0x201 = FF/0000
  int x = CtRomByte(h->rom, 0x400000L, (long)(0x2A2C6 + id));
  int w = CtRomByte(h->rom, 0x400000L, (long)(FF + 0xCE88 + x)) | (CtRomByte(h->rom, 0x400000L, (long)(FF + 0xCE89 + x)) << 8);
  long ep = CtRomByte(h->rom, 0x400000L, (long)(FF + 0xCE92 + x)) | (CtRomByte(h->rom, 0x400000L, (long)(FF + 0xCE93 + x)) << 8);
  if ((w & 0x3FF) >= 0x100) mRomTiles4(fb, h, FF + 0xD5E4 + 32L * ((w & 0x3FF) - 0x100), 6, 2, 176, 24, FF + ep);
}
// The opt0 (Equip/Status) detail in the right window: the portrait and plaque (mDetailArt), then name (176,48), LEVEL
// (176,64, value x232), the 4 equipped items (8x8 type icon x136 + name x144), the 7 stats in two columns (labels
// x120/x176, values x168/x232), then EXP and NEXT.
static const int eqRowY[4] = { 80, 92, 104, 116 };  // equip rows, 12 px pitch
// equipSel = the Equip screen's slot cursor (0..3): that slot's item stays bright, the other three dim (pal4).
// equipSel < 0 = all four bright.
void mDetailRight(const CtMenuHost* h, uint8_t* fb, int charId, int equipSel) {
  if (!h || !h->mem) return;
  const uint8_t* sh = h->mem + 0x2600 + (size_t)(charId & 7) * SH_STRIDE;
  mDetailArt(h, fb, charId);
  mText(h, fb, CtGetName(charId & 7), 176, 48);      // name (below the plaque)
  mText(h, fb, "LEVEL", 176, 64);  mStatCap(h, fb, sh[SH_LEVEL], 7, 232, 64);   // string 04: code 0C cap 7
  int eq[4] = { sh[SH_WEAPON], sh[SH_HELM], sh[SH_ARMOR], sh[SH_ACCESSORY] };
  // On the Equip screen the non-cursor rows dim the type icon too (icon indices 1/2/3 take the dim text's grey ramp):
  // pal0 {282018,909088,F8F8F8} -> {49,66,74 / 90,107,107 / 140,148,148}.
  static const uint32_t eqIconDimPal[16] = { 0x00000000, 0xFF4A4231, 0xFF6B6B5A, 0xFF94948C, 0xFF000000,
    0xFF4A4231, 0xFF6B6B5A, 0xFF94948C, 0xFF7B7373, 0xFFE7FFFF, 0xFF73736B, 0xFF635A5A, 0xFF4A4239, 0xFF423931, 0xFF393129, 0xFF101018 };
  for (int i = 0; i < 4; i++) {
    int y = eqRowY[i];
    int rowDim = (equipSel >= 0 && i != equipSel);     // non-cursor Equip row -> dim icon + text
    const uint8_t* ic = eq[i] ? mEquipIcon(eq[i]) : NULL;   // the item's own type icon
    if (ic) mBlitIndexed(fb, ic, 8, 8, 136, y, rowDim ? eqIconDimPal : gen_opt0_pal0);   // type-icon (x136)
    char nm[16] = "";
    if (eq[i]) CtMenuItemName(h->rom, h->romLen, eq[i], nm, sizeof nm);   // C2/A6F0 -> C2/F2DC: the record as it is
                                                       //   (an empty slot's id, e.g. the confiscated 00 / 5A / 7B / 94, is all EF: blank)
    mDim = rowDim ? 2 : 0;                             // Equip: the non-cursor slots use the lighter dim2
    mText(h, fb, nm, 144, y);                          // equipped-item name (x144)
    mDim = 0;
  }
  const uint8_t* st = sh + SH_STATS;                 // stats: label column x120, right column x176, 12 px pitch
  // (under the candidate list's preview each value is the NEW one, in C2/A5E7's palette for its row)
  #define ST_NUM(i, x, y) do { mDim = mEqPrevDim(i); mStatCap(h, fb, mEqPrevOn ? mEqPrevNew[i] : st[i], kStatCap[i], x, y); \
                               mDim = 0; } while (0)
  mText(h, fb, "PWR.", 120, 132);  ST_NUM(ST_PWR, 168, 132);   // labels carry a trailing '.', except HIT;
  mText(h, fb, "SPD.", 176, 132);  ST_NUM(ST_SPD, 232, 132);   // the values are the effective stats
  mText(h, fb, "HIT", 120, 144);   ST_NUM(ST_HIT, 168, 144);
  mText(h, fb, "EV.",  176, 144);  ST_NUM(ST_EV, 232, 144);
  mText(h, fb, "MAG.", 120, 156);  ST_NUM(ST_MAG, 168, 156);
  mText(h, fb, "STAM.",176, 156);  ST_NUM(ST_STAM, 232, 156);
  mText(h, fb, "M DEF.",120, 168); ST_NUM(ST_MDEF, 232, 168);   // "M DEF." (space + trailing dot)
  #undef ST_NUM
  int xp = sh[SH_XP] | (sh[SH_XP + 1] << 8) | (sh[SH_XP + 2] << 16);
  int next = sh[SH_NEXT] | (sh[SH_NEXT + 1] << 8);
  mText(h, fb, "EXP", 120, 184);   mNumR(h, fb, xp, 232, 184);
  mText(h, fb, "NEXT",120, 192);   mNumR(h, fb, next, 232, 192);
}

// The Equip/Status party panel's 4th row (BG1 row 6): [weapon icon 0x20] attack [shield icon 0x2E] defence, the
// sheet's +0x3D / +0x3E. The Tech screen draws "MP Used" in this row instead (mTechMpUsed); the Status detail draws
// nothing here.
static const uint8_t gen_opt0_icon_def[8*8] = {   // BG1 tile 0x2E (shield), from the oracle's VRAM
  3,3,3,3,3,3,2,1, 3,2,3,2,2,3,2,1, 3,2,3,2,2,3,2,1, 3,3,3,3,3,3,2,1,
  3,2,3,2,2,3,2,1, 3,2,3,2,2,3,2,1, 1,3,3,3,3,2,1,0, 0,1,1,1,1,1,0,0 };
// A dim panel's icons: they are BG1 text tiles (palette 0) like its letters, and the ROM dims a panel by moving its
// cells to palette | 4 (C2/9E76 / C2/EC93), so the icons take CGRAM row 4 like the dim text. `pal` keeps index 0's
// transparency; the colours are ctMenuChromePal[4] (the menu's CGRAM), as 0xAABBGGRR.
const uint32_t* mDimPal(const uint32_t* pal) {
  static uint32_t d[16];
  for (int i = 0; i < 16; i++) {
    const uint8_t* c = ctMenuChromePal[4][i];
    d[i] = (pal[i] & 0xFF000000) | ((uint32_t)c[2] << 16) | ((uint32_t)c[1] << 8) | c[0];
  }
  return d;
}
// The party panel's 4th text row at x0 = MP_X + textInset: weapon-type icon at x0+8, attack right-aligned to x0+40,
// armour icon at x0+48, defence right-aligned to x0+80 -- the ROM's tile columns 10 / 11-13 / 15 / 16-18
// (menu2_form_screen.md 4.4). The Form screen draws the same row at x0 = 72.
void mPanelAtkDefOne(const CtMenuHost* h, uint8_t* fb, int textInset, int y, int charId, int dim) {
  const uint8_t* sh = h->mem + 0x2600 + (size_t)(charId & 7) * SH_STRIDE;
  mPanelAtkDefRow(h, fb, textInset, y, charId, sh[0x3D], sh[0x3E], dim);   // attack +0x3D, defence +0x3E
}
void mPanelAtkDefRow(const CtMenuHost* h, uint8_t* fb, int textInset, int y, int charId, int attack, int defense, int dim) {
  int x0 = MP_X + textInset;
  mDim = dim;
  const uint32_t* ipal = mDim ? mDimPal(gen_opt0_pal0) : gen_opt0_pal0;  // icons dim with the text
  // C2/A216 -> C2/A1EF: `LDA $9A90 / AND #0007 / STA $0D4D / ... LDA #0020 / TSB $0D4D`, and string 0's code 07 (C2/F071)
  // writes $0D4D as the cell: tile 0x20 | the sheet's character id ($9A90 = the sheet's byte 0), the weapon id never read
  // (the Blackbird, weapons confiscated: Marle 0021 and Lucca 0022 with weapon 00, leg 125 f67400).
  const uint8_t* wic = gen_opt0_icon_tiles[charId & 7];   // (the party panel's code 07 cell)
  if (wic) mBlitIndexed(fb, wic, 8, 8, x0 + 8, y, ipal);                 // weapon icon (attack)
  mNumR(h, fb, attack, x0 + 40, y);
  mBlitIndexed(fb, gen_opt0_icon_def, 8, 8, x0 + 48, y, ipal);           // shield icon (defence)
  mNumR(h, fb, defense, x0 + 80, y);
  mDim = 0;
}
void mPanelAtkDef(const CtMenuHost* h, uint8_t* fb, int textInset, int focusChar) {
  if (!h || !h->mem) return;
  for (int row = 0; row < 3; row++) {
    CtMenuPanel p;
    if (!CtMenuPanelData(h->mem, mPanelRowSlot(h->mem, row), &p)) continue;
    mPanelAtkDefOne(h, fb, textInset, 8 + row * MP_PITCH + 40, p.charId, p.charId != focusChar);
  }
}

// ---------------------------------------------------- Equip screen (A on a party member, C2/9C29 slot select)
// C2/A38B: the slot's label = the 10-byte record C2/A3BA + slot*10, written by C2/EF65 (the 8x8 menu font) from BG1
// cell $3086 = x 24; the records carry their own spaces, so Weapon/Helmet/Armor start at x 40 and Accessory at x 24.
// menu2_equip_change.md.
static void mSlotLabel(const CtMenuHost* h, uint8_t* fb, int slot, int y) {
  if (!h || !h->rom || h->romLen < 0x2A3BA + 40 || !h->drawGlyph) return;
  if (y < mClipTop || y >= mClipBot) return;
  const uint8_t* r = CtRomPtr(h->rom, h->romLen, 0x2A3BA + (slot & 3) * 10, 10);
  for (int k = 0; k < 10; k++) {
    if (!r[k]) break;                                                   // C2/EF7E: 00 ends the string
    if (r[k] != 0xFF && r[k] != 0xEF) h->drawGlyph(fb, r[k], 24 + 8 * k, y);
  }
}
// One char panel (name/HP/MP) at the top and its ATK/DEF row, from a charId (the Equip screen shows only the picked
// member, not the party column).
static void mEquipCharPanel(const CtMenuHost* h, uint8_t* fb, int charId, int yOff, int dim) {
  const uint8_t* sh = h->mem + 0x2600 + (size_t)(charId & 7) * SH_STRIDE;
  CtMenuPanel p;                                       // build the panel from the char sheet
  p.charId = charId & 7; p.name = CtGetName(p.charId); p.lv = sh[0x12];
  p.hp = sh[3] | (sh[4] << 8); p.hpMax = sh[0x3F] | (sh[0x40] << 8);   // +0x3F (string 06)
  p.mp = sh[7] | (sh[8] << 8); p.mpMax = sh[9] | (sh[10] << 8); p.hpLow = CtMenuHpLow(h->mem, p.charId);
  // The candidate list's preview: string 09 `goto 0114 / PAL $0D57 / NUM $9B25 f22` -- the new effective max over
  // the panel's, in C2/A61F's colour ($9B25 against $9ACF, 16-bit: 00 same / 08 higher / 1C lower).
  if (mEqPrevOn && !dim) {
    int nw = mEqPrevNew[9] | (mEqPrevNew[10] << 8), od = mEqPrevOld[9] | (mEqPrevOld[10] << 8);
    p.hpMax = nw;
    mPanelHpMaxDim = (nw == od) ? 0 : (nw > od) ? 5 : 2;
  }
  mCharPanel(h, fb, MP_X, 8 + yOff, &p, 8, dim);       // top panel (yOff animates it up on entry; dim = pushed box)
  mPanelHpMaxDim = -1;
  int y = 8 + 40 + yOff;                               // row6 = the ATK/DEF row (weapon icon + ATK, shield + DEF)
  const uint32_t* ipal = dim ? mDimPal(gen_opt0_pal0) : gen_opt0_pal0;
  const uint8_t* wic = gen_opt0_icon_tiles[charId & 7]; // the character's icon (C2/A216 -> C2/A1EF, as the party panel's)
  mDim = dim;
  if (wic) mBlitIndexed(fb, wic, 8, 8, 32, y, ipal);
  if (!dim) mDim = mEqPrevDim(7);
  mNumR(h, fb, dim ? sh[0x3D] : mEqPrevVal(sh, 7), 64, y);         // Attack (the preview's value and palette)
  mDim = dim;
  mBlitIndexed(fb, gen_opt0_icon_def,    8, 8, 72, y, ipal);
  if (!dim) mDim = mEqPrevDim(8);
  mNumR(h, fb, dim ? sh[0x3E] : mEqPrevVal(sh, 8), 104, y);        // Defence
  mDim = 0;
}
// ---- The candidate list, drawn by the ROM in both gear substates ----
// C2/A569 writes the 8 rows at $7E:4FC6 + row*0x80 (BG1 map row 7 col 3 = x 24; $7E:4E00 -> VRAM word $6800, descriptor
// $C2:FC1B) and neither substate rewrites them: the window moves. Rows at y = 108 + row*12 in substate 2, 76 + row*12
// in substate 3 (the nav graph's list cells 4..11). menu2_equip_change.md.
#define CT_MENU_EQ_LIST_Y     76   /* substate-3 row 0 (the list box top, tile row 8, + 12) */
#define CT_MENU_EQ_LIST_RISE  32   /* $FF:BEA4's 4-tile-row block copy == $0D93 0x62 -> 0x42 */
/* The substate-3 right box ends at chrome tile row 21 (y168..175), see ctMenuChromeEquipListTM. */
#define CT_MENU_EQ_LIST_DETAIL_BOT (22 * 8)
static void mEquipCandRows(const CtMenuHost* h, uint8_t* fb, const uint8_t* cand, const uint8_t* cnt,
                           int n, int cell, int scroll, int yOff, int hand) {
  if (!cand || !cnt) return;
  long rl = h->romLen; const uint8_t* rom = h->rom;
  for (int row = 0; row < 8; row++) {                       // up to eight visible rows ($0DD8 = page 8),
    int i = scroll + row;                                   //   scrolled by $0FC8
    if (i >= n) break;
    char nm[16] = ""; CtMenuItemName(rom, rl, cand[i], nm, sizeof nm);
    mText(h, fb, nm, 24, CT_MENU_EQ_LIST_Y + yOff + row * 12);   // the name only: C2/A59A draws no count ($0F62,
                                                                  //   C2/8953's, is never shown; menu_equip_list_no_count.md)
  }
  // The hand on the highlighted candidate, at its nav record: C2/A321's $FF:BE6D loads the graph $FF:B731 = a length
  // byte (0x48, twelve records) then [x, y, up, down, left, right]; cells 4-11 are the list's rows, (8, 75 + 12 * row),
  // one line above the row's text origin.
  if (hand && rom && rl > 0x3FB732L + 12 * 6) { int row = cell - scroll;
    if (row >= 0 && row < 8) { long r = 0x3FB732L + (long)(4 + row) * 6;
                               mHandCursor(h, fb, CtRomByte(rom, 0x400000L, (long)(r)), CtRomByte(rom, 0x400000L, (long)(r + 1)) + yOff); } }
}
// `stage` = where the panel's build stands. 0: the gear select (substate 2). 1: C2/A321's frame, the last of the entry
// slide -- the left column built, the right detail still the member select's, no hand, no list. 2: the next frame
// (C2/9C5E-9C67) -- the list drawn (C2/A569) and the hand on cell 0; the rows dim a frame later (C2/A3E2).
// menu2_equip_change.md.
void CtMenuRenderEquip(const CtMenuHost* h, uint8_t* fb, int charId, int slot, int stage,
                       const uint8_t* cand, const uint8_t* cnt, int n) {
  if (!h || !fb) return;
  if (slot < 0) slot = 0; else if (slot > 3) slot = 3;
  // the background (the BG2 chrome) is laid by the caller (CtMenuChrome)
  mEquipCharPanel(h, fb, charId, 0, 0);                // only the picked member's panel (others collapsed)
  // (the Equip screen has no TIME/G box, unlike the char select)
  mSlotLabel(h, fb, slot, 80);                         // the slot-type label (C2/A38B)
  // No hand here: C2/9C61 builds (C2/8953) and draws (C2/A569) the list while the cursor is on the gear rows. The list
  // is BG3, on only through HDMA channel 3, which C2/9ECD turns on from the gear select's first frame ($0D13 = 4D;
  // C2/A321 left C5): at stage 2 the rows are in VRAM but their layer is off. menu2_equip_change.md.
  if (stage == 0) mEquipCandRows(h, fb, cand, cnt, n, -1, 0, CT_MENU_EQ_LIST_RISE, 0);
  mDetailRight(h, fb, charId, stage ? -1 : slot);      // full detail, the cursor slot bright, the others dim
  if (stage != 1) mHandCursor(h, fb, 120, eqRowY[slot] - 1);   // the hand on the cursor slot's item (pitch 12)
}
// The list box's climb, substate 2 -> 3 (C2/A41A -> C2/A4AF): eight passes of C2/A518, each adding 4 to the
// offset-per-tile tables $5CC2 / $5D42 and to $96A3 and taking 4 off the band's line $96A0; then C2/A463 draws the list
// with the hand. `s` = the pass count * 4 (4..28); the background is the gear panel's chrome. menu2_equip_change.md.
static uint8_t mSlideTxt[MH * MW * 3];                  // the BG1 layer the slides move and cut per line (below)
static void mSlideTxtClear(void);
static void mSlideTxtBlit(uint8_t* fb, int srcOff, int y0, int y1);
static void mSlideTxtBlitX(uint8_t* fb, int srcOff, int y0, int y1, int x0, int x1);
void CtMenuRenderEquipListRise(const CtMenuHost* h, uint8_t* fb, int charId, int slot, int s, int gearHand) {
  if (!h || !fb) return;
  if (slot < 0) slot = 0; else if (slot > 3) slot = 3;
  if (s < 0) s = 0; else if (s > CT_MENU_EQ_LIST_RISE) s = CT_MENU_EQ_LIST_RISE;
  mChromeRowsTM(fb, ctMenuChromeEquipTM, 8, 25, 2, 13, -s, -1, 64, CT_MENU_EQUIP_MARBLE_Y);   // the column, list cleared
  // the slot-type label rides it and goes under the box line by line: the band's lines from 64 show the column, the
  // lines above show the member's box
  mSlideTxtClear(); mSlotLabel(h, mSlideTxt, slot, 80); mSlideTxtBlit(fb, s, 64, CT_MENU_EQUIP_MARBLE_Y);
  if (s < CT_MENU_EQ_LIST_RISE) {                              // (when settled the list's own render draws these
    mEquipCharPanel(h, fb, charId, 0, 0);                       //  two, once: a glyph does not clear its cell, so a
    mDetailRight(h, fb, charId, slot);                          //  second pass would leave old digits under the new)
  }                                                             // the picked member's box on top; the detail stays put
  if (gearHand) mHandCursor(h, fb, 120, eqRowY[slot] - 1);   // the gear hand (not while the list holds the cursor)
  // the description bar: the candidate list chrome's tile rows 22-25 (C2/A41A's $FF:BEEC block copy puts them there
  // from the off-screen backup), climbing from the window's bottom, its top at 176 + (32 - s); once the loop has exited
  // (s = 32) the bar has its own ramp (mWinGradEquipList)
  if (s >= CT_MENU_EQ_LIST_RISE) mChromeRowsGrad = mWinGradEquipList();
  mChromeRowsTM(fb, ctMenuChromeEquipListTM, 22, 25, 2, 29, CT_MENU_EQ_LIST_RISE - s, -1, 16, CT_MENU_EQUIP_MARBLE_Y);
  mChromeRowsGrad = 0;
}
// The candidate list with the cursor in it (substate 3): the rows risen 32 px, the hand on the highlighted row, the
// bottom bar with its line (C2/A44A -> C2/F2F3); the right-hand detail is clipped to the shortened box. The one-row
// slide (C2/EB9B + C2/EB1F) moves the rows and the incoming one (slot 8, $53C6) $0DAB px a step as one strip, cut to
// lines 72-167. menu2_equip_change.md.
#define CT_MENU_EQ_LIST_BAND0 72       /* the list's first band line (the channel-6 table: 72 lines at 1F0 first) */
static void mEqListSlideRows(const CtMenuHost* h, uint8_t* fb, const uint8_t* cand, const uint8_t* cnt, int n,
                             int scroll, int slideO) {
  long rl = h->romLen; const uint8_t* rom = h->rom;
  mListStripClear();
  int r0 = slideO > 0 ? scroll - 1 : scroll, k0 = slideO > 0 ? 0 : -1;   // Down: the old window + the new bottom row;
  for (int k = 0; k < 9; k++) {                                          //   Up: the new top row + the old window
    int i = r0 + k;
    if (i < 0 || i >= n) continue;
    char nm[16] = ""; CtMenuItemName(rom, rl, cand[i], nm, sizeof nm);
    int y = CT_MENU_EQ_LIST_Y + (k0 + k) * 12;
    mText(h, mListStrip, nm, 24, y);                                   // (C2/9F84's A59A: the name only)
  }
  mListStripBlit(fb, CT_MENU_EQ_LIST_BAND0, CT_MENU_EQ_LIST_BAND0 + 96, slideO);   // fb(y) = strip(y + $0DAB)
}
void CtMenuRenderEquipList(const CtMenuHost* h, uint8_t* fb, int charId, int gearSlot,
                           const uint8_t* cand, const uint8_t* cnt, int n, int cell, int scroll, int hand, int prev,
                           int descN, int prevId, int slideO) {
  if (!h || !fb || !cand) return;
  if (gearSlot < 0) gearSlot = 0; else if (gearSlot > 3) gearSlot = 3;
  if (prev && prevId >= 0) mEqPrevSet(h, charId, gearSlot, prevId);   // C2/A5C3's last preview (the slide skips it)
  else if (prev && cell >= 0 && cell < n) mEqPrevSet(h, charId, gearSlot, cand[cell]);   // C2/A5C3 (the cursor is live)
  mEquipCharPanel(h, fb, charId, 0, 0);                     // the picked member's panel stays on top
  mClipBot = CT_MENU_EQ_LIST_DETAIL_BOT;
  mDetailRight(h, fb, charId, gearSlot);                    // ... and so does the right-hand detail
  mClipBot = MH;
  mEqPrevOn = 0;
  if (slideO) {                                             // the strip moves; the hand stays on its nav record
    mEqListSlideRows(h, fb, cand, cnt, n, scroll, slideO);
    mEquipCandRows(h, fb, cand, cnt, 0, cell, scroll, 0, hand);
  } else mEquipCandRows(h, fb, cand, cnt, n, cell, scroll, 0, hand);
  // the bottom bar: C2/A5DF's C2/F2F3, the description of $0D77 (the last id it staged), typed by C2/FA49's string
  // task one character a frame in the VWF, as on the Item screen
  { char d[40];
    if (descN > 0 && h->mem && CtMenuEquipDesc(h->mem[MR_DESC_DRAWN_ID], d, sizeof d) > 0) {   // 35 + NUL
      if (descN < (int)strlen(d)) d[descN] = 0;
      if (h->vwfDraw) h->vwfDraw(fb, d, 24, 188, ctLoaderVwfTone);
      else mText(h, fb, d, 24, 188);
    } }
}

// ---- C2/A71E + C2/A7B7: the gear panel's entry slide (menu2_shell_exit.md, "The gear panel's entry slide") ----
// Each of 24 steps C2/A7B7 adds 6 to $5CC2 (the new column) and $0DAB to $5D42 (the party column, after $0D25 = (3 -
// $0412) * 8 steps) and rewrites the channel-6 BG3-V table. `k` = the steps done (1..23), `selSlot` = $0412, `dimSlot`
// = the member C2/9E76 last left bright; the caller lays the member select's chrome. mSlideTxt = a BG1 layer drawn
// apart.
static void mSlideTxtClear(void) {                      // (1,2,3) cannot be a PPU colour: (v<<3)|(v>>2) is 0 or >= 8
  for (int i = 0; i < MH * MW; i++) { mSlideTxt[i * 3] = 1; mSlideTxt[i * 3 + 1] = 2; mSlideTxt[i * 3 + 2] = 3; }
}
// fb(x, y) = the layer's (x, y + srcOff) over lines [y0, y1) and the pixels [x0, x1)
static void mSlideTxtBlitX(uint8_t* fb, int srcOff, int y0, int y1, int x0, int x1) {
  for (int y = y0 < 0 ? 0 : y0; y < y1 && y < MH; y++) {
    int sy = y + srcOff;
    if (sy < 0 || sy >= MH) continue;
    for (int x = x0 < 0 ? 0 : x0; x < x1 && x < MW; x++) {
      const uint8_t* s = mSlideTxt + ((size_t)sy * MW + x) * 3;
      if (s[0] == 1 && s[1] == 2 && s[2] == 3) continue;
      memcpy(fb + ((size_t)y * MW + x) * 3, s, 3);
    }
  }
}
// fb(x, y) = the layer's (x, y + srcOff) over lines [y0, y1) and screen columns 2-13
static void mSlideTxtBlit(uint8_t* fb, int srcOff, int y0, int y1) {
  for (int y = y0 < 0 ? 0 : y0; y < y1 && y < MH; y++) {
    int sy = y + srcOff;
    if (sy < 0 || sy >= MH) continue;
    for (int x = 16; x < 112; x++) {
      const uint8_t* s = mSlideTxt + ((size_t)sy * MW + x) * 3;
      if (s[0] == 1 && s[1] == 2 && s[2] == 3) continue;
      memcpy(fb + ((size_t)y * MW + x) * 3, s, 3);
    }
  }
}
// C2/9DAF: the incoming member's panel is written off-screen (C2/A216) and toned dim (C2/9EB0), the column block-copied
// (C2/EF05) into one strip, and each of twelve steps adds $0D22 (+-4) to the column's offset-per-tile V ($5D42), cut to
// lines 16-159. The dim, $0412 / $71, the blip and the right-hand detail (C2/A22F) wait for the twelfth step.
// menu2_equip_change.md.
void CtMenuRenderEquipMemberSlide(const CtMenuHost* h, uint8_t* fb, int oldScroll, int dir, int o, int dimRow,
                                  int handRow, int detailChar) {
  if (!h || !fb || !h->mem) return;
  int keep = mPanelScroll;
  mPanelScroll = oldScroll < 0 ? 0 : oldScroll;          // the buffer still holds the old window
  int dimChar = mRowChar(h->mem, dimRow, detailChar);
  int d = dir > 0 ? o : -o;                              // fb(y) = the strip (y + d)
  // BG2: the three boxes as C2/9E76 left them, and the incoming one (dim) past the end the column moves towards
  static uint16_t scratch[CT_MENU_CHROME_TMW * CT_MENU_CHROME_TMH];
  const uint16_t* cs = mChromeApplyCharSel(ctMenuChromeEnteredTM[0], scratch, dimRow);
  mChromeRowsTM(fb, cs, 2, 19, 2, 13, -d, -1, 16, 160);
  mChromeRowsTM(fb, cs, 2, 7, 2, 13, (dir > 0 ? 144 : -48) - d, 1, 16, 160);
  // BG1: the old window's panels and the incoming member's (row 3 below, row -1 above), drawn apart and moved
  mSlideTxtClear();
  int base = dir > 0 ? 0 : MP_PITCH;                     // (an Up's row -1 would sit above the layer: all one row lower)
  for (int row = dir > 0 ? 0 : -1; row <= (dir > 0 ? 3 : 2); row++) {
    CtMenuPanel p;
    int sl = mPanelRowSlot(h->mem, row);
    if (!CtMenuPanelData(h->mem, sl, &p)) continue;
    mCharPanel(h, mSlideTxt, MP_X, 8 + row * MP_PITCH + base, &p, 8, p.charId != dimChar);
    mPanelAtkDefOne(h, mSlideTxt, 8, 8 + row * MP_PITCH + 40 + base, p.charId, p.charId != dimChar);
  }
  mSlideTxtBlit(fb, d + base, 16, 160);
  mPanelScroll = keep;
  mTimeGoldOf(h, fb);                                   // (C2/9DAF's loop 29E06-29E3F yields inside the handler: C2/A22F
                                                        //  is the twelfth frame's, after the loop)
  mDetailRight(h, fb, detailChar, -1);
  if (handRow >= 0 && handRow < 3) mHandCursor(h, fb, 8, 8 + handRow * MP_PITCH + 27);
}
// C2/B5C8: the incoming member's panel into BG1 (C2/BAFC its sprite block, C2/BA2F its "MP Used"), the BG1 column
// block-copied beside it (C2/EF05 from (5,2), 10 x 18), then twelve steps of $0D22 (+-4): $0D30 -= $0D22 (the OAM Y the
// party sprites are drawn with), $0DAB, the offset-per-tile word $24 += $0D22 into $5D44 / $5DC4 (bit 13 alone: BG1,
// not BG2, so the boxes stay while the text moves), $0D95 +-1, a yield; the twelfth settles and C2/B54D goes on.
void CtMenuRenderTechMemberSlide(const CtMenuHost* h, uint8_t* fb, int oldScroll, int dir, int o, int handRow) {
  if (!h || !fb || !h->mem) return;
  int keep = mPanelScroll;
  mPanelScroll = oldScroll < 0 ? 0 : oldScroll;
  int d = dir > 0 ? o : -o;
  const uint16_t* tm = ctMenuChromeEnteredTM[2];
  // The layers' band narrows for the slide: C2/B5C8 switches the HDMA set ($0D13 = 6B), and the TM table it enables
  // shows BG1 and OBJ on lines 24-151 only (TM 17 there, 02 -- BG2 alone -- above and below, against 17 on lines 16-160
  // when settled). So lines 16-23 and 152-159 are the boxes alone, and in between the boxes carry the moved text and
  // sprites.
  const int8_t* gk = mChromeRowsGrad; mChromeRowsGrad = mWinGrad(2);   // (the Tech screen's window ramp: option 2's)
  mChromeRowsTM(fb, tm, 2, 2, 0, 31, 0, -1, 16, 24);
  mChromeRowsTM(fb, tm, 18, 19, 0, 31, 0, -1, 152, 160);
  mChromeRowsTM(fb, tm, 2, 19, 2, 14, 0, -1, 24, 152);
  mChromeRowsGrad = gk;
  // BG1 (columns 3-14: $5D44's twelve words, bit 13 = BG1 only) and the sprites ($0D30 = -d on their OAM Y) move
  // together: the old window's panels and "MP Used" and the incoming member's, drawn apart
  mSlideTxtClear();
  int base = dir > 0 ? 0 : MP_PITCH;
  for (int row = dir > 0 ? 0 : -1; row <= (dir > 0 ? 3 : 2); row++) {
    CtMenuPanel p;
    if (!CtMenuPanelData(h->mem, mPanelRowSlot(h->mem, row), &p)) continue;
    mCharPanel(h, mSlideTxt, MP_X, 8 + row * MP_PITCH + base, &p, 24, 0);
    mText(h, mSlideTxt, "MP Used", 40, 8 + row * MP_PITCH + 40 + base);
    mBlitPartySpr(h, mSlideTxt, p.charId, MP_SPR_CX_TECH, 56 + row * MP_PITCH + base, 0);
  }
  mSlideTxtBlitX(fb, d + base, 24, 152, 16, 120);
  mPanelScroll = keep;
  if (handRow >= 0 && handRow < 3) mHandCursor(h, fb, 8, 8 + handRow * MP_PITCH + 27);
}
void CtMenuRenderEquipEntry(const CtMenuHost* h, uint8_t* fb, int selSlot, int dimSlot, int k) {
  if (!h || !fb || !h->mem) return;
  if (selSlot < 0) selSlot = 0; else if (selSlot > 2) selSlot = 2;
  if (k < 1) k = 1; else if (k > 24) k = 24;
  int selChar = mRowChar(h->mem, selSlot, h->mem[BR_PARTY_CHAR_ID] & 7);          // (rows of the member window)
  int dimChar = (dimSlot >= 0 && dimSlot < 3) ? mRowChar(h->mem, dimSlot, selChar) : selChar;
  int b26 = 6 * k;                                      // $26
  int b24 = 0x30 - 6 * k; if (b24 < 0) b24 = 0;         // $24
  int b22 = 0x90 - (6 * k > 0x30 ? 6 * k - 0x30 : 0);   // $22
  int push = (3 - selSlot) * 8;                         // $0D25
  int d = k > push ? 6 * (k - push) : 0;                // $5D42 - 0x61FF
  int topA = 16 + b22 + b24;                            // the $26 band's first line (= 208 - 6k)
  // the member select as it stands, without its hand
  mPartyPanels(h, fb, 8, dimChar);
  mPanelAtkDef(h, fb, 8, dimChar);
  mTimeGoldOf(h, fb);                                   // (C2/A71E's steps run no C2/F28D: the cells of the last select frame)
  mDetailRight(h, fb, selChar, -1);
  if (d > 0) {                                          // the party column, lines 16 .. 16+$22: its own map d lines down
    static uint16_t scratch[CT_MENU_CHROME_TMW * CT_MENU_CHROME_TMH];
    const uint16_t* cs = mChromeApplyCharSel(ctMenuChromeEnteredTM[0], scratch, dimSlot);
    mChromeRowsTM(fb, cs, 2, 19, 2, 13, -d, -1, 16, 16 + b22);
    mSlideTxtClear();
    mPartyPanels(h, mSlideTxt, 8, dimChar);
    mPanelAtkDef(h, mSlideTxt, 8, dimChar);
    mSlideTxtBlit(fb, d, 16, 16 + b22);
  }
  // the new column: BG2 rows 40-57 = the built panel's rows 8-25, BG1 = "Weapon" alone
  mChromeRowsTM(fb, ctMenuChromeEquipTM, 8, 25, 2, 13, topA - 64, -1, topA, topA + b26);
  mSlideTxtClear();
  mSlotLabel(h, mSlideTxt, 0, 80);                      // string 7 at (5,42) = the Weapon record's cells from column 3
  mSlideTxtBlit(fb, 64 - topA, topA, topA + b26);
}
// ---- C2/A85C: the way back, the entry slide run the other way (menu2_shell_exit.md, "The gear panel's way back") ----
// After the setup frame ($5CC2 = 0x60FF, $5D42 = 0x6000 | (48 * $0412 - 1)), 24 steps (C2/A970): $5CC2 -= 6, $5D42 -=
// $0DAB (6 for $0D25 = 8 * $0412 steps), the gear column cut at line 207. `j` = the steps done (0 = the setup frame ..
// 23; the 24th is also C2/A2CD's rebuild, drawn as the member select).
void CtMenuRenderEquipExit(const CtMenuHost* h, uint8_t* fb, int charId, int slot, int selSlot, int j) {
  if (!h || !fb || !h->mem) return;
  if (slot < 0) slot = 0; else if (slot > 3) slot = 3;
  if (selSlot < 0) selSlot = 0; else if (selSlot > 2) selSlot = 2;
  if (j < 0) j = 0; else if (j > 24) j = 24;
  int selChar = mRowChar(h->mem, selSlot, h->mem[BR_PARTY_CHAR_ID] & 7);          // (rows of the member window)
  int push = 8 * selSlot;                               // $0D25 when $0412 != 0 ($0DAB = 6 for those steps)
  int d = selSlot ? 48 * selSlot - 6 * (j < push ? j : push) : 0;   // ($5D42 & 0x1FF) + 1
  int b22 = 0x30 + 6 * j;                               // $22
  int topA = 16 + b22;                                  // the 0x1D0 band's first line
  mDetailRight(h, fb, charId, slot);                    // (the caller laid the gear panel's chrome)
  // the party column: BG2 rows 2-25 as BE5B + C2/9E76 left them
  static uint16_t tm[CT_MENU_CHROME_TMW * CT_MENU_CHROME_TMH];
  memcpy(tm, ctMenuChromeEquipTM, sizeof tm);
  for (int r = 8; r <= 25; r++)
    for (int c = 2; c < 14; c++) tm[r * CT_MENU_CHROME_TMW + c] = tm[(2 + (r - 2) % 6) * CT_MENU_CHROME_TMW + c];
  for (int k = 0; k < 3; k++)                           // C2/9E76 over panels 0-2 (rows 2-19), BG1 and BG2
    for (int r = 2 + 6 * k; r < 8 + 6 * k; r++)
      for (int c = 2; c < 14; c++) {
        uint16_t w = tm[r * CT_MENU_CHROME_TMW + c];
        int attr = ((w >> 8) & 0x0F) | (k == selSlot ? 0x00 : 0x10);
        tm[r * CT_MENU_CHROME_TMW + c] = (uint16_t)((w & 0x00FF) | (attr << 8));
      }
  mChromeRowsTM(fb, tm, 2, 25, 2, 13, -d, -1, 16, topA);
  mSlideTxtClear();
  mPartyPanels(h, mSlideTxt, 8, selChar);
  mPanelAtkDef(h, mSlideTxt, 8, selChar);
  mTimeGoldOf(h, mSlideTxt);                            // (the cells of before the gear panel: C2/A85C runs no C2/F28D.
                                                        //  Playthrough leg 92 f31224-31229: 05:04 slides up 57 frames
                                                        //  after the clock's 05:05, which the landing's rebuild draws)
  mSlideTxtBlit(fb, d, 16, topA);
  // the gear column: BG2 rows 40-57, BG1 rows 41-42 = C2/A38B's copy of the label rows 9-10
  mChromeRowsTM(fb, ctMenuChromeEquipTM, 8, 25, 2, 13, topA - 64, -1, topA, CT_MENU_EQUIP_MARBLE_Y);
  mSlideTxtClear();
  mSlotLabel(h, mSlideTxt, slot, 80);
  mSlideTxtBlit(fb, 64 - topA, topA, CT_MENU_EQUIP_MARBLE_Y);
}

// (the Form screen (menu screen 5) and the exchange with reserves (screen 7): menu_form.c)

