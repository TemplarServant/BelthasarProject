// textpack.c - a pack's dialogue (textpack.h): its files read, its page put in the box's place, the game's own written out.
#include "textpack.h"
#include "artfile.h"
#include "artmap.h"
#include "assets.h"
#include "bank7f_ram.h"
#include "field_op_len.h"
#include "field_ops.h"
#include "host_text.h"
#include "menu.h"
#include "romview.h"
#include "wordpack.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { LINES = 4, STRINGS = 256, TABLES = 128, LOCATIONS = 512, WIDTH = 256 - 2 * 8, BYTES = 1 << 20 };
#define PAGE '\f'
#define CHEST ((int)ROM_TREASURE_MSG_PTRS)                  // the table of the treasure boxes: an item, gold, empty

typedef struct Table { int id; char* text; const char* box[STRINGS]; } Table;   // box: its pages, the font's letters, NUL at the end
static struct { int turn, n, boxes, words, bad, serial; Table t[TABLES + CT_WORD_FILES]; char folder[CT_ART_PATH], first[200]; } s_txt = { -1 };
static int s_told;                                         // (--pack-check prints each; the game keeps the first)

void ctTextRefused(const char* file, int line, const char* why) {
  char at[24] = "";
  if (line) snprintf(at, sizeof at, " line %d", line);
  if (!s_txt.bad++) snprintf(s_txt.first, sizeof s_txt.first, "%s%s, %s", file, at, why);
  if (s_told) printf("text pack: %s%s: %s\n", file, at, why);
}

// ---- The letters ----
// The game's font has no accents: one is its own code before the letter it stands on (host_text.c draws it there).
static int letter(const char** at, char* out) {            // one character of UTF-8 as the font's codes; 0 = the font has none, -1 = it is not UTF-8
  static const char* const BASE = "AAAAAA?CEEEEIIII?NOOOOO?OUUUUY??aaaaaa?ceeeeiiii?nooooo?ouuuuy?y";
  static const char MARK[] = "gactdr?,gacdgacd?tgactd??gacda??gactdr?,gacdgacd?tgactd??gacda?d";
  static const struct { uint16_t code; char base, mark; } MORE[] = {
    { 0x106, 'C', 'a' }, { 0x107, 'c', 'a' }, { 0x10C, 'C', 'v' }, { 0x10D, 'c', 'v' }, { 0x10E, 'D', 'v' }, { 0x11A, 'E', 'v' }, { 0x11B, 'e', 'v' },
    { 0x143, 'N', 'a' }, { 0x144, 'n', 'a' }, { 0x147, 'N', 'v' }, { 0x148, 'n', 'v' }, { 0x158, 'R', 'v' }, { 0x159, 'r', 'v' },
    { 0x15A, 'S', 'a' }, { 0x15B, 's', 'a' }, { 0x15E, 'S', ',' }, { 0x15F, 's', ',' }, { 0x160, 'S', 'v' }, { 0x161, 's', 'v' },
    { 0x16E, 'U', 'r' }, { 0x16F, 'u', 'r' }, { 0x179, 'Z', 'a' }, { 0x17A, 'z', 'a' }, { 0x17D, 'Z', 'v' }, { 0x17E, 'z', 'v' } };
  static const struct { uint16_t code; const char* as; } LIKE[] = {
    { 0xA0, " " }, { 0xAB, "\xE1" }, { 0xBB, "\xE2" }, { 0xC6, "AE" }, { 0xE6, "ae" }, { 0xD8, "O" }, { 0xF8, "o" }, { 0xDF, "ss" }, { 0x152, "OE" }, { 0x153, "oe" },
    { 0x2013, "-" }, { 0x2014, "-" }, { 0x2018, "'" }, { 0x2019, "'" }, { 0x201C, "\xE1" }, { 0x201D, "\xE2" }, { 0x2026, "\xF1" },
    { 0x2665, "\xF0" }, { 0x266B, "\xEE" }, { 0x221E, "\xF2" } };
  const uint8_t* s = (const uint8_t*)*at; uint32_t c = *s++; int more = c < 0x80 ? 0 : c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : -1;
  if (more < 0) { *at = (const char*)s; return -1; }
  if (more) c &= 0x3F >> more;
  for (; more; more--) { if ((*s & 0xC0) != 0x80) { *at = (const char*)s; return -1; } c = c << 6 | (*s++ & 0x3F); }
  *at = (const char*)s;
  if (c < 0x80) { out[0] = (char)c; return c >= ' ' && (c == ' ' || ctTextHas((int)c)); }
  if (c == 0xA1 || c == 0xBF) { out[0] = (char)CT_MARK_TURNED; out[1] = c == 0xA1 ? '!' : '?'; return 2; }
  for (size_t i = 0; i < sizeof LIKE / sizeof *LIKE; i++) if (LIKE[i].code == c) { const int n = (int)strlen(LIKE[i].as); memcpy(out, LIKE[i].as, (size_t)n); return n; }
  char base = 0, mark = 0;
  if (c >= 0xC0 && c <= 0xFF) base = BASE[c - 0xC0], mark = MARK[c - 0xC0];
  for (size_t i = 0; i < sizeof MORE / sizeof *MORE; i++) if (MORE[i].code == c) base = MORE[i].base, mark = MORE[i].mark;
  const char* k = mark ? strchr(CT_MARKS, mark) : NULL;
  if (!base || base == '?' || !k) return 0;
  out[0] = (char)(CT_MARK_FIRST + (k - CT_MARKS)); out[1] = base;
  return 2;
}

// The words only the game knows, by the code its own text has for each (assets/text.py; CtResolveNames).
static const struct { const char* name; char code; uint8_t wide; } TAG[] = {
  { "crono", 0x13, 55 }, { "marle", 0x14, 55 }, { "lucca", 0x15, 55 }, { "robo", 0x16, 55 }, { "frog", 0x17, 55 }, { "ayla", 0x18, 55 }, { "magus", 0x19, 55 }, { "hero", 0x1A, 55 },
  { "first", 0x1B, 55 }, { "second", 0x1C, 55 }, { "third", 0x1D, 55 }, { "epoch", 0x20, 55 }, { "item", 0x1F, 110 }, { "number1", 0x0D, 24 }, { "number2", 0x0E, 40 }, { "number3", 0x0F, 64 },
  { "name", CT_TAG_NAME, 55 }, { "tech", CT_TAG_TECH, 110 }, { "enemy", CT_TAG_ENEMY, 110 } };   // (the fights' messages alone)
static int tag(const char** at, char* out, const char* known) {   // `known`: the codes this file may have, NULL = the dialogue's
  for (size_t i = 0; i < sizeof TAG / sizeof *TAG; i++) {
    const size_t n = strlen(TAG[i].name);
    if (known ? !strchr(known, TAG[i].code) : TAG[i].code == CT_TAG_NAME || TAG[i].code >= CT_TAG_TECH) continue;
    if (!strncmp(*at + 1, TAG[i].name, n) && (*at)[1 + n] == '}') { *at += n + 2; out[0] = 1; out[1] = TAG[i].code; return 2; }
  }
  return 0;
}

// ---- A file ----
static char* fileAll(const char* path, size_t* got) {
  FILE* f = ctArtOpen(path); char* s = NULL; long n = -1;
  if (f && !fseek(f, 0, SEEK_END)) n = ftell(f);
  if (n >= 0 && n < BYTES && (s = (char*)malloc((size_t)n + 1)) != NULL) { rewind(f); s[*got = fread(s, 1, (size_t)n, f)] = 0; }
  if (f) fclose(f);
  return s;
}
static int tableOf(const char* name) {                     // <table>.txt: six hexadecimal digits, or -1; -2 = those and another end
  int v = ctWordFileOf(name);
  if (v >= 0) return CT_WORDS_FIRST + v;                   // (a word file's: above any address)
  v = 0;
  for (int i = 0; i < 6; i++) {
    const char c = name[i]; const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    if (d < 0) return -1;
    v = v << 4 | d;
  }
  return name[6] == '.' && (name[7] | 32) == 't' && (name[8] | 32) == 'x' && (name[9] | 32) == 't' && !name[10] ? v : -2;
}
static void fileRead(void* to, const char* name) {
  char path[CT_ART_PATH + 64]; const int id = tableOf(name), words = id - CT_WORDS_FIRST;   // (words >= 0: a word file, a line an entry)
  const char* const known = words < 0 ? NULL : ctWordTags(words);
  (void)to;
  if (id == -2) { ctTextRefused(name, 0, "a table is six digits and .txt: this file is not read"); return; }
  if (id < 0) { if (s_told && name[0] != '.') printf("text pack: %s: not a table's name, so not read\n", name); return; }   // (a list, a note)
  for (int i = 0; words >= 0 && i < s_txt.n; i++) if (s_txt.t[i].id == id) { ctTextRefused(name, 0, "the file is there twice, this one is not read"); return; }
  if (words < 0 && s_txt.n >= TABLES) { ctTextRefused(name, 0, "the game has fewer tables of dialogue"); return; }
  snprintf(path, sizeof path, "%s/texts/%s", s_txt.folder, name);
  size_t n = 0;
  char* const in = fileAll(path, &n), * const text = in ? (char*)malloc(strlen(in) * 2 + 2) : NULL, * out = text;
  if (!text) { free(in); ctTextRefused(name, 0, "it cannot be read, or is larger than 1 MB"); return; }
  if (strlen(in) != n) {                                   // (UTF-16 has one in each of our letters)
    int line = 1; for (const char* q = in; *q; q++) line += *q == '\n';
    free(in); free(text); ctTextRefused(name, line, "a zero byte: the file is not UTF-8 text, and none of it is read"); return;
  }
  Table* const t = &s_txt.t[s_txt.n++];
  memset(t, 0, sizeof *t); t->id = id; t->text = text;
  const char* p = in; int open = 0, shut = 0, lines = 0, blank = 0, box = 0, foreign = 0;   // (shut: what follows a number refused is not told again)
  if (!strncmp(p, "\xEF\xBB\xBF", 3)) p += 3;
  for (int line = 1; *p; line++) {
    const char* const end = p + strcspn(p, "\r\n");
    if (*p == '#') p = end;
    else if (*p == '[') {
      char* stop; box = (int)strtol(p + 1, &stop, 10);
      if (open) *out++ = 0;
      open = 0; shut = 1; lines = blank = 0;
      if (stop == p + 1 || *stop != ']' || box < 0 || box >= STRINGS) ctTextRefused(name, line, words < 0 ? "a box is a number from 0 to 255 in brackets" : "an entry is a number from 0 to 255 in brackets");
      else if (t->box[box]) ctTextRefused(name, line, words < 0 ? "the box is in the file already" : "the entry is in the file already");
      else {
        t->box[box] = out; open = 1; shut = 0; if (words < 0) s_txt.boxes++; else s_txt.words++;
        if (stop + 1 + strspn(stop + 1, " \t") < end) ctTextRefused(name, line, "words beside the number are not read: they stand on the line below it");
      }
      p = end;
    } else if (words < 0 && !strncmp(p, "---", 3) && p + 3 + strspn(p + 3, " \t") == end) { if (open) *out++ = PAGE; lines = blank = 0; p = end; }
    else if (p == end) blank++;                            // (between lines it is a line of its own; before the next box it is nothing)
    else {
      if (!open) { if (!shut && *p != ' ') ctTextRefused(name, line, words < 0 ? "words before any box" : "words before any entry"); p = end; }
      if (words >= 0) { blank = 0; if (open && lines++) { ctTextRefused(name, line, "an entry has one line: this one is not shown"); p = end; } }
      for (; open && blank; blank--) if (lines++ && lines <= LINES) *out++ = '\n';
      if (words >= 0) {}
      else if (open && lines++ >= LINES) { ctTextRefused(name, line, "a page has four lines: this one is not shown"); p = end; }
      else if (open && lines > 1) *out++ = '\n';
      while (p < end) {
        char c[4]; int n = *p == '{' ? tag(&p, c, known) : 0;
        if (!n && *p == '{') {                                // (all of it is left out)
          const char* const shuts = p + strcspn(p, "}");
          ctTextRefused(name, line, words < 0 ? "no such word in braces" : "this file has no such word in braces"); p = shuts < end ? shuts + 1 : p + 1; continue;
        }
        if (!n && (n = letter(&p, c)) < 0) { if (!foreign++) ctTextRefused(name, line, "the file is not UTF-8 text: save it as UTF-8, or its accents are left out"); continue; }
        if (!n) { ctTextRefused(name, line, "the game's font has no such letter"); continue; }
        if (words >= 0 && !(n = ctWordLetter(words, box, c, n))) { ctTextRefused(name, line, "the menus' font has no such letter"); continue; }
        memcpy(out, c, (size_t)n); out += n;
      }
    }
    if (*p == '\r') p++;
    if (*p == '\n') p++;
  }
  *out = 0;
  free(in);
}
static void packLook(const char* folder) {
  char path[CT_ART_PATH + 8];
  for (int i = 0; i < s_txt.n; i++) free(s_txt.t[i].text);
  s_txt.n = s_txt.boxes = s_txt.words = s_txt.bad = 0; s_txt.first[0] = 0; s_txt.serial++;
  snprintf(s_txt.folder, sizeof s_txt.folder, "%s", folder);
  snprintf(path, sizeof path, "%s/texts", folder);
  if (folder[0] && ctArtPathIs(path, 1)) ctArtFolderEach(path, fileRead, NULL);
}

// ---- The box ----
// The page that holds `pos` in the game's text: four lines fill a window, and the next begins an empty one (C0/21CB), as a page's
// code does. Returns its number and where it starts and ends.
static int pageAt(const char* s, int len, int pos, int* start, int* end) {
  int page = 0, lines = 1, i;
  *start = 0;
  for (i = 0; i < len; i++) {
    const int turn = TB_PGBRK(s[i]) || (s[i] == '\n' && ++lines > LINES);
    if (!turn) continue;
    if (i >= pos) break;
    *start = i + 1; page++; lines = 1;
  }
  *end = i;
  return page;
}
static int typed(const char* s, int from, int to) {        // characters, as the typewriter counts them
  int n = 0;
  for (int i = from; i < to; i++) n += s[i] != '\n' && s[i] != TB_IND && !ctTextIsMark((unsigned char)s[i]);
  return n;
}
static const char* boxOf(int table, int index) {
  if (index < 0 || index >= STRINGS) return NULL;
  for (int i = 0; i < s_txt.n; i++) if (s_txt.t[i].id == table) return s_txt.t[i].box[index];
  return NULL;
}
static const char* pageOf(const char* box, int page, int* len) {
  for (; page > 0; page--) { if (!(box = strchr(box, PAGE))) return NULL; box++; }
  *len = (int)strcspn(box, "\f");
  return box;
}
static void packSync(void) {                               // the pack that is on, read once
  char want[CT_ART_PATH]; const int turn = ctPackPicked(want);
  if (turn != s_txt.turn) { packLook(want); s_txt.turn = turn; }
}
int ctTextTagWide(int code) {
  for (size_t i = 0; i < sizeof TAG / sizeof *TAG; i++) if (TAG[i].code == code) return TAG[i].wide;
  return 0;
}
const char* ctTextPackEntry(int table, int index) { return s_txt.n ? boxOf(table, index) : NULL; }
int ctTextPackWords(int* serial) { packSync(); *serial = s_txt.serial; return s_txt.words; }
// A page's lines: the letters each types, and the spaces before it that take no time (the game's indent: three, by a code).
typedef struct Lines { int typed[LINES], still[LINES]; } Lines;
static void linesOf(const char* s, int from, int to, Lines* l) {
  memset(l, 0, sizeof *l);
  for (int k = 0, at = from; k < LINES && at <= to; k++) {
    int e = at;
    while (e < to && s[e] != '\n') e++;
    l->typed[k] = typed(s, at, e);
    while (at + l->still[k] < e && s[at + l->still[k]] == TB_IND) l->still[k]++;
    at = e + 1;
  }
}
// The pack's name of an item in a page: of the pack's box, where {item} is; of the game's, where its own name stands -- a dialogue
// has it in the game's codes, which no other word there is in (CtResolveNames), a chest in letters. NULL = it stands nowhere.
static const char* pageNamed(const char* s, int* len, const char* own, int n, const char* name) {
  static char page[2048]; const int add = (int)strlen(name); int o = 0, hits = 0;
  for (int i = 0; i < *len;) {
    if (o + add >= (int)sizeof page) return NULL;
    if (n && i + n <= *len && !memcmp(s + i, own, (size_t)n)) { memcpy(page + o, name, (size_t)add); o += add; i += n; hits++; }
    else page[o++] = s[i++];
  }
  page[o] = 0; *len = o;
  return hits ? page : NULL;
}
static int itemInText(int chest, int item, char* out, int cap) {
  int n = 0;
  if (chest) return CtMenuItemName(NULL, 0, item, out, cap);
  for (; n < 10 && n < cap; n++) {
    const int c = CtRomByte(NULL, 0, ROM_ITEM_NAMES + 1 + item * 11L + n);
    if (c == 0xEF) break;
    out[n] = (char)(c == 0xFF ? ' ' : c);
  }
  return n;
}
int CtTextPackBox(CtFrameTextBox* b, int table, int index, CtScene* sc) {
  static char shown[2048];
  static struct { int table, index, item; } s_at = { -1 };   // (the item the box was opened with, a pack on or not)
  packSync();
  if (!b->str) return 0;
  int last = -1, at = 0, from, to, seen = 0, len, gone = 0;
  for (int k = 0; k < LINES; k++) if (b->linePos[k] > last) { last = b->linePos[k]; at = k; }
  if (sc && (last < 0 || table != s_at.table || index != s_at.index)) { s_at.table = table; s_at.index = index; s_at.item = CtSceneMemGlb(sc)[B7_TEXT_ARGS]; }
  if (!s_txt.n || last < 0) return 0;                      // (no pack; no line typed yet)
  const char* box = boxOf(table, index);
  const int turn = pageAt(b->str, b->len, last, &from, &to);
  const char* page = box ? pageOf(box, turn, &len) : NULL; // (NULL: the pack has no such box, or a shorter one, and the game's own page is shown)
  char name[24], its[24];
  const int renamed = sc && CtWordEntry(CT_LIST_ITEMS, s_at.item, NULL, name, sizeof name);
  if (page && renamed) { const char* const p = pageNamed(page, &len, "\x01\x1F", 2, name); if (p) page = p; }
  if (!page && renamed && (table != CHEST || !index)) {
    len = to - from;
    page = pageNamed(b->str + from, &len, its, itemInText(table == CHEST, s_at.item, its, sizeof its), name);
  }
  if (!page) return 0;
  for (int k = 0; k < LINES; k++) if (b->linePos[k] >= from && b->linePos[k] <= to) seen += b->lineN[k];
  Lines own; linesOf(b->str, from, to, &own);
  for (int k = 0; k < at; k++) if (b->linePos[k] < 0 && own.typed[k]) gone = k + 1;   // (the page is turned: the window blanks from the first line down)
  if (gone) seen = typed(b->str, from, to);
  const int all = typed(b->str, from, to);
  len = CtResolveNames(page, len, shown, sizeof shown, sc);
  for (int k = 0, i = 0; k < LINES && i < len; k++) {      // (an indent the game does not type is not typed here)
    for (int n = 0; n < own.still[k] && i < len && shown[i] == ' '; n++) shown[i++] = TB_IND;
    while (i < len && shown[i++] != '\n') {}
  }
  const int mine = typed(shown, 0, len);
  int left = seen >= all ? mine : (int)((int64_t)seen * mine / all), pos = 0;
  b->str = shown; b->len = len;
  for (int k = 0; k < LINES; k++) {
    int e = pos;
    while (e < len && shown[e] != '\n') e++;
    const int n = pos <= len ? typed(shown, pos, e) : 0;
    b->linePos[k] = n ? pos : -1; b->lineN[k] = n < left ? n : left;
    left -= b->lineN[k]; pos = e + 1;
    if (k < gone) b->lineN[k] = 0;
  }
  return 1;
}
void CtTextPackStatus(char* out, size_t n) {
  char boxes[40] = "", words[80] = "", bad[260] = "";
  packSync();
  if (s_txt.boxes) snprintf(boxes, sizeof boxes, "%d boxes of dialogue. ", s_txt.boxes);
  if (s_txt.words) snprintf(words, sizeof words, "%d names and lines of the menus, the fights and the maps. ", s_txt.words);
  if (s_txt.bad) snprintf(bad, sizeof bad, "%d remarks on the texts, the first: %s.", s_txt.bad, s_txt.first);
  snprintf(out, n, "%s%s%s", boxes, words, bad);
}

// ---- The game's own ----
static int gameBox(const CtAssets* a, int table, int index, char* out, int cap) {   // in the field's letters, its pauses out
  static char raw[4096]; int len, at[TB_MAXPAUSE], arg[TB_MAXPAUSE], n, end;
  if (table == CHEST) return index < 3 ? CtWordFromTable(table, ROM_BANK_DE, index, out, cap) : -1;   // (in no script's table)
  const char* s = CtAssetString(a, CT_ASSET_DIALOGUE, (uint32_t)table, index, &len);
  if (!s) return -1;
  len = tbConvert(s, len, raw, sizeof raw);
  len = tbStripPauses(raw, len, at, arg, &n, &end);
  if (len >= cap) len = cap - 1;
  memcpy(out, raw, (size_t)len); out[len] = 0;
  return len;
}
// The boxes the scripts ask for, walked as they stand: the last table named is the one in force.
typedef struct Used { int id; uint8_t in[STRINGS][LOCATIONS / 8]; } Used;
static Used* usedTable(Used* u, int* n, int id) {
  for (int i = 0; i < *n; i++) if (u[i].id == id) return &u[i];
  if (*n == TABLES) return NULL;
  u[*n].id = id;
  return &u[(*n)++];
}
static int tableNamed(const uint8_t* op) { return (op[1] | op[2] << 8 | op[3] << 16) - 0xC00000; }
static int usedAll(const CtAssets* a, Used* u) {
  int n = 0;
  for (int i = 0; i < 3; i++) usedTable(u, &n, CHEST)->in[i][0] = 1;   // (the engine's own, in any place: tableWrite)
  for (int loc = 0; loc < LOCATIONS; loc++) {
    uint32_t len = 0; const uint8_t* h = CtAssetGet(a, CT_ASSET_SCENE_HEADER, (uint32_t)loc, &len);
    const uint8_t* s = h ? CtAssetGet(a, CT_ASSET_SCRIPT, (uint32_t)(h[8] | h[9] << 8), &len) : NULL;
    if (!s || len < 2) continue;
    const uint8_t* const b = s + 1; const int end = (int)len - 1, top = s[0] * 0x20; int table = -1;
    for (int o = top; table < 0 && o + 7 < end; o += opLen(b, o)) if (b[o] == FOP_SET_STRING_TABLE) table = tableNamed(b + o);
    for (int o = top; table >= 0 && o + 1 < end; o += opLen(b, o)) {      // (a box before the table is named: the script's first one)
      const int op = b[o];
      if (op == FOP_SET_STRING_TABLE) table = tableNamed(b + o);
      if (op != FOP_TEXTBOX_AUTO && (op < FOP_CHOICE_AUTO || op > FOP_CHOICE_BOTTOM)) continue;
      Used* const t = usedTable(u, &n, table);
      if (t) t->in[b[o + 1]][loc >> 3] |= (uint8_t)(1 << (loc & 7));
    }
  }
  return n;
}
void ctTextOut(FILE* f, const char* s, int len) {
  int lines = 1;
  for (int i = 0; i < len; i++) {
    const uint8_t c = (uint8_t)s[i]; const char* as = NULL;
    if (TB_PGBRK(c) || (c == '\n' && ++lines > LINES)) { fputs("\n---\n", f); lines = 1; continue; }
    if (c == 1 && i + 1 < len) {
      i++;
      for (size_t k = 0; k < sizeof TAG / sizeof *TAG; k++) if (TAG[k].code == s[i]) fprintf(f, "{%s}", TAG[k].name);
      continue;
    }
    switch (c) { case 0xF1: as = "\xE2\x80\xA6"; break; case 0xE2: as = "\xE2\x80\x9D"; break; case 0xE1: as = "\xE2\x80\x9C"; break;
      case 0xF0: as = "\xE2\x99\xA5"; break; case 0xEE: as = "\xE2\x99\xAB"; break; case 0xF2: as = "\xE2\x88\x9E"; break; case '"': as = "\xE2\x80\x9C"; break; case 0x02: as = " "; break; }
    if (as) fputs(as, f); else if (c == '\n' || (c >= ' ' && c < 0x80)) fputc(c, f);
  }
}
static int tableWrite(const char* folder, const CtAssets* a, const Used* u, int* kept) {
  char path[CT_ART_PATH + 64], s[4096]; int made = 0;
  for (int i = 0; i < STRINGS; i++) for (int k = 0; k < LOCATIONS / 8; k++) if (u->in[i][k]) { made++; break; }
  snprintf(path, sizeof path, "%s/texts/%06X.txt", folder, (unsigned)u->id);
  if (ctArtPathIs(path, 0)) { *kept += made; return 0; }
  FILE* f = ctArtNew(path);
  if (!f) return -1;
  fprintf(f, "# The game's dialogue, a box after another: its number, the places that show it, its words.\n"
             "# --- is the next page; a page has four lines at most. A line that begins with # is not read.\n");
  for (int i = 0; i < STRINGS; i++) {
    int n = 0, len;
    for (int loc = 0; loc < LOCATIONS; loc++) if (u->in[i][loc >> 3] >> (loc & 7) & 1) {
      const char* name = CtMapArtPlace(a, loc);
      if (u->id == CHEST) { n = fputs("\n# a treasure box", f) >= 0; break; }
      fprintf(f, "%s%03d%s%s", n++ ? ", " : "\n# ", loc, name[0] ? " " : "", name);
    }
    if (!n) continue;
    fprintf(f, "\n[%03d]\n", i);
    if ((len = gameBox(a, u->id, i, s, sizeof s)) > 0) ctTextOut(f, s, len);
    fputc('\n', f);
  }
  const int bad = ferror(f);
  if (fclose(f) || bad) { ctArtGone(path); return -1; }
  return made;
}
int CtTextsExport(const char* folder, CtTextsMade* m) {
  char path[CT_ART_PATH + 16]; CtAssets a; int made = -1;
  memset(m, 0, sizeof *m);
  snprintf(path, sizeof path, "%s/texts", folder);
  if (!ctArtFolderMake(path)) { fprintf(stderr, "text pack: cannot write %s\n", path); return -1; }
  if (!CtMapArtData(&a)) return -1;
  Used* u = (Used*)calloc(TABLES, sizeof *u);
  if (u) {
    const int n = usedAll(&a, u);
    made = 0;
    for (int i = 0; made >= 0 && i < n; i++) { const int k = tableWrite(folder, &a, &u[i], &m->boxesKept); made = k < 0 ? -1 : made + k; }
  }
  free(u);
  m->boxes = made;
  if (made >= 0) m->words = CtWordsExport(folder, &m->wordsKept, &m->wordsAbsent);
  CtMapArtDataDone(&a);
  return made < 0 || m->words < 0 ? -1 : 0;
}

// ---- --pack-check ----
int CtTextPackCheck(const char* folder) {
  char path[CT_ART_PATH + 8], own[4096]; CtAssets a; uint32_t len = 0;
  snprintf(path, sizeof path, "%s/texts", folder);
  if (!ctArtPathIs(path, 1)) return 0;
  s_told = 1; packLook(folder);
  const int data = CtMapArtData(&a);
  const uint8_t* font = data ? CtAssetGet(&a, CT_ASSET_FONT, 0, &len) : NULL;
  for (int i = 0; font && i < s_txt.n; i++)
    for (int k = 0; k < STRINGS; k++) {
      const Table* const t = &s_txt.t[i]; const char* box = t->box[k], * page; int n, from = 0, to, pages = 1;
      char where[32];
      if (!box || t->id >= CT_WORDS_FIRST) continue;
      snprintf(where, sizeof where, "%06X.txt box %03d", (unsigned)t->id, k);
      if ((n = gameBox(&a, t->id, k, own, sizeof own)) < 0) { s_txt.bad++; printf("text pack: %s: the game has no such box\n", where); continue; }
      pages = pageAt(own, n, n, &from, &to) + 1;
      if (pageOf(box, pages, &n)) { s_txt.bad++; printf("text pack: %s: the game shows %d page%s of it, the file has more\n", where, pages, pages > 1 ? "s" : ""); }
      if (!pageOf(box, pages - 1, &n)) { s_txt.bad++; printf("text pack: %s: the game shows %d pages of it, the file has fewer: the last stay the game's\n", where, pages); }
      for (int p = 0; (page = pageOf(box, p, &n)) != NULL; p++) {
        for (int at = 0, e; at < n; at = e + 1) {
          int w = 0, names = 0;
          for (e = at; e < n && page[e] != '\n'; e++) {
            if (page[e] != 1) { w += ctTextWidth(font, page + e, 1); continue; }
            e++; names = 1;
            for (size_t t2 = 0; t2 < sizeof TAG / sizeof *TAG; t2++) if (TAG[t2].code == page[e]) w += TAG[t2].wide;
          }
          if (w > WIDTH) { s_txt.bad++; printf("text pack: %s page %d: a line %s %d points wide, and the window holds %d\n", where, p + 1, names ? "with the widest names is" : "is", w, WIDTH); }
        }
      }
    }
  if (font && s_txt.words) CtWordPackCheck(font, folder);
  if (data) CtMapArtDataDone(&a);
  printf("text pack: %s: %d boxes, %d remarks\n", folder, s_txt.boxes, s_txt.bad);
  s_told = 0; s_txt.turn = -1;
  return s_txt.bad;
}
