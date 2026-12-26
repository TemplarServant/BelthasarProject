// host_world.c - the overworld in the Belthasar program: the world loader (C2/2C1D and its OBJ half), the placement on
// entry, the frame's parts its picture is drawn from (frame.h; the drawers are world_pic.c) and the load costs.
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
#include "frame.h"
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
#include "world_pic.h"
#include "world_ram.h"
#include "menu_ram.h"
#include "battle_ram.h"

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



// The frame's palette part for the world (frame.h): World.cgw as the picture takes it, refreshed wherever cgw is written.
CtFramePalette g_owFramePalette;
void worldPalRefresh(World* w, int from, int to) {
  for (int c = from; c < to; c++) ctFramePaletteSet(&g_owFramePalette, c, w->cgw[c]);
  g_owFramePalette.valid = 1;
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
  w->wram[WR_ENTRANCE_REC_COUNT] = (uint8_t)nrec;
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
  // blocks and tiles; CtWorldLandCells's ext.
  if (w->world == 7) {
    for (int k = 0; k < 8; k++) {
      uint32_t l0 = 0;
      const uint8_t* b0 = CtAssetGet(a, CT_ASSET_WORLD, (uint32_t)k, &l0);
      if (b0 && l0 >= 6 + 2 * 6144 && b0[1] == k && k != 7) { w->extSrc[k][0] = b0 + 6; w->extSrc[k][1] = b0 + 6 + 6144; w->extOn = 1; }
    }
  }
  w->pfac = 1; w->ppar = 0; w->prevPhase = 1;
  w->have = 1;
  if (getenv("WORLD_DBG")) {
    int na = 0;                                         // objSnap, not wram: the blocks reach $0B30 only
    for (int bb = 0; bb < 0x1000; bb += OWOBJ_STRIDE)   // in worldEnterAt
      if ((w->objSnap[bb] | (w->objSnap[bb + 1] << 8)) == OWOBJ_CLASS_VM) na++;
    printf("worldInit: world %d fmt %d, ambient objs=%d\n", b[1], b[0], na);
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
// C2/03EF: the NMI's VRAM queue emptied (`STZ $5E / STZ $5F`, `$60-$DF` = 0) and the staging pointer back at $7E:F000. The
// world's three ways back call it after their blocks (C2/2560 the menu's, C2/265B the gauge's, C2/25F0 the map's): an upload
// that was waiting when they left is not made.
void worldUploadQueueEmpty(uint8_t* wr) {
  wr[0x5E] = 0; wr[0x5F] = 0; wr[0xE0] = 0x00; wr[0xE1] = 0xF0; wr[0xE2] = 0x7E; memset(wr + 0x60, 0, 0x80);
}
void worldReloadMenuScratch(CtAssets* a, World* w) {
  uint32_t blen = 0;
  worldClearHdmaArea(w->wram);                            // C2/2C96 JSR C2/2BFB
  if (w->wram) { w->wram[WR_BG3_WAVE_TABLE_TOP] = 0x25; w->wram[WR_BG3_WAVE_TABLE_TOP + 1] = 0xA9; }   // C2/2C99-2C9E `LDA #A925 / STA $7EA916`
  if (w->cam.waveTop) w->cam.waveTop = 0xA925;            // ...and the drift's copy of it (0: a world without C2/7652)
  const uint8_t* b = CtAssetGet(a, CT_ASSET_WORLD, (uint32_t)w->world, &blen);
  if (!b || blen < 20503 || !w->wram) return;
  const uint8_t* p = b + 6 + 6144 + 6144;                 // past the two grids ($4000, $5800: C2/2E72's stash)
  memcpy(w->wram + 0x3000, p, 2048); p += 2048;           // BG1's block definitions
  memcpy(w->wram + 0x3800, p, 2048); p += 2048;           // BG2's
  p += 512;                                               // ($7F:8C00, the palettes: not the menu's)
  memcpy(w->wram + 0x7000, p, 512);
}

// C2/2C50 + C2/2F0F: the overworld's song on entry (disasm/notes/overworld_music.md). The loader script's dispatch at
// $7F:040C takes the zoning arm (`34 0F 2F`) or, on $0104 & $80, a loader whose first op `3D <song>` plays it; this
// walks the dispatch over the seed's script bytes. overworld.md, "Host drawing notes".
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
  uint8_t song = host[MR_FIELD_SONG_ID];                                  // C2/2C50-2C54: seed from the field shadow
  host[0x02AE] = song;
  { uint8_t scripted;                                           // the dispatch, before the zoning arm
    // (Under the bootstrap the loader script runs and plays its `3D <song>` itself, in the world's first pass: MEASURED,
    // route leg 00, the opening's `10 11 FF FF` on f894 only. Posting it here too sent it twice, the first 41 frames early.)
    if (!owBootstrapObjects() && worldIntroLoaderSong(host, &scripted)) {
      CtWorldScriptPlaySong(host, scripted);                    // C2/18F1, the loader's own `3D <song>`
      { static int mt = -1; if (mt < 0) { const char* e = getenv("CT_MAILTRACE"); mt = (e && *e) ? 1 : 0; }
        if (mt) fprintf(stderr, "mailtrace   ENTRY loader-script song %02X ($0104=%02X) $1E00=%02X %02X %02X %02X\n",
                        scripted, host[MR_FIELD_LEAD_FACING], host[BR_SOUND_CMD], host[BR_SOUND_CMD + 1], host[BR_SOUND_CMD + 2], host[BR_SOUND_CMD + 3]); }
      fieldSoundFlush(host);                                    // C2/2F49's JSL, same as the zoning arm
      if (getenv("CT_OWSONG"))
        printf("owsong: loader script $0104=%02X -> PLAY song %02X (no zoning)\n", host[MR_FIELD_LEAD_FACING], scripted);
      return;
    } }
  // Under the bootstrap the loader script is the only poster: its dispatch falls through to the zoning arm `34 0F 2F`
  // (C2/2F0F in world.c obNative, which stages and posts in the world's first pass) or jumps to a loader that plays
  // its own song (`3D`) or none. The ROM has no other entry post. Only a replayed snapshot, which skips the script,
  // keeps the host's entry post below.
  if (!host[0x101ED]) {                                         // C2/2F0F: $7F01ED == 0 -> zone it
    uint8_t region = CtWorldRegion(w->wram, cell8x >> 1, cell8y >> 1);   // C2/2F15-2F24
    song = w->wram[WR_REGION_SONG + region];                            // C2/2F25
  }
  if (!owBootstrapObjects()) {
  if (!host[0x101ED]) host[0x02AE] = song;
  host[BR_SOUND_CMD + 1] = song;                                          // C2/2F28 / 2F34
  host[BR_SOUND_CMD + 2] = 0xFF; host[BR_SOUND_CMD + 3] = 0x80;                     // C2/2F3F-2F46
  host[BR_SOUND_CMD] = 0x10;                                          // C2/2F3A: last -- the command byte is
                                                                // what the driver polls (audio_commands.md)
  { static int mt = -1; if (mt < 0) { const char* e = getenv("CT_MAILTRACE"); mt = (e && *e) ? 1 : 0; }
    if (mt) fprintf(stderr, "mailtrace   ENTRY staged $1E00=%02X %02X %02X %02X (song %02X) buf=%p\n",
                    host[BR_SOUND_CMD], host[BR_SOUND_CMD + 1], host[BR_SOUND_CMD + 2], host[BR_SOUND_CMD + 3], song, (void*)host); }
  // C2/2F49 `JSL $C7:0004`: the entry posts its own command here, not through the $1BEC request queue (C2/2ED9's
  // path, for the ambient requesters), so the per-frame overworld post can gate on $1BEC without losing it.
  fieldSoundFlush(host);
  { static int mt = -1; if (mt < 0) { const char* e = getenv("CT_MAILTRACE"); mt = (e && *e) ? 1 : 0; }
    if (mt) fprintf(stderr, "mailtrace   ENTRY posted -> $1E00=%02X (00 = the driver consumed it)\n",
                    host[BR_SOUND_CMD]); }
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
           song, host[MR_FIELD_SONG_ID]);
}

// An overworld's objects: the ROM allocates one object (class $0F63, script $7F:0400) and its script builds the rest
// (sequence_table.md sec. 9). objSnap is a harness fixture (`--loadwram`, CT_OWBOAT_SHOT; CT_OWSNAP=1 forces it).
// overworld.md, "Host drawing notes".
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
// C2/2D91, from the loader's OBJ half (C2/2D6A): from story D4 ($7F:0000 >= D4) the Black Omen's picture on worlds
// 1F0 / 1F1 / 1F2 / 1F6 -- C2/7B5A's sheet to VRAM (C2/2D70), C2/7B7F's OBJ palette, C2/7B9F's packet into $7E:C600.
// With `cyc` it returns the load's cycles and writes nothing. overworld.md, "Host drawing notes".
static long owBlackOmenArt(World* w, const uint8_t* rom, long romLen, long* cyc) {
  if (!w || !w->wram || !rom) return 0;
  const uint8_t* f7 = w->wram + 0x10000;
  int loc = (w->wram[MR_FIELD_LOCATION] | (w->wram[MR_FIELD_LOCATION + 1] << 8)) & 0x1FF;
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
    unsigned id = w->wram[BR_PARTY_CHAR_ID + i];
    OW_MVN7F(0xB000 + i * 0x400, (uint16_t)(0x9000 + (id << 10)), 0x400);   // C2/2BBC
    OW_MVN7F(0xBC00 + i * 0x40, (uint16_t)(0xAC00 + (id << 6)), 0x40);      // C2/2BCF
    OW_MVN7F(0xBE00 + i * 0x40, (uint16_t)(0xAE00 + (id << 6)), 0x40);
  }
  memcpy(w->vram + 0x2000, f7 + 0xB000, 0x1000);                            // C2/2CDC: $1000 bytes -> VRAM word $1000
  // C2/2CDF JSR C2/27DE: seven packets ($C6:FE20, ids [$ED+0..6]) into $7F:9000 + k x $1000; C2/2CEE JSR C2/2826: id
  // [$ED+8] into $7F:9000; C2/2CFF JSR C2/2854: id [$ED+$14] ($C6:FF40) into $7F:9000. A set bit 7 keeps what is there.
  // Only the WRAM they leave matters here (a later field sprite may read it). overworld.md, "Host drawing notes".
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
  for (int i = 0; i < 3; i++) OW_MVN7F(0x8D80 + i * 0x20, (uint16_t)(0x8E00 + (w->wram[BR_PARTY_CHAR_ID + i] & 0xFF) * 32), 16);
  #undef OW_MVN7F
  static const uint16_t grey[4] = { 0x0000, 0x14A5, 0x294A, 0x6B5A };        // C2/2D13: OBJ palette 0's first four
  for (int i = 0; i < 4; i++) { f7[0x8D00 + i * 2] = (uint8_t)grey[i]; f7[0x8D01 + i * 2] = (uint8_t)(grey[i] >> 8); }
  // C2/2D2D: `LDX #8C00 / LDY #0920 / LDA #0200 / MVN $00,$7F` -- the CGRAM SHADOW the NMI uploads (C2/01A6), $201 bytes --
  // then `LDX #F620 / LDY #0B00 / LDA #0020 / MVN $00,$C6`, whose last byte lands on $0B20 again (row 0's object count).
  // After it the loader DMAs $7F:8C00 to CGRAM itself, which is the cgw fill below.
  for (int k = 0; k < 0x201; k++) w->wram[WR_CGRAM_SHADOW + k] = f7[0x8C00 + k];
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
  // C2/012F, the world loader's direct-page init: `MVN` zero-fills $0000-$00EE, then $1C = 80, $1E = 09, $2D = $33 = 01,
  // `INC $3B / INC $3D`, and the TM / TS shadows $41 = 17 / $42 = 13 (the NMI's C2/027D-0284), set before any object
  // script can change them. overworld.md, "Host drawing notes".
  memset(w->wram + 0x0000, 0, 0xEF);                   // C2/0132-2013D `STZ $00 / LDX #0000 / LDY #0001 / LDA #00EE / MVN`
  w->wram[WR_FORCE_BLANK] = 0x80; w->wram[WR_BGMODE_SHADOW] = 0x09;      // C2/0143-014A
  w->wram[WR_M7A_SHADOW + 1] = 0x01; w->wram[WR_M7D_SHADOW + 1] = 0x01;      // C2/014B-0151
  w->wram[WR_WH0_SHADOW]++; w->wram[WR_WH2_SHADOW]++;                // C2/0151-0154 (INC, on the zeroed bytes)
  // C2/003A JSR C2/03EF, between the direct-page init and C2/1DB5: the NMI's VRAM queue starts empty and the staging
  // pointer at $7E:F000 -- `STZ $5E / STZ $5F / LDX #F000 / STX $E0 / LDA #7E / STA $E2`. The streaming stages through
  // ($E0) and appends to the queue at $60 + $5F (world.c owStreamCol / owStreamRow).
  worldUploadQueueEmpty(w->wram);
  // C2/003D JSR C2/1DB5, the last step before the loader (C2/23A8): `STZ $0920,X` over $0920-$0B1F and `STZ $0B20,X` over
  // $0B20-$0B2F, 16-bit stores. The CGRAM shadow and the palette rows' object counts start from zero (a count left by
  // the field would end the 1000 A.D. row-8 fade on its first step).
  memset(w->wram + 0x0920, 0, 0x0B30 - 0x0920);
  // C2/26D6: the flag block comes from the story page -- `LDX #01F0 / LDY #1BA7 / LDA #000F / MVN $00,$7F` (16 bytes
  // $7F:01F0 -> $7E:1BA7), then `LDA $7F0000 / STA $1BA6`, which replaces the blob's byte there. The bootstrap tests
  // these flags to pick its object set (sequence_table.md sec. 9.12). The ROM runs it at C2/23BA, before the $027C
  // dispatch (C2/23D8) whose arms call C2/2C93 (C2/2563 / 25F3 / 266E), the sprites' and palettes' load below: there
  // C2/2DE1 reads `$1BA8` bit 7 for where 1F1's Black Omen palette goes ($0A60 when set, else $0A80). Copied later, it
  // read the last world's flags (playthrough leg 137j: back on 1F1 after Fiona's Villa, $7F:01F1 had changed and the
  // palette landed on row $0A80, over the colours of another sprite).
  memcpy(w->wram + 0x1BA7, w->wram + 0x101F0, 16);
  w->wram[WR_STORYLINE] = w->wram[0x10000];
  worldLoadObjFromRom(w);                              // C2/2768 + C2/2B61 + C2/2882: the sprites and their palettes
  // C2/23AB JSR C2/232D, between C2/26A8 and C2/0BF6: `STZ $1B30 / STZ $1B31` -- the cursor of the objects' random byte
  // C2/2336 (`LDX $1B30 / LDA $C0FE00,X / INC $1B30`) starts at 0 on every world load; the gulls' aim (C2/7575) and
  // launch (C2/7598) read it.
  w->wram[WR_RNG_TABLE_CURSOR] = 0; w->wram[0x1B31] = 0;
  CtWorldDrawListInit(w->wram);                        // C2/0BF6 (C2:23AE): the draw list's node template
  CtWorldDrawListReset(w->wram);
  CtWorldOamBuild(w->wram, w->cam.bg2h, w->cam.bg2v);                            // an empty list: every entry parked at Y = $E0
  owGhostReset();                                      // (a new world: no gull of the last one goes on)
  owLatchShow(w);
  w->wram[WR_TM_SHADOW] = 0x17;                              // C2/0155 TM = BG1+BG2+BG3+OBJ
  w->wram[WR_TS_SHADOW] = 0x13;                              // C2/0159 TS = BG1+BG2+OBJ
  CtWorldEnter(&w->cam, &w->mv, px >> 3, py >> 3);
  if (!g_owCaptureStart) worldEnterSong(w, px >> 3, py >> 3);   // a capture's song is already playing on its seeded SPC
  worldClearHdmaArea(w->wram);                         // C2/2C7A JSR C2/2BFB, before C2/09C5's two maps
  // The two layers' scroll cells `$E3,X` / `$E7,X` stand before the rebuild reads them (C2/09DB `LDA $E3,X / ASL x3 /
  // STA $20,X`, C2/09E2 `LDA $E7,X / ASL x3 / STA $26,X`); `$0027` is the fight loop's counter afterwards (C1/8121).
  // overworld.md, "Host drawing notes".
  for (int bg = 0; bg < 2; bg++) {
    const uint16_t h = (uint16_t)((bg ? w->cam.bg2h : w->cam.bg1h) >> 3), v = (uint16_t)((bg ? w->cam.bg2v : w->cam.bg1v) >> 3);
    w->wram[0xE3 + bg * 2] = (uint8_t)h; w->wram[0xE4 + bg * 2] = (uint8_t)(h >> 8);
    w->wram[0xE7 + bg * 2] = (uint8_t)v; w->wram[0xE8 + bg * 2] = (uint8_t)(v >> 8);
  }
  CtWorldTilemapBuild(&w->stm, w->wram, &w->cam);
  w->entryLatch = 0xFFFF;
  // C2/23B4 `STZ $1BEC` / C2/23B7 `STZ $1BF6`, after C2/0471 and before C2/26D6: the fade objects' mutex starts free
  // (the fade-in C2/2105 ends without lighting the world on a set $1BF6, C2/2116). overworld.md, "Host drawing notes".
  if (!g_owCaptureStart) { w->wram[WR_SOUND_REQ_PENDING] = 0; w->wram[WR_FADE_MUTEX] = 0; }   // (a capture's mid-world WRAM keeps its own)
  // (C2/26D6's flag block was copied before the sprites' load, above.)
  // The object set is built by the bootstrap script, not replayed from the snapshot (owBootstrapObjects).
  if (owBootstrapObjects()) {
    // C2/2C1D's zeroing block, the part the object scripts key off: the world comes up as a
    // cutscene and its own script opts into free roam with `13 7C 02 01`.
    w->wram[MR_WORLD_LOOP_STATE] = 0;
    // 2C20-2C38 and 2C44-2C4D: the module's second byte, the scanner's state ($0280-$0282), the banner's name and its
    // clear request ($1B58 / $1B59), `$1BF7`, and the scanner's three finds ($1B32 / $1B34 / $1B36 = FFFF); 2C57-2C59
    // `LDA #04 / TRB $0294`. None of them keeps the field's value (a stale $1B58 would draw a place-name banner).
    w->wram[0x027D] = 0;
    w->wram[WR_EVENT_MODE] = w->wram[WR_EVENT_MODE_SEEN] = w->wram[WR_CELL_SCAN_FLAGS] = 0;
    w->wram[WR_PLACE_NAME_ID] = w->wram[WR_PLACE_NAME_REDRAW] = 0;
    w->wram[WR_PLACARD_COUNTER] = 0;
    memset(w->wram + 0x1B32, 0xFF, 6);
    w->wram[WR_EPOCH_FLAGS] &= (uint8_t)~0x04;
    // 2C3B-2C41 `STZ $02B1 / $02B2 / $02B3`: the lead's and the two followers' idle counters (the fidget at $F0,
    // C2/35BD / C2/3C97 / 3CB7) start from zero on every world load, not from what the field left there.
    w->wram[WR_IDLE_COUNTER] = w->wram[0x02B2] = w->wram[0x02B3] = 0;
    // C2/0471: `LDX #0B30 / STX $4E / LDY #0040 / REP #20 / STZ $0000,X / TXA / CLC / ADC #0040 / TAX / DEY / BNE` -- the
    // class word of each of the 64 blocks, nothing else: the other 62 bytes keep the field's object page until an
    // allocation writes them. overworld.md, "Host drawing notes".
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
  // ...and the fade those blocks are in the middle of. The capture instant (saves/field_re/start_scene.state) has world 0's `29 06`
  // fade-in object live -- block $0C30, class $2105, state 2, +3 = 03, rate 06 -- with `$1C = 00`, `$1D = 03` and the
  // mutex `$1BF6 = 01`; those three bytes sit outside the block span, so they are seeded from the same instant.
  if (w->haveIntroSnap) { w->wram[0x1C] = 0x00; w->wram[0x1D] = 0x03; w->wram[WR_FADE_MUTEX] = 0x01; }
}

int g_owNoMarker = 0;     // 1 = the overworld runs as a cutscene (the intro pan): no lead object, $027C = 0

// The camera the picture is drawn with: the NMI's latch once there is one (see the World struct).
static inline const CtWorldCam* owPicCam(const World* w) { return w->haveShow ? &w->camShow : &w->cam; }
// OBSEL ($2101) as each screen writes it: $60 on every world (16 / 32 pixel sprites from VRAM word 0, C2/6AB8), $03 inside
// the time gauge (8 / 16 from word $6000, C2/6A41), $63 on the world map.
#define OW_OBSEL 0x60
#define OW_OBSEL_GAUGE 0x03
#define OW_OBSEL_MAP 0x63
// The frame's sprite part (frame.h) for the world: the OAM the raster shows (w->oamShow) decoded with OBSEL `obsel` (the
// sizes and the two name tables' VRAM words), and the 512 OBJ tiles those name tables hold, as colour indexes.
static void owObjsDecode(CtFrameObjs* fo, const World* w, uint8_t obsel, const CtFramePalette* fp) {
  static const int kSizes[8][2] = { { 8, 16 }, { 8, 32 }, { 8, 64 }, { 16, 32 }, { 16, 64 }, { 32, 64 }, { 16, 32 }, { 16, 32 } };
  const int* sizes = kSizes[(obsel >> 5) & 7];                 // ppu.c spriteSizes
  const uint8_t* o = w->oamShow;
  fo->nfig = 0;
  for (int r = 0; r < 8; r++) memcpy(fo->pal[r], fp->rgb[0x80 + r * 16], 16 * 3);   // (the OBJ rows, CGRAM $80-$FF)
  for (int i = 0; i < 128; i++) {
    CtFrameObj* q = &fo->e[i];
    int hi = (o[0x200 + (i >> 2)] >> ((i & 3) * 2)) & 3, x = o[i * 4] | ((hi & 1) << 8);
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
static int g_owPlacardDx, g_owPlacardDy, g_owPlacardN, g_owPlacardName[8];
// The era placard's pieces (a mod: the widescreen / the taller picture move them), told by their place and name.
static int owPlacardAt(int y, int tile) {
  if ((!g_owPlacardDx && !g_owPlacardDy) || y < 184 || y > 200) return 0;
  for (int k = 0; k < g_owPlacardN; k++) if (g_owPlacardName[k] == tile) return 1;
  return 0;
}
// The world's sprite part, once a frame: after the pass and the placard's search, before the first compose.
static void owFrameObjsFill(CtFrameWorldObjs* fo, const World* w, const CtFramePalette* fp) {
  _Static_assert(CT_FRAME_FREE_MAX >= CT_OW_WIDE_MAX, "the part holds every piece of the build");
  owObjsDecode(&fo->o, w, OW_OBSEL, fp);
  fo->placardDx = g_owPlacardDx; fo->placardDy = g_owPlacardDy;
  for (int i = 0; i < 128; i++) {
    const CtFrameObj* q = &fo->o.e[i];
    const int own = w->oamKeyShow[i] >= 0;
    fo->placard[i] = (uint8_t)owPlacardAt(q->y, q->tile);
    fo->key[i] = own ? w->oamKeyShow[i] : 0x10000 + i;
    fo->ox[i] = own ? w->oamPosShow[i][0] : q->x; fo->oy[i] = own ? w->oamPosShow[i][1] : q->y;
  }
  fo->pieceN = w->wideShowN;
  for (int k = 0; k < fo->pieceN; k++) {
    const CtWorldPiece* P = &w->wideShow[k]; CtFrameObjFree* q = &fo->piece[k];
    const int plc = owPlacardAt(P->y, P->word & 0x1FF);
    q->x = (int16_t)(P->x + (plc ? g_owPlacardDx : 0)); q->y = (int16_t)(P->y + (plc ? g_owPlacardDy : 0));
    q->tile = (uint16_t)(P->word & 0x1FF); q->size = (P->size & 1) ? 32 : 16;
    q->hflip = (P->word & 0x4000) != 0; q->vflip = (P->word & 0x8000) != 0;
    q->pal = (uint8_t)((P->word & 0x0E00) >> 9); q->prio = (uint8_t)((P->word & 0x3000) >> 12);
    q->key = P->key; q->ox = P->ox; q->oy = P->oy;
  }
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
  unsigned p = (i < 112) ? (unsigned)(wram[WR_HDMA_TABLE2 + 1] | (wram[WR_HDMA_TABLE2 + 2] << 8)) + (unsigned)i
                         : (unsigned)(wram[WR_HDMA_TABLE2 + 4] | (wram[WR_HDMA_TABLE2 + 5] << 8)) + (unsigned)(i - 112);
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

// The overworld's op 4E far call, native (wipe.h CtOwWindowObject) with the ROM the engine loaded.
CtWipeStory g_owWipeStory;                // its wipe, for the picture (field_state.c owCurtainFill)
int owWindowCallHook(uint8_t* ram128, uint32_t target) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  CtWipeStoryStands(&g_owWipeStory, ram128);
  const int r = CtOwWindowObject(rom, rl, ram128, target);
  if (!r) CtWipeStoryStep(&g_owWipeStory, ram128);
  return r;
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
  const CtWorldCam* cs = owPicCam(w);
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
  const CtWorldCam* cs = owPicCam(w);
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
}
// The era placard's pieces: the descriptor its own script parked on, and how far the picture's shape moves them (a mod:
// it keeps its place against the picture's left and bottom edges).
static void owPlacardFind(const World* w, int W, int H) {
  g_owPlacardDx = 0; g_owPlacardDy = 0; g_owPlacardN = 0;
  if ((W <= CAMW && H <= CAMH) || !w->wram) return;
  for (int b = OWOBJ_BASE; b < OWOBJ_END && !g_owPlacardN; b += OWOBJ_STRIDE) {
    const uint8_t* B = w->wram + b;
    if ((B[0] | (B[1] << 8)) != OWOBJ_CLASS_VM || B[OWOBJ_ATTR] != 0x31 || B[OWOBJ_ANIMBK] != 0xC3) continue;
    if (CtWorldAnimIdForPtr(B[OWOBJ_ANIM] | (B[OWOBJ_ANIM + 1] << 8), 0x75, 0x7B) < 0) continue;
    int dx, dy, nm, fl, n = CtWorldAnimPiece(B, 0, &dx, &dy, &nm, &fl);
    for (int q = 0; q < n && q < 8; q++) { CtWorldAnimPiece(B, q, &dx, &dy, &nm, &fl); g_owPlacardName[g_owPlacardN++] = nm; }
    g_owPlacardDx = -(W - CAMW) / 2;
    g_owPlacardDy = H - CAMH - (H - CAMH) / 2;   // (the bottom band's lines)
  }
}
// The whole world as the frame's map (frame.h CtFrameWorldLand), under the camera the picture is drawn at.
static void owFrameLandFill(CtFrameWorldLand* ld, const World* w, const uint8_t* const ext[2]) {
  _Static_assert(CT_LAND_COLS == CT_WORLD_COLS && CT_LAND_ROWS == CT_WORLD_ROWS, "the frame's land is the world's grid");
  if (!w->wram) return;
  const CtWorldCam* cs = owPicCam(w);
  CtWorldLandCells(w->wram, ext, ld->cell);
  ld->camX[0] = cs->bg1h; ld->camX[1] = cs->bg2h; ld->camY[0] = cs->bg1v; ld->camY[1] = cs->bg2v;
}
// The streamed cells the 224 lines show against the whole world's: how many are not the same.
long owLandCompare(const CtFrameWorld* fr) {
  const CtFrameWorldLand* ld = &fr->land;
  long bad = 0;
  for (int bg = 0; bg < 2; bg++)
    for (int r = (ld->camY[bg] + 1) >> 3; r <= (ld->camY[bg] + CAMH) >> 3; r++)
      for (int c = ld->camX[bg] >> 3; c <= (ld->camX[bg] + CAMW - 1) >> 3; c++)
        bad += fr->map.cell[bg][(r & 31) * 64 + (c & 63)] != ld->cell[bg][(r % CT_LAND_ROWS) * CT_LAND_COLS + c % CT_LAND_COLS];
  return bad;
}
// The overworld's frame (frame.h CtFrameWorld): once a frame, after the world's pass and before the first compose.
CtFrameWorld g_owFrame;
void owFrameFill(CtFrameWorld* fr, const World* w, const CtFrameWindows* win, const OwFrameAsk* ask) {
  fr->pal = &g_owFramePalette; fr->win = win; fr->level = ask->level;
  owFrameLinesFill(&fr->lines, w);
  const int mode7 = (fr->lines.bgmode & 7) == 7;
  fr->kind = ask->scripted && fr->lines.on && mode7 ? CT_WORLD_MAP : ask->kind;   // ($1E = 07 by a script: world 0's defeat scene)
  fr->W = ask->W; fr->H = mode7 ? CAMH : ask->H;       // (no lines past the 224 under a mode-7 picture)
  owFrameMapFill(&fr->map, w, fr->W > CAMW);
  owPlacardFind(w, fr->W, fr->H);
  owFrameObjsFill(&fr->objs, w, fr->pal);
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
}
// Bank C2's NMI on after an NMI-off stretch (`LDA #81 / STA $4200`, then C2/046E's wait for `$4B`): C cycles cross
// floor(C / F) vblanks, and the NMI comes a frame earlier when the stretch ends inside the vblank it last crossed
// (*early). Returns the frames with no NMI. overworld.md, "Host drawing notes".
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
    w->mv.posX = w->mv.probeX = (uint16_t)(ram[WR_PARTY_X] | (ram[WR_PARTY_X + 1] << 8));
    w->mv.posY = w->mv.probeY = (uint16_t)(ram[WR_PARTY_Y] | (ram[WR_PARTY_Y + 1] << 8));
    w->mv.velX = w->mv.velY = 0; w->mv.phase = 1; w->mv.moving = 0;
  }
  if (*L->vehicleModule) {
    *L->vehicleModule = 0;
    w->mv.posX = w->mv.probeX = (uint16_t)(ram[WR_PARTY_X] | (ram[WR_PARTY_X + 1] << 8));
    w->mv.posY = w->mv.probeY = (uint16_t)(ram[WR_PARTY_Y] | (ram[WR_PARTY_Y + 1] << 8));
    w->mv.velX = w->mv.velY = 0; w->mv.phase = 1; w->mv.moving = 0;
    uint8_t* LB = ram + CtWorldLeadBlock(ram);
    LB[OWOBJ_XPOS] = ram[WR_PARTY_X]; LB[OWOBJ_XPOS + 1] = ram[WR_PARTY_X + 1];
    LB[OWOBJ_YPOS] = ram[WR_PARTY_Y]; LB[OWOBJ_YPOS + 1] = ram[WR_PARTY_Y + 1];
    CtWorldLeadReinit(ram);
  }
  uint8_t ph0 = w->mv.phase;
  // C2/3567 `LDA $027C / CMP #01 / BNE C2/35E0`: the pad is read in free roam only -- `$027C` as it stands in this slot.
  const int gate = ram[MR_WORLD_LOOP_STATE] == 1 && !L->fade && !L->menuPhase && !L->exitWait;
  int up = gate && L->up, down = gate && L->down, left = gate && L->left, right = gate && L->right;
  L->gate = gate;
  // C2/3567's other arms (menu2_overworld_entry.md sec. 2.3): on the input frame (the mover's phase 1) of free roam the
  // lead reads the held word $00F8 -- A (0x0080, unless `$1B32` is negative: C2/35E5) first, then X (0x0040) -> `$027C =
  // 5` (C2/35F3), then Y (0x0001) with the storyline >= 0x49 -> `$027C = 9` (C2/3605-3614), then Select (0x0004) ->
  // `$027C = 6` (C2/35FC), then the d-pad. The three stores branch to the idle path C2/35B3. Inside a step (phase 2)
  // nothing is read: a press that ends there is lost, one still held is met on the next cell.
  if (ph0 == 1 && gate) {
    uint16_t f8 = (uint16_t)(ram[BR_JOYPAD_HELD_WORD] | (ram[BR_JOYPAD_HELD_WORD + 1] << 8));
    int aArm = (f8 & 0x0080) && !(w->entryLatch & 0x8000);     // 3577 BIT #0080 / 35E5 LDA $1B32 / BMI
    // C2/35EA-35F1 `LDA #03 / STA $027C`: the entrance is taken here, on the lead's input frame, with A held in $00F8
    // (the level, not a fresh press). overworld.md, "Host drawing notes".
    if (aArm) L->enterReq = 1;
    // ...and the store is the handler's own: `$027C` reads 3 from the lead's slot on, so the blocks after it in this pass
    // (the followers, C2/3B1B) take no step, and the lead idles (35F1 BRA ->35B3). overworld.md, "Host drawing notes".
    if (aArm && L->enterOk) { CtWorldEntry en;
      if (CtWorldEntryDecode(ram, w->entryLatch, &en) && (en.destLoc < 0x1F0 || en.destLoc == OW_ENTRY_EVENT)) {
        ram[MR_WORLD_LOOP_STATE] = 0x03; up = down = left = right = 0; } }   // 35EC LDA #03 / STA $027C (THE EXIT IS THE LEAD'S)
    if (f8 && !aArm) {
      uint8_t to = (f8 & 0x0040) ? 0x05                                              // 357F / 35F3: X, the menu
                 : ((f8 & 0x0001) && CtWramGlb(fieldWram())[0x0000] >= 0x49) ? 0x09   // 3584 / 3607 CMP #49
                 : (f8 & 0x0004) ? 0x06 : 0;                                          // 358E BIT #0004
      if (to) { ram[MR_WORLD_LOOP_STATE] = to; up = down = left = right = 0; }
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
  ram[WR_PARTY_X] = (uint8_t)w->mv.posX; ram[WR_PARTY_X + 1] = (uint8_t)(w->mv.posX >> 8);
  ram[WR_PARTY_Y] = (uint8_t)w->mv.posY; ram[WR_PARTY_Y + 1] = (uint8_t)(w->mv.posY >> 8);
  ram[MR_FIELD_LEAD_TILE_X] = (uint8_t)(w->mv.posX >> 3);
  ram[MR_FIELD_LEAD_TILE_Y] = (uint8_t)(w->mv.posY >> 3);
}
