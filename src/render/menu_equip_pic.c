// menu_equip_pic.c - the drawer of the Equip/Status screen (menu screen 1) and its slides (docs/DECOUPLING_PLAN.md,
// phase P3). It reads its frame part (CtFrameEquipMenu, frame.h) alone, filled once a frame by menu_equip.c; no WRAM is
// read here.
#include <string.h>
#include "rom_tables.h"
#include "romview.h"
#include "menu.h"
#include "tables/menu_chrome.h"       // the BG2 chrome's tiles and colours
#include "tables/menu_opt0.h"         // the detail's type icons
#include "tables/menu_saveform.h"     // the grey palettes (ctMenuChromeSavePal)
#include "tables/menu_loader.h"       // the description line's colours (ctLoaderVwfTone)
#include "ct_vm.h"                     // CtCodeChar
#include "marks8.h"
#include "menu_priv.h"

#define MT_X   16                                    /* TIME/G box: tile rows 20-25, cols 2-13 */
#define MT_Y   152

// stat indices within +0x0B: 0 Power, 1 Stamina, 2 Speed, 3 Magic, 4 Hit, 5 Evade, 6 M.Def
enum { ST_PWR = 0, ST_STAM, ST_SPD, ST_MAG, ST_HIT, ST_EV, ST_MDEF };

// A previewed value's palette (C2/A609): 08 higher = palette 2 (cyan), 1C lower = palette 7 (= dim2's tones).
int mToneDim(int tone) { return tone > 0 ? 5 : tone < 0 ? 2 : 0; }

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
  if (!h->rom || h->romLen < ROM_EQUIP_PLAQUE_TILES + 4 * 0x180) return;
  const long FF = ROM_BANK_FF;
  int id = charId & 7;
  int tile = CtRomByte(h->rom, 0x400000L, (long)(FF + 0xCE70 + id));                                      // + 0x200
  long pp = CtRomByte(h->rom, 0x400000L, (long)(FF + 0xCE78 + 2 * id)) | (CtRomByte(h->rom, 0x400000L, (long)(FF + 0xCE79 + 2 * id)) << 8);
  mRomTiles4(fb, h, FF + 32L * (tile - 1), 6, 6, 120, 24, FF + pp);       // tile 0x201 = FF/0000
  int x = CtRomByte(h->rom, 0x400000L, (long)(ROM_EQUIP_PLAQUE_INDEX + id));
  int w = CtRomByte(h->rom, 0x400000L, (long)(FF + 0xCE88 + x)) | (CtRomByte(h->rom, 0x400000L, (long)(FF + 0xCE89 + x)) << 8);
  long ep = CtRomByte(h->rom, 0x400000L, (long)(FF + 0xCE92 + x)) | (CtRomByte(h->rom, 0x400000L, (long)(FF + 0xCE93 + x)) << 8);
  if ((w & 0x3FF) >= 0x100) mRomTiles4(fb, h, FF + 0xD5E4 + 32L * ((w & 0x3FF) - 0x100), 6, 2, 176, 24, FF + ep);
}
// The opt0 (Equip/Status) detail in the right window: the portrait and plaque (mDetailArt), then name (176,48), LEVEL
// (176,64, value x232), the 4 equipped items (8x8 type icon x136 + name x144), the 7 stats in two columns (labels
// x120/x176, values x168/x232), then EXP and NEXT.
static void mDetailDraw(const CtMenuHost* h, uint8_t* fb, const CtFrameEquipDetail* o) {
  mDetailArt(h, fb, o->charId);
  mTextRaw(h, fb, o->name, 176, 48);                 // name (below the plaque)
  mText(h, fb, "LEVEL", 176, 64);  mStatCap(h, fb, o->lv, 7, 232, 64);   // string 04: code 0C cap 7
  // On the Equip screen the non-cursor rows dim the type icon too: its colours are the Save screen's grey palette 3.
  uint32_t eqIconDimPal[16] = { 0 };                 // (colour 0 is clear)
  for (int c = 1; c < 16; c++) {
    const uint8_t* rgb = ctMenuChromeSavePal[3][c];
    eqIconDimPal[c] = 0xFF000000u | ((uint32_t)rgb[2] << 16) | ((uint32_t)rgb[1] << 8) | rgb[0];
  }
  for (int i = 0; i < 4; i++) {
    int y = EQ_GEAR_Y(i);
    int rowDim = (o->brightGear >= 0 && i != o->brightGear);   // non-cursor Equip row -> dim icon + text
    const uint8_t* ic = o->gearId[i] ? mEquipIcon(o->gearId[i]) : NULL;   // the item's own type icon
    if (ic) mBlitIndexed(fb, ic, 8, 8, 136, y, rowDim ? eqIconDimPal : gen_opt0_pal0);   // type-icon (x136)
    mDim = rowDim ? 2 : 0;                             // Equip: the non-cursor slots use the lighter dim2
    mTextRaw(h, fb, o->gear[i], 144, y);               // equipped-item name (x144)
    mDim = 0;
  }
  // stats: label column x120, right column x176, 12 px pitch
  // (under the candidate list's preview each value is the NEW one, in C2/A5E7's palette for its row)
  #define ST_NUM(i, x, y) do { mDim = mToneDim(o->statTone[i]); mStatCap(h, fb, o->stat[i], kStatCap[i], x, y); mDim = 0; } while (0)
  mText(h, fb, "PWR.", 120, 132);  ST_NUM(ST_PWR, 168, 132);   // labels carry a trailing '.', except HIT
  mText(h, fb, "SPD.", 176, 132);  ST_NUM(ST_SPD, 232, 132);
  mText(h, fb, "HIT", 120, 144);   ST_NUM(ST_HIT, 168, 144);
  mText(h, fb, "EV.",  176, 144);  ST_NUM(ST_EV, 232, 144);
  mText(h, fb, "MAG.", 120, 156);  ST_NUM(ST_MAG, 168, 156);
  mText(h, fb, "STAM.",176, 156);  ST_NUM(ST_STAM, 232, 156);
  mText(h, fb, "M DEF.",120, 168); ST_NUM(ST_MDEF, 232, 168);   // "M DEF." (space + trailing dot)
  #undef ST_NUM
  mText(h, fb, "EXP", 120, 184);   mNumR(h, fb, o->exp, 232, 184);
  mText(h, fb, "NEXT",120, 192);   mNumR(h, fb, o->next, 232, 192);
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
// `attackDim` / `defenseDim` = the two numbers' own palettes.
static void mAtkDefCells(const CtMenuHost* h, uint8_t* fb, int textInset, int y, int charId, int attack, int defense, int dim,
                         int attackDim, int defenseDim) {
  int x0 = MP_X + textInset;
  mDim = dim;
  const uint32_t* ipal = mDim ? mDimPal(gen_opt0_pal0) : gen_opt0_pal0;  // icons dim with the text
  // C2/A216 -> C2/A1EF: `LDA $9A90 / AND #0007 / STA $0D4D / ... LDA #0020 / TSB $0D4D`, and string 0's code 07
  // (C2/F071) writes $0D4D as the cell: tile 0x20 | the sheet's character id ($9A90 = the sheet's byte 0), the weapon
  // id never read (the Blackbird, weapons confiscated: Marle 0021 and Lucca 0022 with weapon 00, leg 125 f67400).
  const uint8_t* wic = gen_opt0_icon_tiles[charId & 7];   // (the party panel's code 07 cell)
  if (wic) mBlitIndexed(fb, wic, 8, 8, x0 + 8, y, ipal);                 // weapon icon (attack)
  mDim = attackDim;
  mNumR(h, fb, attack, x0 + 40, y);
  mBlitIndexed(fb, gen_opt0_icon_def, 8, 8, x0 + 48, y, ipal);           // shield icon (defence)
  mDim = defenseDim;
  mNumR(h, fb, defense, x0 + 80, y);
  mDim = 0;
}
void mPanelAtkDefRow(const CtMenuHost* h, uint8_t* fb, int textInset, int y, int charId, int attack, int defense, int dim) {
  mAtkDefCells(h, fb, textInset, y, charId, attack, defense, dim, dim, dim);
}
// One member's panel in the party's column at line y, with its 4th row.
static void mMemberDraw(const CtMenuHost* h, uint8_t* fb, int y, const CtFrameMenuPanel* o, int dim) {
  if (!o->on) return;
  mPanelDraw(h, fb, MP_X, y, o, 8, dim);
  mAtkDefCells(h, fb, 8, y + 40, o->charId, o->attack, o->defense, dim, dim ? dim : mToneDim(o->attackTone),
               dim ? dim : mToneDim(o->defenseTone));
}
// The window's three members, `base` lines lower: brightRow's is bright, the others dim (C2/9E76).
static void mMembersDraw(const CtMenuHost* h, uint8_t* fb, const CtFrameEquipMenu* f, int base) {
  for (int row = 0; row < 3; row++) mMemberDraw(h, fb, 8 + row * MP_PITCH + base, &f->member[row], row != f->brightRow);
}
// The TIME / G box (C2/F28E).
static void mTimeGold(const CtMenuHost* h, uint8_t* fb, const CtFrameEquipMenu* f) {
  mText(h, fb, "TIME", MT_X + 8, MT_Y + 24);         // TIME row (y 176)
  // The separator is tile 0x2D, not the charset ':' (0xE3): C2/F28E builds the clock into the tilemap and writes the
  // middle cell itself (2F2B2 `LDA $7D / AND #FF00 / ORA #002D / STA $0000,X`). The two are different glyphs.
  { char t[3]; t[2] = 0;
    t[0] = (char)('0' + f->hours / 10); t[1] = (char)('0' + f->hours % 10);
    mText(h, fb, t, MT_X + 48, MT_Y + 24);
    mGlyph(h, fb, 0x2D, MT_X + 64, MT_Y + 24);
    t[0] = (char)('0' + f->minutes / 10); t[1] = (char)('0' + f->minutes % 10);
    mText(h, fb, t, MT_X + 72, MT_Y + 24); }
  mNumR(h, fb, f->gold, MT_X + 80, MT_Y + 40);       // gold row (y 192), the value then G on the right
  mText(h, fb, "G", MT_X + 80, MT_Y + 40);
}

// ---- The BG1 layer the slides move and cut per line, drawn apart ----
uint8_t mSlideTxt[MH * MW * 3];
void mSlideTxtClear(void) {                             // (1,2,3) cannot be a PPU colour: (v<<3)|(v>>2) is 0 or >= 8
  for (int i = 0; i < MH * MW; i++) { mSlideTxt[i * 3] = 1; mSlideTxt[i * 3 + 1] = 2; mSlideTxt[i * 3 + 2] = 3; }
}
// fb(x, y) = the layer's (x, y + srcOff) over lines [y0, y1) and the pixels [x0, x1)
void mSlideTxtBlitX(uint8_t* fb, int srcOff, int y0, int y1, int x0, int x1) {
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
// ...and over screen columns 2-13
static void mSlideTxtBlit(uint8_t* fb, int srcOff, int y0, int y1) { mSlideTxtBlitX(fb, srcOff, y0, y1, 16, 112); }

// C2/A38B: the slot's label = the 10-byte record C2/A3BA + slot*10, written by C2/EF65 (the 8x8 menu font) from BG1
// cell $3086 = x 24; the records carry their own spaces, so Weapon/Helmet/Armor start at x 40 and Accessory at x 24.
// menu2_equip_change.md.
static void mSlotLabel(const CtMenuHost* h, uint8_t* fb, int slot, int y) {
  if (!h || !h->rom || h->romLen < ROM_EQUIP_SLOT_LABELS + 40 || !h->drawGlyph) return;
  if (y < mClipTop || y >= mClipBot) return;
  const uint8_t* r = CtRomPtr(h->rom, h->romLen, ROM_EQUIP_SLOT_LABELS + (slot & 3) * 10, 10);
  char own[11], word[CT_WORD_CELLS]; int at = -1, n = 0;                // (its word, between the blanks)
  for (int k = 0; h->words && k < 10 && r[k] && !(at >= 0 && (r[k] == 0xFF || r[k] == 0xEF)); k++)
    if (r[k] != 0xFF && r[k] != 0xEF) { if (at < 0) at = k; own[n++] = CtCodeChar(r[k]); }
  own[n] = 0;
  if (n && h->words->label(own, word, sizeof word)) {                   // (a longer one begins further left)
    int w = 0;
    for (const char* p = word; *p; p++) w += !ctTextIsMark((uint8_t)*p);
    mTextRaw(h, fb, word, 24 + 8 * (at + w > 10 ? 10 - w : at), y);
    return;
  }
  for (int k = 0; k < 10; k++) {
    if (!r[k]) break;                                                   // C2/EF7E: 00 ends the string
    if (r[k] != 0xFF && r[k] != 0xEF) h->drawGlyph(fb, r[k], 24 + 8 * k, y);
  }
}
static MenuChromeLook mEquipLook(const CtMenuHost* h, const CtFrameEquipMenu* f) {
  return (MenuChromeLook){ .h = h, .windows = &f->windows };
}
// The gear's column with its top on line `gearTop`: BG2 rows 40-57 = the built panel's rows 8-25, BG1 rows 41-42 =
// C2/A38B's copy of the label rows 9-10. It never shows above line 64: risen with the list, it goes under the member's
// box line by line.
static void mGearColumn(const CtMenuHost* h, uint8_t* fb, const CtFrameEquipMenu* f) {
  const MenuChromeLook look = mEquipLook(h, f);
  const int gearTop = f->gearTop, slot = f->slot;
  const int top = gearTop > EQ_GEAR_TOP ? gearTop : EQ_GEAR_TOP;
  mChromeRowsTM(&look, fb, ctMenuChromeEquipTM, 8, 25, 2, 13, gearTop - EQ_GEAR_TOP, -1, top, CT_MENU_EQUIP_MARBLE_Y);
  mSlideTxtClear();
  mSlotLabel(h, mSlideTxt, slot, 80);
  mSlideTxtBlit(fb, EQ_GEAR_TOP - gearTop, top, CT_MENU_EQUIP_MARBLE_Y);
}
// The candidate rows, 12 px apart, 44 lines under the column's top: y = 108 + row*12 in substate 2, 76 + row*12 in
// substate 3 (the nav graph's list cells 4..11; $FF:BEA4's 4-tile-row block copy == $0D93 0x62 -> 0x42). The one-row
// slide (C2/EB9B + C2/EB1F) moves the rows and the incoming one $0DAB px a step as one strip, cut to lines 72-167.
// menu2_equip_change.md.
#define CT_MENU_EQ_LIST_BAND0 72       /* the list's first band line (the channel-6 table: 72 lines at 1F0 first) */
static void mEquipRows(const CtMenuHost* h, uint8_t* fb, const CtFrameEquipMenu* f) {
  uint8_t* list = f->slide ? mListStrip : fb;
  if (f->slide) mListStripClear();
  for (int k = 0; k < f->rowN; k++) mTextRaw(h, list, f->row[k], 24, f->gearTop + 44 + (f->row0 + k) * 12);
  // (fb(y) = strip(y + $0DAB))
  if (f->slide) mListStripBlit(fb, CT_MENU_EQ_LIST_BAND0, CT_MENU_EQ_LIST_BAND0 + 96, f->slide);
}
static void mEquipHand(const CtMenuHost* h, uint8_t* fb, const CtFrameHand* o) {
  if (o->on) mHandCursor(h, fb, o->x, o->y);
}

// ---- The views ----
static uint16_t mColTM[CT_MENU_CHROME_TMW * CT_MENU_CHROME_TMH];     // the party column's own map while it moves
static void mSelectDraw(const CtMenuHost* h, uint8_t* fb, const CtFrameEquipMenu* f) {
  const MenuChromeLook look = mEquipLook(h, f);
  mChromeMembers(&look, fb, f->preview, f->brightRow);
  mMembersDraw(h, fb, f, 0);
  mTimeGold(h, fb, f);
  mDetailDraw(h, fb, &f->detail);
}
// C2/9DAF: the column moved over the old window and the incoming member, lines 16-159, screen columns 2-13.
static void mMemberSlideDraw(const CtMenuHost* h, uint8_t* fb, const CtFrameEquipMenu* f) {
  const MenuChromeLook look = mEquipLook(h, f);
  const int d = f->columnUp, below = f->incomingRow > 0;   // fb(y) = the strip (y + d)
  mChromeMembers(&look, fb, 0, f->brightRow);
  // BG2: the three boxes as C2/9E76 left them, and the incoming one (dim) past the end the column moves towards
  const uint16_t* cs = mChromeApplyCharSel(ctMenuChromeEnteredTM[0], mColTM, f->brightRow);
  mChromeRowsTM(&look, fb, cs, 2, 19, 2, 13, -d, -1, 16, 160);
  mChromeRowsTM(&look, fb, cs, 2, 7, 2, 13, (below ? 144 : -48) - d, 1, 16, 160);
  // BG1: the old window's panels and the incoming member's (row 3 below, row -1 above), drawn apart and moved
  mSlideTxtClear();
  int base = below ? 0 : MP_PITCH;                     // (an Up's row -1 would sit above the layer: all one row lower)
  mMembersDraw(h, mSlideTxt, f, base);
  mMemberDraw(h, mSlideTxt, 8 + f->incomingRow * MP_PITCH + base, &f->incoming, 1);
  mSlideTxtBlit(fb, d + base, 16, 160);
  mTimeGold(h, fb, f);
  mDetailDraw(h, fb, &f->detail);
}
// C2/A71E + C2/A7B7: the member select as it stands, without its hand, under the offset-per-tile band.
static void mEntryDraw(const CtMenuHost* h, uint8_t* fb, const CtFrameEquipMenu* f) {
  const MenuChromeLook look = mEquipLook(h, f);
  mSelectDraw(h, fb, f);
  if (f->columnUp > 0) {                                // the party column, lines 16 .. 16+$22: its own map moved up
    const int bot = f->gearTop < 160 ? f->gearTop : 160;
    const uint16_t* cs = mChromeApplyCharSel(ctMenuChromeEnteredTM[0], mColTM, f->brightRow);
    mChromeRowsTM(&look, fb, cs, 2, 19, 2, 13, -f->columnUp, -1, 16, bot);
    mSlideTxtClear();
    mMembersDraw(h, mSlideTxt, f, 0);
    mSlideTxtBlit(fb, f->columnUp, 16, bot);
  }
  mGearColumn(h, fb, f);
}
// C2/A85C: over the gear panel's chrome, the party's column above gearTop and the gear's below.
static void mExitDraw(const CtMenuHost* h, uint8_t* fb, const CtFrameEquipMenu* f) {
  const MenuChromeLook look = mEquipLook(h, f);
  CtMenuChromeEquip(&look, fb);
  mDetailDraw(h, fb, &f->detail);
  // the party column: BG2 rows 2-25 as BE5B + C2/9E76 (over panels 0-2, rows 2-19, BG1 and BG2) left them
  static uint16_t tm[CT_MENU_CHROME_TMW * CT_MENU_CHROME_TMH];
  memcpy(tm, ctMenuChromeEquipTM, sizeof tm);
  for (int r = 8; r <= 25; r++)
    for (int c = 2; c < 14; c++) tm[r * CT_MENU_CHROME_TMW + c] = tm[(2 + (r - 2) % 6) * CT_MENU_CHROME_TMW + c];
  mChromeRowsTM(&look, fb, mChromeApplyCharSel(tm, mColTM, f->brightRow), 2, 25, 2, 13, -f->columnUp, -1, 16, f->gearTop);
  mSlideTxtClear();
  mMembersDraw(h, mSlideTxt, f, 0);
  mTimeGold(h, mSlideTxt, f);
  mSlideTxtBlit(fb, f->columnUp, 16, f->gearTop);
  mGearColumn(h, fb, f);
}
// The gear select: only the picked member's panel (others collapsed) and no TIME/G box, unlike the char select.
static void mGearDraw(const CtMenuHost* h, uint8_t* fb, const CtFrameEquipMenu* f) {
  const MenuChromeLook look = mEquipLook(h, f);
  CtMenuChromeEquip(&look, fb);
  mMemberDraw(h, fb, 8, &f->picked, 0);
  mSlotLabel(h, fb, f->slot, 80);                        // the slot-type label (C2/A38B)
  mEquipRows(h, fb, f);
  mDetailDraw(h, fb, &f->detail);
}
// The description bar, under its line (C2/A44A -> C2/F2F3): the candidate list chrome's tile rows 22-25 (C2/A41A's
// $FF:BEEC block copy puts them there from the off-screen backup), climbing from the window's bottom, its top at 176 + (32 - rise); once the loop has exited
// (rise = 32) the bar has its own ramp (mWinGradEquipList).
static void mListBar(const MenuChromeLook* look, uint8_t* fb, int rise) {
  if (rise >= CT_MENU_EQ_LIST_RISE_PX) mChromeRowsGrad = mWinGradEquipList();
  mChromeRowsTM(look, fb, ctMenuChromeEquipListTM, 22, 25, 2, 29, CT_MENU_EQ_LIST_RISE_PX - rise, -1, 16, CT_MENU_EQUIP_MARBLE_Y);
  mChromeRowsGrad = 0;
}
// The list risen, or the climb there and back (C2/A4AF, C2/A697), over the gear panel's chrome. The settled list is the
// climb's last pass: the column risen and the bar in place, the window tiles on the ramp of their destination line (a
// flat capture of the list chrome gets the box and bar borders wrong). Its right box is the shortened one, which ends
// at chrome tile row 21 (y168..175), see ctMenuChromeEquipListTM.
#define CT_MENU_EQ_LIST_DETAIL_BOT (22 * 8)
static void mListDraw(const CtMenuHost* h, uint8_t* fb, const CtFrameEquipMenu* f) {
  const MenuChromeLook look = mEquipLook(h, f);
  const int rise = EQ_GEAR_TOP - f->gearTop, open = rise >= CT_MENU_EQ_LIST_RISE_PX;
  CtMenuChromeEquip(&look, fb);
  mGearColumn(h, fb, f);
  if (open) mListBar(&look, fb, rise);
  mMemberDraw(h, fb, 8, &f->picked, 0);                  // the picked member's box on top; the detail stays put,
  if (open) mClipBot = CT_MENU_EQ_LIST_DETAIL_BOT;       //   clipped to the shortened box
  mDetailDraw(h, fb, &f->detail);
  mClipBot = MH;
  if (!open) mListBar(&look, fb, rise);                         // (climbing, it goes over the detail's last rows)
  mEquipRows(h, fb, f);
}
// The Equip/Status screen, its background too.
void CtMenuDrawEquip(const CtMenuHost* host, uint8_t* fb, const CtFrameEquipMenu* f) {
  if (!host || !fb) return;
  CtMenuHost art = *host; art.mem = NULL;                // (the text and the art alone)
  const CtMenuHost* h = &art;
  switch (f->view) {
    case CT_EQUIP_SELECT:       mSelectDraw(h, fb, f); break;
    case CT_EQUIP_MEMBER_SLIDE: mMemberSlideDraw(h, fb, f); break;
    case CT_EQUIP_ENTRY:        mEntryDraw(h, fb, f); break;
    case CT_EQUIP_EXIT:         mExitDraw(h, fb, f); break;
    case CT_EQUIP_GEAR:         mGearDraw(h, fb, f); break;
    case CT_EQUIP_LIST:         mListDraw(h, fb, f); break;
  }
  mEquipHand(h, fb, &f->hand);
  if (f->desc[0]) {                                      // C2/FA49 is a VWF render, as on the Item screen
    if (h->vwfDraw) h->vwfDraw(fb, f->desc, 24, 188, ctLoaderVwfTone);
    else mTextRaw(h, fb, f->desc, 24, 188);
  }
  mScrollbar(fb, &f->bar);
}
