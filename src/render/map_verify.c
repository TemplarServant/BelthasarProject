// map_verify.c -- CT_MAPVERIFY=1 (docs/DEBUG_SURFACE.md): the map drawn from nothing against the one the bakes keep part of
// (map_layers.c canvasKeep, scene.c CtFieldSceneLayers). Every frame, once its map is ready: each block the canvas has, in its
// nine planes, against the same block composed apart; the six layers' pictures against the room's tables drawn tile by tile
// (CtFieldSceneLayerWhole), then and each time they are made, whoever asks. What was compared is held, and looked at again a
// frame later and before the next bake: a pass that writes on it shows. CT_MAPVERIFY=2 composes the whole room every bake, not only what the frame asks for.
// CT_MAPVERIFY=3 does it once, for 600 changes of a scene the game itself seldom makes (mapStir), and the run ends there.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "map_layers.h"

enum { PLANES = 9 };
static const char* const kName[PLANES] = { "rgb", "pre", "sub", "cov", "subCov", "mainLvl", "subLvl", "prio", "mot" };
static uint8_t* s_ref; static uint8_t* s_has; static int s_w, s_h; static uint32_t s_gen;   // the canvas as compared, its blocks
static uint8_t* s_lay[6]; static int s_layW[6], s_layH[6]; static CtSceneLayers s_layers; static int s_layOk;   // ...and the pictures
static long s_frames, s_bakes, s_again, s_px[PLANES], s_layPx, s_written, s_lost;
static int mode(void) {
  static int v = -1;
  if (v < 0) { const char* e = getenv("CT_MAPVERIFY"); v = e ? atoi(e) : 0; if (getenv("CT_HDART_REF")) v = 0; }   // (that probe draws on them)
  return v;
}
static void report(void) {
  long bad = 0; for (int p = 0; p < PLANES; p++) bad += s_px[p];
  printf("mapverify: %ld frames, %ld bakes; blocks kept %ld, again %ld; cells kept %ld, again %ld; canvas %ld px differ", s_frames, s_bakes, gMapBlocks[0],
         gMapBlocks[1], gMapCells[0], gMapCells[1], bad);
  for (int p = 0; p < PLANES; p++) if (s_px[p]) printf(" %s %ld", kName[p], s_px[p]);
  printf("; layers %ld px differ; %ld written on; %ld not compared\n", s_layPx, s_written, s_lost);
}
static const uint8_t* planeOf(const uint8_t* all, size_t n, int p, int* size) {
  *size = p < 3 ? 3 : 1; return all + n * (size_t)(p < 3 ? p * 3 : 6 + p);
}
// Block b of the canvas against the held one: the pixels that differ, into `px` by plane.
static long blockDiffers(const CtMapCanvas* c, int b, long px[PLANES]) {
  const int bw = (c->W + 31) / 32, x0 = b % bw * 32, y0 = b / bw * 32, w = c->W - x0 < 32 ? c->W - x0 : 32, y1 = y0 + 32 < c->H ? y0 + 32 : c->H;
  const uint8_t* const now[PLANES] = { c->rgb, c->pre, c->sub, c->cov, c->subCov, c->mainLvl, c->subLvl, c->prio, c->mot };
  long bad = 0;
  for (int p = 0; p < PLANES; p++) {
    int size; const uint8_t* const ref = planeOf(s_ref, (size_t)c->W * c->H, p, &size);
    for (int y = y0; y < y1; y++) {
      const size_t at = ((size_t)y * c->W + x0) * size;
      if (!memcmp(now[p] + at, ref + at, (size_t)w * size)) continue;
      for (int x = 0; x < w; x++) if (memcmp(now[p] + at + x * size, ref + at + x * size, (size_t)size)) { bad++; if (px) px[p]++; }
    }
  }
  return bad;
}
static long layersDiffer(const CtSceneLayers* o) {
  long bad = 0;
  for (int i = 0; i < 6; i++) {
    const size_t n = (size_t)s_layW[i] * s_layH[i];
    if (o->w[i] != s_layW[i] || o->h[i] != s_layH[i]) { bad++; continue; }
    if (!memcmp(o->rgb[i], s_lay[i], n * 3) && !memcmp(o->cov[i], s_lay[i] + n * 3, n)) continue;
    for (size_t q = 0; q < n; q++) bad += memcmp(o->rgb[i] + q * 3, s_lay[i] + q * 3, 3) || o->cov[i][q] != s_lay[i][n * 3 + q];
  }
  return bad;
}
static void held(const CtMapCanvas* c) {
  long bad = 0;
  if (c && c->rgb && s_ref && c->W == s_w && c->H == s_h)
    for (int b = 0; b < ((s_w + 31) / 32) * ((s_h + 31) / 32); b++) if (s_has[b] && c->done[b]) bad += blockDiffers(c, b, NULL);
  if (s_layOk) bad += layersDiffer(&s_layers);
  if (bad && !s_written) printf("mapverify: %ld px written on after they were compared\n", bad);
  s_written += bad;
}
static void* s_scene;
void CtMapVerifyBake(void) {
  if (!mode() || !s_gen) return;
  held(s_scene ? CtMapCanvasOf(s_scene) : NULL); s_gen = 0; s_layOk = 0;
}
static void compare(void* scene, int frameNo, int loc);
// Changes of every kind one after the other, each between two bakes: a cell, a colour, a character, a layer's place; one that is
// made after the bake and taken back before the next, with a part of the map composed in between; a pass drawing on a layer's
// picture that says so (CtFieldSceneLayersForget). After each, a part of the map or all of it is asked for, and compared.
static void mapStir(void* scene, int loc) {
  unsigned r = 12345;
  for (int i = 0; i < 600; i++) {
    r = r * 1103515245u + 12345u; const unsigned n = r >> 8;
    const int kind = i % 40 == 39 ? 4 : 1 + i % 3, x = (int)(n % 2048), y = (int)(n / 2048 % 2048);
    CtMapVerifyBake();
    if (i % 7 == 6) { CtSceneLayers o; if (CtFieldSceneLayers(scene, &o)) { memset((uint8_t*)o.rgb[n % 6], 0x5A, 48); CtFieldSceneLayersForget(scene); } }
    CtFieldSceneStir(scene, kind, n);
    if (!CtMapCanvasBake(scene)) { s_lost++; continue; }
    const int late = i % 5 == 4;
    if (late) CtFieldSceneStir(scene, 3, n / 5);
    if (i % 4) CtMapCanvasNeed(x, y, 96, 96); else CtMapCanvasNeedAll();
    if (late) { CtFieldSceneStir(scene, 3, n / 5); if (!CtMapCanvasBake(scene)) s_lost++; CtMapCanvasNeed(x, y, 96, 96); }
    compare(scene, i, loc);
  }
}
// Every time the layers' pictures are made, whoever asks and whenever (field_wide.c does before a room's first bake).
static void layersMade(void* scene, const CtSceneLayers* o) {
  static uint8_t* whole; static size_t cap;
  for (int i = 0; i < 6; i++) {
    const size_t k = (size_t)o->w[i] * o->h[i];
    if (k * 4 > cap) { free(whole); whole = (uint8_t*)malloc(k * 4); cap = whole ? k * 4 : 0; if (!whole) { s_lost++; return; } }
    CtFieldSceneLayerWhole(scene, i, whole, whole + k * 3);
    long bad = 0;
    if (memcmp(o->rgb[i], whole, k * 3) || memcmp(o->cov[i], whole + k * 3, k))
      for (size_t q = 0; q < k; q++) bad += memcmp(o->rgb[i] + q * 3, whole + q * 3, 3) || o->cov[i][q] != whole[k * 3 + q];
    if (bad && s_again++ < 8) printf("mapverify: %ld px of the layers' picture %d differ as it is made\n", bad, i);
    s_layPx += bad;
  }
}
void CtMapVerifyStart(void) { if (mode()) gMapLayersMade = layersMade; }
static int room(uint8_t** p, size_t n) { free(*p); *p = (uint8_t*)malloc(n); return *p != NULL; }
void CtMapVerify(void* scene, int frameNo, int loc) {
  if (!mode()) return;
  if (mode() == 3) { mapStir(scene, loc); exit(0); }
  if (mode() > 1) CtMapCanvasNeedAll();
  compare(scene, frameNo, loc);
}
static void compare(void* scene, int frameNo, int loc) {
  const CtMapCanvas* const c = CtMapCanvasOf(scene); s_scene = scene;
  if (!c) return;
  if (!s_frames++) atexit(report);
  const size_t n = (size_t)c->W * c->H; const int blocks = ((c->W + 31) / 32) * ((c->H + 31) / 32);
  if (s_gen == c->gen) held(c);
  else {
    s_bakes++;
    if ((s_w != c->W || s_h != c->H || !s_ref) && (!room(&s_ref, n * 15) || !room(&s_has, (size_t)blocks))) { s_w = 0; s_lost++; return; }
    s_w = c->W; s_h = c->H; s_gen = c->gen; memset(s_has, 0, (size_t)blocks);
    s_layOk = CtFieldSceneLayers(scene, &s_layers);
    for (int i = 0; s_layOk && i < 6; i++) {
      const size_t k = (size_t)s_layers.w[i] * s_layers.h[i];
      if (s_layers.w[i] != s_layW[i] || s_layers.h[i] != s_layH[i] || !s_lay[i]) { s_layW[i] = s_layers.w[i]; s_layH[i] = s_layers.h[i]; if (!room(&s_lay[i], k * 4)) s_layOk = 0; }
      if (s_layOk) CtFieldSceneLayerWhole(scene, i, s_lay[i], s_lay[i] + k * 3);
    }
    if (!s_layOk) s_lost++;
    const long bad = s_layOk ? layersDiffer(&s_layers) : 0;
    if (bad && s_again++ < 8) printf("mapverify: f%d loc %03X: the layers' pictures, %ld px differ\n", frameNo, loc, bad);
    s_layPx += bad;
  }
  uint8_t* at[PLANES]; for (int p = 0; p < PLANES; p++) { int size; at[p] = (uint8_t*)planeOf(s_ref, n, p, &size); }
  const CtMapRow to = { at[0], at[1], at[2], at[3], at[4], at[5], at[6], at[7], at[8], NULL };
  long bad = 0; int first = -1;
  for (int b = 0; b < blocks; b++) {
    if (!c->done[b] || s_has[b]) continue;
    CtMapCanvasBlock(b, &to); s_has[b] = 1;
    const long d = blockDiffers(c, b, s_px); if (d && first < 0) first = b;
    bad += d;
  }
  if (bad && s_again++ < 8) printf("mapverify: f%d loc %03X: the canvas %dx%d, %ld px differ, the first in block %d\n", frameNo, loc, c->W, c->H, bad, first);
}
