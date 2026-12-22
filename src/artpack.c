// artpack.c - art packs: a folder of pictures shown in place of the game's own. See artpack.h.
#include "artpack.h"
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
#include <errno.h>
#include <sys/stat.h>
#endif

enum { ART_SHEETS = 1024, ART_PATH = 1024 };
typedef struct { int known, has; CtArt* frame[256]; uint8_t asked[256]; } ArtSheet;

static struct {
  char folder[ART_PATH]; int scale;
  ArtSheet* sheet[ART_SHEETS];
  int good, refused; char first[160];                      // the pictures read, those refused and the first of them
} s_pack;

// ---- Folders ----
static int folderIs(const char* path) {
#ifdef _WIN32
  const DWORD a = GetFileAttributesA(path);
  return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
#else
  struct stat st;
  return !stat(path, &st) && S_ISDIR(st.st_mode);
#endif
}
static int folderMake(const char* path) {                  // ...with the ones above it
  char p[ART_PATH];
  snprintf(p, sizeof p, "%s", path);
  for (char* c = p + 1;; c++) {
    const char was = *c;
    if (was && was != '/' && was != '\\') continue;
    *c = 0;
    if (!folderIs(p)) {
#ifdef _WIN32
      _mkdir(p);
#else
      mkdir(p, 0777);
#endif
    }
    *c = was;
    if (!was) return folderIs(path);
  }
}
static int folderPackScale(const char* folder) {           // pack.ini's scale; 0 = not a pack
  char path[ART_PATH + 16], line[128]; int scale = 0;
  snprintf(path, sizeof path, "%s/pack.ini", folder);
  FILE* f = fopen(path, "r");
  if (!f) return 0;
  while (fgets(line, sizeof line, f)) sscanf(line, " scale = %d", &scale);
  fclose(f);
  return scale >= 1 && scale <= 4 ? scale : 0;
}
static int nameCmp(const void* a, const void* b) { return strcmp((const char*)a, (const char*)b); }
static int listAdd(char names[][CT_ART_NAME], int n, const char* name) {
  char path[ART_PATH];
  if (name[0] == '.' || strlen(name) >= CT_ART_NAME) return n;
  snprintf(path, sizeof path, "packs/%s", name);
  if (folderPackScale(path)) snprintf(names[n++], CT_ART_NAME, "%s", name);
  return n;
}
int CtArtPackList(char names[][CT_ART_NAME], int max) {
  int n = 0;
#ifdef _WIN32
  WIN32_FIND_DATAA fd;
  const HANDLE h = FindFirstFileA("packs/*", &fd);
  int more = h != INVALID_HANDLE_VALUE;
  while (more && n < max) { n = listAdd(names, n, fd.cFileName); more = FindNextFileA(h, &fd); }
  if (h != INVALID_HANDLE_VALUE) FindClose(h);
#else
  DIR* d = opendir("packs");
  const struct dirent* e;
  while (d && n < max && (e = readdir(d))) n = listAdd(names, n, e->d_name);
  if (d) closedir(d);
#endif
  qsort(names, (size_t)n, CT_ART_NAME, nameCmp);
  return n;
}

// ---- The pictures ----
static void artFree(CtArt* a) { if (a) free(a->px); free(a); }
static void packDrop(void) {
  for (int s = 0; s < ART_SHEETS; s++) {
    for (int f = 0; s_pack.sheet[s] && f < 256; f++) artFree(s_pack.sheet[s]->frame[f]);
    free(s_pack.sheet[s]);
  }
  memset(&s_pack, 0, sizeof s_pack);
}
static void packOpen(const char* folder) {
  packDrop();
  snprintf(s_pack.folder, sizeof s_pack.folder, "%s", folder);
  s_pack.scale = folder[0] ? folderPackScale(folder) : 0;
  if (folder[0] && !s_pack.scale) fprintf(stderr, "art pack: %s has no pack.ini with a scale of 1 to 4\n", folder);
}
int CtArtPackSync(void) {
  static const char* env; static int asked, turn;
  if (!asked) { asked = 1; env = getenv("CT_ART_PACK"); }
  const char* name = CtSettingsGet()->artPack;
  char want[ART_PATH] = "";
  if (env) snprintf(want, sizeof want, "%s", env);
  else if (name[0]) snprintf(want, sizeof want, "packs/%s", name);
  if (strcmp(want, s_pack.folder)) { packOpen(want); turn++; }
  return turn;
}
int CtArtPackScale(void) { return s_pack.scale; }
static ArtSheet* packSheet(int sheet) {
  if (!s_pack.scale || sheet < 0 || sheet >= ART_SHEETS) return NULL;
  ArtSheet* s = s_pack.sheet[sheet];
  if (!s && !(s = s_pack.sheet[sheet] = (ArtSheet*)calloc(1, sizeof *s))) return NULL;
  if (!s->known) {
    char path[ART_PATH + 32];
    snprintf(path, sizeof path, "%s/field/%03d", s_pack.folder, sheet);
    s->known = 1; s->has = folderIs(path);
  }
  return s->has ? s : NULL;
}
int CtArtPackHas(int sheet) { return packSheet(sheet) != NULL; }

// The pixels of the box a unit draws. The picture is flat, and a frame's units overlap, each with its own priority against the
// map: one draws the pixels its own art has, and the ones no unit has -- the picture's outline may be wider than the game's.
static void artCells(CtArt* a, const uint8_t* blob, uint32_t len, int frame, int w, int h) {
  uint8_t* seen = (uint8_t*)calloc(1, (size_t)w * h), px[256];   // some unit's art has it
  if (!seen) return;
  for (int pass = 0; pass < 2; pass++)
    for (int u = 0; u < a->units; u++) {
      ctSheetUnitPixels(blob, len, frame, u, px);
      for (int i = 0; i < 256; i++) {
        uint8_t* c = seen + (a->at[u][1] + (i >> 4)) * w + a->at[u][0] + (i & 15);
        if (!pass) *c |= px[i];
        else a->cell[u][i] = px[i] || !*c;
      }
    }
  free(seen);
}
static CtArt* artRead(const char* path, int scale, int frame, const uint8_t* blob, uint32_t len, char* why, size_t whyN) {
  int box[4], got[2];
  CtArt* a = (CtArt*)calloc(1, sizeof *a);
  if (a) a->units = ctSheetFrameBox(blob, len, frame, box, a->at);
  if (!a || !a->units) { snprintf(why, whyN, "the sheet has no such frame"); artFree(a); return NULL; }
  const int w = box[2] * scale, h = box[3] * scale;
  a->stride = w; a->px = (uint8_t*)malloc((size_t)w * h);
  const char* bad = a->px ? CtPngRead(path, w, h, a->px, got) : "no memory";
  if (bad && a->px && got[0]) snprintf(why, whyN, "%dx%d, and the frame is %dx%d at %dx", got[0], got[1], w, h, scale);
  else if (bad) snprintf(why, whyN, "%s", bad);
  if (bad) { artFree(a); return NULL; }
  artCells(a, blob, len, frame, box[2], box[3]);
  return a;
}
static int fileIs(const char* path) { FILE* f = fopen(path, "rb"); if (f) fclose(f); return f != NULL; }
const CtArt* CtArtFrame(int sheet, int frame, const uint8_t* blob, uint32_t len) {
  ArtSheet* s = packSheet(sheet);
  if (!s || frame < 0 || frame >= 256) return NULL;
  if (s->asked[frame]) return s->frame[frame];
  s->asked[frame] = 1;
  char path[ART_PATH + 32], why[96];
  snprintf(path, sizeof path, "%s/field/%03d/%03d.png", s_pack.folder, sheet, frame);
  if (!fileIs(path)) return NULL;
  if ((s->frame[frame] = artRead(path, s_pack.scale, frame, blob, len, why, sizeof why))) { s_pack.good++; return s->frame[frame]; }
  fprintf(stderr, "art pack: %s refused: %s\n", path, why);
  if (!s_pack.refused++) snprintf(s_pack.first, sizeof s_pack.first, "field/%03d/%03d.png: %s", sheet, frame, why);
  return NULL;
}
void CtArtPackStatus(char* out, size_t n) {
  if (s_pack.folder[0] && !s_pack.scale) snprintf(out, n, "Not a pack: no pack.ini with a scale of 1 to 4.");
  else if (s_pack.refused) snprintf(out, n, "%d pictures in use, %d refused. The first: %s", s_pack.good, s_pack.refused, s_pack.first);
  else if (s_pack.scale) snprintf(out, n, "%dx art, %d pictures in use so far.", s_pack.scale, s_pack.good);
  else snprintf(out, n, "%s", "");
}

// ---- The files an artist works on ----
int CtArtExport(const char* dat, const char* folder, int lo, int hi, int scale) {
  static uint8_t cell[272 * 272];                          // (a box is at most 256 + 16 each way: the offsets are signed bytes)
  char path[ART_PATH + 32]; int n = 0; CtAssets a;
  if (!CtAssetsOpen(&a, dat)) { fprintf(stderr, "art pack: cannot open %s\n", dat); return -1; }
  uint8_t* big = (uint8_t*)malloc(sizeof cell * scale * scale);
  int ok = big && folderMake(folder);
  if (ok) {
    snprintf(path, sizeof path, "%s/pack.ini", folder);
    FILE* f = fopen(path, "w");
    ok = f && fprintf(f, "; an art pack for Belthasar: docs/ART_PACKS.md\nscale=%d\n", scale) > 0;
    if (f && fclose(f)) ok = 0;
  }
  for (int s = lo; ok && s <= hi; s++) {
    uint32_t len = 0; const uint8_t* blob = CtAssetGet(&a, CT_ASSET_SPRITE, (uint32_t)s, &len);
    const int frames = ctSheetFrames(blob, len);
    if (!frames) continue;
    snprintf(path, sizeof path, "%s/field/%03d", folder, s);
    ok = folderMake(path);
    for (int f = 0; ok && f < frames; f++) {
      int box[4]; uint8_t at[CT_SHEET_UNITS][2], px[256];
      const int units = ctSheetFrameBox(blob, len, f, box, at), w = box[2] * scale;
      if (!units) continue;
      memset(cell, 0, sizeof cell);
      for (int u = units - 1; u >= 0; u--) {               // (the first unit is in front)
        ctSheetUnitPixels(blob, len, f, u, px);
        for (int i = 0; i < 256; i++) if (px[i]) cell[(at[u][1] + (i >> 4)) * box[2] + at[u][0] + (i & 15)] = px[i];
      }
      for (int y = 0; y < box[3] * scale; y++)
        for (int x = 0; x < w; x++) big[y * w + x] = cell[y / scale * box[2] + x / scale];
      snprintf(path, sizeof path, "%s/field/%03d/%03d.png", folder, s, f);
      ok = CtPngWrite(path, w, box[3] * scale, big, blob + 4);
      n += ok;
    }
  }
  free(big); CtAssetsClose(&a);
  if (!ok) fprintf(stderr, "art pack: cannot write %s\n", big ? path : folder);
  return ok ? n : -1;
}
int CtArtCheck(const char* dat, const char* folder) {
  CtAssets a;
  if (!CtAssetsOpen(&a, dat)) { fprintf(stderr, "art pack: cannot open %s\n", dat); return -1; }
  packOpen(folder);
  for (int s = 0; s < ART_SHEETS && s_pack.scale; s++) {
    uint32_t len = 0; const uint8_t* blob = CtArtPackHas(s) ? CtAssetGet(&a, CT_ASSET_SPRITE, (uint32_t)s, &len) : NULL;
    for (int f = 0; blob && f < 256; f++) CtArtFrame(s, f, blob, len);
  }
  const int bad = s_pack.scale ? s_pack.refused : -1;
  if (s_pack.scale) printf("art pack: %s: %dx art, %d pictures good, %d refused\n", folder, s_pack.scale, s_pack.good, bad);
  packDrop(); CtAssetsClose(&a);
  return bad;
}
