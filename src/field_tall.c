// The field's extra lines and widescreen sides (field_tall.h). Moved out of field.c unchanged (docs/ROADMAP.md D8).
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
#include "field_vm.h"     // ct_vm.c / scene.c calls kept out of the oracle's headers
#include "ct_cpu_infra.h"    // the oracle, linked in for CT_FIELDLOCK
#include "ct_lake_state.h"
#include "battle.h"      // the battle module (the op 0xD8 handoff)
#include "objslot.h"     // FD/E292, FD/E39C: the location's colour animation records
#include "settings.h"    // player options (ct_settings.ini)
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
#include "world_pic.h"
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
#include "field_audioloop.h"
#include "field_wide.h"
#include "field_bcompose.h"
#include "field_worldloop.h"
#include "field_tall.h"
#include "field_maphd.h"
#include "hdraster.h"
#include "field_flow.h"      // fieldWideObjFrame: the frame the sides show an object in

// The field's extra lines (a mod: the display's picture, settings.h CT_WIDE_DISPLAY; docs/ROADMAP.md R2): a picture
// taller than the 224 lines (hostPicH) shows the field's map above and below the game's view, as the widescreen's sides
// show it beside the view. Only the field draws them (not a fight, the world map, a menu or a stage: black, R5-R6), and
// with them its lines 211-223 too (the V-IRQ's blank would cut a black band through the picture; "Fill the bottom lines"'
// hold keeps a room's last row on the view's last line).
int fieldTallOn(const FieldMain* fm) {
  return hostPicH() > CAMH && !fm->battlePhase && !fm->battleTest && !fm->inWorld && !fm->gameOver;
}
// The field's taller picture is presented this frame (the frame's own picture: no gate warp, sequence, loader, naming or
// ATB gate over it).
// ...and a fight's (R6): the arena is the room's map, the fight's camera inside it; its HUD strip and message window are
// boxes (R5's). CT_TALL_NOBATTLE (measurement): black bands, as before.
int tallNoBattle(void) { static int v = -1; if (v < 0) v = getenv("CT_TALL_NOBATTLE") ? 1 : 0; return v; }
int fieldTallBattle(const FieldMain* fm) {
  return hostPicH() > CAMH && fm->battlePhase && !fm->battleTest && !fm->inWorld && !fm->gameOver && fm->f.vm &&
         !fm->gwN && !(fm->seqId >= 0 && fm->seqOpen != 0) && !tallNoBattle();
}
int fieldTallPresented(const FieldMain* fm) { return fieldTallShown(fm) || fieldTallBattle(fm); }
int fieldTallViewYOf(const FieldMain* fm, int H) {
  return fieldTallViewY(&fm->f, H, fm->battlePhase ? fm->camy : fm->mot->camY);
}
int fieldTallBright(const CtFrameScreen* s) {    // (the frame's brightness: a fight's is its $2100)
  return s->over == 2 ? s->levelOver : s->motLevel;
}
int fieldTallShown(const FieldMain* fm) {
  return fieldTallOn(fm) && !fm->gwN && !(fm->seqId >= 0 && fm->seqOpen != 0) && fm->ldrCur < 0 && fm->nameId < 0 && !fm->atbGate;
}
// CT_TALL_NOBOX (measurement): the taller picture's boxes left in the view, at the SNES's lines (before R5).
int tallNoBox(void) { static int v = -1; if (v < 0) v = getenv("CT_TALL_NOBOX") ? 1 : 0; return v; }
// CT_TALL_NOWORLD (measurement): the world map's extra lines black (before R6).
int tallNoWorld(void) { static int v = -1; if (v < 0) v = getenv("CT_TALL_NOWORLD") ? 1 : 0; return v; }
// The band's part of the figures that take other art (hdraster.h), for a frame that shows any there, and its pixel in the
// taller picture's row r and column x, which something stands over: that art stays under it.
static CtHdFrame* tallHd(const FieldMain* fm, int side) {
  CtHdFrame* const h = fm->hd && fm->hd->on ? fm->hd->extra[side] : NULL;
  return h && h->on ? h : NULL;
}
static void tallHdOver(const FieldMain* fm, int r, int x) {
  const int side = r > g_tallVy, y = side ? r - g_tallVy - CAMH : r;
  fieldMapHdExtraOver(fm, side, x, y);
  CtHdFrame* const h = tallHd(fm, side);
  if (h && h->live && y < h->rows) h->own[(size_t)y * h->w + x] = CT_MOT_FIXED;
}
// The boxes in the taller picture (a mod, R5): a screen-fixed box (the dialogue window, the choice box), taken out of the
// view as it was drawn (fillBoxEnd: g_tallBoxPx / g_tallBoxM), stands in proportion of the H lines as "Fill the bottom
// lines" places it in 224 (fillBoxDyOf): the SNES's box at `top` of the 211 lines a box shares, h lines tall, goes to
// row top + (H - 211) * top / (211 - h) -- the top window (line 8) near the picture's top, the bottom one (131, its last
// line 210) on the picture's last line. Its pixels go over the view's lines it reaches (band 0: before the motion settle,
// so the frames between keep them) and over the extra lines (band 1: fieldTallRows), at the screen's middle, with the
// frame's brightness. A frame whose taller picture is not shown puts the box back at its own lines.
void fieldTallBoxPlace(FieldMain* fm, uint8_t* shown, int w, int band) {
  if (!g_tallBoxOn || !g_tallBoxN || !shown) return;
  const int H = hostPicH();
  const int tall = H > CAMH && fm->mot && fieldTallPresented(fm) && w == hostWideW();
  if (band && !tall) return;
  const int vy = tall ? fieldTallViewYOf(fm, H) : 0;
  const int xc = w > CAMW ? (fm->battlePhase ? g_bwXc : fm->wideXc) : 0, bright = fieldTallBright(&g_frameScreen);
  for (int k = 0; k < g_tallBoxN; k++) {
    if (g_tallBoxTop[k] < 0) continue;
    const int top = g_tallBoxAt[k], h = g_tallBoxAtH[k], room = 211 - h;
    int dy = 0;
    if (tall) {
      if (room > 0 && top >= 0) dy = ((H - 211) * top + room / 2) / room;
      if (top + dy + h > H) dy = H - h - top;
    }
    for (int y = g_tallBoxTop[k]; y < g_tallBoxTop[k] + g_tallBoxH[k] && y < CAMH; y++) {
      const int r = y + dy;                            // (its row in the taller picture; the view's is r - vy)
      if (r < 0 || r >= (tall ? H : CAMH)) continue;
      const int inView = r >= vy && r < vy + CAMH;
      if (inView == band) continue;
      uint8_t* o = band ? g_tallPic + (size_t)r * w * 3 : shown + (size_t)(r - vy) * w * 3;
      for (int x = 0; x < CAMW; x++) {
        if (g_tallBoxM[y * CAMW + x] != k + 1) continue;
        const uint8_t* q = g_tallBoxPx + ((size_t)y * CAMW + x) * 3;
        uint8_t* d = o + (size_t)(xc + x) * 3;
        for (int c = 0; c < 3; c++) d[c] = (uint8_t)(bright >= 15 ? q[c] : bright <= 0 ? 0 : q[c] * bright / 15);
        if (band) tallHdOver(fm, r, xc + x);
        else if (fm->mot && fm->mot->w == w) { const size_t i = (size_t)(r - vy) * w + xc + x; fm->mot->own[i] = CT_MOT_FIXED; fm->mot->world[i] = 0; }
      }
    }
  }
}
// The world's extra lines (a mod, R6): the map's rows above and below the view, composed by the world's own pass with
// the picture moved by the band's lines (frame.h CtFrameWorldView.y0: the map's rows from a tilemap built round the moved
// camera, each per-line table at its nearest view line, the objects from their uncut pieces), with the frame's
// brightness and its nearest line's curtain. The world wraps: the view stands in the picture's middle. Not under the
// mode-7 pictures (the time gauge, the world map) nor the menu's shell: black there.
int fieldTallWorldOn(const FieldMain* fm) {
  return g_hostInteractive && hostPicH() > CAMH && fm->wd.wram && fm->inWorld && !fm->battlePhase && !fm->gameOver &&
         fm->menuPhase != 2 && !fm->owGaugePh && !fm->owMapPh && (g_owFrameLines.bgmode & 7) != 7 && !tallNoWorld();
}
// A stage's taller picture (the race, the endings: seq_pic.c drew its extra lines into g_seqTall).
int fieldTallStageRows(const uint8_t* shown, int w) {
  const int H = CAMH + g_seqTallTop + g_seqTallBottom;
  if (H != hostPicH()) return 0;
  const size_t n = (size_t)w * H * 3;
  if (g_tallN < n) { free(g_tallPic); g_tallPic = (uint8_t*)malloc(n); g_tallN = g_tallPic ? n : 0; }
  if (!g_tallPic) return 0;
  g_tallW = w; g_tallH = H; g_tallVy = g_seqTallTop;
  memcpy(g_tallPic, g_seqTall, (size_t)w * g_seqTallTop * 3);
  memcpy(g_tallPic + (size_t)g_seqTallTop * w * 3, shown, (size_t)w * CAMH * 3);
  memcpy(g_tallPic + (size_t)(g_seqTallTop + CAMH) * w * 3, g_seqTall + (size_t)g_seqTallTop * w * 3, (size_t)w * g_seqTallBottom * 3);
  return 1;
}
int fieldTallWorldRows(FieldMain* fm, const CtFrameWindows* fw, const uint8_t* shown, int w, int X0, int bright) {
  const int H = hostPicH();
  if (w > FIELD_WMAX || !fieldTallWorldOn(fm)) return 0;
  const size_t n = (size_t)w * H * 3;
  if (g_tallN < n) { free(g_tallPic); g_tallPic = (uint8_t*)malloc(n); g_tallN = g_tallPic ? n : 0; }
  if (!g_tallPic) return 0;
  const int vy = (H - CAMH) / 2, nb = H - CAMH - vy;
  g_tallW = w; g_tallH = H; g_tallVy = vy;
  memcpy(g_tallPic + (size_t)vy * w * 3, shown, (size_t)w * CAMH * 3);
  static uint8_t band[FIELD_WMAX * CAMH * 3];
  static uint16_t viewMap[2][CT_WORLD_VIEW_W * 32];
  static CtWorldStream stm;
  const CtWorldCam* cs = fm->wd.haveShow ? &fm->wd.camShow : &fm->wd.cam;
  const uint8_t* eg[2] = { NULL, NULL };
  if (CtSettingsGet()->sceneAdjust && fm->wd.extOn && w > CAMW) owExtGrids(&fm->wd, eg);
  uint8_t bd[3]; for (int c = 0; c < 3; c++) bd[c] = (uint8_t)(bright >= 15 ? fw->wipeBd[c] : bright <= 0 ? 0 : fw->wipeBd[c] * bright / 15);
  for (int side = 0; side < 2; side++) {
    const int rows = side ? nb : vy, y0 = side ? -(CAMH - nb) : 0;   // (the band's rows; the moved picture's first row)
    if (rows <= 0) continue;
    const int shift = side ? nb : -vy;                 // (row y of the moved picture shows the view's line y + shift)
    CtWorldCam c2 = *cs; c2.bg1v = (uint16_t)(c2.bg1v + shift); c2.bg2v = (uint16_t)(c2.bg2v + shift);
    memset(&stm, 0, sizeof stm); stm.ext[0] = eg[0]; stm.ext[1] = eg[1];
    CtWorldTilemapViewInto(&stm, fm->wd.wram, &c2, viewMap);
    CtFrameWorldView vw = ctFrameWorldViewSnes(&g_owFrameMap);
    if (stm.view) { vw.cell[0] = stm.view[0]; vw.cell[1] = stm.view[1]; vw.cols = CT_WORLD_VIEW_W; }
    vw.W = w; vw.X0 = X0; vw.y0 = shift; vw.band = 1;
    worldComposeAt(band, &vw, &g_owFrameMap, &g_owFramePalette, &g_owFrameLines, fw, &g_owFrameObjs);
    for (int r = 0; r < rows; r++) {                   // (the band's row r: the moved picture's row r - y0)
      const int my = r - y0, ty = side ? vy + CAMH + r : r;
      uint8_t* o = g_tallPic + (size_t)ty * w * 3;
      const uint8_t* q = band + (size_t)my * w * 3;
      if (bright <= 0) { memset(o, 0, (size_t)w * 3); continue; }
      if (bright >= 15) memcpy(o, q, (size_t)w * 3);
      else for (int i = 0; i < w * 3; i++) o[i] = (uint8_t)(q[i] * bright / 15);
      const int ny = side ? CAMH - 1 : 0;              // (the curtain: its nearest line's, across the width)
      if (fw->wipeOn[ny]) {
        int L0 = wideWipeEdge(fw->wipeL[ny], w), R0 = wideWipeEdge(fw->wipeR[ny], w);
        if (w == CAMW) { L0 = fw->wipeL[ny]; R0 = fw->wipeR[ny]; }
        for (int x = L0 < 0 ? 0 : L0; x <= R0 && x < w; x++) memcpy(o + (size_t)x * 3, bd, 3);
      }
    }
  }
  return 1;
}
// Where the game's 224 lines stand in the H-line picture: the vertical twin of fieldWideViewX (the Steam release's clamp,
// turned vertical). The view is centred on the ROM's camera and the picture is held inside the room's vertical scroll
// mask, so a room's top and bottom stand at the screen's edges; a room shorter than the picture is held at its middle
// (the bands past its top and bottom: fieldTallRows). A room as tall as its map wraps: centred. The ROM's camera is
// untouched: only the view moves in the picture.
int fieldTallViewY(const Field* f, int H, int camy) {
  const int m0 = (H - CAMH) / 2, m1 = H - CAMH - m0;
  if (f->my1 - f->my0 > f->H) return m0;
  const int lo = f->my0 + m0, hi = f->my1 - CAMH - m1;
  const int shown = lo > hi ? (lo + hi) >> 1 : camy < lo ? lo : camy > hi ? hi : camy;
  const int vy = camy - shown + m0;
  return vy < 0 ? 0 : vy > H - CAMH ? H - CAMH : vy;
}
// The objects in the extra lines (a mod, R3): the band of `rows` picture lines from row `top` (above the view, or below
// it), drawn over the band's map the way the sides draw the objects past the view (fieldWideLatchFrame): from the sprite
// sheets, picture only. An object the ROM draws this frame (its draw gate, actorAf; the lead's $0F01) shows the frame
// the view shows, so a sprite crossing the view's edge goes on whole; one outside the ROM's window ($1B00 bit 7 clear:
// C0/A88D latches only near the view) is animated by its own playback (tallPlay), as the sides' are, and nothing is
// written. Its colours are its OBJ palette row ($0F81,X), or outside that window those the mods keep for it (fieldWideObjRow);
// its halves' priorities the stored pair $0C00 / $0C01: a
// priority-0/1 half loses to BG1/BG2 where the bake's level says so (the stencil), and BG1/BG2's priority tiles and
// BG3's priority-1 pixels go back over a sprite after (the foreground pass) unless a priority-3 half is in front. The
// order: the ROM's draw list's, as in the view (fieldWidePaintKey).
static CtFrameSheetObjs g_tallObjs[2];   // the objects of the lines above the view, and below it
CtHdLines g_tallLines[2] = { { &g_tallObjs[0], 0, 0 }, { &g_tallObjs[1], 0, 0 } };
static int g_tallReady;                  // ...filled for lines not drawn yet
static int tallNoObj(void) {             // (CT_TALL_NOOBJ, measurement: the lines without them)
  static int no = -1; if (no < 0) no = getenv("CT_TALL_NOOBJ") ? 1 : 0;
  return no;
}
// The part of the objects in the extra lines, each band its own: before the view's sprites are drawn (which figures take
// other art is settled there for all of the picture), or, where the view was not drawn again, before the lines are.
void fieldTallObjsFill(FieldMain* fm, const CtFrameMap* map, int w) {
  const int held = fm->modObjsHeld || fm->menuPhase == MENU_PHASE_PAUSE;   // (the ROM's own are the last picture's: so are
                                                      //  these, fieldNmiObjs; and the Start pause holds the loop)
  if (!held) g_tallObjs[0].n = g_tallObjs[1].n = 0;
  g_tallLines[0].rows = g_tallLines[1].rows = 0; g_tallReady = 0;
  const int H = hostPicH();
  if (H <= CAMH || w > FIELD_WMAX || !fm->f.sd || !fm->mot || !fm->f.vm || !map->rgb || !map->fgPrio || fm->battlePhase ||
      !fieldTallPresented(fm) || tallNoObj()) return;                               // (a fight's: not yet)
  const uint8_t* w7 = CtSceneMem7E(fm->f.vm);
  const int vy = fieldTallViewYOf(fm, H), cx = fm->mot->camX;
  g_tallReady = 1;
  for (int side = 0; side < 2; side++) {
    int rows = side ? H - vy - CAMH : vy; if (rows <= 0) continue;
    if (rows > CAMH) rows = CAMH;
    const int by = fm->mot->camY + (side ? CAMH : -vy);   // (the band's row 0 in the map)
    g_tallLines[side].rows = rows; g_tallLines[side].camY = by;
    if (held) continue;
    int ord[64], key[64], n = 0;
    for (int o = 0; o < fm->nact && o < 64; o++) {
      int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, o, &pl, &sp, &ax, &ay, &fa);
      if (sp < 0 || !CtSceneActorInRoom(fm->f.vm, o)) continue;   // (latched or not: the ROM's latch ends near the 256
      if (o != fm->pObj || !pl) {                        //  view, and these lines go past it at the corners and below)
        int cls = w7[0x1100 + o * 2], vis = w7[0x1A81 + o * 2];
        if (cls == 7 || cls == 8 || (cls & 0x80) || !vis || (vis & 0x80)) continue;
      } else if (CtSceneActorCount(fm->f.vm) > 1 && CtSceneActorHidden(fm->f.vm, o)) continue;
      const int sx = ax - cx, sy = ay - by;
      if (sx < -48 || sx >= w + 48 || sy < -8 || sy >= rows + CT_SPR_H) continue;   // (its sprite cannot reach the band)
      int k = fieldWidePaintKey(fm, o, ay), j = n++;
      for (; j > 0 && key[j - 1] > k; j--) { ord[j] = ord[j - 1]; key[j] = key[j - 1]; }
      ord[j] = o; key[j] = k;
    }
    for (int q = 0; q < n; q++) {
      const int o = ord[q];
      int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, o, &pl, &sp, &ax, &ay, &fa);
      int af = fieldWideObjFrame(o);                   // (beside the view too: the frame the sides show)
      const int own = !pl || af >= 0;                  // (outside the ROM's window its palette row is not its own: the
                                                       //  colours the sides draw it in, fieldWideObjRow)
      if (af < 0 && pl) af = o == fm->pObj ? (w7[0x0F01 + o * 2] != 0xFF ? w7[0x0F01 + o * 2] : 0) : fm->actorAf[o];
      if (af < 0) {                                    // (outside the ROM's window: picture only)
        int am, ai, ail, alp, ast, agen = CtSceneActorAnim(fm->f.vm, o, &am, &ai, &ail, &alp, &ast);
        uint32_t al = 0; const uint8_t* an = CtAssetGet(&fm->assets, CT_ASSET_SPRITEANIM, (uint32_t)sp, &al);
        af = an ? animTickActor(&fm->tallPlay[o], an, al, am, ai, ail, alp, ast, agen, CtSceneActorMoving(fm->f.vm, o), 0,
                                CtSceneActorMoveAnim(fm->f.vm, o), fa, NULL) : 0;
      } else memset(&fm->tallPlay[o], 0, sizeof fm->tallPlay[o]);
      const int tp = (w7[0x0C00 + o * 2] >> 4) & 3, bp = (w7[0x0C01 + o * 2] >> 4) & 3;
      g_tallObjs[side].e[g_tallObjs[side].n++] = (CtFrameSheetObj){ (int16_t)o, (int16_t)sp, (int16_t)af, (int16_t)ax, (int16_t)ay,
                                                                  (uint8_t)tp, (uint8_t)bp, (int8_t)(own ? -1 : (w7[0x0F81 + o * 2] >> 1) & 7) };
    }
  }
}
// What of the map covers the sprites at its pixel (ux, uy), column x of the picture (hdraster.h CT_HDC_*): BG3's priority-1
// pixels all of them, BG1 / BG2's priority tiles those under OBJ priority 3; nothing past the room's edge, and no layer the
// window took off there (`bw`: the band's; `bare`: fieldBg3WindowBare), as in the view (fieldOverSprites).
static int tallCover(const CtFrameMap* map, const CtFrameWindows* bw, int bare, const uint8_t* ml, int x, int ux, int uy) {
  const CtFrameEdge* e = &map->edge;
  if (uy < e->y0 || uy >= e->y1 || (!e->wrapX && (ux < e->x0 || ux >= e->x1))) return 0;
  const size_t bo = ctFrameMapWrap(map, ux, uy);
  const int in = bgWinIn(bw, x, 0);
  if (ml && ml[bo] == 4 && !(in && bw->bg3On)) return CT_HDC_BG3;
  if (!in || bw->map->W != map->W || bw->map->H != map->H) return map->fgPrio[bo] ? CT_HDC_FG : 0;
  CtMapPixel wp; bgWinPixel(bw, bo, &wp);
  return bare && !wp.cov ? CT_HDC_TOP : bw->mapPart && wp.fgPrio ? CT_HDC_FG : 0;
}
void fieldTallSprites(FieldMain* fm, const CtFrameMap* map, const CtFrameWindows* fw, int w, int vy, int side) {
  const int top = side ? vy + CAMH : 0; int rows = side ? g_tallH - vy - CAMH : vy;
  if (rows <= 0 || !fm->f.vm || !map->fgPrio) return;
  if (rows > CAMH) rows = CAMH;
  static uint8_t band[FIELD_WMAX * CAMH * 3], front[FIELD_WMAX * CAMH], drawn[FIELD_WMAX * CAMH];
  const int cx = fm->mot->camX, by = fm->mot->camY + top - vy;   // (the band's row 0 in the map)
  memset(band, 0, (size_t)w * CAMH * 3);
  memcpy(band, g_tallPic + (size_t)top * w * 3, (size_t)w * rows * 3);
  memset(front, 0, (size_t)w * CAMH); memset(drawn, 0, (size_t)w * CAMH);
  const CtFrameSheetObjs* so = &g_tallObjs[side];
  if (!so->n) return;
  const int fw0 = g_fw; CtMotFrame* mot0 = g_mot; uint8_t* palMask0 = g_bObjPalMask;
  const int subOn0 = g_objSubOn;
  uint8_t* const pal = g_tallPal + (size_t)top * w;   // (the band's rows of the palette record)
  g_fw = w; g_mot = NULL; g_bObjPalMask = pal; g_objSubOn = 0;
  CtFrameWindows bw = *fw; bw.objOff = 0;            // (window 1 on the map's layers: the view's nearest line's, as the band's map)
  if (fw->map && !tallNoFx()) bw.line = side ? CAMH : 1; else bw.bgOn = bw.bg3On = 0;
  const int bare = fieldBg3WindowBare(&bw, CtWramSys(fieldWram()));
  // (the frame's map part: the canvas, its priority tiles and the bake's level map -- frame.h CtFrameMap)
  const uint8_t* ml = (map->cov && map->covW == map->W && map->covH == map->H) ? map->mainLvl : NULL;
  CtStencilSrc st = { map->rgb, map->W, map->H, cx, by, w, rows, ml };
  CtHdFrame* const hd = tallHd(fm, side);
  if (hd && !hd->ref) {                              // (the band with no sprite, and what goes back over them)
    memcpy(hd->under, band, (size_t)w * rows * 3);
    for (int y = 0; y < rows; y++)
      for (int x = 0; x < w; x++) hd->cover[(size_t)y * w + x] = (uint8_t)tallCover(map, &bw, bare, ml, x, cx + x, by + y);
  }
  for (int q = 0; q < so->n; q++) {
    const CtFrameSheetObj* e = &so->e[q];
    g_bObjPalCur = e->pal < 0 ? fieldWideObjPal(fm, e->obj) : e->pal;
    if (!fieldHdSide(hd, q, band, front, drawn, &st, &bw))
      drawSprite(&fm->assets, band, fm->sidx, fm->spal, e->spr, e->af, e->x - cx, e->y - by, front, e->topPrio, e->botPrio,
                 drawn, e->pal < 0 ? fieldWideObjRow(e->obj) : g_fieldCgram + 0x100 + e->pal * 32, &st, &bw);
    g_bObjPalCur = -1;
  }
  g_fw = fw0; g_mot = mot0; g_bObjPalMask = palMask0; g_objSubOn = subOn0;
  for (int y = 0; y < rows; y++)                     // the foreground pass over the sprites, then the band back
    for (int x = 0; x < w; x++) {
      const size_t i = (size_t)y * w + x;
      const int c = drawn[i] ? tallCover(map, &bw, bare, ml, x, cx + x, by + y) : 0;
      if (c == CT_HDC_BG3 || c == CT_HDC_TOP || (c && !front[i])) { memcpy(band + i * 3, g_tallPic + ((size_t)top * w + i) * 3, 3); pal[i] = 0xFF; }
    }
  memcpy(g_tallPic + (size_t)top * w * 3, band, (size_t)w * rows * 3);
}
// The run-off's mosaic on a fight's extra lines, before its effect layer as in the arena (battleMosaicApply): the block
// grid of the arena row at the view's edge goes on above and below it. A block that begins inside the view is that row's.
static void fieldTallMosaic(const FieldMain* fm, int w, int H, int vy) {
  for (int r = H - 1; r >= 0; r--) {                 // (upwards: a block's first line is read before it is written)
    if (r == vy + CAMH - 1) { r = vy; continue; }
    const int up = r < vy, y = r - vy - fm->bRaise, e = up ? 0 : CAMH - 1 - fm->bRaise;   // (the SNES's lines: bRaise)
    const int sz = g_bMosArenaSize[e], v = y - g_bMosArenaSrc[e];
    if (sz <= 1) continue;
    int s = r - ((v % sz) + sz) % sz;
    if (s < 0) s = 0;
    uint8_t* o = g_tallPic + (size_t)r * w * 3;
    const uint8_t* q = !up && s < vy + CAMH ? g_bMosWideLast : g_tallPic + (size_t)s * w * 3;
    for (int x = 0; x < w; x++) {
      const int c = x - ((((x - g_bwX) % sz) + sz) % sz);
      memmove(o + (size_t)x * 3, q + (size_t)(c < 0 ? 0 : c) * 3, 3);
    }
  }
}
// The extra lines of this frame's picture (`shown`, w wide: the widescreen's assembly or the 256 view), into g_tallPic:
// the room's map rows above and below the view from the baked canvas (the layers as composed) and the objects over them
// (fieldTallSprites);
// past the room's left or right edge what the sides show there (fieldWideSides: a background going on, the Steam
// margins, else black); past its top or bottom the same rule, or black (settings.h tallEdgeBlack). Under the frame's
// brightness. The per-line effects (R4) take the nearest line's entry, as the sides take the nearest column's: window 1
// on BG1/BG2 (the iris) or on BG3 -- inside it the map without those layers, bgWinPixel --, the colour window's
// math, the wipe's curtain (its columns scaled to the width, as fieldWideAssemble does), BG3's line scroll (the bake's
// rows run over the extra lines, fieldPictureFrame). Returns 1 when the lines were drawn (the frame's g_tallNext).
int fieldTallRows(FieldMain* fm, const CtFrameMap* map, const CtFrameWindows* fw, const uint8_t* shown, int w) {
  const int H = hostPicH();
  if (H <= CAMH || w > FIELD_WMAX || !map->rgb || !fm->f.sd || !fm->mot || map->W <= 0 || map->H <= 0) return 0;
  if (!g_tallReady) fieldTallObjsFill(fm, map, w);
  g_tallReady = 0;
  const size_t n = (size_t)w * H * 3;
  if (g_tallN < n) { free(g_tallPic); g_tallPic = (uint8_t*)malloc(n); g_tallN = g_tallPic ? n : 0; }
  if (!g_tallPic) return 0;
  const int bt = fm->battlePhase;                    // (a fight, R6: its arena is the room's map at the fight's camera)
  const int cx = bt ? fm->camx - (w > CAMW && w == g_bwW ? g_bwX : 0) : fm->mot->camX;   // (the picture's column 0 and
  const int cy = bt ? fm->camy : fm->mot->camY;                                          //  the view's row 0, in the map)
  const int vy = fieldTallViewYOf(fm, H);
  g_tallW = w; g_tallH = H; g_tallVy = vy;
  memcpy(g_tallPic + (size_t)vy * w * 3, shown, (size_t)w * CAMH * 3);
  const int bright = fieldTallBright(&g_frameScreen);
  const int winOn = !bt && fw->map && !tallNoFx();   // (window 1 on BG1/BG2 or on BG3: its nearest line)
  const int fw0 = g_fw, fx0 = g_fx;
  g_fw = w; g_fx = w > CAMW ? map->wideX : 0;        // (the picture the windows were made for: its width, the view's left)
  int shk[2][2] = { { 0, 0 }, { 0, 0 } };            // (a fight's shake: the nearest arena row's scroll, each band its own)
  if (bt && fm->arenaShift)
    for (int side = 0; side < 2; side++)
      for (int k = 0; k < CAMH; k++) { const int y = side ? CAMH - 1 - k : k;
        if (arenaRow[y] == 3) { shk[side][0] = arenaD[y * 4]; shk[side][1] = arenaD[y * 4 + 1]; break; } }
  const CtFrameEdge* e = &map->edge; const int wm0 = e->x0, wm1 = e->x1;
  const CtSceneLayers* L = map->layers;
  const FieldWideExtPic* wext = L ? e->ext : NULL;
  const int det = e->bgX, detL = e->bgL, detR = e->bgR;   // (past a side: the layers scrolling on their own)
  const int detV = CtSettingsGet()->tallEdgeBlack ? 0 : e->bg;
  uint8_t bd[3]; fieldBackdropRgb(bd);
  for (int c = 0; c < 3; c++) bd[c] = (uint8_t)(bright >= 15 ? bd[c] : bright <= 0 ? 0 : bd[c] * bright / 15);
  const int bcvW = map->covW, bcvH = map->covH; const uint8_t* bcvs = bt ? map->cov : NULL;   // (a fight's: the
  if (bcvs && (bcvW <= 0 || bcvH <= 0)) bcvs = NULL;                                                          //  arena's layers)
  for (int r = 0; r < H; r++) {
    if (r == vy) { r += CAMH - 1; continue; }
    uint8_t* o = g_tallPic + (size_t)r * w * 3;
    memset(g_tallPal + (size_t)r * w, 0xFF, (size_t)w);
    memset(g_tallMap + (size_t)r * w, 0, (size_t)w);
    if (bright <= 0) { memset(o, 0, (size_t)w * 3); continue; }
    const int sd = r > vy, uy = cy + r - vy + shk[sd][1], inY = e->wrapY || (uy >= e->y0 && uy < e->y1), ny = r < vy ? 0 : CAMH - 1;
    for (int x = 0; x < w; x++) {
      const int ux = cx + x + shk[sd][0], inX = e->wrapX || (ux >= wm0 && ux < wm1);
      uint8_t* d = o + (size_t)x * 3;
      if (bt) g_tallCov[(size_t)r * w + x] = (inX && inY && bcvs) ? bcvs[(size_t)((uy % bcvH + bcvH) % bcvH) * bcvW + (size_t)((ux % bcvW + bcvW) % bcvW)] : 0;
      if (inX && inY) { const size_t bo = ctFrameMapWrap(map, ux, uy); g_tallMap[(size_t)r * w + x] = 1;
                        CtMapPixel wp; const int win = winOn && bgWinIn(fw, x, ny); if (win) bgWinPixel(fw, bo, &wp);
                        memcpy(d, win ? wp.rgb : map->rgb + bo * 3, 3); }
      else {
        const int dS = !inY ? detV : ux < wm0 ? detL : detR;
        uint8_t ext[3]; int el = 0;
        if (wext && inY) el = fieldWideExtPixel(wext, ux, uy, fm->mot->o2x, fm->mot->o2y, !(det & 2), fm->mot->o3x, fm->mot->o3y, !(det & 4), ext);
        if ((el & 3) && fieldWideExtGlowEnd(wext, ux, uy) && fieldWideExtBg3Px(wext, ux, uy, fm->mot->o3x, fm->mot->o3y, ext))
          el = 16;                                   // (the glow's lowest row: the band's)
        if (el == 16) { uint8_t u[3]; int b = fieldBeyondPixel(L, dS ? dS : 2, ux, uy, fm->mot->o2x, fm->mot->o2y, fm->mot->o3x, fm->mot->o3y, u);
                        fieldWideExtBg3Under(L, b ? u : NULL, b ? b : 2, ext, d); }   // (the margins' BG3 alone: fieldWideExtBg3Under)
        else if (el) { uint8_t b3[3];
          if (!(det & 4) && fieldWideExtBg3Px(wext, ux, uy, fm->mot->o3x, fm->mot->o3y, b3)) fieldWideExtBg3Under(L, ext, (el & 8) ? 2 : 1, b3, d);
          else memcpy(d, ext, 3); }
        else if (dS) fieldBeyondPixel(L, dS, ux, uy, fm->mot->o2x, fm->mot->o2y, fm->mot->o3x, fm->mot->o3y, d);
        else if (wext && inY && fieldWideExtInCols(wext, ux)) fieldBackdropRgb(d);
        else memset(d, 0, 3);
      }
    }
  }
  if (bt && bcvs && bright > 0 && !tallNoFx() && w == g_bwW) {   // a fight's own effects (a spell's window, its colour math, BG3):
    if (g_bMosOn) fieldTallMosaic(fm, w, H, vy);
    for (int r = 0; r < H; r++) {                    //  the arena row nearest the band's edge, as the sides beside the HUD take it
      if (r == vy) { r += CAMH - 1; continue; }
      uint8_t* row = g_tallPic + (size_t)r * w * 3;
      CtBattleFxLine fx;
      if (CtBattleFxBandLine(&fx, w, &fm->liveHost, g_bwX, r - vy, r > vy)) CtBattleFxLineDo(&fx, row, g_tallCov + (size_t)r * w, 1);
    }
  }
  if (bright > 0 && !bt)                            // the objects over them (R3), before the brightness (a fight's: not yet)
    for (int side = 0; side < 2; side++) fieldTallSprites(fm, map, fw, w, vy, side);
  const int cvW = map->covW, cvH = map->covH; const uint8_t* cvs = fieldColPassOn(fw) ? map->cov : NULL;
  if (cvs && cvW > 0 && cvH > 0 && bright > 0 && !tallNoFx() && !bt) {   // the colour math, a line at a time on its nearest
                                                    //   line's window, on the map's pixels and the objects over them
    CtFrameWindows lw = *fw;                          // (a picture of one line: its window is the nearest line's)
    const int subOn0 = g_objSubOn, layOn0 = g_bgWinLayOn;
    g_objSubOn = 0; g_bgWinLayOn = 0;
    for (int r = 0; r < H; r++) {
      if (r == vy) { r += CAMH - 1; continue; }
      const int ny = r < vy ? 0 : CAMH - 1;
      lw.colL[0] = fw->colL[ny]; lw.colR[0] = fw->colR[ny];
      static uint8_t keep[CT_MOT_W * 3]; uint8_t* row = g_tallPic + (size_t)r * w * 3;
      memcpy(keep, row, (size_t)w * 3);
      fieldColWindowApply(&lw, row, w, 1, g_tallPal + (size_t)r * w, map, cx, cy + r - vy, &g_framePalette);
      for (int x = 0; x < w; x++)                    // (past an edge: no map, so none of its math)
        if (!g_tallMap[(size_t)r * w + x] && g_tallPal[(size_t)r * w + x] == 0xFF) memcpy(row + (size_t)x * 3, keep + (size_t)x * 3, 3);
    }
    g_objSubOn = subOn0; g_bgWinLayOn = layOn0;
  }
  for (int side = 0; bright > 0 && side < 2; side++)   // (their map in an art pack's scenery, a mod)
    fieldMapHdExtra(fm, map, fw, side, w, side ? H - CAMH - vy : vy, cx + shk[side][0], (side ? cy + CAMH : cy - vy) + shk[side][1]);
  g_fw = fw0; g_fx = fx0;
  for (int side = 0; side < 2; side++) {            // (the figures in other art: nothing is over the lines yet)
    CtHdFrame* const hd = tallHd(fm, side);
    if (!hd || hd->ref || bright <= 0 || hd->w != w) continue;
    memset(hd->own, CT_MOT_BG1, (size_t)w * hd->rows); memset(hd->world, 0, (size_t)w * hd->rows);
    hd->live = 1;
  }
  for (int r = 0; r < H; r++) {
    if (r == vy) { r += CAMH - 1; continue; }
    uint8_t* o = g_tallPic + (size_t)r * w * 3;
    if (bright <= 0) continue;
    if (bright < 15) for (int i = 0; i < w * 3; i++) o[i] = (uint8_t)(o[i] * bright / 15);
    const int ny = r < vy ? 0 : CAMH - 1;           // (the wipe: its nearest line's window, across the width)
    if (fw->wipeOn[ny]) {
      int L0 = wideWipeEdge(fw->wipeL[ny], w), R0 = wideWipeEdge(fw->wipeR[ny], w);
      if (w == CAMW) { L0 = fw->wipeL[ny]; R0 = fw->wipeR[ny]; }
      for (int x = L0 < 0 ? 0 : L0; x <= R0 && x < w; x++) { memcpy(o + (size_t)x * 3, bd, 3); tallHdOver(fm, r, x); }
    }
  }
  fieldTallBoxPlace(fm, g_tallPic, w, 1);           // (a box's lines that stand in the extra lines, R5)
  return 1;
}

// main()'s frame loop, the block under `if (map->wideW > CAMW)`: moved out unchanged (D8). The crop (the camera, the wide
// picture's width and the view's place in it) is the frame's map part's (frame.h CtFrameMap); past the room's edge the
// pixels are the six layers' (fieldBeyondPixel; the map part's too) and the margins' (the part's CtFrameEdge).
// `cover` (hdraster.h; else NULL): on the picture with no sprite, what they hide of a sprite; the 256 view stays as it was.
void fieldWideSides(FieldMain* fm, const CtFrameMap* map, uint8_t* cover) {
  #define OVER(v) do { if (cover && (cover[p] & CT_HDC_LEVEL) < (v)) cover[p] = (v); } while (0)
  const CtFrameEdge* e = &map->edge; const int wm0 = e->x0, wm1 = e->x1;
  const FieldWideExtPic* wext = e->ext;          // (the Steam margins, a mod: they take the room's edge back)
  // A room as wide as its map (it wraps) keeps the map going where the margins draw nothing: their pixels go over it, as
  // over the black of a room inside a larger map.
  const int wrapRoom = e->wrapX;
  static const CtSceneLayers noL;                // (no layers: nothing of theirs is drawn)
  const CtSceneLayers* L = map->layers ? map->layers : &noL;
  const int det = e->bgX, detL = e->bgL, detR = e->bgR;   // (past the edge: the layers scrolling on their own -- fieldBeyondPixel)
  const int haveL = wext && map->layers;         // (the room's layers under / over the margins)
  const int wextL = haveL && (e->bg & 4);        // (the room's BG3 over the margins when it scrolls on its own: fieldWideExtBg3)
  const int cutL = e->cutL, cutR = e->cutR;      // (a 16:9 side ends inside the margins' columns, a 21:9 one goes past them)
  for (int y = 0; y < map->ch; y++)
    for (int x = 0; x < map->wideW; x++) {
      if (x == map->wideX) x += CAMW;
      if (x >= map->wideW) break;
      int ux = map->camX + x;
      if ((wrapRoom && !wext) || (ux >= wm0 && ux < wm1)) continue;
      const size_t p = (size_t)y * map->wideW + x;
      uint8_t* d = fm->fb + p * 3;
      uint8_t ext[3]; int el = wext ? fieldWideExtPixel(wext, ux, map->camY + y, fm->mot->o2x, fm->mot->o2y, !(det & 2),
                                                        fm->mot->o3x, fm->mot->o3y, !(det & 4), ext) : 0;
      if (el && wext->fill) {                      // a fill: the room's own continuation first (FieldWideExtPic)
        if (wrapRoom) continue;
        if (det) { uint8_t bp[3]; int b = fieldBeyondPixel(L, det, ux, map->camY + y, fm->mot->o2x, fm->mot->o2y, fm->mot->o3x, fm->mot->o3y, bp);
                   if (b) { OVER(CT_HDC_TOP); memcpy(d, bp, 3); fm->mot->own[y * map->wideW + x] = (uint8_t)(b == 2 ? CT_MOT_BG2 : b == 4 ? CT_MOT_BG3 : CT_MOT_BG1); continue; } }
      }
      if (el) {                                    // a sprite stands over the margins' low layer, under the high one
        const int own = fm->mot->own[p], high = !(el & 25), spr = (own & 0x7F) >= CT_MOT_SPR && (!high || (own & CT_MOT_FRONT));
        if (high) OVER(CT_HDC_FG);
        if (spr) d = fm->mot->under + p * 3;       // (the sprite stays: the margin under it is kept for the frames between)
        if ((el & 3) && fieldWideExtGlowEnd(wext, ux, map->camY + y) &&   // (the glow's lowest row: the band's)
            fieldWideExtBg3Px(wext, ux, map->camY + y, fm->mot->o3x, fm->mot->o3y, ext)) el = 16;
        if (el == 16 && haveL) {                   // (the margins' BG3 alone: over what lies under it, as below)
          const int detS = ux < wm0 ? (ux < cutL ? 0 : detL) : (ux >= cutR ? 0 : detR);
          uint8_t u[3]; int b = fieldBeyondPixel(L, detS ? detS : 2, ux, map->camY + y, fm->mot->o2x, fm->mot->o2y,
                                                 fm->mot->o3x, fm->mot->o3y, u);
          fieldWideExtBg3Under(L, b ? u : NULL, b ? b : 2, ext, d);
        } else { uint8_t b3[3];                    // (...and under the other planes, the margins' BG3 there with them)
          if (haveL && !(det & 4) && fieldWideExtBg3Px(wext, ux, map->camY + y, fm->mot->o3x, fm->mot->o3y, b3))
            fieldWideExtBg3Under(L, ext, (el & 8) ? 2 : 1, b3, d);
          else memcpy(d, ext, 3); }
        if (wextL) fieldWideExtBg3(L, ux, map->camY + y, fm->mot->o3x, fm->mot->o3y, d);
        fm->mot->world[p] = (uint8_t)(((el & 8) ? 2 : 1) | (high ? CT_MOT_HIGH : 0) | (spr ? CT_MOT_UNDER : 0));
        if (!spr) fm->mot->own[p] = CT_MOT_FIXED;
        continue;
      }
      if (wrapRoom) continue;                      // (the map wrapping, as the composition drew it)
      OVER(CT_HDC_TOP);
      const int detS = ux < wm0 ? (ux < cutL ? 0 : detL) : (ux >= cutR ? 0 : detR);
      if (detS) { int b = fieldBeyondPixel(L, detS, ux, map->camY + y, fm->mot->o2x, fm->mot->o2y, fm->mot->o3x, fm->mot->o3y, d);
                 fm->mot->own[y * map->wideW + x] = (uint8_t)(b == 2 ? CT_MOT_BG2 : b == 4 ? CT_MOT_BG3 : CT_MOT_BG1); }
      // (past the margins' own columns, the room's end: black, since the room's BG2 going on there would show the
      //  room's other end)
      else if (wext && fieldWideExtInCols(wext, ux)) {   // (under the margins where they draw nothing: the room's BG2 going on,
        int b = haveL ? fieldBeyondPixel(L, 2, ux, map->camY + y, fm->mot->o2x, fm->mot->o2y, fm->mot->o3x, fm->mot->o3y, d) : 0;   //  else
        if (!b) fieldBackdropRgb(d);                //  the backdrop. The frames between take the BG2 pixel at BG2's
        //  place at t and the backdrop where it is)
        fm->mot->own[p] = CT_MOT_FIXED; fm->mot->world[p] = b ? 2 | CT_MOT_TOP : 0;
      }
      else { memset(d, 0, 3); fm->mot->own[y * map->wideW + x] = CT_MOT_BG1; }
    }
  #undef OVER
  if (cover) return;
  fm->mot->mx0 = wrapRoom ? -(1 << 30) : wm0; fm->mot->mx1 = wrapRoom ? 1 << 30 : wm1;   // (the frames between: no edge in a
                                                                                    //  wrapping room, the margins fixed)
  for (int y = 0; y < fm->ch; y++) memcpy(fm->fbView + (size_t)y * CAMW * 3, fm->fb + ((size_t)y * fm->wideW + fm->wideX) * 3, (size_t)CAMW * 3);
  fm->fb = fm->fbView; fm->camx += fm->wideX;
}
