// fightwords.c - a pack's words in a fight (fightwords.h). The fight writes, counts and types its own: the strip's words are changed in
// a copy of the tilemap it uploaded, the message's in the picture's copy of the window's characters.
#include "fightwords.h"
#include "bank7f_ram.h"
#include "battle_ram.h"
#include "ct_vm.h"                         // CtNameText
#include "field_ram.h"
#include "host_text.h"
#include "menu_ram.h"
#include "rom_tables.h"
#include "romview.h"
#include "textpack.h"
#include "vwf.h"
#include "wordpack.h"
#include <stdio.h>
#include <string.h>

// ---- The strip ----
// BG3 rows 1 to 6 (battle_hud.c): an entry has two rows, its letters in the lower one. What a row holds is told by where its words
// stand: a seat's commands at column 6 x seat + 2, an enemy at 1, a tech at 6 between blanks, a header of the techs and an item at 3.
enum { ROWS = CT_BSTRIP_TEXT_SIZE / 0x40, COLS = 32, TILES = 0x100, BLANK = 0xFF, STAR = 0x2F, COLON = 0x5F, NAME = 11, ITEM = 10,
       WINDOW = 7, COL_ENEMY = 1, COL_LIST = 3, COL_TECH = 6, COL_COLON = 14, COL_KIND = 22 };
typedef uint16_t Row[COLS];

static int blank(int code) { return !code || code == 0xEF || code == BLANK; }
static int code(uint16_t w) { w &= 0x3FF; return w < TILES ? -1 : w >= CT_MARK_TILES ? 0 : w - TILES; }   // (-1: no letter of the font)
static int clear(const Row r, int from, int to) { for (; from < to; from++) if (!blank(code(r[from]))) return 0; return 1; }
static int reads(const Row r, int at, long rom, int n) { for (int i = 0; i < n; i++) if (code(r[at + i]) != CtRomByte(NULL, 0, rom + i)) return 0; return 1; }
static void wordOf(const Row r, int at, int n, char* out) {
  for (int i = 0; i < n; i++) out[i] = code(r[at + i]) < 0 ? ' ' : ctWordLetterOf((uint8_t)code(r[at + i]));
  while (n && out[n - 1] == ' ') n--;
  out[n] = 0;
}
static void put(uint16_t* cell, int n, int i) {            // entry i of the strip's list
  char mine[CT_WORD_CELLS];
  if (CtWordEntry(CT_LIST_STRIP, i, NULL, mine, sizeof mine)) ctWordCells(cell, n, mine, TILES);
}
static int command(Row* r, int seat) {                     // its window is open: the commands' words
  const int at = 6 * seat + 2; const long k = reads(r[4], at, ROM_COMMAND_WINDOW + 23, 4) ? ROM_COMMAND_WINDOW : ROM_COMMAND_WINDOW_COMBO;
  for (int y = 0; y < 3; y++) if (!reads(r[2 + 2 * y], at, k + 9 + 14 * y, 4)) return 0;
  put(r[2] + at, 4, CT_STRIP_ATTACK);
  put(r[4] + at, 4, k == ROM_COMMAND_WINDOW ? CT_STRIP_TECH : CT_STRIP_COMBO);
  put(r[6] + at, 4, CT_STRIP_ITEM);
  return 1;
}
static void enemy(Row r, int covered, const uint8_t* mem) {   // `covered`: the seats whose windows stand over the name
  char mine[CT_WORD_CELLS]; uint16_t cell[NAME];
  for (int k = 0; k < 3; k++) {
    const uint8_t* const own = mem + BR_ENEMY_NAMES + k * 24; int seen = 0, i = 0;
    if (!mem[BR_ENEMY_TYPE_COUNT + k]) continue;
    for (; i < NAME; i++) {
      int under = 0;
      for (int s = 0; s < 3; s++) under |= (covered >> s & 1) && COL_ENEMY + i >= 6 * s && COL_ENEMY + i < 6 * s + WINDOW;
      if (under) continue;
      if (code(r[COL_ENEMY + i]) != own[i]) break;
      seen |= 1 << i;
    }
    if (i < NAME || !seen || !CtWordEntry(CT_LIST_ENEMIES, mem[BR_ENEMY_TYPE_ID + 2 * k], NULL, mine, sizeof mine)) continue;
    for (i = 0; i < NAME; i++) cell[i] = r[COL_ENEMY + (seen >> i & 1 ? i : seen & 1 ? 0 : NAME - 1)];   // (a cell under a window has its attributes)
    ctWordCells(cell, NAME, mine, TILES);
    for (i = 0; i < NAME; i++) if (seen >> i & 1) r[COL_ENEMY + i] = cell[i];
    return;
  }
}
static int header(Row r) {                                 // the brackets stand close to the words
  char mine[CT_WORD_CELLS];
  for (int k = 0; k < 2; k++) {
    if (!reads(r, COL_LIST, ROM_COMBO_TECH_HEADERS + 18 * k, 18)) continue;
    if (!CtWordEntry(CT_LIST_STRIP, CT_STRIP_DUAL + k, NULL, mine, sizeof mine)) return 1;
    const uint16_t end = r[COL_LIST + 17]; const int n = CtWordLetters(mine);
    ctWordCells(r + COL_LIST + 1, 17, mine, TILES);
    r[COL_LIST + 1 + n] = end;
    return 1;
  }
  return 0;
}
static void list(Row r) {                                  // a tech or an item
  char own[NAME + 1], mine[CT_WORD_CELLS];
  if (code(r[COL_COLON]) == COLON && reads(r, COL_KIND, ROM_COMMAND_WINDOW + 37, 4)) {
    wordOf(r, COL_LIST, ITEM, own);
    if (CtWordInPlaceOf(CT_LIST_ITEMS, own, mine, sizeof mine)) ctWordCells(r + COL_LIST, ITEM, mine, TILES);
    put(r + COL_KIND, 7, CT_STRIP_KIND);
  } else if (clear(r, COL_LIST, COL_TECH) && clear(r, COL_TECH + NAME, COL_TECH + NAME + 4)) {
    const int star = code(r[COL_TECH]) == STAR;
    wordOf(r, COL_TECH + star, NAME - star, own);
    if (CtWordInPlaceOf(CT_LIST_TECHS, own, mine, sizeof mine)) ctWordCells(r + COL_TECH + star, NAME - star, mine, TILES);
  }
}
const uint8_t* CtFightWordsStrip(const uint8_t* strip, const uint8_t* mem) {
  static uint8_t my[CT_BSTRIP_VRAM_SIZE]; Row r[ROWS]; int covered = 0;
  if (!CtWordPackOn()) return NULL;
  memcpy(my, strip, sizeof my);
  for (int y = 0; y < ROWS; y++) for (int x = 0; x < COLS; x++) {
    r[y][x] = (uint16_t)(my[(y * COLS + x) * 2] | my[(y * COLS + x) * 2 + 1] << 8);
    if ((r[y][x] & 0x3FF) >= CT_MARK_TILES) r[y][x] = 0;   // (drawn as nothing; an accent's from here on)
  }
  for (int s = 0; s < 3; s++) covered |= command(r, s) << s;
  for (int y = 2; y <= 6; y += 2) {
    if (!covered && header(r[y])) continue;
    enemy(r[y], covered, mem);
    if (!covered) list(r[y]);
  }
  for (int y = 0; y < ROWS; y++) for (int x = 0; x < COLS; x++) { my[(y * COLS + x) * 2] = (uint8_t)r[y][x]; my[(y * COLS + x) * 2 + 1] = (uint8_t)(r[y][x] >> 8); }
  return my;
}

// ---- The message window ----
enum { STRIP = 0x400, HALF = 0x200, LINE = CT_WORD_LINE, WORDS = 8 };
typedef struct Words { int n; char code[WORDS], text[WORDS][LINE]; } Words;   // what stands for a line's words in braces, as the game reads them

// The words in braces of the game's own line `own`, and whether the pack names one of them otherwise. Each takes its argument where the
// text engine's cursor is ($0200 on: C2/5953, 5985, 59C8, 5A26, 5A8E); an item's number is $7F:0200 (C2/5B9B).
static int argued(const char* own, const uint8_t* mem, int item, Words* w) {
  int at = FR_TEXT_ARGS, renamed = 0;
  for (w->n = 0; *own && w->n < WORDS; own++) {
    if (*own != 1) continue;
    const int c = (uint8_t)*++own, list = c == CT_TAG_TECH ? CT_LIST_TECHS : c == CT_TAG_ENEMY ? CT_LIST_ENEMIES : CT_LIST_ITEMS;
    char* const to = w->text[w->n]; char name[8];
    to[0] = 0; w->code[w->n++] = (char)c;
    if (c == 0x0D) { snprintf(to, LINE, "%d", mem[at]); at++; }
    else if (c == 0x0E) { snprintf(to, LINE, "%d", mem[at] | mem[at + 1] << 8); at += 2; }
    else if (c == 0x0F) { snprintf(to, LINE, "%d", mem[at] | mem[at + 1] << 8 | mem[at + 2] << 16); at += 3; }
    else if (c == CT_TAG_NAME) { if (mem[at] < 7) snprintf(to, LINE, "%s", CtNameText(mem + BR_CHAR_NAME + mem[at] * 6, name)); at++; }
    else if (c == 0x1F || c == CT_TAG_TECH || c == CT_TAG_ENEMY) {
      const int id = c == 0x1F ? item : mem[at++];
      if (CtWordEntry(list, id, NULL, to, LINE)) renamed = 1; else if (ctWordOwn(list, id, to, LINE) < 0) to[0] = 0;
    }
  }
  return renamed;
}
// The line the window shows, whole, in the pack's words. 0 = the game's own stands.
static int lineOf(const uint8_t* mem, int item, char* out, int cap) {
  static const struct { long table; int list; } TABLE[] = { { ROM_TECH_DESC_PTRS, CT_LIST_TECH_LINES }, { ROM_ENEMY_TECH_TEXT_PTRS, CT_LIST_ENEMY_TECHS },
                                                            { ROM_BATTLE_MSG_PTRS, CT_LIST_MESSAGES } };
  const long table = (mem[BR_MSG_TABLE_PTR] | mem[BR_MSG_TABLE_PTR + 1] << 8 | (long)mem[BR_MSG_TABLE_PTR + 2] << 16) - 0xC00000L;
  const int id = mem[BR_MSG_ID]; int k = 0, n = 0; char own[1024], all[1024]; Words w;
  while (k < 3 && TABLE[k].table != table) k++;
  if (k == 3) return 0;
  const int list = TABLE[k].list;
  if (list == CT_LIST_TECH_LINES) return CtWordEntry(list, id, mem, out, cap);   // (members' names alone)
  if (ctWordOwn(list, id, own, sizeof own) <= 0) return 0;
  const int renamed = argued(own, mem, item, &w); const char* s = ctWordRaw(list, id);
  if (!s && !renamed) return 0;
  for (s = s ? s : own; *s && n < (int)sizeof all - LINE - 1; s++) {
    if (*s != 1) { all[n++] = *s; continue; }
    s++;
    for (int i = 0; i < w.n; i++) if (w.code[i] == *s) {   // (each of the game's is used once, where the line has two of a kind)
      n += snprintf(all + n, LINE, "%s", w.text[i]); w.code[i] = 0;
      break;
    }
  }
  all[n] = 0;
  ctWordCut(list, id, all, out, cap);
  return 1;
}
static int lettersOf(const uint8_t* mem, int item) {                 // the game's own line, typed to its end on a page of its own
  static uint8_t page[0x10000], w7f[0x201]; long len = 0; const uint8_t* const rom = CtBattleRom(&len);
  memcpy(page, mem, sizeof page);
  w7f[B7_TEXT_ARGS] = (uint8_t)item;
  for (int k = 0; k < 8 && page[BR_MSG_ENGINE_ANSWER]; k++) {
    page[BR_MSG_CHAR_QUOTA] = 0x40;
    if (CtVwfRunBanks(page, w7f, (long)sizeof w7f, rom, len) < 0) break;
  }
  return page[MR_VWF_GLYPH_COUNT];
}
// The NMI sends half of the strip's characters a frame ($CE14's bit 0 says which; cleared while the window is down), as the last frame
// left them (battle_nmi.c battleMsgStripUpload): the pack's line goes the same way, a frame and a half behind the typing.
static struct { int live, serial, mine, halfMine[2]; uint8_t count, preset, strip[STRIP], made[STRIP], half[2][HALF]; } s_msg;
static void halfSent(int k, int up) {
  s_msg.halfMine[k] = up && s_msg.mine;
  memcpy(s_msg.half[k], s_msg.made + k * HALF, HALF);
}
static void lineMade(const uint8_t* mem, int item) {
  char line[LINE]; uint16_t px[CT_TEXT_LINE_WORDS];
  memcpy(s_msg.strip, mem + BR_MSG_STRIP, STRIP);
  s_msg.mine = lineOf(mem, item, line, sizeof line);
  if (!s_msg.mine) return;
  const int typed = mem[MR_VWF_GLYPH_COUNT], all = lettersOf(mem, item), n = CtWordLetters(line);
  CtTextLineChars(px, g_font, line, (int)strlen(line), 0, typed >= all ? n : typed * n / all);
  for (int i = 0; i < CT_TEXT_LINE_WORDS; i++) { s_msg.made[i * 2] = (uint8_t)px[i]; s_msg.made[i * 2 + 1] = (uint8_t)(px[i] >> 8); }
}
void CtFightWordsMessage(CtBattleHost* h, int item) {
  const uint8_t* const mem = h->mem; const uint8_t count = mem[BR_MSG_STRIP_HALF_PARITY]; const int step = (uint8_t)(count - s_msg.count);
  int serial;
  if (!ctTextPackWords(&serial) || !h->msgStripLive) { s_msg.live = 0; return; }
  if (serial != s_msg.serial) { s_msg.live = 0; s_msg.serial = serial; }   // (another pack's words, or its own read again)
  if (s_msg.live && step == 1) halfSent(count & 1 ? 0 : 1, s_msg.preset == 0x10);
  // (the line is read again only when the game's has moved: its arguments may be another's by then)
  if (!s_msg.live || memcmp(s_msg.strip, mem + BR_MSG_STRIP, STRIP)) lineMade(mem, item);
  s_msg.preset = mem[BR_MSG_WINDOW_PRESET];
  if (!s_msg.live || step > 1) for (int k = 0; k < 2; k++) halfSent(k, s_msg.preset == 0x10);   // (a pack just put on, a state loaded)
  s_msg.live = 1; s_msg.count = count;
  for (int k = 0; k < 2; k++) if (s_msg.halfMine[k]) memcpy(h->msgStripVram + k * HALF, s_msg.half[k], HALF);
}
