// host_world.c - the overworld in the Belthasar program: the world loader (C2/2C1D and its OBJ half), the placement on
// entry, the compositor (mode 7 map, BG3, the OBJ layer, window 1, the gauge and the world map) and the load costs.
// The overworld engine itself (camera, mover, streaming, the ambient-object VM) is world.c.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include "SDL.h"
#include "rom_verify.h"
#include "romview.h"
#include "scene.h"
#include "assets.h"
#include "lz.h"
#include "ct_vm.h"
#include "field_vm.h"
#include "battle.h"
#include "settings.h"
#include "present.h"
#include "motion.h"
#include "fieldnative.h"
#include "widext.h"
#include "menu.h"
#include "audio.h"
#include "wipe.h"
#include "world.h"
#include "ct_owobj.h"
#include "datapack.h"
#include "tables/ow_gullmap.h"
#include "tables/ow_era_placard.h"
#include "field_host.h"
#include "host_world.h"

enum { OW_FILL_DEFAULT = 1 };                                         // (600 A.D.: world 1)

// The OAM the raster shows is the previous build (C2/0184 DMAs it at the next NMI): take it with that build's keys
// and uncut pieces at the same moment.
// Widescreen gulls (a mod): a world object that checks its own visibility (C2/78A1: the view plus 16 px) is killed
// by its script as it leaves the 256 columns, so the new-game pan's gulls vanish at the extra strip. The widescreen
// draws such an object on, in the picture only: a copy of its block takes the same op 0x31 steps (CtWorldGhostStep:
// its 16.16 velocity and its anim sub-VM) until it leaves the wide picture. Only an object standing on op 0x31 is
// drawn on, and nothing but the copy is run or written. A lost object flies on in its own list (g_owGhostFly),
// because the ROM gives its block to the next gull it spawns.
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
  const CtWorldCam* cs = w->haveShow ? &w->camShow : &w->cam;   // (the camera the latched build drew with)
  // this build's objects: each one's block as drawn
  for (int i = 0; i < w->wideShowN; i++) {
    const CtWorldPiece* P = &w->wideShow[i];
    if (P->key < 0 || P->key >= OW_GHOST_KEYS) continue;
    OwGhost* g = &g_owGhost[P->key];
    if (g->seen == f) continue;
    g->seen = f; g->ox = P->ox; g->flies = CtWorldOamBlock(P->key, g->blk);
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
    CtWorldPiece pc[OW_GHOST_PIECES]; int ox, oy;
    int n = CtWorldGhostStep(g->blk, g->own ? 256 + k : g->key, cs->bg2h, cs->bg2v, pc, OW_GHOST_PIECES, &ox, &oy);
    if (ox < -X0 - 48 || ox > CAMW + X0 + 48 || oy < -48 || oy > CAMH + 80 || ++g->age > 600) { g->on = 0; continue; }
    for (int i = 0; i < n && w->wideShowN < CT_OW_WIDE_MAX; i++) w->wideShow[w->wideShowN++] = pc[i];
  }
}
void owLatchShow(World* w) {
  memcpy(w->oamShow, w->wram + 0x0700, sizeof w->oamShow);
  memcpy(w->oamKeyShow, CtWorldOamKeys(), sizeof w->oamKeyShow);
  memcpy(w->oamPosShow, CtWorldOamObjPos(), sizeof w->oamPosShow);
  const CtWorldPiece* p; int n = CtWorldOamWide(&p);
  memcpy(w->wideShow, p, (size_t)n * sizeof *p); w->wideShowN = n;
  owGhosts(w);
}                             //   worldEnterAt, the moment the world state goes live

// The ferry is world 0's own bootstrap (disasm/notes/ow_ferry.md): both ticket offices pay with `E0 F0 03 3F 28` after
// setting $7F:01F0 bit 2 (Truce) or bit 3 (Porre). C2/26D6 copies $7F:01F0 into $1BA7, and the $7F:0400 bootstrap then
// spawns the boat and camera scripts instead of the interactive set; the ride ends in the script's op $05 into the
// far office.

// The SNES shows BG line vScroll + 1 on the first visible scanline (snes/ppu.c: scanline y lands on output row y - 1,
// after vScroll is added); the field composite's `camy += 1` is the same rule. OBJ does not share it: sprites are
// evaluated for line - 1, so OAM y = N first appears on row N, and the overworld's sprite anchors (C2/0D08) need no
// shift. disasm/notes/ow_bg_vline.md.
#define OW_BG_VLINE 1

// BG3 pixel fetch: 2bpp, chars at byte 0xE000, 64x32 tilemap at byte 0xF000 (packed v[0xE000:0xF800]); the map is
// two 32-wide screens, screen 1 at +0x400 words. Returns the 2-bit colour index (CGRAM entry = pal*4 + idx); *prio =
// the tilemap priority bit (a cloud tile drawn above everything in mode 1 with BG3 priority).
// Note: addressing chars at 0xB000 (packed v[0xA000:0xF000]) garbles the clouds; keep this one.
static uint8_t worldBg3Px(const World* w, int wx, int wy, int* prio, int* palBase) {
  int col = (wx >> 3) & 0x3F, row = (wy >> 3) & 0x1F;
  int mi = 0xF000 + ((col & 0x1F) + ((col & 0x20) << 5) + row * 0x20) * 2;
  uint16_t e = (uint16_t)(w->vram[mi] | (w->vram[mi + 1] << 8));
  *prio = (e >> 13) & 1;
  *palBase = ((e >> 10) & 7) * 4;
  int t = e & 0x3FF;
  int tx = wx & 7, ty = wy & 7;
  if (e & 0x4000) tx = 7 - tx;
  if (e & 0x8000) ty = 7 - ty;
  int ba = (0xE000 + t * 16 + ty * 2) & 0xFFFF, k = 7 - tx;           // (VRAM is 64 KB: the PPU's address wraps)
  return (uint8_t)(((w->vram[ba] >> k) & 1) | (((w->vram[(ba + 1) & 0xFFFF] >> k) & 1) << 1));
}

void worldPalRefresh(World* w, int from, int to) {
  for (int c = from; c < to; c++) {
    w->pal[c][0] = (uint8_t)(((w->cgw[c] & 31) << 3) | ((w->cgw[c] & 31) >> 2));
    w->pal[c][1] = (uint8_t)((((w->cgw[c] >> 5) & 31) << 3) | (((w->cgw[c] >> 5) & 31) >> 2));
    w->pal[c][2] = (uint8_t)((((w->cgw[c] >> 10) & 31) << 3) | (((w->cgw[c] >> 10) & 31) >> 2));
  }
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
int worldInit(CtAssets* a, World* w, int id) {
  if (w->vram) free(w->vram);
  uint8_t* keepWram = CtWramSys(fieldWram());
  memset(w, 0, sizeof *w);
  uint32_t blen = 0;
  const uint8_t* b = CtAssetGet(a, CT_ASSET_WORLD, (uint32_t)id, &blen);
  if (!b || blen < 6) return 0;
  // base layout = 6 hdr + 6144*2 + 2048*2 + 512*2 + 3072 + 16 (fixed 20496) + 1 nrec (at offset
  // 20502) + nrec*7 + 28672 char -- reject a truncated blob before the memcpys below read past it
  if (blen < 20503 || blen < 20503u + (uint32_t)b[20502] * 7 + 28672) return 0;
  w->wram = keepWram;                                   // the HOST image, not a private one
  w->vram = (uint8_t*)calloc(1, 0x10000);
  const uint8_t* p = b + 6;
  memcpy(w->wram + 0x4000, p, 6144); p += 6144;
  memcpy(w->wram + 0x5800, p, 6144); p += 6144;
  memcpy(w->wram + 0x3000, p, 2048); p += 2048;
  memcpy(w->wram + 0x3800, p, 2048); p += 2048;
  memcpy(w->wram + 0x18C00, p, 512); p += 512;
  memcpy(w->wram + 0x7000, p, 512); p += 512;
  memcpy(w->wram + 0x7200, p, 3072); p += 3072;
  memcpy(w->wram + 0x1B9B, p, 16); p += 16;
  int nrec = *p++;
  w->wram[0x1B38] = (uint8_t)nrec;
  memcpy(w->wram + 0x7E00, p, (size_t)nrec * 7); p += (size_t)nrec * 7;
  { long rl = 0; const uint8_t* rimg = CtBattleRom(&rl); if (rimg) CtWorldSetRom(rimg, rl); CtWorldSetIrisCircle(CtIrisCircleImage); }
  CtWorldLoadMaps(w->wram, id);                         // the ROM's own map packets over the asset's capture (C2/295E-29E8)
  CtWorldLoadTriggers(w->wram, id);                     // ...and the event / transition cells beside them (C2/2A44)
  size_t scrLen = CtWorldLoadScripts(w->wram, id);     // ...then the script packet over it at $7F:0400 (C2/2A16)
  memcpy(w->vram + 0x4000, p, 28672); p += 28672;
  if (b[0] >= 2 && p + 0x1000 + 0x1600 <= b + blen) {   // fmt 2: ambient-object VM inputs
    // The object blocks land in objSnap, not WRAM; worldEnterAt puts them at $0B30. The ROM first writes
    // $0B30..$1B2F one frame after the location flip (C2/0471), while worldInit runs at the start of the fade,
    // and that span holds the field's live $0E00..$0EFF draw list.
    memcpy(w->objSnap, p, 0x1000); p += 0x1000;         // base seed (the interactive snapshot)
    // the $7F:0400+ script blob: the asset's first 0x1600 bytes, only without the ROM's script packet (C2/2A16, above)
    if (!scrLen) memcpy(w->wram + 0x10400, p, 0x1600);
    p += 0x1600;
  }
  {                                                     // new-game intro object-block override (optional):
    uint32_t il = 0;                                    // the flock+fair spawner-master seed (pc=06CD),
    const uint8_t* ip = CtAssetGet(a, CT_ASSET_WORLDINTROSEED, (uint32_t)id, &il);  // overlaid only on the
    if (ip && il >= 0x1000) {                           // --newgame 496-pan entry (see worldEnterIntro).
      memcpy(w->introSnap, ip, 0x1000); w->haveIntroSnap = 1;
    }
  }
  if (b[0] >= 3 && p + 0x100 + 0x80 <= b + blen) {      // fmt 3: spawner ROM tables (RNG + launch vels)
    memcpy(w->wram + 0x1E000, p, 0x100); p += 0x100;
    memcpy(w->wram + 0x1E100, p, 0x80); p += 0x80;
  }
  if (b[0] >= 4 && p + 0x2000 <= b + blen) {            // fmt 4: BG3 (ocean texture + priority clouds)
    memcpy(w->vram + 0xE000, p, 0x2000); p += 0x2000;   // chars at 0xE000 and the whole 64x32 tilemap:
                                                         //   screen 0 at 0xF000, screen 1 at 0xF800
    w->haveBg3 = 1;                                     // (addressing: see worldBg3Px)
  }
  if (b[0] >= 5 && p + 5 <= b + blen) {                 // fmt 5: the colour-math shadows $0045-$0049,
    memcpy(w->cmath, p, 5); w->haveCmath = 1; p += 5;   // pushed to $2131/$2132 by the NMI (C2/0296), set
  }                                                     // per world by its load script. Not written to $7E
                                                        // here: the field still uses them as scratch until
                                                        // worldEnterAt, where the ROM's load script runs.
  for (int c = 0; c < 256; c++)
    w->cgw[c] = (uint16_t)(w->wram[0x18C00 + c * 2] | (w->wram[0x18C00 + c * 2 + 1] << 8));
  worldPalRefresh(w, 0, 256);
  w->entryLatch = 0xFFFF;
  w->world = b[1];
  // 1999 A.D.'s map (world 7) is a patch round Truce and Guardia; the rest of its grids is empty. Past it the
  // widescreen's sides (the scene adjustments, a mod) show another era's geography (owExtGrids), drawn with 1999's own
  // blocks and tiles; CtWorldStream.ext.
  if (w->world == 7) {
    for (int k = 0; k < 8; k++) {
      uint32_t l0 = 0;
      const uint8_t* b0 = CtAssetGet(a, CT_ASSET_WORLD, (uint32_t)k, &l0);
      if (b0 && l0 >= 6 + 2 * 6144 && b0[1] == k && k != 7) { w->extSrc[k][0] = b0 + 6; w->extSrc[k][1] = b0 + 6 + 6144; w->extOn = 1; }
    }
  }
  uint32_t gl = 0;                                  // the gull frames (optional)
  const uint8_t* gp = CtAssetGet(a, CT_ASSET_WORLDSPR, 1, &gl);
  if (gp && gl > 1) {
    int n = gp[0]; const uint8_t* q = gp + 1;
    for (int k = 0; k < n && k < 4 && q + 7 <= gp + gl; k++) {
      w->bird[k].w = q[3]; w->bird[k].h = q[4]; w->bird[k].ox = (int8_t)q[5]; w->bird[k].oy = (int8_t)q[6];
      q += 7;
      if (q + (size_t)w->bird[k].w * w->bird[k].h * 4 > gp + gl) break;
      w->bird[k].px = q;
      q += (size_t)w->bird[k].w * w->bird[k].h * 4;
      w->birdN = k + 1;
    }
  }
  uint32_t bl = 0;                                  // the coastal boat bob frames (id 2, optional)
  const uint8_t* bp = CtAssetGet(a, CT_ASSET_WORLDSPR, 2, &bl);
  if (bp && bl > 1) {
    int n = bp[0]; const uint8_t* q = bp + 1;
    for (int k = 0; k < n && k < 4 && q + 7 <= bp + bl; k++) {
      w->boat[k].w = q[3]; w->boat[k].h = q[4]; w->boat[k].ox = (int8_t)q[5]; w->boat[k].oy = (int8_t)q[6];
      q += 7;
      if (q + (size_t)w->boat[k].w * w->boat[k].h * 4 > bp + bl) break;
      w->boat[k].px = q;
      q += (size_t)w->boat[k].w * w->boat[k].h * 4;
      w->boatN = k + 1;
    }
  }
  uint32_t kl = 0;                                  // the Leene fair balloon frames (id 3, optional)
  const uint8_t* kp = CtAssetGet(a, CT_ASSET_WORLDSPR, 3, &kl);
  if (kp && kl > 1) {
    int n = kp[0]; const uint8_t* q = kp + 1;
    for (int k = 0; k < n && k < 16 && q + 7 <= kp + kl; k++) {
      w->balloon[k].tile = q[1]; w->balloon[k].pal = q[2];   // byte1=OAM tile, byte2=palette (for frame select)
      w->balloon[k].w = q[3]; w->balloon[k].h = q[4]; w->balloon[k].ox = (int8_t)q[5]; w->balloon[k].oy = (int8_t)q[6];
      q += 7;
      if (q + (size_t)w->balloon[k].w * w->balloon[k].h * 4 > kp + kl) break;
      w->balloon[k].px = q;
      q += (size_t)w->balloon[k].w * w->balloon[k].h * 4;
      w->balloonN = k + 1;
    }
  }
  uint32_t sl = 0;                                  // the player sprite atlas (optional)
  const uint8_t* sp = CtAssetGet(a, CT_ASSET_WORLDSPR, 0, &sl);
  if (sp && sl > 1) {
    int n = sp[0]; const uint8_t* q = sp + 1;
    for (int k = 0; k < n && k < 16 && q + 7 <= sp + sl; k++) {
      w->spr[k].fac = q[0]; w->spr[k].par = q[1]; w->spr[k].mov = q[2];
      w->spr[k].w = q[3]; w->spr[k].h = q[4]; w->spr[k].ox = (int8_t)q[5]; w->spr[k].oy = (int8_t)q[6];
      q += 7;
      if (q + (size_t)w->spr[k].w * w->spr[k].h * 4 > sp + sl) break;
      w->spr[k].px = q;
      q += (size_t)w->spr[k].w * w->spr[k].h * 4;
      w->sprN = k + 1;
    }
  }
  w->pfac = 1; w->ppar = 0; w->prevPhase = 1;
  w->have = 1;
  if (getenv("WORLD_DBG")) {
    int na = 0;                                         // objSnap, not wram: the blocks reach $0B30 only
    for (int bb = 0; bb < 0x1000; bb += OWOBJ_STRIDE)   // in worldEnterAt
      if ((w->objSnap[bb] | (w->objSnap[bb + 1] << 8)) == OWOBJ_CLASS_VM) na++;
    printf("worldInit: world %d fmt %d, sprN=%d birdN=%d boatN=%d balloonN=%d, ambient objs=%d\n", b[1], b[0], w->sprN, w->birdN, w->boatN, w->balloonN, na);
  }
  return 1;
}
// C2/2C93's rebuild after the X menu or the time gauge (disasm/notes/menu2_overworld_entry.md, "The rebuild's WRAM
// and VRAM halves"). WRAM: the menu uses $7E:3000.. as scratch, outside C2/2E72's stash, so the block definitions
// $7E:3000/$3800 and $7E:7000 are decompressed again (C3:07BB); the port copies them again from the world's image.
// VRAM: the time gauge cleared all of it (C2/26A8), so the BG char, BG3 and the sprites are reloaded.
static void worldLoadObjFromRom(World* w);
void worldReloadVram(CtAssets* a, World* w) {
  uint32_t blen = 0;
  const uint8_t* b = CtAssetGet(a, CT_ASSET_WORLD, (uint32_t)w->world, &blen);
  if (!b || blen < 20503 || !w->vram) return;
  memset(w->vram, 0, 0x10000);
  const uint8_t* p = b + 6 + 6144 + 6144 + 2048 + 2048 + 512 + 512 + 3072 + 16;
  int nrec = *p++;
  p += (size_t)nrec * 7;
  memcpy(w->vram + 0x4000, p, 28672); p += 28672;
  if (b[0] >= 2 && p + 0x1000 + 0x1600 <= b + blen) p += 0x1000 + 0x1600;
  if (b[0] >= 3 && p + 0x180 <= b + blen) p += 0x180;
  if (b[0] >= 4 && p + 0x2000 <= b + blen) memcpy(w->vram + 0xE000, p, 0x2000);
  worldLoadObjFromRom(w);
}
// C2/2BFB, from the loader (C2/2C7A) and the rebuild (C2/2C96): zeroes $7E:8621-8E20 through WMDATA (512 passes of
// four `STA $80`): the HDMA effects' pointer words $8A21-$8A34, their indirect tables $8A35.. and the window buffers
// $8B56-$8E20.
static void worldClearHdmaArea(uint8_t* wram) { if (wram) memset(wram + 0x8621, 0, 0x800); }
void worldReloadMenuScratch(CtAssets* a, World* w) {
  uint32_t blen = 0;
  worldClearHdmaArea(w->wram);                            // C2/2C96 JSR C2/2BFB
  if (w->wram) { w->wram[0xA916] = 0x25; w->wram[0xA917] = 0xA9; }   // C2/2C99-2C9E `LDA #A925 / STA $7EA916`
  const uint8_t* b = CtAssetGet(a, CT_ASSET_WORLD, (uint32_t)w->world, &blen);
  if (!b || blen < 20503 || !w->wram) return;
  const uint8_t* p = b + 6 + 6144 + 6144;                 // past the two grids ($4000, $5800: C2/2E72's stash)
  memcpy(w->wram + 0x3000, p, 2048); p += 2048;           // BG1's block definitions
  memcpy(w->wram + 0x3800, p, 2048); p += 2048;           // BG2's
  p += 512;                                               // ($7F:8C00, the palettes: not the menu's)
  memcpy(w->wram + 0x7000, p, 512);
}

// C2/2C50 + C2/2F0F: the overworld's song on entry (disasm/notes/overworld_music.md). A location >= $1F0 goes straight
// to the world engine (C0/0066 `CPX #01F0 / BMI / JML C2:0000`). C2/2C50 seeds $02AE from the field's $29AE; C2/2F0F,
// unless $7F01ED != 0, zones it: the arrival cell's region (C2/62ED) indexes $1B9B, and cmd $10 (PLAY) is posted with
// `JSL C7/0004`. The tables live in the world image, the mailbox $1E00 in the host's.
// C2/2F0F is one arm of the loader script's dispatch at $7F:040C (`34 0F 2F` at $7F:0445): $0104 & $80 picks the
// cutscene loader at $7F:046D instead, whose first op `3D 11` plays song $11 (the new-game 1000 A.D. entry). $0104 is
// committed by C0/0CBE from $0116, whose bit 7 the op 0xE0 handler sets (C0/3ADF TSB $16).
// The port overlays a captured seed (CT_ASSET_WORLDINTROSEED) taken past the loader's first ops, so this walks the
// dispatch over the seed's script bytes and plays the chosen loader's `3D` op through CtWorldScriptPlaySong.
// Note: the balloon SFX (`3B 45 80` at $7F:0789) is voiced by the loaded song's samples; a wrong song changes its
// instrument.
static int worldIntroLoaderSong(const uint8_t* host, uint8_t* songOut) {
  const uint8_t* s7f = host + 0x10000;                          // bank $7F -- the flat 128 KB image
  for (int pc = 0x040C; pc < 0x0440; ) {                        // walk the dispatch chain verbatim
    if (s7f[pc] != 0x27) break;                                 // `27 addr16 mask rel8` -- op 0x27
    int addr = s7f[pc + 1] | (s7f[pc + 2] << 8);
    uint8_t mask = s7f[pc + 3];
    if ((host[addr] & mask) == 0) { pc += 5; continue; }        // not this loader -> skip the goto
    if (s7f[pc + 5] != 0x1A) break;                             // `1A pc16` -- the taken branch
    int tgt = (s7f[pc + 6] | (s7f[pc + 7] << 8)) + 1;           // +1: our op-0x1A decoder's own bias
    if (s7f[tgt] != 0x3D) return 0;                             // this loader does not open with a song
    *songOut = s7f[tgt + 1];
    return 1;
  }
  return 0;
}

static void worldEnterSong(World* w, int cell8x, int cell8y) {
  uint8_t* host = w->wram;                                      // the host image; the world shares it
  if (!host) return;
  uint8_t song = host[0x29AE];                                  // C2/2C50-2C54: seed from the field shadow
  host[0x02AE] = song;
  { uint8_t scripted;                                           // the dispatch, before the zoning arm
    // (Under the bootstrap the loader script runs and plays its `3D <song>` itself, in the world's first pass: MEASURED,
    // route leg 00, the opening's `10 11 FF FF` on f894 only. Posting it here too sent it twice, the first 41 frames early.)
    if (!owBootstrapObjects() && worldIntroLoaderSong(host, &scripted)) {
      CtWorldScriptPlaySong(host, scripted);                    // C2/18F1, the loader's own `3D <song>`
      { static int mt = -1; if (mt < 0) { const char* e = getenv("CT_MAILTRACE"); mt = (e && *e) ? 1 : 0; }
        if (mt) fprintf(stderr, "mailtrace   ENTRY loader-script song %02X ($0104=%02X) $1E00=%02X %02X %02X %02X\n",
                        scripted, host[0x0104], host[0x1E00], host[0x1E01], host[0x1E02], host[0x1E03]); }
      fieldSoundFlush(host);                                    // C2/2F49's JSL, same as the zoning arm
      if (getenv("CT_OWSONG"))
        printf("owsong: loader script $0104=%02X -> PLAY song %02X (no zoning)\n", host[0x0104], scripted);
      return;
    } }
  // Under the bootstrap the loader script is the only poster: its dispatch falls through to the zoning arm `34 0F 2F`
  // (C2/2F0F in world.c obNative, which stages and posts in the world's first pass) or jumps to a loader that plays
  // its own song (`3D`) or none. The ROM has no other entry post. Only a replayed snapshot, which skips the script,
  // keeps the host's entry post below.
  if (!host[0x101ED]) {                                         // C2/2F0F: $7F01ED == 0 -> zone it
    uint8_t region = CtWorldRegion(w->wram, cell8x >> 1, cell8y >> 1);   // C2/2F15-2F24
    song = w->wram[0x1B9B + region];                            // C2/2F25
  }
  if (!owBootstrapObjects()) {
  if (!host[0x101ED]) host[0x02AE] = song;
  host[0x1E01] = song;                                          // C2/2F28 / 2F34
  host[0x1E02] = 0xFF; host[0x1E03] = 0x80;                     // C2/2F3F-2F46
  host[0x1E00] = 0x10;                                          // C2/2F3A: last -- the command byte is
                                                                // what the driver polls (audio_commands.md)
  { static int mt = -1; if (mt < 0) { const char* e = getenv("CT_MAILTRACE"); mt = (e && *e) ? 1 : 0; }
    if (mt) fprintf(stderr, "mailtrace   ENTRY staged $1E00=%02X %02X %02X %02X (song %02X) buf=%p\n",
                    host[0x1E00], host[0x1E01], host[0x1E02], host[0x1E03], song, (void*)host); }
  // C2/2F49 `JSL $C7:0004`: the entry posts its own command here, not through the $1BEC request queue (C2/2ED9's
  // path, for the ambient requesters), so the per-frame overworld post can gate on $1BEC without losing it.
  fieldSoundFlush(host);
  { static int mt = -1; if (mt < 0) { const char* e = getenv("CT_MAILTRACE"); mt = (e && *e) ? 1 : 0; }
    if (mt) fprintf(stderr, "mailtrace   ENTRY posted -> $1E00=%02X (00 = the driver consumed it)\n",
                    host[0x1E00]); }
  }
  // Is the C2/2F94 music object in the blob? The probe asks the seed (objSnap), not WRAM: the ROM issues the song
  // before the object exists (C2/04AA installs block $0EB0 later), and on a re-entry WRAM still holds the last
  // visit's blocks.
  if (getenv("CT_OWSONG")) {
    int found = -1;
    for (int b = 0; b < 0x1000; b += OWOBJ_STRIDE)
      if ((w->objSnap[b] | (w->objSnap[b + 1] << 8)) == 0x2F94) { found = b; break; }
    if (found < 0) printf("owsong: NO class-$2F94 music object in this world's blocks\n");
    else printf("owsong: music object at $%04X state=%02X ctr=%04X\n",
                OWOBJ_BASE + found, w->objSnap[found + 2],
                w->objSnap[found + 3] | (w->objSnap[found + 4] << 8));
  }
  if (getenv("CT_OWSONG"))                                      // the probe that pins the zoning (C2/2F0F's
    printf("owsong: cell8=(%d,%d) region=%d song=%02X field$29AE=%02X\n",   // pick; the pass stages it)
           cell8x, cell8y, CtWorldRegion(w->wram, cell8x >> 1, cell8y >> 1),
           song, host[0x29AE]);
}

// An overworld's objects: the ROM allocates one object (class $0F63, script $7F:0400) and its script builds the rest
// (sequence_table.md sec. 9). objSnap, a captured object array in the world blob, is a harness fixture, used only by
// `--loadwram` (the seed is a captured WRAM) and the CT_OWBOAT_SHOT canary. CT_OWSNAP=1 forces the snapshot path.
// Known gap: in worlds 1 and 4 a few objects take other slots than the cartridge's, because C2/048A's first-fit
// follows when spawns and deaths happen, and the port's deaths are not on the cartridge's frames.
int g_owObjFromCapture = 0;                 // set by --loadwram and the CT_OWBOAT_SHOT canary
int g_owCaptureStart = 0;                   // a world capture's start (below the --loadwram seed): no entry song post
int owBootstrapObjects(void) {
  if (getenv("CT_OWSNAP")) return 0;
  if (getenv("CT_OWSEEDBOOT")) return 1;          // a world capture entered the ROM's way: its bootstrap over its own WRAM
  return !g_owObjFromCapture;
}

// ---- The world loader's OBJ half, from the ROM (C2/2C1D) ----
// Each world's data is a set of LZ packets named by the header at $C6:FD00[world] ([$ED]). The maps, tables and BG
// char still come from captures; the sprites cannot, since they depend on the party.
static const uint8_t* worldRomPacket(const uint8_t* rom, long romLen, uint32_t table, int idx, uint8_t* out, size_t cap,
                                     size_t* len) {
  size_t t = ct_lz_hirom_offset(table) + (size_t)idx * 3;
  if (!rom || t + 3 > (size_t)romLen) return NULL;
  uint32_t a = CtRomByte(rom, romLen, (long)t) | (CtRomByte(rom, romLen, (long)t + 1) << 8) |
               ((uint32_t)CtRomByte(rom, romLen, (long)t + 2) << 16);
  *len = ct_lz_decompress_bounded(rom, (size_t)romLen, out, cap, ct_lz_hirom_offset(a));   // JSL C3:0002 = C3/0557
  return *len ? out : NULL;
}
// C2/2D91, from the loader's OBJ half (C2/2D6A, the entry's and the rebuild's): from story D4 ($7F:0000 >= D4) the Black
// Omen's picture on four worlds ($0100 = 1F0 / 1F1 / 1F2 / 1F6, M 8-bit, X 16-bit):
//   2DB1 (1F0) / 2DCD (1F1) / 2DF3 (1F2) / 2E0F (1F6)  JSR C2/7B5A: C6:FDF0's entry 3 (C5:C6ED) through C3/0002 into $7F:9000
//        REP #20 / LDX #9000 / LDY #0C00 (1F6: #0000) / LDA #0800 / JSR C2/2D70: $800 bytes of it to VRAM word $0C00
//   1F0 / 1F2: LDA #00 / LDX #0A40 / JSR C2/7B7F; 1F1: X = 0A80, or 0A60 with `$1BA8` bit 7 (2DDE-2DE8): C6:FEA0's entry 3
//        (C3:CFF5) into $00:X -- the CGRAM shadow's OBJ palette 1 (or 3 / 2), which the first NMI uploads (C2/01A6, $4C bit 1)
//   JMP C2/7B9F: C6:FEA0's entry 18 (C3:DF3E) into $7E:C600.
// All of it runs in the load's NMI-off stretch (leg 133: C2/2D6A f40 line 214 -> C2/2D6D f41 line 185, 317,562 master
// cycles), so its cycles are the load's: returned when `cyc` is given (the price, nothing written), else performed.
static long owBlackOmenArt(World* w, const uint8_t* rom, long romLen, long* cyc) {
  if (!w || !w->wram || !rom) return 0;
  const uint8_t* f7 = w->wram + 0x10000;
  int loc = (w->wram[0x0100] | (w->wram[0x0101] << 8)) & 0x1FF;
  if (f7[0x0000] < 0xD4 || (loc != 0x1F0 && loc != 0x1F1 && loc != 0x1F2 && loc != 0x1F6)) return 0;   // 2D91-2DB0
  struct { uint32_t tbl; int idx; uint8_t bank; uint16_t dst; } pk[3];
  int np = 0;
  pk[np].tbl = 0xC6FDF0; pk[np].idx = 3; pk[np].bank = 0x7F; pk[np].dst = 0x9000; np++;          // C2/7B5A
  if (loc != 0x1F6) {                                                                             // C2/7B7F
    pk[np].tbl = 0xC6FEA0; pk[np].idx = 3; pk[np].bank = 0x00;
    pk[np].dst = (loc == 0x1F1) ? ((w->wram[0x1BA8] & 0x80) ? 0x0A60 : 0x0A80) : 0x0A40; np++;
  }
  pk[np].tbl = 0xC6FEA0; pk[np].idx = 18; pk[np].bank = 0x7E; pk[np].dst = 0xC600; np++;         // C2/7B9F
  long c = 0;
  static uint8_t buf[0x10000];
  for (int k = 0; k < np; k++) {
    size_t e = ct_lz_hirom_offset(pk[k].tbl) + (size_t)pk[k].idx * 3;
    if (e + 3 > (size_t)romLen) continue;
    uint32_t src = CtRomByte(rom, romLen, (long)e) | (CtRomByte(rom, romLen, (long)e + 1) << 8) | ((uint32_t)CtRomByte(rom, romLen, (long)e + 2) << 16);
    if (cyc) { c += ct_lz_rom_cycles(rom, (size_t)romLen, ct_lz_hirom_offset(src), pk[k].bank == 0x7F) + 18; continue; }
    size_t n = ct_lz_decompress_bounded(rom, (size_t)romLen, buf, sizeof buf, ct_lz_hirom_offset(src));
    uint32_t base = (pk[k].bank == 0x7F ? 0x10000u : 0u) + pk[k].dst;                    // $00 / $7E share the low WRAM
    if (base + n > 0x20000u) n = 0x20000u - base;
    memcpy(w->wram + base, buf, n);
    if (k == 0 && w->vram) memcpy(w->vram + 2u * (loc == 0x1F6 ? 0x0000u : 0x0C00u), w->wram + 0x19000, 0x800);   // C2/2D70
  }
  // + C2/2D70's DMA, 8 cycles a byte, and the path's own code: C2/2D91's tests and branch, C2/7B5A / 7B7F / 7B9F's pointer
  // setup, their JSL / RTL / RTS and C2/2D70's registers -- 1,652 cycles over the story < D4 path's (whose 102 the fixed part
  // carries), measured on 1F0 (playthrough ending leg e01, the beam trace C2/2D91 -> C2/2D6D: 304,078 cycles, of which the
  // three decompressions and the DMA are this walk's 302,324). The 1F1 / 1F2 / 1F6 branches are priced with 1F0's code.
  if (cyc) *cyc = c + 0x800L * 8 + 1652;
  return cyc ? *cyc : 0;
}
long owBlackOmenCyc(World* w) {
  long rl = 0; const uint8_t* r = CtBattleRom(&rl); long c = 0;
  owBlackOmenArt(w, r, rl, &c);
  return c;
}
static void worldLoadObjFromRom(World* w) {
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  if (!rom || !w->wram || !w->vram) return;
  uint8_t* f7 = w->wram + 0x10000;
  size_t h = ct_lz_hirom_offset(0xC6FD00) + (size_t)w->world * 2;
  if (h + 2 > (size_t)romLen) return;
  uint32_t ed = 0xC60000 | CtRomByte(rom, romLen, (long)h) | (CtRomByte(rom, romLen, (long)h + 1) << 8);   // C2/274D LDA $C6FD00,X -> $ED
  uint8_t E[0x17];                                                           // the header (0x17 bytes); the loader reads $ED+$00..$14
  CtRomCopy(E, rom, romLen, (long)ct_lz_hirom_offset(ed), (long)sizeof E);
  static uint8_t buf[0x10000]; size_t n;
  // C2/2768: four packets ($C6:FDF0 table, ids [$ED+$0C..$0F]) into $7F:9000/$A000/$B000/$C000; a set bit 7 keeps what is there
  for (int k = 0; k < 4; k++) {
    if (E[0x0C + k] & 0x80) continue;
    if (worldRomPacket(rom, romLen, 0xC6FDF0, E[0x0C + k], buf, sizeof buf, &n)) memcpy(f7 + 0x9000 + k * 0x1000, buf, n > 0x7000 - (size_t)k * 0x1000 ? 0x7000 - (size_t)k * 0x1000 : n);
  }
  memcpy(w->vram + 0x0000, f7 + 0x9000, 0x4000);                            // C2/2CCD: $4000 bytes -> VRAM word 0
  // C2/2B61: packet 0 (every character's walk sheet) into $7F:9000, then each member's $400-byte block to $B000/$B400/$B800
  // (MVN from $9000 + id<<10) and its two $40-byte strips from $AC00 + id<<6 and +$200 to $BC00+ / $BE00+
  if (worldRomPacket(rom, romLen, 0xC6FDF0, 0, buf, sizeof buf, &n)) memcpy(f7 + 0x9000, buf, n > 0x7000 ? 0x7000 : n);
  // (MVN, byte by byte: the source address is a 16-bit register, so an EMPTY slot ($80) wraps -- $80 << 10 is $20000, and
  // the ROM's `XBA / ASL / ASL / ADC #$9000` keeps only $9000)
  #define OW_MVN7F(dst, src, len) do { for (unsigned k_ = 0; k_ < (unsigned)(len); k_++) \
    f7[(uint16_t)((dst) + k_)] = f7[(uint16_t)((src) + k_)]; } while (0)
  for (int i = 0; i < 3; i++) {
    unsigned id = w->wram[0x2980 + i];
    OW_MVN7F(0xB000 + i * 0x400, (uint16_t)(0x9000 + (id << 10)), 0x400);   // C2/2BBC
    OW_MVN7F(0xBC00 + i * 0x40, (uint16_t)(0xAC00 + (id << 6)), 0x40);      // C2/2BCF
    OW_MVN7F(0xBE00 + i * 0x40, (uint16_t)(0xAE00 + (id << 6)), 0x40);
  }
  memcpy(w->vram + 0x2000, f7 + 0xB000, 0x1000);                            // C2/2CDC: $1000 bytes -> VRAM word $1000
  // C2/2CDF JSR C2/27DE: SEVEN packets ($C6:FE20 table, ids [$ED+0..6]; a set bit 7 keeps what is there) into $7F:9000 +
  // k x $1000 (-> VRAM $2000); C2/2CEE JSR C2/2826: id [$ED+8] ($C6:FE20) into $7F:9000 (-> VRAM $7000); C2/2CFF JSR
  // C2/2854: id [$ED+$14] ($C6:FF40) into $7F:9000 (-> VRAM $7800). The port's world BG reaches its VRAM another way; this
  // is the WRAM the ROM leaves in $7F:9000-FFFF after the load, which a later field sprite may read past its own sheet.
  // MEASURED on the rule's cartridge, playthrough leg 150 (loc 1F6 at f972: `$7F:B440` 4A4DC001 from f987-991): loc 135's
  // objects 13/14 (class 02, frame FF's record E3:BE28, tile indices up to CE past their 0x80-tile sheet) blit `$7F:B440-
  // B5FF`; the port carried C2/2768's image there (tiles 062-077, f24084-24087).
  for (int k = 0; k < 7; k++) {
    if (E[k] & 0x80) continue;
    if (worldRomPacket(rom, romLen, 0xC6FE20, E[k], buf, sizeof buf, &n)) memcpy(f7 + 0x9000 + k * 0x1000, buf, n > 0x7000 - (size_t)k * 0x1000 ? 0x7000 - (size_t)k * 0x1000 : n);
  }
  if (!(E[0x08] & 0x80) && worldRomPacket(rom, romLen, 0xC6FE20, E[0x08], buf, sizeof buf, &n)) memcpy(f7 + 0x9000, buf, n > 0x7000 ? 0x7000 : n);
  if (!(E[0x14] & 0x80) && worldRomPacket(rom, romLen, 0xC6FF40, E[0x14], buf, sizeof buf, &n)) memcpy(f7 + 0x9000, buf, n > 0x7000 ? 0x7000 : n);
  // C2/2882: the world palette ($C6:FEA0 table, id [$ED+$0A]) into $7F:8C00 and the characters' palettes (entry 0) into
  // $7F:8E00; C2/28ED gives each member's first eight colours to OBJ palettes 4/5/6 ($8D80/$8DA0/$8DC0)
  if (!(E[0x0A] & 0x80) && worldRomPacket(rom, romLen, 0xC6FEA0, E[0x0A], buf, sizeof buf, &n)) memcpy(f7 + 0x8C00, buf, n > 0x200 ? 0x200 : n);
  if (worldRomPacket(rom, romLen, 0xC6FEA0, 0, buf, sizeof buf, &n)) memcpy(f7 + 0x8E00, buf, n > 0x100 ? 0x100 : n);
  for (int i = 0; i < 3; i++) OW_MVN7F(0x8D80 + i * 0x20, (uint16_t)(0x8E00 + (w->wram[0x2980 + i] & 0xFF) * 32), 16);
  #undef OW_MVN7F
  static const uint16_t grey[4] = { 0x0000, 0x14A5, 0x294A, 0x6B5A };        // C2/2D13: OBJ palette 0's first four
  for (int i = 0; i < 4; i++) { f7[0x8D00 + i * 2] = (uint8_t)grey[i]; f7[0x8D01 + i * 2] = (uint8_t)(grey[i] >> 8); }
  // C2/2D2D: `LDX #8C00 / LDY #0920 / LDA #0200 / MVN $00,$7F` -- the CGRAM SHADOW the NMI uploads (C2/01A6), $201 bytes --
  // then `LDX #F620 / LDY #0B00 / LDA #0020 / MVN $00,$C6`, whose last byte lands on $0B20 again (row 0's object count).
  // After it the loader DMAs $7F:8C00 to CGRAM itself, which is the cgw fill below.
  for (int k = 0; k < 0x201; k++) w->wram[0x0920 + k] = f7[0x8C00 + k];
  { size_t t = ct_lz_hirom_offset(0xC6F620);
    if (t + 0x21 <= (size_t)romLen) CtRomCopy(w->wram + 0x0B00, rom, romLen, (long)t, 0x21); }
  // C2/2930: the PALETTE-ANIMATION packet ($C6:FEA0 table, id [$ED+$0B]) into $7E:C000; a set bit 7 keeps what is there.
  // Its rows are the frames the world's script copies into the shadow with op 0x04 (world.c obPalRow): world 0's row 2 sea
  // at $C000/$C020/$C040/$C060. The same routine family's C2/2902 ([$ED+7], $C6:FE20 -> $7E:B800) is not made here.
  if (!(E[0x0B] & 0x80) && worldRomPacket(rom, romLen, 0xC6FEA0, E[0x0B], buf, sizeof buf, &n))
    memcpy(w->wram + 0xC000, buf, n > 0x4000 ? 0x4000 : n);
  // C2/2D6A JSR C2/2D91 (owBlackOmenArt).
  owBlackOmenArt(w, rom, romLen, NULL);
  // C2/2D6D `JMP C2/27BC`, the loader's last step: `LDX #C800 / STX $0303 / LDA #7E / STA $0305` and the $C6:FDF0 table's
  // entry 1 (`LDA $C6FDF3` / `$C6FDF5` = $C5:B114) through C3/0002 into $7E:C800 -- unconditional. It is the sheet the
  // objects' anim op 6 uploads from (the attract 1F0's Epoch: `$7E:C940` -> VRAM word $1800).
  if (worldRomPacket(rom, romLen, 0xC6FDF0, 1, buf, sizeof buf, &n)) memcpy(w->wram + 0xC800, buf, n > 0x3800 ? 0x3800 : n);
  w->wram[0x4C] |= 0x03;                                                     // C2/23C8 LDA #03 / TSB $4C, after the loader
  for (int c = 0; c < 256; c++) w->cgw[c] = (uint16_t)(f7[0x8C00 + c * 2] | (f7[0x8C01 + c * 2] << 8));
  worldPalRefresh(w, 0, 256);
}

void worldEnterAt(World* w, int px, int py) {   // the C2 loader placement (CtWorldEnter)
  { const char* at = getenv("CT_OWAT");                // test hook: enter at a chosen 8px cell instead,
    if (at) { int x = 0, y = 0;                        // so a region boundary can be reached on foot --
      if (sscanf(at, "%d,%d", &x, &y) == 2) { px = x * 8; py = y * 8; } } }   // world 0's terrain does not
  memset(&w->cam, 0, sizeof w->cam);                   // let the player walk out of the Truce pocket
  w->haveShow = 0;                                     // no NMI has latched this entry's camera yet
  // CT_MAILTRACE: the world tilemap's signature at entry. It shares $7E:5800..6FFF with the battle's stat blocks
  // ($5E2D..$63AC), so the same value on every entry means the loader ran. The entry is numbered because a regress
  // `expect` is a substring match: an unnumbered line would pass on any one good entry.
  { static int mt = -1, entryNo = 0; if (mt < 0) { const char* e = getenv("CT_MAILTRACE"); mt = (e && *e) ? 1 : 0; }
    if (mt) fprintf(stderr, "mailtrace   ENTRY#%d tilemap $5800..6FFF fnv=%08X\n",
                    ++entryNo, ctFnv32(w->wram + 0x5800, 0x1800)); }
  // C2/012F, the world loader's direct-page init: `MVN` zero-fills $0000-$00EE, then `LDA #80 / STA $1C /
  // LDA #09 / STA $1E / LDA #01 / STA $2D / STA $33 / INC $3B / INC $3D / LDA #17 / STA $41 / LDA #13 /
  // STA $42`. $41/$42 are the TM/TS shadows the NMI copies to $212C/$212D (C2/027D-0284); the composer gates its
  // layers on $41, so they are set before any object script can change them. The zero-fill also resets the BG3
  // (cloud) scroll $24/$2A for a world that does not drift it.
  memset(w->wram + 0x0000, 0, 0xEF);                   // C2/0132-2013D `STZ $00 / LDX #0000 / LDY #0001 / LDA #00EE / MVN`
  w->wram[0x001C] = 0x80; w->wram[0x001E] = 0x09;      // C2/0143-014A
  w->wram[0x002D] = 0x01; w->wram[0x0033] = 0x01;      // C2/014B-0151
  w->wram[0x003B]++; w->wram[0x003D]++;                // C2/0151-0154 (INC, on the zeroed bytes)
  // C2/003A JSR C2/03EF, between the direct-page init and C2/1DB5: the NMI's VRAM queue starts empty and the staging
  // pointer at $7E:F000 -- `STZ $5E / STZ $5F / LDX #F000 / STX $E0 / LDA #7E / STA $E2`. The streaming stages through
  // ($E0) and appends to the queue at $60 + $5F (world.c owStreamCol / owStreamRow).
  w->wram[0x5E] = 0; w->wram[0x5F] = 0; w->wram[0xE0] = 0x00; w->wram[0xE1] = 0xF0; w->wram[0xE2] = 0x7E;
  // C2/003D JSR C2/1DB5, the last step before the loader (C2/23A8): `STZ $0920,X` over $0920-$0B1F and `STZ $0B20,X` over
  // $0B20-$0B2F, 16-bit stores. The CGRAM shadow and the palette rows' object counts start from zero (a count left by
  // the field would end the 1000 A.D. row-8 fade on its first step).
  memset(w->wram + 0x0920, 0, 0x0B30 - 0x0920);
  worldLoadObjFromRom(w);                              // C2/2768 + C2/2B61 + C2/2882: the sprites and their palettes
  // C2/23AB JSR C2/232D, between C2/26A8 and C2/0BF6: `STZ $1B30 / STZ $1B31` -- the cursor of the objects' random byte
  // C2/2336 (`LDX $1B30 / LDA $C0FE00,X / INC $1B30`) starts at 0 on every world load; the gulls' aim (C2/7575) and
  // launch (C2/7598) read it.
  w->wram[0x1B30] = 0; w->wram[0x1B31] = 0;
  CtWorldDrawListInit(w->wram);                        // C2/0BF6 (C2:23AE): the draw list's node template
  CtWorldDrawListReset(w->wram);
  CtWorldOamBuild(w->wram, w->cam.bg2h, w->cam.bg2v);                            // an empty list: every entry parked at Y = $E0
  owGhostReset();                                      // (a new world: no gull of the last one goes on)
  owLatchShow(w);
  w->wram[0x0041] = 0x17;                              // C2/0155 TM = BG1+BG2+BG3+OBJ
  w->wram[0x0042] = 0x13;                              // C2/0159 TS = BG1+BG2+OBJ
  CtWorldEnter(&w->cam, &w->mv, px >> 3, py >> 3);
  if (!g_owCaptureStart) worldEnterSong(w, px >> 3, py >> 3);   // a capture's song is already playing on its seeded SPC
  worldClearHdmaArea(w->wram);                         // C2/2C7A JSR C2/2BFB, before C2/09C5's two maps
  // The two layers' scroll cells `$E3,X` / `$E7,X` stand before the rebuild reads them (C2/09DB `LDA $E3,X / ASL x3 /
  // STA $20,X`, C2/09E2 `LDA $E7,X / ASL x3 / STA $26,X`): the camera's, as the entry placed it. They were written a
  // frame later here, after C2/0132's clear, so the rebuild left `$20..$2B` at 0000. `$0027` -- BG1's vertical scroll,
  // high byte -- is the fight loop's iteration counter afterwards (C1/8121 `INC $0027`: its handlers run on odd counts,
  // C1/82A2), so a fight after a world map began a pass off. MEASURED on the rule's cartridge, playthrough leg 150
  // (1F6 entered on f972): `$26` 0198 from f1008 (C2/09E9), 01 still in `$0027` when the fight of f3600 begins (its
  // first handler pass on the count 3, f3754); the port's `$26` stayed 0000 and its first pass ran on the count 1,
  // two frames early -- a party member's turn came ready inside those frames and the practice fight took another road.
  for (int bg = 0; bg < 2; bg++) {
    const uint16_t h = (uint16_t)((bg ? w->cam.bg2h : w->cam.bg1h) >> 3), v = (uint16_t)((bg ? w->cam.bg2v : w->cam.bg1v) >> 3);
    w->wram[0xE3 + bg * 2] = (uint8_t)h; w->wram[0xE4 + bg * 2] = (uint8_t)(h >> 8);
    w->wram[0xE7 + bg * 2] = (uint8_t)v; w->wram[0xE8 + bg * 2] = (uint8_t)(v >> 8);
  }
  CtWorldTilemapBuild(&w->stm, w->wram, &w->cam);
  w->entryLatch = 0xFFFF;
  // C2/23B4 `STZ $1BEC` / C2/23B7 `STZ $1BF6`, after C2/0471 and before C2/26D6: the fade objects' mutex starts free. Its
  // fade-in (C2/2105) tests `LDA $1BF6 / BNE ->218D` at C2/2116 and, on a set byte, ends without lighting the world.
  // MEASURED, playthrough leg 96 (the hut's exit onto 1F3, 65,000,000 B.C.): the seed carries $1BF6 = 01 (the field
  // menu's code at 7E:70BB wrote it in leg 95); the cartridge clears it at f130 (C2:23BA) and fades the world in from
  // f165, the port kept it and showed black for the whole visit.
  if (!g_owCaptureStart) { w->wram[0x1BEC] = 0; w->wram[0x1BF6] = 0; }   // (a capture's mid-world WRAM keeps its own)
  // C2/26D6: the overworld's flag block comes from the story page, not the world blob:
  //   REP #20 / LDX #01F0 / LDY #1BA7 / LDA #000F / MVN $00,$7F   -- 16 bytes $7F:01F0 -> $7E:1BA7
  //   SEP #20 / LDA $7F0000 / STA $1BA6
  // The object bootstrap tests these flags (`26 A9 1B 01 5D` and others) to pick the attract's cutscene set over the
  // interactive one (sequence_table.md sec. 9.12). $1BA6 is set after worldInit's 16-byte copy to $1B9B, so it
  // replaces the blob's byte there.
  memcpy(w->wram + 0x1BA7, w->wram + 0x101F0, 16);
  w->wram[0x1BA6] = w->wram[0x10000];
  // The object set is built by the bootstrap script, not replayed from the snapshot (owBootstrapObjects).
  if (owBootstrapObjects()) {
    // C2/2C1D's zeroing block, the part the object scripts key off: the world comes up as a
    // cutscene and its own script opts into free roam with `13 7C 02 01`.
    w->wram[0x027C] = 0;
    // 2C20-2C38 and 2C44-2C4D: the module's second byte, the scanner's state ($0280-$0282), the banner's name and its
    // clear request ($1B58 / $1B59), `$1BF7`, and the scanner's three finds ($1B32 / $1B34 / $1B36 = FFFF); 2C57-2C59
    // `LDA #04 / TRB $0294`. None of them keeps the field's value (a stale $1B58 would draw a place-name banner).
    w->wram[0x027D] = 0;
    w->wram[0x0280] = w->wram[0x0281] = w->wram[0x0282] = 0;
    w->wram[0x1B58] = w->wram[0x1B59] = 0;
    w->wram[0x1BF7] = 0;
    memset(w->wram + 0x1B32, 0xFF, 6);
    w->wram[0x0294] &= (uint8_t)~0x04;
    // 2C3B-2C41 `STZ $02B1 / $02B2 / $02B3`: the lead's and the two followers' idle counters (the fidget at $F0,
    // C2/35BD / C2/3C97 / 3CB7) start from zero on every world load, not from what the field left there.
    w->wram[0x02B1] = w->wram[0x02B2] = w->wram[0x02B3] = 0;
    // C2/0471: `LDX #0B30 / STX $4E / LDY #0040 / REP #20 / STZ $0000,X / TXA / CLC / ADC #0040 / TAX / DEY / BNE` -- the
    // CLASS WORD of each of the 64 blocks, nothing else: the other 62 bytes of a block keep what the field's object page
    // held there until an allocation writes them, and the field finds them again when it comes back. MEASURED, the rule's
    // cartridge, playthrough leg 84: `$1608` / `$160A` (the facing of two objects of loc 028 that no script turns) read 01
    // from the leg's start through the 1F0 visit of f1209-f2699 and after it; the port zeroed the whole area at the
    // world's entry and the two stood facing up for the rest of the leg (281 px on its end picture).
    for (int ob = OWOBJ_BASE; ob < OWOBJ_END; ob += OWOBJ_STRIDE) { w->wram[ob] = 0; w->wram[ob + 1] = 0; }
    // The bootstrap object, C2/2C8B `LDX #0400 / LDA #7F / JMP C2/04D9` -> C2/048A with `$4E` = 0B30 (C2/0474): the class
    // word, `STZ $0003,X` (16-bit) and `STZ $0002,X`, then the MVN of the parent's +05..+3F -- block $0B30's, i.e. the
    // field's bytes $0B35-$0B6F -- and C2/04EB-04F7's pc, bank and `STZ $000A,X`. Every other object descends from it.
    uint8_t* B0 = w->wram + 0x0C30;                  // C2/048A's scan starts at $0C30, not $0B30
    w->wram[0x4E] = 0x30; w->wram[0x4F] = 0x0B;
    B0[0] = (uint8_t)(OWOBJ_CLASS_VM & 0xFF); B0[1] = (uint8_t)(OWOBJ_CLASS_VM >> 8);
    B0[2] = 0; B0[3] = 0; B0[4] = 0;
    memmove(B0 + 5, w->wram + OWOBJ_BASE + 5, 0x3B);
    B0[OWOBJ_PC] = 0x00; B0[OWOBJ_PC + 1] = 0x04; B0[OWOBJ_PC + 2] = 0x7F; B0[OWOBJ_WAIT] = 0;
  } else {
    memcpy(w->wram + OWOBJ_BASE, w->objSnap, 0x1000);
  }
  if (w->haveCmath) memcpy(w->wram + 0x0045, w->cmath, 5);   // the load script's $2131/$2132 setup
}

// New-game intro overlay: replaces the restored base (interactive) object blocks with the intro cutscene's seed (the
// flock and fair spawner master, block $0B30 pc=06CD). Called only from the --newgame 496-pan entry, after
// worldEnterAt. The two ROM loaders (intro 7F:046F, interactive 7F:044B) build different object sets; the ambient VM
// runs whatever was loaded.
void worldOverlayIntroSeed(World* w) {
  if (w->haveIntroSnap) memcpy(w->wram + OWOBJ_BASE, w->introSnap, 0x1000);
  // ...and the fade those blocks are in the middle of. The capture instant (start_scene.state) has world 0's `29 06`
  // fade-in object live -- block $0C30, class $2105, state 2, +3 = 03, rate 06 -- with `$1C = 00`, `$1D = 03` and the
  // mutex `$1BF6 = 01`; those three bytes sit outside the block span, so they are seeded from the same instant.
  if (w->haveIntroSnap) { w->wram[0x1C] = 0x00; w->wram[0x1D] = 0x03; w->wram[0x1BF6] = 0x01; }
}

int g_owNoMarker = 0;     // hide the player marker during the intro pan (the ROM moves/hides it)

// Ambient OBJ sprites (coastal boats, gulls): OBJ priority 3 (OAM attr bits 5-4: boat +0F=0xB4, gull +0F=0xBA), so in
// mode 1 with BG3 priority they draw above the BG1/BG2 priority-1 foreground and under the BG3 clouds. worldCompose
// calls this after the foreground overlay (the player marker is OBJ priority 2 and stays under it).
static void worldDrawAmbientSprites(World* w, uint8_t* fb) {
  // the coastal boats: script at 0E04, +0F=0xB4, parked with zero velocity, bobbing through the anim sub-VM
  // (the zero-velocity gate also excludes a +0F=0xB4 fair balloon, palette 2, which rises).
  if (w->boatN)
    for (int b = OWOBJ_BASE; b < OWOBJ_END; b += OWOBJ_STRIDE) {
      const uint8_t* B = w->wram + b;
      if ((B[0] | (B[1] << 8)) != OWOBJ_CLASS_VM) continue;
      if (B[OWOBJ_ATTR] != 0xB4) continue;                              // 0xB4 = the boat's OBJ attribute byte
      // The draw list is the visibility gate (C2/0C4D -> op 4 `JSR C2/0B53` enqueue -> C2/0CEA drain): an object
      // whose anim sub-VM did not run this frame (a script parked on op 0x38, the wait without the C2/0E1D tick)
      // emits no OAM, whatever its +0B pointer says. See CtWorldDrawListReset in world.c.
      if (!CtWorldObjShown(b)) continue;
      // The ferry boat is +0F=0xB4 too but moves (its sail script 0940-09D5): draw it as a boat. Other moving 0xB4
      // objects (a rising fair balloon) are skipped here.
      uint16_t bpc = (uint16_t)(B[OWOBJ_PC] | (B[OWOBJ_PC + 1] << 8));
      int isFerry = (bpc >= 0x0940 && bpc <= 0x09E0);
      if (!isFerry && (B[OWOBJ_VELXF] | B[OWOBJ_VELXF + 1] | B[OWOBJ_VELXI] | B[OWOBJ_VELXI + 1] |
                       B[OWOBJ_VELYF] | B[OWOBJ_VELYF + 1] | B[OWOBJ_VELYI] | B[OWOBJ_VELYI + 1])) continue;
      int bx = (((B[OWOBJ_XPOS] | (B[OWOBJ_XPOS + 1] << 8)) - w->cam.bg1h + 768) % 1536 + 1536) % 1536 - 768;
      int by = (((B[OWOBJ_YPOS] | (B[OWOBJ_YPOS + 1] << 8)) - w->cam.bg1v + 512) % 1024 + 1024) % 1024 - 512;
      int fi = (B[OWOBJ_ANIMCTR] / 12) % (w->boatN ? w->boatN : 1);       // bob: advance a frame every 12 ticks = the ROM anim dwell ($0C at C3/F0F6)
      const uint8_t* px = w->boat[fi].px;
      int sw = w->boat[fi].w, sh = w->boat[fi].h;
      int x0 = bx + w->boat[fi].ox, y0 = by + w->boat[fi].oy;
      for (int y = 0; y < sh; y++)
        for (int x = 0; x < sw; x++) {
          if (!px[(y * sw + x) * 4 + 3]) continue;
          int vx = x0 + x, vy = y0 + y;
          if (vx < 0 || vx >= CAMW || vy < 0 || vy >= CAMH) continue;
          memcpy(fb + ((size_t)vy * CAMW + vx) * 3, px + (y * sw + x) * 4, 3);
        }
    }
  // gulls: $0F63 objects with a live velocity, except the fair balloons (+0F high nibble 0xB0, low nibble 0/2/4/6 =
  // OBJ palette), which rise too; the gull is +0F=0xBA.
  if (w->birdN)
    for (int b = OWOBJ_BASE; b < OWOBJ_END; b += OWOBJ_STRIDE) {
      const uint8_t* B = w->wram + b;
      if ((B[0] | (B[1] << 8)) != OWOBJ_CLASS_VM) continue;
      if (!B[OWOBJ_ATTR]) continue;                                      // +0F = OBJ attr; 0 = no sprite (invisible)
      if (!CtWorldObjShown(b)) continue;                                 // the draw-list gate (see the boat loop)
      if ((B[OWOBJ_ATTR] & 0xF0) == 0xB0 && (B[OWOBJ_ATTR] & 0x0F) <= 6) continue;  // a fair balloon (+0F 0xB0|pal*2), not a
                                                                   // gull (+0F 0xBA, low nibble 0x0A > 6)
      if (!(B[OWOBJ_VELXF] | B[OWOBJ_VELXF + 1] | B[OWOBJ_VELXI] | B[OWOBJ_VELXI + 1] |
            B[OWOBJ_VELYF] | B[OWOBJ_VELYF + 1] | B[OWOBJ_VELYI] | B[OWOBJ_VELYI + 1]))
        continue;                                                 // velocity 0 = not a flier
      int bx = (((B[OWOBJ_XPOS] | (B[OWOBJ_XPOS + 1] << 8)) - w->cam.bg1h + 768) % 1536 + 1536) % 1536 - 768;   // centered wrap
      int by = (((B[OWOBJ_YPOS] | (B[OWOBJ_YPOS + 1] << 8)) - w->cam.bg1v + 512) % 1024 + 1024) % 1024 - 512;   // [-768,768)/[-512,512):
      // a sprite just off the left/top edge draws at negative x/y instead of wrapping to the far edge, so it does not
      // flicker at the boundary (the boat loop does the same).
      // Frame: the tile the anim sub-VM's current op-4 descriptor names, mapped to its atlas slot by ow_gullmap.h
      // (derived by pixel identity). The ROM's cadence, 1CA(4) -> 1CC(6) -> 1CA(4) -> 1CE(6) with a 30-tick glide hold
      // every third mid (C3:E6A2), comes from the sub-VM's dwell.
      // Note: the velocity test lets every moving $0F63 object in, but the ROM decodes each object's own descriptor
      // (C2/0D08). Only a one-piece frame whose tile is in the gull map is drawn here, so world 2's walkers are not
      // drawn as gulls. An object on the draw list is parked on an op-4 frame, so the descriptor exists.
      int fi = -1;
      { int gdx0, gdy0, gnm0, gfl0;
        if (CtWorldAnimFrame(B, &gdx0, &gdy0, &gnm0, &gfl0) == 1)
          for (int m = 0; m < CT_OWGULLMAP_N; m++)
            if (ctOwGullMap[m].name == gnm0) { fi = ctOwGullMap[m].slot; break; } }
      if (fi < 0) continue;
      if (fi >= w->birdN) fi = 0;
      const uint8_t* px = w->bird[fi].px;
      int sw = w->bird[fi].w, sh = w->bird[fi].h;
      // Anchor: the ROM adds the current frame descriptor's signed dX/dY to the position (C2/0D82-0DB2, decoded by
      // CtWorldAnimFrame). The captured atlas carries a flat (-8,-8) instead of the per-frame offsets, so the
      // one-piece case is re-anchored; the boat's capture already applied its pieces' offsets.
      int gdx, gdy, gname, gflip;
      int gpieces = CtWorldAnimFrame(B, &gdx, &gdy, &gname, &gflip);
      int x0 = bx + ((gpieces == 1) ? gdx : w->bird[fi].ox);
      int y0 = by + ((gpieces == 1) ? gdy : w->bird[fi].oy);
      for (int y = 0; y < sh; y++)
        for (int x = 0; x < sw; x++) {
          if (!px[(y * sw + x) * 4 + 3]) continue;
          int vx = x0 + x, vy = y0 + y;
          if (vx < 0 || vx >= CAMW || vy < 0 || vy >= CAMH) continue;
          memcpy(fb + ((size_t)vy * CAMW + vx) * 3, px + (y * sw + x) * 4, 3);
        }
    }
  // Leene's Square fair balloons (CT_ASSET_WORLDSPR id 3; OBJ priority 3, +0F=0xB0|pal*2). The class is the anim
  // sub-script pointer +0B/+0C that op 0x30 sets from C3/E000: bunch = 0xE7B6/0xE7BA (char $0A, 16x16, coloured by
  // the +0F nibble); explosion = 0xE671..0xE685 (the booth pop, 16x16, pal 1, chars $00-$08 by frame). Both frame
  // sets come from tools/owbpal0.py on the settled fair state (the boat overwrites the explosion chars in the pan).
  if (w->balloonN)
    for (int b = OWOBJ_BASE; b < OWOBJ_END; b += OWOBJ_STRIDE) {
      const uint8_t* B = w->wram + b;
      if ((B[0] | (B[1] << 8)) != OWOBJ_CLASS_VM) continue;
      if (!((B[OWOBJ_ATTR] & 0xF0) == 0xB0 && (B[OWOBJ_ATTR] & 0x0F) >= 2 && (B[OWOBJ_ATTR] & 0x0F) <= 6)) continue;  // a drawn fair
      // balloon: +0F low nibble 2/4/6 = pal 1/2/3 (red/blue/yellow). Low nibble 0 is the spawner master, a controller
      // that draws nothing; the gull (+0F=0xBA) is excluded too.
      if ((B[OWOBJ_PC] | (B[OWOBJ_PC + 1] << 8)) == 0x0E04) continue;              // not the coastal boat (+0F=0xB4 too, zero-vel)
      if (!CtWorldObjShown(b)) continue;                                 // the draw-list gate (see the boat loop)
      uint16_t anim = B[OWOBJ_ANIM] | (B[OWOBJ_ANIM + 1] << 8);  // op-0x30 anim ptr = the class discriminator
      int pal = (B[OWOBJ_ATTR] & 0x0F) >> 1;                          // +0F nibble 2/4/6 -> palette 1/2/3 (red/blue/yellow)
      int isExpl = (anim >= 0xE671 && anim <= 0xE685);          // booth pop (C3/E000: $00..$08 frames)
      int isBunch = (anim == 0xE7B6 || anim == 0xE7BA);         // rising bunch (char $0A)
      if (!isExpl && !isBunch) continue;                        // render-class gate: the +0F=0xB0|pal*2 attribute is
      // shared by non-fair static objects in the interactive seed (e.g. block 0CB0 anim=0xFA71), so the op 0x30 anim
      // pointer must be a bunch or explosion class (C3/E000).
      int wantTile;
      if (isExpl) {                                              // explosion/pop: char $00,$02,$04,$06,$08
        int fr = (anim - 0xE671) >> 2; if (fr > 4) fr = 4;
        wantTile = fr * 2; pal = 1;                              // (the captured explosion strip is pal1)
      } else {                                                   // bunch (0xE7B6/0xE7BA)
        wantTile = 0x0A;                                         // (E6A2.. is the gull flap, excluded above by +0F=BA)
      }
      int fi = -1;
      for (int k = 0; k < w->balloonN; k++) if (w->balloon[k].tile == wantTile && w->balloon[k].pal == pal) { fi = k; break; }
      if (fi < 0) for (int k = 0; k < w->balloonN; k++) if (w->balloon[k].tile == wantTile) { fi = k; break; }  // any pal
      if (fi < 0) continue;
      int bx = (((B[OWOBJ_XPOS] | (B[OWOBJ_XPOS + 1] << 8)) - w->cam.bg1h + 768) % 1536 + 1536) % 1536 - 768;   // centered wrap
      int by = (((B[OWOBJ_YPOS] | (B[OWOBJ_YPOS + 1] << 8)) - w->cam.bg1v + 512) % 1024 + 1024) % 1024 - 512;   // [-768,768)/[-512,512)
      const uint8_t* px = w->balloon[fi].px;
      int sw = w->balloon[fi].w, sh = w->balloon[fi].h;
      int x0 = bx + w->balloon[fi].ox, y0 = by + w->balloon[fi].oy;
      for (int y = 0; y < sh; y++)
        for (int x = 0; x < sw; x++) {
          if (!px[(y * sw + x) * 4 + 3]) continue;
          int vx = x0 + x, vy = y0 + y;
          if (vx < 0 || vx >= CAMW || vy < 0 || vy >= CAMH) continue;
          memcpy(fb + ((size_t)vy * CAMW + vx) * 3, px + (y * sw + x) * 4, 3);
        }
    }
}

// PPU-style compose of the camera view from the streamed tilemaps (BG2 under BG1) + the
// player marker + a banner strip when standing on a location entry.
// ---- The OBJ layer: snes/ppu.c's ppu_evaluateSprites over the OAM the raster shows ----
// The sprites are what C2/0CEA put in the OAM shadow (world.c CtWorldOamBuild) one frame earlier, drawn from the VRAM the
// loader filled (worldLoadObjFromRom) with OBSEL $60 (C2/0048: 16x16 / 32x32, name tables at VRAM words $0000 and
// $1000). The PPU's evaluation, transliterated: sprites in OAM order until 32 are in range, then walked backwards
// fetching at most 34 tile slivers, so the lowest index ends up in front; one pixel and one priority per column.
// Row phase: an OAM y of N first shows on fb row N (the BG's extra line is OW_BG_VLINE's, above).
// The era placard in the widescreen: the placard is an object at (8,192) in screen space, the view's bottom-left corner,
// so in a wider picture its OAM pieces (owPlacardFind) are drawn g_owPlacardDx further left. Nothing else moves.
int g_owPlacardDx, g_owPlacardN, g_owPlacardName[8];
static int owPlacardEntry(const uint8_t* o, int i) {
  if (!g_owPlacardDx || !g_owPlacardN) return 0;
  int y = o[i * 4 + 1], nm = (o[i * 4 + 2] | (o[i * 4 + 3] << 8)) & 0x1FF;
  if (y < 184 || y > 200) return 0;
  for (int k = 0; k < g_owPlacardN; k++) if (g_owPlacardName[k] == nm) return 1;
  return 0;
}
// `W` columns with the 256-wide view at `X0` (the widescreen's sides: an OAM X from 256 up to the right side's end is to the
// right of the view, not 512 to its left); `oi` (if any) gets each pixel's OAM index.
static void worldObjLinePieces(const World* w, int y, uint8_t* pix, uint8_t* pri, int16_t* oi, int W, int X0);
// OBSEL ($2101) as the world last wrote it: $60 on every world (16 / 32 pixel sprites from VRAM word 0, C2/6AB8), $03 inside
// the time gauge (8 / 16 from word $6000, C2/6A41).
static uint8_t g_owObsel = 0x60;
static void worldObjLine(const World* w, int y, uint8_t* pix, uint8_t* pri, uint8_t* oi, int W, int X0) {
  static const int kSizes[8][2] = { { 8, 16 }, { 8, 32 }, { 8, 64 }, { 16, 32 }, { 16, 64 }, { 32, 64 }, { 16, 32 }, { 16, 32 } };
  const int* sizes = kSizes[(g_owObsel >> 5) & 7];             // ppu.c spriteSizes
  const uint8_t* o = w->oamShow;
  memset(pix, 0, (size_t)W);
  int line = y, found[32], nf = 0, tiles = 0;
  for (int i = 0; i < 128; i++) {
    int hi = (o[0x200 + (i >> 2)] >> ((i & 3) * 2)) & 3;
    int size = sizes[(hi >> 1) & 1];
    uint8_t row = (uint8_t)(line - o[i * 4 + 1]);
    if (row >= size) continue;
    int x = o[i * 4] | ((hi & 1) << 8);
    if (x > 255 && !(X0 > 0 && x < W - X0 + 32)) x -= 512;
    if (owPlacardEntry(o, i)) x += g_owPlacardDx;
    if (x + X0 <= -size) continue;
    if (++nf > 32) { nf = 32; break; }
    found[nf - 1] = i;
  }
  for (int k = nf; k > 0; k--) {
    int i = found[k - 1];
    int hi = (o[0x200 + (i >> 2)] >> ((i & 3) * 2)) & 3;
    int size = sizes[(hi >> 1) & 1];
    uint8_t row = (uint8_t)(line - o[i * 4 + 1]);
    int x = o[i * 4] | ((hi & 1) << 8);
    if (x > 255 && !(X0 > 0 && x < W - X0 + 32)) x -= 512;
    if (owPlacardEntry(o, i)) x += g_owPlacardDx;
    uint16_t word = (uint16_t)(o[i * 4 + 2] | (o[i * 4 + 3] << 8));
    int tile = word & 0xFF, palette = (word & 0x0E00) >> 9, prio = (word & 0x3000) >> 12, hflip = (word & 0x4000) != 0;
    if (word & 0x8000) row = (uint8_t)(size - 1 - row);
    for (int col = 0; col < size; col += 8) {
      if (!(col + x + X0 > -8 && col + x + X0 < W)) continue;
      if (++tiles > 34) break;
      int usedCol = hflip ? size - 1 - col : col;
      uint8_t usedTile = (uint8_t)((((tile >> 4) + (row / 8)) << 4) | (((tile & 0xF) + (usedCol / 8)) & 0xF));
      unsigned objAdr = ((unsigned)(g_owObsel & 7) << 13) + ((word & 0x100) ? (((unsigned)((g_owObsel >> 3) & 3) + 1) << 12) : 0u);
      unsigned w1 = (objAdr + usedTile * 16u + (row & 7u)) & 0x7FFF, w2 = (objAdr + usedTile * 16u + 8u + (row & 7u)) & 0x7FFF;
      uint16_t plane1 = (uint16_t)(w->vram[w1 * 2] | (w->vram[w1 * 2 + 1] << 8));
      uint16_t plane2 = (uint16_t)(w->vram[w2 * 2] | (w->vram[w2 * 2 + 1] << 8));
      for (int px = 0; px < 8; px++) {
        int shift = hflip ? px : 7 - px;
        int v = ((plane1 >> shift) & 1) | (((plane1 >> (8 + shift)) & 1) << 1) |
                (((plane2 >> shift) & 1) << 2) | (((plane2 >> (8 + shift)) & 1) << 3);
        int sc = col + x + X0 + px;
        if (v && sc >= 0 && sc < W) { pix[sc] = (uint8_t)(0x80 + 16 * palette + v); pri[sc] = (uint8_t)prio; if (oi) oi[sc] = (uint8_t)i; }
      }
    }
  }
}

// The widescreen's OBJ layer: the build's own pieces with no X cut (CtWorldOamWide), drawn as the PPU would at their X --
// the first piece in front -- with no 32-sprite / 34-sliver line limit (they are the view's; its middle is the view's own
// OAM, composed apart). `oi` gets the piece's index in w->wideShow.
static void worldObjLinePieces(const World* w, int y, uint8_t* pix, uint8_t* pri, int16_t* oi, int W, int X0) {
  static const int sizes[2] = { 16, 32 };
  memset(pix, 0, (size_t)W);
  for (int k = w->wideShowN - 1; k >= 0; k--) {
    const CtWorldPiece* P = &w->wideShow[k];
    int size = sizes[P->size & 1];
    int row = y - P->y; if (row < 0 || row >= size) continue;
    int x = P->x;
    if (g_owPlacardDx && g_owPlacardN && P->y >= 184 && P->y <= 200)
      for (int q = 0; q < g_owPlacardN; q++) if (g_owPlacardName[q] == (P->word & 0x1FF)) { x += g_owPlacardDx; break; }
    if (x + X0 <= -size || x + X0 >= W) continue;
    uint16_t word = P->word;
    int tile = word & 0xFF, palette = (word & 0x0E00) >> 9, prio = (word & 0x3000) >> 12, hflip = (word & 0x4000) != 0;
    if (word & 0x8000) row = size - 1 - row;
    for (int col = 0; col < size; col += 8) {
      int usedCol = hflip ? size - 1 - col : col;
      uint8_t usedTile = (uint8_t)((((tile >> 4) + (row / 8)) << 4) | (((tile & 0xF) + (usedCol / 8)) & 0xF));
      unsigned objAdr = ((unsigned)(g_owObsel & 7) << 13) + ((word & 0x100) ? (((unsigned)((g_owObsel >> 3) & 3) + 1) << 12) : 0u);
      unsigned w1 = (objAdr + usedTile * 16u + (row & 7u)) & 0x7FFF, w2 = (objAdr + usedTile * 16u + 8u + (row & 7u)) & 0x7FFF;
      uint16_t plane1 = (uint16_t)(w->vram[w1 * 2] | (w->vram[w1 * 2 + 1] << 8));
      uint16_t plane2 = (uint16_t)(w->vram[w2 * 2] | (w->vram[w2 * 2 + 1] << 8));
      for (int px = 0; px < 8; px++) {
        int shift = hflip ? px : 7 - px;
        int v = ((plane1 >> shift) & 1) | (((plane1 >> (8 + shift)) & 1) << 1) |
                (((plane2 >> shift) & 1) << 2) | (((plane2 >> (8 + shift)) & 1) << 3);
        int sc = col + x + X0 + px;
        if (v && sc >= 0 && sc < W) { pix[sc] = (uint8_t)(0x80 + 16 * palette + v); pri[sc] = (uint8_t)prio; if (oi) oi[sc] = (int16_t)k; }
      }
    }
  }
}

// ---- the overworld's WINDOW 1 (op 4E -> $C6:E241, field_window_wipe.md sec. 6) --------------------------------------------
// HDMA channel 2 (DMAP $40 = indirect, one byte a line, B-bus $2127 = WH1, window 1's right edge; enabled through the
// HDMAEN shadow $004A bit 2) walks the table at $7E:8A42: `F0 <p1> F0 <p2> 00` -- 112 lines from p1, 112 from p2 (bank
// $7E), then the register holds. p1/p2 are the entries the NMI's C2/02C2 copied from $8A25/$8A27. Window 1's left edge is
// WH0 = the shadow $003B (C2/025F `LDA $3B / STA $2126`). Returns the window's [l, r] on `line` (1..224) and 1, or 0.
static int owHdmaWordAt(const uint8_t* wram, uint8_t en, uint8_t bbad, int line, uint16_t* out);
int owWin1Line(const uint8_t* wram, int en, int wh0, int wh1, int line, int* l, int* r) {
  if (!wram) return 0;
  // (A channel feeding WH0 / WH1 as a pair -- $C6:E448's channel 1, DMAP 41 over $2126: both edges from its entry line - 1.)
  { uint16_t v; if ((en & 0x02) && owHdmaWordAt(wram, (uint8_t)(en & 0x02), 0x26, line - 1 < 0 ? 0 : line - 1, &v)) { *l = v & 0xFF; *r = v >> 8; return 1; } }
  uint8_t dm, bb; uint16_t tb;                                     // (channel 2 may be another effect's: C2/7C97's BG2VOFS)
  if (!(en & 0x04) || (CtWorldHdmaGet(2, &dm, &bb, &tb) && bb != 0x27)) { *l = wh0; *r = wh1; return 1; }   // off: the pushed edges
  int i = line - 1; if (i < 0) i = 0; if (i > 223) i = 223;
  unsigned p = (i < 112) ? (unsigned)(wram[0x8A43] | (wram[0x8A44] << 8)) + (unsigned)i
                         : (unsigned)(wram[0x8A46] | (wram[0x8A47] << 8)) + (unsigned)(i - 112);
  *l = wh0; *r = wram[p & 0xFFFF];
  return 1;
}
// The main screen inside window 1, after the whole composite (`sub` = the picture before the clouds pass, i.e. the sub
// screen: BG1 + BG2 + OBJ, TS = $13, unmasked, TSW = $44 = 0). W12SEL $38 / W34SEL $39 / WOBJSEL $3A name the layers in
// window 1, TMW $43 the layers the main screen masks. The pass evaluates the 1F5 leg's set (enables 1F, TMW = 13: BG1,
// BG2 and OBJ masked, BG3 not): inside the window the main screen is BG3 where it is opaque, mathed with the sub screen
// as CGADSUB says, else the backdrop (CGRAM 0, no math). Another set of enables is reported once and drawn the same way.
// The widescreen (g_owWide): a window that only hides the view's left edge (the columns the streaming rewrites, under
// 8 px from column 0, as the flyover's `0..0`) is not drawn; a window that reaches the view's edge as a wipe does
// carries on into that side.
int g_owWide;

// An indirect HDMA channel's value on a line (the Black Omen's wave on BG2, C2/7C56 / 7C97): the channel HDMAEN `en` holds
// whose B-bus target is `bbad`, its table walked from the frame's top -- `n ptr` records, n = 1..80 lines with one transfer
// (80 = 128), 81..FF = n - 80 lines with one unit a line (two bytes for DMAP mode 2, the write-twice scroll registers), 0 =
// the end, after which the register holds. Screen row y is table line y + OW_HDMA_LINE = y, as for window 1 (owWin1Line);
// tools/ow_wave_cmp.py (world 1F5) and tools/epoch_board_cmp.py --omen check it. Both waves move a line a frame, so a
// one-line index error looks like a one-frame picture lag. (Mode 7's matrix has its own, OW_M7_LINE.)
#define OW_HDMA_LINE 0
// Mode 7 (the gauge, the world map): the screen Y of the formula is y + 1 (screen row y is line y + 1), from the pictures
// of ow-epoch-gauge and the map checks.
#define OW_M7_LINE 1
// ...but a matrix TABLE's entry for screen row y is y, as every other HDMA table's: the oracle's PPU (snes/snes.c) inits
// HDMA at line 0 with no transfer (dma_initHdma), and the transfer a line makes at H 1104 is what the next line renders
// with (ppu_runLine at H 512 of lines 1..224) -- so line s, screen row s - 1, shows table unit s - 1. MEASURED on the rule's
// cartridge, playthrough leg 109 (the time gauge, f8584-f8640): with entry y + 1 the swirl stood a line -- a pass, since
// it moves a line a frame -- ahead of the palette the same NMI uploads, and every twelfth picture (a palette cycle's step)
// was the cartridge's geometry under the other palette (33000 px); with entry y every picture is the cartridge's.
#define OW_M7_HDMA_LINE 0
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
// The fixed colour on a line: a channel aimed at $2132 rewrites the components its byte's bits 5 / 6 / 7 name (red / green /
// blue), the others standing as the line before left them -- the Blackbird's dawn on 1F4, C6/E170's ramp on channel 2.
static inline void owFixLine(const uint8_t* wr, uint8_t en, int y, int fix[3]) {
  uint16_t v;
  if (!en || !wr || !owHdmaWordAt(wr, en, 0x32, y + OW_HDMA_LINE, &v)) return;
  if (v & 0x20) fix[0] = v & 0x1F;
  if (v & 0x40) fix[1] = v & 0x1F;
  if (v & 0x80) fix[2] = v & 0x1F;
}
// The colour window on line y, column x of the view: WOBJSEL $3A bit 5 window 1 (bit 4 inverts), bit 7 window 2 (bit 6), WOBJLOG
// $40 bits 2-3 the join of both (0 OR, 1 AND, 2 XOR, 3 XNOR); window 1's edges owWin1Line's, window 2's the pushed $3D / $3E.
static inline const uint8_t* owZp(const uint8_t* wr);     // (below: the direct page as the NMI pushed it)
// `wr` = the WRAM (the HDMA tables the channels read during the frame), `zp` = the direct page the NMI pushed (owZp).
static int owColorWin(const uint8_t* wr, const uint8_t* zp, uint8_t en, uint8_t wh0, uint8_t wh1, int y, int x) {
  const int sel = zp[0x3A], lg = (zp[0x40] >> 2) & 3, e1 = sel & 0x20, e2 = sel & 0x80;
  if (!e1 && !e2) return 0;
  int in1 = 0, in2 = 0;
  if (e1) { int l = wh0, r = wh1; owWin1Line(wr, en, wh0, wh1, y + 1, &l, &r); in1 = (x >= l && x <= r) ^ ((sel & 0x10) != 0); }
  if (e2) { int l = zp[0x3D], r = zp[0x3E]; uint16_t v;
            if ((en & 0x04) && owHdmaWordAt(wr, (uint8_t)(en & 0x04), 0x28, y, &v)) { l = v & 0xFF; r = v >> 8; }   // ($C6:E470's)
            in2 = (x >= l && x <= r) ^ ((sel & 0x40) != 0); }
  if (!e2) return in1;
  if (!e1) return in2;
  return lg == 0 ? (in1 | in2) : lg == 1 ? (in1 & in2) : lg == 2 ? (in1 ^ in2) : !(in1 ^ in2);
}
static void owWindow1Pass(World* w, uint8_t* fb, const uint8_t* sub, int W, int X0) {
  const uint8_t* wram = w->wram, *zp = owZp(w->wram);              // (the NMI's shadows: the last pass's)
  int l = 0, r = 0;
  uint8_t en = 0, wh0 = 0, wh1 = 0; CtWorldNmiLatch(&en, &wh0, &wh1);   // HDMAEN / WH0 / WH1 as the NMI pushed them
  { static int tr = -1; if (tr < 0) tr = getenv("CT_OWWINTRACE") ? 1 : 0;   // CT_OWWINTRACE=1: the pass's inputs, every frame
    if (tr) { int l1 = 0, r1 = 0; int on = wram ? owWin1Line(wram, en, wh0, wh1, 1, &l1, &r1) : 0;
      printf("owwin: en=%02X wh0=%d wh1=%d $38=%02X $39=%02X $3A=%02X $43=%02X $4A=%02X line1=%d..%d $8A43=%02X%02X\n", en, wh0, wh1,
             wram ? wram[0x38] : 0, wram ? wram[0x39] : 0, wram ? wram[0x3A] : 0, wram ? wram[0x43] : 0, wram ? wram[0x4A] : 0, on ? l1 : -1, on ? r1 : -1,
             wram ? wram[0x8A44] : 0, wram ? wram[0x8A43] : 0); } }
  if (!wram || !owWin1Line(wram, en, wh0, wh1, 1, &l, &r)) return;
  const int w12 = zp[0x0038], w34 = zp[0x0039], wobj = zp[0x003A], tmw = zp[0x0043];
  const int mBg1 = (w12 & 0x02) && (tmw & 0x01), mBg2 = (w12 & 0x20) && (tmw & 0x02);
  const int mBg3 = (w34 & 0x02) && (tmw & 0x04), mObj = (wobj & 0x02) && (tmw & 0x10);
  if (!(mBg1 || mBg2 || mBg3 || mObj)) return;
  { static int said = 0;
    if (!(mBg1 && mBg2 && mObj && !mBg3) && !said) { said = 1;
      fprintf(stderr, "owwindow: W12SEL=%02X W34SEL=%02X WOBJSEL=%02X TMW=%02X -- not the measured 1F/13 set; drawn as BG3-over-backdrop\n", w12, w34, wobj, tmw); } }
  const int cgadsub = zp[0x0046], cgwsel = zp[0x0045];
  const int mathBg3 = (cgadsub & 0x04) != 0, mathHalf = (cgadsub & 0x40) != 0, mathSub = (cgadsub & 0x80) != 0;
  const int mathFix = !(cgwsel & 0x02);
  const CtWorldCam* cs = w->haveShow ? &w->camShow : &w->cam;
  for (int y = 0; y < CAMH; y++) {
    if (!owWin1Line(wram, en, wh0, wh1, y + 1, &l, &r) || l > r) continue;
    if (g_owWide && l <= 0 && r < 8) continue;
    // The widescreen: a window over the backdrop (nothing inside it but CGRAM 0, as the flyover's) is recorded and drawn
    // across the whole width at the assembly, scaled as the field's curtain is; neither pass draws it.
    if (g_owWide && !(w->haveBg3 && (zp[0x0041] & 0x04) && !mBg3)) {
      g_wipeOn[y] = 1; g_wipeL[y] = (int16_t)l; g_wipeR[y] = (int16_t)r; memcpy(g_wipeBd, w->pal[0], 3);
      continue;
    }
    if (r >= CAMW) r = X0 > 0 ? W - X0 - 1 : CAMW - 1;
    if (X0 > 0 && l <= 0) l = -X0;
    uint8_t* dst = fb + ((size_t)y * W + X0) * 3; const uint8_t* sb = sub + ((size_t)y * W + X0) * 3;
    for (int x = l; x <= r; x++) {
      if (g_mot && x + X0 >= 0 && x + X0 < W) g_mot->own[y * W + x + X0] = CT_MOT_FIXED;   // (a window: screen-fixed)
      int pr = 0, pb3 = 0; uint8_t v3 = 0;
      if (!mBg3 && w->haveBg3 && (zp[0x0041] & 0x04)) v3 = worldBg3Px(w, owBg3HLine(cs, &w->cam, y) + x, cs->bg3v + y + OW_BG_VLINE, &pr, &pb3);
      if (v3) {
        for (int ch = 0; ch < 3; ch++) {
          int m5 = w->pal[pb3 + v3][ch] >> 3, o5 = m5;
          if (mathBg3 && !mathFix) { int s5 = sb[x * 3 + ch] >> 3; o5 = mathSub ? m5 - s5 : m5 + s5; if (mathHalf) o5 >>= 1; }
          if (o5 > 31) o5 = 31; if (o5 < 0) o5 = 0;
          dst[x * 3 + ch] = (uint8_t)((o5 << 3) | (o5 >> 2));
        }
      } else { dst[x * 3] = w->pal[0][0]; dst[x * 3 + 1] = w->pal[0][1]; dst[x * 3 + 2] = w->pal[0][2]; }
    }
  }
}

// The overworld's op 4E far call, native (wipe.h CtOwWindowObject) with the ROM the engine loaded.
int owWindowCallHook(uint8_t* ram128, uint32_t target) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  return CtOwWindowObject(rom, rl, ram128, target);
}

// The overworld's picture, `W` columns wide with the SNES's 256-wide view at `X0` (the widescreen: settings.h; 256 / 0 is the
// view alone) from the tilemaps `stm` -- the streamed ones the ROM keeps (the view), or a picture-only build around the
// camera (CtWorldTilemapView: the streamed ring holds the far side of the world past a few columns). A wide pass changes
// no state (the lead's one-frame pose pipeline is the view's). While g_mot is set every pixel's owner is recorded
// (motion.h): the BG layers at their scroll, the clouds at theirs, each OAM entry by its index.
#define OW_WMAX 544

OwNat g_owNat[2];
OwNat* g_owNatRec;                        // (set while the frame's picture is composed: its OBJ layer is recorded)

// The sub screen, when it is not "the main screen under BG3" (TS's BG1/BG2/OBJ differ from TM's): the layers $0042 names, in
// mode 1's order (BG1p1 > BG2p1 > OBJ2 > BG1p0 > BG2p0 > OBJ1/0; OBJ3 above both), BG2 on its HDMA lines, and where none is
// opaque the fixed colour ($2132 -- the sub screen's backdrop). The Black Omen's rising on 1F6 is that case: TM = 15, TS = 12,
// the silhouette on BG3 added (CGADSUB 04) to BG2's waved sea (C2:0632's `13 41 00 15 / 13 42 00 12`; --ppuregs / --hdma).
static uint8_t owSubScr[OW_WMAX * CAMH * 3];
// ...and where it is not its backdrop: ppu.c ppu_handlePixel adds the fixed colour there, never halved (`secondLayer != 5`).
static uint8_t owSubOpq[OW_WMAX * CAMH];
// The mosaic ($2106, the shadow `$1F` the NMI pushes: the size - 1 in the high nybble, BG1-BG4 in bits 0-3), ppu.c's: a layer
// it covers takes, for the pixel at screen column x, the one at x - x % size, and for scanline L the one at L - (L - start) %
// size -- start is 1 when the register was written in the vblank (ppu_handleFrameStart), so a screen row y takes y - y % size.
// The widescreen's columns count from the SNES screen's left edge (X0).
// Like every register the NMI pushes, the picture takes it from the shadows the last pass left (C2/01D5 `LDA $1F / STA
// $2106` runs before C2/051D's pass): g_owZpShow, the direct page as it stood before this frame's pass (latched with the camera).
uint8_t g_owZpShow[0x100]; int g_owZpHave = 0;
static inline const uint8_t* owZp(const uint8_t* wr) { return g_owZpHave ? g_owZpShow : wr; }
static inline int owMosaicSize(const uint8_t* wr) { return wr ? (owZp(wr)[0x1F] >> 4) + 1 : 1; }
static inline int owMosaicOn(const uint8_t* wr, int bg) { return wr && (owZp(wr)[0x1F] & (1 << bg)) && (owZp(wr)[0x1F] >> 4); }
static inline int owMosaicX(int x, int X0, int n) { int s = x - X0; return x - ((s % n) + n) % n; }
static void owComposeSub(const World* w, const CtWorldStream* stm, const CtWorldCam* cs, uint8_t hdmaEn, int W, int X0) {
  const uint8_t* wr = w->wram, *zp = wr ? owZp(wr) : NULL;          // (the NMI's shadows: the last pass's)
  const int mz = owMosaicSize(wr);
  const int tsub = zp ? zp[0x0042] : 0x13;
  int fix[3] = { zp ? (zp[0x0048] & 0x1F) : 0, zp ? (zp[0x0049] & 0x1F) : 0, zp ? (zp[0x0047] & 0x1F) : 0 };   // R, G, B
  uint8_t opix[OW_WMAX], opri[OW_WMAX], oidx[OW_WMAX];
  for (int y = 0; y < CAMH; y++) {
    uint16_t h2 = cs->bg2h, v2 = cs->bg2v, v1 = cs->bg1v, h1 = cs->bg1h, hv;
    owFixLine(wr, hdmaEn, y, fix);
    if (hdmaEn & 0x06) {
      if (owHdmaWordAt(wr, hdmaEn, 0x0D, y + OW_HDMA_LINE, &hv)) h1 = hv;
      if (owHdmaWordAt(wr, hdmaEn, 0x0F, y + OW_HDMA_LINE, &hv)) h2 = hv;
      if (owHdmaWordAt(wr, hdmaEn, 0x10, y + OW_HDMA_LINE, &hv)) v2 = hv;
    }
    if ((hdmaEn & 0x08) && owHdmaWordAt(wr, hdmaEn, 0x0E, y + OW_HDMA_LINE, &hv)) v1 = hv;
    if (tsub & 0x10) worldObjLine(w, y, opix, opri, oidx, W, X0); else memset(opix, 0, (size_t)W);
    uint8_t* d = owSubScr + (size_t)y * W * 3;
    for (int x = 0; x < W; x++) {
      int ci[2][2] = { { -1, -1 }, { -1, -1 } };                     // [bg][prio]
      for (int bg = 0; bg < 2; bg++) {
        if (!(tsub & (1 << bg))) continue;
        uint16_t hofs = bg == 0 ? h1 : h2, vofs = bg == 0 ? v1 : v2;
        const int mo = owMosaicOn(wr, bg);
        int wx = hofs + (mo ? owMosaicX(x, X0, mz) : x) - X0, wy = vofs + (mo ? y - y % mz : y) + OW_BG_VLINE;
        uint16_t chip = CtWorldStreamChip(stm, bg, wx, wy);
        int t = chip & 0x3FF, pb = ((chip >> 10) & 7) * 16, tx = wx & 7, ty = wy & 7;
        if (chip & 0x4000) tx = 7 - tx;
        if (chip & 0x8000) ty = 7 - ty;
        int bi = ((t + 512) * 32 + ty * 2) & 0xFFFF, k = 7 - tx;
        uint8_t v4 = (uint8_t)(((w->vram[bi] >> k) & 1) | (((w->vram[(bi + 1) & 0xFFFF] >> k) & 1) << 1) |
                               (((w->vram[(bi + 16) & 0xFFFF] >> k) & 1) << 2) | (((w->vram[(bi + 17) & 0xFFFF] >> k) & 1) << 3));
        if (v4) ci[bg][(chip & 0x2000) ? 1 : 0] = pb + v4;
      }
      // BG3 ($0042 bit 2) at its mode-1 places with the BG3 priority bit ($1E = 09; ppu.c layersPerMode[8]): its priority
      // tiles above everything, the others under everything. 1F7's record: TS = 04, the green grid added to BG1 / BG2.
      int c3[2] = { -1, -1 };
      if ((tsub & 0x04) && w->haveBg3) {
        const int mo3 = owMosaicOn(wr, 2); int pr, pb3;
        uint8_t v3 = worldBg3Px(w, owBg3HLine(cs, &w->cam, y) + (mo3 ? owMosaicX(x, X0, mz) : x) - X0, cs->bg3v + (mo3 ? y - y % mz : y) + OW_BG_VLINE, &pr, &pb3);
        if (v3) c3[pr ? 1 : 0] = pb3 + v3;
      }
      int o = opix[x] ? opri[x] : -1, c = -1;
      if (c3[1] >= 0) c = c3[1];
      else if (o == 3) c = opix[x];
      else if (ci[0][1] >= 0) c = ci[0][1];
      else if (ci[1][1] >= 0) c = ci[1][1];
      else if (o == 2) c = opix[x];
      else if (ci[0][0] >= 0) c = ci[0][0];
      else if (ci[1][0] >= 0) c = ci[1][0];
      else if (o >= 0) c = opix[x];
      else if (c3[0] >= 0) c = c3[0];
      owSubOpq[(size_t)y * W + x] = (uint8_t)(c >= 0);
      for (int ch = 0; ch < 3; ch++) d[x * 3 + ch] = c >= 0 ? w->pal[c][ch] : (uint8_t)((fix[ch] << 3) | (fix[ch] >> 2));
    }
  }
}
// The time gauge's picture (C2/6A34: BGMODE 7, ppu.c's mode 7). BG1 is the mode-7 plane: its map in VRAM's low bytes (128 x
// 128), its 8-bit chars in the high bytes, the field repeating (M7SEL 0); the matrix A..D a line at a time from HDMA (the
// swirl, C2/6F85: channels to $211B-$211E), else the shadows $2C-$33; the scroll $20 / $26 (13 bits, FF80 / FF90) and the
// centre $34 / $36. The era markers are OBJ (OBSEL 03). The needle is window 1 (C2/6CC1's edges, channel 1 to WH0 / WH1):
// CGWSEL 10 keeps colour math inside it, CGADSUB 17 adds the fixed colour ($47-$49 = 0F) to BG1 and OBJ palettes 4-7 there.
// Layer order in mode 7: OBJ3 > OBJ2 > OBJ1 > BG1 > OBJ0; the backdrop CGRAM 0.
static int owS13(unsigned v) { return ((int16_t)((v & 0x1FFF) << 3)) >> 3; }
void worldComposeGauge(World* w, uint8_t* fb) {
  const uint8_t* wr = w->wram, *zp = owZp(w->wram);                // (the NMI's shadows: the last pass's)
  uint8_t en = 0, wh0 = 0, wh1 = 0; CtWorldNmiLatch(&en, &wh0, &wh1);
  const int cgwsel = zp[0x45], cgadsub = zp[0x46], tm = zp[0x41];
  const int fix[3] = { zp[0x48] & 0x1F, zp[0x49] & 0x1F, zp[0x47] & 0x1F };   // R, G, B
  const int xc = owS13(zp[0x34] | (zp[0x35] << 8)), yc = owS13(zp[0x36] | (zp[0x37] << 8));
  const int hs = owS13(zp[0x20] | (zp[0x21] << 8)), vs = owS13(zp[0x26] | (zp[0x27] << 8));
  uint8_t opix[OW_WMAX], opri[OW_WMAX], oidx[OW_WMAX];
  uint8_t keep = g_owObsel; g_owObsel = 0x03;
  for (int y = 0; y < CAMH; y++) {
    int line = y + OW_M7_LINE;
    uint16_t v;
    int A = (int16_t)(zp[0x2C] | (zp[0x2D] << 8)), B = (int16_t)(zp[0x2E] | (zp[0x2F] << 8));
    int C = (int16_t)(zp[0x30] | (zp[0x31] << 8)), D = (int16_t)(zp[0x32] | (zp[0x33] << 8));
    if (owHdmaWordAt(wr, en, 0x1B, y + OW_M7_HDMA_LINE, &v)) A = (int16_t)v;   // (the table's entry y: OW_M7_HDMA_LINE)
    if (owHdmaWordAt(wr, en, 0x1C, y + OW_M7_HDMA_LINE, &v)) B = (int16_t)v;
    if (owHdmaWordAt(wr, en, 0x1D, y + OW_M7_HDMA_LINE, &v)) C = (int16_t)v;
    if (owHdmaWordAt(wr, en, 0x1E, y + OW_M7_HDMA_LINE, &v)) D = (int16_t)v;
    int l = wh0, r = wh1;
    if (owHdmaWordAt(wr, en, 0x26, y, &v)) { l = v & 0xFF; r = v >> 8; }   // a window's edges: entry y (owWin1Line's; the matrix entry y + 1)
    int cH = hs - xc, cV = vs - yc;
    cH = (cH & 0x2000) ? (cH | ~1023) : (cH & 1023);
    cV = (cV & 0x2000) ? (cV | ~1023) : (cV & 1023);
    int sx = ((A * cH) & ~63) + ((B * line) & ~63) + ((B * cV) & ~63) + (xc << 8);
    int sy = ((C * cH) & ~63) + ((D * line) & ~63) + ((D * cV) & ~63) + (yc << 8);
    if (tm & 0x10) worldObjLine(w, y, opix, opri, oidx, CAMW, 0); else memset(opix, 0, CAMW);
    uint8_t* dst = fb + (size_t)y * CAMW * 3;
    for (int x = 0; x < CAMW; x++) {
      int bg = 0;
      if (tm & 0x01) {
        int xp = ((sx + A * x) >> 8) & 0x3FF, yp = ((sy + C * x) >> 8) & 0x3FF;
        int tile = w->vram[((yp >> 3) * 128 + (xp >> 3)) * 2];
        bg = w->vram[(tile * 64 + (yp & 7) * 8 + (xp & 7)) * 2 + 1];
      }
      int ci = 0, layer = 5;                                         // 5 = the backdrop
      if (opix[x] && opri[x] >= 1) { ci = opix[x]; layer = 4; }
      else if (bg) { ci = bg; layer = 0; }
      else if (opix[x]) { ci = opix[x]; layer = 4; }
      int math = (layer == 0 && (cgadsub & 0x01)) || (layer == 4 && (cgadsub & 0x10) && (((ci - 0x80) >> 4) & 7) >= 4)
                 || (layer == 5 && (cgadsub & 0x20));
      int inWin = l <= r && x >= l && x <= r;
      int prevent = (cgwsel >> 4) & 3;
      if (prevent == 3 || (prevent == 1 && !inWin) || (prevent == 2 && inWin)) math = 0;
      for (int ch = 0; ch < 3; ch++) {
        int c5 = w->pal[ci][ch] >> 3;
        if (math && !(cgwsel & 0x02)) {
          c5 = (cgadsub & 0x80) ? c5 - fix[ch] : c5 + fix[ch];
          if (cgadsub & 0x40) c5 >>= 1;
          if (c5 > 31) c5 = 31; if (c5 < 0) c5 = 0;
        }
        dst[x * 3 + ch] = (uint8_t)((c5 << 3) | (c5 >> 2));
      }
    }
  }
  g_owObsel = keep;
}
// Bank C2's NMI on after an NMI-off stretch (`LDA #81 / STA $4200`, then C2/046E's wait for `$4B`: the time gauge's C2/6A91
// and C2/2683, the world map's C2/63B5 and C2/260C). Its C cycles cross floor(C / F) vblanks (the rule's phase-0 start; F = a
// frame less its refresh, 262 lines of 1324), and the NMI comes at the next vblank -- unless the stretch ends inside the
// vblank it last crossed (lines 225-261): RDNMI's flag is still up there, so enabling the NMI raises it at once (snes.c
// `$4200`), a frame earlier. C2/0454 does not count that NMI (C2/0346 waits for the next change of `$4B`), so N counted
// NMIs take N + 1 passes (*early). Returns the frames with no NMI.
int owNmiOffFrames(long cyc, int* early) {
  const long f = 262L * 1324;
  int t = (int)(cyc / f);
  *early = t > 0 && cyc - (long)t * f < 37L * 1324;
  return t - *early;
}

long owRebuildCycles(int world) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  return 7338L + (rom ? ct_lz_world_return_cost(rom, (size_t)rl, world, NULL) : 0) + CT_OW_2C93_REST;
}
// C2/27DE's seven char packets of a world (C6:FD00[world] -> its first seven bytes, C6:FE20 by index, into $7F:9000 + k x 1000),
// priced by the decompressor's model (lz.c).
long owMapLzCycles(const uint8_t* rom, size_t rl, int world) {
  if (!rom || world < 0 || world > 7) return 0;
  size_t hp = ct_lz_hirom_offset(0xC6FD00) + (size_t)world * 2;
  if (hp + 2 > rl) return 0;
  size_t hdr = ct_lz_hirom_offset(0xC60000u | ((unsigned)CtRomByte(rom, 0x400000L, (long)(hp)) | ((unsigned)CtRomByte(rom, 0x400000L, (long)(hp + 1)) << 8)));
  long cyc = 0;
  for (int k = 0; k < 7; k++) {
    if (hdr + (size_t)k >= rl || (CtRomByte(rom, 0x400000L, (long)(hdr + k)) & 0x80)) continue;
    size_t e = ct_lz_hirom_offset(0xC6FE20) + (size_t)CtRomByte(rom, 0x400000L, (long)(hdr + k)) * 3;
    if (e + 3 > rl) continue;
    unsigned src = (unsigned)CtRomByte(rom, 0x400000L, (long)(e)) | ((unsigned)CtRomByte(rom, 0x400000L, (long)(e + 1)) << 8) | ((unsigned)CtRomByte(rom, 0x400000L, (long)(e + 2)) << 16);
    cyc += ct_lz_rom_cycles(rom, rl, ct_lz_hirom_offset(src), 1);
  }
  return cyc;
}

void worldComposeMap(World* w, uint8_t* fb) {
  const uint8_t* wr = w->wram, *zp = owZp(w->wram);                // (the NMI's shadows: the last pass's)
  uint8_t en = 0, wh0 = 0, wh1 = 0; CtWorldNmiLatch(&en, &wh0, &wh1);
  const int cgwsel = zp[0x45], cgadsub = zp[0x46], tm = zp[0x41];
  int fix[3] = { zp[0x48] & 0x1F, zp[0x49] & 0x1F, zp[0x47] & 0x1F };   // R, G, B
  const int xc = owS13(zp[0x34] | (zp[0x35] << 8)), yc = owS13(zp[0x36] | (zp[0x37] << 8));
  const int hs = owS13(zp[0x20] | (zp[0x21] << 8)), vs = owS13(zp[0x26] | (zp[0x27] << 8));
  const int A = (int16_t)(zp[0x2C] | (zp[0x2D] << 8)), B = (int16_t)(zp[0x2E] | (zp[0x2F] << 8));
  const int C = (int16_t)(zp[0x30] | (zp[0x31] << 8)), D = (int16_t)(zp[0x32] | (zp[0x33] << 8));
  const int mz = owMosaicSize(wr), mo = owMosaicOn(wr, 0);
  uint8_t opix[OW_WMAX], opri[OW_WMAX], oidx[OW_WMAX];
  uint8_t keep = g_owObsel; g_owObsel = 0x63;
  for (int y = 0; y < CAMH; y++) {
    uint16_t v;
    if (owHdmaWordAt(wr, en, 0x32, y + OW_MAP_FIXLINE, &v)) {         // a $2132 write: bits 5 / 6 / 7 pick red / green / blue
      if (v & 0x20) fix[0] = v & 0x1F;
      if (v & 0x40) fix[1] = v & 0x1F;
      if (v & 0x80) fix[2] = v & 0x1F;
    }
    int line = (mo ? y - y % mz : y) + OW_M7_LINE;
    int cH = hs - xc, cV = vs - yc;
    cH = (cH & 0x2000) ? (cH | ~1023) : (cH & 1023);
    cV = (cV & 0x2000) ? (cV | ~1023) : (cV & 1023);
    int sx = ((A * cH) & ~63) + ((B * line) & ~63) + ((B * cV) & ~63) + (xc << 8);
    int sy = ((C * cH) & ~63) + ((D * line) & ~63) + ((D * cV) & ~63) + (yc << 8);
    if (tm & 0x10) worldObjLine(w, y, opix, opri, oidx, CAMW, 0); else memset(opix, 0, CAMW);
    uint8_t* dst = fb + (size_t)y * CAMW * 3;
    for (int x = 0; x < CAMW; x++) {
      int bg = 0;
      if (tm & 0x01) {
        int xm = mo ? x - x % mz : x;
        int xp = ((sx + A * xm) >> 8) & 0x3FF, yp = ((sy + C * xm) >> 8) & 0x3FF;
        int tile = w->vram[((yp >> 3) * 128 + (xp >> 3)) * 2];
        bg = w->vram[(tile * 64 + (yp & 7) * 8 + (xp & 7)) * 2 + 1];
      }
      int ci = 0, layer = 5;                                         // 5 = the backdrop
      if (opix[x] && opri[x] >= 1) { ci = opix[x]; layer = 4; }
      else if (bg) { ci = bg; layer = 0; }
      else if (opix[x]) { ci = opix[x]; layer = 4; }
      int math = (layer == 0 && (cgadsub & 0x01)) || (layer == 4 && (cgadsub & 0x10) && (((ci - 0x80) >> 4) & 7) >= 4)
                 || (layer == 5 && (cgadsub & 0x20));
      int inWin = wh0 <= wh1 && x >= wh0 && x <= wh1;
      int prevent = (cgwsel >> 4) & 3, clip = (cgwsel >> 6) & 3;
      if (prevent == 3 || (prevent == 1 && !inWin) || (prevent == 2 && inWin)) math = 0;
      int black = clip == 3 || (clip == 1 && !inWin) || (clip == 2 && inWin);
      for (int ch = 0; ch < 3; ch++) {
        int c5 = black ? 0 : w->pal[ci][ch] >> 3;
        if (math && !(cgwsel & 0x02)) {
          c5 = (cgadsub & 0x80) ? c5 - fix[ch] : c5 + fix[ch];
          if (cgadsub & 0x40) c5 >>= 1;
          if (c5 > 31) c5 = 31; if (c5 < 0) c5 = 0;
        }
        dst[x * 3 + ch] = (uint8_t)((c5 << 3) | (c5 >> 2));
      }
    }
  }
  g_owObsel = keep;
}
void worldComposeAt(World* w, uint8_t* fb, int W, int X0, const CtWorldStream* stm) {
  // The colour math is per world: the CGADSUB shadow $0046, pushed to $2131 every frame (C2/0296 `LDA $46 / STA $2131`)
  // and set by each world's load script (op 0x13 at $7F:0405): world 0 (1000 A.D.) 0x44 = BG3, half; world 1 (600 A.D.)
  // 0x04 = BG3, full add; worlds 2/7 0x3F. It travels with the world snapshot (blob fmt 5).
  // Every register below comes from the shadows as the NMI pushed them, before this frame's pass (C2/0240-02AD, then
  // C2/0333 JSR C2/051D): a world script's op 0x13 that writes them in pass N shows on picture N + 1. MEASURED, the
  // attract's 1999 A.D. flash (loc 1F7): C2:12C8 sets `$46` = 3F / `$47-$49` = 1F in the pass of cartridge f2920 and the
  // picture turns white on f2921-f2924; read live, the port was white a frame early (f2920) and dark a frame early.
  const uint8_t* zp = w->wram ? owZp(w->wram) : NULL;
  const int cgadsub  = zp ? zp[0x0046] : 0x44;
  const int mathBg3  = (cgadsub & 0x04) != 0;           // $2131 bit2 = colour math on BG3
  const int mathHalf = (cgadsub & 0x40) != 0;           // bit6 = halve the result
  const int mathSub  = (cgadsub & 0x80) != 0;           // bit7 = subtract instead of add
  // ...and the main-screen layers: the same NMI block's `LDA $41 / STA $212C` (C2/027D). World scripts change it (the
  // attract's world-5 flyover turns BG3 off with $0041 = $13, C2:1290).
  const int tmain    = zp ? zp[0x0041] : 0x17;
  // ...and the operand. The same NMI block writes CGWSEL from $45 and the fixed colour from $47/$49/$48 (C2/029B `LDA $47 /
  // ORA #80 / STA $2132` = blue, `$49 | 40` = green, `$48 | 20` = red). CGWSEL bit 1 set = the sub screen (world 0's
  // `$45 = 02`), clear = the fixed colour (1999 A.D.: `$45 = 00`, `$46 = 8F` subtracts `$47-$49 = 10 10 10` from BG1-BG4;
  // the OBJ fires take no math). That arm is snes/ppu.c ppu_handlePixel's, applied after the painters below from the
  // layer each pixel ended on.
  const int cgwsel   = zp ? zp[0x0045] : 0x02;
  const int mathFix  = !(cgwsel & 0x02);
  static uint8_t mlayer[CAMH * OW_WMAX];                   // ppu.c's mainLayer: 0-3 BG, 4 OBJ pal 4-7, 6 OBJ pal 0-3, 5 backdrop
  // Per-pixel foreground colour index (BG1/BG2 priority-1 tiles): -1 = none. In mode 1 with BG3 priority the
  // layer order is BG1p1 > BG2p1 > OBJ (p2 = player) > BG1p0 > BG2p0 > BG3p0, so priority-1 tiles
  // (treetops, structures, arches) draw over the player: a second overlay pass after the sprites.
  static int16_t fgci[CAMH * OW_WMAX];
  // Which BG1/BG2 pixels are opaque, and at which priority: bit0 BG1p1, bit1 BG2p1, bit2 BG1p0, bit3 BG2p0 -- what an OBJ
  // pixel is measured against (ppu.c layersPerMode[8], mode 1 with the BG3 priority bit, $1E = $09: BG3p1 / OBJ3 / BG1p1 /
  // BG2p1 / OBJ2 / BG1p0 / BG2p0 / OBJ1 / OBJ0 / BG3p0).
  static uint8_t bgCover[CAMH * OW_WMAX];
  const CtWorldCam* cs = w->haveShow ? &w->camShow : &w->cam;   // the NMI's latch (see the World struct)
  const int showX = w->haveShow ? w->posShowX : w->mv.posX, showY = w->haveShow ? w->posShowY : w->mv.posY;
  uint8_t hdmaEn = 0, hwh0, hwh1; CtWorldNmiLatch(&hdmaEn, &hwh0, &hwh1);
  const int subOwn = zp && ((zp[0x0042] & 0x13) != (tmain & 0x13)) && mathBg3 && !mathFix;   // owComposeSub
  // ...and the sub screen as the operand of every other layer CGADSUB enables (BG1, BG2, OBJ palettes 4-7, the backdrop):
  // ppu_handlePixel's `mathEnabled && addSubscreen` arm, applied below from the layer each pixel ended on.
  const int subGen = zp && !mathFix && (cgadsub & 0x33);
  const int mz = owMosaicSize(w->wram), mo3 = owMosaicOn(w->wram, 2);
  if (subOwn || subGen) owComposeSub(w, stm, cs, hdmaEn, W, X0);
  for (int y = 0; y < CAMH; y++) {
    uint8_t* dst = fb + (size_t)y * W * 3;
    uint16_t bg2hL = cs->bg2h, bg2vL = cs->bg2v;                 // BG2's scroll on this line: HDMA's when a channel feeds it
    uint16_t bg1vL = cs->bg1v;                                     // and BG1's VOFS (1F5's wave: $C6:E595's channel 3)
    uint16_t bg1hL = cs->bg1h;                                     // and BG1's HOFS (1F7's static: C2/7A56's channel 1)
    if (hdmaEn & 0x06) { uint16_t hv;
      if (owHdmaWordAt(w->wram, hdmaEn, 0x0D, y + OW_HDMA_LINE, &hv)) bg1hL = hv;
      if (owHdmaWordAt(w->wram, hdmaEn, 0x0F, y + OW_HDMA_LINE, &hv)) bg2hL = hv;
      if (owHdmaWordAt(w->wram, hdmaEn, 0x10, y + OW_HDMA_LINE, &hv)) bg2vL = hv; }
    if (hdmaEn & 0x08) { uint16_t hv; if (owHdmaWordAt(w->wram, hdmaEn, 0x0E, y + OW_HDMA_LINE, &hv)) bg1vL = hv; }
    for (int x = 0; x < W; x++) {
      int p0 = -1, p1 = -1, p1bg1 = -1, p0bg = 5, p1bg = 5;
      bgCover[y * W + x] = 0;
      for (int bg = 0; bg < 2; bg++) {                 // BG1 over BG2 (both transparent at idx 0)
        if (!(tmain & (1 << bg))) continue;             // $212C bit0 BG1 / bit1 BG2
        // WINDOW 2 MASKS THE LAYER ON THE MAIN SCREEN: W12SEL $38 (bit 3 / 7: window 2 on BG1 / BG2, bit 2 / 6 inverts it)
        // and TMW $43 (bit 0 / 1). Window 1's sets are owWindow1Pass's (after the composite); a layer with window 2 alone
        // loses its pixel here, so BG3, the backdrop or a sprite shows through. Window 2's edges: channel 2's WH2 / WH3
        // (C2/7957's DMAP 41 over $2128) on line y, else the pushed $3D / $3E. MEASURED on the rule's cartridge, playthrough
        // leg 104 (65,000,000 B.C., the impact): from f91654 `$38` = 88, `$43` = 13, the disc C2/7981 draws is CGRAM 0's
        // white with the fires over it; the port kept the map there (18000-31745 px, f91660-f91708).
        if (zp && (zp[0x0043] & (1 << bg)) && (zp[0x0038] & (0x08 << (4 * bg))) && !(zp[0x0038] & (0x02 << (4 * bg)))) {
          int l2 = zp[0x3D], r2 = zp[0x3E]; uint16_t v2;
          if ((hdmaEn & 0x04) && owHdmaWordAt(w->wram, (uint8_t)(hdmaEn & 0x04), 0x28, y, &v2)) { l2 = v2 & 0xFF; r2 = v2 >> 8; }
          int sx = x - X0, in2 = (sx >= l2 && sx <= r2) ^ ((zp[0x0038] & (0x04 << (4 * bg))) != 0);
          if (in2) continue;
        }
        uint16_t hofs = bg == 0 ? bg1hL : bg2hL, vofs = bg == 0 ? bg1vL : bg2vL;
        const int mo = owMosaicOn(w->wram, bg);         // (the mosaic: the line's own scroll, the block's first pixel)
        int wx = hofs + (mo ? owMosaicX(x, X0, mz) : x) - X0, wy = vofs + (mo ? y - y % mz : y) + OW_BG_VLINE;
        uint16_t chip = CtWorldStreamChip(stm, bg, wx, wy);
        int t = chip & 0x3FF, pb = ((chip >> 10) & 7) * 16;
        int tx = wx & 7, ty = wy & 7;
        if (chip & 0x4000) tx = 7 - tx;
        if (chip & 0x8000) ty = 7 - ty;
        int bi = (t + 512) * 32 + ty * 2, k = 7 - tx;
        uint8_t v4 = (uint8_t)(((w->vram[bi] >> k) & 1) | (((w->vram[bi + 1] >> k) & 1) << 1) |
                               (((w->vram[bi + 16] >> k) & 1) << 2) | (((w->vram[bi + 17] >> k) & 1) << 3));
        if (!v4) continue;
        bgCover[y * W + x] |= (uint8_t)((chip & 0x2000) ? (1 << bg) : (4 << bg));
        if (chip & 0x2000) { if (p1 < 0) { p1 = pb + v4; p1bg = bg; }     // priority-1 = foreground
                             if (bg == 0 && p1bg1 < 0) p1bg1 = pb + v4; }
        else if (p0 < 0) { p0 = pb + v4; p0bg = bg; }      // priority-0 = background
      }
      // What occludes the player: only BG1's priority-1 pixels. The lead is an OBJ of priority 2 (attr $A8), and the
      // oracle shows the whole sprite under a BG2 priority-1 canopy (saves/ow_w0), so BG2's p1 does not join this overlay.
      fgci[y * W + x] = (int16_t)p1bg1;
      int ci = (p1 >= 0) ? p1 : p0;                    // background = topmost visible (p1 over p0)
      if (g_mot) g_mot->own[y * W + x] = (uint8_t)(p1 >= 0 ? (p1bg ? CT_MOT_BG2F : CT_MOT_BG1F) : p0 >= 0 ? (p0bg ? CT_MOT_BG2 : CT_MOT_BG1)
                                                    : CT_MOT_BG1);
      mlayer[y * W + x] = (uint8_t)((p1 >= 0) ? p1bg : (p0 >= 0) ? p0bg : 5);
      int bg3Math = 0;
      if (ci < 0 && w->haveBg3 && (tmain & 0x04)) {    // BG3 under: the drifting ocean texture ($212C bit2)
        int pr, pb3;
        uint8_t v3 = worldBg3Px(w, owBg3HLine(cs, &w->cam, y) + (mo3 ? owMosaicX(x, X0, mz) : x) - X0, cs->bg3v + (mo3 ? y - y % mz : y) + OW_BG_VLINE, &pr, &pb3);
        if (v3) { ci = pb3 + v3; bg3Math = 1; mlayer[y * W + x] = 2; if (g_mot) g_mot->own[y * W + x] = CT_MOT_BG3; }
      }
      if (ci < 0) ci = 0;                              // backdrop (CGRAM 0)
      // The priority-0 BG3 texture is mathed too, not only the clouds (saves/ow_w0.state: CGADSUB = 0x44, half add on
      // BG3 only; CGWSEL = 0x02, operand = the sub screen, TS = $13). This branch is reached only where BG1 and BG2 are
      // transparent, so the sub screen is its backdrop, the fixed colour $2132 = (0,0,0), and the half-add reduces to
      // the BG3 colour halved in 5-bit space.
      if (bg3Math && subOwn) {                         // the sub screen of its own (owComposeSub)
        const uint8_t* sp = owSubScr + ((size_t)y * W + x) * 3;
        for (int ch = 0; ch < 3; ch++) {
          int m5 = w->pal[ci][ch] >> 3, s5 = sp[ch] >> 3, o5 = mathSub ? m5 - s5 : m5 + s5;
          if (mathHalf) o5 >>= 1;
          if (o5 > 31) o5 = 31; if (o5 < 0) o5 = 0;
          dst[x * 3 + ch] = (uint8_t)((o5 << 3) | (o5 >> 2));
        }
      } else if (bg3Math && mathBg3 && !mathFix) {
        for (int ch = 0; ch < 3; ch++) {                // the sub screen here is its backdrop, the fixed
          int o5 = w->pal[ci][ch] >> 3;                 // colour $2132 = (0,0,0) in every world, so add or
          if (mathHalf) o5 >>= 1;                       //   subtract is a no-op and only the half applies
          dst[x * 3 + ch] = (uint8_t)((o5 << 3) | (o5 >> 2));
        }
      } else {
        dst[x * 3] = w->pal[ci][0]; dst[x * 3 + 1] = w->pal[ci][1]; dst[x * 3 + 2] = w->pal[ci][2];
      }
    }
  }
  { static uint8_t owBgOnly[OW_WMAX * CAMH * 3];       // the picture before any sprite: what a moving one uncovers
    if (g_mot) { memcpy(owBgOnly, fb, (size_t)W * CAMH * 3);
                 // ...under the world's fixed-colour math as the frame will be (1999 A.D. subtracts 16 a channel from the
                 // whole map): an uncovered pixel lit brighter than its neighbours read as an outline round each sprite
                 if (mathFix) {
                   const int clip = (cgwsel >> 6) & 3, prevent = (cgwsel >> 4) & 3;
                   const int fx[3] = { zp ? (zp[0x0048] & 0x1F) : 0, zp ? (zp[0x0049] & 0x1F) : 0,
                                       zp ? (zp[0x0047] & 0x1F) : 0 };
                   for (int i = 0; i < W * CAMH; i++) {
                     uint8_t* d = owBgOnly + (size_t)i * 3; int L = mlayer[i];
                     if (clip == 3) d[0] = d[1] = d[2] = 0;
                     if (L >= 6 || !(cgadsub & (1 << L)) || prevent == 3) continue;
                     for (int ch = 0; ch < 3; ch++) {
                       int o5 = d[ch] >> 3; o5 = mathSub ? o5 - fx[ch] : o5 + fx[ch];
                       if (mathHalf) o5 >>= 1; if (o5 > 31) o5 = 31; if (o5 < 0) o5 = 0;
                       d[ch] = (uint8_t)((o5 << 3) | (o5 >> 2));
                     }
                   }
                 }
                 g_mot->canvas = owBgOnly; g_mot->cW = W; g_mot->cH = CAMH; g_mot->canvasX0 = 0; g_mot->canvasY0 = 0;
                 g_mot->mx0 = 0; g_mot->mx1 = W; } }
  // (ambient boats and gulls are OBJ priority 3, drawn by worldDrawAmbientSprites after the foreground overlay
  //  below, so they appear over treetops; the player is OBJ priority 2, under the overlay.)
  int sxp = ((showX - cs->bg1h) % 1536 + 1536) % 1536 + X0;             // player anchor on screen
  int syp = ((showY - cs->bg1v) % 1024 + 1024) % 1024;
  // The pose is the lead block's own descriptor. C2/3404 installs the stand / walk / fidget scripts on the lead block
  // through C2/1CDA and ticks them with C2/0E1D (world.c CtWorldLeadAnimFrame); the op-4 record names one 16x16 OBJ
  // piece (tile $100..$10E/$160 in the high name table, attr +0F = $A8: palette 4, priority 2) at
  // (posX - HOFS + dX, posY - VOFS + dY), C2/0D08's decoder. One frame of pipeline: C2/0CEA's shadow from NMI N is
  // DMA'd at NMI N+1 (C2/0184 runs before the object pass C2/051D), so the raster shows the previous compose's pose.
  // The atlas (ct.exe --owsprite) is keyed by tile name (fac = $FE, par/mov = the 9-bit name); the H/V flips are the
  // descriptor's bits 14/15.
  const uint8_t* px = NULL; int sw = 0, sh = 0, bx = 0, by = 0, pick = -1, pflip = 0;
  // No player object, no player: on the cartridge the lead is an object (class $3404) that the bootstrap spawns only on
  // its interactive branch, so a cutscene entry (the attract's world-5 leg) has none. CtWorldLeadBlock falls back to
  // $0D70 when nothing is tagged, which suits the mover's seed but not this test. Gated on owBootstrapObjects(): only
  // the bootstrap spawns the $3404 (9.14).
  int lb = w->wram ? CtWorldLeadBlock(w->wram) : -1;
  if (w->wram && owBootstrapObjects() && !CtWorldHasLead(w->wram)) lb = -1;
  int pnow = (lb >= 0) ? CtWorldAnimDesc(w->wram + lb) : -1;
  int pdesc = w->owComposeN >= 1 ? w->owDescPrev : pnow;
  if (X0 == 0) { w->owDescPrev = pnow; w->owComposeN++; }
  if (X0 == 0 && pdesc != w->owLastDesc) {
    if (w->owComposeN > 1 && w->owFlipN < 8) { w->owFlipF[w->owFlipN] = w->owComposeN; w->owFlipD[w->owFlipN] = pdesc; w->owFlipN++; }
    w->owLastDesc = pdesc;
  }
  { int ldx = 0, ldy = 0, lname = 0;
    if (pdesc >= 0 && CtWorldAnimDescPiece(pdesc, 0, &ldx, &ldy, &lname, &pflip) >= 1) {
      for (int k = 0; k < w->sprN && pick < 0; k++)
        if (w->spr[k].fac == 0xFE && w->spr[k].par == (lname & 0xFF) && w->spr[k].mov == ((lname >> 8) & 0xFF)) pick = k;
      // +1: the PPU shows an OBJ one scanline below its OAM Y, as in the field compositor (saves/ow_w0.state idle:
      // OAM Y = $5F = 95, the tile at BG-relative row 96 of the oracle's framebuffer).
      if (pick >= 0) { px = w->spr[pick].px; sw = w->spr[pick].w; sh = w->spr[pick].h; bx = sxp + ldx; by = syp + ldy + 1; }
      if (dbg.owDbg && w->owFlipN && w->owFlipF[w->owFlipN - 1] == w->owComposeN)
        fprintf(stderr, "owpose f%d lead=%04X desc=%04X (block now %04X) tile=%03X flip=%d d=(%d,%d) pick=%d\n",
                w->owComposeN, lb, pdesc & 0xFFFF, pnow & 0xFFFF, lname, pflip, ldx, ldy, pick);
    }
  }
  // `lb < 0` joins g_owNoMarker: the branch below draws a marker box when no atlas sprite was picked, so with no
  // player object nothing must be drawn at all.
  // CT_OW_ATLAS=1: the captured-atlas sprites (the lead, gulls, boats, balloons) instead of the OBJ layer below, kept
  // only to diff the two; the default draws every sprite from OAM.
  static int owAtlas = -1; if (owAtlas < 0) owAtlas = getenv("CT_OW_ATLAS") != NULL;
  if (g_owNoMarker || lb < 0 || !owAtlas) { /* new-game pan, or a cutscene with no class-$3404 object, or the OBJ layer */ }
  else if (px) {                                                 // the descriptor's tile, flipped as its bits 14/15 say
    for (int y = 0; y < sh; y++)
      for (int x = 0; x < sw; x++) {
        int sx = (pflip & 1) ? sw - 1 - x : x, sy = (pflip & 2) ? sh - 1 - y : y;
        if (!px[(sy * sw + sx) * 4 + 3]) continue;
        int vx = bx + x, vy = by + y;
        if (vx < 0 || vx >= W || vy < 0 || vy >= CAMH) continue;
        memcpy(fb + ((size_t)vy * W + vx) * 3, px + (sy * sw + sx) * 4, 3);
        mlayer[vy * W + vx] = 4;                                // the lead's attr $A8: palette 4
      }
  } else {                                                       // no atlas: the marker box
    for (int y = -14; y < 0; y++)
      for (int x = -6; x < 6; x++) {
        int vx = sxp + x, vy = syp + y;
        if (vx < 0 || vx >= W || vy < 0 || vy >= CAMH) continue;
        size_t o = ((size_t)vy * W + vx) * 3;
        if (y == -14 || y == -1 || x == -6 || x == 5) { fb[o] = 255; fb[o + 1] = 32; fb[o + 2] = 32; }
        else { fb[o] = (uint8_t)(fb[o] / 2 + 100); fb[o + 1] /= 2; fb[o + 2] /= 2; }
      }
  }
  // Foreground overlay: re-draw the BG1/BG2 priority-1 pixels over the player and birds (treetops,
  // structures, arches the player walks behind). These sit under the clouds (BG3 p1) drawn below.
  for (int y = 0; y < CAMH && owAtlas; y++) {
    uint8_t* dst = fb + (size_t)y * W * 3;
    for (int x = 0; x < W; x++) {
      int ci = fgci[y * W + x];
      if (ci < 0) continue;
      dst[x * 3] = w->pal[ci][0]; dst[x * 3 + 1] = w->pal[ci][1]; dst[x * 3 + 2] = w->pal[ci][2];
      mlayer[y * W + x] = 0;
    }
  }
  // OBJ priority-3 ambient sprites (boats, gulls) draw over the foreground overlay, under the clouds
  if (owAtlas) { if (X0 == 0) worldDrawAmbientSprites(w, fb); }
  else if (tmain & 0x10) {                             // $212C bit4: the OBJ layer, under BG3's priority-1 clouds
    uint8_t opix[OW_WMAX], opri[OW_WMAX], oidx[OW_WMAX]; int16_t pidx[OW_WMAX];
    static int oamTag[CT_OW_WIDE_MAX]; for (int i = 0; i < CT_OW_WIDE_MAX; i++) oamTag[i] = -1;
    for (int y = 0; y < CAMH; y++) {
      if (X0 > 0) worldObjLinePieces(w, y, opix, opri, pidx, W, X0);   // the widescreen: the uncut pieces
      else worldObjLine(w, y, opix, opri, oidx, W, X0);
      uint8_t* dst = fb + (size_t)y * W * 3;
      for (int x = 0; x < W; x++) {
        if (!opix[x]) continue;
        int tag = 0;
        if (g_mot) {                                                    // its piece: an object of the motion record, keyed
          int i = X0 > 0 ? pidx[x] : oidx[x];                           //   by the object it comes from (not the OAM slot)
          if (oamTag[i] < 0) {
            int ox, oy, key;
            // (an object's pieces move together: its place, not the piece's -- an animation's frames list other pieces)
            if (X0 > 0) { const CtWorldPiece* P = &w->wideShow[i]; ox = P->ox; oy = P->oy; key = P->key; }
            else if (w->oamKeyShow[i] >= 0) { ox = w->oamPosShow[i][0]; oy = w->oamPosShow[i][1]; key = w->oamKeyShow[i]; }
            else { const uint8_t* o = w->oamShow; int hi = (o[0x200 + (i >> 2)] >> ((i & 3) * 2)) & 3;
                   ox = o[i * 4] | ((hi & 1) << 8); if (ox > 255) ox -= 512; oy = o[i * 4 + 1]; key = 0x10000 + i; }
            oamTag[i] = CtMotSprite(g_mot, key, ox + cs->bg1h, oy + cs->bg1v);
          }
          tag = oamTag[i];
        }
        if (g_owNatRec && tag >= CT_MOT_SPR && g_owNatRec->n < OW_NAT_MAX) {   // (the native frames between: the OBJ layer,
          OwNatSpx* q = &g_owNatRec->s[g_owNatRec->n++];                       //  covered or not, at its object's place)
          q->x = (int16_t)x; q->y = (int16_t)y; q->ci = opix[x]; q->pri = opri[x]; q->tag = (uint8_t)tag;
        }
        uint8_t cov = bgCover[y * W + x];
        if (opri[x] == 2 && (cov & 0x03)) continue;                     // OBJ2 is under BG1p1 / BG2p1
        if (opri[x] < 2 && (cov & 0x0F)) continue;                      // OBJ1 / OBJ0 under every BG1/BG2 pixel
        dst[x * 3] = w->pal[opix[x]][0]; dst[x * 3 + 1] = w->pal[opix[x]][1]; dst[x * 3 + 2] = w->pal[opix[x]][2];
        mlayer[y * W + x] = (uint8_t)((((opix[x] - 0x80) >> 4) & 7) >= 4 ? 4 : 6);   // ppu.c: OBJ palettes 0-3 never math
        if (g_mot) g_mot->own[y * W + x] = (uint8_t)(tag | (opri[x] == 3 ? CT_MOT_FRONT : 0));
      }
    }
  }
  // The sub screen as window 1's mask sees it (owWindow1Pass): BG1 + BG2 + OBJ before the clouds' math.
  static uint8_t owSubFb[OW_WMAX * CAMH * 3];
  memcpy(owSubFb, fb, (size_t)W * CAMH * 3);
  // The clouds: BG3 priority-1 tiles are the topmost layer in mode 1 with BG3 priority. With CGADSUB ($46) = 0x44 they
  // half-add with the sub screen (BG1+BG2+OBJ, TS=$13), which is what the framebuffer holds underneath.
  if (w->haveBg3 && (tmain & 0x04))                    // $212C bit2
    for (int y = 0; y < CAMH; y++) {
      uint8_t* dst = fb + (size_t)y * W * 3;
      for (int x = 0; x < W; x++) {
        int pr, pb3;
        uint8_t v3 = worldBg3Px(w, owBg3HLine(cs, &w->cam, y) + (mo3 ? owMosaicX(x, X0, mz) : x) - X0, cs->bg3v + (mo3 ? y - y % mz : y) + OW_BG_VLINE, &pr, &pb3);
        if (!pr || !v3) continue;
        // ...in 5-bit space, as the SNES does: out5 = (main5 + sub5) >> 1 per channel, then back to 8-bit (checked
        // against the oracle's frame of saves/ow_w0.state). w->pal[] is (v5<<3)|(v5>>2), so >>3 recovers v5.
        mlayer[y * W + x] = 2;
        // (owners: an opaque cloud moves with BG3; a translucent one -- the half-add over the map, 600 A.D.'s mist over the
        //  whole world -- keeps the map's: the picture is mostly the map's, and BG3's own drift moved it all.)
        if (g_mot && (!mathBg3 || mathFix)) g_mot->own[y * W + x] = CT_MOT_CAPF;
        if (!mathBg3 || mathFix) {                    // math off for BG3 (or against the fixed colour, below): opaque
          for (int ch = 0; ch < 3; ch++) dst[x * 3 + ch] = w->pal[pb3 + v3][ch];
          continue;
        }
        for (int ch = 0; ch < 3; ch++) {
          int m5 = w->pal[pb3 + v3][ch] >> 3, s5 = (subOwn ? owSubScr[((size_t)y * W + x) * 3 + ch] : dst[x * 3 + ch]) >> 3;
          int o5 = mathSub ? m5 - s5 : m5 + s5;         // $2131 bit7 = subtract
          if (mathHalf) o5 >>= 1;                       // bit6 = half (600 A.D. has it clear: full add)
          if (o5 > 31) o5 = 31; if (o5 < 0) o5 = 0;     // the PPU clamps in 5-bit space
          dst[x * 3 + ch] = (uint8_t)((o5 << 3) | (o5 >> 2));
        }
      }
    }
  // The sub-screen operand (CGWSEL bit 1 set) on the layers the painters above left unmathed -- BG1, BG2, OBJ palettes 4-7
  // and the backdrop (BG3's pixels took theirs above; OBJ palettes 0-3 never math): the main pixel plus or minus the sub
  // screen's, halved when bit 6 is set; where the sub screen is its backdrop, the fixed colour and no half. The prevent
  // modes test the colour window as the fixed arm's do. MEASURED: 1F7's record (TS 04, CGWSEL 02, CGADSUB 03: BG3's green
  // grid added to BG1 / BG2, playthrough leg 44 f2400) and the Blackbird's flight (TS 01, CGADSUB 12, leg 115 f10200).
  if (subGen) {
    const int prevent = (cgwsel >> 4) & 3;
    int fix[3] = { zp[0x0048] & 0x1F, zp[0x0049] & 0x1F, zp[0x0047] & 0x1F };   // R, G, B
    for (int y = 0; y < CAMH; y++) {
      uint8_t* dst = fb + (size_t)y * W * 3;
      owFixLine(w->wram, hdmaEn, y, fix);
      for (int x = 0; x < W; x++) {
        int L = mlayer[y * W + x];
        if (L == 2 || L >= 6 || !(cgadsub & (1 << L)) || prevent == 3) continue;
        if (prevent == 1 || prevent == 2) {
          int inWin = w->wram ? owColorWin(w->wram, owZp(w->wram), hdmaEn, hwh0, hwh1, y, x - X0) : 0;
          if ((prevent == 1 && !inWin) || (prevent == 2 && inWin)) continue;
        }
        const int opq = owSubOpq[(size_t)y * W + x];
        const uint8_t* sp = owSubScr + ((size_t)y * W + x) * 3;
        for (int ch = 0; ch < 3; ch++) {
          int m5 = dst[x * 3 + ch] >> 3, s5 = opq ? sp[ch] >> 3 : fix[ch], o5 = mathSub ? m5 - s5 : m5 + s5;
          if (mathHalf && opq) o5 >>= 1;
          if (o5 > 31) o5 = 31; if (o5 < 0) o5 = 0;
          dst[x * 3 + ch] = (uint8_t)((o5 << 3) | (o5 >> 2));
        }
      }
    }
  }
  // The fixed-colour operand (CGWSEL bit 1 clear), ppu_handlePixel's arm: the main-screen pixel, on a layer CGADSUB enables
  // (0-5; OBJ palettes 0-3 are layer 6 and never math), plus or minus the fixed colour, halved when bit 6 is set (with the
  // fixed colour as operand the half always applies), clamped to 0..31 per channel.
  // CGWSEL's clip (bits 6-7) and prevent (bits 4-5) modes 1 and 2 test the colour window (owColorWin): window 1 and / or 2 as
  // WOBJSEL $3A enables them (bits 5 / 7, inverted by 4 / 6), joined by WOBJLOG $40 bits 2-3 (OR, AND, XOR, XNOR), from
  // the shadows the NMI pushes (C2/025A-027A). World 1F5 after the Ocean Palace uses prevent 1 (math only inside) with
  // an empty window 1, so no math applies anywhere and its clouds stay grey.
  if (mathFix) {
    const int clip = (cgwsel >> 6) & 3, prevent = (cgwsel >> 4) & 3;
    int fix[3] = { zp ? (zp[0x0048] & 0x1F) : 0, zp ? (zp[0x0049] & 0x1F) : 0,
                   zp ? (zp[0x0047] & 0x1F) : 0 };   // R, G, B
    for (int y = 0; y < CAMH; y++) {
      uint8_t* dst = fb + (size_t)y * W * 3;
      owFixLine(w->wram, hdmaEn, y, fix);
      for (int x = 0; x < W; x++) {
        int L = mlayer[y * W + x];
        int inWin = (clip == 1 || clip == 2 || prevent == 1 || prevent == 2) && w->wram ? owColorWin(w->wram, owZp(w->wram), hdmaEn, hwh0, hwh1, y, x - X0) : 0;
        if (clip == 3 || (clip == 1 && !inWin) || (clip == 2 && inWin)) { dst[x * 3] = dst[x * 3 + 1] = dst[x * 3 + 2] = 0; }
        if (L >= 6 || !(cgadsub & (1 << L)) || prevent == 3 || (prevent == 1 && !inWin) || (prevent == 2 && inWin)) continue;
        for (int ch = 0; ch < 3; ch++) {
          int o5 = dst[x * 3 + ch] >> 3;
          o5 = mathSub ? o5 - fix[ch] : o5 + fix[ch];
          if (mathHalf) o5 >>= 1;
          if (o5 > 31) o5 = 31; if (o5 < 0) o5 = 0;
          dst[x * 3 + ch] = (uint8_t)((o5 << 3) | (o5 >> 2));
        }
      }
    }
  }
  // Window 1 (the attract's world-5 left-edge wipe, op 4E): masks the main screen's BG1/BG2/OBJ inside it, last.
  owWindow1Pass(w, fb, owSubFb, W, X0);
}
void worldCompose(World* w, uint8_t* fb) { worldComposeAt(w, fb, CAMW, 0, &w->stm); }

// The frame between two overworld frames at `t` (/256), k x k output pixels a picture pixel, drawn from what the frame is
// made of (OwNat): BG1 / BG2 from their tilemaps at the camera's scroll at t (and BG2's own on top), BG3 at its own (the
// drift's continuous offset, CtMotFit; the per-line wave as the frame had it), the OBJ layer's pixels at their object's place
// at t, in worldComposeAt's own order -- the priorities, the clouds' math, the fixed colour; the screen-fixed pixels (the
// window, the placard's move, what the assembly changed) from the frame. 0 = cannot (the caller reprojects).
static long owFdiv(long a, long b) { long q = a / b; if ((a % b) && ((a < 0) != (b < 0))) q--; return q; }
static int owWrapD(int d, int n) { d %= n; if (d > n / 2) d -= n; if (d < -n / 2) d += n; return d; }
int owRasterNative(const CtMotFrame* cur, const CtMotFrame* prev, const uint8_t* fb, int w1, int t, int k, uint8_t* out) {
  const OwNat* N = (const OwNat*)cur->owNative;
  if (!N || !N->w || !N->w->wram || !cur->valid || !prev || !prev->valid || cur->scene != prev->scene || cur->w != w1 ||
      prev->w != w1 || N->W != w1 || k < 1) return 0;
  const World* w = N->w; const CtWorldCam* cs = &N->cs;
  int dcx = owWrapD(cur->camX - prev->camX, 1536), dcy = owWrapD(cur->camY - prev->camY, 1024);
  if (abs(dcx) > 32 || abs(dcy) > 32) return 0;
  const double tt = t / 256.0, back = 1.0 - tt;
  const int W = w1 * k, H = CAMH * k, X0k = N->X0 * k;
  double o2x = cur->o2x - back * (cur->o2x - prev->o2x), o2y = cur->o2y - back * (cur->o2y - prev->o2y);
  double o3x = cur->o3x - back * (cur->o3x - prev->o3x), o3y = cur->o3y - back * (cur->o3y - prev->o3y);
  if (cur->qFrac && prev->qFrac && !g_ctMotNoFrac) {
    o2x = prev->q2x + (cur->q2x - prev->q2x) * tt; o2y = prev->q2y + (cur->q2y - prev->q2y) * tt;
    o3x = prev->q3x + (cur->q3x - prev->q3x) * tt; o3y = prev->q3y + (cur->q3y - prev->q3y) * tt;
  }
  if (fabs(o2x - cur->o2x) > 32 || fabs(o2y - cur->o2y) > 32) { o2x = cur->o2x; o2y = cur->o2y; }
  if (fabs(o3x - cur->o3x) > 32 || fabs(o3y - cur->o3y) > 32) { o3x = cur->o3x; o3y = cur->o3y; }
  // each layer's scroll at t, in 1/k pixels (at t = 256 the frame's own: the camera's whole pixel, the offsets' floor) --
  // each the floor of its whole sum, camera and offset together, as fieldnative.c does: a layer held to the screen lands
  // exactly, never a quarter pixel off with a column of its other side at the edge
  #define FLK(p) ((long)floor((p) * k + 1e-9))
  double cdx, cdy; CtMotCamShift(cur, prev, tt, dcx, dcy, &cdx, &cdy);   // (its continuous place: CtMotFit)
  const double camXt = cs->bg1h + cdx, camYt = cs->bg1v + cdy;
  const long c1x = FLK(camXt), c1y = FLK(camYt);
  const long c2x = FLK(camXt + o2x) + (long)(cs->bg2h - cs->bg1h - cur->o2x) * k;
  const long c2y = FLK(camYt + o2y) + (long)(cs->bg2v - cs->bg1v - cur->o2y) * k;
  const long c3x = FLK(camXt + o3x) + (long)(cs->bg3h - cs->bg1h - cur->o3x) * k;
  const long c3y = FLK(camYt + o3y) + (long)(cs->bg3v - cs->bg1v - cur->o3y) * k;
  // the registers, as worldComposeAt reads them
  const uint8_t* wr = w->wram, *rz = owZp(w->wram);
  const int cgadsub = rz[0x0046], tmain = rz[0x0041], cgwsel = rz[0x0045];
  const int mathBg3 = (cgadsub & 0x04) != 0, mathHalf = (cgadsub & 0x40) != 0, mathSub = (cgadsub & 0x80) != 0;
  const int mathFix = !(cgwsel & 0x02), clip = (cgwsel >> 6) & 3, prevent = (cgwsel >> 4) & 3;
  const int fix[3] = { rz[0x0048] & 0x1F, rz[0x0049] & 0x1F, rz[0x0047] & 0x1F };
  const int bg3On = w->haveBg3 && (tmain & 0x04);
  // each object's shift at t (its place at t against where this frame drew it), in 1/k pixels: its own step floored as the
  // camera's, less the camera's
  int sx[256], sy[256];
  memset(sx, 0, sizeof sx); memset(sy, 0, sizeof sy);
  for (int i = 0; i < cur->nspr && CT_MOT_SPR + i < 256; i++) {
    int j = 0; while (j < prev->nspr && prev->sprKey[j] != cur->sprKey[i]) j++;
    sx[CT_MOT_SPR + i] = (int)-FLK(cdx); sy[CT_MOT_SPR + i] = (int)-FLK(cdy);   // (new, or a jump: its map place at t)
    if (j < prev->nspr) {                             // (new, or a jump: where this frame has it on the screen)
      int wx = owWrapD(cur->sprX[i] - prev->sprX[j], 1536), wy = owWrapD(cur->sprY[i] - prev->sprY[j], 1024);
      if (abs(wx) <= 32 && abs(wy) <= 32) {
        double sdx, sdy; CtMotSprShift(cur, i, prev, j, tt, wx, wy, &sdx, &sdy);
        sx[CT_MOT_SPR + i] = (int)(FLK(sdx) - FLK(cdx)); sy[CT_MOT_SPR + i] = (int)(FLK(sdy) - FLK(cdy)); }
    }
  }
  #undef FLK
  // the OBJ layer at t: colour index (0 = none) and priority
  static uint8_t* sci; static uint8_t* spr; static size_t sN;
  if (sN < (size_t)W * H) {
    free(sci); free(spr); sci = (uint8_t*)malloc((size_t)W * H); spr = (uint8_t*)malloc((size_t)W * H);
    sN = (sci && spr) ? (size_t)W * H : 0;
  }
  if (!sN) return 0;
  memset(sci, 0, (size_t)W * H);
  if (tmain & 0x10)
    for (int n = 0; n < N->n; n++) {
      const OwNatSpx* q = &N->s[n];
      int Xs = q->x * k + sx[q->tag], Ys = q->y * k + sy[q->tag];
      for (int j = 0; j < k; j++) {
        int Y = Ys + j; if ((unsigned)Y >= (unsigned)H) continue;
        for (int i = 0; i < k; i++) {
          int X = Xs + i; if ((unsigned)X >= (unsigned)W) continue;
          sci[(size_t)Y * W + X] = q->ci; spr[(size_t)Y * W + X] = q->pri;
        }
      }
    }
  const int bright = cur->bright;
  int Y;
  #pragma omp parallel for schedule(dynamic, 16)
  for (Y = 0; Y < H; Y++) {
    const int y1 = Y / k;
    const uint8_t* ownRow = cur->own + (size_t)y1 * w1; const uint8_t* fbRow = fb + (size_t)y1 * w1 * 3;
    uint8_t* o = out + (size_t)Y * W * 3;
    const int wy1 = (int)owFdiv(c1y + Y, k) + OW_BG_VLINE, wy2 = (int)owFdiv(c2y + Y, k) + OW_BG_VLINE;
    const int wy3 = (int)owFdiv(c3y + Y, k) + OW_BG_VLINE, wave = (cs->bg3hLineOn ? cs->bg3hLine[y1 < 240 ? y1 : 239] : cs->bg3h) - cs->bg3h;   // (rows' words: the capture's, below)
    for (int X = 0; X < W; X++, o += 3) {
      const int x1 = X / k;
      if (ownRow[x1] == CT_MOT_FIXED) { memcpy(o, fbRow + x1 * 3, 3); continue; }
      int p0 = -1, p1 = -1, p0bg = 5, p1bg = 5, cov = 0;
      for (int bg = 0; bg < 2; bg++) {
        if (!(tmain & (1 << bg))) continue;
        int wx = (int)owFdiv((bg ? c2x : c1x) + X - X0k, k), wy = bg ? wy2 : wy1;
        uint16_t chip = CtWorldStreamChip(N->stm, bg, wx, wy);
        int tl = chip & 0x3FF, pb = ((chip >> 10) & 7) * 16, tx = wx & 7, ty = wy & 7;
        if (chip & 0x4000) tx = 7 - tx;
        if (chip & 0x8000) ty = 7 - ty;
        int bi = (tl + 512) * 32 + ty * 2, kk = 7 - tx;
        uint8_t v4 = (uint8_t)(((w->vram[bi] >> kk) & 1) | (((w->vram[bi + 1] >> kk) & 1) << 1) |
                               (((w->vram[bi + 16] >> kk) & 1) << 2) | (((w->vram[bi + 17] >> kk) & 1) << 3));
        if (!v4) continue;
        cov |= (chip & 0x2000) ? (1 << bg) : (4 << bg);
        if (chip & 0x2000) { if (p1 < 0) { p1 = pb + v4; p1bg = bg; } }
        else if (p0 < 0) { p0 = pb + v4; p0bg = bg; }
      }
      int ci = p1 >= 0 ? p1 : p0, ml = p1 >= 0 ? p1bg : p0 >= 0 ? p0bg : 5;
      int v3 = 0, pr3 = 0, pb3 = 0;
      if (bg3On) v3 = worldBg3Px(w, (int)owFdiv(c3x + X - X0k, k) + wave, wy3, &pr3, &pb3);
      uint8_t c[3];
      if (ci < 0 && v3) {
        ci = pb3 + v3; ml = 2;
        if (mathBg3 && !mathFix)
          for (int ch = 0; ch < 3; ch++) { int o5 = w->pal[ci][ch] >> 3; if (mathHalf) o5 >>= 1; c[ch] = (uint8_t)((o5 << 3) | (o5 >> 2)); }
        else memcpy(c, w->pal[ci], 3);
      } else { if (ci < 0) ci = 0; memcpy(c, w->pal[ci], 3); }
      const size_t si = (size_t)Y * W + X;
      if (sci[si]) {
        int pri = spr[si];
        if (!((pri == 2 && (cov & 0x03)) || (pri < 2 && (cov & 0x0F)))) {
          memcpy(c, w->pal[sci[si]], 3); ml = (((sci[si] - 0x80) >> 4) & 7) >= 4 ? 4 : 6;
        }
      }
      if (v3 && pr3) {                                 // the clouds, over everything
        ml = 2;
        if (!mathBg3 || mathFix) memcpy(c, w->pal[pb3 + v3], 3);
        else for (int ch = 0; ch < 3; ch++) {
          int m5 = w->pal[pb3 + v3][ch] >> 3, s5 = c[ch] >> 3, o5 = mathSub ? m5 - s5 : m5 + s5;
          if (mathHalf) o5 >>= 1;
          if (o5 > 31) o5 = 31;
          if (o5 < 0) o5 = 0;
          c[ch] = (uint8_t)((o5 << 3) | (o5 >> 2));
        }
      }
      if (mathFix) {
        if (clip == 3) c[0] = c[1] = c[2] = 0;
        if (ml < 6 && (cgadsub & (1 << ml)) && prevent != 3)
          for (int ch = 0; ch < 3; ch++) {
            int o5 = c[ch] >> 3; o5 = mathSub ? o5 - fix[ch] : o5 + fix[ch];
            if (mathHalf) o5 >>= 1;
            if (o5 > 31) o5 = 31;
            if (o5 < 0) o5 = 0;
            c[ch] = (uint8_t)((o5 << 3) | (o5 >> 2));
          }
      }
      for (int ch = 0; ch < 3; ch++) o[ch] = bright >= 15 ? c[ch] : bright <= 0 ? 0 : (uint8_t)(c[ch] * bright / 15);
    }
  }
  return 1;
}

int g_owExitPosted = 0;  // the world's exit posts ($82, $83) ran this iteration: the load follows on the next

// The world's main loop, state 2 (C2/24D5: every exit, into a location or another world): its two posts before the JML.
// Under the rule they start after the NMI's pad latch (C2/84F9 `BIT $4212 / BNE` exits 20 cycles past the pad wait); the
// main loop runs free to C2/246D's `STA $4200` = 00, and from there the NMI is off and the cycles are real: C2/2470 ->
// C2/24F0's JSL is 2,178 master, and the $83's JSL at C2/2501 enters C7:0004 156 past the $82's RTL (measured on route
// leg 15, the world -> 078).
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
    m[0x1E00] = cmd[k]; m[0x1E01] = 0x00; m[0x1E02] = 0xFF; fieldSoundFlush(m);   // C2/24E3 / 24F4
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
                    mem7E[0x1E00], mem7E[0x1E01], mem7E[0x1E02], mem7E[0x1E03], mem7E[0x1E01]); }
  // ...and the background those NMIs leave the JSL is the world's: the HDMA is $420C = $4A (C2/0326, full NMI only), none
  // when $4A = 0, plus the DRAM refresh (40 cycles a line); the NMIs met run C2/015E-0344 at no beam cost (measured on
  // route leg 15). Not derived: $4A != 0 for this clock; the field's mean HDMA stays for it.
  if (g_ruleAudio) { CtAudioSetRulePost(a, 0, 0); if (!mem7E[0x4A]) CtAudioSetRuleHdma(a, mem7E, 1, 0, 0, -1); }
  CtAudioSetPostLine(a, 225);
  CtAudioService(a, mem7E);
  CtAudioLastPostRaster(a, &fr, NULL, NULL);
  { static int mt = -1; if (mt < 0) { const char* e = getenv("CT_MAILTRACE"); mt = (e && *e) ? 1 : 0; }
    if (mt) fprintf(stderr, "mailtrace   ENTRY posted -> $1E00=%02X (00 = the driver consumed it)\n", mem7E[0x1E00]); }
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
  if (s7) memset(s7 + 0x5E2D, 0xA5, 0x63AD - 0x5E2D);
}

OwLeadSlot g_owLead;
void owLeadSlotVisit(void* ctx) {
  OwLeadSlot* L = (OwLeadSlot*)ctx;
  World* w = L->wd;
  if (!w || !w->wram || L->hostRan) return;
  uint8_t* ram = w->wram;
  int wdx = 0, wdy = 0;
  // After an event the mover restarts where its script left the lead; stepping out of a vehicle, where C2/34AD left it
  // (`$0283` / `$0285`): the frame `$027E` comes back to 0 the lead's phase is 0 (C2/340E's compare against `$027F`) and
  // its handler runs the init C2/34F8 from that spot. The mover restarts there, at rest, on the cell boundary.
  if (*L->eventModule) {
    *L->eventModule = 0;
    w->mv.posX = w->mv.probeX = (uint16_t)(ram[0x0283] | (ram[0x0284] << 8));
    w->mv.posY = w->mv.probeY = (uint16_t)(ram[0x0285] | (ram[0x0286] << 8));
    w->mv.velX = w->mv.velY = 0; w->mv.phase = 1; w->mv.moving = 0;
  }
  if (*L->vehicleModule) {
    *L->vehicleModule = 0;
    w->mv.posX = w->mv.probeX = (uint16_t)(ram[0x0283] | (ram[0x0284] << 8));
    w->mv.posY = w->mv.probeY = (uint16_t)(ram[0x0285] | (ram[0x0286] << 8));
    w->mv.velX = w->mv.velY = 0; w->mv.phase = 1; w->mv.moving = 0;
    uint8_t* LB = ram + CtWorldLeadBlock(ram);
    LB[OWOBJ_XPOS] = ram[0x0283]; LB[OWOBJ_XPOS + 1] = ram[0x0284];
    LB[OWOBJ_YPOS] = ram[0x0285]; LB[OWOBJ_YPOS + 1] = ram[0x0286];
    CtWorldLeadReinit(ram);
  }
  uint8_t ph0 = w->mv.phase;
  // C2/3567 `LDA $027C / CMP #01 / BNE C2/35E0`: the pad is read in free roam only -- `$027C` as it stands in this slot.
  const int gate = ram[0x027C] == 1 && !L->fade && !L->menuPhase && !L->exitWait;
  int up = gate && L->up, down = gate && L->down, left = gate && L->left, right = gate && L->right;
  L->gate = gate;
  // C2/3567's other arms (disasm/notes/menu2_overworld_entry.md sec. 2.3): on the input frame (the mover's phase 1)
  // of free roam the lead reads the held remapped word $00F8 -- A (0x0080, unless `$1B32` is negative: C2/35E5) and
  // X (0x0040, C2/35F3: the main loop's menu poll) first, then Y (0x0001) with the storyline >= 0x49 -> `$027C = 9`
  // (C2/3605-3614, the exchange), then Select (0x0004) -> `$027C = 6` (C2/35FC, the world map), then the d-pad.
  // Both stores branch to the idle path C2/35B3, so the lead takes no step that frame.
  if (ph0 == 1 && gate) {
    uint16_t f8 = (uint16_t)(ram[0x00F8] | (ram[0x00F9] << 8));
    int aArm = (f8 & 0x0080) && !(w->entryLatch & 0x8000);     // 3577 BIT #0080 / 35E5 LDA $1B32 / BMI
    // C2/35EA-35F1 `LDA #03 / STA $027C`: the entrance is taken HERE, on the lead's input frame, with A HELD in $00F8
    // (the level, not a fresh press). MEASURED, the rule's cartridge, playthrough leg 105 (Zeal, world 1F5): A held
    // from f8783 while the lead walks up onto the skyway's cell (C2:3742, arrives f8785); the input frame after the
    // step takes it (state 3's eighteen NMIs, `$0100` = 185 at f8804, C2:24AF). The port entered on A's first frame
    // only, which fell inside the step, and walked on: the third skyway was taken 800 frames later.
    if (aArm) L->enterReq = 1;
    // ...and the store is the handler's own: `$027C` reads 3 from the lead's slot on, so the blocks after it in this pass --
    // the followers, C2/3B1B `$027C` not 0 / 1 -> the stand and the tick -- take no step, and the lead idles (35F1 BRA
    // ->35B3). MEASURED on the rule's cartridge, playthrough leg 76 (world 1F3, A on an entrance on f593): `$027C` 01 -> 03
    // on f593, the followers' Y `$0D88` / `$0DC8` 02B6 / 02A6 from f592 on and their +28 01 with the stand's script
    // (`$0D7B` = C3:E14C) on f593. The port stored the 3 after the pass: a pixel more and the walk's pose on that frame.
    if (aArm && L->enterOk) { CtWorldEntry en;
      if (CtWorldEntryDecode(ram, w->entryLatch, &en) && en.destLoc < 0x1F0) {
        ram[0x027C] = 0x03; up = down = left = right = 0; } }   // 35EC LDA #03 / STA $027C (THE EXIT IS THE LEAD'S)
    if (f8 && !aArm && !(f8 & 0x0040)) {
      uint8_t to = ((f8 & 0x0001) && CtWramGlb(fieldWram())[0x0000] >= 0x49) ? 0x09   // 3584 / 3607 CMP #49
                 : (f8 & 0x0004) ? 0x06 : 0;                                          // 358E BIT #0004
      if (to) { ram[0x027C] = to; up = down = left = right = 0; }
    }
  }
  CtWorldMoverFrame(&w->mv, ram, up, down, left, right, &wdx, &wdy);
  CtWorldStreamApply(&w->stm, &w->cam, ram, wdx, wdy);       // C2/36F7, the camera apply of the step
  // Mirror the camera back into $7E:00E3..$00EA (the two BGs' tile scrolls; the object scripts read them).
  for (int bg = 0; bg < 2; bg++) {
    uint16_t h = w->stm.e3[bg], v = w->stm.e7[bg];
    ram[0xE3 + bg * 2] = (uint8_t)h; ram[0xE4 + bg * 2] = (uint8_t)(h >> 8);
    ram[0xE7 + bg * 2] = (uint8_t)v; ram[0xE8 + bg * 2] = (uint8_t)(v >> 8);
  }
  // The lead's animation, in the handler's own order: the press installs the walk id, the blocked press the stand id,
  // an idle frame the stand id (or the fidget at $02B1 == $F0), and every path ends in the C2/0E1D tick. `dir` is the
  // ROM's d-pad priority Up > Down > Left > Right (C2/3593-35B0); with `$027C` != 1 the handler only ticks (C2/356C).
  { int dir = up ? 0 : down ? 1 : left ? 2 : right ? 3 : -1;
    if (!gate) dir = -2;
    int blocked = (ph0 == 1 && dir >= 0 && w->mv.phase == 1 && w->mv.velX == 0 && w->mv.velY == 0);
    // The lead's position lives in its block (+14/+18: C2/0F38 moves them) and that is what C2/0B53 copies into the
    // draw list: the block is given the mover's pixel before the tick that enqueues it -- the ROM's C2/3731 order --
    // and its phase byte +02 with it (1 = the input frame C2/3567, 2 = the step C2/36ED; C2/36EA's INC, C2/3757's
    // return).
    uint8_t* LB = ram + CtWorldLeadBlock(ram);
    LB[OWOBJ_XPOS] = (uint8_t)w->mv.posX; LB[OWOBJ_XPOS + 1] = (uint8_t)(w->mv.posX >> 8);
    LB[OWOBJ_YPOS] = (uint8_t)w->mv.posY; LB[OWOBJ_YPOS + 1] = (uint8_t)(w->mv.posY >> 8);
    LB[2] = (uint8_t)w->mv.phase;
    CtWorldLeadAnimFrame(ram, dir, ph0, blocked, w->pfac);
    // C2/3745-3757: the frame the step arrives (the mover's phase 2 -> 1), the handler pushes the lead's position onto
    // its trail ring -- after its tick (3731), before the followers' blocks read it in the pass.
    if (ph0 == 2 && w->mv.phase == 1) { CtWorldLeadRingPush(ram); CtWorldLeadArrive(ram); }
    w->pfac = LB[0x28] & 3;                                    // the facing IS +28 & 3
  }
  w->prevPhase = w->mv.phase;
  // The commit arms' mirrors (C2/34F3, 352D, 3742, 384F, 38EF): the live position into $0283 / $0285, then C2/3ACB's
  // 8-pixel cells into $0102 / $0103 (the save's record).
  ram[0x0283] = (uint8_t)w->mv.posX; ram[0x0284] = (uint8_t)(w->mv.posX >> 8);
  ram[0x0285] = (uint8_t)w->mv.posY; ram[0x0286] = (uint8_t)(w->mv.posY >> 8);
  ram[0x0102] = (uint8_t)(w->mv.posX >> 3);
  ram[0x0103] = (uint8_t)(w->mv.posY >> 3);
}
