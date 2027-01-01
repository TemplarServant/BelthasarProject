// marks8.h - the accents a pack's words have and the game's fonts have not (marks8.c).
//
// In a text an accent is a code of its own before the letter it stands on, drawn with it and never counted. CT_MARKS: grave,
// acute, circumflex, tilde, diaeresis, ring, cedilla, caron. The last code turns the letter upside down.
#ifndef CT_MARKS8_H
#define CT_MARKS8_H
#include <stdint.h>
#define CT_MARKS "gactdr,v"
enum { CT_MARK_FIRST = 0x80, CT_MARK_TURNED = 0x88, CT_MARK_TILES = 0x200 };
static inline int ctTextIsMark(int c) { return c >= CT_MARK_FIRST && c <= CT_MARK_TURNED; }
// The 8x8 menu font: a letter with its accent is a character code from CT_MARK_TILES on, which says both and fits a tilemap word.
// `code` is the letter's own (A = A0); one that takes no such mark comes back as it is.
int CtMarkCode(int code, int mark);
// A character's 16 bytes: the font's own, or the letter and its accent drawn into `own`.
const uint8_t* CtMarkTile(const uint8_t* font, int code, uint8_t own[16]);
#endif
