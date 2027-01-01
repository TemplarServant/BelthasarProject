// host_present.c -- a frame shown: the picture, the pictures between two frames (a mod), the checks that redraw them, and F5's pictures.
#include "rom_tables.h"
#include "romview.h"
#include "SDL.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>
#include <time.h>
#include <math.h>
#include "scene.h"
#include "assets.h"
#include "ct_vm.h"
#include "field_vm.h"
#include "battle.h"
#include "settings.h"
#include "overlay.h"
#include "touchpad.h"
#include "launcher.h"
#include "present.h"
#include "motion.h"
#include "fieldnative.h"
#include "widext.h"
#include "tables/ow_gullmap.h"
#include "menu.h"
#include "field_cost.h"
#include "title_intro.h"
#include "title_pic.h"
#include "audio.h"
#include "seq_gwarp.h"
#include "seq_pic.h"
#include "obj_limits.h"
#include "seq_entry7.h"
#include "host_text.h"
#include "field_host.h"
#include "host_world.h"
#include "world_pic.h"
#include "field_canvas.h"
#include "battle_draw.h"
#include "scene_art.h"
#include "tables/ct_charbase.h"
#include "player.h"
#include "move.h"
#include "draw_list.h"
#include "tables/ct_ng_pan.h"
#include "world.h"
#include "tables/ow_era_placard.h"
#include "artmap.h"
#include "artpack.h"
#include "field_modes.h"
#include "field_window.h"
#include "field_hd.h"
#include "menu_sfx.h"
#include "plain_post.h"
#include "door_chest.h"
#include "timing_rule.h"
#include "field_caption.h"
#include "field_collide.h"
#include "field_wide.h"
#include "field_wide_rooms.h"
#include "field_sprite.h"
#include "field_tilecopy.h"
#include "field_load.h"
#include "field_battle.h"
#include "field_pad.h"
#include "menu_tilebuf.h"
#include "field_lock.h"
#include "field_main.h"
#include "field_menu.h"
#include "field_setup.h"
#include "field_tests.h"
#include "field_menuloop.h"
#include "field_worldloop.h"
#include "field_audioloop.h"
#include "field_bcompose.h"
#include "field_tall.h"
#include "field_frameloop.h"
#include "field_flow.h"
#include "field_wide_scenes.h"
#include "field_nmi.h"
#include "field_sound.h"
#include "field_scene.h"
#include "field_ram.h"
#include "battle_ram.h"
#include "menu_ram.h"
#include "world_ram.h"
#include "field_state.h"
#include "field_maphd.h"
#include "field_frames.h"
#include "field_fill.h"
#include "field_fight.h"
#include "field_snapshot.h"
#include "map_layers.h"
#include "tile_ids_check.h"
#include "crash_report.h"
#include "ct_need.h"
#include "exits.h"
#include "treasure.h"
#include "bank7f_ram.h"
#include "frame_phases.h"
#include "host_screen.h"
#include "game_frame.h"

// The title sequence's own picture (title_pic.h CtTitleIntroRenderEx): when a frame was the $C3 machine's, the host
// draws it itself at the options -- the mode-7 pendulum past the 256 columns (the widescreen), at k x, and between two
// frames with the matrix interpolated. g_hostTi is that frame's part; g_hostTiPrev the places the frame before it had.
const CtFrameTitle* g_hostTi;
// A sequence stage's picture between two frames (the frames between, a mod; seq_pic.h CtSeqPicBetween): the records of this
// frame and the one before, the stage's memories, and whether this frame's picture is one the drawer reproduces (it redrew
// it at t = 256 and got the frame, byte for byte -- else the frame is shown still, as before).
static CtSeqPicRec g_seqRecs[2]; static int g_seqRecIdx;
const CtSeqPic* g_hostSeqMem; static int g_hostSeqOk;
static uint8_t g_hostSeqBuf[FIELD_WMAX * CAMH * 3];
static uint8_t* g_hostSeqK; static size_t g_hostSeqKN;   // (the picture at k x, CtSeqPicBetweenK)
static const CtSeqPicRec* hostSeqPrev(void) { return &g_seqRecs[g_seqRecIdx ^ 1]; }   // (not valid when that present drew no stage)
static CtFrameTitleMove g_hostTiPrev; int g_hostTiPrevOk, g_hostTiChain;
// CT_TALL_NOTITLE (measurement): the title's taller picture with black bands, as before R6.
static int tallNoTitle(void) { static int v = -1; if (v < 0) v = getenv("CT_TALL_NOTITLE") ? 1 : 0; return v; }
void hostUploadPictureAt(CtPresenter* pr, const uint8_t* fb, int w, int t, int interp) {
  int k = g_hostInteractive ? CtSettingsGet()->renderScale : 1;
  if (k < 1) k = 1; if (k > 4) k = 4;
  if (interp && k == 1) k = 4;                     // (between two frames a whole pixel is too coarse a step)
  if (CtHdScale() > k) k = CtHdScale();            // (an art pack, a mod: a picture that can show its art)
  const int tallH = hostPicH() > CAMH && hostPicH() - CAMH <= CAMH && !tallNoTitle() ? hostPicH() : CAMH;
  if (g_hostTi && (k > 1 || hostWideW() > CAMW || t < 256 || tallH > CAMH)) {
    int W = hostWideW();
    size_t n = (size_t)W * k * tallH * k * 3;
    if (g_hostPicN < n) { free(g_hostPic); g_hostPic = (uint8_t*)malloc(n); g_hostPicN = g_hostPic ? n : 0; }
    if (g_hostPic) {                               // (the taller picture: the pendulum's plane past the top and bottom, R6)
      const int top = (tallH - CAMH) / 2;
      CtTitleIntroRenderTall(g_hostTi, g_hostTiPrevOk ? &g_hostTiPrev : NULL, t, g_hostPic, W, (W - CAMW) / 2, k, top, tallH - CAMH - top);
      if (tallH > CAMH) hostUploadWhole(pr, g_hostPic, W * k, tallH * k);   // (tallH k can be a multiple of 224: 448 lines)
      else hostUpload(pr, g_hostPic, W * k, CAMH * k);
      return;
    }
  }
  g_seqPicBetweenWhole = getenv("CT_SEQBETWEEN_WHOLE") != NULL;
  if (g_hostSeqOk && t < 256 && g_hostSeqMem && k > 1 && !g_seqPicBetweenWhole) {   // a stage's picture between its
    const int sw = CAMW + 2 * g_seqRecs[g_seqRecIdx].side, W = sw > hostWideW() ? sw : hostWideW(); //  two frames, its places
    size_t n = (size_t)W * k * CAMH * k * 3;                                                         //  k times finer
    if (g_hostSeqKN < (size_t)sw * k * CAMH * k * 3) {
      free(g_hostSeqK); g_hostSeqK = (uint8_t*)malloc((size_t)sw * k * CAMH * k * 3); g_hostSeqKN = g_hostSeqK ? (size_t)sw * k * CAMH * k * 3 : 0; }
    if (g_hostPicN < n) { free(g_hostPic); g_hostPic = (uint8_t*)malloc(n); g_hostPicN = g_hostPic ? n : 0; }
    if (g_hostPic && g_hostSeqK && CtSeqPicBetweenK(g_hostSeqMem, &g_seqRecs[g_seqRecIdx], hostSeqPrev(), t, k, g_hostSeqK)) {
      const int x0 = (W - sw) / 2 * k;                   // (pillarboxed as hostFitWidth does)
      if (W > sw) memset(g_hostPic, 0, n);
      for (int y = 0; y < CAMH * k; y++)
        memcpy(g_hostPic + ((size_t)y * W * k + x0) * 3, g_hostSeqK + (size_t)y * sw * k * 3, (size_t)sw * k * 3);
      hostUpload(pr, g_hostPic, W * k, CAMH * k);
      return;
    }
  }
  if (g_hostSeqOk && t < 256 && g_hostSeqMem &&     // (at 1x: whole pixels)
      CtSeqPicBetween(g_hostSeqMem, &g_seqRecs[g_seqRecIdx], hostSeqPrev(), t, g_hostSeqBuf)) {
    fb = g_hostSeqBuf; w = CAMW + 2 * g_seqRecs[g_seqRecIdx].side;
  }
  fb = hostFitWidth(fb, &w);
  CtMotFrame* const mcur = &g_motBuf[g_motIdx];
  if (mcur->hd && !mcur->hd->live) mcur->hd = NULL;                // (another pack since: its art is gone)
  const int hd = (mcur->hd || (mcur->map && mcur->valid)) && w == mcur->w;
  if (k == 1 && !hd) { hostUpload(pr, fb, w, CAMH); return; }
  size_t n = (size_t)w * k * CAMH * k * 3;
  if (g_hostPicN < n) { free(g_hostPic); g_hostPic = (uint8_t*)malloc(n); g_hostPicN = g_hostPic ? n : 0; }
  if (!g_hostPic) { hostUpload(pr, fb, w, CAMH); return; }
  // the frames between: natively where the frame allows it (fieldnative.c), else the reprojection
  // (between two frames, the newest one too: the continuous places trail the drawn ones, so t = 256 is theirs as well --
  //  not interpolating, the frame as drawn)
  const int noFrac = g_ctMotNoFrac; if (!interp) g_ctMotNoFrac = 1;
  if (!((t < 256 || interp) && !getenv("CT_NATIVE_OFF") && (CtFieldRasterNative(&g_motBuf[g_motIdx], &g_motBuf[g_motIdx ^ 1], fb, w, t, k, g_hostPic) ||
                                                           owRasterNative(&g_motBuf[g_motIdx], &g_motBuf[g_motIdx ^ 1], fb, w, t, k, g_hostPic))))
    CtMotRaster(&g_motBuf[g_motIdx], &g_motBuf[g_motIdx ^ 1], fb, w, t, k, g_hostPic);
  g_ctMotNoFrac = noFrac;
  hostUpload(pr, g_hostPic, w * k, CAMH * k);
}
void hostUploadPicture(CtPresenter* pr, const uint8_t* fb) { hostUploadPictureAt(pr, fb, CAMW, 256, 0); }
// CT_UPSHOTS=<prefix> (probe): the picture as uploaded, at the internal scale -- every CT_UPSHOTS_EVERY (60) presented
// frames a line `f<n> <w>x<h> <FNV-1a>` in <prefix>.txt, and the picture itself (raw like CT_SHOTS) at CT_UPSHOTS_AT's
// frames. At 4x a picture is 2.7 MB, so the hash is what a whole run is compared by (tools/port_ab.py --uploaded).
static void hostUpShot(int frameNo) {
  static const char* pre = (const char*)1; static const char* at; static int every; static FILE* out;
  if (pre == (const char*)1) {
    pre = getenv("CT_UPSHOTS"); at = getenv("CT_UPSHOTS_AT");
    every = getenv("CT_UPSHOTS_EVERY") ? atoi(getenv("CT_UPSHOTS_EVERY")) : 60;
    if (pre) { char p[600]; snprintf(p, sizeof p, "%s.txt", pre); out = fopen(p, "w"); }
  }
  if (!out || !g_hostLastUp) return;
  const size_t n = (size_t)g_hostLastUpW * g_hostLastUpH * 3;
  if (every > 0 && frameNo % every == 0) { fprintf(out, "f%d %dx%d %08X\n", frameNo, g_hostLastUpW, g_hostLastUpH, ctFnv32(g_hostLastUp, n)); fflush(out); }
  for (const char* q = at; q && *q; q = strchr(q, ','), q = q ? q + 1 : NULL)
    if (atoi(q) == frameNo) {
      char p[600]; snprintf(p, sizeof p, "%s_f%d.raw", pre, frameNo);
      FILE* f = fopen(p, "wb");
      if (f) { uint32_t wh[2] = { (uint32_t)g_hostLastUpW, (uint32_t)g_hostLastUpH }; fwrite(wh, 4, 2, f); fwrite(g_hostLastUp, 1, n, f); fclose(f); }
    }
}
// This frame's picture is the title machine's: the part it was drawn from, and the places of the one before it (if that
// frame drew it too).
void hostTitleDrew(const CtFrameTitle* ti) {
  static CtFrameTitleMove last; static int lastOk;
  if (!g_hostTiChain) lastOk = 0;                  // (the chain broke: the frame before drew no title)
  { static int lastMode = -1;                      // ...or another BG mode: the pendulum's mode 7 -> the logo's mode 2 --
    if (ti->mode != lastMode) lastOk = 0;          //   its BG1 scroll is another layer's, and a frame between drew the
    lastMode = ti->mode; }                         //   parked TRIGGER halfway onto the screen (a flash)
  g_hostTiPrev = last; g_hostTiPrevOk = lastOk;
  last = ti->at; lastOk = 1;
  g_hostTi = ti;
  if (getenv("CT_TITLEEX_CHECK")) {                // (check) the host's render at 1x, no shift, no motion == the ROM's picture
    static uint8_t a[CAMW * CAMH * 3], b[CAMW * CAMH * 3]; static long frames, bad, px;
    CtTitleIntroRender(ti, a, CAMW, CAMH); CtTitleIntroRenderEx(ti, NULL, 256, b, CAMW, 0, 1);
    long d = 0; for (int i = 0; i < CAMW * CAMH * 3; i += 3) if (memcmp(a + i, b + i, 3)) d++;
    frames++; if (d) { bad++; px += d; }
    if (frames % 200 == 0) printf("titleex: %ld frames, %ld differ (%ld px), mode %d\n", frames, bad, px, ti->mode);
  }
  if (getenv("CT_TITLEEX_TRACE")) {                // (probe) per title frame: its scroll, and the pixels the frame halfway to
    static int n; static uint8_t *cur, *half, *last; const int W = 398, k = 1;   //   it (t = 128) has that are in neither
    if (!cur) { cur = (uint8_t*)calloc((size_t)W * CAMH * 3, 1); half = (uint8_t*)malloc((size_t)W * CAMH * 3);   // this frame nor
                last = (uint8_t*)calloc((size_t)W * CAMH * 3, 1); }                                              // the one before
    long odd = 0, moved = 0;
    if (cur && half && last) {
      memcpy(last, cur, (size_t)W * CAMH * 3);
      CtTitleIntroRenderEx(ti, NULL, 256, cur, W, (W - CAMW) / 2, k);
      CtTitleIntroRenderEx(ti, g_hostTiPrevOk ? &g_hostTiPrev : NULL, 128, half, W, (W - CAMW) / 2, k);
      for (int i = 0; i < W * CAMH; i++) {
        int dc = memcmp(half + i * 3, cur + i * 3, 3) != 0, dl = memcmp(half + i * 3, last + i * 3, 3) != 0;
        if (dc && dl) odd++;
        if (memcmp(cur + i * 3, last + i * 3, 3)) moved++;
      }
    }
    printf("titletrace: %d mode %d bg1h %d bg1v %d tm %02X moved %ld half-odd %ld\n", n++, ti->mode, ti->at.bg1h, ti->at.bg1v, ti->tm, moved, odd); }
  if (getenv("CT_TITLEEX_BENCH")) {                // (probe) the host's render at 4x, 16:9 wide, between two frames: ms a render
    static uint8_t* big; static double ms[8]; static int n[8];
    const int W = 398, k = 4, md = ti->mode & 7;
    if (!big) big = (uint8_t*)malloc((size_t)W * k * CAMH * k * 3);
    double t0 = hostNowMs();
    if (big) CtTitleIntroRenderEx(ti, g_hostTiPrevOk ? &g_hostTiPrev : NULL, 128, big, W, (W - CAMW) / 2, k);
    ms[md] += hostNowMs() - t0; n[md]++;
    if (n[md] % 200 == 0) printf("titleex-bench: mode %d %.2f ms/render (%d renders)\n", md, ms[md] / n[md], n[md]);
  }
}
// The frames between (settings.h interpolate): the game keeps its 60 frames a second -- the logic, the sound, the pacing
// (hostPace) are untouched -- and the field's picture is presented at the screen's rate in between. Frame N's slot is the
// 16.7 ms from its due time; a present at fraction t of it shows the camera and every object t of the way from where
// frame N-1 had them to where N has them (CtMotRaster from the owners). That is one frame of delay: N is reached as
// N+1 is computed. Only where it can show anything: an interactive run, a screen faster than 60 Hz (or no vsync).
int hostRefreshHz(CtPresenter* pr) {
  static int hz = 60, age = 0;
  if (age-- <= 0) {                                // (re-read now and then: the window may move to another display)
    SDL_DisplayMode m; int d = SDL_GetWindowDisplayIndex(CtPresentWindow(pr));
    hz = (d >= 0 && SDL_GetCurrentDisplayMode(d, &m) == 0 && m.refresh_rate > 0) ? m.refresh_rate : 60;
    age = 120;
  }
  return hz;
}
int hostInterp(CtPresenter* pr) {
  const CtSettings* st = CtSettingsGet();
  if (!g_hostInteractive || g_noPace || !st->interpolate || getenv("CT_OVERLAY_SHOT")) return 0;
  return !st->vsync || hostRefreshHz(pr) > 61;
}
// CT_UPSHOTS_T=<0..256> (probe): each frame's picture is the one between it and the last at that moment, in a run with no
// frames between; -1: not asked for.
static int hostProbeAt(void) {
  static int t = -2;
  if (t == -2) { const char* v = getenv("CT_UPSHOTS_T"); t = v && *v ? atoi(v) : -1; if (t > 256) t = 256; }
  return t;
}
// Will frames between be asked of the frame being composed? (What draws them is kept only then.)
int hostBetween(CtPresenter* pr) { return hostInterp(pr) || hostProbeAt() >= 0 || getenv("CT_NATIVECHECK"); }
// CT_INTERP_TRACE=1: every 300 frames, the presents a frame got and the redraw's cost
static long g_interpPresents, g_interpFrames; static double g_interpMs;
// CT_MOTCHECK=1 (=2: every frame): the owners against the game itself. Each frame that moved is put back where the
// previous frame had everything (CtMotRaster at t = 0, 1x) and compared with the previous frame as the game composed it.
// What still differs is what the owners cannot explain: an animation's new pose, a tile that animated, a pixel whose
// owner is wrong. Printed at the exit beside the plain difference of the two frames.
static int g_motCheck = -1;
static long g_motChkFrames, g_motChkPlain, g_motChkReproj;
static uint8_t g_motPrevFb[FIELD_WMAX * CAMH * 3]; static int g_motPrevOk, g_motPrevW;
static void motCheckReport(void) {
  if (!g_motChkFrames) { printf("motion: no frame moved\n"); return; }
  printf("motion: %ld frames moved; pixels off the previous frame: plain %ld/frame, reprojected %ld/frame (%.1f%%)\n",
         g_motChkFrames, g_motChkPlain / g_motChkFrames, g_motChkReproj / g_motChkFrames,
         g_motChkPlain ? 100.0 * (double)g_motChkReproj / (double)g_motChkPlain : 0.0);
}
static void motCheck(const CtMotFrame* cur, const CtMotFrame* prev, const uint8_t* fb, int w, int frameNo) {
  if (g_motCheck < 0) { const char* e = getenv("CT_MOTCHECK"); g_motCheck = e && *e ? atoi(e) : 0; if (g_motCheck) atexit(motCheckReport); }
  if (!g_motCheck) return;
  static uint8_t back[FIELD_WMAX * CAMH * 3];
  if (g_motPrevOk && g_motPrevW == w && cur->valid && prev->valid) {
    g_ctMotNoFrac = 1; CtMotRaster(cur, prev, fb, w, 0, 1, back); g_ctMotNoFrac = 0;
    if (memcmp(back, fb, (size_t)w * CAMH * 3) ||       // something moved (or the frame CT_MOTDUMP names: a still frame
        (getenv("CT_MOTDUMP") && atoi(getenv("CT_MOTDUMP")) == frameNo)) {   //  still has frames between, a slow pan's)
      long plain = 0, rep = 0;
      for (int i = 0; i < w * CAMH; i++) {
        const uint8_t* p = g_motPrevFb + i * 3;
        if (memcmp(fb + i * 3, p, 3)) plain++;
        if (memcmp(back + i * 3, p, 3)) rep++;
      }
      g_motChkFrames++; g_motChkPlain += plain; g_motChkReproj += rep;
      { const char* dm = getenv("CT_MOTDUMP");      // CT_MOTDUMP=<frame>: build/_mot_{prev,cur,back,own}.ppm
        if (dm && atoi(dm) == frameNo) {
          const uint8_t* img[3] = { g_motPrevFb, fb, back }; const char* nm[4] = { "prev", "cur", "back", "own" };
          static uint8_t ownRgb[FIELD_WMAX * CAMH * 3];
          for (int i = 0; i < w * CAMH; i++) { int o = cur->own[i];
            ownRgb[i * 3] = (uint8_t)(o == CT_MOT_FIXED ? 255 : (o & CT_MOT_FRONT) ? 255 : 0);
            ownRgb[i * 3 + 1] = (uint8_t)(o == CT_MOT_BG1 ? 90 : o == CT_MOT_BG2 ? 150 : o == CT_MOT_BG3 ? 220 : (o == CT_MOT_BG1F || o == CT_MOT_BG2F || o == CT_MOT_BG3F || o == CT_MOT_BG3T) ? 255 : 0);
            ownRgb[i * 3 + 2] = (uint8_t)((o & 0x7F) >= CT_MOT_SPR ? 80 + (o & 0x7F) * 8 : (o == CT_MOT_CAPB || o == CT_MOT_CAPF) ? 255 : 0); }
          for (int k = 0; k < 4; k++) { char path[64]; snprintf(path, sizeof path, "build/_mot_%s.ppm", nm[k]);
            FILE* pf = fopen(path, "wb"); if (!pf) continue;
            fprintf(pf, "P6\n%d %d\n255\n", w, CAMH); fwrite(k < 3 ? img[k] : ownRgb, 1, (size_t)w * CAMH * 3, pf); fclose(pf); }
          static uint8_t big[FIELD_WMAX * 4 * CAMH * 4 * 3];   // ...and the frames between at 4x: _mot_t000.ppm .. _mot_t256.ppm
          int step = getenv("CT_MOTDUMP_STEP") ? atoi(getenv("CT_MOTDUMP_STEP")) : 64; if (step < 1) step = 64;   // (every t-th)
          for (int t = 0; t <= 256; t = t < 256 && t + step > 256 ? 256 : t + step) { char path[64]; snprintf(path, sizeof path, "build/_mot_t%03d.ppm", t);
            if (!(CtFieldRasterNative(cur, prev, fb, w, t, 4, big) || owRasterNative(cur, prev, fb, w, t, 4, big))) CtMotRaster(cur, prev, fb, w, t, 4, big);
            FILE* pf = fopen(path, "wb"); if (!pf) continue;
            fprintf(pf, "P6\n%d %d\n255\n", w * 4, CAMH * 4); fwrite(big, 1, (size_t)w * 4 * CAMH * 4 * 3, pf); fclose(pf); } } }
      if (g_motCheck > 1) printf("motion: f%d cam (%d,%d) %d objects: plain %ld, reprojected %ld\n", frameNo,
                                 cur->camX - prev->camX, cur->camY - prev->camY, cur->nspr, plain, rep);
      if (g_motCheck > 2) printf("motion:   cam %d,%d -> %d,%d o2 %d,%d -> %d,%d o3 %d,%d -> %d,%d bg3 %d,%d -> %d,%d\n",
                                 prev->camX, prev->camY, cur->camX, cur->camY, prev->o2x, prev->o2y, cur->o2x, cur->o2y,
                                 prev->o3x, prev->o3y, cur->o3x, cur->o3y, prev->bg3X, prev->bg3Y, cur->bg3X, cur->bg3Y);
      if (g_motCheck > 3) { printf("motion:   q cam %.3f,%.3f spr", cur->qcx, cur->qcy);
                            for (int i = 0; i < cur->nspr && i < 12; i++) printf(" %d@%d,%d(%.3f,%.3f)", cur->sprKey[i], cur->sprX[i], cur->sprY[i], cur->qsx[i], cur->qsy[i]); printf("\n"); }
    }
  }
  memcpy(g_motPrevFb, fb, (size_t)w * CAMH * 3); g_motPrevOk = 1; g_motPrevW = w;
}
// CT_MOTSTILL=1 (probe): each frame redrawn from its own owners with nothing moved must be the frame itself -- a sprite put
// back over what covers it, or the reverse, shows here. Printed: the frames and pixels that differ, and of the sprites'
// covered pixels how many lie under BG3's front levels. And of the pixels a sprite is seen through (mixed under the map's own,
// OBJ on both screens), how many are at a level that would hide it as it moves: none.
// And an object the frame's list holds at two places (motion.h CtMotSprite): none.
static struct { long frames, off, px, whole, under[2], sprites, veil[2], two; int first; } g_motStill;
static void motStillReport(void) {
  printf("motstill: %ld frames, %ld differ (first %d), %ld pixels (%ld by the whole loop); sprite pixels %ld, under BG3's front %ld, under BG3 over all %ld\n",
         g_motStill.frames, g_motStill.off, g_motStill.first, g_motStill.px, g_motStill.whole, g_motStill.sprites, g_motStill.under[0], g_motStill.under[1]);
  printf("motstill: %ld of %ld pixels a sprite is seen through would hide it\n", g_motStill.veil[0], g_motStill.veil[1]);
  printf("motstill: %ld frames hold an object at two places\n", g_motStill.two);
}
static void motStillCheck(const CtMotFrame* cur, const uint8_t* fb, int w, int frameNo) {
  static int on = -1;
  if (on < 0 && (on = getenv("CT_MOTSTILL") != NULL) != 0) { g_motStill.first = -1; atexit(motStillReport); }
  if (!on || !cur->valid || cur->w != w) return;
  static uint8_t out[FIELD_WMAX * CAMH * 3];
  long off[2] = { 0, 0 };
  for (int e = 0; e < 2; e++) {
    g_ctMotNoFrac = 1; g_ctMotAll = e + 1; CtMotRaster(cur, cur, fb, w, 0, 1, out); g_ctMotNoFrac = g_ctMotAll = 0;
    for (size_t i = 0; i < (size_t)w * CAMH; i++) off[e] += memcmp(out + i * 3, fb + i * 3, 3) != 0;
  }
  if (g_objSubBoth && cur->scene < 0x10000)      // (a room: neither the overworld nor a fight leaves the field's levels)
    for (size_t i = 0; i < (size_t)w * CAMH; i++) {
      if (!g_objSubMask[i] || g_objSubTop[i] > 2 || cur->own[i] == CT_MOT_FIXED || (cur->own[i] & 0x7F) >= CT_MOT_SPR) continue;
      const int o = cur->own[i];
      g_motStill.veil[1]++; g_motStill.veil[0] += o == CT_MOT_BG1F || o == CT_MOT_BG2F || o == CT_MOT_BG3F || o == CT_MOT_BG3T;
    }
  for (int i = 1, two = 0; i < cur->nspr && !two; i++) {
    int j = 0; while (cur->sprKey[j] != cur->sprKey[i]) j++;
    two = cur->sprX[j] != cur->sprX[i] || cur->sprY[j] != cur->sprY[i];
    if (two && g_motStill.two++ < 8) printf("motstill: f%d scene %X object %X at %d,%d and at %d,%d\n", frameNo, cur->scene, cur->sprKey[i],
                                            cur->sprX[j], cur->sprY[j], cur->sprX[i], cur->sprY[i]);
  }
  g_motStill.frames++; g_motStill.px += off[0]; g_motStill.whole += off[1]; g_motStill.sprites += cur->nspx;
  static int said = -1;
  if (off[0] || off[1]) {
    if (!g_motStill.off++) g_motStill.first = frameNo;
    if (said != cur->scene) printf("motstill: f%d scene %X differs, %ld pixels\n", frameNo, said = cur->scene, off[0]);
  }
  for (int n = 0; n < cur->nspx; n++) {
    const int o = cur->own[(size_t)cur->spx[n].y * w + cur->spx[n].x];
    if (o == CT_MOT_BG3F) g_motStill.under[0]++; else if (o == CT_MOT_BG3T) g_motStill.under[1]++;
  }
}
// Present this frame's picture (`w` wide: 256, or the widescreen field's), `motion` = its owners were recorded.
const uint8_t* g_lastShown; int g_lastShownW = CAMW;   // the frame last presented (the probe redraws it)
// F5's pictures (debug): ct_debug_NNN_frame.ppm = the frame the game composed (1x), ct_debug_NNN_screen.ppm = what was on
// the screen (the internal scale's picture or a frame between, when a mod draws one), and one line in ct_debug_log.txt with
// the two motion frames the screen's picture was drawn from -- so a picture the F5 state does not bring back (the
// presenter's, outside the WRAM and the VM) can still be read.
void hostDebugPictures(int n) {
  char p[64];
  if (g_lastShown) { snprintf(p, sizeof p, "ct_debug_%03d_frame.ppm", n); FILE* f = fopen(p, "wb");
    if (f) { fprintf(f, "P6 %d %d 255 ", g_lastShownW, CAMH); fwrite(g_lastShown, 1, (size_t)g_lastShownW * CAMH * 3, f); fclose(f); } }
  if (g_hostLastUp) { snprintf(p, sizeof p, "ct_debug_%03d_screen.ppm", n); FILE* f = fopen(p, "wb");
    if (f) { fprintf(f, "P6 %d %d 255 ", g_hostLastUpW, g_hostLastUpH); fwrite(g_hostLastUp, 1, (size_t)g_hostLastUpW * g_hostLastUpH * 3, f); fclose(f); } }
  FILE* lf = fopen("ct_debug_log.txt", "a");
  if (!lf) return;
  for (int i = 0; i < 2; i++) { const CtMotFrame* m = &g_motBuf[i];
    fprintf(lf, "     motion[%d]%s valid %d scene %X cam (%d,%d) o2 (%d,%d) o3 (%d,%d) native %d own[0] %02X\n", i,
            i == g_motIdx ? " (next)" : "", m->valid, m->scene, m->camX, m->camY, m->o2x, m->o2y, m->o3x, m->o3y,
            m->native != NULL, m->own[0]); }
  fprintf(lf, "     screen %dx%d settings: render_scale %d interpolation %d\n", g_hostLastUpW, g_hostLastUpH,
          CtSettingsGet()->renderScale, CtSettingsGet()->interpolate);
  fclose(lf);
}
int g_presentFrame0 = 0;                   // the first present's number: the main loop's first frame (the attract
                                                  //   vehicle's -27), so the probes below name the frames as CT_SHOTS does
// This present's frame as a stage's picture: is it the one the stage's compositor recorded (CtSeqPicBetween at t = 256 gives
// the frame shown)? CT_SEQBETWEENCHECK=1 (check; =2 lists the frames): the same question on every stage frame of a headless
// run, and what the drawer does between -- at exit, `seqbetween: N stage frames, D differ at t=256; M moved between (K of
// them back on the previous frame at t=0); lines still S, moved V, past the reach C`.
static int g_seqChk = -1; static long g_seqChkN, g_seqChkBad, g_seqChkMoved, g_seqChkBack;
static long g_seqChkKBad, g_seqChkKFiner, g_seqChkKPics;   // (the same at 4x: CtSeqPicBetweenK)
static long g_seqChkM7Finer;                               // (mode 7's centre and scroll finer than a step at t = 128)
static long g_seqChkFix;                                   // (the fixed colour part of the way at t = 128)
static void hostSeqReport(void) {
  printf("seqbetween: %ld stage frames, %ld differ at t=256; %ld moved between (%ld of them back on the previous frame at t=0); "
         "lines still %ld, moved %ld, past the reach %ld\n", g_seqChkN, g_seqChkBad, g_seqChkMoved, g_seqChkBack,
         g_seqPicBetweenStat[0], g_seqPicBetweenStat[1], g_seqPicBetweenStat[2]);
  printf("seqbetween at 4x: %ld differ at t=256 from the frame's pixels 4 x 4; %ld of the moved finer than a pixel at t=128 "
         "(%ld whole-pixel pictures drawn for them)\n", g_seqChkKBad, g_seqChkKFiner, g_seqChkKPics);
  printf("seqbetween mode 7: %ld of the moved drawn otherwise at t=128 with the centre and scroll finer than a step\n", g_seqChkM7Finer);
  printf("seqbetween fixed colour: %ld of the moved drawn otherwise at t=128 with the fixed colour part of the way\n", g_seqChkFix);
}
// (the check's) does the 4x picture `k4` hold, pixel for pixel, the 1x picture `one` (w x CAMH) each 4 x 4?
static int hostSeqIs4x(const uint8_t* k4, const uint8_t* one, int w) {
  for (int y = 0; y < CAMH * 4; y++)
    for (int x = 0; x < w * 4; x++)
      if (memcmp(k4 + ((size_t)y * w * 4 + x) * 3, one + ((size_t)(y >> 2) * w + (x >> 2)) * 3, 3)) return 0;
  return 1;
}
static void hostSeqFrame(const CtMotFrame* cur, const uint8_t* fb, int w, int interp, int frameNo) {
  static uint8_t prevFb[FIELD_WMAX * CAMH * 3]; static int prevW; static long presentNo, prevNo = -9;
  presentNo++;
  if (g_seqChk < 0) { g_seqChk = getenv("CT_SEQBETWEENCHECK") ? atoi(getenv("CT_SEQBETWEENCHECK")) : 0; if (g_seqChk) atexit(hostSeqReport); }
  const CtSeqPicRec* rc = &g_seqRecs[g_seqRecIdx];
  g_hostSeqOk = 0;
  g_seqPicBetweenWhole = getenv("CT_SEQBETWEEN_WHOLE") != NULL;
  if (!(interp || g_seqChk) || cur->valid || g_hostTi || !g_hostSeqMem || !rc->valid || w != CAMW + 2 * rc->side) return;
  long stat[3]; memcpy(stat, g_seqPicBetweenStat, sizeof stat);
  if (!CtSeqPicBetween(g_hostSeqMem, rc, hostSeqPrev(), 256, g_hostSeqBuf)) return;
  g_hostSeqOk = !memcmp(g_hostSeqBuf, fb, (size_t)w * CAMH * 3);
  memcpy(g_seqPicBetweenStat, stat, sizeof stat);
  if (!g_seqChk) return;
  g_seqChkN++; if (!g_hostSeqOk) g_seqChkBad++;
  static uint8_t* k4; if (!k4) k4 = (uint8_t*)malloc((size_t)FIELD_WMAX * 4 * CAMH * 4 * 3);
  { long st[3]; memcpy(st, g_seqPicBetweenStat, sizeof st);
    if (k4 && g_hostSeqOk && CtSeqPicBetweenK(g_hostSeqMem, rc, hostSeqPrev(), 256, 4, k4) && !hostSeqIs4x(k4, fb, w)) g_seqChkKBad++;
    memcpy(g_seqPicBetweenStat, st, sizeof st); }
  if (!g_hostSeqOk && g_seqChk > 1) printf("seqbetween: f%d differs at t=256\n", frameNo);
  if (g_hostSeqOk && hostSeqPrev()->valid) {
    static uint8_t half[FIELD_WMAX * CAMH * 3];
    CtSeqPicBetween(g_hostSeqMem, rc, hostSeqPrev(), 128, half);
    if (memcmp(half, fb, (size_t)w * CAMH * 3)) {
      g_seqChkMoved++;
      { long st[3]; memcpy(st, g_seqPicBetweenStat, sizeof st);
        static uint8_t whole[FIELD_WMAX * CAMH * 3];
        const int wh = g_seqPicBetweenWhole; g_seqPicBetweenWhole = 1;
        if (CtSeqPicBetween(g_hostSeqMem, rc, hostSeqPrev(), 128, whole) && memcmp(whole, half, (size_t)w * CAMH * 3)) g_seqChkM7Finer++;
        g_seqPicBetweenWhole = wh;
        g_seqPicBetweenFixStill = 1;
        if (CtSeqPicBetween(g_hostSeqMem, rc, hostSeqPrev(), 128, whole) && memcmp(whole, half, (size_t)w * CAMH * 3)) g_seqChkFix++;
        g_seqPicBetweenFixStill = 0;
        if (k4 && CtSeqPicBetweenK(g_hostSeqMem, rc, hostSeqPrev(), 128, 4, k4) && !hostSeqIs4x(k4, half, w)) {
          g_seqChkKFiner++; g_seqChkKPics += g_seqPicBetweenPics; }
        memcpy(g_seqPicBetweenStat, st, sizeof st); }
      memcpy(stat, g_seqPicBetweenStat, sizeof stat);
      CtSeqPicBetween(g_hostSeqMem, rc, hostSeqPrev(), 0, half);
      memcpy(g_seqPicBetweenStat, stat, sizeof stat);
      int back = prevNo == presentNo - 1 && prevW == w && !memcmp(half, prevFb, (size_t)w * CAMH * 3);
      if (back) g_seqChkBack++;
      if (g_seqChk > 1) printf("seqbetween: f%d moved between%s\n", frameNo, back ? ", t=0 is the previous frame" : "");
      { const char* d = getenv("CT_SEQBETWEEN_DUMP");            // (probe) <prefix>@<frame>: that frame's t = 0, 128 and the frame
        if (d && strchr(d, '@') && atoi(strchr(d, '@') + 1) == frameNo) {
          for (int q = 0; q < 3; q++) {
            char path[600]; snprintf(path, sizeof path, "%.*s_t%d.ppm", (int)(strchr(d, '@') - d), d, q * 128);
            if (q < 2) CtSeqPicBetween(g_hostSeqMem, rc, hostSeqPrev(), q * 128, half);
            FILE* pf = fopen(path, "wb");
            if (pf) { fprintf(pf, "P6 %d %d 255 ", w, CAMH); fwrite(q < 2 ? half : fb, 1, (size_t)w * CAMH * 3, pf); fclose(pf); } }
          if (k4 && CtSeqPicBetweenK(g_hostSeqMem, rc, hostSeqPrev(), 128, 4, k4)) {   // (...and t = 128 at 4x)
            char path[600]; snprintf(path, sizeof path, "%.*s_k4_t128.ppm", (int)(strchr(d, '@') - d), d);
            FILE* pf = fopen(path, "wb");
            if (pf) { fprintf(pf, "P6 %d %d 255 ", w * 4, CAMH * 4); fwrite(k4, 1, (size_t)w * 4 * CAMH * 4 * 3, pf); fclose(pf); } }
          memcpy(g_seqPicBetweenStat, stat, sizeof stat); } }
    }
  }
  memcpy(prevFb, fb, (size_t)w * CAMH * 3); prevW = w; prevNo = presentNo;
}
// ...and the next frame's record: the other one, empty until a stage draws into it.
static void hostSeqNext(int interp) {
  g_seqRecIdx ^= 1; g_seqRecs[g_seqRecIdx].valid = 0;
  g_seqPicRec = (interp || g_seqChk > 0) ? &g_seqRecs[g_seqRecIdx] : NULL;
}
// The frame is presented: the next one records into the other buffers. (This one's replaced figures stay until then: the
// F1 overlay shows the same picture again.)
static void hostFrameDone(int interp) {
  g_motIdx ^= 1;
  hostSeqNext(interp);
}
// The Start pause and the frames between (a mod): the continuous places trail the drawn ones and would go on to them for a few
// frames. From the pause's second frame on they stay where its first had them; CtMotFit goes on from there after it.
int g_hostPaused;
static int hostPauseHold(CtMotFrame* cur, const CtMotFrame* prev) {
  static int was; const int hold = g_hostPaused && was && cur->valid && prev->valid && cur->nspr == prev->nspr && cur->scene == prev->scene;
  was = g_hostPaused;
  if (!hold) return 0;
  cur->qFrac = prev->qFrac;
  cur->q2x = prev->q2x; cur->q2y = prev->q2y; cur->q3x = prev->q3x; cur->q3y = prev->q3y; cur->qbx = prev->qbx; cur->qby = prev->qby;
  cur->qcx = prev->qcx; cur->qcy = prev->qcy;
  memcpy(cur->qsx, prev->qsx, sizeof cur->qsx); memcpy(cur->qsy, prev->qsy, sizeof cur->qsy);
  return 1;
}
void hostPresentMot(CtPresenter* pr, const uint8_t* fb, int w, int motion) {
  static int frameNo = INT_MIN;
  if (frameNo == INT_MIN) frameNo = g_presentFrame0;
  g_lastShown = fb; g_lastShownW = w;
  g_tallCur = g_tallNext; g_tallNext = 0;          // (the field's extra lines go with its picture, and only with it)
  { static const char* ws = (const char*)1; static int wsEvery = 0, wsFrom = 0;   // CT_WIDESHOTS=<prefix> (probe): every
    if (ws == (const char*)1) { ws = getenv("CT_WIDESHOTS");                     //   CT_WIDESHOTS_EVERY (60) presented frames
      wsEvery = getenv("CT_WIDESHOTS_EVERY") ? atoi(getenv("CT_WIDESHOTS_EVERY")) : 60;   // from CT_WIDESHOTS_FROM, the
      wsFrom = getenv("CT_WIDESHOTS_FROM") ? atoi(getenv("CT_WIDESHOTS_FROM")) : 0; }    //   picture as presented (its
    if (ws && wsEvery > 0 && frameNo >= wsFrom && (frameNo - wsFrom) % wsEvery == 0) {    //   width), raw like CT_SHOTS
      char path[600]; snprintf(path, sizeof path, "%s_f%d.raw", ws, frameNo);
      FILE* f = fopen(path, "wb");
      if (f) { int ph = CAMH; const uint8_t* pp = hostPadH(fb, w, &ph);   // (at the picture's own height: the display's)
               uint32_t wh[2] = { (uint32_t)w, (uint32_t)ph }; fwrite(wh, 4, 2, f); fwrite(pp, 1, (size_t)w * ph * 3, f); fclose(f); } } }
  { static int pt = -1; if (pt < 0) pt = getenv("CT_PRESENTTRACE") ? 1 : 0;   // CT_PRESENTTRACE=1: each present's number
    if (pt) printf("present: f%d w%d motion %d title %d\n", frameNo, w, motion, g_hostTi != NULL); }
  CtMotFrame* cur = &g_motBuf[g_motIdx];
  if (!motion || cur->w != w) cur->valid = 0;
  if (!hostPauseHold(cur, &g_motBuf[g_motIdx ^ 1])) CtMotFit(cur);   // the self-scrolling layers' continuous offsets
  CtMotKeep(cur, fb);
  { static int nc = -1; static long ncFrames, ncBad, ncPx; static int ncDumped;   // CT_NATIVECHECK=1 (check): the native
    static int ncFrom;                                                         //   drawer at t = 256, 1x == the frame
    if (nc < 0) { const char* e = getenv("CT_NATIVECHECK"); nc = e != NULL; e = e ? strchr(e, '@') : NULL; ncFrom = e ? atoi(e + 1) : 0; }
    const int ncOn = nc && frameNo >= ncFrom;      // (1@N: from the present N on)
    static uint8_t nb[FIELD_WMAX * CAMH * 3];
    { static int cen = -1; if (cen < 0) cen = getenv("CT_NATIVE_CENSUS") ? 1 : 0;   // (probe) how each frame's in-betweens
      if (cen) {                                                                     //   would be drawn, per scene, at exit
        enum { CEN_N = 64 }; static int sc[CEN_N], cnt[CEN_N][4], ns; static int armed;
        int kind = !cur->valid ? 3 : cur->native ? 0 : cur->owNative ? 1 : 2;
        { static int runK = -1, runFrom; int k2 = kind == 3 && g_hostTi ? 4 : kind;   // ...and the runs of frames of a kind
          if (k2 != runK) { if (runK >= 0 && frameNo - runFrom >= 8) printf("native-census-run: f%d-f%d %s\n", runFrom, frameNo - 1,
                              runK == 0 ? "field" : runK == 1 ? "overworld" : runK == 2 ? "reprojected" : runK == 3 ? "still" : "sequence");
                            runK = k2; runFrom = frameNo; } }
        int key = cur->valid ? cur->scene : -1, j = 0;
        while (j < ns && sc[j] != key) j++;
        if (j == ns && ns < CEN_N) sc[ns++] = key;
        if (j < CEN_N) cnt[j][kind]++;
        if (!armed) { armed = 1; }
        if (frameNo % 1000 == 999) { for (int q = 0; q < ns; q++)
            printf("native-census: f%d scene %X field %d overworld %d reprojected %d still %d\n", frameNo, sc[q], cnt[q][0], cnt[q][1], cnt[q][2], cnt[q][3]);
          memset(cnt, 0, sizeof cnt); ns = 0; } } }
    if (getenv("CT_NATIVE_BENCH") && cur->valid) {   // (probe) a frame between at 4x, ms a draw, field and overworld apart
      static uint8_t* big; static double ms[4]; static long n[4];
      if (!big) big = (uint8_t*)malloc((size_t)FIELD_WMAX * 4 * CAMH * 4 * 3);
      double t0 = hostNowMs(); int kind = -1;
      if (big && cur->native && CtFieldRasterNative(cur, &g_motBuf[g_motIdx ^ 1], fb, w, 128, 4, big)) kind = 0;
      else if (big && cur->owNative && owRasterNative(cur, &g_motBuf[g_motIdx ^ 1], fb, w, 128, 4, big)) kind = 1;
      else if (big && cur->scene == CT_MOT_FIGHT) { kind = cur->arena.row ? 3 : 2; CtMotRaster(cur, &g_motBuf[g_motIdx ^ 1], fb, w, 128, 4, big); }
      if (kind >= 0) { ms[kind] += hostNowMs() - t0;
        if (++n[kind] % 200 == 0) printf("native-bench: %s %d wide, %.2f ms a draw (%ld draws)\n", ((const char*[]){ "field", "overworld", "fight, its arena still", "fight, its arena's layers" })[kind], w, ms[kind] / n[kind], n[kind]); }
    }
    if (ncOn) g_ctMotNoFrac = 1;                    // (the drawers' own fidelity: the frame's whole places, no continuous ones)
    if (ncOn && cur->valid && !cur->native && cur->owNative && owRasterNative(cur, &g_motBuf[g_motIdx ^ 1], fb, w, 256, 1, nb)) {
      static long owFrames, owBad, owPx;              // (the overworld's, apart: the field's line keeps its own count)
      long d = 0; for (int i = 0; i < w * CAMH; i++) if (memcmp(nb + i * 3, fb + i * 3, 3)) d++;
      owFrames++; if (d) { owBad++; owPx += d; }
      if (d && getenv("CT_NATIVECHECK")[0] == '2') printf("nativediff-ow: f%d scene %X px %ld\n", frameNo, cur->scene, d);
      if (d && owBad == 1) { FILE* pf = fopen("build/_native_ow_mine.ppm", "wb");
        if (pf) { fprintf(pf, "P6 %d %d 255 ", w, CAMH); fwrite(nb, 1, (size_t)w * CAMH * 3, pf); fclose(pf); }
        pf = fopen("build/_native_ow_fb.ppm", "wb");
        if (pf) { fprintf(pf, "P6 %d %d 255 ", w, CAMH); fwrite(fb, 1, (size_t)w * CAMH * 3, pf); fclose(pf); } }
      if (owFrames % 100 == 0) printf("nativecheck-ow: %ld frames, %ld differ, %ld px\n", owFrames, owBad, owPx);
    }
    if (ncOn && cur->valid && cur->scene == CT_MOT_FIGHT) {   // (a fight: its arena drawn from the layers at their own places)
      static long fights, drawn, bad, off; long d = 0; const int o[4] = { cur->o2x, cur->o2y, cur->o3x, cur->o3y };
      fights++; drawn += cur->arena.row != NULL;
      for (int y = 0; y < CAMH && cur->arena.row; y++) {
        cur->arena.row(cur->arena.from, cur->arena.x, cur->arena.y + y, w, o, nb);
        for (int x = 0, i = y * w; x < w; x++, i++)
          if ((cur->own[i] == CT_MOT_BG1 || cur->own[i] == CT_MOT_BG1F) && memcmp(nb + x * 3, fb + i * 3, 3)) d++;
      }
      bad += d != 0; off += d;
      if (d && getenv("CT_NATIVECHECK")[0] == '2') printf("nativediff-fight: f%d px %ld\n", frameNo, d);
      if (fights % 100 == 0) printf("nativecheck-fight: %ld frames, %ld with the arena's layers, %ld differ, %ld px\n", fights, drawn, bad, off);
    }
    if (ncOn && cur->valid && cur->native && CtFieldRasterNative(cur, &g_motBuf[g_motIdx ^ 1], fb, w, 256, 1, nb)) {
      long d = 0; for (int i = 0; i < w * CAMH; i++) if (memcmp(nb + i * 3, fb + i * 3, 3)) d++;
      ncFrames++; if (d) { ncBad++; ncPx += d; }
      if (cur->nativeFx) {                             // (the frames with the iris / colour window / caption plane, apart too)
        static long fxFrames, fxBad, fxPx; const CtFieldNativeFx* fx = (const CtFieldNativeFx*)cur->nativeFx;
        fxFrames++; if (d) { fxBad++; fxPx += d; }
        if (fxFrames % 100 == 0) printf("nativecheck-fx: %ld frames (iris %d bg3 %d colour %d caption %d sprites %d now), %ld differ, %ld px\n",
                                        fxFrames, fx->irisOn, fx->bg3M != NULL, fx->colOn, fx->capOn, fx->objMath, fxBad, fxPx); }
      if (d && nc && getenv("CT_NATIVECHECK")[0] == '2') printf("nativediff: f%d scene %X px %ld\n", frameNo, cur->scene, d);
      { const char* ds = getenv("CT_NATIVEDUMP_SCENE"); if (ds && (int)strtol(ds, NULL, 16) != cur->scene) d = d ? -d : 0; }
      if (d > 0 && !ncDumped && ncBad >= 1) { ncDumped = 1;
        FILE* pf = fopen("build/_native_mine.ppm", "wb"); if (pf) { fprintf(pf, "P6 %d %d 255 ", w, CAMH); fwrite(nb, 1, (size_t)w * CAMH * 3, pf); fclose(pf); }
        pf = fopen("build/_native_fb.ppm", "wb"); if (pf) { fprintf(pf, "P6 %d %d 255 ", w, CAMH); fwrite(fb, 1, (size_t)w * CAMH * 3, pf); fclose(pf); }
        printf("nativecheck: first mismatch at present %d scene %X: %ld px\n", frameNo, cur->scene, d);
        for (int i = 0, shown = 0; i < w * CAMH && shown < 4; i++) if (memcmp(nb + i * 3, fb + i * 3, 3)) {   // (what was there)
          int x = i % w, y = i / w; shown++;
          printf("nativecheck:   px (%d,%d) own %02X mine %d,%d,%d fb %d,%d,%d; its sprite pixels:", x, y, cur->own[i],
                 nb[i * 3], nb[i * 3 + 1], nb[i * 3 + 2], fb[i * 3], fb[i * 3 + 1], fb[i * 3 + 2]);
          for (int n = 0; n < cur->nspx; n++) if (cur->spx[n].x == x && cur->spx[n].y == y)
            printf(" [#%d own %02X hole %d %d,%d,%d]", n, cur->spx[n].own, cur->spx[n].hole, cur->spx[n].r, cur->spx[n].g, cur->spx[n].b);
          printf("\n"); }
        if (cur->native) { const CtSceneLayers* L = (const CtSceneLayers*)cur->native;
          printf("nativecheck:   cam %d,%d o2 %d,%d o3 %d,%d main %X sub %X blend %X subop %d half %d sizes", cur->camX, cur->camY,
                 cur->o2x, cur->o2y, cur->o3x, cur->o3y, L->mainT, L->subT, L->blendEn, L->subOp, L->half);
          for (int i = 0; i < 6; i++) printf(" %dx%d", L->w[i], L->h[i]);
          printf("\n"); } }
      if (ncFrames % 500 == 0) printf("nativecheck: %ld frames, %ld differ, %ld px\n", ncFrames, ncBad, ncPx);
    }
    if (ncOn) g_ctMotNoFrac = 0; }
  motStillCheck(cur, fb, w, frameNo);
  motCheck(cur, &g_motBuf[g_motIdx ^ 1], fb, w, frameNo++);
  { CtHdFrame* hd = CtHdGet(); cur->hd = hd && hd->on && !hd->ref && cur->valid ? hd : NULL; if (hd) hd->on = 0; }
  int interp = hostInterp(pr), presents = 0;
  hostSeqFrame(cur, fb, w, interp, frameNo - 1);
  if (g_hostSkipPresent) { g_hostPresentSkips++; { const int at = hostProbeAt(); hostUploadPictureAt(pr, fb, w, at < 0 ? 256 : at, at >= 0); } hostUpShot(frameNo - 1); hostFrameDone(interp); return; }
  if (getenv("CT_INTERP_TRACE") && atoi(getenv("CT_INTERP_TRACE")) > 1)
    fprintf(stderr, "interp: f%d valid %d t0 %.0f slot+%.1f ms\n", frameNo, cur->valid, g_hostT0,
            g_hostT0 >= 0 ? hostNowMs() - (g_hostT0 + (double)g_hostFrames * HOST_FRAME_MS) : 0.0);
  if (interp && (cur->valid || g_hostTi || g_hostSeqOk) && g_hostT0 >= 0) {
    const CtSettings* st = CtSettingsGet();
    double slot = g_hostT0 + (double)g_hostFrames * HOST_FRAME_MS;   // this frame's due time (hostPace's)
    double cost = 0.0;                             // (the last frame between's draw and present)
    for (;;) {
      double t0 = hostNowMs(), tt = (t0 - slot) / HOST_FRAME_MS;
      if (tt >= 1.0 || (presents && tt > 1.0 - 60.0 / hostRefreshHz(pr) && st->vsync)) break;
      // Not one that would end past the slot: its overrun starts the next frame late, and in a room whose own work is
      // near the frame (Death Peak) every frame then ran late (issue #66).
      if (presents && t0 + cost > slot + HOST_FRAME_MS) break;
      hostUploadPictureAt(pr, fb, w, tt <= 0 ? 0 : (int)(tt * 256.0), 1);
      g_interpMs += hostNowMs() - t0;
      hostDrawPicture(pr); hostSwap(pr); presents++;
      cost = hostNowMs() - t0;
      if (!st->vsync) SDL_Delay(1);
    }
  }
  if (!presents) { const int at = hostProbeAt();
    hostUploadPictureAt(pr, fb, w, at < 0 ? 256 : at, at < 0 ? interp : 1); hostDrawPicture(pr); hostSwap(pr); presents = 1; }
  g_interpPresents += presents;
  if (++g_interpFrames % 300 == 0 && getenv("CT_INTERP_TRACE")) {
    fprintf(stderr, "interp: %.2f presents/frame, redraw %.2f ms/present (%d Hz, interp %d)\n",
            (double)g_interpPresents / 300.0, g_interpMs / (double)g_interpPresents, hostRefreshHz(pr), interp);
    g_interpPresents = 0; g_interpMs = 0; }
  hostUpShot(frameNo - 1);
  hostFrameDone(interp);
}

// The picture on the window, and a stage's end.
void framePresent(FieldMain* fm) {
  { const uint8_t* shown = fm->fb; int shownW = CAMW;
    if (fm->view.w > CAMW && !stageHasPicture(fm)) {   // the widescreen: its sides around the finished view
      fieldWideAssemble(g_wide, g_wfb, fm->fb, fm->view.w, fm->view.x, fm->view.midX, &g_frame.screen, fm->mot, &g_frame.windows);
      shown = g_wide; shownW = fm->view.w;
    } else if (g_seqWideW > CAMW && (fm->gate.native || (fm->stage.id >= 0 && fm->stage.open > 0 && stageIsNative(fm)))) {   // a stage, wide: its side columns
      const int sx0 = (g_seqWideW - CAMW) / 2;
      for (int y = 0; y < CAMH; y++) {
        memcpy(g_wide + (size_t)y * g_seqWideW * 3, g_seqWide + (size_t)y * g_seqWideW * 3, (size_t)g_seqWideW * 3);
        memcpy(g_wide + ((size_t)y * g_seqWideW + sx0) * 3, fm->fb + (size_t)y * CAMW * 3, (size_t)CAMW * 3);
      }
      shown = g_wide; shownW = g_seqWideW;
    } else if (g_bwW > CAMW && fm->fight.phase && !stageHasPicture(fm)) {   // the widescreen battle: the
      const int bbr = g_frame.screen.levelOver;                                                         //   arena's sides round the view
      for (int y = 0; y < CAMH; y++) {
        memcpy(g_wide + (size_t)y * g_bwW * 3, g_bwFb + (size_t)y * g_bwW * 3, (size_t)g_bwW * 3);
        if (bbr < 15 && g_frame.screen.over != 2)       // (the defeat's level, as the view takes it: a fight's own $2100 is in g_bwFb
          for (int i = 0; i < g_bwW * 3; i++) {        //  already, and twice left the sides at a quarter in the Start pause)
            uint8_t* q = g_wide + (size_t)y * g_bwW * 3 + i; *q = (uint8_t)(bbr <= 0 ? 0 : *q * bbr / 15); }
        if (g_bwX == g_bwXc) { memcpy(g_wide + ((size_t)y * g_bwW + g_bwX) * 3, fm->fb + (size_t)y * CAMW * 3, (size_t)CAMW * 3); continue; }
        // (the camera stopped at the room's edge: the world -- the arena, the fighters -- where it stands, the boxes and
        //  the HUD at the middle; under a box the world is the view before the boxes. On the HUD band's rows, where
        //  nothing was drawn over the view's unmoved arena, the world is the wide arena's, which moves with the shake:
        //  g_bwBand)
        const uint8_t* v = fm->fb + (size_t)y * CAMW * 3; const uint8_t* wv = g_bWorld + (size_t)y * CAMW * 3;
        const uint8_t* cv = g_bMotCanvas + (size_t)y * CAMW * 3; const uint8_t* av = g_bwPre + ((size_t)y * g_bwW + g_bwX) * 3;
        for (int vx = 0; vx < CAMW; vx++) {
          const uint8_t* wp = (g_bwBand[y] && !memcmp(wv + vx * 3, cv + vx * 3, 3)) ? av + vx * 3 : wv + vx * 3;
          uint8_t e[3]; for (int c = 0; c < 3; c++) e[c] = (uint8_t)(bbr >= 15 ? wp[c] : bbr <= 0 ? 0 : wp[c] * bbr / 15);
          memcpy(g_wide + ((size_t)y * g_bwW + g_bwX + vx) * 3, e, 3);
        }
        // (the view's pixel that is its world's stays the world's above -- but not in a row a box drew: by colour alone, a
        //  box pixel equal to the arena under it would show the world there, moved to the camera's place)
        for (int vx = 0; vx < CAMW; vx++) {
          const uint8_t* wp = wv + vx * 3; int same = !g_bBoxRow[y];
          for (int c = 0; c < 3; c++) { int e = bbr >= 15 ? wp[c] : bbr <= 0 ? 0 : wp[c] * bbr / 15; if (e != v[vx * 3 + c]) same = 0; }
          if (!same) memcpy(g_wide + ((size_t)y * g_bwW + g_bwXc + vx) * 3, v + vx * 3, 3);
        }
      }
      shown = g_wide; shownW = g_bwW;
      if (g_frame.screen.blankFrom < CAMH) memset(g_wide + (size_t)g_frame.screen.blankFrom * g_bwW * 3, 0, (size_t)(CAMH - g_frame.screen.blankFrom) * g_bwW * 3);   // (the IRQ's blank lines)
      if (fm->mot->valid && fm->mot->w == CAMW && g_bwW <= CT_MOT_W)   // ...and its owners, as wide: the sides are the arena
        battleMotWiden(fm->mot, g_bwPre, g_bwW, g_bwX, g_bwX != g_bwXc ? g_bwBand : NULL);
    }
    fieldTallBoxPlace(fm, (uint8_t*)shown, shownW, 0);   // (a box taken out of the view: its place, R5 -- before the settle)
    if (fm->mot->valid && fm->fight.phase)         // (a fight's boxes stand on the screen, a pixel of the colour under it too)
      for (int y = 0; y < CAMH; y++)
        if (g_bBoxRow[y]) {
          const size_t at = (size_t)y * shownW + (shownW > CAMW ? g_bwXc : 0);
          memset(fm->mot->own + at, CT_MOT_FIXED, CAMW); memset(fm->mot->world + at, 0, CAMW);
        }
    if (fm->mot->valid) CtMotSettle(fm->mot, g_motPic, shown, g_frame.screen.motLevel);
    if (g_frame.screen.motLevel != 15) fm->mot->arena.row = NULL;   // (a fight fading: its arena as composed)
    if (fieldTallPresented(fm) && shownW == hostWideW()) {   // (the field's own picture: its extra lines, a mod -- R2; a fight's, R6)
      g_tallNext = fieldTallRows(fm, &g_frame.map, &g_frame.windows, shown, shownW);
    } else if (g_seqTallW && g_seqTallW == shownW && (fm->gate.native || (fm->stage.id >= 0 && fm->stage.open > 0 && stageIsNative(fm))))
      g_tallNext = fieldTallStageRows(shown, shownW);    // (a stage's: its layers past the screen's top and bottom, R6)
    g_hostPaused = fm->fight.phase ? g_fightPic.paused : fm->menu.phase == MENU_PHASE_PAUSE;
    fieldDrawPureEnd(fm);
    hostPresentMot(fm->pr, shown, shownW, fm->mot->valid); }
  // The overlay machine's end, in its own frame. The title's exit fade $7E:34C2 and every other entry's plain fade
  // $7E:34E3 end the same way: `INC $00` in the NMI that took the brightness to 0, and the main loop at $7E:3026
  // (free under the rule's CPU, the same loop as the native stages' below) leaves for $302A (the driver reset $3177)
  // and `JML $C0:0000` before its next wait, so the location load follows in the next frame.
  fieldStageTitleFrame(fm);   // a stage's title intro.
  // The native stage's end, in its own frame: the NMI that ended (the race's page A `FF` after the finish; `FF 2B`'s fade
  // $7E:34E3; entries 3 / 4 / 6's) set $7E:0000 = 1, and the main loop at $7E:3026 (free under the rule's CPU) leaves
  // for $302A (NMI off, the driver reset $3177 unless $0384 bit 5) and `JML $C0:0000` before its next wait, so C0/0066
  // reads $0100 in the same frame. A soft reset, L+R+Select+Start, is C3/0AB5's `JML $00FF00`: the same reboot here.
  fieldStageEndReboot(fm);   // a stage that ended (race / ending): the reboot through C0/0066.
  // The gate warp's exit, in its own frame too: FD's tail (FD/EAB7's restore, FD/EAC8's blank) ends in `JML $C0:0000`
  // inside the frame its program reached it (CtGwarpFrame above), and C0/0066 reads $0100 straight after.
  if (fm->gate.native && fm->gate.nativeState != 0) {
    uint8_t* w = CtWramSys(fieldWram());
    memcpy(w, g_gwWram, 0x20000);                                  // the program's WRAM: the flags FD/EAB7 restored, $0100 staged
    memcpy(g_fieldVram, g_stagePic.p.vram, sizeof g_fieldVram); fieldRingForget(); g_ringForeign = 1; fieldMapVouchForget();
    fieldCharsKnown(1);
    printf("gatewarp: op-0xFF %02X ran %d frames -> JML C0:0000\n", fm->gate.op, fm->gate.native->frames);
    fm->gate.native = NULL; fm->gate.nativeState = 0;
    CtSceneGateWarpDone(fm->f.vm); fm->gate.phase = 0;
    g_stageRebootLoad = 3;                                         // (its load's posts lead by GATE_WARP_SPC_LEAD)
    FIELD_REBOOT_PEND(w);
  }
}
