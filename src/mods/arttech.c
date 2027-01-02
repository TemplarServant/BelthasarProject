// arttech.c - the art packs' effects: the sheets of the techs, items and attacks, read, checked and written. See arttech.h.
#include "arttech.h"
#include "artfile.h"
#include "artmap.h"                       // the data file, open (CtMapArtData)
#include "artpack.h"
#include "battle.h"
#include "battle_internal.h"
#include "fx_sheets.h"
#include "png.h"
#include "rom_tables.h"
#include "romview.h"
#include "wordpack.h"                     // the names the list gives
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char* const KIND[2] = { "obj", "bg" };
typedef struct { int asked; uint8_t* px; } Sheet;          // (px: the colour numbers; NULL once asked: none, or refused)
static struct { int turn, picked, has[2], scale, good, refused; char first[160]; int moved; char movedOne[16]; Sheet sheet[2][CT_FX_OBJ_SHEETS]; } s_tech = { .turn = -1 };

static int sheets(int bg) { return bg ? CT_FX_BG_SHEETS : CT_FX_OBJ_SHEETS; }
static void techDrop(void) {
  for (int b = 0; b < 2; b++) for (int i = 0; i < CT_FX_OBJ_SHEETS; i++) free(s_tech.sheet[b][i].px);
  memset(&s_tech, 0, sizeof s_tech);
}
static int kindIn(const char* folder, int bg) {
  char path[CT_ART_PATH];
  snprintf(path, sizeof path, "%.1000s/tech/%s", folder, KIND[bg]);
  return ctArtPathIs(path, 1);
}
static void techOpen(const char* folder, int scale) {
  techDrop();
  s_tech.scale = scale;
  for (int b = 0; b < 2; b++) s_tech.has[b] = scale && kindIn(folder, b);
}
// The numbers of a picture, or why they cannot be had. The file's palette is not read: what a number shows is the effect's.
static const char* sheetNumbers(const CtPng* png, int bg, size_t n, uint8_t* px) {
  const int most = bg ? 3 : 15;
  if (!png->index) return "it is not indexed: the colours are the effect's, so the picture gives their numbers alone";
  for (size_t i = 0; i < n; i++) {
    const int v = png->index[i], a = png->rgba[i * 4 + 3];
    px[i] = 0;
    if (!v || !a) continue;
    if (a != 255) return "it has part-transparent pixels, which an effect's sheet cannot";
    if (v > most) return bg ? "it has a colour number past 3" : "it has a colour number past 15";
    px[i] = (uint8_t)v;
  }
  return NULL;
}
static int renumbered(const CtPng* png, int bg, int id, size_t n);
static void sheetRead(const char* folder, int bg, int id) {
  Sheet* const s = &s_tech.sheet[bg][id]; char path[CT_ART_PATH], why[160]; int got[2] = { 0, 0 }; CtPng png;
  s->asked = 1;
  snprintf(path, sizeof path, "%.1000s/tech/%s/%03d.png", folder, KIND[bg], id);
  FILE* f = ctArtOpen(path);
  if (!f) return;
  const int w = CT_FX_SHEET_W * s_tech.scale, h = CT_FX_SHEET_H * s_tech.scale; const size_t n = (size_t)w * h;
  const char* bad = CtPngRead(f, w, h, &png, got);
  fclose(f);
  if (!bad) {
    if (!(s->px = (uint8_t*)malloc(n))) bad = "no memory"; else bad = sheetNumbers(&png, bg, n, s->px);
    if (!bad && renumbered(&png, bg, id, n) && !s_tech.moved++) snprintf(s_tech.movedOne, sizeof s_tech.movedOne, "%s/%03d.png", KIND[bg], id);
    CtPngFree(&png);
  }
  if (!bad) { s_tech.good++; return; }
  free(s->px); s->px = NULL;
  if (got[0]) snprintf(why, sizeof why, "%dx%d, and the sheet is %dx%d at %dx", got[0], got[1], w, h, s_tech.scale);
  else snprintf(why, sizeof why, "%s", bad);
  fprintf(stderr, "art pack: %s refused: %s\n", path, why);
  if (!s_tech.refused++) snprintf(s_tech.first, sizeof s_tech.first, "tech/%s/%03d.png: %.120s", KIND[bg], id, why);
}
int CtTechArtHas(int bg) {
  const int turn = CtArtPackSync(); char want[CT_ART_PATH];
  if (turn != s_tech.turn) { techOpen(ctArtFolder(), CtArtPackScale()); s_tech.turn = turn; s_tech.picked = ctPackPicked(want); }
  return s_tech.has[bg];
}
const uint8_t* CtTechArt(int bg, int id) {
  if (!s_tech.has[bg] || id < 0 || id >= sheets(bg)) return NULL;
  if (!s_tech.sheet[bg][id].asked) sheetRead(ctArtFolder(), bg, id);
  return s_tech.sheet[bg][id].px;
}
void CtTechArtStatus(char* out, size_t n) {
  static int looked = -1, in; char want[CT_ART_PATH]; const int picked = ctPackPicked(want);
  out[0] = 0;
  if (picked != looked) { looked = picked; in = want[0] && ctArtScaleOf(want) && CtTechArtIn(want); }
  if (!in) return;
  if (s_tech.turn < 0 || s_tech.picked != picked) snprintf(out, n, "Effects: read in a fight, as it shows them.");   // (what is known is another pack's)
  else if (s_tech.refused) snprintf(out, n, "Effects: %d sheets in use, %d refused. The first: %s", s_tech.good, s_tech.refused, s_tech.first);
  else snprintf(out, n, "Effects: %d sheets in use so far.", s_tech.good);
}
int CtTechArtIn(const char* folder) { char path[CT_ART_PATH]; snprintf(path, sizeof path, "%.1000s/tech", folder); return ctArtPathIs(path, 1); }

// ---- Who loads a sheet ----
// An action's record names two: A, and the three after it, and B, and the one after it (battle_effects.c battleFxStageCfg, from which
// the places in each kind of record are). Its palette word leads to the records of colours its script loads (op 60).
enum { TECHS, ITEMS, WEAPONS, ENEMY_TECHS, BLOWS, KINDS };
enum { SHEETS = CT_FX_OBJ_SHEETS, LOADED = 6, WAYS = 3, ITEM_FIRST = 0xBC };
static const struct { const char* title, * one; int first, count, name, ways, size, a; long at, pal; const char* way[WAYS]; } USE[KINDS] = {
  { "TECHS",                "techs",            1, 127, 0,          1, 7, 1, ROM_PC_TEC_ANIM_CFG,     ROM_CD_ANIM_WORD_TBL2,   { "" } },
  { "ITEMS",                "items",            0,  68, ITEM_FIRST, 1, 7, 1, ROM_ITEM_ANIM_CFG,       ROM_ITEM_WORD_TBL2,      { "" } },
  { "WEAPONS",              "weapons",          0,  95, 0,          3, 5, 0, ROM_WEAPON_ANIM_CFG_FAR, ROM_PC_ATK_PALETTE_PTRS, { "", "close: ", "critical: " } },
  { "THE ENEMIES' TECHS",   "enemies' techs",   0, 256, 0,          1, 7, 1, ROM_ENEMY_ACT_CFG,       ROM_ENEMY_TEC_WORD_TBL2, { "" } },
  { "THE ENEMIES' ATTACKS", "enemies' attacks", 0, 256, 0,          2, 6, 1, ROM_ENEMY_ATK_ANIM_A,    ROM_ENEMY_TEC_WORD_TBL2, { "", "another: " } } };
static const int USE_NAMES[KINDS] = { CT_LIST_TECHS, CT_LIST_ITEMS, CT_LIST_ITEMS, CT_LIST_ENEMIES, CT_LIST_ENEMIES };
static struct { uint8_t tech[256][32], blow[2][32]; } s_by;  // the enemies (a bit each) whose script starts a tech, or one of its two attacks

// A kind with a record of seven bytes ends it with a background program (0xFF: none), whose layout row names the sheets of its background. Four
// more run as a boss falls (CD/0E05, CD/0D77).
enum { PROGRAM = 6, BG_LOADED = 8, NO_PROGRAM = 0xFF };
static const uint8_t ENDS[] = { 0x38, 0x40, 0x84, 0x87 };
static struct { uint8_t known, ok, drawn[BG_LOADED]; int first, palette; } s_prog[256];

static int dataByte(long at) { return CtRomViewHas(at) ? CtRomByte(NULL, 0, at) : -1; }
static long dataWord(long at) { const int lo = dataByte(at), hi = dataByte(at + 1); return lo < 0 || hi < 0 ? -1 : lo | hi << 8; }
// The sheets entry i loads in one of its ways, and where its records of colours begin in bank CD; 0: the row is empty, or not in the data.
static int useOf(int kind, int i, int way, uint8_t sheet[LOADED], long* pal) {
  const long row = USE[kind].at + (kind == WEAPONS ? i * 15L + way * 5 : kind == BLOWS ? way * (long)(ROM_ENEMY_ATK_ANIM_B - ROM_ENEMY_ATK_ANIM_A) + i * 6L : i * 7L);
  int r[7], same = 1;
  for (int k = 0; k < USE[kind].size; k++) { if ((r[k] = dataByte(row + k)) < 0) return 0; same &= r[k] == r[0]; }
  if (same) return 0;
  const int* const a = r + USE[kind].a;
  for (int k = 0; k < LOADED; k++) sheet[k] = (uint8_t)(k < 4 ? a[0] + k : a[1] + k - 4);
  *pal = dataWord(USE[kind].pal + a[3] * 2);
  return 1;
}
static int programKnow(int p) {                            // 1: it has a background
  if (p < 0 || p == NO_PROGRAM) return 0;
  if (!s_prog[p].known) { s_prog[p].known = 1; s_prog[p].ok = (uint8_t)CtFxBgProgram(p, &s_prog[p].first, s_prog[p].drawn, &s_prog[p].palette); }
  return s_prog[p].ok;
}
// The background program of entry i, or -1.
static int programOf(int kind, int i) {
  uint8_t s[LOADED]; long pal;
  const int p = USE[kind].size > PROGRAM && useOf(kind, i, 0, s, &pal) ? dataByte(USE[kind].at + i * 7L + PROGRAM) : -1;
  return programKnow(p) ? p : -1;
}
static int programDraws(int p, int sheet) {
  const int k = p < 0 ? -1 : sheet - s_prog[p].first;
  return k >= 0 && k < BG_LOADED && s_prog[p].drawn[k];
}
static int endDraws(int sheet) {
  for (size_t e = 0; e < sizeof ENDS; e++) if (programKnow(ENDS[e]) && programDraws(ENDS[e], sheet)) return ENDS[e];
  return -1;
}
// The enemies' scripts (CC/8B08; battle_ai.c): two blocks of sections, each with conditions of four bytes up to FE, then actions.
static void scriptsRead(void) {
  memset(&s_by, 0, sizeof s_by);
  for (int e = 0; e < 256; e++) {
    long p = dataWord(ROM_AI_PTR_TABLE + e * 2L); int left = 4096, op;
    if (p < 0) continue;
    p += ROM_BANK_CC;
    for (int block = 0; block < 2; block++, p++)
      while (left-- > 0 && dataByte(p) != 0xFF) {
        while (left-- > 0 && dataByte(p) != 0xFE) p += 4;
        for (p++; left-- > 0 && (op = dataByte(p)) != 0xFE && op != 0xFF; ) {
          const int n = op == 4 ? 1 : op < 0 || op > 0x16 ? 0 : dataByte(ROM_AI_ACTION_LEN + op);
          if (n <= 0) { left = 0; break; }
          const int id = op == 1 || op == 2 || op == 9 || op == 0x0A || op == 0x12 || op == 0x15 ? dataByte(p + 1) : op == 7 || op == 0x10 || op == 0x16 ? dataByte(p + 2) : -1;
          if (id >= 0) (op == 1 ? s_by.blow[id != 0] : s_by.tech[id])[e >> 3] |= (uint8_t)(1 << (e & 7));
          p += n;
        }
        if (left > 0 && dataByte(p) == 0xFF) break;        // (a block may end with no FE after its last section)
        p++;
      }
  }
}
static int byHas(const uint8_t by[32], int e) { return by[e >> 3] >> (e & 7) & 1; }
static void usedKnow(int bg, uint8_t used[SHEETS]) {       // (of a background: those its picture has tiles of)
  uint8_t s[LOADED]; long pal;
  memset(used, 0, SHEETS);
  for (int i = 0; bg && i < CT_FX_BG_SHEETS; i++) {
    used[i] = endDraws(i) >= 0;
    for (int kind = 0; kind < KINDS; kind++) for (int e = USE[kind].first; !used[i] && e < USE[kind].count; e++) used[i] = (uint8_t)programDraws(programOf(kind, e), i);
  }
  for (int kind = 0; !bg && kind < KINDS; kind++)
    for (int i = USE[kind].first; i < USE[kind].count; i++)
      for (int w = 0; w < USE[kind].ways; w++)
        if (useOf(kind, i, w, s, &pal)) for (int k = 0; k < LOADED; k++) used[s[k]] = 1;
}

// ---- The colours an exported sheet is seen in ----
// Those its first user's records load, each place's first; grey where they say nothing. The effect's own are the live palette's.
enum { PLACES = 32, RECORDS = 32 };                        // (two palettes: an effect's cells are drawn in either)
static long palEnd(long from) {                            // the first record of the next list
  uint8_t s[LOADED]; long end = from + RECORDS * 2, pal;
  for (int kind = 0; kind < KINDS; kind++)
    for (int i = USE[kind].first; i < USE[kind].count; i++)
      for (int w = 0; w < USE[kind].ways; w++) if (useOf(kind, i, w, s, &pal) && pal > from && pal < end) end = pal;
  return end;
}
static void sheetColours(int sheet, uint8_t rgb[48]) {
  long got[PLACES], pal = -1; uint8_t s[LOADED];
  for (int c = 0; c < PLACES; c++) got[c] = -1;
  for (int kind = 0; kind < KINDS && pal < 0; kind++)
    for (int i = USE[kind].first; i < USE[kind].count && pal < 0; i++)
      for (int w = 0; w < USE[kind].ways && pal < 0; w++)
        if (useOf(kind, i, w, s, &pal) && !memchr(s, sheet, LOADED)) pal = -1;
  for (long r = pal, end = pal < 0 ? pal : palEnd(pal); r < end; r += 2) {
    const int id = dataByte(ROM_BANK_CD + r), how = dataByte(ROM_BANK_CD + r + 1), n = how & 0x80 ? 7 : 3, first = (how & 7) * 4 + 1;   // (C1/5D1D)
    if (id < 0 || how < 0) break;
    for (int k = 0; k < n && first + k < PLACES; k++)
      if (got[first + k] < 0) got[first + k] = dataWord((n == 7 ? ROM_FXPAL7_TBL + id * 14L : ROM_FXPAL3_TBL + id * 6L) + k * 2);
  }
  for (int c = 0; c < 16; c++) {
    const long v = !c ? 0 : got[c] >= 0 ? got[c] : got[c + 16];
    for (int z = 0; z < 3; z++) { const int b = (int)(v >> (z * 5)) & 31; rgb[c * 3 + z] = (uint8_t)(v < 0 ? c * 17 : b << 3 | b >> 2); }
  }
}
// A background's three colours: the first user's own (D1:6002).
static void bgColours(int sheet, uint8_t rgb[48]) {
  int p = -1;
  for (int kind = 0; kind < KINDS && p < 0; kind++)
    for (int i = USE[kind].first; i < USE[kind].count && p < 0; i++) { p = programOf(kind, i); if (!programDraws(p, sheet)) p = -1; }
  if (p < 0) p = endDraws(sheet);
  memset(rgb, 0, 48);
  for (int c = 1; c < 4; c++) {
    const long v = p < 0 || s_prog[p].palette == 0xFF ? -1 : dataWord(ROM_FX_PAL_TBL + s_prog[p].palette * 8L + (c - 1) * 2);
    for (int z = 0; z < 3; z++) { const int b = (int)(v >> (z * 5)) & 31; rgb[c * 3 + z] = (uint8_t)(v < 0 ? c * 85 : b << 3 | b >> 2); }
  }
}

// ---- The files ----
static int fileDone(FILE* f, int ok, const char* path) {   // (a cut one would stay: an export leaves what is there)
  if (f && fclose(f)) ok = 0;
  if (f && !ok) ctArtGone(path);
  return f && ok;
}
static void nameOut(FILE* f, int list, int number, int id) {   // the number, and the name the game gives it, in plain letters
  char s[256] = "", plain[64]; int n = 0;
  if (ctWordOwn(list, id, s, sizeof s) < 0) s[0] = 0;
  for (const char* c = s; *c && n < (int)sizeof plain - 1; c++) if (*c > ' ' ? *c < 0x7F && *c != '*' : *c == ' ' && n) plain[n++] = *c;
  while (n && plain[n - 1] == ' ') n--;
  plain[n] = 0;
  fprintf(f, "%03d%s%s", number, n ? " " : "", plain);
}
static void byOut(FILE* f, const uint8_t by[32]) {
  int n = 0;
  for (int e = 0; e < 256; e++) if (byHas(by, e)) { fputs(n++ ? ", " : " (", f); nameOut(f, CT_LIST_ENEMIES, e, e); }
  fputs(n ? ")" : " (no enemy's script has it)", f);
}
static int listed(int kind, int i, int way) { return kind != BLOWS || byHas(s_by.blow[way], i); }   // (an attack no script starts says nothing)
static void entryOut(FILE* f, int kind, int i) {
  if (kind == ENEMY_TECHS) fprintf(f, "%03d", i); else nameOut(f, USE_NAMES[kind], i + USE[kind].name, i + USE[kind].name);
}
static void sheetOut(FILE* f, int sheet) {                 // who loads it, a line a kind
  uint8_t s[LOADED]; long pal; int all = 0;
  fprintf(f, "%03d\n", sheet);
  for (int kind = 0; kind < KINDS; kind++) {
    int n = 0;
    for (int i = USE[kind].first; i < USE[kind].count; i++)
      for (int w = 0; w < USE[kind].ways; w++) {
        if (!listed(kind, i, w) || !useOf(kind, i, w, s, &pal) || !memchr(s, sheet, LOADED)) continue;
        if (n++) fputs(", ", f); else fprintf(f, "    %s: ", USE[kind].one);
        entryOut(f, kind, i);
        break;
      }
    if (n) fputc('\n', f);
    all += n;
  }
  if (!all) fputs("    no use found\n", f);
}
static void bgOut(FILE* f, int sheet) {                    // ...of a background's
  fprintf(f, "bg/%03d\n", sheet);
  for (int kind = 0; kind < KINDS; kind++) {
    int n = 0;
    for (int i = USE[kind].first; i < USE[kind].count; i++) {
      if (!programDraws(programOf(kind, i), sheet)) continue;
      if (n++) fputs(", ", f); else fprintf(f, "    %s: ", USE[kind].one);
      entryOut(f, kind, i);
    }
    if (n) fputc('\n', f);
  }
  if (endDraws(sheet) >= 0) fputs("    the fall of a boss\n", f);
}
static void kindOut(FILE* f, int kind) {                   // what each of its entries loads
  fprintf(f, "\n%s\n", USE[kind].title);
  for (int i = USE[kind].first; i < USE[kind].count; i++) {
    uint8_t was[LOADED], s[LOADED]; long pal; int n = 0;
    for (int w = 0; w < USE[kind].ways; w++) {
      if (!listed(kind, i, w) || !useOf(kind, i, w, s, &pal) || (n && !memcmp(s, was, LOADED))) continue;
      if (!n++) { entryOut(f, kind, i); if (kind == ENEMY_TECHS) byOut(f, s_by.tech[i]); fputs(":", f); memcpy(was, s, LOADED); } else fputs(";", f);
      fprintf(f, " %s%03d %03d %03d %03d, %03d %03d", USE[kind].way[w], s[0], s[1], s[2], s[3], s[4], s[5]);
    }
    const int p = n ? programOf(kind, i) : -1;
    for (int k = 0, m = 0; p >= 0 && k < BG_LOADED; k++) if (s_prog[p].drawn[k]) { if (!m++) fputs(" + bg", f); fprintf(f, " %03d", s_prog[p].first + k); }
    if (n) fputc('\n', f);
  }
}
static int writeList(const char* folder) {
  char path[CT_ART_PATH]; uint8_t used[SHEETS];
  snprintf(path, sizeof path, "%.1000s/tech/list.txt", folder);
  if (ctArtPathIs(path, 0)) return 1;
  FILE* f = ctArtNew(path);
  if (!f) return 0;
  fputs("The sheets of sprites the techs, the items and the attacks of the fights load: four in a row, then two. A sheet serves all that load it, and\n"
        "what you draw in it is shown in all of them. Loading it is not using all its tiles: many load four and draw a few. A tech's number is its\n"
        "entry in texts/techs.txt, an item's or a weapon's in texts/items.txt, an enemy's in texts/enemies.txt. The game does not read this file.\n\nSHEETS\n", f);
  usedKnow(0, used);
  for (int s = 0; s < SHEETS; s++) if (used[s]) sheetOut(f, s);
  fputs("\nBACKGROUNDS\nThe sheets of bg/, each with what has tiles of it in its picture. An entry below has them after \"+ bg\".\n\n", f);
  usedKnow(1, used);
  for (int s = 0; s < SHEETS; s++) if (used[s]) bgOut(f, s);
  for (int kind = 0; kind < KINDS; kind++) kindOut(f, kind);
  return fileDone(f, !ferror(f), path);
}
static int writeSheet(const char* path, int bg, int sheet, int scale, const uint8_t* px) {
  const int w = CT_FX_SHEET_W * scale, h = CT_FX_SHEET_H * scale; uint8_t rgb[48], * big = (uint8_t*)malloc((size_t)w * h);
  if (!big) return 0;
  if (bg) bgColours(sheet, rgb); else sheetColours(sheet, rgb);
  for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) big[(size_t)y * w + x] = px[y / scale * CT_FX_SHEET_W + x / scale];
  FILE* f = ctArtNew(path);
  const int ok = fileDone(f, f && CtPngWrite(f, w, h, big, rgb), path);
  free(big);
  return ok;
}
int CtTechArtExport(const char* folder, int bg, int lo, int hi, int scale, int* kept) {
  static uint8_t px[CT_FX_SHEET_W * CT_FX_SHEET_H]; uint8_t used[SHEETS]; char path[CT_ART_PATH]; int n = 0; CtAssets a;
  *kept = 0;
  if (!CtMapArtData(&a)) return -1;
  int ok = CtBattleUseEmptyRom() && (scale = ctArtIni(folder, scale)) != 0;
  usedKnow(bg, used); scriptsRead();
  snprintf(path, sizeof path, "%.1000s/tech/%s", folder, KIND[bg]);
  if (ok && !(ok = ctArtFolderMake(path))) fprintf(stderr, "art pack: cannot write %s\n", path);
  if (ok && !(ok = writeList(folder))) fprintf(stderr, "art pack: cannot write %.1000s/tech/list.txt\n", folder);
  for (int s = lo; ok && s <= hi && s < SHEETS; s++) {
    if (!used[s] || !CtFxSheetPixels(bg, s, px)) continue;
    snprintf(path, sizeof path, "%.1000s/tech/%s/%03d.png", folder, KIND[bg], s);
    if (ctArtPathIs(path, 0)) { ++*kept; continue; }       // (it may be someone's work)
    if (!(ok = writeSheet(path, bg, s, scale, px))) fprintf(stderr, "art pack: cannot write %s\n", path);
    n += ok;
  }
  CtMapArtDataDone(&a);
  return ok ? n : -1;
}

// ---- The check ----
static struct { int odd; char oddOne[96]; int bg, colours; uint8_t there[2][SHEETS], used[2][SHEETS]; } s_check;   // (bg: the kind being read; colours: a sheet's are looked at)
static int isPng(const char* s) {
  const size_t n = strlen(s);
  return n >= 4 && s[n - 4] == '.' && (s[n - 3] | 32) == 'p' && (s[n - 2] | 32) == 'n' && (s[n - 1] | 32) == 'g';
}
// Has a number of the picture the colour the export gives another one? An editor that reorders or reduces a palette leaves it so: the picture looks the
// same and its numbers are other ones. A hint, for the colours are anybody's to change. (Asked by the check alone: the game has no use for them.)
static int renumbered(const CtPng* png, int bg, int id, size_t n) {
  uint8_t rgb[48];
  if (!s_check.colours) return 0;
  if (bg) bgColours(id, rgb); else sheetColours(id, rgb);
  for (size_t i = 0; i < n; i++) {
    const int v = png->index[i]; const uint8_t* const c = png->rgba + i * 4;
    if (!v || !c[3] || !memcmp(c, rgb + v * 3, 3)) continue;
    for (int w = 1; w < (bg ? 4 : 16); w++) if (!memcmp(c, rgb + w * 3, 3)) return 1;
  }
  return 0;
}
static void checkOdd(const char* in, const char* name) { if (!s_check.odd++) snprintf(s_check.oddOne, sizeof s_check.oddOne, "%s%.60s", in, name); }
static void checkTop(void* to, const char* s) {            // an entry of tech/ (a text, or a file the artist keeps there for himself, passes)
  char path[CT_ART_PATH];
  if (s[0] == '.') return;
  snprintf(path, sizeof path, "%.900s/tech/%.120s", (const char*)to, s);
  if (ctArtPathIs(path, 1) ? strcmp(s, KIND[0]) && strcmp(s, KIND[1]) : isPng(s)) checkOdd("tech/", s);
}
static void checkSheet(void* to, const char* s) {          // an entry of tech/obj/ or tech/bg/
  int id = 0; const int bg = s_check.bg; char path[CT_ART_PATH], in[16];
  if (s[0] == '.' || !isPng(s)) return;
  for (int i = 0; i < 3; i++) id = s[i] < '0' || s[i] > '9' ? -100000 : id * 10 + s[i] - '0';
  snprintf(path, sizeof path, "%.1000s/tech/%s/%03d.png", (const char*)to, KIND[bg], id < 0 ? 0 : id);
  snprintf(in, sizeof in, "tech/%s/", KIND[bg]);
  if (id < 0 || id >= SHEETS || strlen(s) != 7 || !s_check.used[bg][id] || !ctArtPathIs(path, 0)) checkOdd(in, s);
  else s_check.there[bg][id] = 1;
}
int CtTechArtCheck(const char* folder) {
  char path[CT_ART_PATH]; CtAssets a; const int scale = ctArtScaleOf(folder);
  if (!scale || !CtMapArtData(&a)) return -1;
  memset(&s_check, 0, sizeof s_check);
  if (!CtBattleUseEmptyRom()) { CtMapArtDataDone(&a); return -1; }
  for (int b = 0; b < 2; b++) usedKnow(b, s_check.used[b]);
  snprintf(path, sizeof path, "%.1000s/tech", folder); ctArtFolderEach(path, checkTop, (void*)folder);
  for (int b = 0; b < 2; b++) { s_check.bg = b; snprintf(path, sizeof path, "%.1000s/tech/%s", folder, KIND[b]); ctArtFolderEach(path, checkSheet, (void*)folder); }
  techOpen(folder, scale);
  s_check.colours = 1;
  for (int b = 0; b < 2; b++) for (int i = 0; i < SHEETS; i++) if (s_check.there[b][i]) sheetRead(folder, b, i);
  s_check.colours = 0;
  CtMapArtDataDone(&a);
  const int bad = s_tech.refused + s_check.odd;
  printf("art pack: %s: effects: %d sheets good, %d refused\n", folder, s_tech.good, s_tech.refused);
  if (s_check.odd) printf("art pack: %d of tech/ the game never looks for (a sheet is obj/ or bg/, three digits and .png: tech/list.txt has them all). The first: %s\n", s_check.odd, s_check.oddOne);
  if (s_tech.moved) printf("art pack: %d sheets have the exported colours under other numbers, as an editor that reorders or reduces a palette leaves them. The game reads the numbers alone, so they may show in other colours. The first: tech/%s\n", s_tech.moved, s_tech.movedOne);
  techDrop(); s_tech.turn = -1;
  return bad;
}
