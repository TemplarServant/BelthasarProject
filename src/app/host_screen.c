// host_screen.c -- the window's side of the picture: its size and place, the notices over it, and the upload at the options' scale.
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
#ifdef __APPLE__
#include "macos.h"
#endif
#include "host_screen.h"

// Picture placement (settings.h): fit (letterboxed), integer (the largest whole multiple of the lines) or stretched,
// at square pixels (8:7) or 4:3. Only an interactive run (g_hostInteractive) places it; a headless one copies the
// full target under the logical size.
int g_hostInteractive = 0;
static int g_hostOutW, g_hostOutH;       // the output's size as the last draw found it
static int hostDisplayPic(int* W, int* H);
// CT_COSTSIG=1 (measurement, with the above): one line per ANCHOR -- an event of the game, not a frame number -- with the
// state a player's game is made of: the play clock $7E:0400-0403, the field's random cursor $7E:01F8, and FNV-1a/32 of
// the party and inventory block $7E:2400-2CFF and of the story's flags $7F:0000-03FF. Two runs whose lines differ only in
// `f` differ only in timing.
static uint32_t costFnv(const uint8_t* p, size_t n) { uint32_t h = 2166136261u; while (n--) { h ^= *p++; h *= 16777619u; } return h; }
void costSig(const char* what, int frame, int arg) {
  static int on = -1; if (on < 0) on = getenv("CT_COSTSIG") ? 1 : 0;
  if (!on) return;
  const uint8_t* w = CtWramSys(fieldWram()); if (!w) return;
  printf("costsig: %s %03X f%d clock=%02X%02X%02X%02X rng=%02X party=%08X story=%08X\n", what, arg, frame,
         w[MR_PLAY_CLOCK_MINUTE_TENS], w[MR_PLAY_CLOCK_MINUTE_UNITS], w[BR_PLAY_CLOCK_SECONDS], w[FR_PLAY_CLOCK_FRAMES], w[FR_RANDOM_CURSOR], costFnv(w + BR_INVENTORY_ID, 0x900), costFnv(w + B7_IMAGE(B7_STORYLINE), 0x400));
}
// The music keeps its voices under a sound effect (a mod: settings.h keepMusic, sound/keep_music.h). CT_KEEP_MUSIC=1/0 says
// so for a headless run, which never reads the option.
int hostKeepMusic(void) {
  static int env = -2;
  if (env == -2) { const char* e = getenv("CT_KEEP_MUSIC"); env = e && *e ? atoi(e) != 0 : -1; }
  return env >= 0 ? env : g_hostInteractive && CtSettingsGet()->keepMusic;
}
// The PPU's sprite limits of a line (obj_limits.h): dropped by the mod "No sprite limits"; headless only by CT_NO_SPRITE_LIMITS
// (tools/sprite_limits_check.py).
void hostObjLimits(void) {
  static int env = -1; if (env < 0) { const char* e = getenv("CT_NO_SPRITE_LIMITS"); env = e && *e && *e != '0'; }
  g_objNoLimits = env || (g_hostInteractive && CtSettingsGet()->noSpriteLimits);
}
// The overscan scale (a mod, settings.h CT_SCALE_OVERSCAN): the lines it cuts at the picture's bottom, for the boxes of
// "Fill the bottom lines" (fillBoxDyOf); 0 in every other mode and headless.
int g_overscanCutBottom;
static void hostDstRect(CtPresenter* pr, SDL_Rect* r) {
  int ow = CAMW, oh = CAMH;
  CtPresentOutputSize(pr, &ow, &oh);
  const CtSettings* st = CtSettingsGet();
  g_hostOutW = ow; g_hostOutH = oh;                 // (what "the display's" picture is sized from)
  { int dw, dh, dk = hostDisplayPic(&dw, &dh);      // the display's picture: W x H at its whole factor, centred
    if (dk) { g_overscanCutBottom = 0; r->w = dw * dk; r->h = dh * dk; r->x = (ow - r->w) / 2; r->y = (oh - r->h) / 2; return; } }
  int pw = hostWideW();                             // the picture's width (the widescreen's, else 256)
  double par = st->aspect == CT_ASPECT_4_3 ? 7.0 / 6.0 : 1.0;
  double aw = (double)pw * par, ah = (double)CAMH;
  int w, h;
  g_overscanCutBottom = 0;
  if (st->scaleMode == CT_SCALE_STRETCH) { r->x = 0; r->y = 0; r->w = ow; r->h = oh; return; }
  // Overscan: the integer factor that fills the height, k = ceil(oh / 224), and the lines that do not fit cut where the
  // game never puts anything -- first the bottom's 13 (211-223: the V-IRQ blanks them on the field and in fights, C0/0B44
  // VTIME 211, D1/FE97; a menu's are its frame's stone), then the top's 8 (above the dialogue window's top place, TB_TOPY);
  // the sides lose whole widescreen columns, never the 256 in the middle. The cut is whole lines and columns, so every
  // backend crops the picture's pixels exactly; what is left over (under one line) stays black. More to cut: the plain
  // integer scale below.
  if (st->scaleMode == CT_SCALE_OVERSCAN && oh > CAMH) {
    const int blankBottom = CAMH - 211, boxTop = 8;
    int k = (oh + CAMH - 1) / CAMH, lines = oh / k, cut = CAMH - lines;
    int cutB = cut < blankBottom ? cut : blankBottom, cutT = cut - cutB;
    double colW = k * par;                          // one column on the screen
    int cols = (int)(ow / colW);
    if (cols > pw) cols = pw;
    cols -= (pw - cols) & 1;                        // (the same number of columns cut on each side)
    if (cutT <= boxTop && cols >= CAMW) {
      int cutL = (pw - cols) / 2;
      r->h = k * CAMH; r->w = (int)(pw * colW + 0.5);
      r->y = (oh - lines * k) / 2 - cutT * k;
      r->x = (int)floor((ow - cols * colW) / 2 - cutL * colW + 0.5);
      g_overscanCutBottom = cutB;
      return;
    }
  }
  if (st->scaleMode == CT_SCALE_INTEGER || st->scaleMode == CT_SCALE_OVERSCAN) {
    int k = oh / CAMH;
    for (; k > 1; k--) { int kw = (int)(k * CAMH * aw / ah + 0.5); if (kw <= ow) break; }
    if (k < 1) k = 1;
    h = k * CAMH; w = (int)(h * aw / ah + 0.5);
  } else {
    w = ow; h = (int)(ow * ah / aw + 0.5);
    if (h > oh) { h = oh; w = (int)(oh * aw / ah + 0.5); }
  }
  r->x = (ow - w) / 2; r->y = (oh - h) / 2; r->w = w; r->h = h;
}
// Virtual gamepad (touchpad.h): read and drawn while g_touchOn (an interactive run, the option on, no physical
// controller in use), except while the options overlay is open. g_padUsed: a controller's button or stick moved since
// the last touch. Being connected is not enough, since a phone's own keys can enumerate as a controller.
int g_touchOn = 0; int g_hostInOptions = 0; int g_padUsed = 0;
// A few lines over the picture for ten seconds, from the first picture that shows them (an interactive run).
static char g_notice[400]; static double g_noticeFrom, g_noticeMs = 10000.0;
void hostNotice(const char* text) { snprintf(g_notice, sizeof g_notice, "%s", text); g_noticeFrom = 0.0; g_noticeMs = 10000.0; }
// Three seconds, and never over a longer one still up (a save that was not written says so there).
void hostNoticeBrief(const char* text) {
  if (g_notice[0] && g_noticeMs > 3000.0) return;
  hostNotice(text); g_noticeMs = 3000.0;
}
static const char* hostNoticeText(void) {
  if (!g_notice[0] || g_hostInOptions) return NULL;
  const double now = hostNowMs();
  if (g_noticeFrom <= 0.0) g_noticeFrom = now;
  if (now - g_noticeFrom > g_noticeMs) g_notice[0] = 0;
  return g_notice;
}
// The Steam margins are asked for and their file is there, but not one this version reads: without a word the sides just
// stay as they are without them. Said once a run, and never over another notice (the save's).
void hostMarginsNotice(void) {
  static int said;
  const CtSettings* s = CtSettingsGet();
  if (said || !g_hostInteractive || g_notice[0] || !s->wideSteamMargins || s->widescreen == CT_WIDE_OFF) return;
  said = 1;
  const char* why = CtWideExtProblem();
  if (!why) return;
  char t[sizeof g_notice];
#ifdef __ANDROID__
  snprintf(t, sizeof t, "The Steam margins are off: ct_wide.dat %s.\nMake it again on the computer with this version. To put it on this device,\npress and hold the app's icon and choose \"Choose files\".", why);
#else
  snprintf(t, sizeof t, "The Steam margins are off: ct_wide.dat %s.\nWith Steam's copy installed, delete ct_assets.dat and start Belthasar:\nit makes both files again from your ROM.", why);
#endif
  printf("steam margins: ct_wide.dat %s\n", why);
  hostNotice(t);
}
void hostDrawPicture(CtPresenter* pr) {
  if (g_hostInteractive) { SDL_Rect d; hostDstRect(pr, &d); CtPresentDraw(pr, &d, CtSettingsGet()->linearFilter);
    CtTouchDraw td; const int pad = g_touchOn && !g_hostInOptions;
    if (pad) {
      int ow = 0, oh = 0; CtPresentOutputSize(pr, &ow, &oh); CtTouchPadSetOutput(ow, oh);
      CtTouchPadBuild(&td); }
    CtOverlayDraw(pad ? &td : NULL, hostNoticeText()); }
  else CtPresentDraw(pr, NULL, 0);
}
// The window's size for the options: the picture at `windowScale` (4:3 widens it).
void hostWindowSize(int* w, int* h) {
  const CtSettings* st = CtSettingsGet();
  int k = st->windowScale < 1 ? 1 : st->windowScale;
  *h = CAMH * k;
  *w = (int)(hostWideW() * k * (st->aspect == CT_ASPECT_4_3 ? 7.0 / 6.0 : 1.0) + 0.5);
}
// Apply the picture options to a live window (the overlay changed them).
void hostApplyVideo(CtPresenter* pr) {
  const CtSettings* st = CtSettingsGet();
  SDL_Window* win = CtPresentWindow(pr);
#ifdef __APPLE__
  int aspectW = hostWideW(), aspectH = CAMH;
  if (st->aspect == CT_ASPECT_4_3) { aspectW *= 7; aspectH *= 6; }
  { const int freeAspect = st->fullscreen || st->widescreen == CT_WIDE_DISPLAY;   // (the display's picture: any shape)
    CtMacSetWindowAspect(win, freeAspect ? 0 : aspectW, freeAspect ? 0 : aspectH); }
#endif
  int fsNow = (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN_DESKTOP) == SDL_WINDOW_FULLSCREEN_DESKTOP;
  if (st->fullscreen != fsNow) SDL_SetWindowFullscreen(win, st->fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
  if (!st->fullscreen) {
    int w, h, cw, ch; hostWindowSize(&w, &h); SDL_GetWindowSize(win, &cw, &ch);
    static int lastScale = -1, lastAspect = -1, lastWide = -1;
    if (lastScale != st->windowScale || lastAspect != st->aspect || lastWide != st->widescreen) {   // only when the size
      if (lastScale >= 0 && (cw != w || ch != h)) SDL_SetWindowSize(win, w, h);   // options changed: a window the player
      lastScale = st->windowScale; lastAspect = st->aspect; lastWide = st->widescreen;   // dragged keeps its size otherwise
    }
  }
  CtPresentSetVsync(pr, st->vsync);                   // (the filter is the draw's: hostDrawPicture)
}
// Mouse cursor (host UI): hidden while the game runs, at once in fullscreen, after HOST_CURSOR_IDLE_MS without motion
// in a window. The F1 overlay shows it while it draws. Touch's synthesized mouse events do not count as motion.
#define HOST_CURSOR_IDLE_MS 2000
Uint32 g_hostCursorMoveMs;
void hostCursorEvent(const SDL_Event* e) {
  if (e->type == SDL_MOUSEMOTION && e->motion.which != SDL_TOUCH_MOUSEID) g_hostCursorMoveMs = SDL_GetTicks();
}
void hostCursorUpdate(CtPresenter* pr) {
  if (!g_hostInteractive) return;
  int fs = (SDL_GetWindowFlags(CtPresentWindow(pr)) & SDL_WINDOW_FULLSCREEN) != 0;
  int show = !fs && SDL_GetTicks() - g_hostCursorMoveMs < HOST_CURSOR_IDLE_MS;
  if (show != (SDL_ShowCursor(SDL_QUERY) == SDL_ENABLE)) SDL_ShowCursor(show ? SDL_ENABLE : SDL_DISABLE);
}
// The picture's width under the option: 224 lines at the aspect, with the pixel the picture options give (square, or the
// 4:3 television's 7:6). 256 = off, and always headless.
// "The display's" (settings.h CT_WIDE_DISPLAY; docs/ROADMAP.md R1): the picture's size in SNES pixels from the output's
// (the window's or the screen's, as the last draw found it) -- the largest whole factor k that fits 224 lines, then W = width
// / k (even, the 256 the least, FIELD_WMAX the most) and H = height / k lines (CT_TALL_HMAX the most). Returns k, or 0 when the option
// is off, the run is headless or the output is smaller than the SNES's picture.
static int hostDisplayPic(int* W, int* H) {
  const CtSettings* st = CtSettingsGet();
  if (!g_hostInteractive || st->widescreen != CT_WIDE_DISPLAY || g_hostOutH < CAMH || g_hostOutW < CAMW) return 0;
  int k = g_hostOutH / CAMH;
  while (k > 1 && g_hostOutW / k < CAMW) k--;
  int w = (g_hostOutW / k) & ~1, h = g_hostOutH / k;
  if (w > FIELD_WMAX) w = FIELD_WMAX;
  if (h > CT_TALL_HMAX) h = CT_TALL_HMAX;           // (a window taller than wide: k is the width's, black above and below)
  if (W) *W = w; if (H) *H = h;
  return k;
}
// The picture's height: 224, or the display's lines under that option (the game's 224 in its middle).
int hostPicH(void) { int h = CAMH; return hostDisplayPic(NULL, &h) ? h : CAMH; }
int hostWideW(void) {
  const CtSettings* st = CtSettingsGet();
  { int w = CAMW; if (hostDisplayPic(&w, NULL)) return w; }
  if (!g_hostInteractive || st->widescreen <= CT_WIDE_OFF || st->widescreen > CT_WIDE_21_9) return CAMW;
  static const double ar[] = { 0.0, 16.0 / 9.0, 16.0 / 10.0, 21.0 / 9.0 };
  double par = st->aspect == CT_ASPECT_4_3 ? 7.0 / 6.0 : 1.0;
  int w = ((int)(ar[st->widescreen] * CAMH / par + 0.5)) & ~1;
  return w < CAMW ? CAMW : w > FIELD_WMAX ? FIELD_WMAX : w;
}
// A 256-wide frame (a menu, the overworld, a battle, a sequence) in the widescreen's picture: centred, black sides.
static uint8_t g_pillar[FIELD_WMAX * CAMH * 3];
const uint8_t* hostFitWidth(const uint8_t* img, int* w) {
  int W = hostWideW();
  if (*w >= W) return img;
  int x0 = (W - *w) / 2;
  memset(g_pillar, 0, (size_t)W * CAMH * 3);
  for (int y = 0; y < CAMH; y++) memcpy(g_pillar + ((size_t)y * W + x0) * 3, img + (size_t)y * *w * 3, (size_t)*w * 3);
  *w = W;
  return g_pillar;
}

// The picture at the internal scale (settings.h renderScale): the frame redrawn by CtMotRaster at k x 256 by k x 224 from
// its owners. At 1x (the default, and always headless) it is the composed frame itself.
uint8_t* g_hostPic; size_t g_hostPicN;
const uint8_t* g_hostLastUp; int g_hostLastUpW, g_hostLastUpH;   // what went to the screen last (F5's picture)
// The field's extra lines (a mod, the display's picture: docs/ROADMAP.md R2): the whole W x H picture the field drew for
// the frame being presented (fieldTallRows), with the game's 224 lines from row g_tallVy. g_tallNext: the field drew one
// for the picture it hands to hostPresentMot next; g_tallCur: the picture on the screen has one (hostPresentMot moves it).
uint8_t* g_tallPic; size_t g_tallN; int g_tallW, g_tallH, g_tallVy; int g_tallCur;
int g_tallNext;
uint8_t g_tallPal[CT_MOT_W * 448];   // (per extra-line pixel: the OBJ palette on top, 0xFF = the map; the colour math)
uint8_t g_tallCov[CT_MOT_W * 448];   // (...a fight's: the arena's layer under each pixel, for its effects)
uint8_t g_tallMap[CT_MOT_W * 448];   // (...and 1 where it is the room's map: the colour math's operand; 0 past an edge)
// CT_TALL_NOFX (measurement): the extra lines without the per-line effects' rules (R4) -- the windows, the colour math,
// BG3's line scroll run over them -- for tools/display_tall_cmp.py's count of what they change.
int tallNoFx(void) { static int v = -1; if (v < 0) v = getenv("CT_TALL_NOFX") ? 1 : 0; return v; }
// The game's 224 lines (at the internal scale h / 224) in the picture's own height (hostPicH): the field's extra lines
// around them where it drew them (g_tallCur: from row g_tallVy, each line k times), else centred with black above and
// below (the menus, the fights, the world map: R5-R6). The picture itself when the height is the game's.
const uint8_t* hostPadH(const uint8_t* pic, int w, int* h) {
  static uint8_t* tall; static size_t tallN;
  const int H = hostPicH(), k = *h / CAMH;
  if (H <= CAMH || k < 1 || *h != CAMH * k) return pic;
  const int rows = g_tallCur && g_tallPic && g_tallH == H && g_tallW * k == w;
  const size_t n = (size_t)w * H * k * 3, row = (size_t)w * 3, top = (size_t)(rows ? g_tallVy : (H - CAMH) / 2) * k;
  if (tallN < n) { free(tall); tall = (uint8_t*)malloc(n); tallN = tall ? n : 0; }
  if (!tall) return pic;
  const int above = (int)(top / k); int y;
  #pragma omp parallel for schedule(static)
  for (y = 0; y < H; y++) {                        // (the extra lines at k x k, nearest)
    uint8_t* d = tall + (size_t)y * k * row; const uint8_t* s = g_tallPic + (size_t)y * g_tallW * 3;
    if (y >= above && y < above + CAMH) { memcpy(d, pic + (size_t)(y - above) * k * row, (size_t)k * row); continue; }
    if (!rows) { memset(d, 0, (size_t)k * row); continue; }
    if (k == 1) memcpy(d, s, row);
    else { for (int x = 0; x < g_tallW; x++) for (int i = 0; i < k; i++) memcpy(d + ((size_t)x * k + i) * 3, s + (size_t)x * 3, 3);
           for (int i = 1; i < k; i++) memcpy(d + (size_t)i * row, d, row); }
  }
  const CtMotFrame* const m = &g_motBuf[g_motIdx];
  for (int side = 0; rows && m->map && m->valid && side < 2; side++) {   // (...an art pack's scenery on them)
    const CtMapHdPic* const p = &m->map->part[1 + side];
    const size_t at = (size_t)(side ? g_tallVy + CAMH : 0) * g_tallW;
    if (p->w * k == w) CtMapHdDraw(p, g_tallPic + at * 3, NULL, g_tallPal + at, m->bright, k, tall + (side ? top + (size_t)*h : 0) * row);
    if (m->hd && m->hd->extra[side]) m->hd->extra[side]->map = p->w * k == w ? p : NULL;
  }
  for (int side = 0; rows && m->hd && side < 2; side++) {   // (...and an art pack's figures on them)
    CtHdFrame* const e = m->hd->extra[side];
    if (e && e->live && e->w * k == w) CtHdDraw(e, e->own, e->world, m->bright, k, tall + (side ? top + (size_t)*h : 0) * row);
  }
  *h = H * k;
  return tall;
}
void hostUploadWhole(CtPresenter* pr, const uint8_t* pic, int w, int h) {   // (a picture of all its lines already)
  CtPresentSetPicSize(pr, w, h); CtPresentUpload(pr, pic);
  g_hostLastUp = pic; g_hostLastUpW = w; g_hostLastUpH = h;
}
void hostUpload(CtPresenter* pr, const uint8_t* pic, int w, int h) {   // (the game's 224 lines, h / 224 times larger)
  pic = hostPadH(pic, w, &h);
  hostUploadWhole(pr, pic, w, h);
}
