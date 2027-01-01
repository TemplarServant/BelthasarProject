// The overworld's probes and checks (--owwatch ... --owprobe): the world engine against the oracle. Moved out of main.c unchanged (docs/ROADMAP.md D8; the modes are listed in docs/DEBUG_SURFACE.md).
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include "ct_cpu_infra.h"
#include "dma.h"
#include "ct_lake_state.h"
#include "ct_shadow.h"
#include "world.h"
#include "statehandler.h"
#include "harness_util.h"
#include "harness_ow.h"
#include "world_ram.h"

// --owwatch: load the overworld savestate, cycle the d-pad, and per CPU step report the writer PC of every
// change to the BG scroll shadows $0020-$002B (BG1/2/3 H/V, copied to $210D-$2112 by the NMI at C2:01D8-0211).
int runOwWatch(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  printf("owwatch: loc=%03X scroll BG1=(%02X%02X,%02X%02X) BG2=(%02X%02X,%02X%02X) BG3=(%02X%02X,%02X%02X)\n",
         r[0x0100] | (r[0x0101] << 8),
         r[0x21], r[0x20], r[0x27], r[0x26], r[0x23], r[0x22], r[0x29], r[0x28], r[0x25], r[0x24], r[0x2B], r[0x2A]);
  static const struct { int a; const char* n; } W[] = {
    { 0x1B32, "rec.l" }, { 0x1B33, "rec.h" }, { 0x0283, "px.l" }, { 0x0284, "px.h" },
    { 0x1B38, "cnt38" }, { 0x0000, "w00" }, { 0x0001, "w01" } };
  int NW = (int)(sizeof(W) / sizeof(W[0]));
  uint8_t prev[16]; for (int i = 0; i < NW; i++) prev[i] = r[W[i].a];
  static const struct { uint16_t b; const char* n; } dirs[4] = { {0x80,"Right"}, {0x20,"Down"}, {0x40,"Left"}, {0x10,"Up"} };
  int shown = 0;
  for (int d = 0; d < 4 && shown < 120; d++) {
    printf(" -- hold %s --\n", dirs[d].n);
    s->input1->currentState = dirs[d].b;
    for (long op = 0; op < 2000000L && shown < 120; op++) {   // ~60-90 frames of opcodes
      const Cpu* c = s->cpu; int k = c->k, pc = c->pc;
      CtOracleStep(s);
      for (int i = 0; i < NW; i++) {
        uint8_t v = r[W[i].a];
        if (v != prev[i]) {
          printf("  %s %02X->%02X  @ %02X/%04X\n", W[i].n, prev[i], v, k, pc);
          prev[i] = v;
          if (++shown >= 120) break;
        }
      }
    }
    s->input1->currentState = 0;
    for (int f = 0; f < 16; f++) CtOracleRunFrame(s);
    for (int i = 0; i < NW; i++) prev[i] = r[W[i].a];
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --textwatch: per-opcode watch of the dialogue-text vars (DP = $0200) across the Mom-textbox btnscript:
// $020C (string id), $020D-$020F (string-table long ptr), $0231-$0233 (text read ptr), $0234 (VWF pen x).
// Prints every change with the writer PC. Input advances per frame via s->frames.
int runTextWatch(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  static const struct { int a; const char* n; } W[] = {
    { 0x020C, "strid" }, { 0x020D, "tbl.l" }, { 0x020E, "tbl.m" }, { 0x020F, "tbl.b" },
    { 0x0231, "txt.l" }, { 0x0232, "txt.m" }, { 0x0233, "txt.b" }, { 0x0234, "penX " } };
  int NW = (int)(sizeof(W) / sizeof(W[0]));
  uint8_t prev[16]; for (int i = 0; i < NW; i++) prev[i] = r[W[i].a];
  printf("textwatch: start tbl=%02X%02X%02X txt=%02X%02X%02X strid=%02X\n",
         r[0x020F], r[0x020E], r[0x020D], r[0x0233], r[0x0232], r[0x0231], r[0x020C]);
  static const uint16_t SCR[][2] = { { 0, 30 }, { 0x20, 40 }, { 0x100, 2 }, { 0, 150 } };
  int ph = 0, fInPh = 0, shown = 0;
  uint32_t lastFrames = s->frames;
  s->input1->currentState = SCR[0][0];
  while (ph < 4 && shown < 400) {
    const Cpu* c = s->cpu; int k = c->k, pc = c->pc;
    CtOracleStep(s);
    for (int i = 0; i < NW; i++) {
      uint8_t v = r[W[i].a];
      if (v != prev[i]) {
        printf("  f%-3d %s %02X->%02X @ %02X/%04X\n", fInPh, W[i].n, prev[i], v, k, pc);
        prev[i] = v; shown++;
      }
    }
    if (s->frames != lastFrames) {
      lastFrames = s->frames;
      if (++fInPh >= SCR[ph][1]) { fInPh = 0; ph++; if (ph < 4) s->input1->currentState = SCR[ph][0]; }
    }
  }
  printf("textwatch: done (%d events) tbl=%02X%02X%02X txt=%02X%02X%02X strid=%02X\n", shown,
         r[0x020F], r[0x020E], r[0x020D], r[0x0233], r[0x0232], r[0x0231], r[0x020C]);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// The validators' own WRAM. The port runs on `own`, never on the cartridge's image: owOwnFrame brings each frame's RAM in
// from the cartridge except the cells under test, which carry over as the port left them. Every comparison is own against
// the cartridge's. Without this, a routine that keeps its state in WRAM would read the cartridge's answer and hand it back.
typedef struct { int adr, len; const char* n; } OwOwnCell;
static const OwOwnCell OW_OWN_CAM[] = {
  { WR_BG1HOFS_SHADOW, 2, "BG1H" }, { WR_BG2HOFS_SHADOW, 2, "BG2H" }, { WR_BG1VOFS_SHADOW, 2, "BG1V" },
  { WR_BG2VOFS_SHADOW, 2, "BG2V" }, { WR_BG3HOFS_SHADOW, 2, "BG3H" }, { WR_BG3VOFS_SHADOW, 2, "BG3V" } };
static const OwOwnCell OW_OWN_LEAD[] = {      // world 0's lead block is $0D70
  { 0x0D84, 2, "posX" }, { 0x0D88, 2, "posY" }, { 0x0D8C, 2, "velX" }, { 0x0D90, 2, "velY" },
  { 0x0D9A, 2, "probeX" }, { 0x0D9C, 2, "probeY" }, { 0x0D72, 1, "phase" } };
// Kept and not compared by itself (a wrong one shows in the cells above or in the tilemaps): the cursors $E3-$EA, the
// camera step $1BF1 / $1BF3, the lead's position and velocity fractions and world 0's BG3 drift counter.
static const OwOwnCell OW_OWN_KEPT[] = {
  { WR_VIEW_COL, 8, "cursors" }, { WR_CAM_STEP_X, 4, "camera step" }, { 0x0D82, 2, "" }, { 0x0D86, 2, "" },
  { 0x0D8A, 2, "" }, { 0x0D8E, 2, "" }, { WR_BG3_ANIM_COUNT, 2, "BG3 drift's counter" } };
enum { OW_OWN_NCAM = sizeof(OW_OWN_CAM) / sizeof(OW_OWN_CAM[0]), OW_OWN_NLEAD = sizeof(OW_OWN_LEAD) / sizeof(OW_OWN_LEAD[0]),
       OW_OWN_NKEPT = sizeof(OW_OWN_KEPT) / sizeof(OW_OWN_KEPT[0]) };

static void owOwnPut(uint8_t* own, int adr, unsigned v) { own[adr] = (uint8_t)v; own[adr + 1] = (uint8_t)(v >> 8); }
static unsigned owOwnGet(const uint8_t* ram, const OwOwnCell* c) {
  return c->len == 1 ? ram[c->adr] : (unsigned)(ram[c->adr] | (ram[c->adr + 1] << 8));
}
static void owOwnFrame(uint8_t* own, const uint8_t* cart) {
  uint8_t kept[64]; int n = 0, k = 0;
  static const struct { const OwOwnCell* c; int n; } L[3] = {
    { OW_OWN_CAM, OW_OWN_NCAM }, { OW_OWN_LEAD, OW_OWN_NLEAD }, { OW_OWN_KEPT, OW_OWN_NKEPT } };
  for (int l = 0; l < 3; l++) for (int i = 0; i < L[l].n; i++) { memcpy(kept + n, own + L[l].c[i].adr, (size_t)L[l].c[i].len); n += L[l].c[i].len; }
  memcpy(own, cart, 0x20000);
  for (int l = 0; l < 3; l++) for (int i = 0; i < L[l].n; i++) { memcpy(own + L[l].c[i].adr, kept + k, (size_t)L[l].c[i].len); k += L[l].c[i].len; }
}
// The cells of a list that differ, each printed while `*bad` is small.
static int owOwnDiff(const uint8_t* own, const uint8_t* cart, const OwOwnCell* c, int n, const char* at, int f, long* bad) {
  int d = 0;
  for (int i = 0; i < n; i++) {
    unsigned a = owOwnGet(cart, &c[i]), b = owOwnGet(own, &c[i]);
    if (a == b) continue;
    if (at && *bad < 20) printf("  MISMATCH f%d(%s) %s: oracle=%04X c=%04X\n", f, at, c[i].n, a, b);
    (*bad)++; d++;
  }
  return d;
}
// The proof that the comparison is not the cartridge against itself: every compared cell of the port's copy is turned over,
// the next frame's RAM is brought in, and each one must still be there to be counted as different.
static int owOwnProof(const char* mode, uint8_t* own, const uint8_t* cart, int ncam, int lead) {
  long none = 0;
  for (int i = 0; i < ncam; i++) own[OW_OWN_CAM[i].adr] = (uint8_t)~cart[OW_OWN_CAM[i].adr];
  for (int i = 0; lead && i < OW_OWN_NLEAD; i++) own[OW_OWN_LEAD[i].adr] = (uint8_t)~cart[OW_OWN_LEAD[i].adr];
  owOwnFrame(own, cart);
  int seen = owOwnDiff(own, cart, OW_OWN_CAM, ncam, NULL, 0, &none), all = ncam;
  if (lead) { seen += owOwnDiff(own, cart, OW_OWN_LEAD, OW_OWN_NLEAD, NULL, 0, &none); all += OW_OWN_NLEAD; }
  printf("%s: own copy: %d of %d planted differences seen\n", mode, seen, all);
  return seen == all;
}

// --checkowcam: the overworld camera (src/core/world/world.c) against the oracle over a d-pad sweep. Per frame: run the
// oracle, take the player's (dx,dy) from $0D84/$0D88 (torus-aware), feed CtWorldCamFrame and compare the six
// scroll shadows ($20-$2B). The player deltas come from the oracle; the camera math is under test.
int runCheckOwCam(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  static uint8_t own[0x20000]; memcpy(own, r, sizeof own);
  CtWorldCam cam;
  CtWorldCamSeed(&cam, own);
  int px = r[0x0D84] | (r[0x0D85] << 8), py = r[0x0D88] | (r[0x0D89] << 8);
  static const struct { uint16_t b; const char* n; } PH[10] = {
    {0x80,"Right"}, {0x20,"Down"}, {0x40,"Left"}, {0x10,"Up"},
    {0xA0,"DR"}, {0x60,"DL"}, {0x50,"UL"}, {0x90,"UR"}, {0x00,"idle"}, {0x80,"Right2"} };
  long checked = 0, bad = 0;
  int frames = 0;
  for (int p = 0; p < 10; p++) {
    for (int f = 0; f < 75; f++) {
      s->input1->currentState = PH[p].b;
      CtOracleRunFrame(s);
      frames++;
      int nx = r[0x0D84] | (r[0x0D85] << 8), ny = r[0x0D88] | (r[0x0D89] << 8);
      int dx = nx - px, dy = ny - py;
      if (dx > 768) dx -= 1536; else if (dx < -768) dx += 1536;     // torus wrap
      if (dy > 512) dy -= 1024; else if (dy < -512) dy += 1024;
      owOwnFrame(own, r);
      CtWorldCamFrame(&cam, own, dx, dy);
      px = nx; py = ny;
      checked += OW_OWN_NCAM;
      owOwnDiff(own, r, OW_OWN_CAM, OW_OWN_NCAM, PH[p].n, frames, &bad);
    }
  }
  if (!owOwnProof("checkowcam", own, r, OW_OWN_NCAM, 0)) bad++;
  printf("checkowcam: %ld shadow words checked over %d frames (10 phases), %ld mismatches%s\n",
         checked, frames, bad, bad ? "" : " -- BYTE-EXACT");
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --checkowmove: the overworld mover and camera end to end. Per frame: press a scripted d-pad state, run the
// oracle, run the port's mover over its own state (seeded once) with the same bits, feed its (dx,dy) to the
// camera, and compare player pos/vel/probe/phase and the six scroll shadows. The oracle provides only the
// initial state and the input bits.
int runCheckOwMove(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  static uint8_t own[0x20000]; memcpy(own, r, sizeof own);
  CtWorldCam cam; CtWorldCamSeed(&cam, own);
  // phases: blocked dirs (Right/Up at spawn), free walk (Left/Down), reversals, diagonals
  // (cardinal-priority), idle gaps, then walk again. 75 frames each.
  static const struct { uint16_t b; const char* n; } PH[12] = {
    {0x80,"Right"}, {0x00,"idle"}, {0x40,"Left"}, {0x20,"Down"}, {0x10,"Up"}, {0xA0,"DR"},
    {0x60,"DL"}, {0x00,"idle2"}, {0x50,"UL"}, {0x40,"Left2"}, {0x90,"UR"}, {0x80,"Right2"} };
  long checked = 0, bad = 0;
  int frames = 0;
  uint16_t prevB = 0;                              // the auto-joypad is one frame behind: the $F8
  for (int p = 0; p < 12; p++) {                   // word the mover reads in frame N was latched in
    for (int f = 0; f < 75; f++) {                 // the previous vblank (see CtReadJoypad)
      uint16_t b = PH[p].b;
      s->input1->currentState = b;
      CtOracleRunFrame(s);
      frames++;
      int dx = 0, dy = 0;
      owOwnFrame(own, r);
      CtWorldMoverFrame(own, own + 0x0D70, (prevB & 0x10) != 0, (prevB & 0x20) != 0, (prevB & 0x40) != 0, (prevB & 0x80) != 0, &dx, &dy);
      prevB = b;
      CtWorldCamFrame(&cam, own, dx, dy);
      checked += OW_OWN_NLEAD + OW_OWN_NCAM;
      owOwnDiff(own, r, OW_OWN_LEAD, OW_OWN_NLEAD, PH[p].n, frames, &bad);
      owOwnDiff(own, r, OW_OWN_CAM, OW_OWN_NCAM, PH[p].n, frames, &bad);
    }
  }
  if (!owOwnProof("checkowmove", own, r, OW_OWN_NCAM, 1)) bad++;
  printf("checkowmove: %ld values checked over %d frames (12 phases), %ld mismatches%s\n",
         checked, frames, bad, bad ? "" : " -- BYTE-EXACT");
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --checkowstream: the overworld tilemap streamer against the oracle's VRAM. Per frame: scripted d-pad, run the
// oracle, take the player's (dx,dy), run CtWorldStreamFrame (scroll + streaming over the port's tilemaps), then
// compare both 64x32 tilemaps (VRAM $6000/$6800, 2048 words each) and the scroll shadows.
int runCheckOwStream(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  static uint8_t own[0x20000]; memcpy(own, r, sizeof own);
  CtWorldCam cam; CtWorldCamSeed(&cam, own);
  static CtWorldStream stm;
  CtWorldStreamSeed(&stm, own, s->ppu->vram);
  int px = r[0x0D84] | (r[0x0D85] << 8), py = r[0x0D88] | (r[0x0D89] << 8);
  static const struct { uint16_t b; const char* n; } PH[8] = {
    {0x40,"Left"}, {0x20,"Down"}, {0x10,"Up"}, {0x80,"Right"},
    {0x40,"Left2"}, {0x10,"Up2"}, {0x20,"Down2"}, {0x00,"idle"} };
  long checked = 0, bad = 0;
  int frames = 0;
  for (int p = 0; p < 8; p++) {
    for (int f = 0; f < 100; f++) {
      s->input1->currentState = PH[p].b;
      CtOracleRunFrame(s);
      frames++;
      int nx = r[0x0D84] | (r[0x0D85] << 8), ny = r[0x0D88] | (r[0x0D89] << 8);
      int dx = nx - px, dy = ny - py;
      if (dx > 768) dx -= 1536; else if (dx < -768) dx += 1536;
      if (dy > 512) dy -= 1024; else if (dy < -512) dy += 1024;
      // The streamer writes the RAM the ROM's does: the scrolls and cursors stay its own, the rest (its direct page, the
      // staging at $E0, the NMI queue) starts from the cartridge's each frame.
      owOwnFrame(own, r);
      CtWorldStreamFrame(&stm, own, dx, dy);
      px = nx; py = ny;
      for (int bg = 0; bg < 2; bg++) {
        const uint16_t* want = s->ppu->vram + (bg == 0 ? 0x6000 : 0x6800);
        for (int i = 0; i < 0x800; i++) {
          checked++;
          if (stm.tilemap[bg][i] != want[i]) {
            if (bad < 16)
              printf("  MISMATCH f%d(%s) BG%d tilemap[%03X]: oracle=%04X c=%04X (cam %d,%d d=%d,%d)\n",
                     frames, PH[p].n, bg + 1, i, want[i], stm.tilemap[bg][i], CtWorldScrollAt(own, WR_BG1HOFS_SHADOW), CtWorldScrollAt(own, WR_BG1VOFS_SHADOW), dx, dy);
            bad++;
          }
        }
      }
      checked += 4;                                // BG1's and BG2's words (this drive's BG3 is --checkowcam's)
      owOwnDiff(own, r, OW_OWN_CAM, 4, PH[p].n, frames, &bad);
    }
  }
  if (!owOwnProof("checkowstream", own, r, 4, 0)) bad++;
  printf("checkowstream: %ld words checked over %d frames (8 phases), %ld mismatches%s\n",
         checked, frames, bad, bad ? "" : " -- BYTE-EXACT");
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --checkowentry: location entry. Walks a path across several entry cells comparing the record scan
// (CtWorldEntryScan vs the oracle's $1B32) every frame, then stops on the Truce-market entry cell, presses A and
// checks the transition: $0100 (dest), $0102/$0103 (dest tile), $0104 (flags), $0105 (return loc),
// $0107/$0108 (return cursors).
int runCheckOwEntry(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  // the walk: spawn -> over the door cells (22,18)/(22,19) -> wander -> back -> stop on (360,288)
  static const struct { uint16_t b; int n; } PH[] = {
    {0x40,72},{0x20,8},{0x40,8},{0x20,16},{0x40,16},{0x20,40},{0x10,40},{0x80,8},{0x40,8},{0x00,30} };
  long checked = 0, bad = 0;
  int frames = 0;
  uint16_t latched = 0xFFFF;
  int bit1 = (r[WR_CELL_SCAN_FLAGS] & 2) != 0;
  for (int p = 0; p < (int)(sizeof(PH)/sizeof(PH[0])); p++) {
    for (int f = 0; f < PH[p].n; f++) {
      s->input1->currentState = PH[p].b;
      CtOracleRunFrame(s);
      frames++;
      int px = r[WR_PARTY_X] | (r[WR_PARTY_X + 1] << 8), py = r[WR_PARTY_Y] | (r[WR_PARTY_Y + 1] << 8);
      uint16_t want = (uint16_t)(r[WR_ENTRANCE_REC_OFFSET] | (r[WR_ENTRANCE_REC_OFFSET + 1] << 8));
      // The record latch updates only on phase-1 (8 px boundary) frames: the mover re-reads the prop corners at
      // POS (C2/3550); if both carry entry bit 4 (C2/39AE) it sets $0282 bit 1 and the scanner latches the
      // matching record; otherwise bit 1 clears and the scanner forces $1B32 = FFFF. Between boundaries it holds.
      if (r[0x0D72] == 1) {
        int cx = px >> 3, cy = py >> 3;
        int entryProp = (CtWorldProp(r, cx - 1, cy - 1) & CtWorldProp(r, cx, cy - 1) & 4) != 0;
        bit1 = entryProp;
        if (entryProp) latched = CtWorldEntryScan(r, px, py);
      }
      uint16_t got = bit1 ? latched : 0xFFFF;
      checked++;
      if (got != want) {
        if (bad < 12) printf("  MISMATCH f%d $1B32: oracle=%04X c=%04X pos=(%d,%d) $0282=%02X\n", frames, want, got, px, py, r[WR_CELL_SCAN_FLAGS]);
        bad++;
      }
    }
  }
  // now standing on (360,288): predict the entry from the C record, press A, compare the load vars
  int px = r[0x0D84] | (r[0x0D85] << 8), py = r[0x0D88] | (r[0x0D89] << 8);
  uint16_t off = CtWorldEntryScan(r, px, py);
  CtWorldEntry e;
  if (!CtWorldEntryDecode(r, off, &e)) { printf("checkowentry: not on an entry cell at (%d,%d)?!\n", px, py); CtOracleDestroy(s); free(rom); return 1; }
  uint16_t retLoc = (uint16_t)(r[0x0100] | (r[0x0101] << 8));
  uint8_t retCol = (uint8_t)(((r[0xE5] | (r[0xE6] << 8)) + 0x10) % 0xC0);
  uint8_t retRow = (uint8_t)(((r[0xE9] | (r[0xEA] << 8)) + 0x10) & 0x7F);
  printf("checkowentry: on record +%04X (name %02X) -> predict loc=%03X tile=(%d,%d) flags=%X ret=%03X/(%02X,%02X); pressing A\n",
         off, e.nameId, e.destLoc, e.destX, e.destY, e.flags, retLoc, retCol, retRow);
  for (int f = 0; f < 4; f++) { s->input1->currentState = 0x100; CtOracleRunFrame(s); }
  int entered = 0;
  for (int f = 0; f < 300 && !entered; f++) {
    s->input1->currentState = 0;
    CtOracleRunFrame(s);
    if ((r[0x0100] | (r[0x0101] << 8)) < 0x1F0) entered = 1;
  }
  struct { int got, want; const char* n; } C[7] = {
    { r[0x0100] | (r[0x0101] << 8), e.destLoc, "destLoc$0100" }, { r[0x0102], e.destX, "destX$0102" },
    { r[0x0103], e.destY, "destY$0103" }, { r[0x0104], e.flags, "flags$0104" },
    { r[WR_RETURN_LOCATION] | (r[WR_RETURN_LOCATION + 1] << 8), retLoc, "retLoc$0105" }, { r[WR_RETURN_TILE_X], retCol, "retCol$0107" },
    { r[WR_RETURN_TILE_Y], retRow, "retRow$0108" } };
  for (int i = 0; i < 7; i++) {
    checked++;
    if (C[i].got != C[i].want) { printf("  MISMATCH %s: oracle=%04X c=%04X\n", C[i].n, C[i].got, C[i].want); bad++; }
  }
  printf("checkowentry: entered=%d; %ld values checked over %d walk frames + the transition, %ld mismatches%s\n",
         entered, checked, frames, bad, bad ? "" : " -- BYTE-EXACT");
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --checkowreturn: field -> overworld. From a savestate inside Truce market (loc 0x011), walk out the south
// exit, capture $0102/$0103/$0104 at the JML, predict the landing with CtWorldEnter (pos = cell*8, camera =
// pos - (128,112), cursors = cam/8) and compare pos/camera/cursors/scrolls after the load settles; then a
// 200-frame d-pad sweep with the port's camera and mover seeded from CtWorldEnter.
int runCheckOwReturn(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  int cellX = -1, cellY = -1, facing = -1, world = -1;
  for (int f = 0; f < 600; f++) {                 // walk down/out; capture the cell at the loc change
    s->input1->currentState = 0x20;
    CtOracleRunFrame(s);
    int loc = r[0x0100] | (r[0x0101] << 8);
    if (loc >= 0x1F0) {
      world = loc - 0x1F0; cellX = r[0x0102]; cellY = r[0x0103]; facing = r[0x0104];
      printf("checkowreturn: field exit fired at f%d -> world %d, cell (%d,%d), facing %d\n", f, world, cellX, cellY, facing);
      break;
    }
  }
  if (cellX < 0) { printf("checkowreturn: never exited the field\n"); CtOracleDestroy(s); free(rom); return 1; }
  for (int f = 0; f < 150; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }   // load + fade settle
  CtWorldCam cam;
  static uint8_t own[0x20000];
  CtWorldEnter(own, cellX, cellY);
  CtWorldLeadStart(own, own + 0x0D70); own[0x0D72] = 1;   // C2/3515-352A, 34FC
  long checked = 0, bad = 0;
  struct { int got, want; const char* n; } C[12] = {
    { r[0x0D84] | (r[0x0D85] << 8), CtWorldScrollAt(own, WR_PARTY_X), "posX" }, { r[0x0D88] | (r[0x0D89] << 8), CtWorldScrollAt(own, WR_PARTY_Y), "posY" },
    { r[0x20] | (r[0x21] << 8), CtWorldScrollAt(own, WR_BG1HOFS_SHADOW), "BG1H" }, { r[0x22] | (r[0x23] << 8), CtWorldScrollAt(own, WR_BG2HOFS_SHADOW), "BG2H" },
    { r[0x26] | (r[0x27] << 8), CtWorldScrollAt(own, WR_BG1VOFS_SHADOW), "BG1V" }, { r[0x28] | (r[0x29] << 8), CtWorldScrollAt(own, WR_BG2VOFS_SHADOW), "BG2V" },
    { r[0xE3] | (r[0xE4] << 8), CtWorldScrollAt(own, WR_VIEW_COL), "E3" }, { r[0xE5] | (r[0xE6] << 8), CtWorldScrollAt(own, WR_VIEW_COL + 2), "E5" },
    { r[0xE7] | (r[0xE8] << 8), CtWorldScrollAt(own, WR_VIEW_ROW), "E7" }, { r[0xE9] | (r[0xEA] << 8), CtWorldScrollAt(own, WR_VIEW_ROW + 2), "E9" },
    { r[0x0D72], own[0x0D72], "phase" }, { (int16_t)(r[0x0D8C] | (r[0x0D8D] << 8)), (int16_t)CtWorldScrollAt(own, 0x0D8C), "velX" } };
  for (int i = 0; i < 12; i++) {
    checked++;
    if (C[i].got != C[i].want) { printf("  MISMATCH landing %s: oracle=%04X c=%04X\n", C[i].n, C[i].got, C[i].want); bad++; }
  }
  // From here the port's mover and camera, seeded only from the field exit cell, must track the oracle.
  memcpy(own, r, sizeof own);
  CtWorldCamSeed(&cam, own);                      // re-sync BG3 (free-running drift) + counters
  CtWorldEnter(own, cellX, cellY);           // (CtWorldEnter leaves `$24` / `$2A` as they are)
  CtWorldLeadStart(own, own + 0x0D70);            // C2/3515: the lead starts at the place the load stored
  static const uint16_t SW[4] = { 0x40, 0x20, 0x80, 0x10 };
  uint16_t prevB = 0;
  for (int p = 0; p < 4; p++) {
    for (int f = 0; f < 50; f++) {
      uint16_t b = SW[p];
      s->input1->currentState = b;
      CtOracleRunFrame(s);
      int dx = 0, dy = 0;
      owOwnFrame(own, r);
      CtWorldMoverFrame(own, own + 0x0D70, (prevB & 0x10) != 0, (prevB & 0x20) != 0, (prevB & 0x40) != 0, (prevB & 0x80) != 0, &dx, &dy);
      CtWorldCamFrame(&cam, own, dx, dy);
      prevB = b;
      { char at[8]; snprintf(at, sizeof at, "sweep%d", p);
        checked += 6;                              // (BG2 steps with BG1: --checkowcam reads both)
        owOwnDiff(own, r, OW_OWN_LEAD, 2, at, f, &bad);
        owOwnDiff(own, r, OW_OWN_CAM, 1, at, f, &bad); owOwnDiff(own, r, OW_OWN_CAM + 2, 1, at, f, &bad);
        owOwnDiff(own, r, OW_OWN_CAM + 4, 2, at, f, &bad); }
    }
  }
  if (!owOwnProof("checkowreturn", own, r, OW_OWN_NCAM, 1)) bad++;
  printf("checkowreturn: %ld values (landing + 200-frame sweep), %ld mismatches%s\n",
         checked, bad, bad ? "" : " -- BYTE-EXACT");
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --owforce: force-load another overworld. Loads the world-0 savestate, writes $0100 = 0x1F0+world (and an
// arrival cell in $0102/$0103), and jumps the CPU to C2/0000 (the field dispatch's JML target; it disables NMI
// and re-inits from $0100). After the load settles: dump fb+wram+vram (pack inputs) and a savestate.
int runOwForce(const char* romPath, const char* statePath, int world, const char* outPath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  uint8_t* r = s->ram;
  for (int f = 0; f < 10; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  int loc = 0x1F0 + world;
  r[0x0100] = (uint8_t)loc; r[0x0101] = (uint8_t)(loc >> 8);
  r[0x0102] = 96; r[0x0103] = 64;                 // arrival cell (8px units): mid-map; adjusted after
  r[0x0104] = 0;
  s->cpu->k = 0xC2; s->cpu->pc = 0x0000;          // the engine entry the field's JML takes
  // CT_OWWRITEWATCH=<hexaddr>: report every CPU write to that WRAM address during the world load, with the
  // writer PC. A world load is the only event that repopulates the $7E1B00 page.
  const char* wwEnv = getenv("CT_OWWRITEWATCH");
  unsigned wwAdr = wwEnv ? (unsigned)strtoul(wwEnv, NULL, 16) : 0;
  if (wwEnv) { CtOracleInstallWriteHook(s); CtWriteLogStart(); }
  for (int f = 0; f < 240; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  if (wwEnv) {
    CtWriteLogStop();
    const CtWrite* log = CtWriteLogData();
    int n = CtWriteLogCount(), hits = 0;
    printf("owforce: write-watch $%04X over %d logged writes:\n", wwAdr, n);
    for (int i = 0; i < n && hits < 24; i++) {
      int wo = ctWramOff(log[i].adr);
      if (wo < 0 || (unsigned)wo != wwAdr) continue;
      printf("owforce:   [%d] $%04X = %02X   by %02X/%04X\n", hits, wwAdr, log[i].val, log[i].bank, log[i].pc);
      hits++;
    }
    if (!hits) printf("owforce:   NO CPU write to $%04X was logged -- it is not written by an instruction\n", wwAdr);
  }
  int nloc = r[0x0100] | (r[0x0101] << 8);
  printf("owforce: world %d -> loc=%03X player=(%d,%d) cam=(%d,%d)\n", world, nloc,
         r[0x0D84] | (r[0x0D85] << 8), r[0x0D88] | (r[0x0D89] << 8),
         r[0x20] | (r[0x21] << 8), r[0x26] | (r[0x27] << 8));
  char path[600];
  size_t fbsize = 512 * 480 * 4;
  uint8_t* fb = (uint8_t*)malloc(fbsize);
  snes_setPixels(s, fb);
  snprintf(path, sizeof(path), "%s.fb.raw", outPath);
  FILE* fp = fopen(path, "wb"); if (fp) { fwrite(fb, fbsize, 1, fp); fclose(fp); }
  free(fb);
  snprintf(path, sizeof(path), "%s.wram", outPath);
  fp = fopen(path, "wb"); if (fp) { fwrite(s->ram, 0x20000, 1, fp); fclose(fp); }
  snprintf(path, sizeof(path), "%s.vram", outPath);
  fp = fopen(path, "wb"); if (fp) { fwrite(s->ppu->vram, CT_VRAM_SIZE, 1, fp); fclose(fp); }
  StateHandler* sh = sh_init(true, NULL, 0);
  snes_handleState(s, sh);
  if (CtLakeStateSavePath(outPath, sh->data, sh->offset) != 0)
    printf("owforce: FAIL writing savestate '%s'\n", outPath);
  sh_free(sh);
  printf("owforce: state+dumps -> %s (+.wram +.vram +.fb.raw)\n", outPath);
  CtOracleDestroy(s); free(rom);
  return (nloc == loc) ? 0 : 1;
}

// --owsprite: the overworld player atlas, keyed by OBJ tile name. The player's pose is the lead block's anim
// descriptor (world.c CtWorldLeadAnimFrame: C2/3404 -> C2/1CDA -> C2/0E1D), one 16x16 OBJ piece naming a tile in
// the high name table (OBSEL $60: names $100.. at VRAM byte $2000), drawn with the palette in the lead's attr
// +0F ($A8 -> OBJ palette 4). The atlas is every 16x16 tile the lead's scripts can name, walked from the ROM's
// tables (C2:39AA stand ids, C2:397F walk ids, +$0C for Magus, $A2 the fidget) through their op-4 descriptors and
// decoded from the state's VRAM and CGRAM. Output <out>.spr: [n u8] then per frame {fac=$FE, par=name lo,
// mov=name hi, w=16, h=16, ox=0, oy=0, 16*16*4 RGBA}; the host picks the frame by name and applies dX/dY and flips.
int runOwSprite(const char* romPath, const char* statePath, const char* outPath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  int lead = 0;
  for (int b = 0x0B30; b < 0x1B30; b += 0x40)
    if ((r[b] | (r[b + 1] << 8)) == 0x3404) { lead = b; break; }
  if (!lead) { printf("owsprite: no lead block (handler $3404) in this state\n"); CtOracleDestroy(s); free(rom); return 1; }
  int attr = r[lead + 0x0F], pal = 128 + ((attr >> 1) & 7) * 16;
  // the ids the interactive lead path installs (C2/3987 stand, C2/3953 walk, C2/35CB fidget; +$0C = Magus)
  static const uint8_t IDS[] = { 0x03, 0x00, 0x06, 0x09, 0x04, 0x05, 0x01, 0x02, 0x07, 0x08, 0x0A, 0x0B,
                                 0x0F, 0x0C, 0x12, 0x15, 0x10, 0x11, 0x0D, 0x0E, 0x13, 0x14, 0x16, 0x17, 0xA2 };
  int names[64], nn = 0;
  for (size_t i = 0; i < sizeof IDS; i++) {
    int pc = rom[0x03E000 + IDS[i] * 2] | (rom[0x03E000 + IDS[i] * 2 + 1] << 8);   // C2/1CDA: LDA $C3E000,X (file 0x03E000)
    for (int guard = 0; guard < 32; guard++) {                                     // walk the script's op list
      const uint8_t* op = rom + 0x030000 + (pc & 0xFFFF);
      if (op[0] == 0x04) {                                                         // SHOW descriptor
        const uint8_t* dsc = rom + 0x030000 + (op[1] | (op[2] << 8));
        for (int k = 0; k < dsc[0]; k++) {
          int nm = (dsc[1 + k * 4 + 2] | (dsc[1 + k * 4 + 3] << 8)) & 0x1FF, seen = 0;
          for (int j = 0; j < nn; j++) if (names[j] == nm) seen = 1;
          if (!seen && nn < 64) names[nn++] = nm;
        }
        pc += 4;
      } else if (op[0] == 0x05 || op[0] <= 0x02) pc += 2;
      else break;                                                                  // op 3 = the loop, or unknown
    }
  }
  typedef struct { uint8_t fac, par, mov, w, h; int8_t ox, oy; uint8_t px[16 * 16 * 4]; } Frame;
  static Frame fr[64]; int nfr = 0;
  const uint8_t* vb = (const uint8_t*)s->ppu->vram;
  for (int i = 0; i < nn; i++) {
    Frame* cur = &fr[nfr]; memset(cur, 0, sizeof *cur);
    cur->fac = 0xFE; cur->par = (uint8_t)(names[i] & 0xFF); cur->mov = (uint8_t)(names[i] >> 8); cur->w = 16; cur->h = 16;
    int base = (names[i] & 0x100) ? 0x2000 : 0;                                   // OBSEL $60: the second name table
    int opaque = 0;
    for (int py = 0; py < 16; py++)
      for (int pxx = 0; pxx < 16; pxx++) {
        int ch = ((names[i] & 0xFF) + (pxx >> 3) + (py >> 3) * 0x10) & 0xFF;      // OBJ name rows of 16
        int ba = base + ch * 32, row = py & 7, kk = 7 - (pxx & 7);
        uint8_t b0 = vb[ba + row * 2], b1 = vb[ba + row * 2 + 1], b2 = vb[ba + 16 + row * 2], b3 = vb[ba + 16 + row * 2 + 1];
        uint8_t v4 = (uint8_t)(((b0 >> kk) & 1) | (((b1 >> kk) & 1) << 1) | (((b2 >> kk) & 1) << 2) | (((b3 >> kk) & 1) << 3));
        if (!v4) continue;
        uint16_t cw = s->ppu->cgram[pal + v4];
        uint8_t* d = cur->px + (py * 16 + pxx) * 4;
        d[0] = (uint8_t)(((cw & 31) << 3) | ((cw & 31) >> 2));
        d[1] = (uint8_t)((((cw >> 5) & 31) << 3) | (((cw >> 5) & 31) >> 2));
        d[2] = (uint8_t)((((cw >> 10) & 31) << 3) | (((cw >> 10) & 31) >> 2));
        d[3] = 255; opaque++;
      }
    if (opaque) nfr++;
  }
  char path[600]; snprintf(path, sizeof path, "%s.spr", outPath);
  FILE* fp = fopen(path, "wb");
  if (fp) {
    fputc(nfr, fp);
    for (int k = 0; k < nfr; k++) {
      fputc(fr[k].fac, fp); fputc(fr[k].par, fp); fputc(fr[k].mov, fp);
      fputc(fr[k].w, fp); fputc(fr[k].h, fp); fputc((uint8_t)fr[k].ox, fp); fputc((uint8_t)fr[k].oy, fp);
      fwrite(fr[k].px, (size_t)fr[k].w * fr[k].h * 4, 1, fp);
    }
    fclose(fp);
  }
  printf("owsprite: lead %04X attr %02X (OBJ pal %d): %d tile(s) -> %s.spr  (", lead, attr, (attr >> 1) & 7, nfr, outPath);
  for (int k = 0; k < nfr; k++) printf("%03X ", fr[k].par | (fr[k].mov << 8));
  printf(")\n");
  CtOracleDestroy(s); free(rom);
  return nfr ? 0 : 1;
}

// --owboat: the coastal boat sprite, captured without navigating. The 1000 AD overworld has a parked ambient
// object (script@0E04, attr +0F = 0xB4) that bobs a 32x32 ship in place; its anim sub-VM (bank C3 bytecode at
// block +0B/0C) ticks every frame even off screen, so its anim PCs are read from the loaded state, dereferenced
// in the ROM to OAM sprite lists, and decoded from the resident OBJ VRAM. Output <out>.spr feeds
// extract_assets.py -> CT_ASSET_WORLDSPR id 2 -> the host worldCompose.
int runOwBoat(const char* romPath, const char* statePath, const char* outPath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  #define C3(addr) rom[0x030000 + (addr)]
  // Assemble one ambient object's sprite into a frame atlas (OWBOAT_OBJ = script addr, default 0x0E04, the
  // boat): collect its anim PCs in bob order, dereference each (op 04 -> sprite list [count {yoff xoff tile
  // attr}]), draw every 16x16 sub-sprite at its offset on a shared canvas, decoded from OBJ VRAM in the object's
  // palette ((+0F>>1)&7). Writes <out>.spr (WORLDSPR layout: nframes, then per frame [idx,0,0,w,h,ox,oy] + w*h*4).
  const uint8_t* vb = (const uint8_t*)s->ppu->vram;
  int target = getenv("OWBOAT_OBJ") ? (int)strtol(getenv("OWBOAT_OBJ"), NULL, 16) : 0x0E04;
  int tb = -1;
  for (int b = 0x0B30; b < 0x1B30; b += 0x40)
    if ((r[b] | (r[b + 1] << 8)) == 0x0F63 && (r[b + 7] | (r[b + 8] << 8)) == target) { tb = b; break; }
  if (tb < 0) { printf("owboat: no object with script@%04X\n", target); CtOracleDestroy(s); free(rom); return 1; }
  int paln = (r[tb + 0x0F] >> 1) & 7, pal = 128 + paln * 16;
  // gather distinct anim PCs in first-seen order
  int pcs[16], npc = 0;
  for (int f = 0; f < 180 && npc < 16; f++) {
    s->input1->currentState = 0; CtOracleRunFrame(s);
    int pc = r[tb + 0x0B] | (r[tb + 0x0C] << 8);
    if (r[tb + 0x0D] != 0xC3) continue;
    int dup = 0; for (int k = 0; k < npc; k++) if (pcs[k] == pc) dup = 1;
    if (!dup) pcs[npc++] = pc;
  }
  // canvas: 48x48 centered (offsets are small signed); anchor at (24,24)
  int CWp = 48, CHp = 48, ANC = 24;
  typedef struct { uint8_t px[48 * 48 * 4]; int used; } BoatFrame;
  static BoatFrame bf[16]; int nbf = 0;
  printf("owboat: target script@%04X block=%04X pal=%d, %d anim steps\n", target, tb, paln, npc);
  for (int k = 0; k < npc; k++) {
    int pc = pcs[k]; if (C3(pc) != 0x04) continue;
    int sp = C3(pc + 1) | (C3(pc + 2) << 8), cnt = C3(sp);
    BoatFrame cur; memset(&cur, 0, sizeof cur);
    printf("  step %d PC C3:%04X count=%d:", k, pc, cnt);
    for (int u = 0; u < cnt; u++) {
      int xoff = (int8_t)C3(sp + 1 + u * 4 + 0), yoff = (int8_t)C3(sp + 1 + u * 4 + 1);  // [xoff,yoff,tile,attr]
      int tile = C3(sp + 1 + u * 4 + 2), attr = C3(sp + 1 + u * 4 + 3);
      int fx = (attr >> 6) & 1, fy = (attr >> 7) & 1, nameBit = attr & 1;
      printf(" {t%02X @%d,%d a%02X}", tile, xoff, yoff, attr);
      for (int py = 0; py < 16; py++)
        for (int pxx = 0; pxx < 16; pxx++) {
          int sxp = fx ? 15 - pxx : pxx, syp = fy ? 15 - py : py;
          int t = (tile + (sxp / 8) + (syp / 8) * 0x10) & 0xFF;
          int ba = t * 32 + (nameBit ? 0x2000 : 0), row = syp & 7, kk = 7 - (sxp & 7);
          uint8_t b0 = vb[ba + row * 2], b1 = vb[ba + row * 2 + 1], b2 = vb[ba + 16 + row * 2], b3 = vb[ba + 16 + row * 2 + 1];
          uint8_t v4 = (uint8_t)(((b0 >> kk) & 1) | (((b1 >> kk) & 1) << 1) | (((b2 >> kk) & 1) << 2) | (((b3 >> kk) & 1) << 3));
          if (!v4) continue;
          int X = ANC + xoff + pxx, Y = ANC + yoff + py;
          if (X < 0 || X >= CWp || Y < 0 || Y >= CHp) continue;
          uint16_t cw = s->ppu->cgram[pal + v4];
          uint8_t* d = cur.px + ((size_t)Y * CWp + X) * 4;
          d[0] = (uint8_t)(((cw & 31) << 3) | ((cw & 31) >> 2));
          d[1] = (uint8_t)((((cw >> 5) & 31) << 3) | (((cw >> 5) & 31) >> 2));
          d[2] = (uint8_t)((((cw >> 10) & 31) << 3) | (((cw >> 10) & 31) >> 2));
          d[3] = 255; cur.used = 1;
        }
    }
    printf("\n");
    if (cur.used) bf[nbf++] = cur;
  }
  // crop to the common bounding box across all frames (so the boat sits tight in the .spr)
  int minx = CWp, miny = CHp, maxx = 0, maxy = 0;
  for (int k = 0; k < nbf; k++)
    for (int Y = 0; Y < CHp; Y++)
      for (int X = 0; X < CWp; X++)
        if (bf[k].px[((size_t)Y * CWp + X) * 4 + 3]) {
          if (X < minx) minx = X; if (X > maxx) maxx = X; if (Y < miny) miny = Y; if (Y > maxy) maxy = Y;
        }
  int ow = maxx - minx + 1, oh = maxy - miny + 1;
  char path[600]; snprintf(path, sizeof path, "%s.spr", outPath);
  FILE* fp = fopen(path, "wb");
  if (fp) {
    fputc(nbf, fp);
    for (int k = 0; k < nbf; k++) {
      fputc(k, fp); fputc(0, fp); fputc(0, fp);
      fputc(ow, fp); fputc(oh, fp); fputc((uint8_t)(minx - ANC), fp); fputc((uint8_t)(miny - ANC), fp);
      for (int Y = miny; Y <= maxy; Y++)
        fwrite(bf[k].px + ((size_t)Y * CWp + minx) * 4, (size_t)ow * 4, 1, fp);
    }
    fclose(fp);
  }
  printf("owboat: %d frames %dx%d (anchor offset %d,%d) -> %s.spr\n",
         nbf, ow, oh, minx - ANC, miny - ANC, outPath);
  #undef C3
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --owbirdtrack: follow one long-lived bird for N frames (position, 16.16 velocity, anim pointer/state B+0B/0E,
// OAM tile) to see velocity changes (turning) and the flap cadence the anim sub-VM produces.
int runOwBirdTrack(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  int b = 0x0FB0;                                  // the (462,424) bird: longest expected lifetime
  printf("tracking obj %04X script=%04X\n", b, r[b + 7] | (r[b + 8] << 8));
  uint16_t pvf[4] = { 0, 0, 0, 0 };
  uint16_t pAnim = 0xFFFF;
  int lastTile = -1, tileFlips = 0;
  char seq[100]; int nseq = 0;
  for (int f = 0; f < 1400; f++) {
    s->input1->currentState = 0;
    CtOracleRunFrame(s);
    if ((r[b] | (r[b + 1] << 8)) != 0x0F63) { printf("  f%d DIED at pos=(%d,%d)\n", f, r[b + 0x14] | (r[b + 0x15] << 8), r[b + 0x18] | (r[b + 0x19] << 8)); break; }
    uint16_t vf[4] = { (uint16_t)(r[b + 0x1A] | (r[b + 0x1B] << 8)), (uint16_t)(r[b + 0x1C] | (r[b + 0x1D] << 8)),
                       (uint16_t)(r[b + 0x1E] | (r[b + 0x1F] << 8)), (uint16_t)(r[b + 0x20] | (r[b + 0x21] << 8)) };
    if (memcmp(vf, pvf, sizeof vf) != 0) {
      printf("  f%-4d VEL CHANGE -> vx=%04X.%04X vy=%04X.%04X pos=(%d,%d) pc=%04X anim=%04X st=%02X\n",
             f, vf[1], vf[0], vf[3], vf[2],
             r[b + 0x14] | (r[b + 0x15] << 8), r[b + 0x18] | (r[b + 0x19] << 8),
             r[b + 7] | (r[b + 8] << 8), r[b + 0x0B] | (r[b + 0x0C] << 8), r[b + 0x0E]);
      memcpy(pvf, vf, sizeof vf);
    }
    uint16_t an = (uint16_t)(r[b + 0x0B] | (r[b + 0x0C] << 8));
    if (an != pAnim) { printf("  f%-4d animptr -> %04X (st=%02X)\n", f, an, r[b + 0x0E]); pAnim = an; }
    // find this bird's OAM tile by screen pos
    int sx = ((r[b + 0x14] | (r[b + 0x15] << 8)) - (r[0x22] | (r[0x23] << 8)) + 1536 * 2) % 1536;
    int sy = ((r[b + 0x18] | (r[b + 0x19] << 8)) - (r[0x28] | (r[0x29] << 8)) + 1024 * 2) % 1024;
    if (sx < 256 && sy < 224 && nseq < 99) {
      for (int i = 0; i < 128; i++) {
        int ox = s->ppu->oam[i * 2] & 0xFF, oy = (s->ppu->oam[i * 2] >> 8) & 0xFF;
        if (oy >= 0xE0) continue;
        if (ox > sx - 14 && ox < sx + 6 && oy > sy - 14 && oy < sy + 6) {
          int tile = s->ppu->oam[i * 2 + 1] & 0xFF;
          if (tile != lastTile) { if (f < 200) seq[nseq++] = (char)('A' + (tile & 15)); lastTile = tile; tileFlips++; }
          break;
        }
      }
    }
  }
  seq[nseq] = 0;
  printf("tile-change seq (first 200f): %s  (total tile changes: %d)\n", seq, tileFlips);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --owspawnwatch: watch the overworld for new object spawns (any handler): frame, block, handler, script ptr,
// position and velocity of every block that comes alive, plus the registered-script slots. OWSPAWN_BTN = a
// d-pad button to hold (hex).
int runOwSpawnWatch(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  uint16_t btn = 0;
  if (getenv("OWSPAWN_BTN")) btn = (uint16_t)strtol(getenv("OWSPAWN_BTN"), NULL, 16);
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  uint16_t prevH[64];
  for (int k = 0; k < 64; k++) prevH[k] = (uint16_t)(r[0x0B30 + k * 0x40] | (r[0x0B31 + k * 0x40] << 8));
  int shown = 0;
  for (int f = 0; f < 1800 && shown < 40; f++) {
    s->input1->currentState = btn;
    CtOracleRunFrame(s);
    for (int k = 0; k < 64; k++) {
      int b = 0x0B30 + k * 0x40;
      uint16_t h = (uint16_t)(r[b] | (r[b + 1] << 8));
      if (h != prevH[k]) {
        if (h)
          printf("  f%-4d SPAWN @%04X handler=%04X script=%02X:%04X pos=(%d,%d) vel=(%04X.%04X,%04X.%04X) regs=%04X/%04X/%04X/%04X\n",
                 f, b, h, r[b + 9], r[b + 7] | (r[b + 8] << 8),
                 r[b + 0x14] | (r[b + 0x15] << 8), r[b + 0x18] | (r[b + 0x19] << 8),
                 r[b + 0x1C] | (r[b + 0x1D] << 8), r[b + 0x1A] | (r[b + 0x1B] << 8),
                 r[b + 0x20] | (r[b + 0x21] << 8), r[b + 0x1E] | (r[b + 0x1F] << 8),
                 r[0x1B3B] | (r[0x1B3C] << 8), r[0x1B3D] | (r[0x1B3E] << 8),
                 r[0x1B3F] | (r[0x1B40] << 8), r[0x1B41] | (r[0x1B42] << 8));
        else
          printf("  f%-4d death @%04X (was %04X)\n", f, b, prevH[k]);
        prevH[k] = h;
        shown++;
      }
    }
  }
  printf("owspawnwatch: done (%d events)\n", shown);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --ppuregs: print the PPU layer setup (mode, per-BG tilemap/char addresses) after loading a savestate and
// running a --btnscript.
int runPpuRegs(const char* romPath, const char* statePath, const char* btnScript) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  if (btnScript) {
    CtBtnScript bs = { btnScript }; uint16_t b; int n;
    while (ctBtnNext(&bs, &b, &n))
      for (int f = 0; f < n; f++) { s->input1->currentState = b; CtOracleRunFrame(s); }
  }
  printf("mode=%d brightness=%d\n", s->ppu->mode, s->ppu->brightness);
  printf("mosaic size=%d bg=%d%d%d%d\n", s->ppu->mosaicSize, s->ppu->bgLayer[0].mosaicEnabled, s->ppu->bgLayer[1].mosaicEnabled,
         s->ppu->bgLayer[2].mosaicEnabled, s->ppu->bgLayer[3].mosaicEnabled);   /* $2106: size-1 in bits 4-7, BG enables in bits 0-3 */
  for (int i = 0; i < 4; i++)
    printf("BG%d tilemapAdr=%04X(w) tileAdr=%04X(w) big=%d wider=%d higher=%d hS=%d vS=%d\n", i + 1,
           s->ppu->bgLayer[i].tilemapAdr, s->ppu->bgLayer[i].tileAdr, s->ppu->bgLayer[i].bigTiles,
           s->ppu->bgLayer[i].tilemapWider, s->ppu->bgLayer[i].tilemapHigher,
           s->ppu->bgLayer[i].hScroll, s->ppu->bgLayer[i].vScroll);
  printf("CGRAM[0..47]:");
  for (int i = 0; i < 48; i++) printf(" %04X", s->ppu->cgram[i]);
  printf("%c", 10);
  FILE* fp = fopen("build/ppuregs.cgram", "wb");
  if (fp) { fwrite(s->ppu->cgram, 2, 256, fp); fclose(fp); }
  fp = fopen("build/ppuregs.oam", "wb");
  if (fp) { fwrite(s->ppu->oam, 2, 512, fp); fwrite(s->ppu->highOam, 1, 32, fp); fclose(fp); }
  // Mode 7 and colour math. The $C3 title overlay drives BG1 through the mode-7 registers every frame (matrix
  // from $7E:005A-0061, scroll from $7E:0A02/0A04; disasm/notes/title_intro.md); the rotation centre is
  // write-only with no WRAM shadow, so the PPU's own value is reported.
  printf("m7: A=%d B=%d C=%d D=%d X=%d Y=%d hofs=%d vofs=%d largeField=%d charFill=%d xFlip=%d yFlip=%d extBg=%d\n",
         (int16_t)s->ppu->m7matrix[0], (int16_t)s->ppu->m7matrix[1], (int16_t)s->ppu->m7matrix[2],
         (int16_t)s->ppu->m7matrix[3], (int16_t)s->ppu->m7matrix[4], (int16_t)s->ppu->m7matrix[5],
         (int16_t)s->ppu->m7matrix[6], (int16_t)s->ppu->m7matrix[7], s->ppu->m7largeField, s->ppu->m7charFill,
         s->ppu->m7xFlip, s->ppu->m7yFlip, s->ppu->m7extBg);
  printf("math: clip=%d preventMath=%d subtract=%d half=%d fixed=(%d,%d,%d) addSub=%d TM=%d%d%d%d%d TS=%d%d%d%d%d\n",
         s->ppu->clipMode, s->ppu->preventMathMode, s->ppu->subtractColor, s->ppu->halfColor,
         s->ppu->fixedColorR, s->ppu->fixedColorG, s->ppu->fixedColorB, s->ppu->addSubscreen,
         s->ppu->layer[0].mainScreenEnabled, s->ppu->layer[1].mainScreenEnabled,
         s->ppu->layer[2].mainScreenEnabled, s->ppu->layer[3].mainScreenEnabled,
         s->ppu->layer[4].mainScreenEnabled, s->ppu->layer[0].subScreenEnabled,
         s->ppu->layer[1].subScreenEnabled, s->ppu->layer[2].subScreenEnabled,
         s->ppu->layer[3].subScreenEnabled, s->ppu->layer[4].subScreenEnabled);
  printf("objSize=%d objTileAdr1=%04X objTileAdr2=%04X\n", s->ppu->objSize, s->ppu->objTileAdr1, s->ppu->objTileAdr2);
  for (int b = 0; b < 4; b++)
    printf("bg%d: map=%04X chr=%04X big=%d/%d scroll=(%d,%d)\n", b + 1, s->ppu->bgLayer[b].tilemapAdr,
           s->ppu->bgLayer[b].tileAdr, s->ppu->bgLayer[b].tilemapWider, s->ppu->bgLayer[b].tilemapHigher,
           s->ppu->bgLayer[b].hScroll, s->ppu->bgLayer[b].vScroll);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --checkowobj: the ambient object VM (CtWorldAmbientFrame) over a private WRAM copy in lockstep with the
// oracle (idle, static camera). Compares each script-VM object's script pointer, wait counter, position and
// velocity per frame while alive on both sides, its death (the 78A1 off-screen check feeding op 52), and the
// anim sub-VM fields (+0B..+0E, +26, C2/0E1D). Not ported: spawning native-handler children.
int runCheckOwObj(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  static uint8_t my[0x20000];
  memcpy(my, r, sizeof my);
  memcpy(my + 0x1E000, rom + 0xFE00, 0x100);        // stage the spawner ROM tables (RNG + launch
  memcpy(my + 0x1E100, rom + 0x06F640, 0x80);       // velocities) where the C natives read them
  CtWorldCam cam; CtWorldCamSeed(&cam, r);
  int tracked[64], nt = 0;
  for (int b = 0x0B30; b < 0x1B30; b += 0x40)
    if ((r[b] | (r[b + 1] << 8)) == 0x0F63) tracked[nt++] = b;
  // Op 0x30 (C2/1CDA) on its own: the ambient objects in every capture are seeded with their anim pointer
  // resolved, so no scene-driven check re-executes the op. C2/1CDA indexes its table ($C3E000) directly by the
  // 8-bit id, so the port is asked for the seven era ids and compared with the ROM's table bytes (file offset
  // 0x3E000 + id*2).
  { static const unsigned short want[7] = { 0xF836, 0xF83A, 0xF83E, 0xF842, 0xF846, 0xF84A, 0xF84E };
    int bad = 0;
    printf("checkowobj: op30 era $75..$7B ->");
    for (int k = 0; k < 7; k++) {
      unsigned got = CtWorldAnimPtrForId(0x75 + k);
      printf(" %04X", got);
      if (got != want[k]) bad++;
    }
    printf(" (%d wrong)\n", bad); }
  printf("checkowobj: %d script-VM objects tracked\n", nt);
  // +0B/+0C/+0D/+0E (the anim sub-VM's script pointer, bank and dwell) and +26 (the flag its sequences
  // INC/zero around the up-stroke) are compared (C2/0E1D is ported).
  static const int OFF[] = { 0x07, 0x08, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x12, 0x13, 0x14, 0x15,
                             0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F, 0x20,
                             0x21, 0x22, 0x26 };
  long checked = 0, bad = 0;
  int deaths = 0;
  // The ambient VM's sound requests ($1BE8-$1BEB, committed through C2/2ED9) leave every per-object field above
  // unchanged, so they are graded separately: both sides write the same WRAM image, so the mailbox is compared
  // directly on the frames where either side moves it, and counted in the signature.
  long sndO = 0, sndM = 0, sndBad = 0;
  uint8_t pO[4], pM[4];
  memcpy(pO, r + 0x1BE8, 4); memcpy(pM, my + 0x1BE8, 4);
  for (int f = 0; f < 1000; f++) {
    s->input1->currentState = 0;
    CtOracleRunFrame(s);
    CtWorldDrawListReset(my);                      // C2/032B: the draw list is emptied before every object pass
    CtWorldAmbientFrame(my, &cam, NULL);
    { int chO = memcmp(pO, r + 0x1BE8, 4) != 0, chM = memcmp(pM, my + 0x1BE8, 4) != 0;
      if (chO) sndO++;
      if (chM) sndM++;
      if ((chO || chM) && memcmp(r + 0x1BE8, my + 0x1BE8, 4) != 0) {
        if (sndBad < 6)
          printf("  SOUND MISMATCH f%d: oracle=%02X%02X%02X%02X mine=%02X%02X%02X%02X\n", f,
                 r[WR_SOUND_REQ_CMD], r[WR_SOUND_REQ_CMD + 1], r[WR_SOUND_REQ_CMD + 2], r[WR_SOUND_REQ_CMD + 3], my[0x1BE8], my[0x1BE9], my[0x1BEA], my[0x1BEB]);
        sndBad++;
      }
      memcpy(pO, r + 0x1BE8, 4); memcpy(pM, my + 0x1BE8, 4); }
    for (int k = 0; k < nt; k++) {
      int b = tracked[k];
      if (b < 0) continue;
      int oa = (r[b] | (r[b + 1] << 8)) == 0x0F63, ma = (my[b] | (my[b + 1] << 8)) == 0x0F63;
      if (oa != ma) {
        if (bad < 12) printf("  DEATH MISMATCH f%d obj %04X: oracle alive=%d mine=%d (pc o=%04X m=%04X)\n",
                             f, b, oa, ma, r[b + 7] | (r[b + 8] << 8), my[b + 7] | (my[b + 8] << 8));
        bad++; tracked[k] = -1; continue;
      }
      if (!oa) { tracked[k] = -1; deaths++; continue; }
      for (int i = 0; i < (int)(sizeof(OFF) / sizeof(OFF[0])); i++) {
        checked++;
        if (r[b + OFF[i]] != my[b + OFF[i]]) {
          if (bad < 12) printf("  MISMATCH f%d obj %04X +%02X: oracle=%02X mine=%02X (pc o=%04X m=%04X)\n",
                               f, b, OFF[i], r[b + OFF[i]], my[b + OFF[i]],
                               r[b + 7] | (r[b + 8] << 8), my[b + 7] | (my[b + 8] << 8));
          bad++;
        }
      }
    }
  }
  printf("checkowobj: %ld fields over 1000 frames, %ld mismatches, %d matched deaths%s\n",
         checked, bad, deaths, bad ? "" : " -- EXACT");
  printf("checkowobj: sound requests $1BE8-$1BEB -- oracle %ld, mine %ld, %ld disagreements\n",
         sndO, sndM, sndBad);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --owballoons: capture the Leene's Square fair balloon sprites from the new-game intro pan. They are OBJ
// priority-3 sprites (attr bits 5-4 = 3) at OBJ char base $0000: the booth popper cycles $00/$02/$04/$06/$08
// (palette 0), the rising bunches are tile $0A (16x16, palettes 1/2/3). Settles to the fair hold (~f870) and
// captures the bunches only, deduped by (OAM tile, palette). The .spr header's byte 1 = tile and byte 2 = palette,
// so the renderer picks a frame from the live $0B30 object's +0F nibble and anim counter.
int runOwBalloons(const char* romPath, const char* statePath, const char* outPath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  for (int f = 0; f < 870; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }  // settle to the fair hold
  typedef struct { uint8_t tile, pal, w; uint8_t px[16 * 16 * 4]; int seen; } BF;
  static BF bf[32]; int nbf = 0;
  for (int f = 0; f < 600; f++) {                           // long window: the spawner cycles all 4 bunch palettes (0/1/2/3)
    s->input1->currentState = 0;
    CtOracleRunFrame(s);
    for (int i = 0; i < 128; i++) {
      int oy = (s->ppu->oam[i * 2] >> 8) & 0xFF;
      if (oy >= 0xE0) continue;
      int tile = s->ppu->oam[i * 2 + 1] & 0xFF, attr = (s->ppu->oam[i * 2 + 1] >> 8) & 0xFF;
      if ((attr & 0x30) != 0x30) continue;                  // OBJ priority 3 only
      if (tile != 0x0A) continue;                           // the rising bunch only (char $0A, 16x16). Chars $00-$08
      // here are the coastal boat (it overwrites the explosion puffs in the new-game pan); tools/owbpal0.py supplies
      // the cream/white pop and the settled bunch palettes from anim_leenes_square.state, overwriting this.
      int curpal = (attr >> 1) & 7, fx = (attr >> 6) & 1, fy = (attr >> 7) & 1;
      int sz = 16;                                          // bunch only
      uint8_t px[16 * 16 * 4]; memset(px, 0, sizeof px);
      int any = 0;
      for (int py = 0; py < sz; py++)
        for (int pxx = 0; pxx < sz; pxx++) {
          int sxp = fx ? sz - 1 - pxx : pxx, syp = fy ? sz - 1 - py : py;
          int t = (tile + (sxp / 8) + (syp / 8) * 0x10) & 0xFF;   // 16x16 = 2x2 tiles; 8x8 = just the base tile
          int ba = t * 32 + ((attr & 1) ? 0x2000 : 0);           // attr&1 = char bit8 -> OBJ page 2 (objTileAdr2 = byte 0x2000)
          int row = syp & 7, kk = 7 - (sxp & 7);
          const uint8_t* vb = (const uint8_t*)s->ppu->vram;
          uint8_t b0 = vb[ba + row * 2], b1 = vb[ba + row * 2 + 1];
          uint8_t b2 = vb[ba + 16 + row * 2], b3 = vb[ba + 16 + row * 2 + 1];
          uint8_t v4 = (uint8_t)(((b0 >> kk) & 1) | (((b1 >> kk) & 1) << 1) | (((b2 >> kk) & 1) << 2) | (((b3 >> kk) & 1) << 3));
          if (!v4) continue;
          any = 1;
          uint16_t cw = s->ppu->cgram[128 + curpal * 16 + v4];
          uint8_t* d = px + (py * sz + pxx) * 4;
          d[0] = (uint8_t)(((cw & 31) << 3) | ((cw & 31) >> 2));
          d[1] = (uint8_t)((((cw >> 5) & 31) << 3) | (((cw >> 5) & 31) >> 2));
          d[2] = (uint8_t)((((cw >> 10) & 31) << 3) | (((cw >> 10) & 31) >> 2));
          d[3] = 255;
        }
      if (!any) continue;                                  // (char $08 is a blank tile -> never captured = the pop fade-out)
      int k;
      for (k = 0; k < nbf; k++) if (bf[k].tile == tile && bf[k].pal == curpal) break;
      if (k == nbf && nbf < 32) { bf[nbf].tile = (uint8_t)tile; bf[nbf].pal = (uint8_t)curpal; bf[nbf].w = (uint8_t)sz; memcpy(bf[nbf].px, px, sizeof px); bf[nbf].seen = 0; nbf++; }
      if (k < nbf) bf[k].seen++;
    }
  }
  char path[600]; snprintf(path, sizeof path, "%s.spr", outPath);
  FILE* fp = fopen(path, "wb");
  if (fp) {
    fputc(nbf, fp);
    for (int k = 0; k < nbf; k++) {
      fputc(k, fp); fputc(bf[k].tile, fp); fputc(bf[k].pal, fp);     // byte1 = OAM base tile, byte2 = palette
      fputc(bf[k].w, fp); fputc(bf[k].w, fp); fputc((uint8_t)-8, fp); fputc((uint8_t)-8, fp);  // w=h: 8 explosion / 16 bunch
      fwrite(bf[k].px, (size_t)bf[k].w * bf[k].w * 4, 1, fp);        // px rows are w-wide; byte count = w*h*4 (the host advances by it)
    }
    fclose(fp);
  }
  printf("owballoons: %d unique frames -> %s.spr:", nbf, outPath);
  for (int k = 0; k < nbf; k++) printf(" #%d(t%02X p%d x%d)", k, bf[k].tile, bf[k].pal, bf[k].seen);
  printf("\n");
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --owbirds: capture the ambient OBJ frames (birds) and their animation cycle. Idles N frames; each frame
// decodes every non-player OBJ on screen, dedupes by pixel hash, and records the per-frame frame-index sequence
// (the char-upload animation phase). Atlas -> <out>.spr in --owsprite's format (facing = frame index,
// parity/moving = 0).
int runOwBirds(const char* romPath, const char* statePath, const char* outPath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  typedef struct { uint32_t hash; uint8_t w, h; uint8_t px[16 * 16 * 4]; int seen; } BF;
  static BF bf[16]; int nbf = 0;
  int seq[240]; int nseq = 0;
  for (int f = 0; f < 240; f++) {
    s->input1->currentState = 0;
    CtOracleRunFrame(s);
    int frameIdx = -1;
    for (int i = 0; i < 128; i++) {
      int ox = s->ppu->oam[i * 2] & 0xFF, oy = (s->ppu->oam[i * 2] >> 8) & 0xFF;
      if (oy >= 0xE0) continue;
      if (ox >= 100 && ox <= 150 && oy >= 70 && oy <= 120) continue;   // skip the player
      int tile = s->ppu->oam[i * 2 + 1] & 0xFF, attr = (s->ppu->oam[i * 2 + 1] >> 8) & 0xFF;
      int pal = 128 + ((attr >> 1) & 7) * 16, fx = (attr >> 6) & 1, fy = (attr >> 7) & 1;
      uint8_t px[16 * 16 * 4]; memset(px, 0, sizeof px);
      uint32_t hash = 2166136261u;
      int any = 0;
      for (int py = 0; py < 16; py++)
        for (int pxx = 0; pxx < 16; pxx++) {
          int sxp = fx ? 15 - pxx : pxx, syp = fy ? 15 - py : py;
          int t = (tile + (sxp / 8) + (syp / 8) * 0x10) & 0xFF;
          int ba = t * 32 + ((attr & 1) ? 0x2000 : 0);
          int row = syp & 7, kk = 7 - (sxp & 7);
          const uint8_t* vb = (const uint8_t*)s->ppu->vram;
          uint8_t b0 = vb[ba + row * 2], b1 = vb[ba + row * 2 + 1];
          uint8_t b2 = vb[ba + 16 + row * 2], b3 = vb[ba + 16 + row * 2 + 1];
          uint8_t v4 = (uint8_t)(((b0 >> kk) & 1) | (((b1 >> kk) & 1) << 1) | (((b2 >> kk) & 1) << 2) | (((b3 >> kk) & 1) << 3));
          hash = (hash ^ v4) * 16777619u;
          if (!v4) continue;
          any = 1;
          uint16_t cw = s->ppu->cgram[pal + v4];
          uint8_t* d = px + (py * 16 + pxx) * 4;
          d[0] = (uint8_t)(((cw & 31) << 3) | ((cw & 31) >> 2));
          d[1] = (uint8_t)((((cw >> 5) & 31) << 3) | (((cw >> 5) & 31) >> 2));
          d[2] = (uint8_t)((((cw >> 10) & 31) << 3) | (((cw >> 10) & 31) >> 2));
          d[3] = 255;
        }
      if (!any) continue;
      int k;
      for (k = 0; k < nbf; k++) if (bf[k].hash == hash) break;
      if (k == nbf && nbf < 16) { bf[nbf].hash = hash; bf[nbf].w = 16; bf[nbf].h = 16; memcpy(bf[nbf].px, px, sizeof px); bf[nbf].seen = 0; nbf++; }
      if (k < nbf) { bf[k].seen++; if (frameIdx < 0) frameIdx = k; }
    }
    if (nseq < 240) seq[nseq++] = frameIdx;
  }
  char path[600]; snprintf(path, sizeof path, "%s.spr", outPath);
  FILE* fp = fopen(path, "wb");
  if (fp) {
    fputc(nbf, fp);
    for (int k = 0; k < nbf; k++) {
      fputc(k, fp); fputc(0, fp); fputc(0, fp);
      fputc(bf[k].w, fp); fputc(bf[k].h, fp); fputc((uint8_t)-8, fp); fputc((uint8_t)-8, fp);
      fwrite(bf[k].px, (size_t)bf[k].w * bf[k].h * 4, 1, fp);
    }
    fclose(fp);
  }
  printf("owbirds: %d unique frames -> %s.spr; sightings:", nbf, outPath);
  for (int k = 0; k < nbf; k++) printf(" #%d x%d", k, bf[k].seen);
  printf("\n  first-bird frame sequence: ");
  for (int i = 0; i < 120 && i < nseq; i++) printf("%c", seq[i] < 0 ? '.' : (char)('0' + seq[i]));
  printf("\n");
  CtOracleDestroy(s); free(rom);
  return nbf ? 0 : 1;
}

// --checkfieldcam: enter scene 0x0C (Truce inn, 256x496 mask, so it scrolls vertically) from the overworld
// state, walk up and down, and compare the engine camera ($1D0A<<3 | $1D87&7 etc.) with
// clamp(playerPos - (128,112), maskRect) every frame. The mask is the scene header's scroll mask (bytes 10-13,
// metatiles), i.e. the engine's player clamps $1D1A-$1D1D.
int runCheckFieldCam(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  static const struct { uint16_t b; int n; } GO[] = { {0x40,32}, {0x20,32}, {0x00,30}, {0x100,4}, {0x00,200} };
  for (int p = 0; p < (int)(sizeof(GO)/sizeof(GO[0])); p++)
    for (int f = 0; f < GO[p].n; f++) { s->input1->currentState = GO[p].b; CtOracleRunFrame(s); }
  int loc = r[0x0100] | (r[0x0101] << 8);
  printf("checkfieldcam: in loc %03X; mask clamps $1D1A-1D=%02X %02X %02X %02X\n",
         loc, r[0x1D1A], r[0x1D1B], r[0x1D1C], r[0x1D1D]);
  if (loc != 0x00C) { printf("checkfieldcam: expected loc 00C\n"); CtOracleDestroy(s); free(rom); return 1; }
  int lead = ctFindLeadSlot(s);
  if (lead < 0) { printf("checkfieldcam: no lead\n"); CtOracleDestroy(s); free(rom); return 1; }
  // mask rect in px (from the engine's own clamps): X [1D1A,1D1B], Y [1D1C,1D1D] metatiles inclusive
  int mx0 = r[0x1D1A] * 16, mx1 = (r[0x1D1B] + 1) * 16, my0 = r[0x1D1C] * 16, my1 = (r[0x1D1D] + 1) * 16;
  long checked = 0, bad = 0;
  static const struct { uint16_t b; int n; } PH[] = {
    {0x20,180}, {0x00,20}, {0x10,200}, {0x00,20}, {0x20,100}, {0x40,60}, {0x80,60}, {0x00,30} };
  for (int p = 0; p < (int)(sizeof(PH)/sizeof(PH[0])); p++) {
    for (int f = 0; f < PH[p].n; f++) {
      s->input1->currentState = PH[p].b;
      CtOracleRunFrame(s);
      int px = (r[0x1800 + lead] | (r[0x1801 + lead] << 8)) >> 4;
      int py = (r[0x1880 + lead] | (r[0x1881 + lead] << 8)) >> 4;
      int camX = ((r[0x1D0A] | (r[0x1D0B] << 8)) << 3) + (r[0x1D87] & 7);
      int camY = ((r[0x1D0E] | (r[0x1D0F] << 8)) << 3) + (r[0x1D89] & 7);
      int wantX = px - 128, wantY = py - 112;
      if (wantX < mx0) wantX = mx0; if (wantX > mx1 - 256) wantX = mx1 - 256;
      if (wantY < my0) wantY = my0; if (wantY > my1 - 224) wantY = my1 - 224;
      if (mx1 - mx0 <= 256) wantX = mx0;
      if (my1 - my0 <= 224) wantY = my0;
      checked += 2;
      if (camX != wantX || camY != wantY) {
        if (bad < 14) printf("  f%d.%d player=(%d,%d) cam=(%d,%d) want=(%d,%d)\n", p, f, px, py, camX, camY, wantX, wantY);
        bad += (camX != wantX) + (camY != wantY);
      }
    }
  }
  printf("checkfieldcam: %ld values, %ld mismatches%s\n", checked, bad, bad ? "" : " -- EXACT");
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --owstreamwatch: load the overworld savestate, walk a d-pad script, and report which VRAM words change
// frame to frame: which addresses, how many words, on which camera crossings the tilemap streams.
int runOwStreamWatch(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  static uint16_t prev[0x8000];
  memcpy(prev, s->ppu->vram, sizeof(prev));
  static uint16_t prevCg[0x100];
  memcpy(prevCg, s->ppu->cgram, sizeof(prevCg));
  static const struct { uint16_t b; const char* n; } PH[5] = {
    {0x00,"idle"}, {0x20,"Down"}, {0x10,"Up"}, {0x80,"Right"}, {0x40,"Left"} };
  int shown = 0;
  for (int p = 0; p < 5 && shown < 200; p++) {
    printf("-- hold %s --\n", PH[p].n);
    for (int f = 0; f < (p == 0 ? 120 : 40) && shown < 200; f++) {
      s->input1->currentState = PH[p].b;
      CtOracleRunFrame(s);
      const uint16_t* v = s->ppu->vram;
      // report changed words as compact runs
      int i = 0;
      int bg1 = r[0x20] | (r[0x21] << 8), bg1v = r[0x26] | (r[0x27] << 8);
      while (i < 0x8000 && shown < 80) {
        if (v[i] != prev[i]) {
          int j = i;
          while (j < 0x8000 && v[j] != prev[j]) j++;
          printf("  f%-3d cam=(%d,%d) vram[%04X..%04X] %d words (first %04X->%04X)\n",
                 f, bg1, bg1v, i, j - 1, j - i, prev[i], v[i]);
          shown++;
          i = j;
        } else i++;
      }
      memcpy(prev, v, sizeof(prev));
      const uint16_t* cg = s->ppu->cgram;
      for (int ci = 0; ci < 0x100 && shown < 200; ci++) {
        if (cg[ci] != prevCg[ci]) {
          printf("  f%-3d CGRAM[%02X] %04X->%04X\n", f, ci, prevCg[ci], cg[ci]);
          shown++;
        }
      }
      memcpy(prevCg, cg, sizeof(prevCg));
    }
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --owprobe: load the overworld savestate and dump WRAM before/after holding each direction (idle/Right/Down/
// Left/Up, 90 frames each) to <prefix>_<phase>.wram, for locating the player/camera position variables.
int runOwProbe(const char* romPath, const char* statePath, const char* prefix) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  static const struct { uint16_t b; const char* n; } PH[5] = {
    {0x00,"idle"}, {0x80,"right"}, {0x20,"down"}, {0x40,"left"}, {0x10,"up"} };
  char path[600];
  snprintf(path, sizeof(path), "%s_start.wram", prefix);
  FILE* fp = fopen(path, "wb"); if (fp) { fwrite(s->ram, 0x20000, 1, fp); fclose(fp); }
  for (int p = 0; p < 5; p++) {
    for (int f = 0; f < 90; f++) { s->input1->currentState = PH[p].b; CtOracleRunFrame(s); }
    snprintf(path, sizeof(path), "%s_%s.wram", prefix, PH[p].n);
    fp = fopen(path, "wb"); if (fp) { fwrite(s->ram, 0x20000, 1, fp); fclose(fp); }
    const uint8_t* r = s->ram;
    printf("owprobe %-5s: scroll BG1=(%3d,%3d) BG2=(%3d,%3d) BG3=(%3d,%3d)\n", PH[p].n,
           r[0x20] | (r[0x21] << 8), r[0x26] | (r[0x27] << 8), r[0x22] | (r[0x23] << 8),
           r[0x28] | (r[0x29] << 8), r[0x24] | (r[0x25] << 8), r[0x2A] | (r[0x2B] << 8));
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}

