// wordpack.c - a pack's words for the menus, the fights and the maps (wordpack.h): the game's lists of them, which entry of the pack
// stands for which word of the game, and the files written.
#include "wordpack.h"
#include "artfile.h"
#include "artmap.h"
#include "battle_ram.h"
#include "battle_rom.h"
#include "ct_vm.h"
#include "datapack.h"
#include "host_text.h"
#include "menu.h"
#include "rom_tables.h"
#include "romview.h"
#include "textpack.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { LINE = CT_WORD_LINE, NAME_BYTES = 11, KINDS = 10, TABS = 0x76, CONFIG_NAMES = 12, CONFIG_RIGHT = 232, CONFIG_NAME_X = 48 };
#define MEMBERS "\x13\x14\x15\x16\x17\x18\x19"
#define MESSAGE "\x0D\x0E\x0F\x11\x1F\x21\x22"              // (the numbers, {name}, {item}, {tech}, {enemy})

// ---- The game's own words ----
static char letter(uint8_t code) {                         // a character of the game's, as the files' reader has it
  static const char REST[] = "!?/\xE1\xE2:&()'.,=-+%\xEE \xF0\xF1\xF2#";   // DE to F3
  const char c = CtCodeChar(code);
  return code >= 0xDE && code <= 0xF3 ? REST[code - 0xDE] : c == (char)0xEF ? ' ' : c;
}
int CtWordDecode(long at, char* out, int cap) {
  int n = 0;
  for (int left = 1024; left && n < cap - 4; left--, at++) {
    if (!CtRomViewHas(at)) return -1;
    const uint8_t c = CtRomByte(NULL, 0, at);
    if (!c) break;
    long from = at; int many = 1;
    if (c >= 0x21 && c < 0xA0) {                           // (the dictionary: a length and its letters)
      const long p = ROM_TEXT_DICT_PTRS + (c - 0x21) * 2;
      if (!CtRomViewHas(p) || !CtRomViewHas(p + 1)) return -1;
      from = ROM_BANK_DE + (CtRomByte(NULL, 0, p) | CtRomByte(NULL, 0, p + 1) << 8);
      many = CtRomByte(NULL, 0, from++);
    } else if (c < 0x21) {
      if (c == 0x12 || c == 0x03) { at++; if (c == 0x12) { out[n++] = 1; out[n++] = CtRomByte(NULL, 0, at) ? CT_TAG_ENEMY : CT_TAG_TECH; } }
      else if (c == 0x05 || c == 0x06) { out[n++] = '\n'; for (int k = 0; c == 0x06 && k < 3; k++) out[n++] = TB_IND; }
      else if (c >= 0x0D && c != 0x10) { out[n++] = 1; out[n++] = (char)c; }
      continue;
    }
    for (; many > 0 && n < cap - 4; many--, from++) {
      if (!CtRomViewHas(from)) return -1;
      out[n++] = letter(CtRomByte(NULL, 0, from));
    }
  }
  out[n] = 0;
  return n;
}
static int fromTable(long table, long bank, int i, char* out, int cap) {
  if (!CtRomViewHas(table + 2 * i) || !CtRomViewHas(table + 2 * i + 1)) return -1;
  return CtWordDecode(bank + (CtRomByte(NULL, 0, table + 2 * i) | CtRomByte(NULL, 0, table + 2 * i + 1) << 8), out, cap);
}
static int copied(const char* s, char* out, int cap) { snprintf(out, (size_t)cap, "%s", s ? s : ""); return (int)strlen(out); }
// Each gives entry i's own words and their length; 0 = it is blank, -1 = the data has not all of it.
static int ownItem(int i, char* out, int cap)      { return CtMenuItemName(NULL, 0, i, out, cap); }
static int ownItemLine(int i, char* out, int cap)  { return CtMenuEquipDesc(i, out, cap); }
static int ownTech(int i, char* out, int cap)      { return CtMenuTechName(NULL, 0, i, out, cap); }
static int ownTechLine(int i, char* out, int cap)  { return fromTable(ROM_TECH_DESC_PTRS, ROM_BANK_CC, i, out, cap); }
static int ownEnemyTech(int i, char* out, int cap) { return fromTable(ROM_ENEMY_TECH_TEXT_PTRS, ROM_BANK_CC, i, out, cap); }
static int ownMessage(int i, char* out, int cap)   { return fromTable(ROM_BATTLE_MSG_PTRS, ROM_BANK_CE, i, out, cap); }
static int ownPlace(int i, char* out, int cap)     { return fromTable(ROM_PLACE_NAME_PTRS, ROM_BANK_C6, i, out, cap); }
static int ownConfig(int i, char* out, int cap)    { CtMenuConfigBarStr(i, out, cap); return (int)strlen(out); }
static int ownChapter(int i, char* out, int cap)   { return copied(CtMenuLoaderChapterText(i), out, cap); }
static int ownEra(int i, char* out, int cap)       { return copied(CtMenuLoaderEraText(i), out, cap); }
static int ownEnemy(int i, char* out, int cap) {           // a record of eleven letters, blanks at its end
  int n = 0;
  for (; n < NAME_BYTES && n < cap - 1; n++) out[n] = letter(CtRomByte(NULL, 0, ROM_ENEMY_NAMES + (long)i * NAME_BYTES + n));
  while (n && out[n - 1] == ' ') n--;
  out[n] = 0;
  return n;
}
static int ownKind(int i, char* out, int cap) {            // the kinds of item, as the items come to them
  char kind[KINDS][LINE]; int n = 0;
  for (int id = 0, k; id <= 0xF1; id++) {
    if (!CtMenuItemKind(id, kind[n], LINE)) continue;
    for (k = 0; k < n && strcmp(kind[k], kind[n]); k++) {}
    if (k == n && n++ == i) return copied(kind[i], out, cap);
    if (n == KINDS) break;
  }
  return 0;
}

// ---- The lists ----
typedef struct List {
  int file, first, count, room, points;                    // entries `first` on, and their place: in letters, or in points
  int (*own)(int i, char* out, int cap);
  int named;                                               // the game has the word at hand where it draws it, not its number
  const char* tags, * where;
} List;
static const char* const FILES[CT_WORD_FILES] = { "items", "item_descriptions", "techs", "tech_descriptions", "enemies", "enemy_techs", "battle_messages",
                                                  "places", "menus" };
static const List LIST[CT_WORD_LISTS] = {
  { CT_WORDS_ITEMS,       0, 242,  10, 0, ownItem,      1, "", "" },
  { CT_WORDS_ITEM_LINES,  0, 242, 208, 1, ownItemLine,  0, "", "" },
  { CT_WORDS_TECHS,       0, 117,  11, 0, ownTech,      1, "", "" },
  { CT_WORDS_TECH_LINES,  0, 121, 208, 1, ownTechLine,  0, MEMBERS, "" },
  { CT_WORDS_ENEMIES,     0, 251,  11, 0, ownEnemy,     1, "", "" },
  { CT_WORDS_ENEMY_TECHS, 0, 227, 240, 1, ownEnemyTech, 0, MESSAGE, "" },
  { CT_WORDS_MESSAGES,    0,  14, 240, 1, ownMessage,   0, MESSAGE, "" },
  { CT_WORDS_PLACES,      0, 112,  96, 1, ownPlace,     0, MEMBERS "\x20", "" },
  { CT_WORDS_MENUS,      80,  10,   9, 0, ownKind,      1, "", ", the Item menu" },
  { CT_WORDS_MENUS,      90,  27, 128, 1, ownChapter,   1, "", ", the Save and Load menus" },
  { CT_WORDS_MENUS,     120,   8,  72, 1, ownEra,       1, "", ", the Save and Load menus" },
  { CT_WORDS_MENUS,     130,  50,  56, 1, ownConfig,    0, "", ", the Config menu's bar" } };

static const List* listOf(int file, int number) {
  for (int k = 0; k < CT_WORD_LISTS; k++)
    if (LIST[k].file == file && number >= LIST[k].first && number < LIST[k].first + LIST[k].count) return &LIST[k];
  return NULL;
}
int ctWordFileOf(const char* name) {
  for (int k = 0; k < CT_WORD_FILES; k++) {
    const char* const f = FILES[k]; const size_t n = strlen(f); size_t i = 0;
    while (i < n && (name[i] == f[i] || (f[i] != '_' && (name[i] | 32) == f[i]))) i++;
    if (i == n && name[n] == '.' && (name[n + 1] | 32) == 't' && (name[n + 2] | 32) == 'x' && (name[n + 3] | 32) == 't' && !name[n + 4]) return k;
  }
  return -1;
}
const char* ctWordTags(int file) {
  for (int k = 0; k < CT_WORD_LISTS; k++) if (LIST[k].file == file) return LIST[k].tags;
  return "";
}
int ctWordLetter(int file, int i, char* c, int n) {        // (the 8x8 font has no ellipsis, heart, note or infinity)
  const List* l = listOf(file, i);
  if ((l && l->points) || n != 1) return n;
  if (c[0] == '"') c[0] = (char)0xE1;
  if (c[0] == (char)0xF1) { memcpy(c, "...", 3); return 3; }
  return c[0] == (char)0xF0 || c[0] == (char)0xEE || c[0] == (char)0xF2 ? 0 : 1;
}
int CtWordLetters(const char* s) { int n = 0; for (; *s; s++) n += !ctTextIsMark((uint8_t)*s); return n; }

static int wide(const uint8_t* font, const char* s) {      // in points, a word in braces at its widest
  int w = 0;
  for (; *s; s++) { if (*s == 1 && s[1]) w += ctTextTagWide(*++s); else if (font) w += ctTextWidth(font, s, 1); }
  return w;
}
static int roomOf(const uint8_t* font, const List* l, int i) {
  const int k = (int)(l - LIST); char own[LINE];
  if (k == CT_LIST_TECHS) return l->room - (CtRomByte(NULL, 0, ROM_TECH_NAMES + (long)i * NAME_BYTES) == 0x2F);   // (the star takes a cell)
  if (k == CT_LIST_TECH_LINES && i >= TABS) return 136;    // (a tab's name begins at 96)
  if (k != CT_LIST_CONFIG || i >= CONFIG_NAMES) return l->room;
  const int w = ownConfig(i, own, sizeof own) ? wide(font, own) : 0;   // a setting's name leaves its value room, or takes what the game's takes
  return w > 112 ? w : 112;
}
static int cut(const uint8_t* font, int room, int points, const char* s, char* out, int cap) {   // whole letters, in `room`
  int n = 0, w = 0;
  while (*s) {
    const int b = ctTextIsMark((uint8_t)s[0]) && s[1] ? 2 : 1;
    w += points ? ctTextWidth(font, s, b) : 1;
    if (w > room || n + b >= cap) break;
    memcpy(out + n, s, (size_t)b); n += b; s += b;
  }
  out[n] = 0;
  return n;
}
static int isSame(const char* a, const char* b) {          // (the opening quote has two codes)
  for (; *a && *b; a++, b++) if (*a != *b && !((*a == '"' && *b == (char)0xE1) || (*b == '"' && *a == (char)0xE1))) return 0;
  return *a == *b;
}
static const char* entry(const List* l, int i) {           // the pack's, when it is not the game's own
  char own[1024];
  const char* const e = ctTextPackEntry(CT_WORDS_FIRST + l->file, l->first + i);
  if (!e || !*e) return NULL;
  const int n = l->own(i, own, sizeof own);
  return !n || (n > 0 && isSame(own, e)) ? NULL : e;
}

// ---- The pack's word for the game's ----
typedef struct Swap { int list; char own[40]; char mine[LINE]; } Swap;
static struct { int serial, n; Swap* s; } s_swap = { -1 };
static void swapsMake(int serial) {
  int most = 0;
  for (int k = 0; k < CT_WORD_LISTS; k++) most += LIST[k].named ? LIST[k].count : 0;
  if (!s_swap.s && !(s_swap.s = (Swap*)malloc((size_t)most * sizeof *s_swap.s))) return;
  s_swap.n = 0; s_swap.serial = serial;
  for (int k = 0; k < CT_WORD_LISTS; k++) for (int i = 0; LIST[k].named && i < LIST[k].count; i++) {
    const char* const e = entry(&LIST[k], i); Swap* const w = &s_swap.s[s_swap.n];
    if (!e) continue;
    w->list = k; LIST[k].own(i, w->own, sizeof w->own);
    cut(g_font, roomOf(g_font, &LIST[k], i), LIST[k].points, e, w->mine, sizeof w->mine);
    s_swap.n++;
  }
}
static int packOn(void) {                                  // it has words; the swaps are this pack's
  int serial; const int words = ctTextPackWords(&serial);
  if (!words) return 0;
  if (serial != s_swap.serial) swapsMake(serial);
  return 1;
}
int CtWordInPlaceOf(int list, const char* own, char* out, int cap) {
  if (!own[0] || !packOn()) return 0;
  for (int i = 0; i < s_swap.n; i++)                       // (of two the game spells alike, the first the pack changes)
    if (s_swap.s[i].list == list && !strcmp(s_swap.s[i].own, own)) { cut(g_font, 1 << 20, 0, s_swap.s[i].mine, out, cap); return 1; }
  return 0;
}
int CtWordEntry(int list, int i, const uint8_t* mem, char* out, int cap) {
  const List* const l = &LIST[list]; char all[1024]; int n = 0;
  if (i < 0 || i >= l->count || !packOn()) return 0;
  const char* e = entry(l, i);
  if (!e) return 0;
  for (; *e && n < (int)sizeof all - 8; e++) {
    if (*e != 1) { all[n++] = *e; continue; }
    char name[8] = ""; const int who = *++e - 0x13;
    if (mem && who >= 0 && who < 7) CtNameText(mem + BR_CHAR_NAME + who * 6, name);
    n += copied(name, all + n, sizeof name);
  }
  all[n] = 0;
  cut(g_font, roomOf(g_font, l, i), l->points, all, out, cap);
  return 1;
}
int CtWordTyped(int list, int i, const uint8_t* mem, int typed, int all, char* out, int cap) {
  char mine[LINE];
  if (typed <= 0 || !CtWordEntry(list, i, mem, mine, sizeof mine)) return 0;
  const int n = CtWordLetters(mine);
  cut(g_font, typed >= all ? n : (int)((int64_t)n * typed / all), 0, mine, out, cap);
  return 1;
}

// ---- The menus ----
static void named(int list, char* word, int cap) {
  char mine[LINE];
  if (CtWordInPlaceOf(list, word, mine, sizeof mine)) cut(g_font, 1 << 20, 0, mine, word, cap);
}
static void line(int list, int i, const uint8_t* mem, const char* own, char* shown) {   // `own`: the whole of what is being typed
  CtWordTyped(list, i, mem, CtWordLetters(shown), CtWordLetters(own), shown, LINE);
}
static void itemLine(int id, char* shown) {
  char own[CT_MENU_DESC_CAP];
  if (shown[0] && CtMenuEquipDesc(id, own, sizeof own)) line(CT_LIST_ITEM_LINES, id, NULL, own, shown);
}
static void techLine(CtFrameTechMenu* t, const uint8_t* mem) {
  char own[CT_TECH_DESC_CAP];
  if (t->bar[0] && mem && CtMenuTechDesc(mem, t->barId, own, sizeof own)) line(CT_LIST_TECH_LINES, t->barId, mem, own, t->bar);
}
static void configBar(CtFrameConfigMenu* c) {              // the value stands after the whole name, on a tile (CtMenuConfigFill's rule)
  char own[24], whole[LINE];
  if (!c->bar) return;
  if (CtWordEntry(CT_LIST_CONFIG, c->barNameId, NULL, whole, sizeof whole)) c->barValueX = ((CONFIG_NAME_X + ctTextWidth(g_font, whole, (int)strlen(whole))) & ~7) + 16;
  CtMenuConfigBarStr(c->barNameId, own, sizeof own);
  line(CT_LIST_CONFIG, c->barNameId, NULL, own, c->barName);
  CtMenuConfigBarStr(c->barValueId, own, 12);
  if (!c->barValue[0] || !CtWordTyped(CT_LIST_CONFIG, c->barValueId, NULL, CtWordLetters(c->barValue), CtWordLetters(own), whole, sizeof whole)) return;
  cut(g_font, CONFIG_RIGHT - c->barValueX, 1, whole, c->barValue, sizeof c->barValue);
}
const CtFrameMenu* CtWordPackMenu(const CtFrameMenu* f) {
  static CtFrameMenu my;
  if (!packOn()) return f;
  my = *f;
  const uint8_t* const mem = f->host.mem;
  switch (f->kind) {
    case CT_MENU_PIC_ITEM:
      for (int k = 0; k < CT_ITEM_ROWS + 1; k++) { named(CT_LIST_ITEMS, my.item.row[k].name, CT_WORD_CELLS); named(CT_LIST_KINDS, my.item.row[k].category, CT_WORD_CELLS); }
      itemLine(my.item.descId, my.item.desc);
      break;
    case CT_MENU_PIC_EQUIP:
      for (int k = 0; k < 4; k++) named(CT_LIST_ITEMS, my.equip.detail.gear[k], CT_WORD_CELLS);
      for (int k = 0; k < CT_EQUIP_ROWS + 1; k++) named(CT_LIST_ITEMS, my.equip.row[k], CT_WORD_CELLS);
      itemLine(my.equip.descId, my.equip.desc);
      break;
    case CT_MENU_PIC_TECH:
      for (int k = 0; k < CT_TECH_ROWS + 1; k++) named(CT_LIST_TECHS, my.tech.row[k].name, CT_WORD_CELLS);
      techLine(&my.tech, mem);
      break;
    case CT_MENU_PIC_CONFIG: configBar(&my.config); break;
    case CT_MENU_PIC_SAVE: case CT_MENU_PIC_LOAD:
      for (int k = 0; k < 3; k++) named(CT_LIST_CHAPTERS, my.save.slot[k].title, LINE);
      named(CT_LIST_ERAS, my.save.sum.era, LINE);
      break;
    default: return f;
  }
  return &my;
}

// ---- The files written ----
static int tablesThere(void) {                             // (a build without the tables has them from the player's data, which a game loads at its start)
#ifdef CT_DATAFREE
  char err[300];
  if (CtMenuLoaderChapterText(0)) return 1;
  if (!CtDataPackLoad(ctArtDataFile(), err, sizeof err)) { fprintf(stderr, "text pack: %s\n", err); return 0; }
#endif
  return 1;
}
static int fileWrite(const char* folder, int file, const uint8_t* font, int* kept, int* absent) {
  char path[CT_ART_PATH + 64], own[1024]; int made = 0;
  snprintf(path, sizeof path, "%s/texts/%s.txt", folder, FILES[file]);
  FILE* f = ctArtPathIs(path, 0) ? NULL : ctArtNew(path); const int there = ctArtPathIs(path, 0) && !f;
  if (!f && !there) return -1;
  if (f) fprintf(f, "# The game's own, an entry after another: how much its place holds, its number, its words on one line.\n"
                    "# A line that begins with # is not read. What is wider than its place is cut.\n");
  for (int k = 0; k < CT_WORD_LISTS; k++) for (int i = 0; LIST[k].file == file && i < LIST[k].count; i++) {
    const int n = LIST[k].own(i, own, sizeof own);
    if (n < 0) ++*absent;
    if (n <= 0 || (k == CT_LIST_CONFIG && n == 1)) continue;   // (a number alone is no word)
    made++;
    if (!f) continue;
    fprintf(f, "\n# %d %s%s\n[%03d]\n", roomOf(font, &LIST[k], i), LIST[k].points ? "points" : "letters", LIST[k].where, LIST[k].first + i);
    ctTextOut(f, own, n);
    fputc('\n', f);
  }
  if (!f) { *kept += made; return 0; }
  const int bad = ferror(f);
  if (fclose(f) || bad) { ctArtGone(path); return -1; }
  return made;
}
int CtWordsExport(const char* folder, int* kept, int* absent) {   // (into the folder texts/, which is there; the player's data is in use)
  int made = 0; CtAssets a; uint32_t len = 0;
  *kept = *absent = 0;
  if (!tablesThere() || !CtAssetsOpen(&a, ctArtDataFile())) return -1;
  const uint8_t* const font = CtAssetGet(&a, CT_ASSET_FONT, 0, &len);
  for (int k = 0; font && made >= 0 && k < CT_WORD_FILES; k++) { const int n = fileWrite(folder, k, font, kept, absent); made = n < 0 ? -1 : made + n; }
  CtAssetsClose(&a);
  return font ? made : -1;
}

// ---- --pack-check ----
static void checkOne(const uint8_t* font, int file, int number, const char* e, int* changed) {
  char where[48], why[160], own[1024], other[1024];
  const List* const l = listOf(file, number); const int i = l ? number - l->first : 0, n = l ? l->own(i, own, sizeof own) : 0;
  snprintf(where, sizeof where, "%s.txt [%03d]", FILES[file], number);
  if (!n) { if (*e) ctTextRefused(where, 0, "the game has no such entry"); return; }
  if (!entry(l, i)) return;
  ++*changed;
  const int room = roomOf(font, l, i), w = l->points ? wide(font, e) : CtWordLetters(e);
  snprintf(why, sizeof why, l->points ? "%d points wide%s, and its place holds %d: the rest is cut" : "%d letters%s, and its place holds %d: the rest is cut",
           w, strchr(e, 1) ? " with the widest names" : "", room);
  if (w > room) ctTextRefused(where, 0, why);
  for (int k = 0; l->named && k < i; k++) {                // (the first one changed is shown for both)
    const char* const first = l->own(k, other, sizeof other) > 0 && !strcmp(own, other) ? entry(l, k) : NULL;
    if (!first) continue;
    snprintf(why, sizeof why, "the game spells it as [%03d], whose words are shown in place of these", l->first + k);
    if (!isSame(first, e)) ctTextRefused(where, 0, why);
    break;
  }
}
void CtWordPackCheck(const uint8_t* font, const char* folder) {
  CtAssets a; int words = 0, changed = 0;
  if (!tablesThere() || !CtMapArtData(&a)) return;
  for (int file = 0; file < CT_WORD_FILES; file++) for (int i = 0; i < 256; i++) {
    const char* const e = ctTextPackEntry(CT_WORDS_FIRST + file, i);
    if (e) { words++; checkOne(font, file, i, e, &changed); }
  }
  printf("text pack: %s: %d names and lines of the menus, the fights and the maps, %d of them not the game's\n", folder, words, changed);
  CtMapArtDataDone(&a);
}
