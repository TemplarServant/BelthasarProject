// menu_name_pic.c - the drawer of the naming screen (docs/DECOUPLING_PLAN.md, phase P3). It reads its frame part (frame.h
// CtFrameNaming) alone, filled once a frame by field_menu.c; no WRAM is read here. The windows, the keyboard, the
// portraits, the arrows and the hand are the ROM's own art, from the asset container through the menu's host.
#include <string.h>
#include "romview.h"
#include "menu.h"
#include "menu_priv.h"

// The two bakes (CT_ASSET_NAMEWIN, CT_ASSET_NAMEMSG) are cut from the oracle's FRAME (ct.exe --peek's buffer), which
// centres the 224-line picture in a 239-line frame: snes/ppu.c ppu_putPixels puts the picture's line y at frame row
// 2y + 16, eight frame lines down. They are drawn that many lines up; the positions below are the PICTURE's. Measured on
// the rule's cartridge, playthrough leg 49 (Robo's naming, f11160): the windows' ink on the picture's lines 8-214 (BG2's
// V scroll 1023: the name window is tile rows 1-8).
#define NAME_HEAD  8
#define NAME_KEY_X 52          // the keyboard's first key, and the keys' pitch both ways
#define NAME_KEY_Y 84
#define NAME_PITCH 16
#define NAME_X     160         // the name: letter i at NAME_X + 8 i
#define NAME_Y     40
#define NAME_FACE_X 88         // the portrait
#define NAME_FACE_Y 16
#define NAME_KEYS  0x3FC9ACL   // the keyboard's 8 rows of 10 characters (C2/E330 `LDA $FFC9AC,X`)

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
  if (h->nameWin)                                          // the windows: BG2 under its gradient, black elsewhere
    nameBlitRgb(fb, h->nameWin + 4, h->nameWin[0] | (h->nameWin[1] << 8), h->nameWin[2] | (h->nameWin[3] << 8), 0, -NAME_HEAD);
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
