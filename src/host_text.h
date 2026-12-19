// host_text.h - what the host (field.c) and its parts use from host_text.c. Private to the Belthasar program.
#ifndef CT_HOST_TEXT_H
#define CT_HOST_TEXT_H
#include "field_host.h"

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
// the character's $7E:2C23 buffer (CtSetName).
// the ROM's own naming grid (FF:C9AC, 80 bytes): the container's (CT_ASSET_TABLE), else the user's dump
#define NAME_GRID (CtRomViewHas(0x3FC9AC) ? CtRomPtr(NULL, 0, 0x3FC9AC, 80) : CtRomImage(NULL) + 0x3FC9AC)

// The shell's screen $0D (the selector, the naming) was measured on, and its bakes cut from, the oracle's FRAME
// (ct.exe --peek's buffer), which centres the 224-line picture in a 239-line frame: snes/ppu.c ppu_putPixels puts the
// picture's line y at frame row 2y + 16, eight frame lines down. The bakes (CT_ASSET_NAMEWIN, CT_ASSET_NAMEMSG)
// keep that 8-line head; the positions below are the PICTURE's lines (the frame's minus NS_HEAD), and
// the bakes are drawn NS_HEAD lines up. Measured on the rule's cartridge, playthrough leg 49 (Robo's naming, f11160):
// the windows' ink on the picture's lines 8-214 (BG2's V scroll 1023: the name window is tile rows 1-8), where the
// port, drawing the frame's lines as the picture's, had 16-222 -- the whole screen identical 8 lines up.
#define NS_HEAD 8

extern const uint8_t* tbWinPx;
extern int tbWinH;
extern int tbWinGen;
extern const uint8_t* g_font;
extern int tbCream;
extern const CtFramePalette* g_tbTextCgram;   // (frame.h: the field box's colours, or NULL)
extern int g_tbBoxes, g_tbWindows, g_tbReopen;
extern int tbAnimBand;
extern uint8_t g_tbBg3Row[CAMH], g_tbBoxRow[CAMH];
extern int g_tbBg3On;
extern uint8_t g_tbMath[CAMH], g_tbTs[CAMH], g_tbFix[CAMH][3];
extern uint8_t g_tbCgwsel, g_tbWobjsel;
extern int16_t g_tbWinL[256], g_tbWinR[256];
extern int g_tbWinOn;
extern int g_tbMathOn;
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
extern const uint8_t* nsWin;
extern const uint8_t* nsMsg;
extern uint8_t menuFontC2Buf[256 * 16];
extern const uint8_t* menuFontC2;

int tbConvert(const char* s, int len, char* out, int cap);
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
void drawCtWindow(uint8_t* fb, int top, int h);
int pageChars(const char* s, int start, int end);
int layoutLines(const uint8_t* font, const char* s, int len, int* lineStart, uint8_t* lineBrk, int maxLines);
void drawTbSlots(uint8_t* fb, const uint8_t* font, const char* s, int len, const int* pos, const int* n, int top);
int choiceOptions(const char* s, int start, int end);
void drawChoiceBox(uint8_t* fb, const uint8_t* font, const char* s, int len, const int* slotPos, const int* slotN, int start, int end, int sel, int full, int atTop, int optFirst);
int nameBuildFrames(void);
char ctToAscii(uint8_t c);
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
void drawNameScreen(uint8_t* fb, const uint8_t* font, int charId, const char* buf, int pos, int curRow, int curCol, int fade, int msg);

#endif
