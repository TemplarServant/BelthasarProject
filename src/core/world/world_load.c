// world_load.c - a world map's load (world_load.h).
#include "world_load.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "romview.h"
#include "lz.h"
#include "ct_vm.h"      // CtIrisCircleImage
#include "battle.h"     // CtBattleRom
#include "wipe.h"
#include "ct_owobj.h"
#include "plain_post.h"
#include "world_ram.h"
#include "menu_ram.h"
#include "battle_ram.h"
#include "state_word.h"
#include "bank7f_ram.h"
#include "game_frame.h"

void (*g_ctWorldEntered)(World* w) = NULL;

static uint32_t worldFnv32(const uint8_t* p, size_t n) {   // (a trace's signature: FNV-1a)
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
  return h;
}

// The frame's palette part for the world (frame.h): World.cgw as the picture takes it, refreshed wherever cgw is written.
void worldPalRefresh(World* w, int from, int to) {
  for (int c = from; c < to; c++) ctFramePaletteSet(&g_frame.worldPalette, c, w->cgw[c]);
  g_frame.worldPalette.valid = 1;
}
int worldInit(uint8_t* wram, CtAssets* a, World* w, int id) {
  if (w->vram) free(w->vram);
  memset(w, 0, sizeof *w);
  uint32_t blen = 0;
  const uint8_t* b = CtAssetGet(a, CT_ASSET_WORLD, (uint32_t)id, &blen);
  if (!b || blen < 6) return 0;
  // base layout = 6 hdr + 6144*2 + 2048*2 + 512*2 + 3072 + 16 (fixed 20496) + 1 nrec (at offset
  // 20502) + nrec*7 + 28672 char -- reject a truncated blob before the memcpys below read past it
  if (blen < 20503 || blen < 20503u + (uint32_t)b[20502] * 7 + 28672) return 0;
  w->wram = wram;                                       // the HOST image, not a private one
  w->vram = (uint8_t*)calloc(1, 0x10000);
  const uint8_t* p = b + 6;
  memcpy(w->wram + WR_BG1_BLOCK_GRID, p, 6144); p += 6144;
  memcpy(w->wram + WR_BG2_BLOCK_GRID, p, 6144); p += 6144;
  memcpy(w->wram + WR_BG1_BLOCK_DEFS, p, 2048); p += 2048;
  memcpy(w->wram + WR_BG2_BLOCK_DEFS, p, 2048); p += 2048;
  memcpy(w->wram + B7_IMAGE(B7_WORLD_COLOURS), p, 512); p += 512;
  memcpy(w->wram + WR_BLOCK_PROPS, p, 512); p += 512;
  memcpy(w->wram + WR_REGION_GRID, p, 3072); p += 3072;
  memcpy(w->wram + WR_REGION_SONG, p, 16); p += 16;
  int nrec = *p++;
  w->wram[WR_ENTRANCE_REC_COUNT] = (uint8_t)nrec;
  memcpy(w->wram + WR_ENTRANCE_REC, p, (size_t)nrec * 7); p += (size_t)nrec * 7;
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
    if (!scrLen) memcpy(w->wram + B7_IMAGE(B7_WORLD_SCRIPTS), p, 0x1600);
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
    memcpy(w->wram + B7_IMAGE(B7_WORLD_STAGED_RANDOM), p, 0x100); p += 0x100;
    memcpy(w->wram + B7_IMAGE(B7_WORLD_STAGED_LAUNCH), p, 0x80); p += 0x80;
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
    w->cgw[c] = (uint16_t)(w->wram[B7_IMAGE(B7_WORLD_COLOURS) + c * 2] | (w->wram[B7_IMAGE(B7_WORLD_COLOURS) + c * 2 + 1] << 8));
  worldPalRefresh(w, 0, 256);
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
static void worldClearHdmaArea(uint8_t* wram) { if (wram) memset(wram + WR_TEXT_STRIP, 0, 0x800); }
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
  memcpy(w->wram + WR_BG1_BLOCK_DEFS, p, 2048); p += 2048;           // BG1's block definitions
  memcpy(w->wram + WR_BG2_BLOCK_DEFS, p, 2048); p += 2048;           // BG2's
  p += 512;                                               // ($7F:8C00, the palettes: not the menu's)
  memcpy(w->wram + WR_BLOCK_PROPS, p, 512);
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
  host[MR_WORLD_SONG_PLAYING] = song;
  { uint8_t scripted;                                           // the dispatch, before the zoning arm
    // (Under the bootstrap the loader script runs and plays its `3D <song>` itself, in the world's first pass: MEASURED,
    // route leg 00, the opening's `10 11 FF FF` on f894 only. Posting it here too sent it twice, the first 41 frames early.)
    if (!owBootstrapObjects() && worldIntroLoaderSong(host, &scripted)) {
      CtWorldScriptPlaySong(host, scripted);                    // C2/18F1, the loader's own `3D <song>`
      { static int mt = -1; if (mt < 0) { const char* e = getenv("CT_MAILTRACE"); mt = (e && *e) ? 1 : 0; }
        if (mt) fprintf(stderr, "mailtrace   ENTRY loader-script song %02X ($0104=%02X) $1E00=%02X %02X %02X %02X\n",
                        scripted, host[MR_FIELD_LEAD_FACING], host[BR_SOUND_CMD], host[BR_SOUND_CMD + 1], host[BR_SOUND_CMD + 2], host[BR_SOUND_CMD + 3]); }
      CtPlainPost(host);                                    // C2/2F49's JSL, same as the zoning arm
      if (getenv("CT_OWSONG"))
        printf("owsong: loader script $0104=%02X -> PLAY song %02X (no zoning)\n", host[MR_FIELD_LEAD_FACING], scripted);
      return;
    } }
  // Under the bootstrap the loader script is the only poster: its dispatch falls through to the zoning arm `34 0F 2F`
  // (C2/2F0F in world.c obNative, which stages and posts in the world's first pass) or jumps to a loader that plays
  // its own song (`3D`) or none. The ROM has no other entry post. Only a replayed snapshot, which skips the script,
  // keeps the host's entry post below.
  if (!host[B7_IMAGE(B7_SONG_HELD)]) {                                         // C2/2F0F: $7F01ED == 0 -> zone it
    uint8_t region = CtWorldRegion(w->wram, cell8x >> 1, cell8y >> 1);   // C2/2F15-2F24
    song = w->wram[WR_REGION_SONG + region];                            // C2/2F25
  }
  if (!owBootstrapObjects()) {
  if (!host[B7_IMAGE(B7_SONG_HELD)]) host[MR_WORLD_SONG_PLAYING] = song;
  host[BR_SOUND_CMD + 1] = song;                                          // C2/2F28 / 2F34
  host[BR_SOUND_CMD + 2] = 0xFF; host[BR_SOUND_CMD + 3] = 0x80;                     // C2/2F3F-2F46
  host[BR_SOUND_CMD] = 0x10;                                          // C2/2F3A: last -- the command byte is
                                                                // what the driver polls (audio_commands.md)
  { static int mt = -1; if (mt < 0) { const char* e = getenv("CT_MAILTRACE"); mt = (e && *e) ? 1 : 0; }
    if (mt) fprintf(stderr, "mailtrace   ENTRY staged $1E00=%02X %02X %02X %02X (song %02X) buf=%p\n",
                    host[BR_SOUND_CMD], host[BR_SOUND_CMD + 1], host[BR_SOUND_CMD + 2], host[BR_SOUND_CMD + 3], song, (void*)host); }
  // C2/2F49 `JSL $C7:0004`: the entry posts its own command here, not through the $1BEC request queue (C2/2ED9's
  // path, for the ambient requesters), so the per-frame overworld post can gate on $1BEC without losing it.
  CtPlainPost(host);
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
  int loc = ctWord(w->wram, MR_FIELD_LOCATION) & 0x1FF;
  if (f7[B7_STORYLINE] < 0xD4 || (loc != 0x1F0 && loc != 0x1F1 && loc != 0x1F2 && loc != 0x1F6)) return 0;   // 2D91-2DB0
  struct { uint32_t tbl; int idx; uint8_t bank; uint16_t dst; } pk[3];
  int np = 0;
  pk[np].tbl = 0xC6FDF0; pk[np].idx = 3; pk[np].bank = 0x7F; pk[np].dst = B7_WORLD_UNPACK; np++;          // C2/7B5A
  if (loc != 0x1F6) {                                                                             // C2/7B7F
    pk[np].tbl = 0xC6FEA0; pk[np].idx = 3; pk[np].bank = 0x00;
    pk[np].dst = (loc == 0x1F1) ? ((w->wram[WR_STORY_01F1] & 0x80) ? 0x0A60 : 0x0A80) : 0x0A40; np++;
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
    if (k == 0 && w->vram) memcpy(w->vram + 2u * (loc == 0x1F6 ? 0x0000u : 0x0C00u), w->wram + B7_IMAGE(B7_WORLD_UNPACK), 0x800);   // C2/2D70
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
    if (worldRomPacket(rom, romLen, 0xC6FDF0, E[0x0C + k], buf, sizeof buf, &n)) memcpy(f7 + B7_WORLD_UNPACK + k * 0x1000, buf, n > 0x7000 - (size_t)k * 0x1000 ? 0x7000 - (size_t)k * 0x1000 : n);
  }
  memcpy(w->vram, f7 + B7_WORLD_UNPACK, 0x4000);                            // C2/2CCD: $4000 bytes -> VRAM word 0
  // C2/2B61: packet 0 (every character's walk sheet) into $7F:9000, then each member's $400-byte block to $B000/$B400/$B800
  // (MVN from $9000 + id<<10) and its two $40-byte strips from $AC00 + id<<6 and +$200 to $BC00+ / $BE00+
  if (worldRomPacket(rom, romLen, 0xC6FDF0, 0, buf, sizeof buf, &n)) memcpy(f7 + B7_WORLD_UNPACK, buf, n > 0x7000 ? 0x7000 : n);
  // (MVN, byte by byte: the source address is a 16-bit register, so an EMPTY slot ($80) wraps -- $80 << 10 is $20000, and
  // the ROM's `XBA / ASL / ASL / ADC #$9000` keeps only $9000)
  #define OW_MVN7F(dst, src, len) do { for (unsigned k_ = 0; k_ < (unsigned)(len); k_++) \
    f7[(uint16_t)((dst) + k_)] = f7[(uint16_t)((src) + k_)]; } while (0)
  for (int i = 0; i < 3; i++) {
    unsigned id = w->wram[BR_PARTY_CHAR_ID + i];
    OW_MVN7F(B7_WORLD_MEMBER_TILES + i * 0x400, (uint16_t)(B7_WORLD_UNPACK + (id << 10)), 0x400);   // C2/2BBC
    OW_MVN7F(B7_WORLD_MEMBER_STRIPS_A + i * 0x40, (uint16_t)(B7_WORLD_CHAR_STRIPS_A + (id << 6)), 0x40);      // C2/2BCF
    OW_MVN7F(B7_WORLD_MEMBER_STRIPS_B + i * 0x40, (uint16_t)(B7_WORLD_CHAR_STRIPS_B + (id << 6)), 0x40);
  }
  memcpy(w->vram + 0x2000, f7 + B7_WORLD_MEMBER_TILES, 0x1000);                            // C2/2CDC: $1000 bytes -> VRAM word $1000
  // C2/2CDF JSR C2/27DE: seven packets ($C6:FE20, ids [$ED+0..6]) into $7F:9000 + k x $1000; C2/2CEE JSR C2/2826: id
  // [$ED+8] into $7F:9000; C2/2CFF JSR C2/2854: id [$ED+$14] ($C6:FF40) into $7F:9000. A set bit 7 keeps what is there.
  // Only the WRAM they leave matters here (a later field sprite may read it). overworld.md, "Host drawing notes".
  for (int k = 0; k < 7; k++) {
    if (E[k] & 0x80) continue;
    if (worldRomPacket(rom, romLen, 0xC6FE20, E[k], buf, sizeof buf, &n)) memcpy(f7 + B7_WORLD_UNPACK + k * 0x1000, buf, n > 0x7000 - (size_t)k * 0x1000 ? 0x7000 - (size_t)k * 0x1000 : n);
  }
  if (!(E[0x08] & 0x80) && worldRomPacket(rom, romLen, 0xC6FE20, E[0x08], buf, sizeof buf, &n)) memcpy(f7 + B7_WORLD_UNPACK, buf, n > 0x7000 ? 0x7000 : n);
  if (!(E[0x14] & 0x80) && worldRomPacket(rom, romLen, 0xC6FF40, E[0x14], buf, sizeof buf, &n)) memcpy(f7 + B7_WORLD_UNPACK, buf, n > 0x7000 ? 0x7000 : n);
  // C2/2882: the world palette ($C6:FEA0 table, id [$ED+$0A]) into $7F:8C00 and the characters' palettes (entry 0) into
  // $7F:8E00; C2/28ED gives each member's first eight colours to OBJ palettes 4/5/6 ($8D80/$8DA0/$8DC0)
  if (!(E[0x0A] & 0x80) && worldRomPacket(rom, romLen, 0xC6FEA0, E[0x0A], buf, sizeof buf, &n)) memcpy(f7 + B7_WORLD_COLOURS, buf, n > 0x200 ? 0x200 : n);
  if (worldRomPacket(rom, romLen, 0xC6FEA0, 0, buf, sizeof buf, &n)) memcpy(f7 + B7_WORLD_CHAR_COLOURS, buf, n > 0x100 ? 0x100 : n);
  for (int i = 0; i < 3; i++) OW_MVN7F(B7_WORLD_MEMBER_COLOURS + i * 0x20, (uint16_t)(B7_WORLD_CHAR_COLOURS + (w->wram[BR_PARTY_CHAR_ID + i] & 0xFF) * 32), 16);
  #undef OW_MVN7F
  static const uint16_t grey[4] = { 0x0000, 0x14A5, 0x294A, 0x6B5A };        // C2/2D13: OBJ palette 0's first four
  for (int i = 0; i < 4; i++) { f7[B7_WORLD_OBJ_COLOURS + i * 2] = (uint8_t)grey[i]; f7[B7_WORLD_OBJ_COLOURS + i * 2 + 1] = (uint8_t)(grey[i] >> 8); }
  // C2/2D2D: `LDX #8C00 / LDY #0920 / LDA #0200 / MVN $00,$7F` -- the CGRAM SHADOW the NMI uploads (C2/01A6), $201 bytes --
  // then `LDX #F620 / LDY #0B00 / LDA #0020 / MVN $00,$C6`, whose last byte lands on $0B20 again (row 0's object count).
  // After it the loader DMAs $7F:8C00 to CGRAM itself, which is the cgw fill below.
  for (int k = 0; k < 0x201; k++) w->wram[WR_CGRAM_SHADOW + k] = f7[B7_WORLD_COLOURS + k];
  { size_t t = ct_lz_hirom_offset(0xC6F620);
    if (t + 0x21 <= (size_t)romLen) CtRomCopy(w->wram + WR_CGRAM_SHADOW_LAST_ROW, rom, romLen, (long)t, 0x21); }
  // C2/2930: the PALETTE-ANIMATION packet ($C6:FEA0 table, id [$ED+$0B]) into $7E:C000; a set bit 7 keeps what is there.
  // Its rows are the frames the world's script copies into the shadow with op 0x04 (world.c obPalRow): world 0's row 2 sea
  // at $C000/$C020/$C040/$C060. The same routine family's C2/2902 ([$ED+7], $C6:FE20 -> $7E:B800) is not made here.
  if (!(E[0x0B] & 0x80) && worldRomPacket(rom, romLen, 0xC6FEA0, E[0x0B], buf, sizeof buf, &n))
    memcpy(w->wram + WR_PALETTE_FRAMES, buf, n > 0x4000 ? 0x4000 : n);
  // C2/2D6A JSR C2/2D91 (owBlackOmenArt).
  owBlackOmenArt(w, rom, romLen, NULL);
  // C2/2D6D `JMP C2/27BC`, the loader's last step: `LDX #C800 / STX $0303 / LDA #7E / STA $0305` and the $C6:FDF0 table's
  // entry 1 (`LDA $C6FDF3` / `$C6FDF5` = $C5:B114) through C3/0002 into $7E:C800 -- unconditional. It is the sheet the
  // objects' anim op 6 uploads from (the attract 1F0's Epoch: `$7E:C940` -> VRAM word $1800).
  if (worldRomPacket(rom, romLen, 0xC6FDF0, 1, buf, sizeof buf, &n)) memcpy(w->wram + WR_OBJ_ANIM_SHEET, buf, n > 0x3800 ? 0x3800 : n);
  w->wram[0x4C] |= 0x03;                                                     // C2/23C8 LDA #03 / TSB $4C, after the loader
  for (int c = 0; c < 256; c++) w->cgw[c] = (uint16_t)(f7[B7_WORLD_COLOURS + c * 2] | (f7[B7_WORLD_COLOURS + c * 2 + 1] << 8));
  worldPalRefresh(w, 0, 256);
}

void worldEnterAt(World* w, int px, int py) {   // the C2 loader placement (CtWorldEnter)
  { const char* at = getenv("CT_OWAT");                // test hook: enter at a chosen 8px cell instead,
    if (at) { int x = 0, y = 0;                        // so a region boundary can be reached on foot --
      if (sscanf(at, "%d,%d", &x, &y) == 2) { px = x * 8; py = y * 8;
        w->wram[MR_FIELD_LEAD_TILE_X] = (uint8_t)x; w->wram[MR_FIELD_LEAD_TILE_Y] = (uint8_t)y; } } }   // world 0's terrain does not
  memset(&w->cam, 0, sizeof w->cam);                   // let the player walk out of the Truce pocket
  w->haveShow = 0;                                     // no NMI has latched this entry's camera yet
  // CT_MAILTRACE: the world tilemap's signature at entry. It shares $7E:5800..6FFF with the battle's stat blocks
  // ($5E2D..$63AC), so the same value on every entry means the loader ran. The entry is numbered because a regress
  // `expect` is a substring match: an unnumbered line would pass on any one good entry.
  { static int mt = -1, entryNo = 0; if (mt < 0) { const char* e = getenv("CT_MAILTRACE"); mt = (e && *e) ? 1 : 0; }
    if (mt) fprintf(stderr, "mailtrace   ENTRY#%d tilemap $5800..6FFF fnv=%08X\n",
                    ++entryNo, worldFnv32(w->wram + WR_BG2_BLOCK_GRID, 0x1800)); }
  // C2/012F, the world loader's direct-page init: `MVN` zero-fills $0000-$00EE, then $1C = 80, $1E = 09, $2D = $33 = 01,
  // `INC $3B / INC $3D`, and the TM / TS shadows $41 = 17 / $42 = 13 (the NMI's C2/027D-0284), set before any object
  // script can change them. overworld.md, "Host drawing notes".
  memset(w->wram, 0, 0xEF);                   // C2/0132-2013D `STZ $00 / LDX #0000 / LDY #0001 / LDA #00EE / MVN`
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
  memset(w->wram + WR_CGRAM_SHADOW, 0, OWOBJ_BASE - WR_CGRAM_SHADOW);
  // C2/26D6: the flag block comes from the story page -- `LDX #01F0 / LDY #1BA7 / LDA #000F / MVN $00,$7F` (16 bytes
  // $7F:01F0 -> $7E:1BA7), then `LDA $7F0000 / STA $1BA6`, which replaces the blob's byte there. The bootstrap tests
  // these flags to pick its object set (sequence_table.md sec. 9.12). The ROM runs it at C2/23BA, before the $027C
  // dispatch (C2/23D8) whose arms call C2/2C93 (C2/2563 / 25F3 / 266E), the sprites' and palettes' load below: there
  // C2/2DE1 reads `$1BA8` bit 7 for where 1F1's Black Omen palette goes ($0A60 when set, else $0A80). Copied later, it
  // read the last world's flags (playthrough leg 137j: back on 1F1 after Fiona's Villa, $7F:01F1 had changed and the
  // palette landed on row $0A80, over the colours of another sprite).
  memcpy(w->wram + WR_STORY_FLAGS, w->wram + B7_IMAGE(B7_WORLD_FLAGS), 16);
  w->wram[WR_STORYLINE] = w->wram[B7_IMAGE(B7_STORYLINE)];
  worldLoadObjFromRom(w);                              // C2/2768 + C2/2B61 + C2/2882: the sprites and their palettes
  // C2/23AB JSR C2/232D, between C2/26A8 and C2/0BF6: `STZ $1B30 / STZ $1B31` -- the cursor of the objects' random byte
  // C2/2336 (`LDX $1B30 / LDA $C0FE00,X / INC $1B30`) starts at 0 on every world load; the gulls' aim (C2/7575) and
  // launch (C2/7598) read it.
  w->wram[WR_RNG_TABLE_CURSOR] = 0; w->wram[WR_RNG_TABLE_CURSOR_HI] = 0;
  CtWorldDrawListInit(w->wram);                        // C2/0BF6 (C2:23AE): the draw list's node template
  CtWorldDrawListReset(w->wram);
  CtWorldOamBuild(w->wram);                            // an empty list: every entry parked at Y = $E0
  if (g_ctWorldEntered) g_ctWorldEntered(w);
  w->wram[WR_TM_SHADOW] = 0x17;                              // C2/0155 TM = BG1+BG2+BG3+OBJ
  w->wram[WR_TS_SHADOW] = 0x13;                              // C2/0159 TS = BG1+BG2+OBJ
  CtWorldEnter(w->wram, px >> 3, py >> 3);
  if (!g_owCaptureStart) worldEnterSong(w, px >> 3, py >> 3);   // a capture's song is already playing on its seeded SPC
  worldClearHdmaArea(w->wram);                         // C2/2C7A JSR C2/2BFB, before C2/09C5's two maps
  // (the cursors `$E3,X` / `$E7,X` CtWorldEnter placed are what the rebuild takes the camera from; `$0027` is the fight
  //  loop's counter afterwards, C1/8121. overworld.md, "Host drawing notes".)
  CtWorldTilemapBuild(&w->stm, w->wram);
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
    w->wram[WR_LOOP_STATE_HI] = 0;
    w->wram[WR_EVENT_MODE] = w->wram[WR_EVENT_MODE_SEEN] = w->wram[WR_CELL_SCAN_FLAGS] = 0;
    w->wram[WR_PLACE_NAME_ID] = w->wram[WR_PLACE_NAME_REDRAW] = 0;
    w->wram[WR_PLACARD_COUNTER] = 0;
    memset(w->wram + WR_ENTRANCE_REC_OFFSET, 0xFF, 6);
    w->wram[WR_EPOCH_FLAGS] &= (uint8_t)~0x04;
    // 2C3B-2C41 `STZ $02B1 / $02B2 / $02B3`: the lead's and the two followers' idle counters (the fidget at $F0,
    // C2/35BD / C2/3C97 / 3CB7) start from zero on every world load, not from what the field left there.
    w->wram[WR_IDLE_COUNTER] = w->wram[WR_IDLE_COUNTER_MATE1] = w->wram[WR_IDLE_COUNTER_MATE2] = 0;
    // C2/0471: `LDX #0B30 / STX $4E / LDY #0040 / REP #20 / STZ $0000,X / TXA / CLC / ADC #0040 / TAX / DEY / BNE` -- the
    // class word of each of the 64 blocks, nothing else: the other 62 bytes keep the field's object page until an
    // allocation writes them. overworld.md, "Host drawing notes".
    for (int ob = OWOBJ_BASE; ob < OWOBJ_END; ob += OWOBJ_STRIDE) { w->wram[ob] = 0; w->wram[ob + 1] = 0; }
    // The bootstrap object, C2/2C8B `LDX #0400 / LDA #7F / JMP C2/04D9` -> C2/048A with `$4E` = 0B30 (C2/0474): the class
    // word, `STZ $0003,X` (16-bit) and `STZ $0002,X`, then the MVN of the parent's +05..+3F -- block $0B30's, i.e. the
    // field's bytes $0B35-$0B6F -- and C2/04EB-04F7's pc, bank and `STZ $000A,X`. Every other object descends from it.
    uint8_t* B0 = w->wram + OWOBJ_BASE + 4 * OWOBJ_STRIDE;   // C2/048A's scan starts at $0C30, not $0B30
    w->wram[0x4E] = 0x30; w->wram[0x4F] = 0x0B;
    B0[0] = (uint8_t)(OWOBJ_CLASS_VM & 0xFF); B0[1] = (uint8_t)(OWOBJ_CLASS_VM >> 8);
    B0[2] = 0; B0[3] = 0; B0[4] = 0;
    memmove(B0 + 5, w->wram + OWOBJ_BASE + 5, 0x3B);
    B0[OWOBJ_PC] = 0x00; B0[OWOBJ_PC + 1] = 0x04; B0[OWOBJ_PC + 2] = 0x7F; B0[OWOBJ_WAIT] = 0;
  } else {
    memcpy(w->wram + OWOBJ_BASE, w->objSnap, 0x1000);
  }
  if (w->haveCmath) memcpy(w->wram + WR_CGWSEL_SHADOW, w->cmath, 5);   // the load script's $2131/$2132 setup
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

// The overworld's op 4E far call, native (wipe.h CtOwWindowObject) with the ROM the engine loaded.
CtWipeStory g_owWipeStory;                // its wipe, for the picture (field_state.c owCurtainFill)
int owWindowCallHook(uint8_t* ram128, uint32_t target) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  CtWipeStoryStands(&g_owWipeStory, ram128);
  const int r = CtOwWindowObject(rom, rl, ram128, target);
  if (!r) CtWipeStoryStep(&g_owWipeStory, ram128);
  return r;
}
