// The field's collision (field_collide.h): the per-tile planes and the player's feeler path C0/8A6D. Moved out of
// field.c unchanged (docs/ROADMAP.md D8).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "scene.h"
#include "assets.h"
#include "ct_vm.h"
#include "field_vm.h"
#include "move.h"
#include "collision.h"
#include "player.h"
#include "motion.h"
#include "audio.h"
#include "field_host.h"
#include "field_collide.h"
#include "field_ram.h"
#include "battle_ram.h"
#include "menu_ram.h"

// ---- Field collision data (per-tile shape and z/flags, from CT_ASSET_COLLISION). The player's collision is the
// engine's feeler path (fieldPlayerCollide, below). ----
// The planes as WRAM holds them: prop0 at $7E:30C0, prop1 at $7E:7000, prop2 at $7E:7040, tile (row << 8) | col, which
// the location load streams (C0/A630) and ops E4/E5 move (C0/AF4E). The host keeps them packed per cell
// (pack_collision), so a state whose map differs from the load and each scripted copy re-read the cells from WRAM.
// Returns the number of cells that changed. disasm/notes/collision.md.
int fieldCollFromWramRect(Coll* c, const uint8_t* s, int x0, int y0, int x1, int y1) {
  if (!c->shp || !c->zb || !s || c->cw > 64 || c->ch > 64) return 0;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 >= c->cw) x1 = c->cw - 1;
  if (y1 >= c->ch) y1 = c->ch - 1;
  int changed = 0;
  for (int y = y0; y <= y1; y++)
    for (int x = x0; x <= x1; x++) {
      int i = y * c->cw + x, o = (y << 8) | x;
      int b0 = s[FR_TILE_PROP0 + o], b1 = s[FR_TILE_PROP1 + o], b2 = s[FR_TILE_PROP2 + o];
      int zf = ((b2 & 0x04) ? 0x01 : 0) | ((b2 & 0x08) ? 0x02 : 0) | ((b2 & 0x20) ? 0x04 : 0) |
               ((b1 & 0x10) ? 0x08 : 0) | ((b2 & 0x40) ? 0x10 : 0) | ((b1 & 0x40) ? 0x20 : 0);
      uint8_t shp = (uint8_t)((b0 >> 2) & 0x1F), zb = (uint8_t)((b2 & 3) | (zf << 2));
      uint8_t mv = (uint8_t)(((b2 & 0x80) ? 1 : 0) | ((b2 & 0x10) ? 2 : 0));
      if (c->shp[i] != shp || c->zb[i] != zb || (c->mv && c->mv[i] != mv)) changed++;
      c->shp[i] = shp; c->zb[i] = zb; if (c->mv) c->mv[i] = mv;
    }
  return changed;
}
int fieldCollFromWram(Coll* c, const uint8_t* s) { return fieldCollFromWramRect(c, s, 0, 0, 63, 63); }
// Full-solid test for the talk-across-the-counter reach (shape 1 = solid block).
int fieldTileWalkable(const Coll* c, int tx, int ty, int pz) {
  (void)pz;
  if (!c->shp || tx < 0 || ty < 0 || tx >= c->cw || ty >= c->ch) return 0;
  return c->shp[ty * c->cw + tx] != 1;
}
// NPC/mover map-collision hook for the VM (CtSceneSetTileSolid): the ROM's mover test at C0/ACFD (also C0/31E5 and op
// 0x96's C0/4FE0), `LDA $7E7040,X / BMI`: prop2 bit 7 = mover-solid, the asset's mover plane c->mv. The player path
// (C0/9C5C) reads the shape plane instead. An asset without the mover plane is never solid here.
// disasm/notes/field_mover_wall_masks.md.
int fieldNpcTileSolid(void* ctx, int tx, int ty) {
  const Coll* c = (const Coll*)ctx;
  if (!c || !c->mv || tx < 0 || ty < 0 || tx >= c->cw || ty >= c->ch) return 0;
  return (c->mv[ty * c->cw + tx] & 1) != 0;   // ROM $7E7040,X bit7 = mover-solid
}

// ---- Player collision: the engine's feeler path (C0/8A6D CtPlayerCollide). The prop bytes come from the scene's
// WRAM planes, or are rebuilt from the asset's packed planes; the dispatch, the eight directional feeler/slide
// handlers and the 9C5C commit run on a scratch WRAM, and the clamped velocity moves the sub-pixel position. ----
// CT_DUMPWRAM_AT: a frame, or `end` -- the frame an event-anchored walkscript ran out (g_wsEndAt), the leg's end then.
int g_wsEndAt = -1;
int fieldDumpAt(int frameNo) {
  static int done;
  const char* a = getenv("CT_DUMPWRAM_AT");
  if (!a) return -1;
  if (strcmp(a, "end")) return atoi(a);
  if (g_wsEndAt < 0 || done) return -2;
  done = 1; return frameNo;                       // the first frame (field or world) once the script ran out
}
// C0/1943-1956 / C0/0CCE-0CE8, the menu entry's fade: `LDA $19 / BEQ / BMI -> the switch, else DEC $19` once a frame,
// from the brightness the field has. menuT counts the fade as if from 15: its start is 15 - $0119 (CtSceneBright); the
// world's fade is its own (0), and vm = NULL keeps the whole 15 steps. disasm/notes/menu_shell_timing.md.
int fieldMenuFadeT0(CtScene* vm, int inWorld) {
  if (inWorld || !vm) return 0;
  int b = CtSceneBright(vm);
  return 15 - (b < 0 ? 0 : b > 15 ? 15 : b);
}
int g_fieldExitDue;   // the frame's head will commit a location change (C0/0C8A): no controller after it
uint8_t g_collRam[0x13000];
const Coll* g_fc;
const uint8_t* g_fcWram;   // the scene's $7E page for fieldTileFetch (NULL: the host's packed planes)
// $1D1E/$1D1F, the map's wrap masks (a size's next power of two minus one: 32 -> 0x1F, 48 or 64 -> 0x3F).
void fieldCollMasks(uint8_t* d, const Coll* c) {
  // The loader's bytes when the scene has them (MEASURED, loc 074 and 077: 3F 3F on maps whose packed planes are smaller).  Without
  // WRAM, the packed size.
  d[0x1E] = (g_fcWram && g_fcWram[FR_MAP_MASK_X]) ? g_fcWram[FR_MAP_MASK_X] : (uint8_t)(c->cw <= 16 ? 0x0F : c->cw <= 32 ? 0x1F : 0x3F);
  d[0x1F] = (g_fcWram && g_fcWram[FR_MAP_MASK_Y]) ? g_fcWram[FR_MAP_MASK_Y] : (uint8_t)(c->ch <= 16 ? 0x0F : c->ch <= 32 ? 0x1F : 0x3F);
}
int fieldTileFetch(uint8_t* ram, uint8_t* b0, uint8_t* b1, uint8_t* b2) {
  uint8_t* d = ram + 0x1D00;
  // C0/9AA1 / C0/9AC8 `AND $1E` (16-bit, $1D1E = the column mask, $1D1F = the row's): the tile hi-bytes wrap at the map's
  // size and no bound exists. MEASURED, the rule's cartridge, playthrough leg 116 (loc 199, masks 1F / 3F): the lead walks
  // from y 3FF0 on into row 40 = row 0 (f60262); the port's bound made it a wall and the walk stopped there.
  int tx = d[0x67] & d[0x1E], ty = d[0x69] & d[0x1F];      // tentative tile hi-bytes ($1D67/$1D69)
  if (!g_fc->shp || (!g_fcWram && (tx >= g_fc->cw || ty >= g_fc->ch))) return 1;   // (the packed planes' own bound)
  // The prop planes the ROM reads: C0/9AC8 fetches $7E:30C0 / $7E:7000 / $7E:7040 at (row << 8) | col (streamed by the
  // load, lz.c ct_lz_map_to_wram; moved by C0/AF4E; carried by a seed). The packed copy below keeps only the bits the
  // shape decode and the door latch use and drops prop1's low nibble, the conveyor (C0/9D6E `LDA $5A / AND #0C`,
  // direction `AND #03`) that scripts copy in (loc 083's falling stairs). So with a scene, read the WRAM.
  if (g_fcWram) {
    int o = (ty << 8) | tx;
    *b0 = g_fcWram[FR_TILE_PROP0 + o]; *b1 = g_fcWram[FR_TILE_PROP1 + o]; *b2 = g_fcWram[FR_TILE_PROP2 + o];
    return 0;
  }
  int i = ty * g_fc->cw + tx;
  uint8_t zb = g_fc->zb[i];
  *b0 = (uint8_t)(g_fc->shp[i] << 2);                      // shape -> prop0 bits 2-7
  // zb bit7 = prop1&0x40 (SPRITE_FRONT_TOP, $6E); zb bit5 = prop1&0x10, the door flag C0/9D43
  // tests (`LDA $7E7000,X / BIT #10`).
  *b1 = (uint8_t)(((zb & 0x80) ? 0x40 : 0) | ((zb & 0x20) ? 0x10 : 0));
  // z(0-1) | IGNORE_Z(2) | INVERTED(3) | Z_NEUTRAL(5) | FRONT(6); bit4 (the solid plane's z high bit, prop2&0x10)
  // lives in the mover plane (mv bit1): the 9B62 solid tail reads (b2&0x18)>>3.
  uint8_t mv = g_fc->mv ? g_fc->mv[i] : 0;
  *b2 = (uint8_t)((zb & 0x0F) | ((zb & 0x10) << 1) | (zb & 0x40) | ((mv & 0x02) << 3));
  return 0;
}
// C0/9DDE, the location-arrival tile evaluation: on every load the ROM reads the tile from $0102 (C0/9AC8), pins the
// probe at $66=$80 / $68=$FF, runs the shape decode C0/9AD3 and copies $5E into $1D34 (9E20/9E22), so a ladder's tile
// mode does not survive a door. The plane $0155 and the PCs' OAM pairs $0C00/$0C01 go through CtSceneArrivalPriorities.
// With no collision plane the 9E20 store is never reached: $1D34 stays clear. disasm/notes/field_ladder_anim.md.
// Returns the plane C0/9DF8-9DFE stores in $0155 (`LDA $6A / BNE / LDA #01`), or -1 where the store is not reached
// (no collision plane, a tile off the map): the load's own 01 (C0/0C4C) stands.
int fieldArrivalTileMode(const Coll* c, double px, double py, CtScene* vm) {
  uint8_t* d = g_collRam + 0x1D00;
  d[0x34] = 0;
  if (!c || !c->shp) { CtSceneArrivalPriorities(vm, 0, 0, 0, 0); return -1; }
  g_fc = c; g_fcWram = vm ? CtSceneMem7E(vm) : NULL; fieldCollMasks(d, c);
  int X = ((int)(px * 16.0 + 0.5)) & 0xFFFF;              // the lead's words $1800/$1880 (px, py = word/16);
  int Y = ((int)(py * 16.0 + 0.5)) & 0xFFFF;              //   their high bytes = the arrival tile $0102/$0103
  d[0x67] = (uint8_t)(X >> 8); d[0x69] = (uint8_t)(Y >> 8);   // the tile the fetch hook reads
  d[0x66] = 0x80; d[0x68] = 0xFF;                         // 9DED LDA #80 / STA $66 ; 9DF1 LDA #FF / STA $68
  uint8_t b0 = 0, b1 = 0, b2 = 0;
  if (fieldTileFetch(g_collRam, &b0, &b1, &b2)) { CtSceneArrivalPriorities(vm, 0, 0, 0, 0); return -1; }   // off-map
  d[0x58] = b0; d[0x5A] = b1; d[0x5C] = b2;
  CtCollisionShapeDecode(g_collRam);                      // 9DF5 JSR C0/9AD3
  CtSceneArrivalPriorities(vm, 1, d[0x6A], d[0x6E], d[0x6F]);   // 9DF8-9E1D: $0155 and the three PCs' OAM priority pairs
  d[0x34] = d[0x5E];                                      // 9E20 LDA $5E / 9E22 STA $1D34
  return d[0x6A] ? d[0x6A] : 1;                           // 9DF8-9DFE
}

// One frame of player movement through the engine's controller (C0/881E CtPlayerControl): seed from the momentum
// $1D2A/$1D2B -> d-pad dispatch (88EE) -> 8A6D feeler collision and 9923 actor collision over the live NPCs -> 9175
// edge clamp -> $1D32/$1D33, then the AAFD integrate ($1800 += $1D32). dx/dy in {-1,0,1}; px/py in pixels (16
// subpixels). Returns 1 if moved; updates *pz. applyMove=0 computes the post-collision state without integrating
// the lead (a script-locked lead while the camera pans, e.g. the knockdown fall-pan). outReqX/Y, when given, get the
// clamped scroll request $1D2E/$1D30 (1/16 px, signed) that the VM camera consumes (field_camera_unification.md
// G.1.2); a wall zeroes it, so camera and lead stop together.
int g_touchLatchSeq = 0;   // the touch latch was written by this host's C0/881E (fieldPlayerCollide)
int fieldPlayerCollide(const Coll* c, CtScene* vm, int playerObj, int* pz, double* px, double* py, int dx, int dy, int run, int applyMove, int* outReqX, int* outReqY) {
  uint8_t* ram = g_collRam; uint8_t* d = ram + 0x1D00;
  if (outReqX) *outReqX = 0; if (outReqY) *outReqY = 0;
  // The conveyor momentum $1D2A/$1D2B (C0/9DA2-9DBE's, C0/88E5 carries it into the step) is a byte of the scene's
  // WRAM: a script writes it there -- the Sunken Desert's ambush runs op 4B (C0/67FB) `$7E:1D2A = 0000` as it takes
  // control, and the cartridge's lead stops on the sand (leg 137h). This host's image takes the scene's on entry and
  // hands it back below.
  uint8_t* const mw = vm ? CtSceneMem7E(vm) : NULL;
  if (mw) { d[0x2A] = mw[FR_CONVEYOR_VEL_X]; d[0x2B] = mw[FR_CONVEYOR_VEL_Y]; }
  // g_fieldExitDue: C0/0C76 runs at C0/00A4, ahead of C0/881E, and a drained $0119 leaves the main loop there (CtSceneExitCommit); this
  // host runs the controller before its tick. MEASURED, leg 20: one more commit on row 30 armed the conveyor momentum $1D2A the
  // cartridge never sets, and the idle lead took a step in the next location.
  if (!c->shp || g_fieldExitDue || (!dx && !dy && !d[0x2A] && !d[0x2B])) {   // idle + no conveyor momentum -> no move
    // C0/881E runs every frame while control is active, and its head clears the direction intent ($1D2C/$1D2D,
    // 88E5), so an idle frame leaves the intent and the velocity at zero. This host skips the controller on an
    // idle frame, so it makes that clear here: the anim selector C0/9E84 reads $1D2D, and a stale intent would
    // keep a ladder climb cycling after the d-pad is released.
    d[0x2C] = 0; d[0x2D] = 0; d[0x32] = 0; d[0x33] = 0;
    return 0;
  }
  g_fc = c; g_fcWram = vm ? CtSceneMem7E(vm) : NULL;
  CtCollisionSetTileFetch(fieldTileFetch);
  // With a scene, C0/9923 reads the scene's own object tables: the count $7F2000, $0F00,X / $1100,X / $1B01,X, the
  // party's $0197 / $0199 / $019B (its skips, and `CPX $019B`'s carry into the dy SBC) and the words $1800,X / $1880,X
  // -- the VM's WRAM holds every one of them. The world map (no scene) keeps a lone player at slot 2.
  const uint8_t* vsw = vm ? CtSceneMem7E(vm) : NULL;
  const int idx = vsw ? vsw[FV_PARTY_LEAD] : 2;
  ram[FV_PARTY_LEAD] = (uint8_t)idx;
  ram[FV_PARTY_MEMBER2] = vsw ? vsw[FV_PARTY_MEMBER2] : 0xFE; ram[FV_PARTY_MEMBER3] = vsw ? vsw[FV_PARTY_MEMBER3] : 0xFE;
  // The plane is the scene's $0155 (writers: the load C0/0C4C, the arrival tile C0/9DC3 -> 9DFE, the step commit
  // C0/9D54-9D5A), read from the VM's WRAM; `*pz` is only this host's mirror (the world map hands its own in).
  // disasm/notes/field_plane_0155.md.
  { const uint8_t* vw = vm ? CtSceneMem7E(vm) : NULL;
    ram[FR_LEAD_PLANE] = vw ? vw[FR_LEAD_PLANE] : (uint8_t)*pz; }
  // $1D1E/$1D1F, the map's wrap masks for the (row << 8) | col plane index: C0/9D35 builds the door index with
  // `AND $1E` / `AND $1F`. The oracle's values are the next power of two minus one per axis (32 -> 0x1F,
  // 48 or 64 -> 0x3F).
  fieldCollMasks(d, c);
  // populate the actor list so 9923 (player-vs-actor) blocks on the live VM NPCs: each placed actor is a
  // solid actor at its slot; the player (slot 2) is skipped (self). 9923 blocks if a solid actor is within
  // ~$E0 (14px) of the feeler probe point.
  for (int i = 0; i <= 0x7E; i += 2) ram[FV_OBJ_ACTIVE + i] = 0;   // clear stale active flags
  ram[FV_OBJ_ACTIVE + idx] = 1;                                    // player active (self-skipped)
  int maxoff = idx, nact = vm ? CtSceneActorCount(vm) : 0;
  if (vsw) {                                                // the scene's tables as they stand (C0/992D-9975)
    for (int x = 0; x <= 0x7E; x += 2) {
      ram[FV_OBJ_ACTIVE + x] = vsw[FV_OBJ_ACTIVE + x]; ram[FV_OBJ_STATE + x] = vsw[FV_OBJ_STATE + x]; ram[FV_OBJ_SOLID + x] = vsw[FV_OBJ_SOLID + x];
      ram[MR_FIELD_OBJ_X + x] = vsw[MR_FIELD_OBJ_X + x]; ram[MR_FIELD_OBJ_X + 1 + x] = vsw[MR_FIELD_OBJ_X + 1 + x];
      ram[MR_FIELD_OBJ_Y + x] = vsw[MR_FIELD_OBJ_Y + x]; ram[MR_FIELD_OBJ_Y + 1 + x] = vsw[MR_FIELD_OBJ_Y + 1 + x];
    }
    ram[FV_SCRIPT_IMAGE] = vsw[FV_SCRIPT_IMAGE];
    nact = 0;                                               // (the synthetic list below is the world map's)
  }
  for (int i = 0; i < nact; i++) {
    if (i == playerObj) continue;                           // the lead-PC object = the player itself (its
                                                            // own solid sprite must not block the feelers)
    if (CtSceneActorMode(vm, i) == 1 || CtSceneActorMode(vm, i) == 2) continue;  // the lead walks through its own
                                                            // party followers (9923 skips the party objects
                                                            // $0197/$0199/$019B)
    int pl, sp, ax, ay, fa; CtSceneActor(vm, i, &pl, &sp, &ax, &ay, &fa);
    int off = 4 + i * 2;                                    // NPC slots above the player slot
    // C0/9933's gate is $0F00,X, the camera-window activation latch the VM maintains (C0/A810 pass, 0/3770), not
    // CtSceneActor's render `placed`.
    const uint8_t* vs = CtSceneMem7E(vm);
    if (off > 0x7E || !vs || !vs[FV_OBJ_ACTIVE + i * 2]) continue;
    // $1B01 = the 9923 solidity bit0: op 0x84 clears it for walk-through NPCs (the fair's
    // wandering green-haired kid runs '84 00' in its patrol loop). Default 1 = blocks.
    ram[FV_OBJ_ACTIVE + off] = 1; ram[FV_OBJ_STATE + off] = 0;
    ram[FV_OBJ_SOLID + off] = CtSceneActorSolid(vm, i) ? 0x01 : 0x00;
    // C0/9965 `LDA $1880,X` / C0/9975 `LDA $1800,X` read the object's own 12.4 words, fraction included, against the
    // probe ($66/$68) with `CMP #00E0`. The VM mirrors each positioned object's word at the end of its tick (ct_vm.c,
    // the A810 commit), i.e. the previous frame's integrate, which is what the ROM's 881E (00A7) sees.
    int nx = vs[MR_FIELD_OBJ_X + i * 2] | (vs[MR_FIELD_OBJ_X + 1 + i * 2] << 8), ny = vs[MR_FIELD_OBJ_Y + i * 2] | (vs[MR_FIELD_OBJ_Y + 1 + i * 2] << 8);
    (void)ax; (void)ay;
    ram[MR_FIELD_OBJ_X + off] = (uint8_t)nx; ram[MR_FIELD_OBJ_X + 1 + off] = (uint8_t)(nx >> 8);
    ram[MR_FIELD_OBJ_Y + off] = (uint8_t)ny; ram[MR_FIELD_OBJ_Y + 1 + off] = (uint8_t)(ny >> 8);
    if (off > maxoff) maxoff = off;
  }
  if (!vsw) ram[FV_SCRIPT_IMAGE] = (uint8_t)(maxoff / 2 + 1);       // $7F2000 actor count -> scan covers all slots
  // The lead's own words: C0/8AB5.. load `$1800,X` / `$1880,X` into $62/$64, and C0/9C5E-9C85 build the step's
  // cell and the door cell ($70/$72, C0/9D35) from them, so the probe sees the word itself, (px, py) * 16, with no
  // foot-anchor offset. disasm/notes/field_door_list.md sec. 5.
  int X = ((int)(*px * 16.0 + 0.5)) & 0xFFFF, Y = ((int)(*py * 16.0 + 0.5)) & 0xFFFF;
  ram[MR_FIELD_OBJ_X + idx] = (uint8_t)X; ram[MR_FIELD_OBJ_X + 1 + idx] = (uint8_t)(X >> 8);
  ram[MR_FIELD_OBJ_Y + idx] = (uint8_t)Y; ram[MR_FIELD_OBJ_Y + 1 + idx] = (uint8_t)(Y >> 8);
  ram[FR_DECISION_STATE] = 0; ram[FR_PLAYER_CONTROL] = 1; ram[FV_CAMERA_ALIGN_BUSY] = 0; ram[FR_LEAD_COLLISION_ON] = 1;         // control gates (free-roam)
  ram[BR_JOYPAD_HELD_WORD + 1] = (uint8_t)((dy < 0 ? 0x8 : 0) | (dy > 0 ? 0x4 : 0) | (dx < 0 ? 0x2 : 0) | (dx > 0 ? 0x1 : 0));
  ram[BR_JOYPAD_HELD_WORD] = run ? 0x02 : 0;                            // $F8 bit1 = the Dash row ($2996) of the latched held
                                                           // byte: C0/8925 `LDA $00F8 / BIT #02` picks delta 0x20
                                                           // (2 px/frame) over 0x10 (walk); `run` is the scene's
                                                           // own latched bit (crun).
  // C0/9175's edge clamp reads $1D1A-$1D1D, the location's scroll-mask bounds in tiles (the loader's; collision.md,
  // field_camera_unification.md), not the map's size. With a scene, the bytes the loader left in its WRAM; the world
  // map (no scene) keeps the map's.
  { const uint8_t* vw = vm ? CtSceneMem7E(vm) : NULL;
    if (vw) { ram[FR_SCROLL_BOUND_LEFT] = vw[FR_SCROLL_BOUND_LEFT]; ram[FR_SCROLL_BOUND_RIGHT] = vw[FR_SCROLL_BOUND_RIGHT]; ram[FR_SCROLL_BOUND_TOP] = vw[FR_SCROLL_BOUND_TOP]; ram[FR_SCROLL_BOUND_BOTTOM] = vw[FR_SCROLL_BOUND_BOTTOM]; }
    else { ram[FR_SCROLL_BOUND_LEFT] = 0; ram[FR_SCROLL_BOUND_RIGHT] = (uint8_t)(c->cw - 1); ram[FR_SCROLL_BOUND_TOP] = 0; ram[FR_SCROLL_BOUND_BOTTOM] = (uint8_t)(c->ch - 1); } }
  g_collPairCommit = 0;
  CtPlayerControl(ram);                                     // C0/881E: seed + d-pad + 8A6D + 9175 -> $1D32/$1D33
  if (mw) { mw[FR_CONVEYOR_VEL_X] = d[0x2A]; mw[FR_CONVEYOR_VEL_Y] = d[0x2B]; }   // (the momentum C0/9DA2-9DBE left, back in the scene's WRAM)
  // The commit's pair: C0/9D54-9D67 (`$6C` == 0) writes the plane $0155 and the lead's OAM priority pair `$0C00/$0C01,X`
  // (X = $0197) from the tile the step lands on ($6A/$6E/$6F); the collision engine runs on its own RAM image
  // (g_collRam, the lead at a fixed slot), so the scene's WRAM -- which the renderer reads -- takes them here.
  if (applyMove && vm && g_collPairCommit) {
    uint8_t* w = CtSceneMem7E(vm);
    if (w) { w[FR_LEAD_PLANE] = ram[FR_LEAD_PLANE];
             w[FV_OBJ_PRIO + w[FV_PARTY_LEAD]] = ram[FV_OBJ_PRIO + ram[FV_PARTY_LEAD]]; w[FV_OBJ_PRIO + 1 + w[FV_PARTY_LEAD]] = ram[FV_OBJ_PRIO + 1 + ram[FV_PARTY_LEAD]]; }
  }
  // The touch, from the ROM's own scan: C0/9923 records the overlapped object in $01EB (0x80 = none), re-armed by
  // the eight directional callers (C0/8A6D-C0/90BF), and op 0xB0's lead branch (C0/3054 -> C0/3154) consumes it.
  // It runs before the `!vx && !vy` return below: pressing into a solid actor must still fire the touch. The
  // object is X / 2. disasm/notes/field_touch_preempt.md.
  if (applyMove && vm) {
    int hit = ram[FV_TOUCH_LATCH];
    CtSceneSetTouchHit(vm, (hit & 0x80) ? -1 : hit / 2);
    g_touchLatchSeq++;
  }
  if (outReqX) *outReqX = (int8_t)d[0x2E];                  // the camera scroll request (post-8A6D, pre-99DE);
  if (outReqY) *outReqY = (int8_t)d[0x30];                  //   nonzero at a map edge (9175 zeroes velocity, not
                                                            //   $2E) so the camera's own 99DE edge test handles it
  *pz = ram[FR_LEAD_PLANE];                                        // 9C5C plane update
  int vx = (int8_t)d[0x32], vy = (int8_t)d[0x33];           // applied velocity $1D32/$1D33
  if (!vx && !vy) return 0;
  if (applyMove) { *px += vx / 16.0; *py += vy / 16.0; }    // AAFD integrate ($1800/$1880 += velocity)
  return applyMove ? 1 : 0;
}
