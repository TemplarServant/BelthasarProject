// artpack.c - art packs: a folder of pictures shown in place of the game's own. See artpack.h.
#include "rom_tables.h"
#include "artpack.h"
#include "artfile.h"
#include "artmap.h"
#include "assets.h"
#include "png.h"
#include "settings.h"
#include "sheet.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

enum { ART_SHEETS = 1024, ART_PATH = 1024, ART_FILE = ART_PATH + 64,   // (ART_FILE: a file of the folder)
       ART_BYTES = 256 << 20 };                            // the pictures kept at most
typedef struct { int known, has; CtArt* frame[256]; uint8_t asked[256]; } ArtSheet;

static struct {
  char folder[ART_PATH]; int scale, again; const char* why;   // `why`: the folder is no pack; `again`: picked anew
  ArtSheet* sheet[ART_SHEETS];
  int good, own, refused; char first[160];                 // the pictures read, those with colours of their own, those refused and the first of them
  size_t bytes;
} s_pack;

// ---- Files and folders ----
// A pack may come from anywhere: only regular files are opened, and as much of them is read as they can need. The names are
// UTF-8; Windows takes them as UTF-16 (a command line's may be in the system's code page).
typedef void (*FolderEach)(void* to, const char* name);
#ifdef _WIN32
static const wchar_t* wide(const char* path, wchar_t* w) {
  if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, w, ART_FILE) && !MultiByteToWideChar(CP_ACP, 0, path, -1, w, ART_FILE)) w[0] = 0;
  return w;
}
static int pathIs(const char* path, int folder) {
  wchar_t w[ART_FILE]; const DWORD a = GetFileAttributesW(wide(path, w));
  return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY) == !folder;
}
static FILE* fileOpen(const char* path) { wchar_t w[ART_FILE]; return pathIs(path, 0) ? _wfopen(wide(path, w), L"rb") : NULL; }
static FILE* fileNew(const char* path) {                   // a file that is not there yet: whatever has its name stays
  wchar_t w[ART_FILE];
  return GetFileAttributesW(wide(path, w)) != INVALID_FILE_ATTRIBUTES ? NULL : _wfopen(w, L"wb");
}
static void fileGone(const char* path) { wchar_t w[ART_FILE]; _wremove(wide(path, w)); }
static void folderMakeOne(const char* path) { wchar_t w[ART_FILE]; _wmkdir(wide(path, w)); }
static void folderEach(const char* path, FolderEach each, void* to) {
  char all[ART_FILE], name[ART_PATH]; wchar_t w[ART_FILE]; WIN32_FIND_DATAW fd;
  snprintf(all, sizeof all, "%s/*", path);
  const HANDLE h = FindFirstFileW(wide(all, w), &fd);
  for (int more = h != INVALID_HANDLE_VALUE; more; more = FindNextFileW(h, &fd))
    if (WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, name, sizeof name, NULL, NULL)) each(to, name);
  if (h != INVALID_HANDLE_VALUE) FindClose(h);
}
#else
static int pathIs(const char* path, int folder) {
  struct stat st;
  return !stat(path, &st) && (folder ? S_ISDIR(st.st_mode) : S_ISREG(st.st_mode));
}
static FILE* fileOpen(const char* path) { return pathIs(path, 0) ? fopen(path, "rb") : NULL; }
static FILE* fileNew(const char* path) { return fopen(path, "wbx"); }   // a file that is not there yet: whatever has its name stays
static void fileGone(const char* path) { remove(path); }
static void folderMakeOne(const char* path) { mkdir(path, 0777); }
static void folderEach(const char* path, FolderEach each, void* to) {
  DIR* d = opendir(path);
  for (const struct dirent* e; d && (e = readdir(d));) each(to, e->d_name);
  if (d) closedir(d);
}
#endif
static int folderMake(const char* path) {                  // ...with the ones above it
  char p[ART_FILE];
  snprintf(p, sizeof p, "%s", path);
  for (char* c = p; *c; c++) {
    if ((*c != '/' && *c != '\\') || c == p) continue;
    const char was = *c;
    *c = 0;
    if (!pathIs(p, 1)) folderMakeOne(p);
    *c = was;
  }
  if (!pathIs(path, 1)) folderMakeOne(path);
  return pathIs(path, 1);
}

// ---- A pack ----
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int scaleOf(const char* line) {                     // a line `scale = <n>`: n; any other 0
  static const char KEY[] = "scale";
  while (*line == ' ' || *line == '\t') line++;
  for (const char* k = KEY; *k; k++, line++) if (lower(*line) != *k) return 0;
  while (*line == ' ' || *line == '\t') line++;
  const int v = *line == '=' ? atoi(line + 1) : 0;
  return v >= 1 && v <= 4 ? v : 0;
}
static int folderHas(const char* folder, const char* part) { char p[ART_FILE]; snprintf(p, sizeof p, "%s/%s", folder, part); return pathIs(p, 1); }
// The pack's scale from its pack.ini, or 0 and why the folder is none. A pack with no pictures needs no scale, nor the file:
// 0, and `why` NULL.
static int folderPackScale(const char* folder, const char** why) {
  char path[ART_FILE], ini[4096]; int scale = 0;
  *why = "it is not a folder";
  if (!pathIs(folder, 1)) return 0;
  snprintf(path, sizeof path, "%s/pack.ini", folder);
  FILE* f = fileOpen(path);
  const int soundOnly = folderHas(folder, "music") && !folderHas(folder, "field") && !folderHas(folder, "map");
  *why = soundOnly ? NULL : "it has no pack.ini";
  if (!f) return 0;
  ini[fread(ini, 1, sizeof ini - 1, f)] = 0;
  fclose(f);
  for (char* l = !strncmp(ini, "\xEF\xBB\xBF", 3) ? ini + 3 : ini; l; l = strpbrk(l, "\r\n"), l = l ? l + 1 : NULL)
    if (scaleOf(l)) scale = scaleOf(l);
  *why = scale || soundOnly ? NULL : "its pack.ini has no line scale=1, 2, 3 or 4";
  return scale;
}
// A name the options can keep (settings.c trims a line's ends) and the list can show (ImGui hides what follows ##).
static int nameFits(const char* name) {
  const size_t n = strlen(name);
  if (n >= CT_ART_NAME || strstr(name, "##") || name[0] == ' ' || name[n - 1] == ' ') return 0;
  for (; *name; name++) if ((unsigned char)*name < ' ' || *name == 0x7F) return 0;
  return 1;
}
static struct { char (*names)[CT_ART_NAME]; int n, max, out, folder; char note[256]; } s_list;   // `folder`: the note is of one
static void listAdd(void* to, const char* name) {
  char path[ART_PATH]; const char* why = "its name does not fit the options (63 bytes at most, no ##, no space at an end)";
  (void)to;
  if (name[0] == '.') return;
  if (nameFits(name)) { snprintf(path, sizeof path, "packs/%s", name); folderPackScale(path, &why); }
  if (!why && s_list.n == s_list.max) why = "the list is full";
  if (!why) { snprintf(s_list.names[s_list.n++], CT_ART_NAME, "%s", name); return; }
  snprintf(path, sizeof path, "packs/%.255s", name);
  const int folder = pathIs(path, 1);                      // (a folder says more than the archive it came in)
  if (!s_list.out++ || (folder && !s_list.folder)) {
    s_list.folder = folder; snprintf(s_list.note, sizeof s_list.note, "packs/%.80s is not listed: %s.", name, why);
  }
}
static int nameCmp(const void* a, const void* b) { return strcmp((const char*)a, (const char*)b); }
int CtArtPackList(char names[][CT_ART_NAME], int max, char* note, size_t noteN) {
  memset(&s_list, 0, sizeof s_list); s_list.names = names; s_list.max = max;
  folderEach("packs", listAdd, NULL);
  qsort(names, (size_t)s_list.n, CT_ART_NAME, nameCmp);
  if (s_list.out > 1) snprintf(note, noteN, "%s And %d more.", s_list.note, s_list.out - 1);
  else snprintf(note, noteN, "%s", s_list.note);
  return s_list.n;
}

// ---- The pictures ----
static void artFree(CtArt* a) { if (a) { free(a->px); free(a->rgba); } free(a); }
static void sheetDrop(int s) {
  for (int f = 0; s_pack.sheet[s] && f < 256; f++) artFree(s_pack.sheet[s]->frame[f]);
  free(s_pack.sheet[s]); s_pack.sheet[s] = NULL;
}
static void packDrop(void) {
  for (int s = 0; s < ART_SHEETS; s++) sheetDrop(s);
  memset(&s_pack, 0, sizeof s_pack);
}
static void packOpen(const char* folder) {
  packDrop();
  snprintf(s_pack.folder, sizeof s_pack.folder, "%s", folder);
  if (folder[0] && !(s_pack.scale = folderPackScale(folder, &s_pack.why)) && s_pack.why) fprintf(stderr, "art pack: %s: %s\n", folder, s_pack.why);
}
static void packWanted(char want[ART_PATH]) {              // the folder of the pack to show; "" = none
  static const char* env; static int asked;
  if (!asked) { asked = 1; env = getenv("CT_ART_PACK"); }
  const char* name = CtSettingsGet()->artPack;
  if (env) snprintf(want, ART_PATH, "%s", env);
  else if (name[0]) snprintf(want, ART_PATH, "packs/%s", name);
  else want[0] = 0;
}
int CtArtPackSync(void) {
  static int turn; char want[ART_PATH];
  packWanted(want);
  if (s_pack.again || strcmp(want, s_pack.folder)) { packOpen(want); turn++; }
  return turn;
}
static int s_picked;
void CtArtPackAgain(void) { s_pack.again = 1; s_picked++; }
int ctPackPicked(char folder[CT_ART_PATH]) {
  static char was[ART_PATH]; static int turn, picked; char want[ART_PATH];
  packWanted(want);
  if (strcmp(want, was) || picked != s_picked) { snprintf(was, sizeof was, "%s", want); picked = s_picked; turn++; }
  snprintf(folder, CT_ART_PATH, "%s", want);
  return turn;
}
void CtArtPackTrim(void) { if (s_pack.bytes > ART_BYTES) s_pack.again = 1; }   // (full: read again as they are met)
int CtArtPackScale(void) { return s_pack.scale; }
static ArtSheet* packSheet(int sheet) {
  if (!s_pack.scale || sheet < 0 || sheet >= ART_SHEETS) return NULL;
  ArtSheet* s = s_pack.sheet[sheet];
  if (!s && !(s = s_pack.sheet[sheet] = (ArtSheet*)calloc(1, sizeof *s))) return NULL;
  if (!s->known) {
    char path[ART_FILE];
    snprintf(path, sizeof path, "%s/field/%03d", s_pack.folder, sheet);
    s->known = 1; s->has = pathIs(path, 1);
  }
  return s->has ? s : NULL;
}
int CtArtPackHas(int sheet) { return packSheet(sheet) != NULL; }

// The frame as the game draws it, on its box: colour indexes. `cell` holds a box of any size.
enum { BOX_MAX = 272 };                                    // (at most 256 + 16 each way: the offsets are signed bytes)
static uint8_t s_box[BOX_MAX * BOX_MAX];
static void boxPixels(const uint8_t* blob, uint32_t len, int frame, int units, const uint8_t at[][2], int w) {
  uint8_t px[256];
  memset(s_box, 0, sizeof s_box);
  for (int u = units - 1; u >= 0; u--) {                   // (the first unit is in front)
    ctSheetUnitPixels(blob, len, frame, u, px);
    for (int i = 0; i < 256; i++) if (px[i]) s_box[(at[u][1] + (i >> 4)) * w + at[u][0] + (i & 15)] = px[i];
  }
}
// The pixels of the box a unit draws. The picture is flat, and a frame's units overlap, each with its own priority against the
// map: one draws the pixels its own art has, and the ones no unit has -- the picture's outline may be wider than the game's.
// `once`: the first of them alone, so that a part-transparent pixel is not laid twice.
static void artCells(CtArt* a, const uint8_t* blob, uint32_t len, int frame, int w, int once) {
  static uint8_t taken[BOX_MAX * BOX_MAX]; uint8_t px[256];
  memset(taken, 0, sizeof taken);
  for (int u = 0; u < a->units; u++) {
    ctSheetUnitPixels(blob, len, frame, u, px);
    for (int i = 0; i < 256; i++) {
      const int at = (a->at[u][1] + (i >> 4)) * w + a->at[u][0] + (i & 15);
      a->cell[u][i] = (px[i] || !s_box[at]) && !(once && taken[at]);
      taken[at] |= a->cell[u][i];
    }
  }
}
// The palette's colour a colour of the picture follows (artpack.h). `has`: the ones the game's art of the frame has; `here`:
// the one it has at that place, which also decides between two as near.
enum { SHEET_COLOURS = 12 };                               // (1-12; 13-15 are the weapon's)
static int artFollows(const CtArt* a, const uint8_t has[16], const uint8_t* c, int here) {
  int best = 1, bestD = 1 << 30;
  if (here > SHEET_COLOURS && !memcmp(c, a->pal + here * 3, 3)) return here;
  for (int i = 1; i <= SHEET_COLOURS; i++) {
    if (!has[i]) continue;
    int d = 0;
    for (int z = 0; z < 3; z++) d += (c[z] - a->pal[i * 3 + z]) * (c[z] - a->pal[i * 3 + z]);
    if (d < bestD || (d == bestD && i == here)) { best = i; bestD = d; }
  }
  return best;
}
static void artColours(CtArt* a, int w, int h, int scale) {   // (w x h: the box, in the game's pixels)
  uint8_t has[16] = { 0 };
  for (int i = 0; i < w * h; i++) has[s_box[i] & 15] = 1;
  uint8_t last[3] = { 0 }; int lastHere = -1, v = 0;
  for (int y = 0, i = 0; y < h * scale; y++)
    for (int x = 0; x < w * scale; x++, i++) {
      const uint8_t* c = a->rgba + i * 4; const int here = s_box[y / scale * w + x / scale];
      if (here != lastHere || memcmp(c, last, 3)) { v = artFollows(a, has, c, here); lastHere = here; memcpy(last, c, 3); }
      a->px[i] = c[3] ? (uint8_t)v : 0;
    }
}
// The picture kept the sheet's palette: its indexes are places in it. (The weapon's colours are for the artist to choose; where
// the sheet has no weapon the last three are nobody's, and a picture that uses them has colours of its own.)
static int artIsPlaces(const CtPng* p, const uint8_t* pal, int weapon, size_t n) {
  const int own = p->colours - 1 < SHEET_COLOURS ? p->colours - 1 : SHEET_COLOURS;
  if (!p->index || memcmp(p->plte + 3, pal + 3, (size_t)own * 3)) return 0;
  for (size_t i = 0; i < n; i++) {
    const int v = p->index[i];
    if (v > (weapon ? 15 : SHEET_COLOURS) || p->rgba[i * 4 + 3] != (v ? 255 : 0)) return 0;
  }
  return 1;
}
static CtArt* artRead(FILE* f, int scale, int frame, const uint8_t* blob, uint32_t len, char* why, size_t whyN) {
  int box[4], got[2]; CtPng png;
  CtArt* a = (CtArt*)calloc(1, sizeof *a);
  if (a) a->units = ctSheetFrameBox(blob, len, frame, box, a->at);
  if (!a || !a->units) { snprintf(why, whyN, "the sheet has no such frame"); artFree(a); return NULL; }
  const int w = box[2] * scale, h = box[3] * scale; const size_t n = (size_t)w * h;
  const char* bad = CtPngRead(f, w, h, &png, got);
  if (!bad && !(a->px = (uint8_t*)malloc(n))) { bad = "no memory"; CtPngFree(&png); }
  if (bad && got[0]) snprintf(why, whyN, "%dx%d, and the frame is %dx%d at %dx", got[0], got[1], w, h, scale);
  else if (bad) snprintf(why, whyN, "%s", bad);
  if (bad) { artFree(a); return NULL; }
  a->stride = w; memcpy(a->pal, blob + 4, sizeof a->pal);
  // (an indexed file that says nothing of transparency: its first colour is clear, as the sheet's is)
  for (size_t i = 0; png.index && !png.clears && i < n; i++) if (!png.index[i]) png.rgba[i * 4 + 3] = 0;
  boxPixels(blob, len, frame, a->units, a->at, box[2]);
  const int places = artIsPlaces(&png, a->pal, ctSheetWeapon(blob, len), n);
  artCells(a, blob, len, frame, box[2], !places);
  if (places) memcpy(a->px, png.index, n);
  else { a->rgba = png.rgba; png.rgba = NULL; artColours(a, box[2], box[3], scale); s_pack.own++; }
  s_pack.bytes += a->rgba ? n * 5 : n;
  CtPngFree(&png);
  return a;
}
const CtArt* CtArtFrame(int sheet, int frame, const uint8_t* blob, uint32_t len) {
  ArtSheet* s = packSheet(sheet);
  if (!s || frame < 0 || frame >= 256) return NULL;
  if (s->asked[frame]) return s->frame[frame];
  s->asked[frame] = 1;
  char path[ART_FILE], why[96];
  snprintf(path, sizeof path, "%s/field/%03d/%03d.png", s_pack.folder, sheet, frame);
  FILE* f = fileOpen(path);
  if (!f) return NULL;
  s->frame[frame] = artRead(f, s_pack.scale, frame, blob, len, why, sizeof why);
  fclose(f);
  if (s->frame[frame]) { s_pack.good++; return s->frame[frame]; }
  fprintf(stderr, "art pack: %s refused: %s\n", path, why);
  if (!s_pack.refused++) snprintf(s_pack.first, sizeof s_pack.first, "field/%03d/%03d.png: %s", sheet, frame, why);
  return NULL;
}
void CtArtPackStatus(char* out, size_t n) {
  char want[ART_PATH];
  packWanted(want);
  if (s_pack.again || strcmp(want, s_pack.folder)) snprintf(out, n, "Read when the game goes on.");   // (the pictures on the screen are the last pack's)
  else if (s_pack.why) snprintf(out, n, "Not a pack: %s.", s_pack.why);
  else if (s_pack.refused) snprintf(out, n, "%d pictures in use, %d refused. The first: %s", s_pack.good, s_pack.refused, s_pack.first);
  else if (s_pack.scale) snprintf(out, n, "%dx art, %d pictures in use so far, %d in colours of their own.", s_pack.scale, s_pack.good, s_pack.own);
  else snprintf(out, n, "%s", "");
}

// ---- The frames a figure has ----
// The data file packs more of a sheet than the figure has: the frames past its assembly table are the next figure's layouts
// with this one's tiles. The game reads its own tables, so they are harmless there; an artist is not given them. A sheet has
//   - the rows of its assembly table: up to the next sheet's, in a bank's last one to the first row of zeros (the fill);
//   - and the ones past it that its animations name: the cartridge has no bound, and draws what it finds there. Its set's are
//     read, and 1 (walk) and 6 (run) even where the set has none: a move op puts the object in them (C0/5614).
// A step of $FF ends a sequence (C0/CB3A). disasm/notes/sprite_sheet_frames.md.
enum { REC_NPC = ROM_PC_SPRITE_RECS, REC_ENEMY = ROM_FIELD_RECS, PTR_ASSEMBLY = ROM_GFX_ASM_TBL, PTR_ANIM = ROM_POSE_A_TBL, PTR_STEP = ROM_POSE_B_TBL,
       BANK_E4 = ROM_BANK_E4, STEPS_MAX = 32, ANIM_WALK = 1 * 4, ANIM_RUN = 6 * 4 };
typedef struct { const uint8_t* at; uint32_t start, len; } RomTab;      // (`start`: its place in the ROM's file)
static RomTab romTab(const CtAssets* a, uint32_t start) { RomTab t = { NULL, start, 0 }; t.at = CtAssetGet(a, CT_ASSET_TABLE, start, &t.len); return t; }
static uint32_t word(const uint8_t* p) { return p[0] | (uint32_t)p[1] << 8; }
static int tabByte(const RomTab* t, uint32_t off) { return t->at && off >= t->start && off - t->start < t->len ? t->at[off - t->start] : -1; }
static uint32_t tabEnd(const RomTab* ptrs, uint32_t from, uint32_t end) {   // the first of the long pointers past `from`, before `end`
  for (uint32_t i = 0; i + 3 <= ptrs->len; i += 3) {
    const uint32_t p = word(ptrs->at + i) | (uint32_t)ptrs->at[i + 2] << 16;
    if (p > from && p < end) end = p;
  }
  return end;
}
static void framesNamed(const CtAssets* a, int set, int frames, uint8_t has[256]) {
  const RomTab ptr = romTab(a, PTR_ANIM), step = romTab(a, PTR_STEP);
  if (!ptr.at || !step.at || (uint32_t)set * 2 + 2 > ptr.len || (uint32_t)set * 2 + 2 > step.len) return;
  const uint32_t base = word(ptr.at + set * 2), time = word(step.at + set * 2);
  uint32_t next = 0x10000, first = 0x10000, firstTime = 0x10000;
  for (uint32_t i = 0; i + 2 <= ptr.len; i += 2) {
    const uint32_t p = word(ptr.at + i);
    if (p > base && p < next) next = p;
    if (p < first) first = p;
  }
  for (uint32_t i = 0; i + 2 <= step.len; i += 2) if (word(step.at + i) < firstTime) firstTime = word(step.at + i);
  const RomTab pose = romTab(a, BANK_E4 + first), delay = romTab(a, BANK_E4 + firstTime);
  const uint32_t facing = (next - base) / 4;               // (up, down, left, right, one after the other)
  for (uint32_t anim = 0; anim + 4 <= facing || anim <= ANIM_RUN; anim += 4) {
    if (anim + 4 > facing && anim != ANIM_WALK && anim != ANIM_RUN) continue;
    for (uint32_t f = 0; f < 4; f++)
      for (uint32_t s = 0; s < STEPS_MAX && tabByte(&delay, BANK_E4 + time + anim + s) > 0; s++) {   // (a step of no time ends it: C0/CA35)
        const int v = tabByte(&pose, BANK_E4 + base + f * facing + anim + s);
        if (v < 0 || v == 0xFF) break;
        if (v < frames) has[v] = 1;
      }
  }
}
static int framesHas(const CtAssets* a, int sheet, const uint8_t* blob, uint32_t len, uint8_t has[256]) {   // returns how many
  const int frames = ctSheetFrames(blob, len), enemy = sheet >= 256;
  const RomTab recs = romTab(a, enemy ? REC_ENEMY : REC_NPC), ptrs = romTab(a, PTR_ASSEMBLY);
  const uint32_t r = (uint32_t)(enemy ? (sheet - 256) * 10 : sheet * 5);
  int n = 0;
  memset(has, 0, 256);
  if (!frames) return 0;
  if (!recs.at || !ptrs.at || r + 5 > recs.len || recs.at[r + 1] * 3u + 3 > ptrs.len) memset(has, 1, (size_t)frames);
  else {
    const uint8_t* p = ptrs.at + recs.at[r + 1] * 3;
    static const uint8_t UNITS[4] = { 4, 8, 12, 24 };
    const uint32_t from = word(p) | (uint32_t)p[2] << 16, size = UNITS[blob[0] & 3] * 10u;
    const uint32_t rows = (tabEnd(&ptrs, from, (from | 0xFFFF) + 1) - from) / size;
    const uint8_t* row = blob + 4 + 48 + word(blob + 2) * 64;
    for (int f = 0; f < frames && (uint32_t)f < rows && (uint32_t)(row - blob) + size <= len; f++, row += size) {
      uint32_t i = 0;
      while (i < size && !row[i]) i++;
      if (i == size) break;
      has[f] = 1;
    }
    framesNamed(a, recs.at[r + 3], frames, has);
  }
  for (int f = 0; f < 256; f++) n += has[f];
  return n;
}

// ---- The files an artist works on ----
static char s_data[ART_PATH] = "ct_assets.dat";
void CtArtData(const char* dat) { snprintf(s_data, sizeof s_data, "%s", dat); }
static int packIni(const char* folder, int scale) {        // the scale of the pack there, or a new one's pack.ini written; 0 = neither
  char path[ART_FILE]; const char* why;
  const int has = folderPackScale(folder, &why);
  if (has && scale && has != scale) { fprintf(stderr, "art pack: %s is a pack at %dx: export at that scale, or to another folder\n", folder, has); return 0; }
  if (has) return has;
  snprintf(path, sizeof path, "%s/pack.ini", folder);
  if (pathIs(path, 0)) { fprintf(stderr, "art pack: %s: %s\n", folder, why ? why : "its pack.ini has no line scale=1, 2, 3 or 4, which pictures need"); return 0; }
  FILE* f = folderMake(folder) ? fileNew(path) : NULL;
  int ok = f && fprintf(f, "; an art pack for Belthasar: docs/ART_PACKS.md\nscale=%d\n", scale ? scale : 4) > 0;
  if (f && fclose(f)) ok = 0;
  if (!ok) fprintf(stderr, "art pack: cannot write %s\n", path);
  if (f && !ok) fileGone(path);
  return !ok ? 0 : scale ? scale : 4;
}
int CtArtExport(const char* folder, int lo, int hi, int scale, int* kept) {
  char path[ART_FILE]; int n = 0; CtAssets a;
  *kept = 0;
  if (!CtAssetsOpen(&a, s_data)) { fprintf(stderr, "art pack: cannot open %s\n", s_data); return -1; }
  scale = packIni(folder, scale);
  uint8_t* big = (uint8_t*)malloc(sizeof s_box * scale * scale + 1);
  int ok = big && scale;
  for (int s = lo; ok && s <= hi && s < ART_SHEETS; s++) {
    uint32_t len = 0; const uint8_t* blob = CtAssetGet(&a, CT_ASSET_SPRITE, (uint32_t)s, &len);
    uint8_t has[256];
    if (!ctSheetFrames(blob, len) || !framesHas(&a, s, blob, len, has)) continue;
    snprintf(path, sizeof path, "%s/field/%03d", folder, s);
    ok = folderMake(path);
    for (int f = 0; ok && f < 256; f++) {
      if (!has[f]) continue;
      int box[4]; uint8_t at[CT_SHEET_UNITS][2];
      const int units = ctSheetFrameBox(blob, len, f, box, at), w = box[2] * scale;
      if (!units) continue;
      snprintf(path, sizeof path, "%s/field/%03d/%03d.png", folder, s, f);
      if (pathIs(path, 0)) { ++*kept; continue; }          // (it may be someone's work)
      boxPixels(blob, len, f, units, at, box[2]);
      for (int y = 0; y < box[3] * scale; y++)
        for (int x = 0; x < w; x++) big[y * w + x] = s_box[y / scale * box[2] + x / scale];
      FILE* out = fileNew(path);
      ok = out && CtPngWrite(out, w, box[3] * scale, big, blob + 4);
      if (out && fclose(out)) ok = 0;
      if (out && !ok) fileGone(path);                      // (a cut one would stay: an export leaves what is there)
      n += ok;
    }
    if (!ok) fprintf(stderr, "art pack: cannot write %s\n", path);
  }
  free(big); CtAssetsClose(&a);
  return ok ? n : -1;
}

// What a check of a whole pack adds to its refusals: files the game would never ask for, and paint that cannot show.
static struct { int odd, none, hidden; char oddOne[96], hiddenOne[96]; } s_check;
static int threeDigits(const char* s) {
  for (int i = 0; i < 3; i++) if (s[i] < '0' || s[i] > '9') return -1;
  return (s[0] - '0') * 100 + (s[1] - '0') * 10 + s[2] - '0';
}
static int endsPng(const char* s) {
  const size_t n = strlen(s);
  return n >= 4 && s[n - 4] == '.' && lower(s[n - 3]) == 'p' && lower(s[n - 2]) == 'n' && lower(s[n - 1]) == 'g';
}
static void checkOdd(int sheet, const char* name) {
  if (s_check.odd++) return;
  if (sheet < 0) snprintf(s_check.oddOne, sizeof s_check.oddOne, "field/%.60s", name);
  else snprintf(s_check.oddOne, sizeof s_check.oddOne, "field/%03d/%.60s", sheet, name);
}
static void checkSheet(void* to, const char* name) {       // an entry of field/
  CtAssets* a = (CtAssets*)to; char path[ART_FILE]; uint32_t len = 0;
  if (name[0] == '.') return;
  snprintf(path, sizeof path, "%.1000s/field/%.60s", s_pack.folder, name);
  const int folder = pathIs(path, 1), sheet = threeDigits(name) >= 0 && !name[3] ? threeDigits(name) : -1;
  const uint8_t* blob = sheet < 0 ? NULL : CtAssetGet(a, CT_ASSET_SPRITE, (uint32_t)sheet, &len);
  if (folder ? !ctSheetFrames(blob, len) : endsPng(name)) checkOdd(-1, name);
}
static void checkFrame(void* to, const char* name) {       // an entry of field/<sheet>/ (a file the artist keeps there for himself passes)
  char path[ART_FILE]; const int sheet = *(const int*)to, frame = threeDigits(name);
  if (name[0] == '.' || !endsPng(name)) return;
  snprintf(path, sizeof path, "%s/field/%03d/%03d.png", s_pack.folder, sheet, frame < 0 ? 0 : frame);
  if (frame < 0 || frame > 255 || strlen(name) != 7 || !pathIs(path, 0)) checkOdd(sheet, name);
}
static void checkPaint(int sheet, int frame, const CtArt* a, const uint8_t* blob, uint32_t len) {
  int box[4], n = 0; uint8_t at[CT_SHEET_UNITS][2]; const int k = s_pack.scale;
  ctSheetFrameBox(blob, len, frame, box, at);
  uint8_t* shows = (uint8_t*)calloc(1, (size_t)box[2] * box[3]);
  for (int u = 0; shows && u < a->units; u++)
    for (int i = 0; i < 256; i++) shows[(at[u][1] + (i >> 4)) * box[2] + at[u][0] + (i & 15)] = 1;
  for (int y = 0; shows && y < box[3] * k; y++)
    for (int x = 0; x < box[2] * k; x++) n += a->px[y * a->stride + x] && !shows[y / k * box[2] + x / k];
  free(shows);
  if (n && !s_check.hidden++) snprintf(s_check.hiddenOne, sizeof s_check.hiddenOne, "field/%03d/%03d.png, %d pixels", sheet, frame, n);
}
// The pictures of frames the figure does not have (an export before 2026-12-24 wrote them): not read, and named, a line a sheet.
static void checkNone(int sheet, const uint8_t has[256]) {
  char path[ART_FILE]; int n = 0, lo = 0, hi = 0, last = 0;
  for (int f = 0; f < 256; f++) {
    if (has[f]) { last = f; continue; }
    snprintf(path, sizeof path, "%s/field/%03d/%03d.png", s_pack.folder, sheet, f);
    if (!pathIs(path, 0)) continue;
    if (!n++) lo = f;
    hi = f;
  }
  s_check.none += n;
  if (n == 1) printf("art pack: field/%03d/%03d.png is of a frame the figure does not have (its last is %03d): the game never shows it\n", sheet, lo, last);
  if (n > 1) printf("art pack: field/%03d: %d pictures are of frames the figure does not have, %03d.png to %03d.png (its last is %03d): the game never shows them\n", sheet, n, lo, hi, last);
}
int CtArtCheck(const char* folder) {
  CtAssets a; char path[ART_FILE];
  if (!CtAssetsOpen(&a, s_data)) { fprintf(stderr, "art pack: cannot open %s\n", s_data); return -1; }
  memset(&s_check, 0, sizeof s_check);
  packOpen(folder);
  snprintf(path, sizeof path, "%s/field", folder);
  if (s_pack.scale) folderEach(path, checkSheet, &a);
  for (int s = 0; s < ART_SHEETS && s_pack.scale; s++) {
    uint32_t len = 0; const uint8_t* blob = CtArtPackHas(s) ? CtAssetGet(&a, CT_ASSET_SPRITE, (uint32_t)s, &len) : NULL;
    if (!ctSheetFrames(blob, len)) continue;                // (checkSheet named it)
    snprintf(path, sizeof path, "%s/field/%03d", folder, s);
    folderEach(path, checkFrame, &s);
    uint8_t has[256];
    framesHas(&a, s, blob, len, has);
    checkNone(s, has);
    for (int f = 0; f < 256; f++) if (has[f]) { const CtArt* art = CtArtFrame(s, f, blob, len); if (art) checkPaint(s, f, art, blob, len); }
    sheetDrop(s);                                          // (a whole pack at 4x in full colour is gigabytes)
  }
  const int none = s_pack.scale && !s_pack.good && !s_pack.refused && !s_check.odd && !s_check.none && !CtMapArtIn(folder) && !folderHas(folder, "music");
  const int bad = s_pack.scale ? s_pack.refused + s_check.odd + s_check.none + none : s_pack.why ? -1 : 0;
  if (s_pack.scale) printf("art pack: %s: %dx art, %d pictures good (%d in colours of their own), %d refused\n", folder, s_pack.scale, s_pack.good, s_pack.own, s_pack.refused);
  if (none) printf("art pack: no picture in it: they go in field/<sheet>/<frame>.png and map/<sheet>.png\n");
  if (s_check.odd) printf("art pack: %d the game never looks for (a sheet's folder is three digits, a picture three digits and .png). The first: %s\n", s_check.odd, s_check.oddOne);
  if (s_check.hidden) printf("art pack: %d good ones with paint where the figure has no piece, which never shows. The first: %s\n", s_check.hidden, s_check.hiddenOne);
  packDrop(); CtAssetsClose(&a);
  return bad;
}

// ---- For the map's part (artfile.h) ----
int ctArtPathIs(const char* path, int folder) { return pathIs(path, folder); }
FILE* ctArtOpen(const char* path) { return fileOpen(path); }
FILE* ctArtNew(const char* path) { return fileNew(path); }
void ctArtGone(const char* path) { fileGone(path); }
int ctArtFolderMake(const char* path) { return folderMake(path); }
void ctArtFolderEach(const char* path, void (*each)(void* to, const char* name), void* to) { folderEach(path, each, to); }
int ctArtIni(const char* folder, int scale) { return packIni(folder, scale); }
int ctArtScaleOf(const char* folder) { const char* why; return folderPackScale(folder, &why); }
const char* ctArtFolder(void) { return s_pack.folder; }
const char* ctArtDataFile(void) { return s_data; }
