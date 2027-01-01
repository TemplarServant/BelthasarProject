// field_wide_scenes.c - see field_wide_scenes.h. Nothing is written to the game: the object, its latch and every collision
// stay the ROM's. disasm/notes/wide_side_scenes.md has the scenes one by one, with what each number was measured on.
#include "field_wide_scenes.h"
#include "field_vm.h"
#include "field_canvas.h"
#include "menu_ram.h"
#include "bank7f_ram.h"
#include "settings.h"
#include <string.h>

enum {
  SIDE_ENTERS,        // placed beside the view, then walks in: its picture has walked there from the frame's edge
  SIDE_LEAVES,        // walks out and is hidden beside the view: its picture walks on, out of the frame
  SIDE_GOES,          // walks beside the view and is then set farther along, on a tile: its picture walks there
  SIDE_STAYS,         // hidden until the lead comes near, always shown on one tile: its picture stands there meanwhile. Not once
                      //  the view has shown the tile empty, nor when the object that shows it (`who`) is gone
  SIDE_WAITS,         // shown beside the view for what comes after the next fight: no picture until then
  SIDE_AHEAD,         // waits on one tile and rolls to another: its picture waits farther along and rolls the rest of the way
                      //  meanwhile, in the view too. Art direction, not a pop: with the option scene_adjustments
};
enum { TO_LEFT = -1, TO_RIGHT = 1, FACE_LEFT = 2, FACE_RIGHT = 3 };
#define SIDE_BODY 20  // this far past the frame's edge, a figure has no pixel in the picture

typedef struct {
  uint16_t loc; uint8_t obj, kind;
  uint8_t who; uint16_t ip;     // the moment: the object whose script comes to the op at `ip`. AHEAD: the figure's last part to
                                //  arrive, and the $7F byte that tells another visit by a bit of `pace`
  int8_t dir; uint8_t pace;     // ENTERS, LEAVES, GOES: which way it walks, 1/16 px a frame
  uint8_t frames;               // ENTERS: from that moment until it walks on from the tile the script places it on
  uint8_t tx, ty;               // ENTERS, GOES, STAYS, AHEAD: that tile
  uint8_t from, to;             // AHEAD: the map column its picture waits at, and the one where it is the ROM's again
} SideScene;

static const SideScene kSideScenes[] = {
  // Guardia Castle's hall, the arrest: four soldiers, two from each side. The caller waits (op AD) before each pair.
  { 0x015, 31, SIDE_ENTERS, 16, 0x0ED5, TO_RIGHT, 32, 66, 0x13, 0x34 },
  { 0x015, 32, SIDE_ENTERS, 16, 0x0ED5, TO_RIGHT, 32, 66, 0x13, 0x34 },
  { 0x015, 29, SIDE_ENTERS, 16, 0x0EE6, TO_LEFT,  32, 66, 0x2B, 0x34 },
  { 0x015, 30, SIDE_ENTERS, 16, 0x0EE6, TO_LEFT,  32, 66, 0x2B, 0x34 },
  // Heckran's cave: four enemies come in one after another, the first after the party's own walk (op D9: 80 frames, by
  // where the party stood -- its picture is there 16 frames early and waits).
  { 0x02F, 14, SIDE_ENTERS, 0, 0x03C7, TO_RIGHT, 32, 68, 0x28, 0x32 },
  { 0x02F, 15, SIDE_ENTERS, 0, 0x03D1, TO_RIGHT, 32, 32, 0x28, 0x32 },
  { 0x02F, 16, SIDE_ENTERS, 0, 0x03D5, TO_RIGHT, 32, 32, 0x28, 0x32 },
  { 0x02F, 17, SIDE_ENTERS, 0, 0x03D9, TO_RIGHT, 32, 32, 0x28, 0x32 },
  // Truce Canyon: the bird by the ledge. Object 10 shows it by the lead's place, until the fight there removes object 10.
  { 0x070, 11, SIDE_STAYS, 10, 0, 0, 0, 0, 0x0B, 0x04 },
  // Zenan Bridge, the first visit: a knight walks off to the left.
  { 0x087, 21, SIDE_GOES, 0, 0, TO_LEFT, 32, 0, 0x26, 0x08 },
  // The second: the three fallen knights, set aside for after the fight; then Zombor's bones, flying in one by one.
  { 0x087, 21, SIDE_WAITS, 21, 0x0A39, 0, 0, 0, 0, 0 },
  { 0x087, 22, SIDE_WAITS, 22, 0x0ADC, 0, 0, 0, 0, 0 },
  { 0x087, 23, SIDE_WAITS, 23, 0x0B72, 0, 0, 0, 0, 0 },
  { 0x087, 25, SIDE_ENTERS, 1, 0x0493, TO_LEFT, 32, 68, 0x16, 0x08 },
  { 0x087, 28, SIDE_ENTERS, 1, 0x0499, TO_LEFT, 32, 36, 0x16, 0x08 },
  { 0x087, 26, SIDE_ENTERS, 1, 0x04AA, TO_LEFT, 32, 32, 0x16, 0x08 },
  { 0x087, 27, SIDE_ENTERS, 1, 0x04AE, TO_LEFT, 32, 32, 0x16, 0x08 },
  // ...and Ozzie, who runs off to the left after them (the caller removes him: op 0A at 04C7).
  { 0x087, 10, SIDE_LEAVES, 1, 0x04C9, TO_LEFT, 32, 0, 0, 0 },
  // Denadoro: the figure on the ledge walks off to the left.
  { 0x091, 9, SIDE_LEAVES, 9, 0x0308, TO_LEFT, 32, 0, 0, 0 },
  // The bridge of the Dragon Tank: its body, head and wheel wait over the tower's door. At 100 the head stands clear of the
  // tower's wall, and the body still comes out of the door ($7F:0057 bit 2: the attract's visit, 0486).
  { 0x01C, 13, SIDE_AHEAD, 14, 0x0057, TO_RIGHT, 0x04, 0, 0x04, 0x09, 100, 168 },
  { 0x01C, 14, SIDE_AHEAD, 14, 0x0057, TO_RIGHT, 0x04, 0, 0x04, 0x09, 100, 168 },
  { 0x01C, 15, SIDE_AHEAD, 14, 0x0057, TO_RIGHT, 0x04, 0, 0x04, 0x09, 100, 168 },
};
// The objects whose own loop recolours them at every pass. Until the ROM latches them they have no row of their own
// ($0F81,X is 0: the op works on OBJ row 0), and they came near in other colours than the ones they have in the view.
// Mt. Woe's two sparkles, at one level; the Sun Keep's stone in its four ages, up and down (the rise's op stands here: the
// level is its record's, src/app/field_flow.c).
static const struct { uint16_t loc; uint8_t obj, op[5]; } kTinted[] = {
  { 0x188, 15, { 0x88, 0x44, 0x0F, 0xFF, 0x01 } },   // 0219-0242
  { 0x189, 12, { 0x88, 0x44, 0x0F, 0xFF, 0x01 } },   // 011D-0146
  { 0x040, 8, { 0x88, 0x40, 0x0F, 0x08, 0x08 } },    // 0104-0113, 0124-0133, 0137-0146
  { 0x0BF, 8, { 0x88, 0x40, 0x0F, 0x04, 0x08 } },    // 0049-0059
  { 0x0FD, 8, { 0x88, 0x40, 0x0F, 0x04, 0x0F } },    // 0045-0055
  { 0x0FF, 8, { 0x88, 0x40, 0x0F, 0x0F, 0x08 } },    // 010E-0125
};
const uint8_t* fieldWideSceneTint(int loc, int o) {
  for (int k = 0; k < (int)(sizeof kTinted / sizeof kTinted[0]); k++) if (kTinted[k].loc == loc && kTinted[k].obj == o) return kTinted[k].op;
  return NULL;
}
// A room whose camera never moves from its first 256 columns, over backgrounds that repeat every 256: they go on at both sides,
// and what its front (BG1) has past column `front` -- parts the scene never shows -- is left out.
static const struct { uint16_t loc, front; } kOpenRooms[] = {
  { 0x1D9, 256 },   // the winged Epoch over the sea: a second pair of wings stood to its right
};
int fieldWideSceneFront(int loc) {
  for (int k = 0; k < (int)(sizeof kOpenRooms / sizeof kOpenRooms[0]); k++) if (kOpenRooms[k].loc == loc) return kOpenRooms[k].front;
  return 0;
}
enum { SIDE_SCENES = sizeof kSideScenes / sizeof kSideScenes[0] };

typedef struct { int known, ip, on, t, x, y, shown; } SideState;   // x, y: LEAVES, GOES: where it was last shown
static SideState g_state[SIDE_SCENES];
static WideScenePic g_pic[64];
static uint8_t g_has[64];
static int g_frame;

void fieldWideScenesReset(void) { memset(g_state, 0, sizeof g_state); memset(g_has, 0, sizeof g_has); }
const WideScenePic* fieldWideScenePic(int o) { return o >= 0 && o < 64 && g_has[o] ? &g_pic[o] : NULL; }

// One row, one frame: 1 and `q` when the object's picture is not its own state.
static int sideSceneStep(const CtScene* vm, const WideSceneView* v, const SideScene* s, SideState* st, int rom, WideScenePic* q) {
  const uint8_t* w = CtSceneMem7E((CtScene*)vm);
  int ip = CtSceneObjIp(vm, s->who, NULL);                             // (a function called; else its own loop's, whose stored
  if (ip < 0) ip = 1 + (w[FV_OBJ_IP + s->who * 2] | (w[FV_OBJ_IP + 1 + s->who * 2] << 8));   //  pointer is the op's address - 1)
  const int now = st->known && ip == s->ip && st->ip != ip;            // the moment: the script has just come there
  int pl, sp, ax, ay, fa; CtSceneActor(vm, s->obj, &pl, &sp, &ax, &ay, &fa);
  const int alive = CtSceneActorInRoom(vm, s->obj) && !(w[FV_OBJ_STATE + s->obj * 2] & 0x80);
  const int vis = w[FV_OBJ_VISIBLE + s->obj * 2], was = st->shown;
  const int shown = st->shown = alive && vis && !(vis & 0x80) && ax < 0xF00;   // (8B FF FF: placed off the map)
  const int sx = st->x - v->camx, beside = was && (sx < v->wideX - 12 || sx >= v->wideX + CAMW + 12);
  const int left = v->camx - SIDE_BODY, right = v->camx + v->wideW + SIDE_BODY;
  st->known = 1; st->ip = ip;
  *q = (WideScenePic){ .x = ax, .y = ay, .moving = 1, .facing = s->dir > 0 ? FACE_RIGHT : FACE_LEFT };
  switch (s->kind) {
    case SIDE_ENTERS: {
      if (now) { st->on = 1; st->t = 0; }
      if (!st->on) return 0;
      const int x = s->tx * 16 + 8, way = s->dir > 0 ? x - left : right - x;       // (from out of the frame to its tile)
      const int todo = s->frames - st->t++, need = (way * 16 + s->frames - 1) / s->frames;
      int back = todo * (need > s->pace ? need : s->pace) / 16;    // (faster only in a very wide frame)
      if (back < 0 && !shown) back = 0;                            // (it waits on its tile for the script)
      q->x = x - s->dir * back; q->y = shown ? ay : s->ty * 16 + 15; q->moving = back != 0;
      const int met = shown && CtSceneActorMoving(vm, s->obj) && (q->x - ax) * s->dir >= -2;
      if (way <= 0 || rom || met) { st->on = 0; return 0; }        // (its own state is its picture from here)
      return back < way; }
    case SIDE_LEAVES:
      if (shown) { st->on = 0; st->x = ax; st->y = ay; return 0; }
      if (now && beside) { st->on = 1; st->t = 0; }
      if (!st->on) return 0;
      q->x = st->x + s->dir * (++st->t * s->pace / 16); q->y = st->y;
      return st->on = q->x > left && q->x < right;
    case SIDE_GOES: {
      const int way = (ax - st->x) * s->dir;
      if (beside && shown && way > 16 && ax == s->tx * 16 + 8 && ay == s->ty * 16 + 15 && !st->on) { st->on = 1; st->t = 0; }
      const int gone = ++st->t * s->pace / 16;
      if (!shown || !st->on || gone >= way) { st->on = 0; st->x = ax; st->y = ay; return 0; }
      q->x = st->x + s->dir * gone; q->y = st->y + (ay - st->y) * gone / way;
      return 1; }
    case SIDE_STAYS:
      q->x = s->tx * 16 + 8; q->y = s->ty * 16 + 15; q->moving = 0; q->facing = fa;
      if (vis) st->on = 0;
      else if (q->x > v->camx + v->wideX - SIDE_BODY && q->x < v->camx + v->wideX + CAMW + SIDE_BODY &&
               q->y > v->camy && q->y < v->camy + CAMH + 2 * SIDE_BODY) st->on = 1;     // (on: seen empty)
      return alive && !vis && !st->on && !(w[FV_OBJ_STATE + s->who * 2] & 0x80);
    case SIDE_AHEAD: {
      const int x0 = s->tx * 16 + 8, from = s->from, x1 = s->to;
      int lp, ls, lx, ly, lf; CtSceneActor(vm, s->who, &lp, &ls, &lx, &ly, &lf);
      // (Told from this frame alone, so a snapshot loaded in the middle of the roll finds it. `who`: all the parts are the
      // ROM's again in one frame, for they cover one another. `pace` at $7F:`ip`: the attract's visit sets it down elsewhere.)
      if (!shown || ax < x0 || lx >= x1 || ay != s->ty * 16 + 15 || (w[B7_IMAGE(s->ip)] & s->pace) || !CtSettingsGet()->sceneAdjust) return 0;
      const int at = w[MR_FIELD_OBJ_X + s->obj * 2] | w[MR_FIELD_OBJ_X + 1 + s->obj * 2] << 8;   // (its place, 12.4)
      q->wx = at >= x1 * 16 ? at : from * 16 + (at - x0 * 16) * (x1 - from) / (x1 - x0);
      q->x = q->wx >> 4; q->moving = CtSceneActorMoving(vm, s->obj); q->facing = fa; q->whole = 1;
      return 1; }
    default:                                                                         // SIDE_WAITS
      if (now) st->on = 1;
      q->out = 1;
      return st->on;
  }
}
void fieldWideScenesStep(const CtScene* vm, const WideSceneView* v, const int* rom) {
  if (v->frame != g_frame + 1)                     // the sides were not drawn (a fight, a menu): what was under way is over
    for (int k = 0; k < SIDE_SCENES; k++) g_state[k] = (SideState){ 0 };
  g_frame = v->frame;
  memset(g_has, 0, sizeof g_has);
  for (int k = 0; k < SIDE_SCENES; k++) {
    const SideScene* s = &kSideScenes[k];
    if (s->loc != v->loc || s->obj >= CtSceneActorCount(vm)) continue;
    WideScenePic q;
    if (!sideSceneStep(vm, v, s, &g_state[k], rom[s->obj], &q) || (rom[s->obj] && !q.out && !q.whole)) continue;   // (never beside the ROM's own)
    g_has[s->obj] = 1; g_pic[s->obj] = q;
  }
}
