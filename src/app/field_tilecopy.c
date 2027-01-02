// The field's tile DMAs and its picture following the ROM's tilemap uploads (field_tilecopy.h).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "scene.h"
#include "ct_vm.h"
#include "move.h"
#include "tileanim.h"
#include "objslot.h"
#include "battle.h"
#include "audio.h"
#include "field_host.h"
#include "field_collide.h"
#include "field_window.h"
#include "field_sprite.h"
#include "field_tilecopy.h"
#include "map_layers.h"
#include "field_ram.h"
#include "maphd.h"
#include "battle_ram.h"
#include "game_frame.h"

// One of FD/E022's DMAs: $80 bytes out of WRAM into VRAM -- the port's VRAM image and the scene's characters.
static void fieldTileDmaCb(void* ctx, int vramWord, int bank, int src, int bytes) {
  FieldTileDma* c = (FieldTileDma*)ctx;
  if (bank != 0x7E && bank != 0x7F) return;                                     // every record's bank is $7F (FD/DEF6)
  const uint8_t* p = c->w + (bank == 0x7F ? 0x10000 : 0);
  uint8_t buf[0x100];
  if (bytes > (int)sizeof buf) bytes = (int)sizeof buf;
  for (int i = 0; i < bytes; i++) buf[i] = p[(src + i) & 0xFFFF];                // A1T7 steps inside the bank
  for (int i = 0; i < bytes / 2; i++) g_fieldVram[(vramWord + i) & 0x7FFF] = (uint16_t)(buf[2 * i] | (buf[2 * i + 1] << 8));
  fieldLowKnown(vramWord, bytes / 2, 1);
  if (CtFieldSceneTileDma(c->sd, vramWord, buf, bytes)) c->dirty = 1;
  if (bank == 0x7F) CtFieldSceneTileFrom(c->sd, vramWord, bytes, src);
}
// A fight's tile step, held a frame: the battle's IRQ makes these DMAs on line 211 under its forced blank, so they
// are on the screen in the next frame. Kept as issued and applied at the head of the next battle frame
// (fieldTileDmaFlush). disasm/notes/battle_picture_lags.md.
static struct { int vw, bytes, src; uint8_t buf[0x100]; } g_bTileQ[16];
static int g_bTileQn;
int g_bTileHold;
static void fieldTileDmaHoldCb(void* ctx, int vramWord, int bank, int src, int bytes) {
  FieldTileDma* c = (FieldTileDma*)ctx;
  if ((bank != 0x7E && bank != 0x7F) || g_bTileQn >= (int)(sizeof g_bTileQ / sizeof g_bTileQ[0])) return;
  const uint8_t* p = c->w + (bank == 0x7F ? 0x10000 : 0);
  if (bytes > (int)sizeof g_bTileQ[0].buf) bytes = (int)sizeof g_bTileQ[0].buf;
  for (int i = 0; i < bytes; i++) g_bTileQ[g_bTileQn].buf[i] = p[(src + i) & 0xFFFF];
  g_bTileQ[g_bTileQn].vw = vramWord; g_bTileQ[g_bTileQn].bytes = bytes; g_bTileQ[g_bTileQn].src = bank == 0x7F ? src : 0; g_bTileQn++;
}
int fieldTileDmaFlush(void* sd) {
  int dirty = 0;
  for (int k = 0; k < g_bTileQn; k++) {
    const uint8_t* b = g_bTileQ[k].buf;
    for (int i = 0; i < g_bTileQ[k].bytes / 2; i++)
      g_fieldVram[(g_bTileQ[k].vw + i) & 0x7FFF] = (uint16_t)(b[2 * i] | (b[2 * i + 1] << 8));
    fieldLowKnown(g_bTileQ[k].vw, g_bTileQ[k].bytes / 2, 1);
    if (sd && CtFieldSceneTileDma(sd, g_bTileQ[k].vw, b, g_bTileQ[k].bytes)) dirty = 1;
    CtFieldSceneTileFrom(sd, g_bTileQ[k].vw, g_bTileQ[k].bytes, g_bTileQ[k].src);
  }
  g_bTileQn = 0;
  return dirty;
}
// A seed's VRAM is not in its WRAM: what each animated record shows is the frame of the step its accumulator took last
// (CtTileAnimShown) -- until the runner's own next DMA replaces it. A record whose step does not say is left as loaded.
int fieldTileAnimSeedShown(void* sd, const uint8_t* w) {
  FieldTileDma c = { sd, w, 0 };
  for (int k = 0; k < 12; k++) {
    int vw = 0, bank = 0, src = 0, r = CtTileAnimShown(w, k, &vw, &bank, &src);
    if (r > 0) fieldTileDmaCb(&c, vw, bank, src, 0x80);
    else if (r < 0) fprintf(stderr, "[seed] tile animation %d: more than one frame fits $%02X%02X -- left as loaded\n", k,
                            w[FR_TILEANIM_REC + 1 + k * 5], w[FR_TILEANIM_REC + k * 5]);
  }
  return c.dirty;
}
// This frame's edges: every held chip that left the window comes back from the WRAM map (the line that brings it in is
// built from it). Before the frame's copies: the camera tick C0/881E runs before the VM pass C0/00BF.
int fieldPicStream(void* sd, const uint8_t* pg) {
  int n = 0;
  for (int L = 0; L < 3; L++) { int w[4], cx, cy; if (fieldPicWindow(pg, L, w, &cx, &cy)) n += CtFieldScenePicRelease(sd, L, w, cx, cy); }
  return n;
}
// Drain the VM's scripted tile copies (0xE4 / 0xE5) into the layers and the collision planes. `hold` = 0 when an upload of
// the whole map follows (the load's fill): the chips the copy reached show the WRAM at once. Returns 1 when the bake changes.
int fieldTileCopyDrain(Field* f, const uint8_t* pg, int frameNo, int hold) {
  int tc[7], dirty = 0;
  const uint8_t* s7 = CtSceneMem7E(f->vm);
  while (CtScenePollTileCopy(f->vm, tc)) {          // (op 0xE5's halves come apart: the planes at C0/1790's
    int m = tc[6] & 0xFF;                           //  AF4E, the picture at its style branch's upload)
    int x1 = tc[4] + tc[2] - tc[0], y1 = tc[5] + tc[3] - tc[1];
    if (getenv("CT_XFERTRACE"))                     // (the VM's `xfer:` line is C0/1790's copy in WRAM)
      printf("tilecopy: f%d %02X,%02X-%02X,%02X -> %02X,%02X mask %02X%s\n", frameNo, tc[0], tc[1], tc[2], tc[3],
             tc[4], tc[5], m, (tc[6] & CT_TC_RENDER) ? " picture" : (tc[6] & CT_TC_COLL) ? " planes" : hold ? "" : " filled");
    if (tc[6] & CT_TC_RENDER) {                     // the style branch's upload: C0/75E9 / 78EC / 7CB5 rebuild the layers'
      for (int L = 0; L < 3; L++)                   //   whole windows from the WRAM map
        if ((m & (1 << L)) && CtFieldScenePicRelease(f->sd, L, NULL, 0, 0)) dirty = 1;
      if (CtFieldSceneMapFromWramRect(f->sd, s7, 0, 0, 63, 63, m & 7)) dirty = 1;
    } else if (!(tc[6] & CT_TC_COLL)) {             // op 0xE4: the WRAM map only; the chips the VRAM holds keep theirs
      if (hold)
        for (int L = 0; L < 3; L++) {
          if (!(m & (1 << L))) continue;
          int w[4], cx, cy, win = fieldPicWindow(pg, L, w, &cx, &cy);
          CtFieldScenePicHold(f->sd, L, tc[4], tc[5], x1, y1, win ? w : NULL, cx, cy);
        }
      if (CtFieldSceneMapFromWramRect(f->sd, s7, tc[4], tc[5], x1, y1, m & 7)) dirty = 1;
      if (m & 0x08) { CtFieldSceneCopyTiles(f->sd, tc[0], tc[1], tc[2], tc[3], tc[4], tc[5], 0x08); dirty = 1; }   // $30C0's prio
    }
    if (!(tc[6] & CT_TC_RENDER) && (m & 0x38))      // the planes C0/AF4E moved in WRAM, re-read (fieldCollFromWramRect)
      fieldCollFromWramRect(&f->C, s7, tc[4], tc[5], x1, y1);
  }
  return dirty;
}
void fieldMapBake(Field* f) {
  if (!CtMapCanvasBake(f->sd)) return;
  CtMapHdRef(f->sd, NULL);
  const CtMapCanvas* c = CtMapCanvasOf(f->sd);
  f->base = c->rgb; f->prio = c->prio; f->W = c->W; f->H = c->H;   // (the canvas's own: fieldFree leaves them)
}
// A state's map is its WRAM's. A seed or a restored F5 snapshot carries the location's map as the ROM left it at
// $7E:3000 (an open door is a bumped or copied cell there, C0/0D4C / C0/AF4E) and its prop planes ($30C0 / $7000 /
// $7040), while the host's picture (f->sd's layers, the bake) and collision (f->C) still hold the location's load. Read
// both back from the WRAM, with the frame each animated record shows and the live colour page.
void fieldMapFromWram(Field* f, const uint8_t* sw, const char* tag) {
  if (!f->sd || !sw) return;
  for (int L = 0; L < 3; L++) CtFieldScenePicRelease(f->sd, L, NULL, 0, 0);   // (the picture is the WRAM's again)
  fieldRingForget();                                     // (...and the tilemaps this WRAM's console held are not the image's)
  fieldMapVouchForget();                                 // (a snapshot's WRAM: the --loadwram seed vouches for its own below)
  int md = CtFieldSceneMapFromWram(f->sd, sw), td = fieldTileAnimSeedShown(f->sd, sw);
  memcpy(g_fieldCgram, sw + BR_CGRAM_LIVE, sizeof g_fieldCgram);   // (a seed's CGRAM is not in the image: its page)
  fieldFramePaletteFill(&g_frame.palette, g_fieldCgram);     // (...and the frame's palette part with it)
  if (f->vm) fieldObjsShip(f->vm);                          // (...nor its OAM: its mirror)
  int cd = CtFieldSceneSetCgram(f->sd, g_fieldCgram);
  if (md | td | cd) {
    fieldMapBake(f);
  }
  int cc = fieldCollFromWram(&f->C, sw);
  fprintf(stderr, "[%s] BG from the WRAM: maps %s, animated tiles %s, collision %d cells\n", tag, md ? "CHANGED" : "same",
          td ? "set" : "as loaded", cc);
}

// What the room's screen interrupt changed (room_irq.h), taken to the picture's map.
static void fieldIrqCells(void* ctx, const uint8_t* w, int lid, int tile) {
  void* sd = ((FieldTileDma*)ctx)->sd; int c = tile & 0xFF, r = (tile >> 8) & 0xFF;
  if (!sd) return;
  if (lid) { CtFieldSceneChestOpen(sd, c, r); CtFieldScenePicReleaseRect(sd, 0, c, r, c, r); }
  else { CtFieldScenePicReleaseRect(sd, 0, c - 1, r - 2, c + 1, r);
         CtFieldSceneMapFromWramRect(sd, w, c - 1, r - 2, c + 1, r, 1); }
}
int fieldPicIrq(void* sd, uint8_t* w, int frameNo, int what) {
  FieldTileDma tc = { sd, w, 0 };
  const CtRoomIrqOut out = { &tc, fieldIrqCells, g_bTileHold ? fieldTileDmaHoldCb : fieldTileDmaCb };
  int n = what == FIELD_IRQ_FIGHT ? fieldBattleIrqTiles(w, frameNo, &out)
        : what == FIELD_IRQ_JOBS ? fieldIrqMapJobs(w, &out) : fieldIrqTiles(w, frameNo, &out);
  return n | tc.dirty;
}
