// arttech.c - the art packs' effects: the sheets of the techs, items and attacks, read and checked. See arttech.h.
#include "arttech.h"
#include "artfile.h"
#include "artpack.h"
#include "fx_sheets.h"
#include "png.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char* const KIND[2] = { "obj", "bg" };
typedef struct { int asked; uint8_t* px; } Sheet;          // (px: the colour numbers; NULL once asked: none, or refused)
static struct { int turn, has[2], scale, good, refused; char first[160]; Sheet sheet[2][CT_FX_OBJ_SHEETS]; } s_tech = { .turn = -1 };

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
  const int turn = CtArtPackSync();
  if (turn != s_tech.turn) { techOpen(ctArtFolder(), CtArtPackScale()); s_tech.turn = turn; }
  return s_tech.has[bg];
}
const uint8_t* CtTechArt(int bg, int id) {
  if (!s_tech.has[bg] || id < 0 || id >= sheets(bg)) return NULL;
  if (!s_tech.sheet[bg][id].asked) sheetRead(ctArtFolder(), bg, id);
  return s_tech.sheet[bg][id].px;
}
void CtTechArtStatus(char* out, size_t n) {
  out[0] = 0;
  if (!s_tech.has[0] && !s_tech.has[1]) return;
  if (s_tech.refused) snprintf(out, n, "Effects: %d sheets in use, %d refused. The first: %s", s_tech.good, s_tech.refused, s_tech.first);
  else snprintf(out, n, "Effects: %d sheets in use so far.", s_tech.good);
}
int CtTechArtIn(const char* folder) { return kindIn(folder, 0) || kindIn(folder, 1); }
