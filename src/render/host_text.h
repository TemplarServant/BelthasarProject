// host_text.h - what the host and its parts use from host_text.c. Private to the Belthasar program.
#ifndef CT_HOST_TEXT_H
#define CT_HOST_TEXT_H
#include "rom_tables.h"
#include "field_canvas.h"
#include "frame.h"
#include "assets.h"   // CtAssets

// Font blob v2: [84 advance widths] + per glyph 12 rows x {plane0 u16 LE, plane1 u16 LE},
// bits 11..0 = pixels left..right (the full 12px VWF incl. wide m/w/M/W; widths = the ROM
// table at 0x0260E6 -- the exact pen advance, no extra spacing).
#define FONT_GLYPHS 84

#define TB_LINES 4

// 0x09/0x0A -- the page break that turns itself: C0/2181 sends it to 21D8 without 21D3's `$34 := FFFF`, so state 7
// finds $0134 == 0 and C0/20A5 advances at once (Gaspar's "blah, blah, blah" at the End of Time, the only two
// uses). assets/text.py packs it as this marker; 0x0B/0x0C stay '\f'.
#define TB_AUTOPG '\v'

#define TB_PGBRK(c) ((c) == '\f' || (c) == TB_AUTOPG)

#define TB_H     80

#define TB_TOPY  8

/* The line's text is the strip the engine drew (C2/0003 / C2/0009 into $7E:B400): its pen starts at $0234 = 8 (C2/57FD,
   `$0214` = 0) and BG3's scroll record puts the strip's rows on the band's lines (battleMsgWindowDraw).
   disasm/notes/battle_results_text_origin.md, battle_message_window.md. */
#define TB_BOTY  131

// The indent a line-break token carries: 0x05/0x07/0x09 are a bare newline and 0x06/0x08/0x0A newline then indent
// three; 0x0B/0x0C are the page break's two. The typewriter (C0/2126) spends one iteration on a control code, so the
// three spaces are never typed. The packer marks them with '\x02' (assets/extract_assets.py pack_dialogue) instead of
// real spaces, because the ROM follows a bare break with literal spaces in 16 places. TB_IND draws like ' ' (4px) and
// costs no typewriter iteration. disasm/notes/textbox.md, "The typewriter's COST MODEL".
#define TB_IND   '\x02'

#define TB_MAXPAUSE 32

// ---- character name-entry screen (event op 0xC8 operand 0xC0+id; ROM C2/E40E) ----
// The on-screen keyboard: the 8-row x 10-col grid from ROM table $FF:C9AC (file 0x3FC9AC), index = row*10 + col, in
// CT charset bytes (cGlyph maps 0xA0+ directly). A types a character (max 5), B backspaces, accept writes the name to
// the character's $7E:2C23 record (C2/E381).
// the ROM's own naming grid (FF:C9AC, 80 bytes): the container's (CT_ASSET_TABLE), else the user's dump
#define NAME_GRID (CtRomViewHas(ROM_NAME_KEYS) ? CtRomPtr(NULL, 0, ROM_NAME_KEYS, 80) : CtRomImage(NULL) + ROM_NAME_KEYS)

extern const uint8_t* tbWinPx;
extern int tbWinH;
extern const uint8_t* g_font;
extern int g_tbBoxes, g_tbWindows, g_tbReopen;
extern uint8_t g_winIdx[256 * 80];
extern int g_winIdxOk;
extern const uint8_t* nsPortrait[8];
extern const uint8_t* nsHand;
extern const uint8_t* mnPartySpr[7];
extern uint8_t* mnPartySprBuf[7];
extern const uint8_t* mnSprBlob[7];
extern uint32_t mnSprBlobLen[7];
extern const uint8_t* mnSprAnim[7];
extern uint32_t mnSprAnimLen[7];
extern CtAssets* mnAssets;
extern const uint8_t* nsTri;
extern const uint8_t* nsMsg;
extern uint8_t menuFontC2Buf[256 * 16];
extern const uint8_t* menuFontC2;

int tbConvert(const char* s, int len, char* out, int cap);
// The accents a pack's words have (src/mods/textpack.c), which the game's font has not: a code of its own before the letter it
// stands on, drawn with it and never counted. CT_MARKS: grave, acute, circumflex, tilde, diaeresis, ring, cedilla, caron. The
// last code turns the letter upside down.
#define CT_MARKS "gactdr,v"
enum { CT_MARK_FIRST = 0x80, CT_MARK_TURNED = 0x88 };
static inline int ctTextIsMark(int c) { return c >= CT_MARK_FIRST && c <= CT_MARK_TURNED; }
int ctTextHas(int c);                                              // 1 = the font has the letter
int ctTextWidth(const uint8_t* font, const char* s, int n);        // in points, as the box draws it
int tbStripPauses(char* s, int len, int* pausePos, int* pauseArg, int* nPause, int* autoEnd);
void fillBoxArenaRows(const uint8_t* mem, uint8_t* rows);
int fillBoxDyOf(int top, int h);   // the lines a box at `top`, `h` lines tall, is lowered by (0 with the mod off)
int fillBoxBegin(uint8_t* fb, int top, int h);
void fillBoxEnd(uint8_t* fb, int dy);
#define CT_TALL_BOXES 4                             // the taller picture's boxes (a mod, X13 R5/R6): taken out of the view
extern int g_tallBoxOn, g_tallBoxN;                 //   at fillBoxEnd: per box the rows it drew (Top, H) and its own place
extern int g_tallBoxTop[], g_tallBoxH[], g_tallBoxAt[], g_tallBoxAtH[];   //   (At, AtH); its pixels and number (1..) per
extern uint8_t g_tallBoxPx[], g_tallBoxM[];         //   pixel, CAMW x CAMH
void tallBoxReset(void);
int pageChars(const char* s, int start, int end);
int layoutLines(const uint8_t* font, const char* s, int len, int* lineStart, uint8_t* lineBrk, int maxLines);
int choiceOptions(const char* s, int start, int end);
void drawTextBox(uint8_t* fb, const uint8_t* font, const CtFrameTextBox* tb);
// A window line's 64 characters as C0/6ECB ships them to VRAM ($5800 + line * $200): `n` characters of `s` from `pos`.
#define CT_TEXT_LINE_WORDS 0x200   // a line of the box's text as BG3 characters in VRAM
void CtTextLineChars(uint16_t out[CT_TEXT_LINE_WORDS], const uint8_t* font, const char* s, int len, int pos, int n);
int nameBuildFrames(void);
const uint8_t* mnPartySprFrame(int charId, int asmFrame, int* cropX, int* cropY);
const uint8_t* mnAnySprFrame(int sprId, int asmFrame, int* cropX, int* cropY);
void drawMenuGlyph(uint8_t* fb, int code, int x, int y);
void drawMenuGlyphDim(uint8_t* fb, int code, int x, int y);
void drawMenuGlyphDim2(uint8_t* fb, int code, int x, int y);
void drawMenuGlyphCyan(uint8_t* fb, int code, int x, int y);
void drawMenuGlyphYellow(uint8_t* fb, int code, int x, int y);
void drawMenuGlyphSave(uint8_t* fb, int code, int x, int y);
int mVwfWidth(const char* s);
void mVwfDraw(uint8_t* fb, const char* s, int x, int y, const uint8_t tone[4][3]);

#endif
