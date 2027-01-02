// artmap.c - the art packs' scenery: the sheets of the field's characters, written, read and checked. See artmap.h.
#include "rom_tables.h"
#include "artmap.h"
#include "artfile.h"
#include "artpack.h"
#include "bank7f_ram.h"
#include "field_ram.h"
#include "assets.h"
#include "lz.h"
#include "png.h"
#include "romview.h"
#include "tileanim.h"
#include "tone.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { PACKETS = 256, LOCATIONS = 512, WIDE = 16, MOST = 256 };   // (WIDE: the sheet's characters a row; MOST: a packet's at most)
enum { REC = ROM_LOCATION_RECS, SETS = ROM_TILESET_PACKETS, PALETTES = ROM_LOCATION_PALETTES, ERAS = ROM_ERA_BG_TILE_PACKETS, WORLDS = ROM_WORLD_HEADER_PTRS, TRIGGERS = ROM_WORLD_TRIGGER_PTRS, TEXT_PAL = ROM_WINDOW_COLOURS + 2 };

// ---- What the ROM says of a packet ----
static void rom(void* to, long at, int n) { memset(to, 0xFF, (size_t)n); CtRomCopy(to, NULL, 0, at, n); }
// The packets location `loc` loads: BG1 / BG2's six, the animated tiles' two, BG3's; 0xFF = none (C0/0960, C0/6D31, C0/6DD5).
static void packetsOf(int loc, uint8_t p[9]) {
  uint8_t h[3];
  rom(h, REC + loc * 14L, 3);
  memset(p, 0xFF, 9);
  if (h[1] != 0xFF) rom(p, SETS + h[1] * 8L, 8);
  p[8] = h[2];
}
static int s_first[PACKETS]; static uint8_t s_bg3[PACKETS]; static int s_known;
static void packetsKnow(void) {                            // each packet's first location, and which are BG3's
  if (s_known) return;
  s_known = 1;
  for (int i = 0; i < PACKETS; i++) { s_first[i] = -1; s_bg3[i] = 0; }
  for (int loc = 0; loc < LOCATIONS; loc++) {
    uint8_t p[9]; packetsOf(loc, p);
    for (int k = 0; k < 9; k++) if (p[k] != 0xFF) { if (s_first[p[k]] < 0) s_first[p[k]] = loc; if (k == 8) s_bg3[p[k]] = 1; }
  }
}
static int sheetChars(int p) {                             // the characters the packet has; 0 = no location uses it
  packetsKnow();
  const int n = p < 0 || p >= PACKETS || s_first[p] < 0 ? 0 : CtTilePacketChars(p, s_bg3[p] ? 16 : 32);
  return n > MOST ? MOST : n;
}
static int sheetRows(int chars) { return (chars + WIDE - 1) / WIDE; }
static int sheetColours(int p) { return s_bg3[p] ? 4 : 16; }   // a palette row's
// The palette a sheet is drawn in, 128 RGB: its first location's (C0/7084), and row 0 the text's (C0/70E9, the first window).
static void sheetPalette(int p, uint8_t rgb[128 * 3]) {
  uint8_t h[14], raw[128 * 2] = { 0 };
  rom(h, REC + s_first[p] * 14L, 14);
  rom(raw + 2, TEXT_PAL, 0x1E);
  static const uint8_t kFixed[6] = { 0x63, 0x0C, 0xC6, 0x18, 0x9C, 0x73 };   // C0/7108-7119
  memcpy(raw + 0x12, kFixed, 6);
  for (int r = 0; r < 7; r++) rom(raw + (r + 1) * 32 + 2, PALETTES + h[3] * 0xD2L + r * 0x1E, 0x1E);
  for (int i = 0; i < 128; i++)
    for (int z = 0; z < 3; z++) { const int c = ((raw[i * 2] | raw[i * 2 + 1] << 8) >> (z * 5)) & 31; rgb[i * 3 + z] = (uint8_t)(c << 3 | c >> 2); }
}
static int charPixels(int p, int place, uint8_t px[64]) {  // the game's own art of a character: colour numbers
  uint8_t s[32] = { 0 }; const int bpp = s_bg3[p] ? 2 : 4;
  if (!CtTileIdBytes(CT_TILE_ID(p, place), 8 * bpp, s)) return 0;
  for (int k = 0; k < 64; k++) {
    px[k] = 0;
    for (int b = 0; b < bpp; b++) px[k] |= (uint8_t)(((s[(b >> 1) * 16 + (k >> 3) * 2 + (b & 1)] >> (7 - (k & 7))) & 1) << b);
  }
  return 1;
}

// ---- The sheets of the pack that is on ----
// A picture. px: colour numbers, 0 = clear. rgb: it has colours of its own, drawn for a palette row whose colours were `was`; `tone`:
// what each shows in each row of the live palette (tone.h), made again when the row, as in `now`, is another.
typedef struct { uint8_t* px, * rgb; uint8_t was[48], now[8][48], made[8]; uint8_t (*tone)[16][3][256]; } Art;
enum { NUMBERS = 8 };                                      // (Sheet.art: a picture a palette row, and the one of the game's numbers)
typedef struct { int asked, chars, any; Art* art[9]; } Sheet;   // any: the one for the rows that have none of their own; -1: none
static struct { int turn, has, scale, good, own, refused; char first[160]; const uint8_t* pal; Sheet sheet[PACKETS]; } s_map = { .turn = -1 };
static void artFree(Art* a) { if (a) { free(a->px); free(a->rgb); free(a->tone); free(a); } }
static void artTone(Art* a, int r, const uint8_t* now, int row) {   // the live palette's row r, of `row` colours
  uint16_t keep[16];
  if (a->made[r] && !memcmp(a->now[r], now, (size_t)row * 3)) return;
  a->made[r] = 1; memcpy(a->now[r], now, (size_t)row * 3);
  CtToneKeeps(keep, a->was, now, row - 1);
  for (int v = 1; v < row; v++)
    for (int z = 0; z < 3; z++)
      for (int c = 0; c < 256; c++) a->tone[r][v][z][c] = (uint8_t)CtTone(c, a->was[v * 3 + z], now[v * 3 + z], keep[v]);
}
static void mapDrop(void) {
  for (int i = 0; i < PACKETS; i++) for (int k = 0; k < 9; k++) artFree(s_map.sheet[i].art[k]);
  memset(&s_map, 0, sizeof s_map);
}
static void mapOpen(const char* folder, int scale) {
  char path[CT_ART_PATH];
  mapDrop();
  snprintf(path, sizeof path, "%s/map", folder);
  s_map.scale = scale; s_map.has = scale && ctArtPathIs(path, 1);
}
// The colour numbers of a picture that kept the sheet's palette; or why it did not.
static const char* sheetPlaces(const CtPng* png, int p, size_t n, uint8_t* px) {
  uint8_t pal[128 * 3]; const int row = sheetColours(p), most = 8 * row;
  if (!png->index) return "it is not indexed: a picture in colours of its own names its palette row, as in 109.row3.png";
  sheetPalette(p, pal);
  uint8_t kept[256];
  for (int i = 0; i < 256; i++) kept[i] = i < most && i < png->colours && !memcmp(png->plte + i * 3, pal + i * 3, 3);
  for (size_t i = 0; i < n; i++) {
    const int v = png->index[i], a = png->clears || (v % row) ? png->rgba[i * 4 + 3] : 0;
    if (!a) { px[i] = 0; continue; }
    if (a != 255) return "it has part-transparent pixels, which an indexed sheet cannot";
    if (v >= most || !(v % row) || !kept[v]) return "its palette is not the exported picture's, in its order";
    px[i] = (uint8_t)(v % row);
  }
  return NULL;
}
// A picture in colours of its own, for the palette row `r`: each pixel follows the nearest of the colours the game's art of the
// character has, the one it has there where two are as near. A pixel that is less than half there is clear, any other opaque.
static const char* sheetOwn(CtPng* png, int p, int r, size_t n, Art* a) {
  uint8_t pal[128 * 3], old[64]; const int row = sheetColours(p), chars = sheetChars(p), S = 8 * s_map.scale;
  if (!(a->rgb = (uint8_t*)calloc(n, 3)) || !(a->tone = (uint8_t (*)[16][3][256])calloc(8, sizeof *a->tone))) return "no memory";
  sheetPalette(p, pal); memcpy(a->was, pal + r * row * 3, (size_t)row * 3);
  for (size_t i = 0; png->index && !png->clears && i < n; i++) if (!png->index[i]) png->rgba[i * 4 + 3] = 0;   // (as artpack.c's)
  for (int c = 0; c < chars; c++) {
    int has = 0;
    memset(old, 0, sizeof old); charPixels(p, c, old);
    for (int k = 0; k < 64; k++) has |= 1 << old[k];
    if (!(has & ~1)) has = (1 << row) - 1;
    for (int k = 0; k < S * S; k++) {
      const size_t q = ((size_t)(c / WIDE) * S + k / S) * WIDE * S + c % WIDE * S + k % S; const uint8_t* o = png->rgba + q * 4;
      const int here = old[k / S / s_map.scale * 8 + k % S / s_map.scale]; int best = 1 << 30;
      if (o[3] < 128) continue;
      memcpy(a->rgb + q * 3, o, 3);
      for (int v = 1; v < row; v++) {
        int d = 0;
        for (int z = 0; z < 3; z++) d += (o[z] - a->was[v * 3 + z]) * (o[z] - a->was[v * 3 + z]);
        if ((has >> v & 1) && (d < best || (d == best && v == here))) { best = d; a->px[q] = (uint8_t)v; }
      }
    }
  }
  return NULL;
}
static void sheetPath(char path[CT_ART_PATH], const char* folder, int p, int k) {   // the file of a sheet's picture k (Sheet.art)
  snprintf(path, CT_ART_PATH, k == NUMBERS ? "%.1000s/map/%03d.png" : "%.1000s/map/%03d.row%d.png", folder, p, k);
}
static void artRead(const char* folder, int p, int k) {
  Sheet* s = &s_map.sheet[p]; char path[CT_ART_PATH], why[160]; int got[2] = { 0, 0 }; CtPng png;
  sheetPath(path, folder, p, k);
  FILE* f = ctArtOpen(path);
  if (!f) return;
  const int w = WIDE * 8 * s_map.scale, h = sheetRows(s->chars) * 8 * s_map.scale; const size_t n = (size_t)w * h;
  const char* bad = s->chars ? CtPngRead(f, w, h, &png, got) : "the game has no such sheet";
  fclose(f);
  if (bad && got[0]) snprintf(why, sizeof why, "%dx%d, and the sheet is %dx%d at %dx", got[0], got[1], w, h, s_map.scale);
  else if (bad) snprintf(why, sizeof why, "%s", bad);
  else {
    Art* a = (Art*)calloc(1, sizeof *a);
    if (!a || !(a->px = (uint8_t*)calloc(n, 1))) bad = "no memory"; else bad = k == NUMBERS ? sheetPlaces(&png, p, n, a->px) : sheetOwn(&png, p, k, n, a);
    if (bad) { snprintf(why, sizeof why, "%s", bad); artFree(a); } else s->art[k] = a;
    CtPngFree(&png);
  }
  if (!bad) { s_map.good++; s_map.own += k != NUMBERS; if (s->any < 0) s->any = k; return; }
  fprintf(stderr, "art pack: %s refused: %s\n", path, why);
  if (!s_map.refused++) snprintf(s_map.first, sizeof s_map.first, "map/%.20s: %.120s", strrchr(path, '/') + 1, why);
}
// The sheet's pictures: those in colours of their own; where it has none, the one of the game's numbers.
static void sheetRead(const char* folder, int p) {
  Sheet* s = &s_map.sheet[p];
  s->asked = 1; s->any = -1; s->chars = sheetChars(p);
  for (int k = 0; k < 9; k++) if (k < NUMBERS || s->any < 0) artRead(folder, p, k);
}
int CtMapArtFor(const CtMapLayers* m) {
  const int turn = CtArtPackSync(); int any = 0; const CtTileIds* const ids = m->ids; uint8_t done[PACKETS] = { 0 };
  if (turn != s_map.turn) { mapOpen(ctArtFolder(), CtArtPackScale()); s_map.turn = turn; }
  if (!s_map.has || !ids) return 0;
  s_map.pal = m->pal[0];
  for (int i = 0; i < 768 + 256; i++) {
    const int32_t id = i < 768 ? ids->bg12[i] : ids->bg3[i - 768]; const int p = id < 0 ? PACKETS : CT_TILE_PACKET(id);
    if (p >= PACKETS || done[p]) continue;
    Sheet* s = &s_map.sheet[p];
    done[p] = 1;
    if (!s->asked) sheetRead(ctArtFolder(), p);
    any |= s->any >= 0;
    const int row = sheetColours(p);
    for (int k = 0; k < NUMBERS; k++)
      for (int r = 0; s->art[k] && r < 8; r++) artTone(s->art[k], r, s_map.pal + r * row * 3, row);
  }
  return any ? s_map.scale : 0;
}
int CtMapArtTile(int32_t id, int base, int meta, int corner, CtMapTile* out) {
  (void)meta; (void)corner;                                // (a drawing of a whole metatile would be looked for first, by these two)
  const int p = id < 0 ? PACKETS : CT_TILE_PACKET(id), at = CT_TILE_PLACE(id);
  if (p >= PACKETS || !s_map.sheet[p].asked || s_map.sheet[p].any < 0 || at >= s_map.sheet[p].chars) return 0;
  const Sheet* const s = &s_map.sheet[p]; const int row = base / sheetColours(p) & 7;
  const Art* const a = s->art[row] ? s->art[row] : s->art[s->any];
  const int S = 8 * s_map.scale; const size_t q = (size_t)(at / WIDE) * S * WIDE * S + at % WIDE * S;
  *out = (CtMapTile){ a->px + q, WIDE * S, a->rgb ? a->rgb + q * 3 : NULL, a->rgb ? (const uint8_t (*)[3][256])a->tone[row] : NULL };
  return 1;
}
void CtMapArtStatus(char* out, size_t n) {
  out[0] = 0;
  if (!s_map.has) return;
  if (s_map.refused) snprintf(out, n, "Scenery: %d sheets in use, %d refused. The first: %s", s_map.good, s_map.refused, s_map.first);
  else snprintf(out, n, "Scenery: %d sheets in use so far, %d in colours of their own.", s_map.good, s_map.own);
}

// ---- Where each character appears ----
// Over the 512 locations as they load: the cells of their maps, each with its character's place and its palette row; an
// animated character counts where the runner puts it (tileanim.h), in the rows of the cells there.
typedef struct { int32_t n[PACKETS][MOST][8], here[PACKETS][MOST][8]; } Seen;   // (here: in the sheet's first location)
static void seenAdd(Seen* t, int loc, int32_t id, int row, int n) {
  if (id < 0 || CT_TILE_PACKET(id) >= PACKETS || CT_TILE_PLACE(id) >= MOST) return;
  t->n[CT_TILE_PACKET(id)][CT_TILE_PLACE(id)][row] += n;
  if (s_first[CT_TILE_PACKET(id)] == loc) t->here[CT_TILE_PACKET(id)][CT_TILE_PLACE(id)][row] += n;
}
static void seenLocation(Seen* t, const CtAssets* a, int loc, uint8_t* wram) {
  void* sd = CtFieldSceneOpen(a, loc, 0); CtMapLayers m;
  if (!sd) return;
  if (CtFieldSceneCommit(sd) && CtFieldSceneMapLayers(sd, &m)) {
    static int32_t cells[768][8];                          // (BG1 / BG2's characters: the cells that show each, by row)
    memset(cells, 0, sizeof cells);
    for (int L = 0; L < 3; L++)
      for (int i = 0; m.grid[L] && i < m.gw[L] * m.gh[L]; i++) {
        const uint32_t c = m.grid[L][i]; const int row = CT_CELL_BASE(c) / (L == 2 ? 4 : 16);
        if (!(c & CT_CELL_ON)) continue;
        seenAdd(t, loc, CtMapCellId(&m, L, c), row, 1);
        if (L < 2 && !(c & CT_CELL_LOW) && CT_CELL_CHAR(c) < 768) cells[CT_CELL_CHAR(c)][row]++;
      }
    memset(wram, 0, 0x20000);
    CtTileAnimLoad(wram, wram, 0, loc);                    // (its records; the reads are the container's)
    for (int k = 0; k < 12; k++) {
      const uint8_t* r = wram + FR_TILEANIM_REC + k * 5; const int vram = r[2] | r[3] << 8;
      for (int s = 0; s < 8 && !(vram & 0x8000) && r[4] == 0x7F; s++) {
        const uint8_t* src = wram + B7_IMAGE(B7_TILEANIM_STEPS) + k * 0x20 + 0x10 + s * 2;
        CtTileIds ids = *m.ids;
        CtTileIdsDma(&ids, vram, 0x80, src[0] | src[1] << 8);
        for (int j = 0; j < 4; j++) {
          const int ch = ((vram - 0x2000) >> 4) + j;
          for (int row = 0; ch >= 0 && ch < 768 && row < 8; row++) if (cells[ch][row]) seenAdd(t, loc, ids.bg12[ch], row, cells[ch][row]);
        }
      }
    }
  }
  CtFieldSceneClose(sd);
}
static Seen* seenAll(const CtAssets* a) {
  Seen* t = (Seen*)calloc(1, sizeof *t); uint8_t* wram = (uint8_t*)malloc(0x20000);
  packetsKnow();
  for (int loc = 0; t && wram && loc < LOCATIONS; loc++) seenLocation(t, a, loc, wram);
  free(wram);
  return t;
}
static int most(const int32_t n[8]) { int b = -1; for (int r = 0; r < 8; r++) if (n[r] && (b < 0 || n[r] > n[b])) b = r; return b; }
// The row each character of the sheet is drawn in: the one its first location shows it in, else another's, else the sheet's
// commonest (nobody shows it).
static void sheetDrawnIn(const Seen* t, int p, int chars, uint8_t row[MOST]) {
  int32_t all[8] = { 0 };
  for (int c = 0; c < chars; c++) for (int r = 0; r < 8; r++) all[r] += t->n[p][c][r];
  for (int c = 0; c < chars; c++) {
    int r = most(t->here[p][c]);
    if (r < 0) r = most(t->n[p][c]);
    if (r < 0) r = most(all);
    row[c] = (uint8_t)(r < 0 ? 1 : r);
  }
}

// ---- The files ----
// A location's name: that of the overworld's entrance that leads to it (its record: +2 the name, +3 / +4 the place; the trigger
// packet, C2/2A44). Most rooms are reached from another room and have none.
static char s_name[LOCATIONS][48];
static void namesKnow(const CtAssets* a) {
  memset(s_name, 0, sizeof s_name);
  for (int w = 0; w < 8; w++) {
    uint8_t e[3], idx; size_t n = 0; int len = 0;
    rom(e, WORLDS + 2L * w, 2); rom(&idx, ROM_BANK_C6 + (e[0] | e[1] << 8) + 0x15, 1);
    if (idx & 0x80) continue;                              // 2A55 BMI
    rom(e, TRIGGERS + 3L * idx, 3);
    const uint8_t* pk = ct_lz_asset(ct_lz_hirom_offset((unsigned)(e[0] | e[1] << 8 | e[2] << 16)), &n, NULL, NULL);
    for (int k = 0; pk && k < (pk[0] ? pk[0] : 0x10000) && 1 + 7 * (size_t)k + 7 <= n; k++) {
      const uint8_t* r = pk + 1 + 7 * k; const int loc = (r[3] | r[4] << 8) & 0x1FF;
      const char* s = CtAssetString(a, CT_ASSET_STRINGS, 3, r[2], &len);
      if (s && len > 0 && !s_name[loc][0]) snprintf(s_name[loc], sizeof s_name[loc], "%.*s", len, s);
    }
  }
}
const char* CtMapArtPlace(const CtAssets* a, int loc) {
  static const uint8_t* known;
  if (known != a->data) { namesKnow(a); known = a->data; }
  return loc >= 0 && loc < LOCATIONS ? s_name[loc] : "";
}
static int closeFile(FILE* f, int ok, const char* path) {  // (a cut one would stay: an export leaves what is there)
  if (f && fclose(f)) ok = 0;
  if (f && !ok) ctArtGone(path);
  return f && ok;
}
static void printLocations(FILE* f, int p) {
  int n = 0;
  for (int loc = 0; loc < LOCATIONS; loc++) {
    uint8_t u[9]; packetsOf(loc, u);
    for (int k = 0; k < 9; k++) if (u[k] == p) {
      fprintf(f, "%s%03d", n++ ? ", " : "", loc);
      if (s_name[loc][0]) fprintf(f, " %s", s_name[loc]);
      break;
    }
  }
}
static const char* sheetUse(int p, char* s, size_t n) {    // which layer, and the fights' backgrounds
  int anim = 0, still = 0, at = 0;
  for (int loc = 0; loc < LOCATIONS; loc++) { uint8_t u[9]; packetsOf(loc, u); for (int k = 0; k < 8; k++) if (u[k] == p) { if (k < 6) still = 1; else anim = 1; } }
  at = snprintf(s, n, "%s", s_bg3[p] ? "BG3, the layer of fog, light and water" : !still ? "BG1 and BG2, animated" : anim ? "BG1 and BG2, some of it animated" : "BG1 and BG2");
  for (int era = 0; era < 5; era++) {
    uint8_t e[4]; rom(e, ERAS + era * 4L, 4);
    for (int k = 0; k < 4; k++) if (e[k] == p && at < (int)n) at += snprintf(s + at, n - (size_t)at, "; a background of the last fight");
  }
  return s;
}
static int writeSheetText(const char* folder, int p, const Seen* t, const uint8_t* drawn) {
  char path[CT_ART_PATH], use[160]; const int chars = sheetChars(p);
  snprintf(path, sizeof path, "%s/map/%03d.txt", folder, p);
  if (ctArtPathIs(path, 0)) return 1;
  FILE* f = ctArtNew(path);
  if (!f) return 0;
  fprintf(f, "Sheet %03d: %d characters of 8x8, 16 a row. %s.\nIts colours here are location %03d's%s%s.\n\nLocations: ", p, chars, sheetUse(p, use, sizeof use),
          s_first[p], s_name[s_first[p]][0] ? ", " : "", s_name[s_first[p]]);
  printLocations(f, p);
  fprintf(f, "\n\nThe palette rows each character appears in, over the whole game: first the one the picture shows it in, then the others,\n"
             "the commonest first. A dash: no location's map shows it. What you draw is shown in each of them.\n\n     ");
  for (int c = 0; c < WIDE; c++) fprintf(f, "%-7d", c);
  for (int c = 0; c < chars; c++) {
    char s[24]; int at = 0, left[8];
    if (c % WIDE == 0) fprintf(f, "\n%3d  ", c / WIDE);
    memcpy(left, t->n[p][c], sizeof left);
    if (most(left) < 0) snprintf(s, sizeof s, "-");
    else for (int r = drawn[c]; r >= 0; r = most(left)) { at += snprintf(s + at, sizeof s - (size_t)at, "%s%d", at ? "," : "", r); left[r] = 0; }
    fprintf(f, "%-7s", s);
  }
  return closeFile(f, fprintf(f, "\n") > 0, path);
}
static int writeList(const char* folder) {
  char path[CT_ART_PATH], use[160];
  snprintf(path, sizeof path, "%s/map/list.txt", folder);
  if (ctArtPathIs(path, 0)) return 1;
  FILE* f = ctArtNew(path);
  if (!f) return 0;
  fprintf(f, "The scenery's sheets and the locations that use them. A name is the one the world map gives the place; the rooms behind it\nhave a number alone.\n\nSHEETS\n");
  for (int p = 0; p < PACKETS; p++) {
    if (!sheetChars(p)) continue;
    fprintf(f, "%03d  %s\n     ", p, sheetUse(p, use, sizeof use)); printLocations(f, p); fprintf(f, "\n");
  }
  fprintf(f, "\nLOCATIONS\n");
  for (int loc = 0; loc < LOCATIONS; loc++) {
    uint8_t u[9]; int n = 0; packetsOf(loc, u);
    fprintf(f, "%03d  %-22s", loc, s_name[loc]);
    for (int k = 0; k < 9; k++) if (u[k] != 0xFF && sheetChars(u[k])) fprintf(f, "%s%03d%s", n++ ? " " : "", u[k], k == 8 ? " (BG3)" : k > 5 ? " (animated)" : "");
    fprintf(f, "\n");
  }
  return closeFile(f, fprintf(f, "\n") > 0, path);
}
static int writeSheet(const char* path, int p, int chars, int scale, const uint8_t* drawn, int one) {   // (`one`: all in this palette row, -1 = as `drawn`)
  const int w = WIDE * 8 * scale, h = sheetRows(chars) * 8 * scale, row = sheetColours(p);
  uint8_t pal[128 * 3], px[64]; uint8_t* big = (uint8_t*)calloc((size_t)w * h, 1); int ok = big != NULL;
  sheetPalette(p, pal);
  for (int c = 0; ok && c < chars; c++) {
    ok = charPixels(p, c, px);
    const int x0 = c % WIDE * 8 * scale, y0 = c / WIDE * 8 * scale;
    for (int y = 0; ok && y < 8 * scale; y++)
      for (int x = 0; x < 8 * scale; x++) { const int v = px[y / scale * 8 + x / scale]; if (v) big[(size_t)(y0 + y) * w + x0 + x] = (uint8_t)(one < 0 ? drawn[c] * row + v : v); }
  }
  FILE* f = ok ? ctArtNew(path) : NULL;
  ok = closeFile(f, f && CtPngWriteMany(f, w, h, big, one < 0 ? pal : pal + one * row * 3, one < 0 ? 8 * row : row, row), path);
  free(big);
  return ok;
}
static struct { int view, lz; } s_ours;                    // what CtMapArtData put in use (a running game has its own there, of the same file)
int CtMapArtData(CtAssets* a) {
  if (!CtAssetsOpen(a, ctArtDataFile())) { fprintf(stderr, "art pack: cannot open %s\n", ctArtDataFile()); return 0; }
  s_ours.view = !CtRomViewOn(); s_ours.lz = !ct_lz_has_assets(); s_known = 0;
  if (s_ours.view) CtRomViewUse(a);
  if (s_ours.lz) ct_lz_use_assets(a, NULL);
  return 1;
}
void CtMapArtDataDone(CtAssets* a) {
  if (s_ours.view) CtRomViewUse(NULL);
  if (s_ours.lz) ct_lz_use_assets(NULL, NULL);
  CtAssetsClose(a); s_known = 0;
}
int CtMapArtExport(const char* folder, int byLocation, int lo, int hi, int scale, int row, int* kept) {
  char path[CT_ART_PATH]; uint8_t want[PACKETS] = { 0 }, drawn[MOST]; int n = 0; CtAssets a;
  *kept = 0;
  if (!CtMapArtData(&a)) return -1;
  packetsKnow(); namesKnow(&a);
  for (int i = lo; i <= hi && i < (byLocation ? LOCATIONS : PACKETS); i++) {
    uint8_t u[9];
    if (!byLocation) { want[i] = 1; continue; }
    packetsOf(i, u);
    for (int k = 0; k < 9; k++) if (u[k] != 0xFF) want[u[k]] = 1;
  }
  scale = ctArtIni(folder, scale);
  snprintf(path, sizeof path, "%s/map", folder);
  Seen* t = scale ? seenAll(&a) : NULL;
  int ok = t && ctArtFolderMake(path);
  if (scale && !ok) fprintf(stderr, "art pack: cannot write %s\n", path);
  if (ok && !(ok = writeList(folder))) fprintf(stderr, "art pack: cannot write %s/list.txt\n", path);
  for (int p = 0; ok && p < PACKETS; p++) {
    const int chars = want[p] ? sheetChars(p) : 0;
    if (!chars) continue;
    sheetDrawnIn(t, p, chars, drawn);
    sheetPath(path, folder, p, row < 0 ? NUMBERS : row);
    if (ctArtPathIs(path, 0)) ++*kept;                     // (it may be someone's work)
    else { ok = writeSheet(path, p, chars, scale, drawn, row); n += ok; }
    ok = ok && writeSheetText(folder, p, t, drawn);
    if (!ok) fprintf(stderr, "art pack: cannot write %s\n", path);
  }
  free(t); CtMapArtDataDone(&a);
  return ok ? n : -1;
}

// ---- The check ----
int CtMapArtIn(const char* folder) { char path[CT_ART_PATH]; snprintf(path, sizeof path, "%s/map", folder); return ctArtPathIs(path, 1); }
static struct { int odd; char oddOne[96]; uint16_t there[PACKETS]; } s_check;   // (there: a bit a picture, Sheet.art)
static void checkEntry(void* to, const char* s) {          // an entry of map/ (a text, or a file the artist keeps there for himself, passes)
  const size_t n = strlen(s); int p = 0; char path[CT_ART_PATH];
  if (s[0] == '.' || n < 4 || s[n - 4] != '.' || (s[n - 3] | 32) != 'p' || (s[n - 2] | 32) != 'n' || (s[n - 1] | 32) != 'g') return;
  for (int i = 0; i < 3; i++) p = s[i] < '0' || s[i] > '9' ? -100000 : p * 10 + s[i] - '0';
  const int k = n == 7 ? NUMBERS : n == 12 && !strncmp(s + 3, ".row", 4) && s[7] >= '0' && s[7] < '8' ? s[7] - '0' : -1;
  if (p >= 0 && p < PACKETS && k >= 0 && sheetChars(p) && (sheetPath(path, (const char*)to, p, k), ctArtPathIs(path, 0))) s_check.there[p] |= (uint16_t)(1 << k);
  else if (!s_check.odd++) snprintf(s_check.oddOne, sizeof s_check.oddOne, "map/%.60s", s);
}
// The pixels painted where they cannot show: a character no map has, or the cells after the packet's last one.
static int unseen(const Seen* t, int p, const Art* a) {
  const int chars = s_map.sheet[p].chars, S = 8 * s_map.scale, cells = sheetRows(chars) * WIDE; int n = 0;
  for (int c = 0; c < cells; c++) {
    uint8_t px[64] = { 0 };
    if (c < chars) { if (most(t->n[p][c]) >= 0) continue; charPixels(p, c, px); }
    for (int i = 0; i < S * S; i++) {
      const size_t q = ((size_t)(c / WIDE) * S + i / S) * WIDE * S + c % WIDE * S + i % S; const int v = px[i / S / s_map.scale * 8 + i % S / s_map.scale];
      n += !a->px[q] != !v || (v && (a->rgb ? memcmp(a->rgb + q * 3, a->was + v * 3, 3) != 0 : a->px[q] != v));
    }
  }
  return n;
}
int CtMapArtCheck(const char* folder) {
  char path[CT_ART_PATH], one[96] = ""; CtAssets a; int hidden = 0;
  const int scale = ctArtScaleOf(folder);
  if (!scale || !CtMapArtData(&a)) return -1;
  memset(&s_check, 0, sizeof s_check);
  mapOpen(folder, scale);
  snprintf(path, sizeof path, "%s/map", folder);
  ctArtFolderEach(path, checkEntry, (void*)folder);
  Seen* t = seenAll(&a);
  for (int p = 0; p < PACKETS; p++) {
    Sheet* s = &s_map.sheet[p];
    s->asked = 1; s->any = -1; s->chars = sheetChars(p);
    for (int k = 0; k < 9; k++) {
      if (!(s_check.there[p] >> k & 1)) continue;
      artRead(folder, p, k);
      const int n = t && s->art[k] ? unseen(t, p, s->art[k]) : 0;
      if (n && !hidden++) { sheetPath(path, "", p, k); snprintf(one, sizeof one, "%.40s, %d pixels", path + 1, n); }
    }
  }
  const int bad = s_map.refused + s_check.odd;
  printf("art pack: %s: scenery: %d sheets good (%d in colours of their own), %d refused\n", folder, s_map.good, s_map.own, s_map.refused);
  if (s_check.odd) printf("art pack: %d of map/ the game never looks for (a sheet is three digits and .png, or .row0 to .row7 and .png: map/list.txt has them all). The first: %s\n", s_check.odd, s_check.oddOne);
  if (hidden) printf("art pack: %d good sheets changed where no location's map shows them. The first: %s\n", hidden, one);
  free(t); mapDrop(); s_map.turn = -1; CtMapArtDataDone(&a);
  return bad;
}
