// field.c main()'s frame-loop block that draws a fight's picture (field_bcompose.h). Moved out of field.c unchanged
// (docs/ROADMAP.md D8).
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
#include "field_canvas.h"  // the compositor's surface the other drawers plot through
#include "battle_draw.h"   // the battle's picture (src/battle_draw.c)
#include "battle_hd.h"     // ...the figures that take other art (a mod)
#include "battle_pieces.h" // ...its sprites drawn from the pieces the painter recorded
#include "battle_pieces_cmp.h" // (the pieces check, CT_BATTLE_PIECESCMP)
#include "field_bpieces_oam.h" // ...their tiles and colours from the OAM the NMI shipped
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
#include "field_frames.h"
#include "map_layers.h"      // the arena's layers, for the frames between (a mod)
#include "field_menu.h"
#include "field_setup.h"
#define BTCHK(cond, ...) do { tot++; if (cond) ok++; else { printf("battletest: MISMATCH "); printf(__VA_ARGS__); printf("\n"); } } while (0)
#undef BTCHK
#include "field_menuloop.h"
#include "field_worldloop.h"
#include "field_audioloop.h"
#include "field_wide.h"
#include "field_bcompose.h"
#include "field_maphd.h"   // the arena in an art pack's scenery (a mod)
#include "battle_ram.h"

// How far the arena stands over the fight's sprites: per pixel, the OBJ priority a sprite needs to show over it (0: any).
// Mode 1's order is OBJ3 > BG1H > BG2H > OBJ2 > BG1L > BG2L > OBJ1 > BG3H > OBJ0 > BG3L. So a priority tile (the foreground:
// battle_scenario2.md T1) needs 3. The battle's priority is one byte per fight, $A5E3 = ($2989 & 10) | 20 (CF/FBAE), copied to
// every combatant (CC/E3F9): 2 in the forest ($2989 bit 4 clear: the canopy covers the fighters), 3 at GATO and in Manoria's
// cathedral. And a low-priority tile needs 2: a cell of OBJ priority 0 or 1 shows only where the main screen has neither BG1
// nor BG2. With OBJ on the sub screen ALONE (TM without OBJ, the math on) it is the SUB screen's BG pixel that beats it: an
// OBJ of priority p loses where the sub screen's top BG pixel is above it (CtFieldSceneObjLevels' level > p).
// battle_sprite_zorder.md. `fx`: the effect layer ran (its windows may have taken BG1 / BG2 away).
static void battleArenaLevels(uint8_t level[CAMW * CAMH], const FieldMain* fm, const CtFrameWindows* fw, const CtFrameMap* map, int fx) {
  const uint8_t* const lcov = map->covW == map->W && map->covH == map->H ? map->cov : NULL;
  const uint8_t* const osl = lcov && g_objSubOn && !g_objSubBoth && map->mainLvl ? map->subLvl : NULL;
  memset(level, 0, (size_t)CAMW * CAMH);
  if (dbg.noFg) return;
  for (int y = 0; y < CAMH; y++) {
    const int ry = y + fm->bRaise < CAMH ? y + fm->bRaise : CAMH - 1;   // (raised: the SNES's line y is the held row y + bRaise)
    const int mz = g_bMosOn ? g_bMosSize[y] : 1;     // (under the mosaic the tile on top of a block is its first pixel's, on
    const int sy = mz > 1 ? g_bMosSrc[y] : y;        //  the anchored row: battleMosaicApply)
    for (int x = 0; x < CAMW; x++) {
      const size_t bo = ctFrameMapWrap(map, fm->camx + x - (mz > 1 ? x % mz : 0) + arenaD[ry * 4],   // the row's battle scroll
                                       fm->camy + fm->bRaise + sy + arenaD[ry * 4 + 1]);
      if (bgWinAt(fw, x, y) || (fx && gBattleFxArenaOff[y * 256 + x])) continue;   // the effect's windows took BG1 / BG2 away
      const int low = osl ? osl[bo] : lcov && (lcov[bo] & 0x03) ? 2 : 0;
      level[y * CAMW + x] = (uint8_t)(map->fgPrio && map->fgPrio[bo] ? 3 : low > 2 ? 2 : low);
    }
  }
}

// The fight's sprites past the view (a mod: the widescreen). The PPU draws the part of an OAM entry within the screen's 256
// columns; the rest of it stands in the sides (battleSideSprites, below). s_side: the finished picture's pixels of them, and
// for the frames between their owners.
typedef struct { int16_t x, y; uint8_t rgb[3], own; } BattleSidePx;
static BattleSidePx s_side[CT_MOT_MAXSPX / 4]; static int s_sideN;
static uint8_t s_bwCov[FIELD_WMAX * CAMH];         // the wide arena's layers per pixel (raised: the effect's lines)
static int16_t s_bwD[CAMH * 2];                    // ...and its rows' battle scroll
void battleMotWiden(CtMotFrame* m, const uint8_t* wide, int w, int x0, const uint8_t* band) {
  static uint8_t canvas[FIELD_WMAX * CAMH * 3], ownV[CAMW * CAMH], picV[CAMW * CAMH * 3];
  memcpy(ownV, m->own, sizeof ownV); memcpy(picV, g_motPic, sizeof picV);
  memcpy(canvas, wide, (size_t)w * CAMH * 3); memcpy(g_motPic, wide, (size_t)w * CAMH * 3);
  for (int y = 0; y < CAMH; y++) {
    const uint8_t* arena = m->canvas + (size_t)y * CAMW * 3, * pic = picV + (size_t)y * CAMW * 3;
    const size_t at = (size_t)y * w + x0;
    if (!(band && band[y])) { memcpy(canvas + at * 3, arena, (size_t)CAMW * 3); memcpy(g_motPic + at * 3, pic, (size_t)CAMW * 3); }
    else for (int x = 0; x < CAMW; x++) if (memcmp(pic + x * 3, arena + x * 3, 3)) memcpy(g_motPic + (at + x) * 3, pic + x * 3, 3);
  }
  m->w = w;
  memset(m->own, CT_MOT_BG1, (size_t)w * CAMH); memset(m->world, 0, (size_t)w * CAMH * sizeof m->world[0]);
  for (int y = 0; y < CAMH; y++) memcpy(m->own + (size_t)y * w + x0, ownV + (size_t)y * CAMW, CAMW);
  for (int i = 0; i < m->nspx; i++) m->spx[i].x = (int16_t)(m->spx[i].x + x0);
  m->canvas = canvas; m->cW = w; m->cH = CAMH; m->arena.x -= x0;
  for (int i = 0; wide == g_bwPre && i < s_sideN; i++) {   // (the sprites' pixels in the sides, as the view's own are recorded)
    const BattleSidePx* p = &s_side[i]; const size_t at = (size_t)p->y * w + p->x;
    memcpy(g_motPic + at * 3, p->rgb, 3); m->own[at] = p->own;
    CtMotSpritePixel(m, p->x, p->y, p->rgb[0], p->rgb[1], p->rgb[2], p->own);
  }
}

// What a fight's sides show at map pixel (ax, ay), with BG2 / BG3 at the offsets o (o2x, o2y, o3x, o3y): -1 the room's own map;
// else past its edge, as the field's sides (fieldWideSides), drawn into `rgb`: the layer that takes the fight's colour math as
// it does in the view -- a background's own bit, or SIDE_EDGES: the margins and the void go on from the room's own pixel at its
// edge on that row (fieldPastEdgeLayer).
enum { SIDE_EDGES = 0x100 };
static int battleSidePixel(const CtFrameMap* map, int ax, int ay, const int o[4], uint8_t* rgb) {
  const CtFrameEdge* edge = &map->edge;
  if ((ax >= edge->x0 && ax < edge->x1) || (edge->wrapX && (!edge->ext || edge->ext->fill))) return -1;
  FieldPastPx q; const int from = fieldPastEdge(map, o, ax, ay, edge->bgX, 1, &q);   // (bgX, both sides: the fight's do not
  if (edge->wrapX && from < PAST_LOW) return -1;                                     //  ask what Steam covers)
  fieldPastEdgeMath(map, NULL, 0, 0, &q);
  memcpy(rgb, q.rgb, 3);
  return from == PAST_LIVE ? q.lay : SIDE_EDGES;
}

// The pieces' pixels past the view's 256 columns, into the wide picture's sides (g_bwFb; `up`: the picture is lowered by so
// many lines). A piece stands where its figure is (`atX`, `atY`), else at its entry's 9 bits: past 256 it is the right side's
// until the left's comes round. As the view has it:
// the last piece is on top, the arena's priority tiles stand over the combatants (the pieces before nCmb), then the rows'
// effect takes the sprite's pixel.
enum { SIDE_WRAP = 384 };                          // (half-way between the two: 256 + 128)
static void battleSideSprites(const FieldMain* fm, const CtFrameMap* map, const CtFramePieces* fp, int nCmb, const CtFrameObjs* fo) {
  static struct { uint8_t set, rgb[3], pal, prio, own; } px[FIELD_WMAX * CAMH];
  const int W = g_bwW, x0 = g_bwX, up = fm->bRaise;
  s_sideN = 0;
  int rows[2] = { CAMH, -1 };
  for (int i = 0, mark = -1; i < fp->n; i++) {
    const CtFramePiece* p = &fp->e[i];
    if (p->kind == CT_PIECE_SNAP) { mark = -1; for (int k = i + 1; k < fp->n; k++) if (fp->e[k].kind == CT_PIECE_STAMP) { mark = fp->e[k].prio; break; } continue; }
    if (p->kind == CT_PIECE_STAMP) { mark = -1; continue; }
    const int x9 = p->x & 0x1FF, x = p->placed ? p->atX : x9 >= SIDE_WRAP ? x9 - 512 : x9, top = p->placed ? p->atY : p->y;
    if (x >= 0 && x + p->size <= CAMW) continue;
    const CtFrameObj* en = p->src == CT_PIECE_SRC_OBJS && fo ? &fo->e[p->obj] : NULL;
    if (p->src == CT_PIECE_SRC_OBJS && !en) continue;
    for (int r = 0; r < p->size; r++)
      for (int c = 0; c < p->size; c++) {
        const int vx = x + c, y = top + r, wx = vx + x0;
        if ((vx >= 0 && vx < CAMW) || wx < 0 || wx >= W || y < 0 || y + up >= CAMH) continue;
        const uint8_t* rgb = CtFramePieceColour(p, fo, c, r);
        if (!rgb) continue;
        if (rows[1] < 0) memset(px, 0, sizeof px);
        if (y < rows[0]) rows[0] = y;
        if (y > rows[1]) rows[1] = y;
        const size_t at = (size_t)y * W + wx;
        px[at].set = i < nCmb ? 1 : 2; memcpy(px[at].rgb, rgb, 3);
        px[at].pal = (uint8_t)(en ? en->pal : p->pal < 0 ? 0xFF : p->pal);
        px[at].prio = (uint8_t)(mark >= 0 ? mark : p->prio < 0 ? 0xFF : en ? en->prio : p->prio);
        px[at].own = (uint8_t)(i < nCmb ? p->owner : CT_MOT_BG1);   // (the later ones have no owner: the picture's)
      }
  }
  const int bo[4] = { fm->mot->o2x, fm->mot->o2y, fm->mot->o3x, fm->mot->o3y };
  const int same = map->covW == map->W && map->covH == map->H;
  static CtBattleFxLine fx;
  for (int y = rows[0]; y <= rows[1]; y++) {
    const int ry = y + up; int kind = -1;
    for (int x = 0; x < W; x++) {
      if (x == x0) x += CAMW;
      if (x >= W) break;
      const size_t at = (size_t)y * W + x, to = (size_t)ry * W + x;
      if (!px[at].set) continue;
      if (kind < 0) kind = CtBattleFxSideLine(&fx, W, &g_frameFight, &fm->liveHost, x0, y);
      uint8_t none[3], c[3]; memcpy(c, px[at].rgb, 3);
      const int ax = fm->camx - x0 + x + s_bwD[ry * 2], ay = fm->camy + ry + s_bwD[ry * 2 + 1];
      const int room = battleSidePixel(map, ax, ay, bo, none) < 0, prio = px[at].prio == 0xFF ? 2 : px[at].prio;
      const size_t m = ctFrameMapWrap(map, ax, ay);
      int pal = px[at].pal, off = 0; CtFrameMix mix;
      const int fxs = CtBattleFxSideSpriteMix(&fx, kind, x, prio & 3, pal, s_bwCov[at], &mix, &off);
      int mixed = 0;
      if (room && g_objSubOn && same && map->objSubPre && map->cov && (map->cov[m] & map->objSubBlend)) {   // (seen through the map: plot)
        const int main = !map->objSubBoth || !map->mainLvl ? 4 : map->mainLvl[m], top = !map->objSubBoth || !map->subLvl ? 0 : map->subLvl[m];
        if (prio < main && prio >= top) {
          const uint8_t* b = map->objSubPre + m * 3;
          for (int k = 0; k < 3; k++) {
            int d = b[k] >> 3, v = g_objSubSub ? d - (c[k] >> 3) : d + (c[k] >> 3);
            if (g_objSubHalf) v >>= 1;
            v = v < 0 ? 0 : v > 31 ? 31 : v; c[k] = (uint8_t)(v << 3 | v >> 2);
          }
          mixed = 1;
        }
      }
      if (px[at].set == 1 && !off && !dbg.noFg && !(g_objSubBoth && mixed)) {   // (the arena over its fighters: battleArenaLevels)
        const uint8_t* const osl = same && g_objSubOn && !g_objSubBoth && map->mainLvl ? map->subLvl : NULL;
        const int low = room && osl ? osl[m] > 2 ? 2 : osl[m] : s_bwCov[at] & 3 ? 2 : 0;
        if (prio < (room && map->fgPrio && map->fgPrio[m] ? 3 : low)) continue;
      }
      if (fxs < 0) continue;                       // (BG3 in front of every sprite)
      if (fxs && !(fxs == 2 && mixed)) ctFrameMixApply(&mix, c, c);
      memcpy(g_bwFb + to * 3, c, 3);
      if (s_sideN < (int)(sizeof s_side / sizeof *s_side)) {
        BattleSidePx* o = &s_side[s_sideN++];
        o->x = (int16_t)x; o->y = (int16_t)ry; memcpy(o->rgb, c, 3); o->own = px[at].own;
      }
    }
  }
}

// The fight's arena for the frames between (a mod; motion.h CtMotArena): a line of it from the map's layers, BG2 and BG3 at
// the offsets asked for, and its sides past the room's edge.
typedef struct { CtMapLayers map; CtSceneLayers layers; CtFrameMap room; } BattleArenaLayers;   // (room: its edge and `layers`)
static void battleArenaRow(const void* from, int x, int y, int w, const int o[4], uint8_t* rgb) {
  const BattleArenaLayers* const a = (const BattleArenaLayers*)from;
  uint8_t none[FIELD_WMAX * 12];                   // (the row's other planes, which nobody reads here)
  uint8_t* const p = none + (size_t)w * 6;
  const CtMapRow to = { rgb, none, none + (size_t)w * 3, p, p + w, p + w * 2, p + w * 3, p + w * 4, p + w * 5, NULL };
  CtMapLayers m = a->map;
  m.ox[1] = o[0]; m.oy[1] = o[1]; m.ox[2] = o[2]; m.oy[2] = o[3];
  CtMapRowAt(&m, NULL, 0, x, y, w, &to);
  for (int i = 0; i < w; i++) battleSidePixel(&a->room, x + i, y, o, rgb + (size_t)i * 3);
}
// ...published with the fight's record, if the arena in it (`arena`, 256 wide, not raised) is the map as its layers make it:
// an effect, a flash, a shake, a mosaic or a window on it leaves it one still picture.
static void battleArenaPublish(FieldMain* fm, const CtFrameMap* map, const uint8_t* arena, const uint8_t* top) {
  static BattleArenaLayers rec[2]; static int at;
  const CtMapLayers* const ml = map->layers && hostBetween(fm->pr) ? fieldMapLayers(fm, map) : NULL;
  if (!ml || fm->mot->map || CtFieldSceneRingCells(fm->f.sd, NULL)) return;
  for (int y = 0; y < CAMH; y++)                   // (`top`: the lines above a raised picture's)
    for (int x = 0; x < CAMW; ) {
      const size_t from = ctFrameMapWrap(map, fm->camx + x, fm->camy + y);
      int n = map->W - (int)(from % (size_t)map->W); if (n > CAMW - x) n = CAMW - x;
      const uint8_t* const row = y < fm->bRaise ? top + (size_t)y * CAMW * 3 : arena + (size_t)(y - fm->bRaise) * CAMW * 3;
      if (memcmp(row + (size_t)x * 3, map->rgb + from * 3, (size_t)n * 3)) return;
      x += n;
    }
  BattleArenaLayers* const r = &rec[at ^= 1];
  r->map = *ml; r->layers = *map->layers; r->room = *map; r->room.layers = &r->layers; r->room.cov = NULL;
  fm->mot->arena = (CtMotArena){ battleArenaRow, r, fm->camx, fm->camy };
}

// The record of the fight's picture as the effect layer finishes it, once the sprites are drawn and before
// CtBattleFxFrontApply: `canvas` (the arena alone) and every pixel the sprites put down take the effect's math where they
// stand, as the picture's own do, so that what a combatant uncovers is as lit as what is around it. Where BG3 hides the
// sprite on top the pixel is the screen's, and the sprite's keeps its own colour.
static void battleMotLight(CtMotFrame* m, uint8_t* canvas, const uint8_t* cov, const CtBattleHost* h) {
  static uint8_t front[CAMW * CAMH];
  CtBattleFxNoSprites(canvas, cov, front);
  for (int n = 0; n < m->nspx; n++) {              // (in the order they were painted: the last one is on top)
    if (m->spx[n].hole) continue;
    const int x = m->spx[n].x, y = m->spx[n].y, i = y * CAMW + x;
    uint8_t c[3] = { m->spx[n].r, m->spx[n].g, m->spx[n].b }; CtFrameMix mix;
    const int mixed = CtBattleFxSpriteMix(x, y, m->spx[n].prio & 3, m->spx[n].pal, cov, h, &mix);
    const int hidden = mixed == 1 && !mix.a;
    if (front[i] != 1) front[i] = hidden ? 2 : 0;
    if (!mixed || hidden) continue;
    ctFrameMixApply(&mix, c, c);
    m->spx[n].r = c[0]; m->spx[n].g = c[1]; m->spx[n].b = c[2];
  }
  for (int i = 0; i < CAMW * CAMH; i++) if (front[i] && ((m->own[i] & 0x7F) >= CT_MOT_SPR || front[i] == 1)) m->own[i] = CT_MOT_CAPF;
}

// The fight's boot shows the field's last OAM (below): its entries as pieces, the last one first, as the PPU has them. Those
// off the picture stay out: the record holds CT_MOT_MAXSPR owners.
static void battleBootPieces(CtFramePieces* fp, const CtFrameObjs* fo, CtMotFrame* mot) {
  for (int e = 127; e >= 0; e--) {
    const CtFrameObj* q = &fo->e[e];
    const int y = q->y >= 224 ? q->y - 256 : q->y;
    if (q->x <= -q->size || y <= -q->size) continue;
    CtFramePiece* p = &fp->e[fp->n++];
    memset(p, 0, sizeof *p);
    p->size = (uint8_t)q->size; p->prio = (int8_t)q->prio; p->pal = (int8_t)q->pal;
    p->x = q->x; p->y = (int16_t)y;
    p->owner = q->owner >= 0 ? CtMotSprite(mot, q->owner, q->ownerX, q->ownerY) : CtMotSprite(mot, 0x10000 + e, q->x, q->y);
    p->sheet = q->sheet; p->frame = q->frame; p->unit = q->unit;
    p->src = CT_PIECE_SRC_OBJS; p->obj = (uint8_t)e;
  }
}

// The effect on a held picture's line y < bRaise (`top`: those lines, W wide): the SNES's line y - bRaise, above its first.
static void battleRaisedLine(const FieldMain* fm, uint8_t* top, int W, int x0, int y, const uint8_t* cov) {
  static CtBattleFxLine fx;
  if (CtBattleFxBandLine(&fx, W, &g_frameFight, &fm->liveHost, x0, y - fm->bRaise)) CtBattleFxLineDo(&fx, top + (size_t)y * W * 3, cov, 1);
}

// main()'s frame loop, the block under `if (fm->battleCompose)`: moved out unchanged (D8).
// The arena's map -- the canvas, its priority tiles, the bake's coverage, level maps and screens -- is the frame's map part
// (frame.h CtFrameMap), read at the fight's own crop: the 256 view's camera (fm->camx, the widescreen's shift undone by
// fieldWideSides) and the rows' records (arenaD), raised by bRaise. A layer's own pixels (map_layers.h CtMapLayersAlone)
// and the six layers past the room's edge (CtFieldSceneLayers) are other pictures, not the map's.
void fieldBattleCompose(FieldMain* fm, const CtFrameWindows* fw, Field* fq, const CtFrameMap* map, uint8_t* fb) {
  if (g_picUnseen) {                               // (nobody looks: the sheet below is VRAM, the rest paints)
    if (fm->battlePhase && g_bootHave && fm->liveHost.frames >= CtBattleBootSheetFrame(&fm->liveHost) - 1) fieldBootObjSheet(CtSceneMem7E(fq->vm));
    g_bFieldOam = NULL;
    return;
  }
  static uint8_t fxFrontFb[CAMW * CAMH * 3]; int fxFrontOn = 0;
  static uint8_t cvwin[CAMW * CAMH];               // the arena composite's main-screen layer under the camera window
  const uint8_t* bmem = CtSceneMem7E(fq->vm);
  // The picture held a line lower (the bottom lines drawn, a mod: fillHold above). The arena is drawn at the held
  // origin; what the fight places on the screen (the combatants, the effects' sprites and BG3, the cursors, the
  // numbers) is drawn over the arena raised by bRaise, as the SNES has it, and the whole is lowered back before the
  // screen-fixed boxes: the fight moves with its arena, as the field's objects do.
  static uint8_t bRaiseTop[CAMW * 16 * 3];
  const size_t bRow = (size_t)CAMW * 3;
  if (fm->bRaise) { memcpy(bRaiseTop, fb, bRow * (size_t)fm->bRaise); memmove(fb, fb + bRow * (size_t)fm->bRaise, bRow * (size_t)(CAMH - fm->bRaise)); }
  const int bcamy = fm->camy + fm->bRaise;                 // (the SNES's origin, for what is drawn raised)
  // The run-off's mosaic (battleMosaicApply), before the effect layer and the sprites. The line above the picture is
  // the arena's own, as the rows below were drawn: the canvas at the row's scroll, under the frame's brightness.
  static uint8_t mosFb[CAMW * CAMH * 3];           // (the mosaic's picture: the foreground pass puts its blocks back)
  const CtFrameFight* const F = &g_frameFight;
  g_bMosOn = !fm->defeatHold && F->mosaics > 0;
  if (g_bMosOn) {
    memcpy(g_bMosSize, F->mosSize, CAMH); memcpy(g_bMosSrc, F->mosSrc, sizeof F->mosSrc);
    battleMosaicArenaRows(F->mosBand);
    for (int y = 0; y < CAMH; y++)                 // (the band rows the view shows as arena, a mod: gBattleFxArenaRows)
      if (gBattleFxArenaRows[y]) { g_bMosSize[y] = g_bMosArenaSize[y]; g_bMosSrc[y] = g_bMosArenaSrc[y]; }
    static uint8_t mosPre[CAMW * CAMH * 3]; uint8_t mosAbove[CAMW * 3];
    if (fm->bRaise) memcpy(mosAbove, bRaiseTop + bRow * (size_t)(fm->bRaise - 1), bRow);
    else if (!map->rgb) memcpy(mosAbove, fb, bRow);
    else
      for (int x = 0; x < CAMW; x++) {
        const uint8_t* c = map->rgb + ctFrameMapWrap(map, fm->camx + x + arenaD[0], fm->camy - 1 + arenaD[1]) * 3;
        for (int k = 0; k < 3; k++) mosAbove[x * 3 + k] = (uint8_t)(g_frameScreen.level <= 0 ? 0 : g_frameScreen.level < 15 ? c[k] * g_frameScreen.level / 15 : c[k]);
      }
    battleMosaicApply(fb, CAMW, 0, mosAbove, mosPre, g_bMosSize, g_bMosSrc);
    battleMosaicTop(bRaiseTop, fm->bRaise, CAMW, 0);
    memcpy(mosFb, fb, sizeof mosFb);
    // ...and the BG pixel a sprite is the sub pixel of (g_objSubMask, built above from each pixel's own place) is the
    // block's too: the PPU applies the mosaic per BG before priority, so the pixel on top of a block's every column is
    // its first column's on the anchored row -- its layer, its priority, its colour. battle_flee.md.
    if (g_objSubOn && fq->sd) {
      const int be = map->objSubBlend, both = map->objSubBoth;
      const uint8_t* mainPre = map->objSubPre;
      const uint8_t* mcov = map->cov;
      const uint8_t* mlvl = map->mainLvl; const uint8_t* slvl = map->subLvl;
      if (mainPre && mcov && map->covW == map->W && map->covH == map->H && (!both || mlvl))
        for (int y = 0; y < CAMH; y++) {
          const int mz = g_bMosSize[y];
          if (mz <= 1) continue;
          const int ry = y + fm->bRaise < CAMH ? y + fm->bRaise : CAMH - 1;
          for (int x = 0; x < CAMW; x++) {
            size_t bi = ctFrameMapWrap(map, fm->camx + x - x % mz + arenaD[ry * 4], bcamy + g_bMosSrc[y] + arenaD[ry * 4 + 1]);
            size_t i = (size_t)y * g_fw + x;
            g_objSubMask[i] = 0; g_objSubTop[i] = 0;
            if (!(mcov[bi] & be)) continue;
            if (both) { if (mlvl[bi] < 1) continue; g_objSubMask[i] = mlvl[bi]; g_objSubTop[i] = slvl[bi]; }
            else g_objSubMask[i] = 4;
            memcpy(g_objSubRgb + i * 3, mainPre + bi * 3, 3);
          }
        }
    }
  }
  // An arena layer's own picture under the view, at its own line records' place, with what the main screen has
  // there (battle_effects.c CtBattleFxLayerAlone): the layer the sub screen carries and the main screen does not -- the
  // sub pixel a BG3 pixel of the effect's layer adds (battleFxSubMore) -- and the one left where a window takes
  // the other of the two away (W12SEL as CD/08B8 latched it). Only while it is so.
  static uint8_t bAlone[2][CAMW * CAMH * 4]; int bAloneOn = 0;
  { const int mt = map->mainT, st = map->subT;
    if (fq->sd && !fm->defeatHold) {
      int need = st & 0x03 & ~mt;
      if (need == 3) need = 0;
      { const int w1 = (fm->liveHost.fxWinSel[0] & 0x0A) != 0, w2 = (fm->liveHost.fxWinSel[0] & 0xA0) != 0;
        if ((mt & 0x03) == 0x03 && w1 != w2) need |= w1 ? 2 : 1; }
      for (int ex = 1; ex <= 2; ex++) {
        if (!(need & ex)) continue;
        const CtMapLayers* ml = fieldMapLayers(fm, map); CtMapLayers own;
        if (ml) CtMapLayersAlone(ml, ex, &own);
        const uint8_t* mcov = map->cov;
        if (ml && mcov && map->covW == map->W && map->covH == map->H) {
          const int k = ex == 2 ? 2 : 0;
          for (int y = 0; y < CAMH; y++) {
            const int ry = y + fm->bRaise < CAMH ? y + fm->bRaise : CAMH - 1;
            for (int x = 0; x < CAMW; x++) {
              size_t pm = ctFrameMapWrap(map, fm->camx + x + arenaD[ry * 4], bcamy + y + arenaD[ry * 4 + 1]);
              CtMapPixel e; CtMapPixelAt(&own, 0, fm->camx + x + arenaD[ry * 4 + k], bcamy + y + arenaD[ry * 4 + k + 1], &e);
              uint8_t* o = bAlone[ex - 1] + ((size_t)y * CAMW + x) * 4;
              memcpy(o, e.rgb, 3);
              o[3] = (uint8_t)(((e.cov & ex) ? 1 : 0) | (e.fgPrio ? 2 : 0) | ((mcov[pm] & 3) ? 4 : 0)
                               | ((map->fgPrio && map->fgPrio[pm]) ? 8 : 0) | (ex == 1 ? 16 : 0));
            }
          }
          bAloneOn |= ex;
        }
      }
    } }
  CtBattleFxLayerAlone(1, (bAloneOn & 1) ? bAlone[0] : NULL); CtBattleFxLayerAlone(2, (bAloneOn & 2) ? bAlone[1] : NULL);
  CtBattleFxObjPrio(NULL);
  { const int cvW = map->covW, cvH = map->covH; const uint8_t* cvs = map->cov;
    if (cvs && !fm->defeatHold) {
      for (int y = 0; y < CAMH; y++) {                         // (the row's battle scroll, as the arena is drawn below)
        const int ry = y + fm->bRaise < CAMH ? y + fm->bRaise : CAMH - 1;
        for (int x = 0; x < CAMW; x++) {
          int sx = fm->camx + x + arenaD[ry * 4], sy = bcamy + y + arenaD[ry * 4 + 1];
          if (cvW == map->W && cvH == map->H) { cvwin[y * CAMW + x] = cvs[ctFrameMapWrap(map, sx, sy)]; continue; }
          cvwin[y * CAMW + x] = (sx >= 0 && sy >= 0 && sx < cvW && sy < cvH) ? cvs[(size_t)sy * cvW + sx] : 0;
        }
      }
      CtBattleFxLayerCompose(fb, CAMW, CAMH, cvwin, F, &fm->liveHost);   // BG3 through the windows + colour math
      for (int y = 0; y < fm->bRaise; y++) {                   // (...and on the lines above them)
        uint8_t cov[CAMW];
        for (int x = 0; x < CAMW; x++) {
          const int sx = fm->camx + x + arenaD[y * 4], sy = fm->camy + y + arenaD[y * 4 + 1];
          cov[x] = cvW == map->W && cvH == map->H ? cvs[ctFrameMapWrap(map, sx, sy)] : sx >= 0 && sy >= 0 && sx < cvW && sy < cvH ? cvs[(size_t)sy * cvW + sx] : 0;
        }
        battleRaisedLine(fm, bRaiseTop, CAMW, 0, y, cov);
      }
      memcpy(fxFrontFb, fb, sizeof fxFrontFb); fxFrontOn = 1;   // BG3's priority pixels come back after the sprites
    } }
  const int16_t* rowD = arenaD; int rowStep = 4;   // (the arena's place line by line, in the picture shown)
  { int bwW = fm->battlePhase ? hostWideW() : CAMW;   // the widescreen's arena (g_bwFb above)
    const int bwTall = fm->battlePhase && hostPicH() > CAMH;   // (...and a taller picture's, 256 wide too: its extra lines
                                                       //  take this compose's effect rows and mosaic, fieldTallRows)
    const int cvW = map->covW, cvH = map->covH; const uint8_t* cvs = map->cov;
    if ((bwW > CAMW || bwTall) && bwW <= FIELD_WMAX && map->rgb) {
      int bx0 = (bwW - CAMW) / 2;
      const CtFrameEdge* edge = &map->edge;
      g_bwXc = bx0;
      if (bwW > CAMW) bx0 = fieldWideViewX(fq, bwW, fm->camx);   // (the widescreen's camera, as the field's: inside the room)
      uint8_t* const bcov = s_bwCov;
      const int bo[4] = { fm->mot->o2x, fm->mot->o2y, fm->mot->o3x, fm->mot->o3y };
      // The row's battle scroll (the shake, a line wave). The HUD band's rows carry no arena records (arenaRow != 3: the
      // view's HUD covers them), but their sides are the arena: they take the nearest arena row's, towards the screen's
      // middle first -- as their colour math does (CtBattleLinesFill's band rows) -- so the sides beside the HUD shake with the rest.
      int16_t* const bwD = s_bwD;
      for (int y = 0; y < CAMH; y++) {
        int src = y, dir = y < CAMH / 2 ? 1 : -1;
        for (int d = 1; fm->arenaShift && arenaRow[src] != 3 && d < CAMH; d++) {
          int a = y + dir * d, b = y - dir * d;
          if (a >= 0 && a < CAMH && arenaRow[a] == 3) src = a;
          else if (b >= 0 && b < CAMH && arenaRow[b] == 3) src = b;
        }
        bwD[y * 2] = arenaD[src * 4]; bwD[y * 2 + 1] = arenaD[src * 4 + 1];
        g_bwBand[y] = (uint8_t)(src != y);
      }
      rowD = bwD; rowStep = 2;
      int y;
      #pragma omp parallel for schedule(static)
      for (y = 0; y < CAMH; y++)                          // (a row of its own: its pixels, its layers)
        for (int x = 0; x < bwW; x++) {
          int ux = fm->camx - bx0 + x, sy = fm->camy + y; size_t i = (size_t)y * bwW + x;
          int ax = ux + bwD[y * 2], ay = sy + bwD[y * 2 + 1];   // (the map moves under the room's edge with the shake)
          const int past = battleSidePixel(map, ax, ay, bo, g_bwFb + i * 3);
          if (past >= 0) { bcov[i] = (uint8_t)(past == SIDE_EDGES ? fieldPastEdgeLayer(map, ax, ay) : past); continue; }
          memcpy(g_bwFb + i * 3, map->rgb + ctFrameMapWrap(map, ax, ay) * 3, 3);
          // (the arena's layer there, wrapping as the map does -- past a room as wide as its map is the map again)
          //  (unshifted by the row's battle scroll, as the view's own lookup above)
          bcov[i] = (cvs && cvW > 0 && cvH > 0) ? cvs[(size_t)((sy % cvH + cvH) % cvH) * cvW + (size_t)((ux % cvW + cvW) % cvW)] : 0;
        }
      static uint8_t bwRaiseTop[FIELD_WMAX * 16 * 3];   // (the held picture, a mod: the effects on the SNES's lines --
      const size_t bwRow = (size_t)bwW * 3;              //  raised as the view is above, lowered back below)
      static uint8_t bwTopCov[FIELD_WMAX * 16];
      if (fm->bRaise) {
        memcpy(bwTopCov, bcov, (size_t)bwW * fm->bRaise);
        memcpy(bwRaiseTop, g_bwFb, bwRow * (size_t)fm->bRaise);
        memmove(g_bwFb, g_bwFb + bwRow * (size_t)fm->bRaise, bwRow * (size_t)(CAMH - fm->bRaise));
        memmove(bcov, bcov + (size_t)bwW * fm->bRaise, (size_t)bwW * (CAMH - fm->bRaise));
      }
      if (g_bMosOn) {                              // the flee's mosaic, on the view's own block grid -- beside the HUD too
        static uint8_t bwAbove[FIELD_WMAX * 3];    // (the line above the picture: the map's, as the view's mosAbove; past
        memcpy(bwAbove, fm->bRaise ? bwRaiseTop + bwRow * (size_t)(fm->bRaise - 1) : g_bwFb, bwRow);   //  the room's edge the top row)
        for (int x = 0; !fm->bRaise && x < bwW; x++) {
          const int ax = fm->camx - bx0 + x + bwD[0];
          if ((ax < edge->x0 || ax >= edge->x1) && (!edge->wrapX || (edge->ext && !edge->ext->fill))) continue;
          memcpy(bwAbove + (size_t)x * 3, map->rgb + ctFrameMapWrap(map, ax, fm->camy - 1 + bwD[1]) * 3, 3);
        }
        battleMosaicApply(g_bwFb, bwW, bx0, bwAbove, g_bwPre, g_bMosArenaSize, g_bMosArenaSrc);
        battleMosaicTop(bwRaiseTop, fm->bRaise, bwW, bx0);
        memcpy(g_bMosWideLast, g_bwFb + bwRow * (size_t)(CAMH - 1 - fm->bRaise), bwRow);   // (for the lines below: fieldTallMosaic)
      }
      if (cvs) CtBattleFxLayerComposeWide(g_bwFb, bwW, CAMH, bcov, F, &fm->liveHost, bx0);
      for (int y = 0; cvs && y < fm->bRaise; y++) {  // (the lines above theirs; the view's columns of them are these)
        battleRaisedLine(fm, bwRaiseTop, bwW, bx0, y, bwTopCov + (size_t)y * bwW);
        if (!fm->defeatHold) memcpy(bRaiseTop + bRow * (size_t)y, bwRaiseTop + bwRow * (size_t)y + (size_t)bx0 * 3, bRow);
      }
      if (fm->bRaise) {
        memmove(g_bwFb + bwRow * (size_t)fm->bRaise, g_bwFb, bwRow * (size_t)(CAMH - fm->bRaise));
        memcpy(g_bwFb, bwRaiseTop, bwRow * (size_t)fm->bRaise);
      }
      memcpy(g_bwPre, g_bwFb, (size_t)bwW * CAMH * 3);
      g_bwW = bwW; g_bwX = bx0;
    } }
  // Z-order: the combatants are drawn in the ROM's own OAM order, a per-frame descending sort by
  // screen Y ($1D23+cmb), PCs and enemies interleaved (battleObjOrder/battleCombatantsRender, the
  // CF/E83F derivation).
  static uint8_t objPrio[CAMW * CAMH];
  memset(objPrio, 0xFF, sizeof objPrio); g_bObjPrioMask = objPrio;
  static uint8_t objPal[CAMW * CAMH];              // the OBJ palette of the sprite on top, per pixel (plot stamps it)
  memset(objPal, 0xFF, sizeof objPal); g_bObjPalMask = objPal; g_bObjPalCur = -1;
  // The frames between (a mod): the battle's picture records its owners like the field's -- the arena as it stands
  // before the combatants is the canvas (what a combatant moving off a pixel uncovers), each combatant's pixels move
  // with its live foot (battleMotOwn), and what stands over them is the screen's: the foreground tiles, the cursor and
  // BG3's front tiles by their owners here, the HUD and the boxes by CtMotSettle. The effect layer's math is no such thing:
  // it colours the picture and the record alike (battleMotLight). The camera does not move in a fight.
  static uint8_t bMotCanvas[CAMW * CAMH * 3];      // (g_bMotCanvas stays the arena before that math: field.c compares it)
  int bMot = (fm->battlePhase || fm->defeatHold) && fq->vm;
  if (bMot) {
    memcpy(g_bMotCanvas, fb, sizeof g_bMotCanvas); memcpy(bMotCanvas, fb, sizeof bMotCanvas);
    CtMapHd* const scenery = fm->defeatHold ? fm->mot->map : NULL;   // (the field's own picture, held)
    const int o[4] = { fm->mot->o2x, fm->mot->o2y, fm->mot->o3x, fm->mot->o3y };
    CtMotBegin(fm->mot, CAMW); memset(fm->mot->own, CT_MOT_BG1, (size_t)CAMW * CAMH);
    fm->mot->scene = CT_MOT_FIGHT; fm->mot->camX = fm->mot->camY = 0; fm->mot->canvas = bMotCanvas; fm->mot->cW = CAMW; fm->mot->cH = CAMH;
    fm->mot->canvasX0 = fm->mot->canvasY0 = 0;
    g_mot = fm->mot;
    fm->mot->map = scenery;
    if (!fm->defeatHold) fieldMapHdFight(fm, map, rowStep == 2 ? g_bwW : CAMW, rowStep == 2 ? g_bwX : 0, rowD, rowStep, g_bMosOn);
    fm->mot->o2x = o[0]; fm->mot->o2y = o[1]; fm->mot->o3x = o[2]; fm->mot->o3y = o[3];
    if (fm->battlePhase) battleArenaPublish(fm, map, fb, bRaiseTop);
  }
  // (the combatants as the NMI uploaded them: the last compose's -- until a fight's first upload, the live ones)
  const uint8_t* bOamMem = bmem;
  // (the wide picture the view stands in, a mod: the arena's own, or the field's while a defeat is held)
  const int held = fm->defeatHold && fm->wideW > CAMW, wideW = held ? fm->wideW : g_bwW, wideX = held ? fm->wideX : g_bwW ? g_bwX : 0;
  uint8_t* const wide = held ? g_wfb : g_bwW ? g_bwPre : NULL;
  const int bOam = fm->battlePhase && CtBattleOamShown(&fm->liveHost, &g_bOamHost, &bOamMem);
  // (the arena as it stands under the sprites -- its tiles under the rows' colour math, the mosaic, a flash: what a
  //  BG1 / BG2 priority tile shows where it covers a sprite, below)
  static uint8_t bArenaFb[CAMW * CAMH * 3];
  memcpy(bArenaFb, fb, sizeof bArenaFb);
  static uint8_t bLevel[CAMW * CAMH];
  battleArenaLevels(bLevel, fm, fw, map, fxFrontOn);
  // (the rising numbers are OAM too, each in its combatant's entry: CF/E781 animates them in the frame service,
  //  ahead of the compose -- the mirror's)
  g_bNoPopups = fm->defeatHold;
  // (...and before the fight's first compose is uploaded, the field's OAM: battleFieldOamOrder. The compose shown is
  //  the one of the frame before the picture's; the first is the band's arm frame's.)
  g_bFieldOam = (fm->battlePhase && g_battleObjSaved
                 && (bOam ? g_bOamHost.frames : fm->liveHost.frames) < CtBattleBootArmFrame(&fm->liveHost)) ? bmem : NULL;
  g_bCellMode = 0; g_bCellN = 0;
  // The sprites are recorded, one piece per OAM entry (frame.h CtFramePieces), and battle_pieces.c draws them: the
  // combatants here, the cloud, the bracket and the hand after the foreground below. battle_oam_build.md sec. 6.
  static CtFramePieces bPieces;
  CtFramePiecesClear(&bPieces);
  // (CC/E1B0's sheet is in VRAM from the NMI at the head of the frame before the arm, and a fight's picture is the
  //  cartridge's of the frame after: the boot's last two pictures)
  if (fm->battlePhase && g_bootHave && fm->liveHost.frames >= CtBattleBootSheetFrame(&fm->liveHost) - 1) fieldBootObjSheet(bmem);   // (- 1: the fight picture is P + 1)
  const int bBoot = g_bFieldOam && g_bootHave && fq->vm;   // (the boot's pictures)
  static CtFrameObjs bObjs;
  // (the sprites off the arena's lines: HDMA channel 4's record there is $BE8D, TM and TS -- no sprite shows on a frame with
  //  the OBJ bit off TM, unless the sub screen's reach the picture by the math. battle_sprite_zorder.md, "Off the screens".)
  const int bObjOff = fm->battlePhase && fm->liveHost.frames > 0 && !CtBattleTailHdma() && !(bmem[BR_PPU_HDMA_TM] & 0x10)
                      && !((bmem[BR_PPU_HDMA_TM + 1] & 0x10) && (bmem[BR_PPU_HDMA_CGWSEL] & 0x02) && (bmem[BR_PPU_HDMA_CGWSEL + 1] & 0x27));
  const CtFrameObjs* bFo = NULL;
  if (bBoot) {
    // (the field's last OAM and VRAM, which no NMI of the boot ships again -- but one CGRAM, the page every NMI ships:
    //  the field's C0/712E on ticks 1-2, the fight's CD/08B4 -> CF/E3C0 from tick 3, the arena's own colours)
    fieldFrameObjsFill(&bObjs, fq->vm, g_bootOam, g_bootVram, fm->liveHost.fxCgram, 1);
    battleBootPieces(&bPieces, &bObjs, bMot ? fm->mot : NULL);
    bFo = &bObjs;
  } else
  battleCombatantsRender(&bPieces, bOam ? bOamMem : bmem, bOam ? &g_bOamHost : &fm->liveHost);
  int nCmbPieces = bPieces.n;
  { void* const km = g_mot; g_mot = NULL;              // (the cloud, the bracket and the hand: as drawn below)
    if (!fm->defeatHold) {
      battleFxCloudRender(&bPieces, &fm->liveHost);            // a program's sprite cloud (CD/2BFC), OAM 4-19
      battleBracketRender(&bPieces, bmem, &fm->liveHost);      // active-PC selection bracket ($9609==0; battle_stance.md ADD6)
      battleTargetCursorRender(&bPieces, bmem, &fm->liveHost); // target hand over the enemy (replaces bracket, $9609==1, P5/A6.4)
    }
    g_mot = km; g_motOwn = CT_MOT_FIXED; g_bObjPalCur = -1; g_bObjSubPrio = -1; }
  // The pieces take their tiles and colours from the OAM the NMI shipped: it is published as the fight's sprite part
  // (frame.h CtFrameObjs: the entries, the OBJ VRAM image's names, the shipped CGRAM's OBJ rows) and each piece points
  // at its entry there (field_bpieces_oam.c; battle_oam_build.md sec. 8): the list's order, marks and owners stay the
  // painter's. (A check, CT_BATTLE_PIECESCMP: the painter's own pieces against that OAM, and the pieces drawn --
  // battle_pieces_cmp.h.)
  if (fm->battlePhase && bOam && !g_bFieldOam) {
    static CtFramePieces bPainter, bDrawn;
    const int cmp = CtBattlePiecesCmpOn();
    if (cmp) { bPainter.n = bPieces.n; memcpy(bPainter.e, bPieces.e, sizeof bPieces.e[0] * (size_t)bPieces.n); }
    int kept = 0;
    const int sw = CtBattlePiecesFromOam(&bPieces, &bObjs, CtBattlePieceClasses(), &fm->liveHost, &g_bOamHost, &kept);
    if (sw) bFo = &bObjs;
    if (cmp) {
      bDrawn.n = bPieces.n;
      for (int i = 0; i < bPieces.n; i++) CtFramePieceResolve(&bDrawn.e[i], &bPieces.e[i], bFo);
      CtBattlePiecesCmp(&bPainter, &bDrawn, sw, kept, &fm->liveHost, &g_bOamHost);
    }
  }
  fieldPieceIdCheck(&bPieces, bFo, &fm->assets, fm->frameNo);
  if (bObjOff) bPieces.n = nCmbPieces = 0;
  // (THE LINE LIMITS: the entries' list, plot's note)
  if (fm->battlePhase && g_fw == CAMW) CtFramePiecesLimits(&bPieces);
  if (fm->hd) {
    const BattleHdArena ar = { bArenaFb, cvwin, bLevel, &fm->liveHost, fxFrontOn, fm->bRaise, bRaiseTop,
                               wide, wideW, wideX, g_bwW && g_bwX != g_bwXc, g_bwBand };
    battleHdFrame(fm->hd, &bPieces, nCmbPieces, bFo, &fm->assets, &ar);
  }
  s_sideN = 0;
  if (g_bwW > CAMW && fm->battlePhase && !fm->defeatHold) battleSideSprites(fm, map, &bPieces, nCmbPieces, bFo);
  CtFramePiecesDraw(&bPieces, bFo, 0, nCmbPieces, fb);
  g_bFieldOam = NULL;
  g_bNoPopups = 0;
  if (bMot) { g_mot = NULL; g_motOwn = CT_MOT_FIXED; fm->mot->valid = 1; }
  g_bObjPrioMask = NULL;
  // The arena over its sprites (battleArenaLevels, above): every combatant's pixel is under it alike, PC or enemy, so it cannot
  // order them against each other; the Y sort does that.
  int prioKept = 0, prioCovered = 0;               // CT_BATTLE_PRIOTRACE: cell pixels over a priority tile
  for (int i = 0; i < CAMW * CAMH; i++) {
    const int p = objPrio[i] == 0xFF ? 2 : objPrio[i];   // (0xFF: a pixel with no priority kept, or no sprite)
    if (bLevel[i] == 3 && objPrio[i] != 0xFF) { if (p == 3) prioKept++; else prioCovered++; }
    // (the sprite under it is its sub pixel, mixed -- with OBJ on BOTH screens: the tile is the main screen's and
    //  the sprite showed through it. With OBJ on the sub screen ALONE the tile is on the sub screen with the sprite
    //  and beats it there like anywhere: the sub pixel is the tile's. battle_sprite_zorder.md.)
    if (p >= bLevel[i] || (g_objSubBoth && g_objSubDone[i])) continue;
    // The tile's pixel is the arena's as composed, not the raw tile: a priority tile is a BG1 / BG2 pixel like any
    // other to the rows' colour math (e.g. GATO's song: the beam, BG3 on the sub screen added to BG1 / BG2, CGADSUB
    // 03, tints the tree's canopy). battle_sprite_zorder.md.
    memcpy(fb + (size_t)i * 3, bArenaFb + (size_t)i * 3, 3);
    objPal[i] = 0xFF;                              // the BG tile is on top here, not the sprite
    if (bMot && (fm->mot->own[i] & 0x7F) >= CT_MOT_SPR) fm->mot->own[i] = CT_MOT_BG1F;   // (it hides a combatant there)
  }
  if ((prioKept || prioCovered) && getenv("CT_BATTLE_PRIOTRACE"))
    fprintf(stderr, "battleprio f%d $A5E3=%02X cells over priority tiles: %d in front (OBJ 3), %d covered\n",
            fm->liveHost.frames, bmem[BR_OBJ_PRIORITY_BASE], prioKept, prioCovered);
  // (their own priorities on the pixels they draw: the effect layer's BG3 pass below reads them, CtBattleFxObjPrio.
  //  MEASURED on the rule's cartridge, playthrough leg 159 (the Core's fight, f53550): the target hand, OAM 0 attribute
  //  32 (priority 3), over an enemy of attribute 08 (priority 0) -- plain on the picture; with the enemy's 0 under it the
  //  port's BG3 pass took the hand's pixels for an OBJ 0 sprite and added BG3 to them (45 px).)
  g_mot = bMot ? fm->mot : NULL;                  // (for the frames between their pieces have no owner: the screen's)
  g_bObjPrioMask = objPrio;
  CtFramePiecesDraw(&bPieces, bFo, nCmbPieces, bPieces.n, fb);   // the cloud, the bracket, the hand (recorded above)
  g_mot = NULL;
  g_bObjPrioMask = NULL;
  g_bCellMode = 0; g_bCellKeep = NULL;
  CtBattleFxObjPrio(objPrio);                     // (the sprites' priorities, now that they are drawn)
  if (bMot && fxFrontOn) battleMotLight(fm->mot, bMotCanvas, cvwin, &fm->liveHost);
  static uint8_t scenery[CAMW * CAMH * 3];          // (an art pack's arena, a mod: fieldMapHdFront)
  if (fxFrontOn && bMot && fm->mot->map) memcpy(scenery, fb, sizeof scenery);
  if (fxFrontOn)                                  // mode 1 + $2105 bit 3 (ppu.c actMode 8): BG3's priority tiles are
    CtBattleFxFrontApply(fb, CAMW, CAMH, fxFrontFb, cvwin, objPal);   // in front of every OBJ and BG1/BG2 priority tile --
                                                   // and the Ice crystal's are added to what is under them
  if (fxFrontOn && bMot && fm->mot->map) fieldMapHdFront(fm, scenery, fb, objPal);
  if (fxFrontOn) {                                 // ...and the sprites' own share of the rows' colour math: the clip,
    long nm = CtBattleFxObjMath(fb, CAMW, CAMH, objPal, &fm->liveHost);   // and CGADSUB bit 4 on OBJ palettes 4-7
    if (nm && getenv("CT_BATTLE_OBJMATHTRACE")) fprintf(stderr, "battleobjmath f%d %ld px\n", fm->liveHost.frames, nm);
  }
  g_bObjPalMask = NULL; g_bObjPalCur = -1;
  if (fm->bRaise) {                                    // (lowered back: the held picture, its top rows the arena's)
    const size_t up = bRow * (size_t)fm->bRaise, keep = bRow * (size_t)(CAMH - fm->bRaise);
    memmove(fb + up, fb, keep); memcpy(fb, bRaiseTop, up);
    if (bMot) {                                    // ...and the frames between's record of it, the same
      memmove(g_bMotCanvas + up, g_bMotCanvas, keep); memcpy(g_bMotCanvas, bRaiseTop, up);
      memmove(bMotCanvas + up, bMotCanvas, keep); memcpy(bMotCanvas, bRaiseTop, up);
      memmove(fm->mot->own + CAMW * fm->bRaise, fm->mot->own, (size_t)CAMW * (CAMH - fm->bRaise)); memset(fm->mot->own, CT_MOT_BG1, (size_t)CAMW * fm->bRaise);
      memmove(fm->mot->world + CAMW * fm->bRaise, fm->mot->world, (size_t)CAMW * (CAMH - fm->bRaise)); memset(fm->mot->world, 0, (size_t)CAMW * fm->bRaise);
      for (int i = 0; i < fm->mot->nspx; i++) fm->mot->spx[i].y = (int16_t)(fm->mot->spx[i].y + fm->bRaise);
      for (int i = 0; i < fm->mot->nspr; i++) fm->mot->sprY[i] += fm->bRaise;
    }
  }
  if (bMot) memcpy(g_motPic, fb, (size_t)CAMW * CAMH * 3);   // (finished: what changes from here on is drawn over the fight)
  if (held) {                                      // (the fight's last sprites are the world's: they stand where the view does)
    if (bMot) battleMotWiden(fm->mot, wide, wideW, wideX, NULL);
    for (int y = 0; y < CAMH; y++) memcpy(wide + ((size_t)y * wideW + wideX) * 3, fb + (size_t)y * CAMW * 3, (size_t)CAMW * 3);
  }
  memcpy(g_bWorld, fb, sizeof g_bWorld);           // (the widescreen: what the screen-fixed boxes below cover)
  memset(g_bBoxRow, 0, sizeof g_bBoxRow);
  { long rl = 0; const uint8_t* rr = CtBattleRom(&rl);
    int fdy = fm->defeatHold ? 0 : fillBoxBegin(fb, battleWindowsBottom(bmem) ? CT_BRESULT_Y_TOP : CT_BRESULT_Y_BOTTOM, CT_BRESULT_H);
    if (!fm->defeatHold) battleResultsRender(fb, &fm->liveHost, fm->font, rr, rl);   // battle_results_window.md sec. V: victory results box (top)
    fillBoxEnd(fb, fdy); }
}
