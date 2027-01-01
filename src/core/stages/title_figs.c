// title_figs.c -- the figures the title's sprites are, by name (title_figs.h; disasm/notes/title_intro.md sec. 6.5).
#include "title_figs.h"
#include "tables/title_intro.h"

uint8_t CtTitlePkgByte(uint16_t a) {
  a -= CT_TITLE_PKG_BASE;
  return a < sizeof ctTitlePkg ? ctTitlePkg[a] : 0;
}
// The letters' packages are ctTitleSlidePkg's, in its order.
uint16_t CtTitleFigPkg(int id) {
  switch (id) {
    case CT_TITLE_FIG_CLOCK_TOP:    return 0x603F;
    case CT_TITLE_FIG_CLOCK_BOTTOM: return 0x60BC;
    case CT_TITLE_FIG_HANDS:        return 0x61B4;
    case CT_TITLE_FIG_1995:         return 0x6186;
    case CT_TITLE_FIG_SQUARE:       return 0x61A7;
    case CT_TITLE_FIG_COPYRIGHT:    return 0x61D9;
    default:                        return ctTitleSlidePkg[id - CT_TITLE_FIG_H];
  }
}
int CtTitleFigLarge(int id) { return id == CT_TITLE_FIG_COPYRIGHT; }   // $7E:5D32 alone calls C3/0D5E
const char* CtTitleFigName(int id) {
  static const char* const name[CT_TITLE_FIGS] = { "clock top", "clock bottom", "H", "R", "O", "N", "O (last)", "hands", "1995",
                                                   "SQUARE", "copyright" };
  return id >= 0 && id < CT_TITLE_FIGS ? name[id] : "?";
}
void CtTitleFigAdd(CtFrameTitleFigs* f, int id, int first, int x, int y) {
  if (f->n >= (int)(sizeof f->e / sizeof f->e[0])) return;
  CtFrameTitleFig* e = &f->e[f->n++];
  e->id = (uint8_t)id; e->first = (uint8_t)first; e->count = (uint8_t)(CtTitlePkgByte(CtTitleFigPkg(id)) - 1);
  e->x = (int16_t)x; e->y = (int16_t)y;
}
int CtTitleFigSprites(const CtFrameTitleFigs* f, CtTitleSprite out[128]) {
  int n = 0;
  for (int k = 0; k < f->n; k++) {
    const CtFrameTitleFig* e = &f->e[k];
    const int large = CtTitleFigLarge(e->id);
    uint16_t p = (uint16_t)(CtTitleFigPkg(e->id) + 1);
    for (int i = 0; i < e->count && n < 128; i++, p += 4) {
      int x = (uint16_t)(CtTitlePkgByte(p + 2) + e->x);
      if (!large) x &= 0xFF;                               // an 8x8 piece past the edge wraps round
      else if (x >= 0x100) x = 0x101 - 0x200;              // a 16x16 one goes off the screen
      out[n++] = (CtTitleSprite){ (int16_t)x, (uint8_t)(CtTitlePkgByte(p + 3) + e->y), CtTitlePkgByte(p), CtTitlePkgByte(p + 1),
                                  large ? 16 : 8, (int8_t)e->id };
    }
  }
  return n;
}
