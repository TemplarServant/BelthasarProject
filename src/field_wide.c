// The field's picture past the game's view (field_wide.h). Moved out of field.c unchanged (docs/ROADMAP.md D8).
#include "rom_verify.h"
#include "romview.h"     // the ROM's small tables in ct_assets.dat (CT_ASSET_TABLE)
#include "SDL.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>
#include <time.h>
#include <math.h>
#ifdef __APPLE__
#include "macos.h"
#endif
#include "scene.h"
#include "assets.h"
#include "lz.h"          // ct_lz_load_cost: the ROM's cost of a location load
#include "ct_vm.h"
#include "field_ram.h"
#include "field_vm.h"     // ct_vm.c / scene.c calls kept out of the oracle's headers
#include "ct_cpu_infra.h"    // the oracle, linked in for CT_FIELDLOCK
#include "ct_lake_state.h"
#include "battle.h"      // the battle module (the op 0xD8 handoff)
#include "objslot.h"     // FD/E292, FD/E39C: the location's colour animation records
#include "settings.h"    // player options (ct_settings.ini)
#include "field_wide_crowd.h"
#include "overlay.h"     // the F1 options overlay (a stub without third_party/imgui)
#include "touchpad.h"    // on-screen gamepad (on by default on Android only)
#ifdef __ANDROID__
#include "android.h"     // the device's data paths
#endif
#include "launcher.h"    // data folder and ROM screen (Windows, Linux)
#include "present.h"     // window and render backend
#include "motion.h"      // internal scale and frames between (mods)
#include "fieldnative.h" // frames between, drawn from the map layers and sprites
#include "widext.h"      // widescreen margins from ct_wide.dat (a mod)
#include "tileanim.h"    // FD/DE98, FD/E022: animated BG tiles
#ifdef CT_DATAFREE
#include "datapack.h"    // data-free build: the tables below come from the pack
#endif
#include "oam.h"            // CtActorScreenCoords
#include "menu.h"
#include "menu_cost.h"         // the menu open's NMI-off stretch, priced
#include "field_cost.h"        // the reload after a menu close, priced (C0/01A5, C0/286C)
#include "title_intro.h"        // the X-button menu entry (C0/192F -> C2/8000 mode 1)
#include "audio.h"       // sound: driver upload, $2140-43 ports
#include "seq_xlat.h"    // $C3 stages translated from the ROM
#include "wipe.h"        // window wipe C3/01E4, C3/02DD; overworld window object C6/E241
#include "seq_gwarp.h"   // the gate warp (op 0xFF $80-$8F, bank $FD)
#include "seq_race.h"    // the race (entry 0, `FF 00` / `FF 09`): logic
#include "seq_pic.h"     // the race's picture (src/seq_racepic.c)
#include "seq_ending.h"   // the ending's $C3 stage (FF 2A/2B/2E/2F)
#include "seq_endingpic.h"   // its picture (entries 11, 14, 15)
#include "seq_entry3.h"   // entry 3 (FF 23, after the Blackbird)
#include "seq_entry4.h"   // entry 4 (FF 24, the Tyranno Lair: Lavos falls)
#include "debug_sections.h"
#include "seq_entry5pic.h"
#include "seq_entry5.h"   // entry 5 (C0/260E's A = 85: the vortex after Magus)
#include "seq_entry6.h"   // entry 6 (FF 26, the Epoch into Lavos's shell)
#include "seq_entry7.h"   // entry 7 (FF 07, the Day of Lavos after the lost final battle)
#include "host_text.h"
#include "field_host.h"
#include "host_world.h"
#include "field_canvas.h"  // the compositor's surface the other drawers plot through
#include "battle_draw.h"   // the battle's picture (src/battle_draw.c)
#include "scene_art.h"     // scene adjustments' art past a stage's edge (a mod)
#include "collision.h"   // CtCollisionShapeSolid (C0/9AD3)
#include "player.h"      // CtPlayerControl, input -> velocity (C0/881E)
#include "move.h"        // CtPlayerAnimSelect, the lead's facing/anim (C0/9E84)
#include "world.h"       // the overworld engine
#include "ct_owobj.h"    // overworld object block layout (shared with world.c)
#include "ct_owobj.h"        // (the placard is an overworld object)
#include "field_modes.h"
#include "field_treasure.h"
#include "field_window.h"
#include "field_sfx.h"
#include "field_caption.h"
#include "field_winrom.h"
#include "field_collide.h"
#include "field_sprite.h"
#include "field_tilecopy.h"
#include "field_load.h"
#include "field_battle.h"
#include "field_pad.h"
#include "field_menubuf.h"
#include "field_lock.h"
#include "field_main.h"
#include "field_menu.h"
#include "field_setup.h"
#define BTCHK(cond, ...) do { tot++; if (cond) ok++; else { printf("battletest: MISMATCH "); printf(__VA_ARGS__); printf("\n"); } } while (0)
#undef BTCHK
#include "field_menuloop.h"
#include "field_worldloop.h"
#include "field_wide.h"
#include "field_wide_scenes.h"

// The widescreen's sides (a mod) end at the room's horizontal scroll mask: past it are tiles the camera never shows
// (other rooms; Crono's house 002 is a 1024-wide map, the room 256..512). A room as wide as its whole map ends at its
// edge too. What goes on past the edge is a background (fieldPastEdge), the Steam margins, or black
// (docs/WIDESCREEN.md, "Past a room's edge"). [x0, x1) = the columns the sides may show. A mask wider than the map is
// the ROM's camera wrapping the map itself (1B1's 0..1024 over a 256 map): no edge.
void fieldWideMask(const Field* f, int w, int* x0, int* x1) {
  (void)w;
  int roomW = f->mx1 - f->mx0;
  if (roomW > f->W || (hostWideW() > CAMW && fieldWideSceneFront(f->loc))) { *x0 = -(1 << 30); *x1 = 1 << 30; }
  else { *x0 = f->mx0; *x1 = f->mx1; }
}
// The widescreen's camera (a mod) is the Steam release's (docs/WIDESCREEN.md, "The camera"; ROADMAP X4): where the 256
// view stands in a picture `w` wide whose ROM camera is at camx. The Steam field centres the 256 columns (0x5889D0-
// 0x5889FE) and clamps the camera it shows to the room (0x55A020 at the load, every frame at 0x589ED6-0x589F7D):
// shown = clamp(the ROM's camera, L * 16 + m, (R + 1) * 16 - 256 - m), L / R the scroll mask's columns, m the side's
// width (the port's own, 71 px at 16:9); a room narrower than the picture (low > high) is held at the bounds' midpoint.
// Steam's exceptions, by location: m = 0 for 06C, 106, 107 and 15B (its jump table 0x55A2C0/0x55A2C8); 1A7's right
// bound at 256 and 1EE's left at 1024. Not ported: the Blackbird's passages (170 / 171) take m = 0 on two Steam state
// bits ([0x81B4C4] + 0x1136C bit 7 or + 0x11374 & 0x11) not mapped to the SNES's RAM; clamped here. A room that wraps
// (fieldWideMask: no edge) is not clamped. The ROM's camera is untouched: only the view moves in the picture.
// With the Steam margins drawn the room's extended sides are part of the room (the owner, 2026-11-02): the view is held
// only where the wide screen's edge meets the margins' end, so a room begins with its margins shown and its camera
// centred while they last (the attract's Dragon Tank, 01C: 96 px of margins a side, never held; 0E6's robots: 64, held
// in the 7 px nearest each end). Without them it is held at the room's edge, as Steam's.
int fieldWideExtSpan(const Field* f, int* lo, int* hi);
int fieldWideViewX(const Field* f, int w, int camx) {
  const int m0 = (w - CAMW) / 2;
  int x0, x1; fieldWideMask(f, w, &x0, &x1);
  if (x0 < -(1 << 29)) return m0;
  int elo, ehi;
  if (fieldWideExtSpan(f, &elo, &ehi)) { if (elo < x0) x0 = elo; if (ehi > x1) x1 = ehi; }
  int m = m0;
  if (f->loc == 0x06C || f->loc == 0x106 || f->loc == 0x107 || f->loc == 0x15B) m = 0;
  if (f->loc == 0x1A7) x1 = 256;
  if (f->loc == 0x1EE) x0 = 1024;
  const int lo = x0 + m, hi = x1 - CAMW - m;
  const int shown = lo > hi ? (lo + hi) >> 1 : camx < lo ? lo : camx > hi ? hi : camx;
  int vx = camx - shown + m0;
  return vx < 0 ? 0 : vx > w - CAMW ? w - CAMW : vx;
}
// The widescreen's sky offsets (the scene adjustments, a mod: settings.h sceneAdjust): a room whose BG2 map begins with
// rows of one flat colour over its sky shows them as a band when the ROM's camera reaches them (Magus's castle 0A5: 5
// lines of dark grey at the top of the pan), a band across the wide picture. In the widescreen the sky is drawn that
// many lines higher for the whole visit. The ROM's camera and layers are untouched; the lines are BG2's offset in the
// picture only. 0 = none. docs/WIDESCREEN.md, "Scene adjustments".
int fieldWideBg2Dy(void) {
  static const struct { uint16_t loc; int8_t dy; } kSky[] = { { 0x0A5, 5 } };
  if (!g_hostInteractive || hostWideW() <= CAMW || !CtSettingsGet()->sceneAdjust) return 0;
  const uint8_t* s = CtWramSys(fieldWram());
  const int loc = s[0x100] | (s[0x101] << 8);
  for (size_t i = 0; i < sizeof kSky / sizeof kSky[0]; i++) if (kSky[i].loc == loc) return kSky[i].dy;
  return 0;
}
// A background the room hides (widescreen, a mod): a layer that scrolls on its own ($1D35 / $1D36: one the sides would
// carry past the room's edge) but that the room's front layers cover everywhere is no sky; the SNES shows it only
// through a window (the Telepod's warp in 008: its BG3 swirl shows where the gate's iris takes BG1 and BG2 off). Returns
// the bits (2 BG2, 4 BG3) of `bits` the front layers cover over the whole scroll mask, sampled every 4 pixels.
// Covered is not hidden for a BG3 with priority-1 tiles, which stand in front of BG1/BG2 (Death Peak's snow, 104; Mt. Woe's
// light, 188) -- but a still one in a room of one view is a picture painted for its 256 columns (Lavos's shell, 15A) --, nor
// for a layer the sub screen adds to the one that covers it (the waves round the shell, 1D3).
// Kept per room (location, scene, scroll mask, bits): a re-bake re-reads only what can have changed cheaply. A layer seen
// is re-checked at the one sample that showed it (a rescan when that sample is covered now: a map still streaming in);
// a layer hidden is kept, and rescanned every 64th bake. A room that re-bakes every frame (Death Peak 0F4/0F5, the
// wind's tile copies) paid the whole scan each frame -- a quarter of the frame in 16:9 (issue #66). "The same bake" is the
// bake's generation (CtFieldSceneBakeGen), not the canvas's address: a new canvas can be allocated where the freed one was.
static int hiddenCovered(const CtSceneLayers* L, int screen, int front, int mx, int my, int o2x, int o2y) {
  static const int bitOf[6] = { 4, 2, 1, 2, 1, 4 };
  for (int i = 0; i < 6; i++) {
    if (!(bitOf[i] & front & screen) || !L->cov[i] || L->w[i] <= 0 || L->h[i] <= 0) continue;
    int ox = bitOf[i] == 2 ? o2x : 0, oy = bitOf[i] == 2 ? o2y : 0;
    int lx = ((mx + ox) % L->w[i] + L->w[i]) % L->w[i], ly = ((my + oy) % L->h[i] + L->h[i]) % L->h[i];
    if (L->cov[i][(size_t)ly * L->w[i] + lx] != 0) return 1;
  }
  return 0;
}
// Is layer `b` (2 BG2, 4 BG3) seen at map pixel (mx, my): on the main screen, or added to it by the sub screen's?
static int hiddenSeen(const CtSceneLayers* L, int b, int mx, int my, int o2x, int o2y) {
  const int front = b == 4 ? 3 : 1;                // (the layers in front of it)
  const int added = (L->subT & b) && (L->blendEn & L->mainT & ~b);
  return !hiddenCovered(L, L->mainT, front, mx, my, o2x, o2y) || (added && !hiddenCovered(L, L->subT, front, mx, my, o2x, o2y));
}
static int hasFrontBg3(const CtSceneLayers* L) {   // (BG3 on the main screen with a priority-1 pixel)
  if (!(L->mainT & 4) || !L->cov[5]) return 0;
  for (int y = 0; y < L->h[5]; y += 2)
    for (int x = 0; x < L->w[5]; x += 2) if (L->cov[5][(size_t)y * L->w[5] + x]) return 1;
  return 0;
}
int fieldHiddenBg(const Field* f, int bits, int still) {
  static const void* lastSd; static uint32_t lastGen; static int lastLoc = -1, lastBits = -1, lastHid;
  static int lastMask[4], wit[2][2], age;          // (wit: per layer, the uncovered sample that showed it)
  if (!f->sd || !(bits & 6)) return 0;
  const int sameRoom = f->sd == lastSd && f->loc == lastLoc && bits == lastBits && f->mx0 == lastMask[0]
                       && f->mx1 == lastMask[1] && f->my0 == lastMask[2] && f->my1 == lastMask[3];
  const uint32_t gen = CtFieldSceneBakeGen(f->sd);
  if (sameRoom && gen == lastGen) return lastHid;         // (the same bake: again)
  CtSceneLayers L; int o2x, o2y, o3x, o3y;
  if (!CtFieldSceneLayers(f->sd, &L) || !CtFieldSceneLayerOffsetsBaked(f->sd, &o2x, &o2y, &o3x, &o3y)) return 0;
  int x0 = f->mx0, x1 = f->mx1, y0 = f->my0, y1 = f->my1;
  if (x1 - x0 > 2048) x1 = x0 + 2048;
  if (y1 - y0 > 2048) y1 = y0 + 2048;
  const int rescanHidden = !sameRoom || (++age & 63) == 0;
  int hid = 0;
  for (int b = 2; b <= 4; b += 2) {
    if (!(bits & b)) continue;
    const int k = b >> 2;
    if (sameRoom && (lastHid & b) && !rescanHidden) { hid |= b; continue; }
    if (b == 4 && (!(still & 4) || f->mx1 - f->mx0 > CAMW) && hasFrontBg3(&L)) { wit[k][0] = -1; continue; }
    if (sameRoom && !(lastHid & b) && wit[k][0] >= 0 && hiddenSeen(&L, b, wit[k][0], wit[k][1], o2x, o2y))
      continue;                                    // (still seen where it was)
    int covered = x1 > x0 && y1 > y0;
    wit[k][0] = wit[k][1] = -1;
    for (int my = y0; covered && my < y1; my += 4)
      for (int mx = x0; covered && mx < x1; mx += 4)
        if (hiddenSeen(&L, b, mx, my, o2x, o2y)) { covered = 0; wit[k][0] = mx; wit[k][1] = my; }
    if (covered) hid |= b;
  }
  if (!sameRoom) age = 0;
  lastSd = f->sd; lastGen = gen; lastLoc = f->loc; lastBits = bits; lastHid = hid;
  lastMask[0] = f->mx0; lastMask[1] = f->mx1; lastMask[2] = f->my0; lastMask[3] = f->my1;
  return hid;
}
// Where the Steam release draws over a room's background (widescreen, a mod): the locations whose background layers (the
// map header's md[1..3]: BG2 / BG3 detached or scrolling on their own) the sides would carry past the room's edge, but
// where the Steam release draws scenery of its own beside the edge: 1 the left side, 2 the right, 3 both.
// tools/steam_bgcover.py prints this table from a Steam copy (location numbers and sides only; none of its data is here),
// with the Steam builder's cases by location applied (steam_wide.py room_cases: no BG2 plane where BG2 is a background).
// Without the Steam margins drawn, such a side ends black past the edge. docs/WIDESCREEN.md, "Past a room's edge".
const struct { uint16_t loc; uint8_t sides; } kSteamCovers[] = {
  {0x008, 3}, {0x014, 3}, {0x01C, 3}, {0x020, 3}, {0x053, 3}, {0x055, 3}, {0x06B, 3}, {0x071, 3}, {0x085, 3}, {0x087, 3},
  {0x0AC, 3}, {0x0B0, 3}, {0x0DD, 2}, {0x0F4, 3}, {0x0F5, 3}, {0x0F6, 3}, {0x0F7, 3}, {0x104, 3}, {0x106, 3}, {0x107, 3},
  {0x109, 3}, {0x110, 3}, {0x133, 3}, {0x15D, 3}, {0x16B, 2}, {0x16C, 1}, {0x16D, 2}, {0x16F, 3}, {0x188, 3}, {0x189, 3},
  {0x18A, 3}, {0x18B, 2}, {0x1AD, 3}, {0x1B0, 3}, {0x1BE, 3}, {0x1C1, 3}, {0x1C9, 3}, {0x1CB, 3}, {0x1D2, 3}, {0x1D3, 3},
  {0x1EF, 3},
};
int fieldSteamCovers(int loc) {
  for (size_t i = 0; i < sizeof kSteamCovers / sizeof kSteamCovers[0]; i++) if (kSteamCovers[i].loc == loc) return kSteamCovers[i].sides;
  return 0;
}
// The Steam margins (a mod: settings.h wideSteamMargins, widext.h; ROADMAP X4): past a room's edge, the strip the Steam
// release draws there, from the player's own ct_wide.dat, baked once per location with the Steam release's tiles and the
// room's palette (CtFieldSceneBakeExt). Its column c is the room's metatile column c - xo. NULL: the option off, or no
// margins here. A fill (one tile everywhere, 266 of the 412 locations: the dark around an interior, the black of space)
// is not scenery: where the room has something of its own past the edge (fieldPastEdge) that shows, and the fill
// stands only where the side would be black; a room that ends in the backdrop itself (Spekkio's, 1D1: a
// black one, the fill green) goes on in it. Plane 3 is BG2's low tiles, which the Steam release scrolls with BG2, so it
// is baked apart (rgb2/cov2) and read at BG2's own scroll (extPixels); plane 4, BG3's, likewise
// (rgb3/cov3, o3x / o3y).
// Does the room itself end in the backdrop, no tile of BG1/BG2 down both edges of its scroll mask?
static int endsInBackdrop(const Field* f) {
  CtSceneLayers L; int o2x, o2y, o3x, o3y;
  if (!CtFieldSceneLayers(f->sd, &L) || !CtFieldSceneLayerOffsetsBaked(f->sd, &o2x, &o2y, &o3x, &o3y) || !(L.mainT & 3)) return 0;
  for (int y = f->my0; y < f->my1; y += 4)
    if (hiddenCovered(&L, L.mainT, 3, f->mx0, y, o2x, o2y) || hiddenCovered(&L, L.mainT, 3, f->mx1 - 1, y, o2x, o2y)) return 0;
  return 1;
}
const FieldWideExtPic* fieldWideExtPic(const Field* f) {
  static FieldWideExtPic p; static uint32_t bakes;
  if (!CtSettingsGet()->wideSteamMargins || !f->sd) return NULL;
  if (p.sd == f->sd && p.loc == f->loc) return p.rgb ? &p : NULL;
  free(p.rgb); free(p.cov); free(p.rgb2); free(p.cov2); free(p.rgb3); free(p.cov3); memset(&p, 0, sizeof p);
  p.sd = f->sd; p.loc = f->loc; p.bake = ++bakes;
  CtWideExt e;
  if (!CtWideExtGet(f->loc, &e)) return NULL;
  p.w = e.w; p.h = e.h; p.xo = (e.w - f->mx1 / 16) / 2; p.mx0 = f->mx0; p.mx1 = f->mx1; p.bg3Flags = e.bg3Flags;
  p.my1 = f->my1;
  { int v0 = 0; p.fill = 1;                         // (one tile in every drawn cell of every plane)
    for (int i = 0; i < 5 * e.w * e.h && p.fill; i++) { int v = e.planes[i]; if (v) { if (!v0) v0 = v; else if (v != v0) p.fill = 0; } }
    if (!v0) return NULL; }                           // (no cell at all, 1D8 / 1D9 / 1E1: no margins here)
  size_t px = (size_t)e.w * 16 * e.h * 16;
  p.rgb = (uint8_t*)malloc(px * 3); p.cov = (uint8_t*)malloc(px); p.rgb2 = (uint8_t*)malloc(px * 3); p.cov2 = (uint8_t*)malloc(px);
  p.rgb3 = (uint8_t*)malloc(px * 3); p.cov3 = (uint8_t*)malloc(px);
  if (!p.rgb || !p.cov || !p.rgb2 || !p.cov2 || !p.rgb3 || !p.cov3 ||
      !CtFieldSceneBakeExt(f->sd, e.planes, e.w, e.h, e.slotChips, e.nMeta, e.metaIds, e.metaCorners, e.pageSheet, e.steamPal, e.bg3Flags, 0x07, p.rgb, p.cov) ||
      !CtFieldSceneBakeExt(f->sd, e.planes, e.w, e.h, e.slotChips, e.nMeta, e.metaIds, e.metaCorners, e.pageSheet, e.steamPal, e.bg3Flags, 0x08, p.rgb2, p.cov2) ||
      !CtFieldSceneBakeExt(f->sd, e.planes, e.w, e.h, e.slotChips, e.nMeta, e.metaIds, e.metaCorners, e.pageSheet, e.steamPal, e.bg3Flags, 0x10, p.rgb3, p.cov3)) {
    free(p.rgb); free(p.cov); free(p.rgb2); free(p.cov2); free(p.rgb3); free(p.cov3);
    p.rgb = p.cov = p.rgb2 = p.cov2 = p.rgb3 = p.cov3 = NULL; return NULL;
  }
  // (a fill is one flat colour: its ink, or the backdrop's, 0)
  for (size_t q = 0; p.fill && q < px; q++) if ((p.cov[q] | p.cov2[q] | p.cov3[q])) { p.fillInk = p.cov[q] ? p.rgb[q * 3] : p.cov2[q] ? p.rgb2[q * 3] : p.rgb3[q * 3]; break; }
  if (p.fill && endsInBackdrop(f)) p.fillInk = 0;
  return &p;
}
const FieldWideExtPic* fieldWideExtFrame(const Field* f) {
  const FieldWideExtPic* p = fieldWideExtPic(f);
  if (p && f->vm)
    fieldWideCrowdStep(p->loc, p->bake, CtSceneMem7E(f->vm), g_fieldVram, CtSettingsGet()->sceneAdjust, p->rgb, p->cov, p->w * 16, p->h * 16);
  return p;
}
// The backdrop, CGRAM 0 (the field's last upload, C0/712E: the frame's palette part), as RGB: what shows under the
// margins where nothing is drawn.
void fieldBackdropRgb(uint8_t* out) {
  uint16_t c0 = g_framePalette.cgram[0];
  for (int ch = 0; ch < 3; ch++) { int v = (c0 >> (5 * ch)) & 31; out[ch] = (uint8_t)((v << 3) | (v >> 2)); }
}
// Is map column mx inside the margins' own columns (the Steam release's 4 to 6 a side, xo columns beside each edge of
// the room's scroll mask)? Past them the margins have no say (the 16:9 side is 71 px, wider than the fair's 64). The
// margins' array is laid from the map's column 0, so a room that does not begin at the map's left edge has the map's
// other rooms in it on its left. (*lo: the left side's first map column of them, *hi: the right side's first past them.)
void fieldWideExtCols(const FieldWideExtPic* p, int* lo, int* hi) {
  static int dx = -99999, dxl, dxr;                 // (extPixels' study knobs, the same place)
  if (dx == -99999) { dx = getenv("CT_WIDE_EXT_DX") ? atoi(getenv("CT_WIDE_EXT_DX")) : 0;
                      dxl = getenv("CT_WIDE_EXT_DXL") ? atoi(getenv("CT_WIDE_EXT_DXL")) : 0;
                      dxr = getenv("CT_WIDE_EXT_DXR") ? atoi(getenv("CT_WIDE_EXT_DXR")) : 0; }
  *lo = p->mx0 - p->xo * 16 + dx + dxl; *hi = p->mx1 + p->xo * 16 + dx + dxr;
}
int fieldWideExtInCols(const FieldWideExtPic* p, int mx) {
  int lo, hi; fieldWideExtCols(p, &lo, &hi);
  return mx >= lo && mx < hi;
}
// The map columns the room's margins reach, for the camera (fieldWideViewX): 0 = no margins drawn here.
int fieldWideExtSpan(const Field* f, int* lo, int* hi) {
  const FieldWideExtPic* p = fieldWideExtPic(f);
  if (!p) return 0;
  fieldWideExtCols(p, lo, hi);
  return 1;
}
static int wrapTo(int v, int n) { return (unsigned)v < (unsigned)n ? v : (v % n + n) % n; }
// The margins' pixels at map pixel (mx, my), a column of theirs (fieldWideExtInCols): c[1] BG1's planes (at[1]: 1 a low tile,
// under the sprites, 2 a high one, over them; scene.c CtFieldSceneBakeExt), and at their layers' scroll `o`, wrapping down
// the map's height as the layers do, c[2] BG2's (at[2]) and c[3] BG3's (at[3]: 4, 12 for a priority-1 tile, 32 for the
// colour 0 of an opaque cell); 0 = nothing. A BG2 or BG3 the ROM marks a background (`live`, fieldBeyondLayers) is drawn
// live instead: the margins hold one still picture of it, and it moves.
static void extPixels(const FieldWideExtPic* p, int mx, int my, const int o[4], int live, uint8_t c[4][3], int at[4]) {
  static int dx = -99999, dy, dxl, dxr;            // CT_WIDE_EXT_DX / _DY (+ _DXL / _DXR per side): pixels added to the
  if (dx == -99999) { dx = getenv("CT_WIDE_EXT_DX") ? atoi(getenv("CT_WIDE_EXT_DX")) : 0;    //   margins' place (study knobs)
                      dy = getenv("CT_WIDE_EXT_DY") ? atoi(getenv("CT_WIDE_EXT_DY")) : 0;
                      dxl = getenv("CT_WIDE_EXT_DXL") ? atoi(getenv("CT_WIDE_EXT_DXL")) : 0;
                      dxr = getenv("CT_WIDE_EXT_DXR") ? atoi(getenv("CT_WIDE_EXT_DXR")) : 0; }
  at[1] = at[2] = at[3] = 0;
  const uint8_t* pal = CtFieldScenePalette(p->sd);   // (a pixel holds its CGRAM index: the live palette colours it)
  if (!pal) return;
  mx -= dx + (mx < p->mx0 ? dxl : dxr); my -= dy;
  const int ex = mx + p->xo * 16, W = p->w * 16, H = p->h * 16;
  if (ex >= 0 && ex < W && my >= 0 && my < (H < p->my1 ? p->my1 : H)) {
    const size_t q = (size_t)(my < H ? my : H - 16 + (my & 15)) * W + ex;   // (margins shorter than the room, 149: their last row again)
    if (p->cov[q]) { memcpy(c[1], pal + p->rgb[q * 3] * 3, 3); at[1] = p->cov[q]; }
  }
  if (!(live & 2) && ex + o[0] >= 0 && ex + o[0] < W) {
    const size_t q = (size_t)wrapTo(my + o[1], H) * W + ex + o[0];
    if (p->cov2[q]) { memcpy(c[2], pal + p->rgb2[q * 3] * 3, 3); at[2] = 4; }
  }
  if (!(live & 4) && ex + o[2] >= 0 && ex + o[2] < W) {
    const size_t q = (size_t)wrapTo(my + o[3], H) * W + ex + o[2];
    if (p->cov3[q]) { memcpy(c[3], pal + p->rgb3[q * 3] * 3, 3); at[3] = p->cov3[q] == 1 ? 32 : (p->cov3[q] & 8) ? 12 : 4; }
  }
}
// The glow's lowest row gives way to the air's band (a mod, the Steam margins' look of the Black Omen's exterior, 06B: the
// owner, 2026-12-15, as the panorama's sides draw it -- src/scene_art.c horizonPx, 2026-10-25): where a location's BG3
// plane is a table the Steam executable draws see-through (CT_WIDEXT_BG3_PLANE2: 06B's band), a pixel of the margins'
// priority planes (the glow) with none of them under it is drawn as the band over what lies below -- the glow's dark
// last row stood as a pixel's gap between its white line and the band. 1 = that pixel (fieldPastEdge takes the BG3 plane's).
int fieldWideExtGlowEnd(const FieldWideExtPic* p, int mx, int my) {
  if (!(p->bg3Flags & CT_WIDEXT_BG3_PLANE2) || !fieldWideExtInCols(p, mx)) return 0;
  int ex = mx + p->xo * 16, W = p->w * 16, H = p->h * 16;
  if (ex < 0 || ex >= W || my < 0 || my + 1 >= H) return 0;
  size_t q = (size_t)my * W + ex;
  return p->cov[q] == 2 && !p->cov[q + (size_t)W];
}
// ...and the room's own picture and its frames between (CtFieldSceneSetGlowBand, CtMotFrame.glow) do the same there.
int fieldWideGlowBand(const Field* f) {
  const FieldWideExtPic* p = fieldWideExtPic(f);
  return p && (p->bg3Flags & CT_WIDEXT_BG3_PLANE2);
}
// The widescreen's still backdrop (a mod): a layer the ROM detaches from the camera ($1D36 bit 1 BG2 / bit 2 BG3: the map
// header's md[1] bits 4/5, C0/A3A9-A3BF) and moves neither at a speed of its own ($1D37/$1D38, $1D39/$1D3A: md[2]/md[3])
// nor by op E6's drift ($1D26-$1D29) never moves on the screen: its 256 columns are all of it, painted for them (the
// Skywalk's sky, 01C, 05A, 15B). Past them the PPU would repeat its period with a seam at each edge, so the widescreen's
// sides mirror it instead: the bake (scene.c CtFieldSceneSetStill), the layers drawn past the room's edge
// (fieldStillCol), the frames between (fieldnative.c). A layer that moves is painted to repeat, so it repeats.
// It stands still on the wide screen: its 256 columns in the picture's middle, where the view is except at a room's edge
// (fieldWideViewX, the Steam release's clamped camera).
int g_wideStill, g_wideStillVx, g_wideStillVw;   // this frame's still layers (BL2 2, BL3 4), the 256 view's map
                                                        //   column, and the map column of the picture's middle 256
int fieldWideStillBits(const uint8_t* pg) {
  int det = pg[FR_LAYER_DETACHED], bits = 0;
  if ((det & 0x02) && !pg[FV_LAYER_OWN_SPEED] && !pg[FV_LAYER_OWN_SPEED + 1] && !pg[FV_SCROLL_DRIFT + 2] && !pg[FV_SCROLL_DRIFT + 3]) bits |= 2;
  if ((det & 0x04) && !pg[FV_LAYER_OWN_SPEED + 2] && !pg[FV_LAYER_OWN_SPEED + 3] && !pg[FV_SCROLL_DRIFT + 4] && !pg[FV_SCROLL_DRIFT + 5]) bits |= 4;
  return bits;
}
// The map column layer `bit` is sampled at for map column mx: a still backdrop's, held to the picture's middle and
// mirrored past it.
int fieldStillCol(int bit, int mx) {
  if (!(g_wideStill & bit)) return mx;
  int s = ((mx - g_wideStillVw) % 512 + 512) % 512;
  return g_wideStillVx + (s < 256 ? s : 511 - s);
}
// BG3's scroll a line at a time (HDMA channel 3; set where the layer offsets are, each frame): canvas row g_bg3RowY0 + r
// shows BG3 g_bg3RowDx[r] pixels further along than its offset.
int16_t g_bg3RowDx[CAMH]; int g_bg3RowOn, g_bg3RowY0;
// Past a room's edge (the widescreen, where fieldWideMask keeps the edge): the map there holds other rooms, but a
// background -- a layer the ROM detaches from the camera or scrolls at a speed of its own -- goes on past the edge. The
// ROM marks them: C0/A33B's layer decode sets $1D36 (detached: bit 1 BG2, bit 2 BG3 -- the skywalk's sky 01C, Flea's
// stars 0AD) and $1D35 (its own speed -- 0AD's stars, Death Peak's snow 104). Those layers are drawn there, the top
// opaque one (else the backdrop colour); with none, the side is black. A layer merely offset from BG1 is the room's
// (0DB's chamber, shaken by the machine's fall, has $1D35 = $1D36 = 0).
// Bits as the bake's (BL2 2, BL3 4); g_wideBg is this frame's (the field's page, or the fight's saved one).
int g_wideBg;
int fieldBeyondLayers(void) { return g_wideBg; }
// A layer that goes on past the edge (bit 2 BG2, 4 BG3), at map pixel (mx, my): 0 nothing, 4 a pixel, 12 one of a
// priority-1 tile.
static int beyondPx(const CtSceneLayers* L, int bit, int mx, int my, int ox, int oy, uint8_t* out) {
  if (bit == 4 && g_bg3RowOn && my >= g_bg3RowY0 && my - g_bg3RowY0 < CAMH) ox += g_bg3RowDx[my - g_bg3RowY0];
  const int col = fieldStillCol(bit, mx) + ox;
  for (int k = 1; k >= 0; k--) {
    const int i = bit == 2 ? 1 + 2 * k : 5 * k;    // (CtSceneLayers' order: BG2 1 / 3, BG3 0 / 5)
    if (!L->rgb[i] || L->w[i] <= 0 || L->h[i] <= 0) continue;
    const size_t q = (size_t)wrapTo(my + oy, L->h[i]) * L->w[i] + wrapTo(col, L->w[i]);
    if (L->cov[i][q]) { memcpy(out, L->rgb[i] + q * 3, 3); return k ? 12 : 4; }
  }
  return 0;
}
// The room's own map past its edge, for the colour math: its void is tiles of BG1/BG2, or nothing (the backdrop). The map's
// layer at the edge, on that row, tells.
int fieldPastEdgeLayer(const CtFrameMap* m, int mx, int my) {
  const CtFrameEdge* e = &m->edge;
  if (!m->cov || m->covW <= 0 || m->covH <= 0) return 1;
  const int x = mx < e->x0 ? e->x0 : mx >= e->x1 ? e->x1 - 1 : mx, y = my < e->y0 ? e->y0 : my >= e->y1 ? e->y1 - 1 : my;
  return m->cov[(size_t)((y % m->covH + m->covH) % m->covH) * m->covW + (size_t)((x % m->covW + m->covW) % m->covW)];
}
// A fight's flash is written into the arena's colours (its CGRAM rows 2-7: ops 80 1A, 80 1C and the fades back), which the black
// past the room has none of: a room gone white ended in black bars, with the beam or the ring that is math still on them. The
// black goes as far to white as every row has gone since the fight began (the least of the rows: one row's own glow is not a flash).
void fieldFightDark(const uint8_t* pal, int fight, uint8_t* out) {
  static uint8_t rest[8][3]; static int kept;
  memset(out, 0, 3);
  if (!fight || !pal) { kept = 0; return; }
  uint8_t low[8][3]; memset(low, 0xFF, sizeof low);
  for (int i = 2 * 16; i < 8 * 16; i++) for (int k = 0; k < 3; k++) if ((i & 15) && pal[i * 3 + k] < low[i >> 4][k]) low[i >> 4][k] = pal[i * 3 + k];
  if (!kept) { memcpy(rest, low, sizeof rest); kept = 1; }
  for (int k = 0; k < 3; k++) {
    int least = 31;
    for (int r = 2; r < 8; r++) {
      const int from = rest[r][k] >> 3, up = (low[r][k] >> 3) - from;
      if (from >= 31) continue;
      const int v = up <= 0 ? 0 : 31 * up / (31 - from);
      if (v < least) least = v;
    }
    out[k] = (uint8_t)(least << 3 | least >> 2);
  }
}
// The room's void past its edge: black, or the margins' fill.
void fieldPastVoid(const CtFrameEdge* e, uint8_t* out) {
  const FieldWideExtPic* p = e->ext;
  if (!p || !p->fill) memcpy(out, e->dark, 3);
  else if (!p->fillInk) fieldBackdropRgb(out);
  else memcpy(out, CtFieldScenePalette(p->sd) + p->fillInk * 3, 3);
}
// One pixel past the room's edge, composed as the PPU composes one in the room (field_wide.h FieldPastPx): what stands
// there -- the margins' planes, the backgrounds going on (`backs`), the room's void -- is put on the main screen and on the
// sub screen by TM / TS, each takes its top layer, and fieldPastEdgeMath then does the colour math. The room's void is
// black, opaque BG1/BG2 (a margin of one tile everywhere, a fill, is its picture): a background of the main screen goes on
// over it, and on the sub screen it is what that background is halved with (the domes' fog, 0DA). `inY`: inside the
// mask's rows, where the margins are; `o`: BG2's and BG3's offsets there (o2x, o2y, o3x, o3y).
int fieldPastEdge(const CtFrameMap* map, const int o[4], int mx, int my, int backs, int inY, FieldPastPx* q) {
  static const CtSceneLayers noL;
  const CtFrameEdge* e = &map->edge; const CtSceneLayers* L = map->layers ? map->layers : &noL;
  const FieldWideExtPic* p = e->ext && inY && fieldWideExtInCols(e->ext, mx) ? e->ext : NULL;
  uint8_t c[4][3] = { { 0 } };                     // the void's colour, BG1's (or a high tile's), BG2's, BG3's
  int c1 = 0, c2 = 0, c3 = 0, fill = 0;            // ...and what of each is there: c1 2 = a high tile, c3 4 / 12 as beyondPx
  if (inY) fieldPastVoid(e, c[0]);
  if (p) {
    int at[4]; extPixels(p, mx, my, o, e->bgX, c, at);
    c1 = at[1]; c2 = at[2]; c3 = at[3];
    if (c1 == 2 && c3 && fieldWideExtGlowEnd(p, mx, my)) c1 = 0;   // (the glow's lowest row: the band's)
    if (p->fill && (c1 | c2 | c3)) { fill = c2 && !c1 ? 2 : 1; if (p->fillInk) memcpy(c[0], c[c1 ? 1 : c2 ? 2 : 3], 3); c1 = c2 = c3 = 0; }
  }
  const int drawn = c1 | c2 | c3, live = drawn ? (e->bg & 4) | (e->bgX & 2) : backs;
  if (c1 && (L->mainT & 1)) c2 = 0;                // (the margins' BG2 under their BG1 is drawn to be hidden: no sub pixel)
  if (c3 == 32) c3 = 0;
  int going = 0;
  if (!c2 && (live & 2)) going = c2 = beyondPx(L, 2, mx, my, o[0], o[1], c[2]);
  // (the room's BG2 going on under the margins where they draw nothing of theirs, or only what the main screen does not hold)
  else if (!c2 && p && !fill && (drawn ? !c1 || !(L->mainT & 1) : !backs) && (L->mainT & 2)) going = c2 = beyondPx(L, 2, mx, my, o[0], o[1], c[2]);
  if (!c3 && (live & 4) && (!drawn || (e->bgX & 4) || e->wrapX)) c3 = beyondPx(L, 4, mx, my, o[2], o[3], c[3]);
  const int lay1 = c1 == 2 && !(L->mainT & 1) ? 2 : 1;   // (a high tile is BG1's or BG2's: the margins do not say which)
  int top[2]; const int T[2] = { L->mainT, L->subT };
  for (int s = 0; s < 2; s++)
    top[s] = (T[s] & 4) && (c3 & 8) ? 3 : c1 && (T[s] & lay1) ? 1 : c2 && (T[s] & 2) ? 2 : (T[s] & 4) && c3 ? 3 : 0;
  if (!top[0] && top[1] == 1 && !(live & L->mainT)) { top[0] = 1; top[1] = 0; }   // (a margin the main screen does not hold)
  const int voidHere = !drawn;
  if (voidHere && (T[1] & 3) && top[1] == 3 && !(c3 & 8)) top[1] = 0;             // (the void is over BG3's low tiles there)
  q->hasSub = top[1] ? 1 : voidHere && (T[1] & 3) ? (top[0] ? 1 : 2) : 0;
  q->subLay = (uint8_t)(top[1] == 1 ? lay1 : top[1] == 2 ? 2 : top[1] ? 4 : 0);
  memcpy(q->sub, c[top[1]], 3);
  if (top[0]) {
    memcpy(q->rgb, c[top[0]], 3);
    q->lay = q->fixLay = (uint8_t)(top[0] == 1 ? lay1 : top[0] == 2 ? 2 : 4);
  } else {
    if (fill && !((backs & 4) && !(T[0] & 3))) memcpy(q->rgb, c[0], 3);
    else if (backs) memcpy(q->rgb, L->backdrop, 3);
    else if (p) fieldBackdropRgb(q->rgb);
    else memcpy(q->rgb, e->dark, 3);
    q->lay = (uint8_t)((T[0] & 3) ? (T[0] & 3) : 0x20);
    q->fixLay = fieldPastEdgeLayer(map, mx, my) ? q->lay : 0x20;
  }
  if (drawn) return q->from = c1 == 2 ? PAST_HIGH : !c1 && c2 && !going ? PAST_LOW2 : PAST_LOW;
  if (top[0]) return q->from = top[0] == 2 && !(live & 2) ? PAST_GOING : PAST_LIVE;
  return q->from = fill ? fill == 2 ? PAST_LOW2 : PAST_LOW : p && !backs ? PAST_BACKDROP : PAST_VOID;
}
// The colour math of that pixel, as a pixel of the room gets it from the bake and from fieldColWindowApply: the sub
// screen's pixel, or the fixed colour (a flash, a tint) where there is none, inside the colour window when one is up.
// `fw` NULL: the bake's alone (a fight's picture takes its own math after). x: the picture's column; line: the window's row.
void fieldPastEdgeMath(const CtFrameMap* map, const CtFrameWindows* fw, int x, int line, FieldPastPx* q) {
  const CtSceneLayers* L = map->layers;
  if (fw && fw->colOn) {
    const int l = (fw->colL[line] < 0 ? 0 : fw->colL[line]) + g_fx, r = (fw->colR[line] >= CAMW ? CAMW - 1 : fw->colR[line]) + g_fx;
    const int in = x >= l && x <= r, useSub = fw->colAddSub && q->hasSub;
    if (fw->colPrevent == 3 || (fw->colPrevent == 1 && !in) || (fw->colPrevent == 2 && in) || !(fw->colMath & q->fixLay)) return;
    const uint8_t fix[3] = { (uint8_t)(fw->colFix[0] << 3), (uint8_t)(fw->colFix[1] << 3), (uint8_t)(fw->colFix[2] << 3) };
    CtLayerMix(q->rgb, useSub ? q->sub : fix, fw->colMath & 0x80, useSub ? fw->colMath & 0x40 : fw->colHalf);
    return;
  }
  if (L && q->hasSub == 1 && (q->lay == 0x20 ? L->backEn : q->lay & L->blendEn)) CtLayerMix(q->rgb, q->sub, L->subOp, L->half);
  else if (fw && fw->colFixMap && (fw->colMath & q->fixLay) && !(fw->colAddSub && (q->hasSub || !map->subRgb))) {
    const uint8_t fix[3] = { (uint8_t)(fw->colFix[0] << 3), (uint8_t)(fw->colFix[1] << 3), (uint8_t)(fw->colFix[2] << 3) };
    CtLayerMix(q->rgb, fix, fw->colMath & 0x80, fw->colHalf);
  }
}
