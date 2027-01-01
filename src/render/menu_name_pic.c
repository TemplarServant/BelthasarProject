// menu_name_pic.c - the drawer of the naming screen (docs/DECOUPLING_PLAN.md, phase P3). It reads its frame part (frame.h
// CtFrameNaming) alone, filled once a frame by field_menu.c; no WRAM is read here. The windows' tiles and inks, the
// keyboard, the portraits, the arrows and the hand are the ROM's own art, from the asset container through the menu's host.
#include <string.h>
#include "rom_tables.h"
#include "romview.h"
#include "menu.h"
#include "menu_priv.h"
#include "tables/menu_chrome.h"  // ctMenuChromePal, the tilemap's size

// The prompt's bake (CT_ASSET_NAMEMSG) is cut from the oracle's FRAME (ct.exe --peek's buffer), which centres the
// 224-line picture in a 239-line frame: snes/ppu.c ppu_putPixels puts the picture's line y at frame row 2y + 16, eight
// frame lines down. It is drawn that many lines up; the positions below are the PICTURE's. The box shows only at the
// game's first naming ($299F = 0, C2/E52A), and what leaves $299F zero -- New Game's wipe C2/95BB -- also sets the
// window colour to 0 ($2991 = A0, C2:FCA7), so the bake's colour 0 is its only one.
#define NAME_HEAD  8
#define NAME_WIN_N 2           // the windows of the list $FF:C3BC (C2/E413) drawn here; the third is the prompt's
#define NAME_RAMP  7           // the list's $9D99 = $FF:BC48: the ramps of lines 8-71 and 72-215 (C2/86DD)
#define NAME_KEY_X 52          // the keyboard's first key, and the keys' pitch both ways
#define NAME_KEY_Y 84
#define NAME_PITCH 16
#define NAME_X     160         // the name: letter i at NAME_X + 8 i
#define NAME_Y     40
#define NAME_FACE_X 88         // the portrait
#define NAME_FACE_Y 16
#define NAME_KEYS  ROM_NAME_KEYS   // the keyboard's 8 rows of 10 characters (C2/E330 `LDA $FFC9AC,X`)

// The list's op 04s at $FF:C3C8 and $FF:C3CF, as C2/ED31 reads them: map, column, row, width, height. Written out because
// ct_assets.dat, all that a copy without the ROM file has, does not hold the list.
static const uint8_t nameWin[NAME_WIN_N][6] = { { 0x8B, 0x03, 10, 1, 18, 8 },      // the name's
                                                { 0x8B, 0x03, 4, 9, 24, 18 } };    // the keyboard's

static void nameBlitRgb(uint8_t* fb, const uint8_t* px, int w, int h, int x0, int y0) {   // opaque RGB, clipped
  for (int j = 0; j < h; j++)
    for (int i = 0; i < w; i++) {
      const int dx = x0 + i, dy = y0 + j;
      if (dx >= 0 && dx < MW && dy >= 0 && dy < MH) memcpy(fb + ((size_t)dy * MW + dx) * 3, px + ((size_t)j * w + i) * 3, 3);
    }
}
void CtMenuDrawName(const CtMenuHost* host, uint8_t* fb, const CtFrameNaming* f) {
  CtMenuHost art = *host; art.mem = NULL;                  // (the ROM's and the host's art alone)
  const CtMenuHost* h = &art;
  memset(fb, 0, (size_t)MW * MH * 3);
  static uint16_t tm[CT_MENU_CHROME_TMW * CT_MENU_CHROME_TMH];
  memset(tm, 0, sizeof tm);
  for (int i = 0; i < NAME_WIN_N; i++)
    mRomWindowCells(h, tm, nameWin[i], f->windows.colour);
  mChromeTM(&(MenuChromeLook){ .h = h, .windows = &f->windows }, fb, tm, 2, ctMenuChromePal, mWinGrad(NAME_RAMP));
  const uint8_t* keys = CtRomPtr(h->rom, h->romLen, NAME_KEYS, 80);
  for (int k = 0; k < 80; k++) h->drawGlyph(fb, keys[k], NAME_KEY_X + k % 10 * NAME_PITCH, NAME_KEY_Y + k / 10 * NAME_PITCH);
  // The portrait, C2/EC38 on the id `$0D46`: the seven party members' and, for id 7, the Epoch's -- its own 36 tiles
  // sent over the first portrait's (C2/E44D `CMP #07 / BCC` / `LDX #FC68 / JSR C2/8385`: $0480 bytes from $FF:EB88) and
  // its palette $FF:CE50. Measured on the rule's cartridge, playthrough leg 108 f35700: the Epoch's naming shows it.
  if (f->charId >= 0 && f->charId < 8 && h->namePortrait && h->namePortrait[f->charId]) {
    const uint8_t* p = h->namePortrait[f->charId];
    nameBlitRgb(fb, p + 2, p[0], p[1], NAME_FACE_X, NAME_FACE_Y);
  }
  // The name: the display list $FF:C41F's op 06 prints string 3D, `05 00 0F 00` = five characters at $7E:0F00, each byte
  // the tile's number as it is (C2/F036 -> C2/EF7E -> C2/EF97), 0 the end.
  for (int i = 0; i < 5 && f->name[i]; i++) h->drawGlyph(fb, f->name[i], NAME_X + i * 8, NAME_Y);
  if (h->arrowTri) {                                       // the arrows over and under the letter, apexes to it
    const uint8_t* t = h->arrowTri; const int x = NAME_X + f->letter * 8 - 2;
    mBlitRGBAFlipV(fb, t + 2, t[0], t[1], x, 25);
    mBlitRGBA(fb, t + 2, t[0], t[1], x, 47);
  }
  if (f->hand.on) mHandCursor(h, fb, f->hand.x, f->hand.y);
  if (f->prompt && h->nameMsg) {                           // "Enter a name, then push the Start Button.", its own place first
    const uint8_t* m = h->nameMsg;
    nameBlitRgb(fb, m + 8, m[4] | (m[5] << 8), m[6] | (m[7] << 8), m[0] | (m[1] << 8), (m[2] | (m[3] << 8)) - NAME_HEAD);
  }
}
