// host_world.c - the overworld in the Belthasar program: the frame's parts its picture is drawn from (frame.h; the drawers
// are world_pic.c) and its sound calls. The overworld engine is src/core/world: world.c, world_load.c (the load), world_run.c.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include "SDL.h"
#include "romview.h"
#include "scene.h"
#include "frame.h"
#include "assets.h"
#include "lz.h"
#include "ct_vm.h"
#include "field_vm.h"
#include "battle.h"
#include "motion.h"
#include "menu.h"
#include "audio.h"
#include "wipe.h"
#include "world.h"
#include "ct_owobj.h"
#include "tables/ow_gullmap.h"
#include "tables/ow_era_placard.h"
#include "field_host.h"
#include "host_world.h"
#include "world_pic.h"
#include "world_ram.h"
#include "menu_ram.h"
#include "battle_ram.h"
#include "state_word.h"
#include "game_frame.h"
#include "mapwords.h"   // a pack's words on the overworld, a mod

enum { OW_FILL_DEFAULT = 1 };                                         // (600 A.D.: world 1)

// The OAM the raster shows is the previous build (C2/0184 DMAs it at the next NMI): take it with that build's keys
// and uncut pieces at the same moment. The widescreen's gulls (a mod) fly on past the 256 columns as copies of their
// blocks, where C2/78A1 (the view plus 16 px) kills the object. overworld.md, "Host drawing notes".
enum { OW_GHOST_KEYS = 64, OW_GHOST_PIECES = 8, OW_GHOST_FLY = 64 };

typedef struct {
  int seen, ox, flies;                              // the frame it was last in the build, its place's X then, op 0x31
  uint8_t blk[64];                                  // its block as that build drew it (CtWorldOamBlock)
} OwGhost;
typedef struct {
  int on, key, age, own;                            // own: its key went to a newcomer, so it is drawn under a key of its own
  uint8_t blk[64];                                  // the copy that flies on
} OwGhostFly;
static OwGhost g_owGhost[OW_GHOST_KEYS];          // each key's live object, followed
static OwGhostFly g_owGhostFly[OW_GHOST_FLY];     // the lost ones drawn on by the strip
static int g_owGhostFrame;
static int g_owGhostLive;                         // (any entry in use: a headless latch need not clear the table)
static void owGhostReset(void) {
  if (g_owGhostLive) { memset(g_owGhost, 0, sizeof g_owGhost); memset(g_owGhostFly, 0, sizeof g_owGhostFly); }
  g_owGhostLive = 0;
}
static void owGhosts(World* w) {
  g_owGhostFrame++;
  const int W = hostWideW();
  if (!g_hostInteractive || W <= CAMW) { owGhostReset(); return; }
  const int X0 = (W - CAMW) / 2, f = g_owGhostFrame;
  g_owGhostLive = 1;
  const CtWorldShow show = w->haveShow ? w->camShow : CtWorldShowOf(w->wram, &w->cam), *cs = &show;   // (the camera the latched build drew with)
  // this build's objects: each one's block as drawn
  for (int i = 0; i < w->figShow.n; i++) {
    const CtFrameWorldFig* F = &w->figShow.e[i];
    if (!F->pieces || F->key >= OW_GHOST_KEYS) continue;
    OwGhost* g = &g_owGhost[F->key];
    if (g->seen == f) continue;
    g->seen = f; g->ox = F->x; g->flies = CtWorldOamBlock(F->key, g->blk);
  }
  // the ones the build lost: drawn on where the ROM let them go past the 256 columns flying
  static int gtr = -1; if (gtr < 0) gtr = getenv("CT_GHOSTTRACE") ? 1 : 0;   // (probe) each lost object and what became of it
  for (int k = 0; k < OW_GHOST_KEYS; k++) {
    OwGhost* g = &g_owGhost[k];
    if (g->seen != f - 1) continue;
    int fi = 0; while (fi < OW_GHOST_FLY && g_owGhostFly[fi].on) fi++;
    const uint8_t* B = g->blk;
    if (gtr) printf("ghost: f%d key %d lost at %d v %d.%04X,%d.%04X anim %02X:%04X -> %s\n", f, k, g->ox,
                    (int16_t)(B[0x1C] | B[0x1D] << 8), B[0x1A] | B[0x1B] << 8, (int16_t)(B[0x20] | B[0x21] << 8),
                    B[0x1E] | B[0x1F] << 8, B[0x0D], B[0x0B] | B[0x0C] << 8,
                    (g->ox >= 0 && g->ox < CAMW) ? "inside" : !g->flies ? "no 31" : fi == OW_GHOST_FLY ? "full" : "ghost");
    if (!(g->ox >= 0 && g->ox < CAMW) && g->flies && fi < OW_GHOST_FLY) {
      OwGhostFly* q = &g_owGhostFly[fi];
      q->on = 1; q->key = k; q->age = 0; q->own = 0; memcpy(q->blk, g->blk, sizeof q->blk);
    }
  }
  for (int k = 0; k < OW_GHOST_FLY; k++) {
    OwGhostFly* g = &g_owGhostFly[k];
    if (!g->on) continue;
    // (the frames between follow a sprite by its key: the dead object's while no one has it, else one past the
    //  world's keys, so the newcomer and the copy are never taken for one object)
    if (!g->own && g_owGhost[g->key].seen == f) g->own = 1;
    CtWorldPiece pc[OW_GHOST_PIECES]; CtFrameWorldFig fig;
    int n = CtWorldGhostStep(g->blk, cs->bg2h, cs->bg2v, pc, OW_GHOST_PIECES, &fig);
    const int ox = fig.x, oy = fig.y;
    if (ox < -X0 - 48 || ox > CAMW + X0 + 48 || oy < -48 || oy > CAMH + 80 || ++g->age > 600) { g->on = 0; continue; }
    if (!n || w->figShow.n >= CT_WORLD_FIG_MAX) continue;
    fig.key = g->own ? 256 + k : g->key;
    for (int i = 0; i < n && w->wideShowN < CT_OW_WIDE_MAX; i++, fig.pieces++) {
      pc[i].fig = (uint8_t)w->figShow.n; w->wideShow[w->wideShowN++] = pc[i];
    }
    w->figShow.e[w->figShow.n++] = fig;
  }
}
void owLatchShow(World* w) {
  memcpy(w->oamShow, w->wram + WR_OAM_SHADOW, sizeof w->oamShow);
  const CtFrameWorldFigs* fg = CtWorldOamFigs();
  memcpy(w->figShow.e, fg->e, (size_t)fg->n * sizeof fg->e[0]); w->figShow.n = w->figShow.list = fg->n;
  const CtWorldPiece* p; int n = CtWorldOamWide(&p);
  memcpy(w->wideShow, p, (size_t)n * sizeof *p); w->wideShowN = n;
  owGhosts(w);
}                             //   worldEnterAt, the moment the world state goes live

// The ferry is world 0's own bootstrap (disasm/notes/ow_ferry.md): both ticket offices pay with `E0 F0 03 3F 28` after
// setting $7F:01F0 bit 2 (Truce) or bit 3 (Porre). C2/26D6 copies $7F:01F0 into $1BA7, and the $7F:0400 bootstrap then
// spawns the boat and camera scripts instead of the interactive set; the ride ends in the script's op $05 into the
// far office.

// Painted cells (the scene adjustments, a mod): tools/map_editor.py paints blocks into the cells past a world map's own
// patch and saves ct_mapedits.dat: "CTME", u32 version, u32 count, [version 2: u8 fill[8], the era each world's sides
// are filled from, 0xFF = the default], then per edit u8 world, u8 layer (0 BG1, 1 BG2), u8 x, u8 y (the 96 x 64 grid),
// u8 block, u8 0. Read from CT_MAPEDITS, else the working folder, else the executable's, and re-read every 60 frames.
// The sides are the fill era's grids (600 A.D. by default) with the painted cells over them, drawn with the patch
// world's own blocks and tiles.
static FILE* mapEditsOpen(void) {
  const char* e = getenv("CT_MAPEDITS");
  if (e && *e) return fopen(e, "rb");
  FILE* f = fopen("ct_mapedits.dat", "rb");
  if (!f) { char* base = SDL_GetBasePath(); char path[1024];
            snprintf(path, sizeof path, "%sct_mapedits.dat", base ? base : ""); SDL_free(base); f = fopen(path, "rb"); }
  return f;
}

void owExtGrids(const World* w, const uint8_t* out[2]) {
  static uint8_t grid[2][6144], file[1 << 20];
  static long fileLen = -1;
  static int lastWorld = -1, tick;
  static const World* lastW;
  int changed = w->world != lastWorld || w != lastW;
  if (changed || ++tick >= 60) {
    tick = 0;
    static uint8_t now[1 << 20];
    long n = 0;
    FILE* f = mapEditsOpen();
    if (f) { n = (long)fread(now, 1, sizeof now, f); fclose(f); }
    if (n != fileLen || memcmp(now, file, (size_t)(n > 0 ? n : 0))) { memcpy(file, now, (size_t)(n > 0 ? n : 0)); fileLen = n; changed = 1; }
  }
  if (changed) {
    lastWorld = w->world; lastW = w;
    const int ok = fileLen >= 12 && !memcmp(file, "CTME", 4);
    const uint32_t ver = ok ? (uint32_t)(file[4] | file[5] << 8 | file[6] << 16 | (uint32_t)file[7] << 24) : 0;
    const long at = ver >= 2 ? 20 : 12;                               // (the edits' start: after the fill table in v2)
    int src = ok && ver >= 2 && fileLen >= 20 && w->world < 8 ? file[12 + w->world] : 0xFF;
    if (src >= 8 || !w->extSrc[src][0]) src = OW_FILL_DEFAULT;
    if (!w->extSrc[src][0]) src = 0;
    if (w->extSrc[src][0]) { memcpy(grid[0], w->extSrc[src][0], 6144); memcpy(grid[1], w->extSrc[src][1], 6144); }
    else { memset(grid, 0, sizeof grid); }
    if (ok && fileLen >= at) {
      uint32_t cnt = (uint32_t)(file[8] | file[9] << 8 | file[10] << 16 | (uint32_t)file[11] << 24);
      for (uint32_t i = 0; i < cnt && at + 6L * (long)(i + 1) <= fileLen; i++) {
        const uint8_t* q = file + at + 6 * i;
        if (q[0] == w->world && q[1] < 2 && q[2] < 96 && q[3] < 64) grid[q[1]][q[3] * 96 + q[2]] = q[4];
      }
    }
  }
  out[0] = grid[0]; out[1] = grid[1];
}
void owWorldEntered(World* w) { owGhostReset(); owLatchShow(w); }

int g_owNoMarker = 0;     // 1 = the overworld runs as a cutscene (the intro pan): no lead object, $027C = 0

// The camera the picture is drawn with: the NMI's latch once there is one (see the World struct).
static inline CtWorldShow owPicCam(const World* w) { return w->haveShow ? w->camShow : CtWorldShowOf(w->wram, &w->cam); }
// OBSEL ($2101) as each screen writes it: $60 on every world (16 / 32 pixel sprites from VRAM word 0, C2/6AB8), $03 inside
// the time gauge (8 / 16 from word $6000, C2/6A41), $63 on the world map.
#define OW_OBSEL 0x60
#define OW_OBSEL_GAUGE 0x03
#define OW_OBSEL_MAP 0x63
// The frame's sprite part (frame.h) for the world: the OAM the raster shows (w->oamShow) decoded with OBSEL `obsel` (the
// sizes and the two name tables' VRAM words), and the 512 OBJ tiles those name tables hold, as colour indexes.
enum { OAM_HIGH_TABLE = 0x200 };   // after the 128 sprites' four bytes, two bits a sprite: its x's ninth bit and its size
static void owObjsDecode(CtFrameObjs* fo, const World* w, uint8_t obsel, const CtFramePalette* fp) {
  static const int kSizes[8][2] = { { 8, 16 }, { 8, 32 }, { 8, 64 }, { 16, 32 }, { 16, 64 }, { 32, 64 }, { 16, 32 }, { 16, 32 } };
  const int* sizes = kSizes[(obsel >> 5) & 7];                 // ppu.c spriteSizes
  const uint8_t* o = w->oamShow;
  fo->nfig = 0;
  for (int r = 0; r < 8; r++) memcpy(fo->pal[r], fp->rgb[0x80 + r * 16], 16 * 3);   // (the OBJ rows, CGRAM $80-$FF)
  for (int i = 0; i < 128; i++) {
    CtFrameObj* q = &fo->e[i];
    int hi = (o[OAM_HIGH_TABLE + (i >> 2)] >> ((i & 3) * 2)) & 3, x = o[i * 4] | ((hi & 1) << 8);
    uint16_t word = (uint16_t)(o[i * 4 + 2] | (o[i * 4 + 3] << 8));
    q->x = (int16_t)(x > 255 ? x - 512 : x); q->y = o[i * 4 + 1]; q->size = (uint8_t)sizes[(hi >> 1) & 1];
    q->tile = (uint16_t)(word & 0x1FF); q->hflip = (word & 0x4000) != 0; q->vflip = (word & 0x8000) != 0;
    q->pal = (uint8_t)((word & 0x0E00) >> 9); q->prio = (uint8_t)((word & 0x3000) >> 12);
    q->owner = -1; q->ownerX = q->ownerY = 0; q->gated = 0;
    q->sheet = -1; q->frame = q->unit = 0;
  }
  for (int t = 0; t < 512; t++) {
    unsigned objAdr = ((unsigned)(obsel & 7) << 13) + ((t & 0x100) ? (((unsigned)((obsel >> 3) & 3) + 1) << 12) : 0u);
    for (int r = 0; r < 8; r++) {
      unsigned w1 = (objAdr + (unsigned)(t & 0xFF) * 16u + (unsigned)r) & 0x7FFF;
      unsigned w2 = (objAdr + (unsigned)(t & 0xFF) * 16u + 8u + (unsigned)r) & 0x7FFF;
      uint16_t plane1 = (uint16_t)(w->vram[w1 * 2] | (w->vram[w1 * 2 + 1] << 8));
      uint16_t plane2 = (uint16_t)(w->vram[w2 * 2] | (w->vram[w2 * 2 + 1] << 8));
      for (int px = 0; px < 8; px++) {
        int shift = 7 - px;
        fo->tilePx[t][r * 8 + px] = (uint8_t)(((plane1 >> shift) & 1) | (((plane1 >> (8 + shift)) & 1) << 1) |
                                              (((plane2 >> shift) & 1) << 2) | (((plane2 >> (8 + shift)) & 1) << 3));
      }
    }
  }
}
// The era placard among the figures: the scripts' object that shows one of the poses $75-$7B (C3:E000; ow_era_placard.md).
static int owPlacardFig(const CtFrameWorldFigs* fg) {
  for (int i = 0; i < fg->n; i++)
    if (fg->e[i].cls == OWOBJ_CLASS_VM && fg->e[i].descBank == 0xC3 && CtWorldAnimIdForDesc(fg->e[i].desc, 0x75, 0x7B) >= 0) return i;
  return -1;
}
// What falls at a random one of the 256 columns (1999's rain of fire, its blasts with it) falls in the widescreen's sides
// as thickly: the same figure again 256 columns to each side, where it stands wholly out of the SNES's columns. No draw of
// the random numbers and no object of the game: more pieces of the picture. They move as the figure they repeat.
static void owRandomPlacesInSides(CtFrameWorldObjs* fo, const CtFrameWorldFigs* fg) {
  enum { REACH = 24 };                                         // (the largest blast's half)
  for (int k = 0, n = fo->pieceN; k < n; k++) {
    const CtFrameWorldFig* f = &fg->e[fo->piece[k].fig];
    if (!f->randomPlace) continue;
    for (int dx = -CAMW; dx <= CAMW; dx += 2 * CAMW) {
      if (f->x + dx > -REACH && f->x + dx < CAMW + REACH) continue;
      if (fo->pieceN >= CT_FRAME_FREE_MAX) return;
      CtFrameObjFree* q = &fo->piece[fo->pieceN++];
      *q = fo->piece[k]; q->x = (int16_t)(q->x + dx);
    }
  }
}
// The world's sprite part and its figures, once a frame: after the pass, before the first compose. In a picture of W x H
// past the SNES's (a mod) the era placard keeps its place against the picture's left and bottom edges.
static void owFrameObjsFill(CtFrameWorldObjs* fo, CtFrameWorldFigs* fg, const World* w, const CtFramePalette* fp, int W, int H) {
  _Static_assert(CT_FRAME_FREE_MAX >= CT_OW_WIDE_MAX, "the part holds every piece of the build");
  owObjsDecode(&fo->o, w, OW_OBSEL, fp);
  fg->n = w->figShow.n; fg->list = w->figShow.list; memcpy(fg->e, w->figShow.e, (size_t)fg->n * sizeof fg->e[0]);
  memset(fo->fig, CT_FRAME_NO_FIG, sizeof fo->fig);
  for (int i = 0; i < fg->n; i++) for (int k = 0; k < fg->e[i].count; k++) fo->fig[(fg->e[i].first + k) & 0x7F] = (uint8_t)i;
  fo->placard = W > CAMW || H > CAMH ? owPlacardFig(fg) : -1;
  fo->placardDx = -(W - CAMW) / 2;
  fo->placardDy = H - CAMH - (H - CAMH) / 2;   // (the bottom band's lines)
  fo->pieceN = w->wideShowN;
  for (int k = 0; k < fo->pieceN; k++) {
    const CtWorldPiece* P = &w->wideShow[k]; CtFrameObjFree* q = &fo->piece[k];
    const int plc = P->fig == fo->placard;
    q->x = (int16_t)(P->x + (plc ? fo->placardDx : 0)); q->y = (int16_t)(P->y + (plc ? fo->placardDy : 0));
    q->tile = (uint16_t)(P->word & 0x1FF); q->size = (P->size & 1) ? 32 : 16;
    q->hflip = (P->word & 0x4000) != 0; q->vflip = (P->word & 0x8000) != 0;
    q->pal = (uint8_t)((P->word & 0x0E00) >> 9); q->prio = (uint8_t)((P->word & 0x3000) >> 12);
    q->fig = P->fig;
  }
  if (W > CAMW) owRandomPlacesInSides(fo, fg);
}

// ---- the overworld's WINDOW 1 (op 4E -> $C6:E241, field_window_wipe.md sec. 6) ----
// HDMA channel 2 (DMAP $40 over $2127 = WH1, HDMAEN shadow $004A bit 2) walks $7E:8A42: `F0 <p1> F0 <p2> 00`; the left
// edge is WH0 = the shadow $003B (C2/025F). Returns the window's [l, r] on `line` (1..224) and 1, or 0.
static int owHdmaWordAt(const uint8_t* wram, uint8_t en, uint8_t bbad, int line, uint16_t* out);
int owWin1Line(const uint8_t* wram, int en, int wh0, int wh1, int line, int* l, int* r) {
  if (!wram) return 0;
  // (A channel feeding WH0 / WH1 as a pair -- $C6:E448's channel 1, DMAP 41 over $2126: both edges from its entry line - 1.)
  { uint16_t v; if ((en & 0x02) && owHdmaWordAt(wram, (uint8_t)(en & 0x02), 0x26, line - 1 < 0 ? 0 : line - 1, &v)) { *l = v & 0xFF; *r = v >> 8; return 1; } }
  uint8_t dm, bb; uint16_t tb;                                     // (channel 2 may be another effect's: C2/7C97's BG2VOFS)
  if (!(en & 0x04) || (CtWorldHdmaGet(2, &dm, &bb, &tb) && bb != 0x27)) { *l = wh0; *r = wh1; return 1; }   // off: the pushed edges
  int i = line - 1; if (i < 0) i = 0; if (i > 223) i = 223;
  unsigned p = (i < 112) ? ctWord(wram, WR_HDMA_TABLE2 + 1) + (unsigned)i
                         : ctWord(wram, WR_HDMA_TABLE2 + 4) + (unsigned)(i - 112);
  *l = wh0; *r = wram[p & 0xFFFF];
  return 1;
}

// An indirect HDMA channel's value on a line (C2/7C56 / 7C97's wave on BG2): the channel of `en` whose B-bus target is
// `bbad`, its table walked from the frame's top (`n ptr` records; 81..FF = n - 80 lines, one unit a line). Screen row
// y is table line y + OW_HDMA_LINE (world_pic.c). overworld.md, "Host drawing notes".
static int owHdmaWordAt(const uint8_t* wram, uint8_t en, uint8_t bbad, int line, uint16_t* out) {
  for (int ch = 0; ch < 8; ch++) {
    uint8_t dm, bb; uint16_t t;
    if (!(en & (1 << ch)) || !CtWorldHdmaGet(ch, &dm, &bb, &t) || bb != bbad || !(dm & 0x40)) continue;
    int unit = ((dm & 7) == 2 || (dm & 7) == 1) ? 2 : 1, l = 0, have = 0;
    uint16_t val = 0;
    for (int guard = 0; guard < 64; guard++) {
      uint8_t n = wram[t & 0xFFFF];
      if (!n) break;
      unsigned ptr = (unsigned)(wram[(t + 1) & 0xFFFF] | (wram[(t + 2) & 0xFFFF] << 8));
      t = (uint16_t)(t + 3);
      int rep = n > 0x80, cnt = n == 0x80 ? 128 : (n & 0x7F);
      unsigned at = ptr + (unsigned)(rep ? (line - l < cnt ? line - l : cnt - 1) * unit : 0);
      val = (uint16_t)(wram[at & 0xFFFF] | (unit == 2 ? wram[(at + 1) & 0xFFFF] << 8 : 0)); have = 1;
      if (line < l + cnt) break;
      l += cnt;
    }
    if (have) { *out = val; return 1; }
  }
  return 0;
}

// The direct page as the last pass left it (C2/01D5 runs before C2/051D's pass): the shadows the NMI pushes.
uint8_t g_owZpShow[0x100]; int g_owZpHave = 0;
static inline const uint8_t* owZp(const uint8_t* wr) { return g_owZpHave ? g_owZpShow : wr; }

// The frame's line records (frame.h CtFrameLines), what every reader of the overworld's picture reads: the registers
// as the NMI pushed them (owZp's direct page, CtWorldNmiLatch's HDMAEN / WH0 / WH1) and each table line's HDMA words,
// window 1's edges and BG3's H, decoded from the WRAM as the world's pass left it. Filled once a frame, after the pass
// and before the first compose (owFrameFill).
static void owFrameLinesFill(CtFrameLines* fl, const World* w) {
  memset(fl, 0, sizeof *fl);
  CtWorldNmiLatch(&fl->hdmaen, &fl->wh0, &fl->wh1);
  const uint8_t* wr = w->wram, *zp = owZp(wr);
  fl->on = wr != NULL;
  if (zp) {
    fl->tm = zp[WR_TM_SHADOW]; fl->ts = zp[WR_TS_SHADOW]; fl->tmw = zp[WR_TMW_SHADOW];
    fl->w12sel = zp[WR_W12SEL_SHADOW]; fl->w34sel = zp[WR_W34SEL_SHADOW]; fl->wobjsel = zp[WR_WOBJSEL_SHADOW]; fl->wobjlog = zp[0x40];
    fl->cgwsel = zp[WR_CGWSEL_SHADOW]; fl->cgadsub = zp[WR_CGADSUB_SHADOW];
    fl->fixR = zp[WR_COLDATA_RED_SHADOW] & 0x1F; fl->fixG = zp[WR_COLDATA_GREEN_SHADOW] & 0x1F; fl->fixB = zp[WR_COLDATA_BLUE_SHADOW] & 0x1F;
    fl->bgmode = zp[0x1E]; fl->mosaic = zp[0x1F]; fl->wh2 = zp[WR_WH2_SHADOW]; fl->wh3 = zp[0x3E];
#define OWLN_W(a) (uint16_t)(zp[(a)] | (zp[(a) + 1] << 8))
    fl->m7hofs = OWLN_W(0x20); fl->m7vofs = OWLN_W(0x26);
    fl->m7a = OWLN_W(WR_M7A_SHADOW); fl->m7b = OWLN_W(0x2E); fl->m7c = OWLN_W(0x30); fl->m7d = OWLN_W(WR_M7D_SHADOW);
    fl->m7x = OWLN_W(0x34); fl->m7y = OWLN_W(0x36);
#undef OWLN_W
  }
  const CtWorldShow show = owPicCam(w), *cs = &show;
  for (int y = 0; y < 240; y++) fl->bg3h[y] = (uint16_t)owBg3HLine(cs, &w->cam, y);
  if (!wr) return;
  static const uint8_t bbad[CT_OWLN_N] = { 0x0D, 0x0E, 0x0F, 0x10, 0x32, 0x28, 0x26, 0x1B, 0x1C, 0x1D, 0x1E };
  for (int line = 0; line < CAMH; line++) {
    for (int k = 0; k < CT_OWLN_N; k++) {
      uint16_t v; const uint8_t en = k == CT_OWLN_WIN2 ? (uint8_t)(fl->hdmaen & 0x04) : fl->hdmaen;
      if (owHdmaWordAt(wr, en, bbad[k], line, &v)) { fl->word[k][line] = v; fl->have[line] |= (uint16_t)(1u << k); }
    }
    int l = 0, r = 0; owWin1Line(wr, fl->hdmaen, fl->wh0, fl->wh1, line + 1, &l, &r);
    fl->win1L[line] = (int16_t)l; fl->win1R[line] = (int16_t)r;
  }
  { static int tr = -1; if (tr < 0) tr = getenv("CT_OWWINTRACE") ? 1 : 0;   // CT_OWWINTRACE=1: window 1's inputs, every frame
    if (tr) { const uint8_t* wram = wr;                                // (a probe: the live WRAM's bytes beside the part's)
      const int l1 = fl->win1L[0], r1 = fl->win1R[0], on = wr != NULL;
      printf("owwin: en=%02X wh0=%d wh1=%d $38=%02X $39=%02X $3A=%02X $43=%02X $4A=%02X line1=%d..%d $8A43=%02X%02X\n", fl->hdmaen, fl->wh0, fl->wh1,
             wram ? wram[0x38] : 0, wram ? wram[0x39] : 0, wram ? wram[0x3A] : 0, wram ? wram[0x43] : 0, wram ? wram[0x4A] : 0, on ? l1 : -1, on ? r1 : -1,
             wram ? wram[WR_HDMA_TABLE2 + 2] : 0, wram ? wram[WR_HDMA_TABLE2 + 1] : 0); } }
}
// The frame's map part (frame.h CtFrameWorldMap), once a frame after the pass and before the first compose: the scroll the
// NMI latched, the tilemaps the streamer keeps, and the tiles' pixels -- BG1 / BG2 4bpp from VRAM byte $4000, BG3 2bpp from
// byte $E000 (its address wraps at 64 KB) with its 64x32 tilemap at byte $F000, two 32-wide screens.
static void owFrameMapFill(CtFrameWorldMap* mp, const World* w, int wide) {
  const CtWorldShow show = owPicCam(w), *cs = &show;
  mp->bg1h = cs->bg1h; mp->bg1v = cs->bg1v; mp->bg2h = cs->bg2h; mp->bg2v = cs->bg2v; mp->bg3h = cs->bg3h; mp->bg3v = cs->bg3v;
  mp->haveBg3 = w->haveBg3; mp->wide = wide;
  for (int bg = 0; bg < 2; bg++)
    for (int r = 0; r < 32; r++) for (int c = 0; c < 64; c++) mp->cell[bg][r * 64 + c] = CtWorldStreamChip(&w->stm, bg, c * 8, r * 8);
  for (int t = 0; t < 1024; t++)
    for (int r = 0; r < 8; r++) {
      const uint8_t* q = w->vram + 0x4000 + t * 32 + r * 2; uint8_t* d = mp->px[t] + r * 8;
      for (int x = 0; x < 8; x++) { const int k = 7 - x; d[x] = (uint8_t)(((q[0] >> k) & 1) | (((q[1] >> k) & 1) << 1) | (((q[16] >> k) & 1) << 2) | (((q[17] >> k) & 1) << 3)); }
    }
  if (!w->haveBg3) return;
  for (int r = 0; r < 32; r++)
    for (int c = 0; c < 64; c++) {
      const uint8_t* q = w->vram + 0xF000 + ((c & 0x1F) + ((c & 0x20) << 5) + r * 0x20) * 2;
      mp->cell3[r * 64 + c] = (uint16_t)(q[0] | (q[1] << 8));
    }
  for (int t = 0; t < 1024; t++)
    for (int r = 0; r < 8; r++) {
      const uint8_t* q = w->vram + ((0xE000 + t * 16 + r * 2) & 0xFFFF); uint8_t* d = mp->px3[t] + r * 8;
      for (int x = 0; x < 8; x++) { const int k = 7 - x; d[x] = (uint8_t)(((q[0] >> k) & 1) | (((q[1] >> k) & 1) << 1)); }
    }
}
// The mode-7 screens' part (the time gauge, the world map): the plane's 128x128 cells and 256 tiles (VRAM words, the cell
// in the low byte and the pixel in the high one), and the screen's own sprites under its OBSEL.
static void owFrameM7Fill(CtFrameWorldM7* m7, const World* w, int gauge, const CtFramePalette* fp) {
  for (int i = 0; i < 128 * 128; i++) { m7->cell[i] = w->vram[i * 2]; m7->px[i >> 6][i & 63] = w->vram[i * 2 + 1]; }
  owObjsDecode(&m7->objs.o, w, gauge ? OW_OBSEL_GAUGE : OW_OBSEL_MAP, fp);
  m7->objs.placard = -1;
}
// The whole world as the frame's map (frame.h CtFrameWorldLand), under the camera the picture is drawn at.
static void owFrameLandFill(CtFrameWorldLand* ld, const World* w, const uint8_t* const ext[2]) {
  _Static_assert(CT_LAND_COLS == CT_WORLD_COLS && CT_LAND_ROWS == CT_WORLD_ROWS, "the frame's land is the world's grid");
  if (!w->wram) return;
  const CtWorldShow show = owPicCam(w), *cs = &show;
  CtWorldLandBlocks(w->wram, ext, ld->block, ld->def);
  ld->camX[0] = cs->bg1h; ld->camX[1] = cs->bg2h; ld->camY[0] = cs->bg1v; ld->camY[1] = cs->bg2v;
}
// The streamed cells the 224 lines show against the whole world's: how many are not the same.
long owLandCompare(const CtFrameWorld* fr) {
  const CtFrameWorldLand* ld = &fr->land;
  long bad = 0;
  for (int bg = 0; bg < 2; bg++)
    for (int r = (ld->camY[bg] + 1) >> 3; r <= (ld->camY[bg] + CAMH) >> 3; r++)
      for (int c = ld->camX[bg] >> 3; c <= (ld->camX[bg] + CAMW - 1) >> 3; c++)
        bad += fr->map.cell[bg][(r & 31) * 64 + (c & 63)] != CtLandCell(ld, bg, r % CT_LAND_ROWS, c % CT_LAND_COLS);
  return bad;
}
// The overworld's frame (frame.h CtFrameWorld): once a frame, after the world's pass and before the first compose.
void owFrameFill(CtFrameWorld* fr, const World* w, const CtFrameWindows* win, const OwFrameAsk* ask) {
  fr->pal = &g_frame.worldPalette; fr->win = win; fr->level = ask->level;
  owFrameLinesFill(&fr->lines, w);
  const int mode7 = (fr->lines.bgmode & 7) == 7;
  fr->kind = ask->scripted && fr->lines.on && mode7 ? CT_WORLD_MAP : ask->kind;   // ($1E = 07 by a script: world 0's defeat scene)
  fr->W = ask->W; fr->H = mode7 ? CAMH : ask->H;       // (no lines past the 224 under a mode-7 picture)
  owFrameMapFill(&fr->map, w, fr->W > CAMW);
  owFrameObjsFill(&fr->objs, &fr->figs, w, fr->pal, fr->W, fr->H);
  const uint8_t* ext[2] = { NULL, NULL };
  if (ask->ext && fr->W > CAMW) owExtGrids(w, ext);    // (past 1999's patch: another era's map, a mod)
  const int land = fr->W > CAMW || fr->H > CAMH || ask->land;   // (the game without the mods draws none of it)
  if (land) owFrameLandFill(&fr->land, w, ext);
  const int X0 = (fr->W - CAMW) / 2, top = (fr->H - CAMH) / 2;
  const CtFrameWorldLand* ld = land ? &fr->land : NULL;
  fr->view[CT_WORLD_VIEW_SNES]   = (CtFrameWorldView){ .W = CAMW };
  fr->view[CT_WORLD_VIEW_WIDE]   = (CtFrameWorldView){ .land = ld, .W = fr->W, .X0 = X0 };
  fr->view[CT_WORLD_VIEW_TOP]    = (CtFrameWorldView){ .land = ld, .W = fr->W, .X0 = X0, .y0 = -top, .band = 1 };
  fr->view[CT_WORLD_VIEW_BOTTOM] = (CtFrameWorldView){ .land = ld, .W = fr->W, .X0 = X0, .y0 = fr->H - CAMH - top, .band = 1 };
  if (fr->kind == CT_WORLD_GAUGE || fr->kind == CT_WORLD_MAP) owFrameM7Fill(&fr->m7, w, fr->kind == CT_WORLD_GAUGE, fr->pal);
  CtMapWords(fr, w->wram, w->vram);
}

// The lead's pose on this frame's picture, once a frame before the first compose: the lead block's own descriptor (C2/3404's
// scripts through C2/1CDA, ticked by C2/0E1D), one 16x16 OBJ piece at (posX - HOFS + dX, posY - VOFS + dY), C2/0D08's
// decoder; the raster shows the previous frame's (C2/0184 runs before C2/051D). It feeds the selftest's pose flips and
// CT_OWDBG; the picture takes the sprite from the OAM.
// overworld.md, "Host drawing notes".
void owLeadPoseFrame(World* w) {
  // No player object, no player: on the cartridge the lead is an object (class $3404) that the bootstrap spawns only on
  // its interactive branch, so a cutscene entry (the attract's world-5 leg) has none. CtWorldLeadBlock falls back to
  // $0D70 when nothing is tagged, which suits the mover's seed but not this test. Gated on owBootstrapObjects(): only
  // the bootstrap spawns the $3404 (9.14).
  int lb = w->wram ? CtWorldLeadBlock(w->wram) : -1;
  if (w->wram && owBootstrapObjects() && !CtWorldHasLead(w->wram)) lb = -1;
  int pnow = (lb >= 0) ? CtWorldAnimDesc(w->wram + lb) : -1;
  int pdesc = w->owComposeN >= 1 ? w->owDescPrev : pnow;
  w->owDescPrev = pnow; w->owComposeN++;
  if (pdesc != w->owLastDesc) {
    if (w->owComposeN > 1 && w->owFlipN < 8) { w->owFlipF[w->owFlipN] = w->owComposeN; w->owFlipD[w->owFlipN] = pdesc; w->owFlipN++; }
    w->owLastDesc = pdesc;
  }
  int dx, dy, lname = 0, flip;
  if (pdesc < 0 || CtWorldAnimDescPiece(pdesc, 0, &dx, &dy, &lname, &flip) < 1) return;
  if (dbg.owDbg && w->owFlipN && w->owFlipF[w->owFlipN - 1] == w->owComposeN)
    fprintf(stderr, "owpose f%d lead=%04X desc=%04X (block now %04X) tile=%03X flip=%d d=(%d,%d)\n",
            w->owComposeN, lb, pdesc & 0xFFFF, pnow & 0xFFFF, lname, flip, dx, dy);
}

int g_owExitPosted = 0;  // the world's exit posts ($82, $83) ran this iteration: the load follows on the next

// The world's main loop, state 2 (C2/24D5: every exit): its two posts before the JML. They start after the NMI's pad
// latch (C2/84F9 exits 20 cycles past the pad wait); from C2/246D's `STA $4200` = 00 the cycles are real: C2/2470 ->
// C2/24F0's JSL is 2,178 master, and the $83's JSL (C2/2501) enters C7:0004 156 past the $82's RTL.
#define OW_EXIT_POST_AT (CtAudioRulePadWait() + 20 + 2178)
#define OW_EXIT_POST_GAP 156L
// ...so the load that follows is an NMI-off stretch that began at C2/246D, not at C0/0B5D: C2/2470 -> the $82's JSL, the
// two JSLs' own time, the gap between them and the $83's RTL -> C0/0B5D (OW_EXIT_SPC_LEAD less C0/0B5D -> C0/1B73's JSL,
// 716 + 3060) are the load's wall time too (leg 64, 1F1 -> 08A: C0/0B5D is reached 8,956 master past C2/2470).
long g_owExitWall = 0;
void owExitSoundPosts(uint8_t* m) {
  static const uint8_t cmd[2] = { 0x82, 0x83 };
  if (g_ruleAudio && g_fieldAudio) CtAudioSetRulePost(g_fieldAudio, OW_EXIT_POST_AT, CtAudioRulePadWait());
  g_owExitWall = 2178L + OW_EXIT_POST_GAP + (OW_EXIT_SPC_LEAD - 716L - 3060L);
  for (int k = 0; k < 2; k++) {
    m[BR_SOUND_CMD] = cmd[k]; m[BR_SOUND_CMD + 1] = 0x00; m[BR_SOUND_CMD + 2] = 0xFF; fieldSoundFlush(m);   // C2/24E3 / 24F4
    if (g_fieldAudio) g_owExitWall += (long)CtAudioLastPostCode(g_fieldAudio);
    if (!k && g_ruleAudio && g_fieldAudio) CtAudioAdvance(g_fieldAudio, OW_EXIT_POST_GAP);   // C2/24F4-2501, the JSL
  }
  if (g_ruleAudio && g_fieldAudio) CtAudioSetRulePost(g_fieldAudio, CtAudioRulePadWait(), CtAudioRulePadWait());
  g_owExitPosted = 1;
}

// The overworld pass's inline JSL (world.c obNative, C2/2F0F's C2/2F49): posted from inside the world's NMI, so under the
// rule it starts where the NMI began (the vblank: the pass's CPU work before it is free) and the NMIs it meets wait for
// nothing (C2/0178 `JMP C2/033D`: INC $4B / RTI). Returns the NMIs crossed -- the frames the world stands still.
int owSoundJsl(uint8_t* mem7E) {
  CtAudio* a = g_fieldAudio; int fr = 0;
  if (!a || !mem7E) return 0;
  { static int mt = -1; if (mt < 0) { const char* e = getenv("CT_MAILTRACE"); mt = (e && *e) ? 1 : 0; }
    if (mt) fprintf(stderr, "mailtrace   ENTRY staged $1E00=%02X %02X %02X %02X (song %02X) -- C2/2F0F in the world's pass\n",
                    mem7E[BR_SOUND_CMD], mem7E[BR_SOUND_CMD + 1], mem7E[BR_SOUND_CMD + 2], mem7E[BR_SOUND_CMD + 3], mem7E[BR_SOUND_CMD + 1]); }
  // ...and the background those NMIs leave the JSL is the world's: the HDMA is $420C = $4A (C2/0326, full NMI only), none
  // when $4A = 0, plus the DRAM refresh (40 cycles a line); the NMIs met run C2/015E-0344 at no beam cost (measured on
  // route leg 15). Not derived: $4A != 0 for this clock; the field's mean HDMA stays for it.
  if (g_ruleAudio) { CtAudioSetRulePost(a, 0, 0); if (!mem7E[0x4A]) CtAudioSetRuleHdma(a, mem7E, 1, 0, 0, -1); }
  CtAudioSetPostLine(a, 225);
  CtAudioService(a, mem7E);
  CtAudioLastPostRaster(a, &fr, NULL, NULL);
  { static int mt = -1; if (mt < 0) { const char* e = getenv("CT_MAILTRACE"); mt = (e && *e) ? 1 : 0; }
    if (mt) fprintf(stderr, "mailtrace   ENTRY posted -> $1E00=%02X (00 = the driver consumed it)\n", mem7E[BR_SOUND_CMD]); }
  if (g_ruleAudio) { CtAudioSetRulePost(a, CtAudioRulePadWait(), CtAudioRulePadWait()); CtAudioSetRuleHdma(a, NULL, 0, 0, 0, -1); }
  CtAudioSetPostLine(a, 12);                         // the default (audio.h)
  if (getenv("CT_SNDTRACE")) fprintf(stderr, "[snd] world pass JSL: %d NMI(s) crossed\n", fr);
  return hostSoundInstant() ? 0 : fr;                // (instant uploads: the world never stands still for it)
}

// Test hook CT_OWDIRTY=1: scribble the span a battle leaves behind just before an overworld entry runs its loader, so
// "a re-entry reloads the world" is testable without a real fight. The span is what stageAll writes (PC blocks 0x5E2D +
// seat*0x80, enemy blocks 0x5FAD + slot*0x80) into the scene's $7E, the image worldInit unpacks the tilemap into at
// $5800..6FFF. Inert unset.
void owDirtyHook(void) {
  const char* dz = getenv("CT_OWDIRTY");
  if (!dz || *dz == '0') return;
  uint8_t* s7 = CtWramSys(fieldWram());
  if (s7) memset(s7 + BR_COMBATANT_BLOCK, 0xA5, 11 * 0x80);   // (three members and eight enemies)
}

