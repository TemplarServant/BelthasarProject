// The sequence stages' harness, moved out of main.c unchanged (docs/ROADMAP.md D8; the modes are listed in
// docs/DEBUG_SURFACE.md).
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include "rom_verify.h"
#include "ct_cpu_infra.h"
#include "dma.h"
#include "ct_shadow.h"
#include "harness_drive.h"
#include "harness_util.h"
#include "lz.h"
#include "romview.h"
#include "scene.h"
#include "assets.h"
#include "oam.h"
#include "move.h"
#include "audio.h"
#include "battle.h"   // --sweepaitarget: C1/B8BB's resolvers (CtBattleAiResolveList)
#include "statehandler.h"
#include "harness_seq.h"
#include "field_ram.h"
#include "menu_ram.h"
#include "seq_ram.h"
#include "harness_util.h"

// --seqppucmp <state> <frames>: the sequence picture through the vendored PPU (src/verify/seq_ppu.c) against the oracle's
// frame. When the oracle leaves vblank (the NMI's register writes done; only HDMA changes them after), its PPU
// and DMA setup are copied into a CtSeqPpu and the frame is drawn with the port's HDMA walk over the oracle's
// WRAM; the oracle then runs to its next vblank and the line buffers are compared (main and sub pixel).
// Note: snes.c toggles evenFrame as it clears inVblank and CtSeqPpuFrame toggles it again, so the copy's flag
// is flipped back first.
#include "seq_ppu.h"
static uint8_t seqPpuCmpRead(void* ctx, uint32_t adr) {
  Snes* s = (Snes*)ctx;
  uint8_t bank = (uint8_t)(adr >> 16);
  if (bank == 0x7E || bank == 0x7F) return s->ram[((bank & 1) << 16) | (adr & 0xFFFF)];
  return snes_read(s, adr);
}
int runSeqPpuCmp(const char* romPath, const char* statePath, int frames) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  CtSeqPpu* sp = CtSeqPpuCreate();
  if (!sp) { CtOracleDestroy(s); free(rom); return 3; }
  long totalBad = 0; int badFrames = 0, first = -1;
  for (int k = 0; k < frames; k++) {
    while (s->inVblank) cpu_runOpcode(s->cpu);
    Ppu* dst = CtSeqPpuCore(sp); Snes* keep = dst->snes;
    memcpy(dst, s->ppu, sizeof(Ppu)); dst->snes = keep;
    dst->evenFrame = !dst->evenFrame;
    CtSeqPpuHdma ch[8]; uint8_t en = 0;
    for (int i = 0; i < 8; i++) {
      DmaChannel* c = &s->dma->channel[i];
      ch[i].dmap = (uint8_t)((c->indirect ? 0x40 : 0) | (c->mode & 7));
      ch[i].bAdr = c->bAdr; ch[i].aAdr = c->aAdr; ch[i].aBank = c->aBank; ch[i].indBank = c->indBank;
      if (c->hdmaActive) en |= (uint8_t)(1 << i);
    }
    // SEQPPUCMP_LATE=1: draw with the WRAM as the frame ends, the other bound of what HDMA can have read.
    int late = getenv("SEQPPUCMP_LATE") != NULL;
    if (!late) CtSeqPpuFrame(sp, ch, en, seqPpuCmpRead, s, NULL);
    uint32_t fr = s->frames;
    int wlog = k == 0 && getenv("SEQPPUCMP_WRITES");
    if (wlog) { CtOracleInstallWriteHook(s); CtWriteLogStart(); }
    while (!s->inVblank && fr == s->frames) cpu_runOpcode(s->cpu);
    if (wlog) { CtWriteLogStop(); const CtWrite* lg = CtWriteLogData(); int ln = CtWriteLogCount(), m7w = 0;
      for (int i = 0; i < ln; i++) { uint16_t a16 = (uint16_t)lg[i].adr; if ((lg[i].adr >> 16) < 0x40 && a16 >= 0x2100 && a16 < 0x2140) {
        if (m7w++ < 24) printf("seqppucmp: frame 0 CPU write $%04X = %02X by %02X/%04X\n", a16, lg[i].val, lg[i].bank, lg[i].pc); } }
      printf("seqppucmp: frame 0 CPU writes into $2100-$213F during the visible frame: %d\n", m7w);
      int tw = 0; uint16_t lo = 0xFFFF, hi = 0; uint8_t pb = 0; uint16_t ppc = 0;
      for (int i = 0; i < ln; i++) {
        uint32_t ad = lg[i].adr; uint8_t bk = (uint8_t)(ad >> 16);
        if ((bk == 0x7E || (bk < 0x40 && (uint16_t)ad < 0x2000)) && (uint16_t)ad >= 0xF000) {
          tw++; if ((uint16_t)ad < lo) lo = (uint16_t)ad; if ((uint16_t)ad > hi) hi = (uint16_t)ad; pb = lg[i].bank; ppc = lg[i].pc; } }
      printf("seqppucmp: frame 0 CPU writes into $7E:F000-FFFF during the visible frame: %d ($%04X..$%04X, last by %02X/%04X)\n",
             tw, lo, hi, pb, ppc); }
    if (late) CtSeqPpuFrame(sp, ch, en, seqPpuCmpRead, s, NULL);
    int bad = 0;
    for (int y = 0; y < 224; y++) {
      const uint8_t* a = CtSeqPpuLine(sp, y);
      const uint8_t* b = &s->ppu->pixelBuffer[(y + (s->ppu->evenFrame ? 0 : 239)) * 2048];
      int lb = 0; for (int x = 0; x < 256; x++) if (memcmp(a + x * 8, b + x * 8, 8)) { bad++; lb++; }
      if (lb && k == 0 && getenv("SEQPPUCMP_LINES")) printf("seqppucmp: frame 0 line %d: %d px differ\n", y + 1, lb);
    }
    if (bad) { badFrames++; totalBad += bad; if (first < 0) first = k; }
    if (getenv("SEQPPUCMP_VERBOSE")) printf("seqppucmp: frame %d -> %d / 57344 pixels differ\n", k, bad);
  }
  printf("seqppucmp: %d frame(s) from %s -> %d differ (%ld pixels)%s\n", frames, statePath, badFrames, totalBad,
         first >= 0 ? "" : " -- the vendored PPU + the port's HDMA walk reproduce the cartridge's picture");
  if (first >= 0) printf("seqppucmp: first differing frame %d\n", first);
  CtSeqPpuFree(sp); CtOracleDestroy(s); free(rom);
  return 0;
}

// --seqpiccmp <state> <frames>: the native sequence picture (src/render/seq_pic.c) against the oracle's frame. At the
// instant --seqppucmp uses, the oracle's PPU state is turned back into register bytes, VRAM / CGRAM / OAM are
// copied, the frame is drawn natively over the oracle's WRAM, and the pictures are compared pixel for pixel.
#include "seq_pic.h"
#include "scene_art.h"
static void seqPicFromPpu(CtSeqPic* q, const Ppu* u) {
  CtSeqPicReset(q);
  memcpy(q->vram, u->vram, sizeof q->vram); memcpy(q->cgram, u->cgram, sizeof q->cgram);
  memcpy(q->oam, u->oam, sizeof q->oam); memcpy(q->highOam, u->highOam, sizeof q->highOam);
  uint8_t* r = q->r;
  r[0x00] = (uint8_t)((u->forcedBlank ? 0x80 : 0) | (u->brightness & 0x0F));
  r[0x01] = (uint8_t)((u->objSize << 5) | ((u->objTileAdr1 >> 13) & 7) | ((((u->objTileAdr2 - u->objTileAdr1) >> 9) - 8) & 0x18));
  r[0x02] = u->oamAdr; r[0x03] = (uint8_t)(u->objPriority ? 0x80 : 0);
  r[0x05] = (uint8_t)(u->mode | (u->bg3priority ? 8 : 0));
  for (int i = 0; i < 4; i++) {
    if (u->bgLayer[i].bigTiles) r[0x05] |= (uint8_t)(0x10 << i);
    if (u->bgLayer[i].mosaicEnabled) r[0x06] |= (uint8_t)(1 << i);
    r[0x07 + i] = (uint8_t)((u->bgLayer[i].tilemapAdr >> 8) | (u->bgLayer[i].tilemapWider ? 1 : 0) | (u->bgLayer[i].tilemapHigher ? 2 : 0));
    q->hofs[i] = u->bgLayer[i].hScroll; q->vofs[i] = u->bgLayer[i].vScroll;
  }
  r[0x06] |= (uint8_t)((u->mosaicSize - 1) << 4); q->mosaicStart = u->mosaicStartLine;
  r[0x0B] = (uint8_t)((u->bgLayer[0].tileAdr >> 12) | ((u->bgLayer[1].tileAdr >> 12) << 4));
  r[0x0C] = (uint8_t)((u->bgLayer[2].tileAdr >> 12) | ((u->bgLayer[3].tileAdr >> 12) << 4));
  q->scrollPrev = u->scrollPrev; q->scrollPrev2 = u->scrollPrev2;
  for (int i = 0; i < 8; i++) q->m7[i] = u->m7matrix[i];
  q->m7prev = u->m7prev;
  r[0x1A] = (uint8_t)((u->m7largeField ? 0x80 : 0) | (u->m7charFill ? 0x40 : 0) | (u->m7yFlip ? 2 : 0) | (u->m7xFlip ? 1 : 0));
  for (int i = 0; i < 6; i++) {
    const WindowLayer* w = &u->windowLayer[i];
    uint8_t n = (uint8_t)((w->window1inversed ? 1 : 0) | (w->window1enabled ? 2 : 0) | (w->window2inversed ? 4 : 0) | (w->window2enabled ? 8 : 0));
    r[0x23 + i / 2] |= (uint8_t)(n << ((i & 1) * 4));
    if (i < 4) r[0x2A] |= (uint8_t)((w->maskLogic & 3) << (i * 2)); else r[0x2B] |= (uint8_t)((w->maskLogic & 3) << ((i - 4) * 2));
  }
  r[0x26] = u->window1left; r[0x27] = u->window1right; r[0x28] = u->window2left; r[0x29] = u->window2right;
  for (int i = 0; i < 5; i++) {
    if (u->layer[i].mainScreenEnabled) r[0x2C] |= (uint8_t)(1 << i);
    if (u->layer[i].subScreenEnabled) r[0x2D] |= (uint8_t)(1 << i);
    if (u->layer[i].mainScreenWindowed) r[0x2E] |= (uint8_t)(1 << i);
    if (u->layer[i].subScreenWindowed) r[0x2F] |= (uint8_t)(1 << i);
  }
  r[0x30] = (uint8_t)((u->clipMode << 6) | (u->preventMathMode << 4) | (u->addSubscreen ? 2 : 0) | (u->directColor ? 1 : 0));
  r[0x31] = (uint8_t)((u->subtractColor ? 0x80 : 0) | (u->halfColor ? 0x40 : 0));
  for (int i = 0; i < 6; i++) if (u->mathEnabled[i]) r[0x31] |= (uint8_t)(1 << i);
  q->fix[0] = u->fixedColorR; q->fix[1] = u->fixedColorG; q->fix[2] = u->fixedColorB;
  r[0x33] = (uint8_t)((u->m7extBg ? 0x40 : 0) | (u->pseudoHires ? 8 : 0) | (u->overscan ? 4 : 0) | (u->objInterlace ? 2 : 0) | (u->interlace ? 1 : 0));
}
int runSeqPicCmp(const char* romPath, const char* statePath, int frames) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  static CtSeqPic q; static CtSeqPicWalked walked;
  static uint8_t rgb[256 * 224 * 3];
  long totalBad = 0; int badFrames = 0, first = -1;
  const int tables = getenv("SEQPICCMP_TABLES") != NULL;
  long tabWrites = 0; int tabFrames = 0, tabMoved = 0;
  for (int k = 0; k < frames; k++) {
    while (s->inVblank) cpu_runOpcode(s->cpu);
    seqPicFromPpu(&q, s->ppu);
    CtSeqPicHdma ch[8]; uint8_t en = 0;
    for (int i = 0; i < 8; i++) {
      DmaChannel* c = &s->dma->channel[i];
      ch[i].dmap = (uint8_t)((c->indirect ? 0x40 : 0) | (c->mode & 7));
      ch[i].bAdr = c->bAdr; ch[i].aAdr = c->aAdr; ch[i].aBank = c->aBank; ch[i].indBank = c->indBank;
      if (c->hdmaActive) en |= (uint8_t)(1 << i);
    }
    int late = getenv("SEQPICCMP_LATE") != NULL;                      // (the tables as the frame ends: see --seqppucmp)
    static CtFrameStageLines tl;
    if (!late || tables) CtSeqPicLinesFill(&tl, ch, en, seqPpuCmpRead, s);
    if (!late) { CtSeqPicStep(&q, &tl, &walked); CtSeqPicDraw(&q, &walked, rgb); }
    uint32_t fr = s->frames;
    while (!s->inVblank && fr == s->frames) cpu_runOpcode(s->cpu);
    if (tables) {                                                     // (what the tables give at the picture's end, against its start)
      static CtFrameStageLines te;
      CtSeqPicLinesFill(&te, ch, en, seqPpuCmpRead, s);
      int w = 0, other = 0;
      for (int y = 0; y <= 224; y++) {
        w += te.n[y];
        other |= te.n[y] != tl.n[y] || memcmp(te.reg[y], tl.reg[y], te.n[y]) || memcmp(te.val[y], tl.val[y], te.n[y]);
      }
      tabWrites += w; tabFrames += w != 0; tabMoved += other;
      if (other) printf("seqpictables: frame %d (INIDISP %02X as it begins): the tables read otherwise at its end\n", k, q.r[0x00]);
    }
    if (late) { CtSeqPicLinesFill(&tl, ch, en, seqPpuCmpRead, s); CtSeqPicStep(&q, &tl, &walked); CtSeqPicDraw(&q, &walked, rgb); }
    int bad = 0;
    for (int y = 0; y < 224; y++) {
      const uint8_t* b = &s->ppu->pixelBuffer[(y + (s->ppu->evenFrame ? 0 : 239)) * 2048];
      int lb = 0;
      for (int x = 0; x < 256; x++) {
        const uint8_t* o = b + x * 8 + 4; const uint8_t* m = rgb + (y * 256 + x) * 3;   // the main pixel, B G R (+1 format)
        if (o[s->ppu->pixelOutputFormat + 2] != m[0] || o[s->ppu->pixelOutputFormat + 1] != m[1] || o[s->ppu->pixelOutputFormat + 0] != m[2]) { bad++; lb++; }
      }
      if (lb && k == 0 && getenv("SEQPICCMP_LINES")) printf("seqpiccmp: frame 0 line %d: %d px differ\n", y + 1, lb);
    }
    if (bad) { badFrames++; totalBad += bad; if (first < 0) first = k; }
    if (getenv("SEQPICCMP_VERBOSE")) printf("seqpiccmp: frame %d -> %d / 57344 pixels differ\n", k, bad);
  }
  printf("seqpiccmp: %d frame(s) from %s -> %d differ (%ld pixels)%s\n", frames, statePath, badFrames, totalBad,
         first >= 0 ? "" : " -- the native compositor reproduces the cartridge's picture");
  if (first >= 0) printf("seqpiccmp: first differing frame %d\n", first);
  if (tables) printf("seqpictables: %d frames with HDMA of %d (%ld writes), %d whose tables read otherwise at the picture's end\n",
                     tabFrames, frames, tabWrites, tabMoved);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --racepiccmp <state> <btnscript> <handoff> <operand> <frames>: a native $C3 stage and its picture (e.g. the race,
// src/core/stages/seq_racepic.c) in lockstep with the oracle. The oracle runs the drive to the hand-off frame, where its WRAM opens
// the native stage, and on until the stage's setup makes its NMI ($0008 = 1 at a frame's end). From there each native
// NMI is laid against the oracle's next: as the oracle leaves vblank, VRAM / CGRAM / OAM, the display registers and the
// HDMA channels are compared, then both pictures pixel for pixel. The native stage reads the oracle's pad from its $02.
#include "seq_racepic.h"
#include "seq_entry3.h"
#include "seq_entry4.h"
#include "seq_entry7.h"
#include "seq_entry6.h"
#include "seq_entry5.h"
#include "seq_entry5pic.h"
#include "seq_ending.h"
// Entry 5's warp, pass by pass. Its main loop ($7E:3023 `JSR $7441`) never waits, so the cartridge's passes end where its
// CPU's speed puts them and the port's one-pass-a-frame is not the cartridge's pace: the maps are compared pass for pass
// instead. At each pass's first instruction the cartridge's WRAM is copied and the port's renderer run on the copy; at the
// pass's `INC $3B` (7E:74DA) the two maps $1400-$1ABF are compared.
static int g_rpc5On, g_rpc5Armed; static long g_rpc5Pass, g_rpc5Bad; static uint8_t g_rpc5W[0x20000];
// C3/02EB `CMP $2137` reads the open bus, the operand's last byte 21 -- unless an HDMA transfer lands between the operand's
// fetch and the read, which only the oracle's real-time CPU can make happen here (the stage's main loop never waits, so the
// oracle runs it unheld). Such a call is counted, and the frame's RNG ($0386, $4D) is the cartridge's on both sides after it.
static int g_rpc5Bus, g_rpc5BusN; static uint8_t g_rpc5Map[0x800], g_rpc5Cnt[2];
static void rpc5Op(Snes* s) {
  if (s->cpu->k == 0xC3 && s->cpu->pc == 0x02EE && (s->cpu->c ? 1 : 0) != ((s->cpu->a & 0xFF) >= 0x21)) { g_rpc5Bus = 1; g_rpc5BusN++; }
  if (s->cpu->k != 0x7E) return;
  if (s->cpu->pc == 0x783C) { memcpy(g_rpc5Map, s->ram + 0x1400, 0x800); g_rpc5Cnt[0] = s->ram[0x3B]; g_rpc5Cnt[1] = s->ram[0x3C]; }
  if (s->cpu->pc == 0x7441) { memcpy(g_rpc5W, s->ram, sizeof g_rpc5W); CtEntry5PicRender(g_rpc5W); g_rpc5Armed = 1; }
  else if (s->cpu->pc == 0x74DA && g_rpc5Armed) {
    g_rpc5Armed = 0; g_rpc5Pass++;
    int bad = 0, first = -1;
    for (int i = 0x1400; i < 0x1AC0; i++) if (s->ram[i] != g_rpc5W[i]) { bad++; if (first < 0) first = i; }
    if (bad) { if (++g_rpc5Bad <= 4) printf("racepiccmp: entry 5's warp, pass %ld: %d bytes of the map differ, the first at $%04X (cart %02X port %02X)\n",
                                            g_rpc5Pass, bad, first, s->ram[first], g_rpc5W[first]); }
  }
}
static int rpc5InMain(const Snes* s) {   // the main loop's own code: the NMI (C3, the tasks) has returned
  return s->cpu->k == 0x7E && ((s->cpu->pc >= 0x7441 && s->cpu->pc <= 0x74DC) || (s->cpu->pc >= 0x3023 && s->cpu->pc <= 0x302A));
}
// The stage by its operand: entries 3, 4, 7, 6, 5, the ending, or the race (the seq_*.c stages and their *pic.c).
static int rpcOpen(uint8_t* w, uint8_t op, const CtRaceIo* io) {
  return CtEntry3StageHas(op) ? CtEntry3StageOpen(w, op, io) : CtEntry4StageHas(op) ? CtEntry4StageOpen(w, op, io)
       : CtEntry7StageHas(op) ? CtEntry7StageOpen(w, op, io) : CtEntry6StageHas(op) ? CtEntry6StageOpen(w, op, io)
       : CtEntry5StageHas(op) ? CtEntry5StageOpen(w, op, io)
       : CtEndingStageHas(op) ? CtEndingStageOpen(w, op, io) : CtRaceStageOpen(w, op, io); }
static int rpcFrame(uint8_t* w, uint8_t op, uint16_t joy, const CtRaceIo* io) {
  return CtEntry3StageHas(op) ? CtEntry3StageFrame(w, joy, io) : CtEntry4StageHas(op) ? CtEntry4StageFrame(w, joy, io)
       : CtEntry7StageHas(op) ? CtEntry7StageFrame(w, joy, io) : CtEntry6StageHas(op) ? CtEntry6StageFrame(w, joy, io)
       : CtEntry5StageHas(op) ? CtEntry5StageFrame(w, joy, io)
       : CtEndingStageHas(op) ? CtEndingStageFrame(w, joy, io) : CtRaceStageFrame(w, joy, io); }
static void racepicPost(void* c) { ((uint8_t*)c)[0x1E00] = 0; }
// A script's `F5` reads the SPC's output ports: here the oracle's own (the cartridge's marker on its frame).
static Snes* g_rpcSnes;
static uint8_t racepicPort(void* c, int n) { (void)c; return g_rpcSnes ? g_rpcSnes->apu->outPorts[n & 3] : 0; }
// The field bit (`$213F` bit 7, STAT78) as the oracle's NMI k read it. The port's frame k runs after the oracle has left
// that vblank and ppu_handleFrameStart has toggled the field, so it is the other value.
static int racepicField(void* c) { (void)c; return g_rpcSnes && !g_rpcSnes->ppu->evenFrame ? 1 : 0; }
// RACEPICCMP_PCLOG=<hex 24-bit PC>: the oracle's A / X / Y / carry each time it is about to run that instruction.
static void rpcOp(Snes* s, int k) {
  static long pc = -2; if (pc == -2) { const char* e = getenv("RACEPICCMP_PCLOG"); pc = e ? strtol(e, NULL, 16) : -1; }
  if (pc >= 0 && (((long)s->cpu->k << 16) | s->cpu->pc) == pc)
    printf("racepiccmp: f%d pc %06lX A %04X X %04X Y %04X c %d D %04X ram51 %02X%02X%02X%02X F0 %02X%02X%02X%02X%c", k, pc, s->cpu->a, s->cpu->x, s->cpu->y, s->cpu->c ? 1 : 0, s->cpu->dp, s->ram[0x51], s->ram[0x52], s->ram[0x53], s->ram[0x54], s->ram[0xF0], s->ram[0xF1], s->ram[0xF2], s->ram[0xF3], 10);
  if (g_rpc5On) rpc5Op(s);
  cpu_runOpcode(s->cpu);
}
int runRacePicCmp(const char* romPath, const char* statePath, const char* btns, int handoff, int operand, int frames) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  static uint8_t w[0x20000], rgb[256 * 224 * 3], romImg[0x600000];
  static CtSeqStagePic sp; static CtSeqPic q;
  CtRaceIo io; memset(&io, 0, sizeof io);
  { FILE* rf = fopen(romPath, "rb"); if (rf) { io.romLen = (long)fread(romImg, 1, sizeof romImg, rf); fclose(rf); io.rom = romImg; } }
  io.ctx = w; io.post = racepicPost; io.pic = &sp; io.port = racepicPort; io.field = racepicField; g_rpcSnes = s;
  CtBtnScript bs = { btns }; uint16_t held = 0; int left = 0;
  #define RPC_PAD() do { while (left <= 0) { int n_; if (!ctBtnNext(&bs, &held, &n_)) { held = 0; n_ = 1 << 30; } left = n_; } \
                         s->input1->currentState = held; left--; } while (0)
  for (int f = 0; f < handoff; f++) { RPC_PAD(); CtOracleRunFrame(s); }
  // RACEPICCMP_SPAN=<pcA>,<pcB> (24-bit hex): step the oracle from the hand-off and print the frame and the master cycles
  // at the first visit of each, then end the run.
  if (getenv("RACEPICCMP_SPAN")) {
    char* e; long pa = strtol(getenv("RACEPICCMP_SPAN"), &e, 16), pb = (*e == ',') ? strtol(e + 1, NULL, 16) : -1;
    uint64_t ca = 0; uint32_t fa = 0; int seen = 0; RPC_PAD();
    for (long n = 0; n < 400000000L && seen < 2; n++) {
      long pc = ((long)s->cpu->k << 16) | s->cpu->pc;
      if (!seen && pc == pa) { ca = s->cycles; fa = s->frames; seen = 1; printf("racepiccmp: span %06lX at frame %u v=%d h=%d\n", pa, fa, s->vPos, s->hPos); }
      else if (seen == 1 && pc == pb) { seen = 2; printf("racepiccmp: span %06lX at frame %u v=%d h=%d -- %llu master cycles after %06lX\n",
                                              pb, s->frames, s->vPos, s->hPos, (unsigned long long)(s->cycles - ca), pa); }
      cpu_runOpcode(s->cpu);
    }
    return 0;
  }
  memcpy(w, s->ram, sizeof w);
  // RACEPICCMP_WRAM=<128 KB file>: the native stage opens on that WRAM instead (the port's own hand-off, Belthasar's
  // CT_STAGE_HANDOFF_WRAM).
  { const char* wf = getenv("RACEPICCMP_WRAM"); FILE* f = wf ? fopen(wf, "rb") : NULL;
    if (f) { size_t n = fread(w, 1, sizeof w, f); fclose(f); printf("racepiccmp: the stage opens on %s (%zu bytes)\n", wf, n); } }
  memset(&sp, 0, sizeof sp); CtSeqPicReset(&sp.p);
  // RACEPICCMP_SEEDVRAM=1: the native VRAM starts as the cartridge's at the hand-off (the field's leftovers the race
  // never writes).
  if (getenv("RACEPICCMP_SEEDVRAM")) memcpy(sp.p.vram, s->ppu->vram, sizeof sp.p.vram);
  // RACEPICCMP_SEEDPPU=<24-bit hex PC | 1>: the whole picture state starts as the cartridge's -- for a stage entered with A's
  // bit 7 (entry 5: C3:003B skips the PPU reset, the field's picture stands). With a PC, as it stands when the cartridge's
  // CPU first reaches it after the hand-off (entry 5: 7E7092, its setup -- the field's NMI still sends tiles after the
  // hand-off frame); with 1, at the hand-off.
  if (getenv("RACEPICCMP_SEEDPPU")) {
    long at = strtol(getenv("RACEPICCMP_SEEDPPU"), NULL, 16), n = 0;
    if (at > 1) { for (; n < 200000000L && ((((long)s->cpu->k << 16) | s->cpu->pc) != at); n++) cpu_runOpcode(s->cpu);
                  printf("racepiccmp: the picture seeded at %06lX, %ld instruction(s) after the hand-off\n", at, n); }
    seqPicFromPpu(&sp.p, s->ppu);
  }
  // RACEPICCMP_SEEDZERO=<lo>-<hi>[,...] (hex words): clear those ranges of the seeded VRAM.
  { const char* z = getenv("RACEPICCMP_SEEDZERO"); while (z && *z) { char* e; long lo = strtol(z, &e, 16), hi = lo;
      if (*e == '-') hi = strtol(e + 1, &e, 16); for (long i = lo; i <= hi && i < 0x8000; i++) sp.p.vram[i] = 0;
      z = (*e == ',') ? e + 1 : e; if (e == z && *z) break; } }
  if (rpcOpen(w, (uint8_t)operand, &io) < 0) { printf("racepiccmp: open failed\n"); return 1; }
  // The setup's NMI: once the overlay has the operand in $0384 and the common init has cleared $0008, the first INC $08.
  int waited = 0, armed = 0;
  for (;;) {
    if (s->ram[FR_SEQUENCE_ENTRY] == (uint8_t)operand && s->ram[0x08] == 0 && s->ram[0x09] == 0) armed = 1;
    else if (armed && s->ram[0x08] == 1 && s->ram[0x09] == 0) break;
    if (waited >= 300) break;
    RPC_PAD(); CtOracleRunFrame(s); waited++;
  }
  printf("racepiccmp: the stage's setup made its NMI %d frame(s) after the hand-off\n", waited);
  CtSeqStagePicStep(&sp, w);                                          // (the frame the setup's NMI drew: its HDMA's last writes)
  int firstState = -1, firstPic = -1, firstWram = -1, stateFrames = 0, lastState = -1, wramFrames = 0, lastWram = -1; long picBad = 0;
  int firstRulePic = -1, rulePicFrames = 0, e5MemFrames = 0; long rulePicBad = 0; uint8_t q5en = 0; static uint8_t q5w[0x20000];   // (entry 5's)
  // Entry 5: the port's frame takes the map the cartridge's hook $783C sends -- `$3B` and $1400-$1BFF as they stand when the
  // vblank begins (the warp's pace is the cartridge's CPU's; rpc5Op grades the passes themselves) -- and the cartridge's NMI
  // is followed to its end: its tasks run on past the vblank.
  const int e5 = CtEntry5StageHas((uint8_t)operand);
  uint8_t* e5Map = g_rpc5Map; uint8_t* e5Cnt = g_rpc5Cnt;   // (rpc5Op: taken as the cartridge's hook $783C begins)
  if (e5) { g_ctEntry5NoRender = 1; g_rpc5On = 1; memcpy(e5Map, s->ram + 0x1400, 0x800); e5Cnt[0] = s->ram[0x3B]; e5Cnt[1] = s->ram[0x3C]; }
  for (int k = 1; k <= frames; k++) {
    RPC_PAD();
    while (s->inVblank) rpcOp(s, k);                         // the oracle's NMI k and its hooks done
    // (entry 5: the state once the cartridge's NMI has returned -- its tasks run on past the vblank in the oracle's real time,
    //  the picture's last register writes with them; under the rule they are the vblank's)
    if (e5) { for (long g = 0; !rpc5InMain(s) && s->cpu->k != 0xC7 && !s->inVblank && g < 8000000; g++) rpcOp(s, k);   // (C7: back in a song's upload)
              seqPicFromPpu(&q, s->ppu); q5en = s->ram[SR_HDMAEN_SHADOW]; memcpy(q5w, s->ram, sizeof q5w);
              memcpy(w + 0x1400, e5Map, 0x800); w[0x3B] = e5Cnt[0]; w[0x3C] = e5Cnt[1]; }
    uint16_t joy = s->portAutoRead[0];                                  // $4218 / $4219 as the NMI read them (C3/0A99)
    int st = rpcFrame(w, (uint8_t)operand, joy, &io);
    if (e5 && g_rpc5Bus) {                                    // (rpc5Op: a draw that read another open bus)
      g_rpc5Bus = 0; w[FR_C3_SEED] = s->ram[FR_C3_SEED]; w[0x004D] = s->ram[0x004D];
      if (w[0x004C] == 0xFF) CtEntry5PicMosaic(&sp, (uint8_t)(w[0x004D] | 0x01));
      printf("racepiccmp: f%d an RNG call read an open bus other than 21 at C3/02EB: the RNG taken from the cartridge\n", k);
    }
    // RACEPICCMP_CELL=<hex addr>:<n>: those WRAM bytes on both sides after the frame, whenever either changes (with the
    // oracle's own frame count).
    { static char lastc[64]; const char* ce = getenv("RACEPICCMP_CELL");
      if (ce) { char* e2; long ca = strtol(ce, &e2, 16), cn = (*e2 == ':') ? strtol(e2 + 1, NULL, 16) : 1; char now[64]; int o = 0;
        if (cn > 8) cn = 8;
        for (long i = 0; i < cn; i++) o += sprintf(now + o, "%02X", s->ram[(ca + i) & 0x1FFFF]);
        o += sprintf(now + o, "/");
        for (long i = 0; i < cn; i++) o += sprintf(now + o, "%02X", w[(ca + i) & 0x1FFFF]);
        if (strcmp(now, lastc)) { strcpy(lastc, now); printf("racepiccmp: cell f%d (oracle frame %u) cart/port %s\n", k, s->frames, now); } } }
    if (st) { printf("racepiccmp: native stage ended (%d) at frame %d\n", st, k);
              if (getenv("RACEPICCMP_PEEK")) printf("racepiccmp: f%d the oracle's $0000 = %02X%02X (its NMI %d done)\n", k, s->ram[1], s->ram[0], k);
              break; }
    if (!e5) seqPicFromPpu(&q, s->ppu);
    int vb = 0, cb = 0, ob = 0, rb = 0, rl = 0; char regs[256] = "";
    for (int i = 0; i < 0x8000; i++) vb += q.vram[i] != sp.p.vram[i];
    for (int i = 0; i < 256; i++) cb += q.cgram[i] != sp.p.cgram[i];
    for (int i = 0; i < 256; i++) ob += q.oam[i] != sp.p.oam[i];
    for (int i = 0; i < 32; i++) ob += q.highOam[i] != sp.p.highOam[i];
    static const uint8_t live[] = { 0x00, 0x01, 0x02, 0x03, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x1A, 0x23, 0x24, 0x25, 0x26,
                                    0x27, 0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x33 };
    for (unsigned i = 0; i < sizeof live; i++)
      { uint8_t pv = live[i] == 0x02 ? sp.p.oamAdr : sp.p.r[live[i]];   // ($2102: the oracle's is its OAM address now, as the port's)
        if (q.r[live[i]] != pv) { rb++; if (rl < 200) rl += sprintf(regs + rl, " %02X:%02X/%02X", live[i], q.r[live[i]], pv); } }
    for (int i = 0; i < 4; i++) {
      if (q.hofs[i] != sp.p.hofs[i]) { rb++; if (rl < 200) rl += sprintf(regs + rl, " hofs%d", i); }
      if (q.vofs[i] != sp.p.vofs[i]) { rb++; if (rl < 200) rl += sprintf(regs + rl, " vofs%d", i); }
    }
    for (int i = 0; i < 8; i++) if (q.m7[i] != sp.p.m7[i]) { rb++; if (rl < 200) rl += sprintf(regs + rl, " m7[%d]", i); }
    for (int i = 0; i < 3; i++) if (q.fix[i] != sp.p.fix[i]) { rb++; if (rl < 200) rl += sprintf(regs + rl, " fix%d", i); }
    uint8_t en = 0; int hb = 0;
    for (int i = 0; i < 8; i++) {
      DmaChannel* c = &s->dma->channel[i];
      if (c->hdmaActive) en |= (uint8_t)(1 << i);
      uint8_t dm = (uint8_t)((c->indirect ? 0x40 : 0) | (c->mode & 7));
      if (((sp.hdmaen >> i) & 1) && (dm != sp.ch[i].dmap || c->bAdr != sp.ch[i].bAdr || c->aAdr != sp.ch[i].aAdr || c->aBank != sp.ch[i].aBank)) hb++;
    }
    if (en != sp.hdmaen) hb++;
    int wb = 0, rwb = 0;
    for (int i = 0; i < 0x20000; i++) if (s->ram[i] != w[i]) { wb++;
      if (!((i >= 0x0100 && i < 0x0700) || (i >= 0x1E00 && i < 0x2000))) rwb++; }   // the race's own (not the field's pages, the stack, the sound queue)
    if (rwb) { wramFrames++; lastWram = k; }
    if (rwb && firstWram < 0) { firstWram = k; printf("racepiccmp: frame %d: the race's WRAM differs in %d bytes%c", k, rwb, 10); }
    if (getenv("RACEPICCMP_PEEK")) {                                    // RACEPICCMP_PEEK=addr:len,... : both sides every frame
      const char* q = getenv("RACEPICCMP_PEEK");
      while (*q) { char* e; long ad = strtol(q, &e, 16); long ln = (*e == ':') ? strtol(e + 1, &e, 16) : 2;
        printf("racepiccmp: f%d $%05lX cart", k, ad); for (long i = 0; i < ln; i++) printf(" %02X", s->ram[(ad + i) & 0x1FFFF]);
        printf(" | port"); for (long i = 0; i < ln; i++) printf(" %02X", w[(ad + i) & 0x1FFFF]); printf("%c", 10);
        q = (*e == ',') ? e + 1 : e; if (e == q && *q && *q != ',') break; }
    }
    if (getenv("RACEPICCMP_WRAMAT") && k == atoi(getenv("RACEPICCMP_WRAMAT"))) {
      int st0 = -1, shown = 0;
      for (int i = getenv("RACEPICCMP_WRAMFROM") ? (int)strtol(getenv("RACEPICCMP_WRAMFROM"), NULL, 16) : 0; i <= 0x20000 && shown < 80; i++) { int d = i < 0x20000 && s->ram[i] != w[i];
        if (d && st0 < 0) st0 = i; if (!d && st0 >= 0) { printf("racepiccmp:   WRAM $%05X-$%05X cart %02X port %02X\n", st0, i - 1, s->ram[st0], w[st0]); st0 = -1; shown++; } }
    }
    int bad = vb || cb || ob || rb || hb;
    if (bad && firstState < 0) firstState = k;
    if (bad) { stateFrames++; lastState = k; }
    if (e5 && (vb || cb || ob)) e5MemFrames++;              // (entry 5: what its NMI sent -- the registers HDMA rewrites aside)
    if ((k == firstState && getenv("RACEPICCMP_VRAM")) || (getenv("RACEPICCMP_DETAIL") && k == atoi(getenv("RACEPICCMP_DETAIL")))) {   // (DETAIL=<frame>: that frame's)
      int st0 = -1;
      for (int i = 0; i <= 0x8000; i++) { int d = i < 0x8000 && q.vram[i] != sp.p.vram[i];
        if (d && st0 < 0) st0 = i; if (!d && st0 >= 0) { printf("racepiccmp:   VRAM $%04X-$%04X (cart %04X port %04X)\n", st0, i - 1, q.vram[st0], sp.p.vram[st0]); st0 = -1; } }
    }
    if ((k == firstState && getenv("RACEPICCMP_OAM")) || (getenv("RACEPICCMP_DETAIL") && k == atoi(getenv("RACEPICCMP_DETAIL")))) {                  // the OAM words that differ (low table), the high table's bytes
      for (int i = 0; i < 256; i++) if (q.oam[i] != sp.p.oam[i]) printf("racepiccmp:   OAM word %3d (sprite %3d) cart %04X port %04X\n", i, i >> 1, q.oam[i], sp.p.oam[i]);
      for (int i = 0; i < 32; i++) if (q.highOam[i] != sp.p.highOam[i]) printf("racepiccmp:   OAM high %2d cart %02X port %02X\n", i, q.highOam[i], sp.p.highOam[i]);
    }
    if (getenv("RACEPICCMP_VERBOSE") || k == firstState)
      printf("racepiccmp: frame %d: VRAM %d CGRAM %d OAM %d words differ; registers %d%s; HDMA %d; WRAM %d bytes\n", k, vb, cb, ob, rb, regs, hb, wb);
    // RACEPICCMP_REGS=<frame>: the cartridge's display registers on that frame ($2100-$2133 as last written, the fixed colour).
    if (getenv("RACEPICCMP_REGS") && k == atoi(getenv("RACEPICCMP_REGS"))) {
      printf("racepiccmp: f%d the cartridge's registers:", k);
      for (int i = 0; i <= 0x33; i++) printf(" %02X=%02X", i, q.r[i]);
      printf(" fix=%02X,%02X,%02X hofs=%04X,%04X,%04X,%04X vofs=%04X,%04X,%04X,%04X\n", q.fix[0], q.fix[1], q.fix[2], q.hofs[0], q.hofs[1], q.hofs[2], q.hofs[3],
             q.vofs[0], q.vofs[1], q.vofs[2], q.vofs[3]);
    }
    // RACEPICCMP_WIDE=<side>: also draw with that many widescreen columns a side (a mod's picture; RACEPICCMP_ART=1 the
    // scene adjustments' art, RACEPICCMP_STEAM=1 the Steam art from ct_wide.dat, scene_art.h); SHOT writes
    // build/racepic_wide.raw.
    static uint8_t wide[(256 + 2 * 256) * 224 * 3]; int wside = getenv("RACEPICCMP_WIDE") ? atoi(getenv("RACEPICCMP_WIDE")) : 0;
    if (wside > 0 && wside <= 256) { g_seqPicWideSide = wside; g_seqPicWideOut = wide;
                                     g_seqPicWideSkip = getenv("RACEPICCMP_SKIP") ? (int)strtol(getenv("RACEPICCMP_SKIP"), NULL, 16) : 0;
                                     g_seqPicWideSkipModes = getenv("RACEPICCMP_SKIPMODES") ? (int)strtol(getenv("RACEPICCMP_SKIPMODES"), NULL, 16) : 0;
                                     if (getenv("RACEPICCMP_E6")) { CtSceneArtEntry6Set(getenv("RACEPICCMP_STEAM") != NULL); g_seqPicArt = CtSceneArtEntry6; }
                                     else if (getenv("RACEPICCMP_ART") || getenv("RACEPICCMP_STEAM")) {
                                       CtSceneArtEntry3Set(getenv("RACEPICCMP_STEAM") != NULL, getenv("RACEPICCMP_ART") != NULL);
                                       g_seqPicArt = CtSceneArtEntry3; } }
    { static double benchT; static int benchN; clock_t t0 = clock();   // (RACEPICCMP_BENCH: the compositor's time a frame)
      CtSeqStagePicStep(&sp, w);
      if (e5) CtEntry5PicIrq(&sp);                                   // (its V-IRQ blanks the bottom lines)
      CtSeqStagePicDraw(&sp, rgb);
      if (getenv("RACEPICCMP_BENCH")) { benchT += (double)(clock() - t0) / CLOCKS_PER_SEC; benchN++;
        if (benchN % 100 == 0) printf("racepiccmp: bench %d frames, %.2f ms a frame\n", benchN, 1000.0 * benchT / benchN); } }
    g_seqPicWideSide = 0; g_seqPicWideOut = NULL; g_seqPicArt = NULL; g_seqPicWideSkip = 0; g_seqPicWideSkipModes = 0;
    uint32_t fr = s->frames;
    while (!s->inVblank && fr == s->frames) rpcOp(s, k);
    // (entry 5: the map the port sends is the one the cartridge's hook sent: rpc5Op copies it at $7E:783C)
    int pb = 0;
    for (int y = 0; y < 224; y++) {
      const uint8_t* b = &s->ppu->pixelBuffer[(y + (s->ppu->evenFrame ? 0 : 239)) * 2048];
      for (int x = 0; x < 256; x++) {
        const uint8_t* o = b + x * 8 + 4 + s->ppu->pixelOutputFormat; const uint8_t* m = rgb + (y * 256 + x) * 3;
        if (o[2] != m[0] || o[1] != m[1] || o[0] != m[2]) pb++;
      }
    }
    if (pb) { picBad += pb; if (firstPic < 0) { firstPic = k; printf("racepiccmp: frame %d: %d px differ\n", k, pb); } }
    // Entry 5: the cartridge's state after its NMI, drawn by the compositor as the rule has it (every register write of the
    // NMI at the vblank), against the port's picture -- what the port must match. The oracle's own picture takes the NMI's
    // writes on the line its real-time CPU reached (the main loop never waits, so the oracle runs the stage in real time).
    if (e5) {
      static CtSeqStagePic rp; static uint8_t rgb2[256 * 224 * 3];
      memset(&rp, 0, sizeof rp); rp.p = q; rp.p.mosaicStart = sp.p.mosaicStart;
      for (int i = 0; i < 8; i++) { DmaChannel* c = &s->dma->channel[i];
        rp.ch[i].dmap = (uint8_t)((c->indirect ? 0x40 : 0) | (c->mode & 7)); rp.ch[i].bAdr = c->bAdr; rp.ch[i].aAdr = c->aAdr;
        rp.ch[i].aBank = c->aBank; rp.ch[i].indBank = c->indBank; }
      rp.hdmaen = q5en;
      CtSeqStagePicStep(&rp, q5w); CtEntry5PicIrq(&rp); CtSeqStagePicDraw(&rp, rgb2);
      int rpx = 0; for (int i = 0; i < 256 * 224 * 3; i += 3) rpx += memcmp(rgb + i, rgb2 + i, 3) != 0;
      if (rpx) { rulePicBad += rpx; rulePicFrames++;
                 if (firstRulePic < 0) { firstRulePic = k; printf("racepiccmp: frame %d: %d px differ from the cartridge's state drawn by the rule\n", k, rpx); } }
    }
    // RACEPICCMP_ROWS=<frame>: that frame's differing pixels row by row (the count, the first and the last column).
    if (pb && getenv("RACEPICCMP_ROWS") && k == atoi(getenv("RACEPICCMP_ROWS")))
      for (int y = 0; y < 224; y++) {
        const uint8_t* rb2 = &s->ppu->pixelBuffer[(y + (s->ppu->evenFrame ? 0 : 239)) * 2048]; int n = 0, x0 = -1, x1 = -1;
        for (int x = 0; x < 256; x++) {
          const uint8_t* o = rb2 + x * 8 + 4 + s->ppu->pixelOutputFormat; const uint8_t* m = rgb + (y * 256 + x) * 3;
          if (o[2] != m[0] || o[1] != m[1] || o[0] != m[2]) { n++; if (x0 < 0) x0 = x; x1 = x; }
        }
        if (n) printf("racepiccmp:   f%d row %3d: %3d px, x %d-%d\n", k, y, n, x0, x1);
      }
    if (getenv("RACEPICCMP_SHOT") && k == atoi(getenv("RACEPICCMP_SHOT"))) {
      FILE* o = fopen("build/racepic_native.raw", "wb");
      if (o) { uint32_t hd[2] = { 256, 224 }; fwrite(hd, 4, 2, o); fwrite(rgb, 1, sizeof rgb, o); fclose(o); }
      { const char* op = getenv("RACEPICCMP_SHOT_ORACLE");            // (the cartridge's frame beside it, the same format)
        if (op && (o = fopen(op, "wb")) != NULL) {
          uint32_t hd[2] = { 256, 224 }; fwrite(hd, 4, 2, o);
          for (int y = 0; y < 224; y++) {
            const uint8_t* rb3 = &s->ppu->pixelBuffer[(y + (s->ppu->evenFrame ? 0 : 239)) * 2048];
            for (int x = 0; x < 256; x++) { const uint8_t* px = rb3 + x * 8 + 4 + s->ppu->pixelOutputFormat; uint8_t t3[3] = { px[2], px[1], px[0] }; fwrite(t3, 1, 3, o); }
          }
          fclose(o);
        } }
      if (wside > 0 && wside <= 256 && (o = fopen("build/racepic_wide.raw", "wb")) != NULL) {
        uint32_t hd[2] = { (uint32_t)(256 + 2 * wside), 224 }; fwrite(hd, 4, 2, o);
        for (int y = 0; y < 224; y++) { memcpy(wide + ((size_t)y * hd[0] + wside) * 3, rgb + (size_t)y * 256 * 3, 256 * 3);
                                        fwrite(wide + (size_t)y * hd[0] * 3, 1, (size_t)hd[0] * 3, o); }
        fclose(o);
      }
      o = fopen("build/racepic_native.pic", "wb");             // (the compositor's state after the frame: CtSeqPic as is)
      if (o) { fwrite(&sp.p, sizeof sp.p, 1, o); fclose(o); }
    }
    // RACEPICCMP_SHOTEVERY=<n> (with RACEPICCMP_WIDE): every n-th frame's wide picture to build/_racepic_shots/wide_<k>.raw.
    if (wside > 0 && wside <= 256 && getenv("RACEPICCMP_SHOTEVERY") && atoi(getenv("RACEPICCMP_SHOTEVERY")) > 0 &&
        k % atoi(getenv("RACEPICCMP_SHOTEVERY")) == 0) {
      char path[64]; snprintf(path, sizeof path, "build/_racepic_shots/wide_%05d.raw", k);
      FILE* o = fopen(path, "wb");
      if (o) {
        uint32_t hd[2] = { (uint32_t)(256 + 2 * wside), 224 }; fwrite(hd, 4, 2, o);
        for (int y = 0; y < 224; y++) { memcpy(wide + ((size_t)y * hd[0] + wside) * 3, rgb + (size_t)y * 256 * 3, 256 * 3);
                                        fwrite(wide + (size_t)y * hd[0] * 3, 1, (size_t)hd[0] * 3, o); }
        fclose(o);
      }
    }
  }
  #undef RPC_PAD
  if (g_rpc5On) printf("racepiccmp: entry 5's warp: %ld passes, %ld with a map that differs; %d RNG call(s) read another open bus\n",
                       g_rpc5Pass, g_rpc5Bad, g_rpc5BusN);
  if (g_rpc5On) printf("racepiccmp: entry 5's pictures against the cartridge's state drawn by the rule: %d frame(s) differ (%ld px), the first %d\n",
                       rulePicFrames, rulePicBad, firstRulePic);
  if (g_rpc5On) printf("racepiccmp: entry 5's VRAM / CGRAM / OAM differ on %d frame(s)\n", e5MemFrames);
  printf("racepiccmp: %d frames -- first state difference %d, first race-WRAM difference %d, first picture difference %d (%ld px)\n", frames, firstState, firstWram, firstPic, picBad);
  printf("racepiccmp: the state differs on %d frame(s), the last %d\n", stateFrames, lastState);   // (a pin of the first alone hides the rest)
  printf("racepiccmp: the race's WRAM differs on %d frame(s), the last %d\n", wramFrames, lastWram);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --gwarpcmp <state> <frames>: the gate warp, native (src/core/stages/seq_gwarp.c), in lockstep with the oracle. The oracle runs to the
// warp's entry (C0/3FE8.. `JML $FD:FFF1 / FFEB / FFE8 / FFE5`; PEEK_POKE=7F269C=81.. picks the routine on the Telepod's
// state); its WRAM, VRAM and CGRAM there open the native stage. At the start of each vblank WRAM, VRAM / CGRAM / OAM and
// the picture are compared; memory from the poll's frame on (before it the NMI-off setup is still in progress). At the
// `JML $C0:0000` the WRAM handed to the reboot is compared. GWARPCMP_WRAMAT=<k>: the differing WRAM ranges at frame k.
// GWARPCMP_SIDES=1: the widescreen's sides of the same warp (a mod), against what they must be: gwarpSides.
// GWARPCMP_NODUMP=<ct_assets.dat>: the native warp gets an empty image and the container's tables (a player's run).
#include "seq_gwarp.h"
#include "bank7f_ram.h"
// The warp's sides, each frame drawn once more with them. The rays past the edge are the sprites' own inside it; the
// opening disc leaves the sides black and the closing one leaves them lit, on every line, up to its last radius; the middle
// is the screen's own picture.
typedef struct { int rayDiff, rayPast, scaleDiff, midDiff, opening, openingLit, closing, closingDark; uint32_t hash; } GwarpSides;
static void gwarpSides(GwarpSides* q, const CtGwarp* g, const CtSeqStagePic* sp, const uint8_t* w, const uint8_t* rgb) {
  enum { SIDE = 71, W = 256 + 2 * SIDE, TILE_ROW = 16 * 32, RADIUS = 0x0500 + 0x23 };
  static uint8_t mid[256 * 224 * 3], wide[W * 224 * 3];
  const CtSeqPicTunnel* tunnel = CtGwarpTunnel(g);
  if (!q->hash) {
    q->hash = 2166136261u;
    for (int y = 0; y < CT_SEQ_TUNNEL_H; y++) for (int x = 0; x < CT_SEQ_TUNNEL_W; x++) {
      if (x >= 128 || y >= 128) { q->rayPast += tunnel->rays[y][x] != 0; continue; }
      const uint8_t* t = w + B7_IMAGE(B7_GW_SPRITE_TILES) + (y >> 3) * TILE_ROW + (x >> 3) * 32 + (y & 7) * 2;
      const int b = 7 - (x & 7), v = (t[0] >> b & 1) | (t[1] >> b & 1) << 1 | (t[16] >> b & 1) << 2 | (t[17] >> b & 1) << 3;
      q->rayDiff += tunnel->rays[y][x] != (v ? 0x80 | v : 0);
    }
  }
  for (int i = 0; i < 224; i++) {                                      // (the scale: the table's words for the 224 lines)
    const uint8_t* m = w + B7_IMAGE(B7_GW_M7AB_LINES) + 4 * (16 + i);
    q->scaleDiff += (int16_t)(m[0] | m[1] << 8) != tunnel->scale[i < 112 ? 111 - i : i - 112];
  }
  g_seqPicWideSide = SIDE; g_seqPicWideOut = wide; g_seqPicTunnel = tunnel;
  CtSeqStagePicDraw(sp, mid);
  g_seqPicWideSide = 0; g_seqPicWideOut = NULL; g_seqPicTunnel = NULL;
  q->midDiff += memcmp(mid, rgb, sizeof mid) != 0;
  const int disc = w[RADIUS] != 0, opening = disc && (sp->p.r[0x23] & 1), closing = disc && !opening;   // (W12SEL: inverted, then plain)
  q->opening += opening; q->closing += closing;
  for (int y = 0; y < 224; y++) {
    int lit = 0;
    for (int x = 0; x < W; x++) {
      if (x == SIDE) x += 256;
      const uint8_t* o = wide + (y * W + x) * 3;
      lit += (o[0] | o[1] | o[2]) != 0;
      for (int i = 0; i < 3; i++) q->hash = (q->hash ^ o[i]) * 16777619u;
    }
    q->openingLit += opening && lit; q->closingDark += closing && !lit;
  }
}
int runGwarpCmp(const char* romPath, const char* statePath, int frames) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  static uint8_t w[0x20000], rgb[256 * 224 * 3], romImg[0x600000];
  static CtSeqStagePic sp; static CtSeqPic q;
  long romLen = 0;
  { FILE* rf = fopen(romPath, "rb"); if (rf) { romLen = (long)fread(romImg, 1, sizeof romImg, rf); fclose(rf); } }
  static CtAssets as; const char* dat = getenv("GWARPCMP_NODUMP");
  if (dat) {
    if (!CtAssetsOpen(&as, dat)) { printf("gwarpcmp: cannot open the container\n"); return 2; }
    memset(romImg, 0, sizeof romImg); CtRomViewUse(&as);
    printf("gwarpcmp: the native warp reads %s alone\n", dat);
  }
  long g0 = 0;
  for (;; g0++) {
    uint32_t pc = ((uint32_t)s->cpu->k << 16) | s->cpu->pc;
    if (pc == 0xFDFFF1 || pc == 0xFDFFEB || pc == 0xFDFFE8 || pc == 0xFDFFE5) break;
    if (g0 > 400000000L) { printf("gwarpcmp: the warp's entry not reached\n"); return 1; }
    cpu_runOpcode(s->cpu);
  }
  uint8_t op = (uint8_t)s->cpu->a; uint32_t fr0 = s->frames;
  printf("gwarpcmp: oracle at %02X:%04X (op FF %02X) after %ld instructions, frame %u v=%u h=%u\n", s->cpu->k, s->cpu->pc, op, g0,
         s->frames, s->vPos, s->hPos);
  memcpy(w, s->ram, sizeof w);
  memset(&sp, 0, sizeof sp); CtSeqPicReset(&sp.p);
  memcpy(sp.p.vram, s->ppu->vram, sizeof sp.p.vram); memcpy(sp.p.cgram, s->ppu->cgram, sizeof sp.p.cgram);
  memcpy(sp.p.oam, s->ppu->oam, sizeof sp.p.oam); memcpy(sp.p.highOam, s->ppu->highOam, sizeof sp.p.highOam);   // (the field's, until the first NMI's DMA)
  seqPicFromPpu(&q, s->ppu);
  printf("gwarpcmp: the registers the warp never writes, on the cartridge at the hand-off: M7SEL $211A=%02X\n", q.r[0x1A]);
  static CtGwarp gw; GwarpSides sides = { 0 };
  if (CtGwarpOpen(&gw, w, op, &sp, romImg, romLen) < 0) { printf("gwarpcmp: open failed\n"); return 1; }
  int firstW = -1, firstS = -1, firstP = -1, badW = 0, badS = 0, badP = 0, graded = 0, gradedR = 0, badR = 0, firstR = -1, litFrames = 0, firstLit = -1, exitK = -1, wramAt = getenv("GWARPCMP_WRAMAT") ? atoi(getenv("GWARPCMP_WRAMAT")) : -1;
  for (int k = 1; k <= frames; k++) {
    int st = CtGwarpFrame(&gw, w, &sp);
    if (st == 0) CtSeqStagePicDraw(&sp, rgb);
    if (st) {                                                           // the JML: the oracle to C0:0000, the WRAM it hands over
      for (long n = 0; n < 50000000L && (((uint32_t)s->cpu->k << 16) | s->cpu->pc) != 0xC00000; n++) cpu_runOpcode(s->cpu);
      exitK = k;
      printf("gwarpcmp: the cartridge at C0:0000: frame +%u v=%u h=%u even=%d\n", s->frames - fr0, s->vPos, s->hPos, s->ppu->evenFrame);
      { int same = 0, black = 0, other = 0;                             // its picture buffer then, a line at a time, against the
        for (int y = 0; y < 224; y++) {                                 // last frame drawn
          const uint8_t* b = &s->ppu->pixelBuffer[(y + (s->ppu->evenFrame ? 0 : 239)) * 2048];
          int ls = 1, lb = 1;
          for (int x = 0; x < 256; x++) {
            const uint8_t* o = b + x * 8 + 4 + s->ppu->pixelOutputFormat; const uint8_t* m = rgb + (y * 256 + x) * 3;
            if (o[2] != m[0] || o[1] != m[1] || o[0] != m[2]) ls = 0;
            if (o[0] || o[1] || o[2]) lb = 0;
          }
          same += ls; black += lb && !ls; other += !ls && !lb;
        }
        printf("gwarpcmp: the cartridge's line buffer at the JML: %d lines the last frame's, %d black, %d other\n", same, black, other); }
    } else {
      while (s->inVblank) cpu_runOpcode(s->cpu);
      uint32_t fr = s->frames;
      while (!s->inVblank && fr == s->frames) cpu_runOpcode(s->cpu);
    }
    int gradeMem = k >= 112 || st;                                       // (GW_SETUP_FRAMES: the poll's frame)
    int wb = 0; for (int i = 0; i < 0x20000; i++) wb += s->ram[i] != w[i];
    seqPicFromPpu(&q, s->ppu);
    int vb = 0, cb = 0, ob = 0;
    for (int i = 0; i < 0x8000; i++) vb += q.vram[i] != sp.p.vram[i];
    for (int i = 0; i < 256; i++) { cb += q.cgram[i] != sp.p.cgram[i]; ob += q.oam[i] != sp.p.oam[i]; }
    for (int i = 0; i < 32; i++) ob += q.highOam[i] != sp.p.highOam[i];
    // the display registers as the frame's last HDMA line left them (INIDISP as the PPU keeps it: blank + brightness)
    static const uint8_t live[] = { 0x00, 0x01, 0x05, 0x06, 0x07, 0x0B, 0x0C, 0x1A, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A,
                                    0x2B, 0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x33 };
    int rb = 0; char regs[160] = ""; int rl = 0;
    for (unsigned i = 0; i < sizeof live; i++) {
      uint8_t pv = live[i] == 0x00 ? (uint8_t)(sp.p.r[0] & 0x8F) : sp.p.r[live[i]];
      if (q.r[live[i]] != pv) { rb++; if (rl < 120) rl += sprintf(regs + rl, " %02X:%02X/%02X", live[i], q.r[live[i]], pv); }
    }
    for (int i = 0; i < 8; i++) if (q.m7[i] != sp.p.m7[i]) { rb++; if (rl < 120) rl += sprintf(regs + rl, " m7[%d]:%04X/%04X", i, (uint16_t)q.m7[i], (uint16_t)sp.p.m7[i]); }
    for (int i = 0; i < 3; i++) if (q.fix[i] != sp.p.fix[i]) { rb++; if (rl < 120) rl += sprintf(regs + rl, " fix%d", i); }
    // (graded from the first NMI's frame, 114: before it the warp has written no mode-7 register and the screen is blank, and
    // M7A-D still hold the field's; not at the JML, where the cartridge has run on into the reboot's frame with the NMI off)
    int gradeRegs = k >= 114 && !st;
    if (gradeRegs) gradedR++;
    if (gradeRegs && rb) { badR++; if (firstR < 0 || getenv("GWARPCMP_REGS")) { if (firstR < 0) firstR = k; printf("gwarpcmp: frame %d: registers differ (cart/port):%s\n", k, regs); } }
    if (gradeMem) {
      graded++;
      if (wb) { badW++; if (firstW < 0) { firstW = k; printf("gwarpcmp: frame %d: WRAM differs in %d bytes\n", k, wb); } }
      if (vb || cb || ob) { badS++; if (firstS < 0) { firstS = k; printf("gwarpcmp: frame %d: VRAM %d CGRAM %d OAM %d words differ\n", k, vb, cb, ob); } }
    }
    if (k == wramAt || (wb && k == firstW && gradeMem)) {
      int st0 = -1, shown = 0;
      for (int i = 0; i <= 0x20000 && shown < 40; i++) { int d = i < 0x20000 && s->ram[i] != w[i];
        if (d && st0 < 0) st0 = i;
        if (!d && st0 >= 0) { printf("gwarpcmp:   WRAM $%05X-$%05X cart %02X port %02X\n", st0, i - 1, s->ram[st0], w[st0]); st0 = -1; shown++; } }
    }
    if (!st) {
      int pb = 0;
      for (int y = 0; y < 224; y++) {
        const uint8_t* b = &s->ppu->pixelBuffer[(y + (s->ppu->evenFrame ? 0 : 239)) * 2048];
        for (int x = 0; x < 256; x++) {
          const uint8_t* o = b + x * 8 + 4 + s->ppu->pixelOutputFormat; const uint8_t* m = rgb + (y * 256 + x) * 3;
          if (o[2] != m[0] || o[1] != m[1] || o[0] != m[2]) pb++;
        }
      }
      if (pb) { badP++; if (firstP < 0) { firstP = k; printf("gwarpcmp: frame %d: %d px differ\n", k, pb); } }
      int lit = 0; for (int i = 0; i < 256 * 224 * 3; i++) if (rgb[i]) { lit = 1; break; }
      litFrames += lit; if (lit && firstLit < 0) firstLit = k;
      if (lit && getenv("GWARPCMP_SIDES")) gwarpSides(&sides, &gw, &sp, w, rgb);
    }
    if (getenv("GWARPCMP_VERBOSE")) printf("gwarpcmp: f%d $051B=%04X wram %d vram %d cgram %d oam %d\n", k, w[FR_GWARP_NMI_COUNT] | (w[FR_GWARP_NMI_COUNT + 1] << 8), wb, vb, cb, ob);
    if (st) break;
  }
  printf("gwarpcmp: FF %02X: %s; WRAM / VRAM / CGRAM / OAM graded on %d frames (from the poll's, 112): %d / %d differ (first %d / %d); "
         "registers on %d (from the first NMI's): %d differ (first %d); picture %d frames differ (first %d)%s\n", op,
         exitK > 0 ? "native JML C0:0000" : "no exit", graded, badW, badS, firstW, firstS, gradedR, badR, firstR, badP, firstP,
         (exitK > 0 && !badW && !badS && !badR && !badP) ? " -- IDENTICAL" : "");
  if (exitK > 0) printf("gwarpcmp: FF %02X exits at frame %d; %d frames lit, the first %d\n", op, exitK, litFrames, firstLit);
  if (sides.hash)
    printf("gwarpcmp: FF %02X sides: rays inside the screen's quarter %d px unlike the sprites', %d px past it, %d line scales unlike the table's; %d opening frames, %d side lines lit; "
           "%d closing, %d dark; %d middles unlike the screen's; pictures %08X\n", op, sides.rayDiff, sides.rayPast, sides.scaleDiff, sides.opening, sides.openingLit, sides.closing, sides.closingDark, sides.midDiff, sides.hash);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --cputrace <state> <frames> <out.txt>: every instruction the oracle executes, one line per opcode:
// `KK:PPPP b0 b1 b2 b3 A=.... X=.... Y=.... S=.... D=.... B=.. P=nvmxdizc`, the bytes read at execution time (so
// self-modifying code such as the race's $357B is listed as it ran), plus `-- frame N` at each new frame. Only WRAM,
// its low mirror and ROM are read; anything else prints `??`. tools/cputrace_dis.py turns it into per-routine listings.
static uint8_t cpuTracePeek(Snes* s, const uint8_t* rom, int romLen, uint8_t bank, uint16_t adr, int* ok) {
  *ok = 1;
  if (bank == 0x7E || bank == 0x7F) return s->ram[((bank & 1) << 16) | adr];
  if ((bank & 0x7F) < 0x40 && adr < 0x2000) return s->ram[adr];
  if (adr >= 0x8000 || (bank & 0x7F) >= 0x40) return rom[((((uint32_t)bank & 0x3F) << 16) | adr) & (uint32_t)(romLen - 1)];
  *ok = 0;
  return 0;
}
int runCpuTrace(const char* romPath, const char* statePath, int frames, const char* outPath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  int romLen = 0; free(CtReadFile(romPath, &romLen));
  FILE* f = fopen(outPath, "w");
  if (!f) { fprintf(stderr, "cputrace: cannot write %s\n", outPath); CtOracleDestroy(s); free(rom); return 2; }
  uint32_t fr0 = s->frames, last = s->frames;
  long n = 0;
  // CPUTRACE_UNIQUE=1: print an instruction only the first time its (bank, pc, bytes, M, X, D) is seen.
  int uniq = getenv("CPUTRACE_UNIQUE") != NULL;
  enum { CT_TRSET = 1 << 20 };
  uint64_t* set = uniq ? (uint64_t*)calloc(CT_TRSET, sizeof(uint64_t)) : NULL;
  // CPUTRACE_FROM=<KPPPP hex> (24-bit, e.g. C08385): print nothing, and mark nothing seen, until that address first
  // executes (the field and a stage share C0/FD library code, which a unique trace would otherwise hide).
  const char* fromEnv = getenv("CPUTRACE_FROM");
  uint32_t fromPc = fromEnv ? (uint32_t)strtoul(fromEnv, NULL, 16) : 0;
  int started = fromEnv == NULL;
  // CPUTRACE_BTN=<hex> or <hex:frames,...>: the controller in LakeSnes serial order (A = 100), held for the whole trace
  // or a --btnscript-style script over its frames.
  const char* btnEnv = getenv("CPUTRACE_BTN");
  uint32_t btnFrame = 0xFFFFFFFFu;
  // CPUTRACE_BEAM=1: each line also carries the beam and the master clock at the instruction's start (` v=VVV h=HHHH c=N`).
  int beam = getenv("CPUTRACE_BEAM") != NULL;
  fprintf(f, "-- frame 0\n");
  while (s->frames - fr0 < (uint32_t)frames) {
    if (btnEnv && s->frames != btnFrame) {         // a new frame: the controller the script holds on it
      btnFrame = s->frames;
      uint16_t held = 0;
      if (!strchr(btnEnv, ':')) held = (uint16_t)strtoul(btnEnv, NULL, 16);
      else { CtBtnScript bs = { btnEnv }; uint16_t b; int nfr; uint32_t at = 0, want = s->frames - fr0;
             while (ctBtnNext(&bs, &b, &nfr)) { if (want < at + (uint32_t)nfr) { held = b; break; } at += (uint32_t)nfr; } }
      s->input1->currentState = held;
    }
    const Cpu* c = s->cpu;
    if (!started) {
      if ((((uint32_t)c->k << 16) | c->pc) != fromPc) {
        cpu_runOpcode(s->cpu); n++;
        if (s->frames != last) { last = s->frames; if (s->frames - fr0 < (uint32_t)frames) fprintf(f, "-- frame %u\n", s->frames - fr0); }
        continue;
      }
      started = 1;
    }
    char bytes[16]; int p = 0; uint32_t bw = 0;
    for (int i = 0; i < 4; i++) {
      int ok; uint8_t b = cpuTracePeek(s, rom, romLen, c->k, (uint16_t)(c->pc + i), &ok);
      p += ok ? sprintf(bytes + p, "%02X", b) : sprintf(bytes + p, "??");
      bw = (bw << 8) | b;
    }
    if (set) {
      uint64_t key = ((uint64_t)c->k << 56) ^ ((uint64_t)c->pc << 40) ^ ((uint64_t)bw << 8) ^ ((uint64_t)c->dp << 20)
                   ^ (c->mf ? 2 : 0) ^ (c->xf ? 1 : 0) ^ 0x8000000000000000ull;
      uint32_t h = (uint32_t)((key * 0x9E3779B97F4A7C15ull) >> 44) & (CT_TRSET - 1);
      int dup = 0;
      while (set[h]) { if (set[h] == key) { dup = 1; break; } h = (h + 1) & (CT_TRSET - 1); }
      if (!dup) set[h] = key;
      if (dup) {
        cpu_runOpcode(s->cpu); n++;
        if (s->frames != last) { last = s->frames; if (s->frames - fr0 < (uint32_t)frames) fprintf(f, "-- frame %u\n", s->frames - fr0); }
        continue;
      }
    }
    fprintf(f, "%02X:%04X %s A=%04X X=%04X Y=%04X S=%04X D=%04X B=%02X P=%c%c%c%c%c%c%c%c", c->k, c->pc, bytes,
            c->a, c->x, c->y, c->sp, c->dp, c->db, c->n ? 'N' : 'n', c->v ? 'V' : 'v', c->mf ? 'M' : 'm',
            c->xf ? 'X' : 'x', c->d ? 'D' : 'd', c->i ? 'I' : 'i', c->z ? 'Z' : 'z', c->c ? 'C' : 'c');
    if (beam) fprintf(f, " v=%u h=%u c=%llu", s->vPos, s->hPos, (unsigned long long)s->cycles);
    fputc('\n', f);
    cpu_runOpcode(s->cpu);
    n++;
    if (s->frames != last) { last = s->frames; if (s->frames - fr0 < (uint32_t)frames) fprintf(f, "-- frame %u\n", s->frames - fr0); }
  }
  fclose(f);
  free(set);
  printf("cputrace: %ld instructions over %d frame(s) from %s -> %s\n", n, frames, statePath, outPath);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --xlatcmp <state> <frames>: a translated program (src/xlat/, kept as a reference) in lockstep with the oracle, one
// instruction at a time, from two copies of the same savestate on the same vendored clock. At every instruction the
// CPUs must agree on every register and flag, the master-cycle count and the beam; at every frame on WRAM, VRAM,
// CGRAM, OAM and the picture. The first disagreement is printed with the translation's address.
#include "seq_xlat.h"
#include "hdma_table.h"   // --hdmabuild / --hdmafuzz: FD/C2C1 native
#include "seq_race.h"   // --racestep: the race task $7E:485D, native
// --racestep's sound: what the task sends the ports, printed as the writes the ROM makes ($2141 = pitch, then $2140 = $89).
static void racestepApu(void* c, uint8_t p) { (void)c; printf("  w 002141 = %02X\n  w 002140 = 89\n", p); }
static void racestepSfx(void* c, uint8_t a, uint8_t b, uint8_t d) { (void)c; printf("  sfx %02X %02X %02X\n", a, b, d); }
static void racestagePost(void* c) { ((uint8_t*)c)[0x1E00] = 0; }   // --racestage: C7/0004 consumes the command byte
#include "seq_ending.h"   // --seqstage: the ending's stage, native
#include "seq_entry3.h"   // --seqstage: entry 3 from the story (FF 23), native
#include "seq_entry4.h"   // --seqstage: entry 4 (FF 24, the Tyranno Lair), native
#include "seq_entry6.h"   // --seqstage: entry 6 (FF 26, the Epoch into Lavos), native
#include "seq_entry7.h"   // --seqstage: entry 7 (FF 07, the Day of Lavos after the lost final battle), native
#include "seq_entry5.h"   // --seqstage: entry 5 (A = 85 from C0/260E, the vortex after Magus), native
// --seqstage's sound: the stage's posts go to the port's SPC (seeded from the state), the script's `F5` reads its port.
static uint8_t* g_seqstageWram;
static void seqstagePost(void* c) { CtAudioService((CtAudio*)c, g_seqstageWram); }
static uint8_t seqstagePort(void* c, int n) { uint8_t in[4], out[4]; CtAudioPorts((CtAudio*)c, in, out); return out[n & 3]; }
// The PPU's field bit as the stage's NMI reads it: the state's own at the hand-off, flipped at every frame's start since.
static int g_seqstageField;
static int seqstageField(void* c) { (void)c; return g_seqstageField; }
static int seqstagePostFrames(void* c) { int fr = 0, el = 0; CtAudioLastPostRaster((CtAudio*)c, &fr, &el, NULL); return fr; }
// ...and a script's post, as C7/0004 leaves it visible: $1E00-$1E03 out to the ports, $1E00 consumed (ctx = the WRAM).
static void racestepPost(void* c) {
  uint8_t* w = (uint8_t*)c;
  printf("  w 002140 = %02X\n  w 002141 = %02X\n  w 002142 = %02X\n  w 002143 = %02X\n", w[0x1E00], w[0x1E01], w[0x1E02], w[0x1E03]);
  w[0x1E00] = 0;
}
static uint32_t xlatCrc(const uint8_t* p, size_t n) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 16777619u; }
  return h;
}
typedef struct {
  Snes* o; uint32_t f0; int frames; long steps; uint32_t lastFrame; int bad; uint32_t hist[16]; int hn; int seeded, seedReported;
} XlatCmp;
static int xlatCmpHook(CtXlat* x) {
  XlatCmp* k = (XlatCmp*)x->user;
  const Cpu* a = x->cpu, *b = k->o->cpu;
  Snes* p = x->snes, *o = k->o;
  uint32_t pc = ((uint32_t)a->k << 16) | a->pc;
  k->hist[k->hn++ & 15] = pc;
  int regs = a->a != b->a || a->x != b->x || a->y != b->y || a->sp != b->sp || a->pc != b->pc || a->dp != b->dp ||
             a->k != b->k || a->db != b->db || a->c != b->c || a->z != b->z || a->v != b->v || a->n != b->n ||
             a->i != b->i || a->d != b->d || a->xf != b->xf || a->mf != b->mf || a->e != b->e ||
             a->intWanted != b->intWanted || a->nmiWanted != b->nmiWanted;
  int clock = p->cycles != o->cycles || p->hPos != o->hPos || p->vPos != o->vPos || p->frames != o->frames;
  if (regs || clock) {
    printf("xlatcmp: DIVERGED after %ld instructions (frame %u) at %06X:\n", k->steps, p->frames - k->f0, pc);
    printf("  port   PC=%02X:%04X A=%04X X=%04X Y=%04X S=%04X D=%04X B=%02X nvmxdizc=%d%d%d%d%d%d%d%d int=%d nmi=%d cyc=%lld h=%u v=%u\n",
           a->k, a->pc, a->a, a->x, a->y, a->sp, a->dp, a->db, a->n, a->v, a->mf, a->xf, a->d, a->i, a->z, a->c,
           a->intWanted, a->nmiWanted, (long long)p->cycles, p->hPos, p->vPos);
    printf("  oracle PC=%02X:%04X A=%04X X=%04X Y=%04X S=%04X D=%04X B=%02X nvmxdizc=%d%d%d%d%d%d%d%d int=%d nmi=%d cyc=%lld h=%u v=%u\n",
           b->k, b->pc, b->a, b->x, b->y, b->sp, b->dp, b->db, b->n, b->v, b->mf, b->xf, b->d, b->i, b->z, b->c,
           b->intWanted, b->nmiWanted, (long long)o->cycles, o->hPos, o->vPos);
    printf("  port's last instructions:");
    for (int i = 0; i < 16; i++) printf(" %06X", k->hist[(k->hn + i) & 15]);
    printf("\n");
    k->bad = 1;
    return 3;
  }
  if (p->frames != k->lastFrame) {
    k->lastFrame = p->frames;
    int dr = memcmp(p->ram, o->ram, sizeof p->ram) != 0;
    int dv = memcmp(p->ppu->vram, o->ppu->vram, sizeof p->ppu->vram) != 0;
    int dc = memcmp(p->ppu->cgram, o->ppu->cgram, sizeof p->ppu->cgram) != 0;
    int dm = memcmp(p->ppu->oam, o->ppu->oam, sizeof p->ppu->oam) != 0 || memcmp(p->ppu->highOam, o->ppu->highOam, sizeof p->ppu->highOam) != 0;
    int dp = memcmp(p->ppu->pixelBuffer, o->ppu->pixelBuffer, sizeof p->ppu->pixelBuffer) != 0;
    // A seeded run (XLATCMP_SEED) starts from a power-on PPU, so VRAM/CGRAM/OAM the stage never writes differ: only the
    // WRAM and the picture are graded, the rest is reported.
    int fatal = k->seeded ? (dr || dp) : (dr || dv || dc || dm || dp);
    // XLATCMP_WRAM hands the stage a different image on purpose: WRAM is not graded there, only the instruction
    // lockstep and the picture.
    if (getenv("XLATCMP_WRAM")) { fatal = dp; if (dr && !dp) dr = 0; }
    if (dr || dv || dc || dm || dp) {
      if (fatal || !k->seedReported) printf("xlatcmp: frame %u memory differs: wram=%d vram=%d cgram=%d oam=%d picture=%d%s\n", p->frames - k->f0, dr, dv, dc, dm, dp, fatal ? "" : " (seeded: not graded)");
      if (!fatal) k->seedReported = 1;
      if (dr) for (int i = 0, n = 0; i < 0x20000 && n < 8; i++) if (p->ram[i] != o->ram[i]) { printf("  wram %s:%04X port %02X oracle %02X\n", i >= 0x10000 ? "7F" : "7E", i & 0xFFFF, p->ram[i], o->ram[i]); n++; }
      if (dp) for (int y = 0, n = 0; y < 478 && n < 4; y++) if (memcmp(&p->ppu->pixelBuffer[y * 2048], &o->ppu->pixelBuffer[y * 2048], 2048)) { printf("  picture buffer row %d differs\n", y); n++; }
    }
    if (fatal) {
      k->bad = 1;
      return 3;
    }
    { static FILE* hf = NULL; const char* hp = getenv("XLATCMP_HASHOUT");   // one line a frame: WRAM and picture
      if (hp && !hf) hf = fopen(hp, "w");
      if (hf) { fprintf(hf, "f%u wram=%08X pic=%08X\n", p->frames - k->f0, xlatCrc(p->ram, sizeof p->ram),
                        xlatCrc(p->ppu->pixelBuffer, sizeof p->ppu->pixelBuffer)); fflush(hf); } }
    if ((int)(p->frames - k->f0) >= k->frames) return 1;
  }
  cpu_runOpcode(o->cpu);
  k->steps++;
  return 0;
}
// --wipedump <state> <k> <in.bin> <out.bin>: the cartridge's inputs and output of one window-wipe call. Runs the oracle to
// the k-th execution of C3:000E (C0/22FA's JSL, once per field frame while a wipe runs), writes the 128 KB WRAM (in.bin)
// and prints the registers and the beam, then runs to C0:22FE (the RTL's landing) and writes out.bin.
// tools/wipe_step_cmp.py feeds in.bin and the beam to `Belthasar --wipecall` and diffs against out.bin
// (disasm/notes/field_window_wipe.md sec. 5).
int runWipeDump(const char* romPath, const char* statePath, int k, const char* inPath, const char* outPath, const char* maskPath,
                       uint32_t entryPc, uint32_t exitPc, uint32_t maskPc) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  long g = 0; int seen = 0; uint32_t fr0 = s->frames;
  while (g++ < 200000000) {
    if ((((uint32_t)s->cpu->k << 16) | s->cpu->pc) == entryPc) { if (++seen == k) break; }
    cpu_runOpcode(s->cpu);
  }
  if (seen != k) { printf("wipedump: %06X ran %d time(s), not %d\n", entryPc, seen, k); CtOracleDestroy(s); free(rom); return 1; }
  { FILE* f = fopen(inPath, "wb"); if (f) { fwrite(s->ram, 1, sizeof s->ram, f); fclose(f); } }
  const Cpu* c = s->cpu;
  printf("wipedump: call %d at %06X after %ld instructions, frame %u -- A=%04X X=%04X Y=%04X S=%04X D=%04X B=%02X M=%d X=%d I=%d C=%d "
         "v=%u h=%u latched=%d hSecond=%d vSecond=%d bus2=%02X $0350=%02X $0351=%02X $013C=%02X $0386=%02X\n",
         k, entryPc, g, (unsigned)(s->frames - fr0), c->a, c->x, c->y, c->sp, c->dp, c->db, c->mf, c->xf, c->i, c->c, s->vPos, s->hPos,
         s->ppu->countersLatched, s->ppu->hCountSecond, s->ppu->vCountSecond, s->ppu->ppu2openBus,
         s->ram[0x0350], s->ram[0x0351], s->ram[0x013C], s->ram[FR_C3_SEED]);
  long g2 = 0;
  while ((((uint32_t)s->cpu->k << 16) | s->cpu->pc) != exitPc && g2++ < 20000000) cpu_runOpcode(s->cpu);
  { FILE* f = fopen(outPath, "wb"); if (f) { fwrite(s->ram, 1, sizeof s->ram, f); fclose(f); } }
  printf("wipedump: back at %06X after %ld instructions -- $0351=%02X $0386=%02X v=%u h=%u -> %s, %s\n", exitPc,
         g2, s->ram[0x0351], s->ram[FR_C3_SEED], s->vPos, s->hPos, inPath, outPath);
  // The window registers the frame draws with, as the last NMI pushed them (a channel the call enables through the
  // HDMAEN shadow starts at the next NMI).
  printf("wipedump: regs now -- W1=%d..%d W2=%d..%d hdma ch2=%d ch7=%d\n", s->ppu->window1left, s->ppu->window1right,
         s->ppu->window2left, s->ppu->window2right, s->dma->channel[2].hdmaActive, s->dma->channel[7].hdmaActive);
  // Then window 2 on each remaining visible line of the frame (sampled at each vPos change, as --hdma does), drawn from
  // the table this call wrote. On the way, at C0:00CB (the return of C0/00C7's `JSL FD/C2C1`, which flips $0153 bit 0)
  // the WRAM once more (<mask.bin>): the state the port's frame renders from.
  { int lastV = -1, dumped = 0, firstV = s->vPos;
    for (int guard = 0; guard < 4000000; guard++) {
      int v = s->vPos;
      if (v >= 225) break;
      if (!dumped && maskPath && (((uint32_t)s->cpu->k << 16) | s->cpu->pc) == maskPc) { dumped = 1;
        FILE* f = fopen(maskPath, "wb"); if (f) { fwrite(s->ram, 1, sizeof s->ram, f); fclose(f); }
        printf("wipedump: %06X at line %d -- $0153=%02X -> %s\n", maskPc, v, s->ram[FR_HDMA_BUILD_FLAGS], maskPath); }
      cpu_runOpcode(s->cpu);
      if (v == lastV) continue;
      lastV = v;
      if (v >= 1 && v != firstV) printf("wipedump: line %d W1=%d..%d W2=%d..%d\n", v, s->ppu->window1left, s->ppu->window1right, s->ppu->window2left, s->ppu->window2right);   // not the line the RTL lands on: sampled mid-line, before its HDMA transfer
    }
    if (maskPath && !dumped) printf("wipedump: %06X not reached before line 225 -- no %s\n", maskPc, maskPath); }
  CtOracleDestroy(s); free(rom);
  return 0;
}
// --wipeaudit <state|boot> <frames>: the native window wipe against every call the cartridge makes. At each entry into
// C3/01E4 (from C3/000E, i.e. the field's C0/22FA and the world's C6/E27E, or a $C3 stage's JSL) and into the world's
// window object C6/E241 / C6/E27E, the WRAM is copied and the native routine run on the copy (wipe.h: CtWipeRoutine with
// the cartridge's X and data bank; CtOwWindowObject with the target alone). When the cartridge's RTL lands, the two
// WRAMs must agree on every byte but the 32 dead stack bytes below the caller's S. A call interrupted on the cartridge
// (an instruction outside banks C3 / C6 before the RTL) is counted apart. One line per call site, then the verdict.
#include "wipe.h"
int runWipeAudit(const char* romPath, const char* statePath, int frames) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  int romLen = 0; uint8_t* img = CtReadFile(romPath, &romLen);
  if (!img) { CtOracleDestroy(s); free(rom); return 2; }
  static uint8_t work[0x20000];
  enum { NSITE = 24 };
  struct { uint32_t target, ret; int n, same, fills, ends, mode1, mode2, other; uint16_t x; uint8_t db; int xVaries, dbVaries; } site[NSITE];
  int nSite = 0, total = 0, same = 0, interrupted = 0, firstShown = 0;
  int active = 0; uint32_t target = 0, ret = 0; uint16_t sp0 = 0, x0 = 0; uint8_t db0 = 0; int intr = 0;
  uint32_t f0 = s->frames;
  while ((int)(s->frames - f0) < frames) {
    const Cpu* c = s->cpu;
    uint32_t pc = ((uint32_t)c->k << 16) | c->pc;
    if (!active) {
      if (pc == 0xC301E4 || pc == 0xC6E241 || pc == 0xC6E27E) {
        active = 1; target = pc; sp0 = c->sp; x0 = c->x; db0 = c->db; intr = 0;
        const uint8_t* m = s->ram;                                     // the JSL's return: [S+1] PCL, [S+2] PCH, [S+3] K
        ret = ((uint32_t)m[(uint16_t)(sp0 + 3)] << 16) |
              (uint16_t)(((m[(uint16_t)(sp0 + 2)] << 8) | m[(uint16_t)(sp0 + 1)]) + 1);
        memcpy(work, s->ram, sizeof work);
      }
    } else if (pc == ret && c->sp == (uint16_t)(sp0 + 3)) {
      active = 0;
      int k = 0;
      for (; k < nSite; k++) if (site[k].target == target && site[k].ret == ret) break;
      if (k == nSite && nSite < NSITE) { memset(&site[k], 0, sizeof site[k]); site[k].target = target; site[k].ret = ret;
                                         site[k].x = x0; site[k].db = db0; nSite++; }
      if (intr) { interrupted++; cpu_runOpcode(s->cpu); continue; }
      // The mode and the step as the routine finds them (the window object's install sets them itself).
      uint8_t mode = target == 0xC6E241 ? 0xFF : work[0x0350], step = work[0x0351];
      int r = target == 0xC301E4 ? CtWipeRoutine(img, romLen, work, x0, db0) : CtOwWindowObject(img, romLen, work, target);
      int diff = 0, firstAdr = -1;
      for (int j = 0; j < 0x20000; j++) {
        if (j <= sp0 && j >= sp0 - 31) continue;                       // the dead stack below the caller's S
        if (work[j] != s->ram[j]) { diff++; if (firstAdr < 0) firstAdr = j; }
      }
      total++;
      if (k < nSite) {
        site[k].n++;
        if (site[k].x != x0) site[k].xVaries = 1;
        if (site[k].db != db0) site[k].dbVaries = 1;
        if (target != 0xC6E241) {
          if (mode == 0) {} else if (step == 0) site[k].fills++; else if (step == 0x1F) site[k].ends++;
          if (mode == 1) site[k].mode1++; else if (mode == 2) site[k].mode2++; else if (mode) site[k].other++;
        }
        if (!r && !diff) site[k].same++;
      }
      if (!r && !diff) same++;
      else if (firstShown++ < 4) {
        printf("wipeaudit: DIFFERENT -- %06X from %06X at frame %u, X=%04X DB=%02X $0350=%02X $0351=%02X: r=%d, %d byte(s), first $%s:%04X cartridge %02X native %02X\n",
               target, ret, (unsigned)(s->frames - f0), x0, db0, mode, step, r, diff,
               firstAdr >= 0x10000 ? "7F" : "7E", firstAdr & 0xFFFF, firstAdr >= 0 ? s->ram[firstAdr] : 0, firstAdr >= 0 ? work[firstAdr] : 0);
      }
    } else if (c->k != 0xC3 && !(target != 0xC301E4 && c->k == 0xC6)) intr = 1;
    cpu_runOpcode(s->cpu);
  }
  for (int k = 0; k < nSite; k++)
    printf("wipeaudit: %06X from %06X: %d call(s) (mode 1 %d, mode 2 %d, other %d; fills %d, ends %d) X=%04X%s DB=%02X%s -> %d / %d identical\n",
           site[k].target, site[k].ret, site[k].n, site[k].mode1, site[k].mode2, site[k].other, site[k].fills, site[k].ends,
           site[k].x, site[k].xVaries ? " (varies)" : "", site[k].db, site[k].dbVaries ? " (varies)" : "", site[k].same, site[k].n);
  printf("wipeaudit: %d / %d calls identical to the cartridge on all 128 KB but the dead stack, %d interrupted (not graded), over %d frames from %s\n",
         same, total, interrupted, frames, statePath);
  free(img); CtOracleDestroy(s); free(rom);
  return same == total ? 0 : 1;
}
int runXlatCmp(const char* romPath, const char* statePath, int frames) {
  uint8_t* romO = NULL, *romP = NULL;
  Snes* o = ctLoadStateOracle(romPath, statePath, &romO);
  Snes* p = o ? ctLoadStateOracle(romPath, statePath, &romP) : NULL;
  if (!o || !p) return 2;
  // XLATCMP_AT=<K:PPPP hex>: run the oracle to the first execution of that address (the stage's handoff, C30000) and
  // compare from there. XLATCMP_SEED=<list>: build the port's hardware as a host would, a fresh machine given the WRAM,
  // the CPU registers and the clock (beam, cycles, frame parity, the $42xx latches) plus whichever of `ppu`, `dma`,
  // `apu` the list names; the rest stays at power-on, so a green run shows the stage never reads it.
  { const char* at = getenv("XLATCMP_AT");
    if (at) {
      uint32_t want = (uint32_t)strtoul(at, NULL, 16); long g = 0;
      while ((((uint32_t)o->cpu->k << 16) | o->cpu->pc) != want && g++ < 50000000) cpu_runOpcode(o->cpu);
      printf("xlatcmp: oracle at %06X after %ld instructions (v=%u h=%u)\n", want, g, o->vPos, o->hPos);
      { const char* dw = getenv("XLATCMP_DUMPWRAM");       // the cartridge's 128 KB at the handoff, for a host to diff
        if (dw) { FILE* df = fopen(dw, "wb"); if (df) { fwrite(o->ram, 1, sizeof o->ram, df); fclose(df); }
                  printf("xlatcmp: oracle WRAM at %06X -> %s\n", want, dw); } }
      const char* seed = getenv("XLATCMP_SEED");
      if (seed && !strcmp(seed, "stage")) {
        // XLATCMP_SEED=stage: CtXlatStageOpen as a host calls it, given the oracle's WRAM and Y, then the oracle's SPC
        // loaded into the stage's. It grades the CT_XLAT_HANDOFF_* clock too, so it passes only from a state whose
        // handoff has that clock (boot f8314).
        CtOracleDestroy(p); p = NULL; free(romP); romP = NULL;
        int len = 0; romP = CtReadFile(romPath, &len);
        static CtXlatStage* st = NULL;
        st = CtXlatStageOpen(romP, len, o->ram, (uint8_t)o->cpu->a, NULL, o->cpu->y);
        if (!st) { printf("xlatcmp: CtXlatStageOpen refused $0384=%02X\n", (uint8_t)o->cpu->a); return 2; }
        p = CtXlatStageHardware(st);
        // XLATCMP_WRAM=<128 KB file>: the stage gets this WRAM instead of the oracle's (a host's handoff image, Belthasar
        // CT_XLAT_HANDOFF_WRAM); the first divergence is the first byte the stage reads that the host has wrong.
        // XLATCMP_PATCH=<adr=val,...> overrides bytes on top.
        { const char* hw = getenv("XLATCMP_WRAM");
          if (hw) { FILE* hf = fopen(hw, "rb"); size_t n = hf ? fread(p->ram, 1, sizeof p->ram, hf) : 0; if (hf) fclose(hf);
                    printf("xlatcmp: stage WRAM <- %s (%zu bytes)\n", hw, n); }
          const char* pa = getenv("XLATCMP_PATCH");
          for (const char* q = pa; q && *q; ) {
            char* e; unsigned long adr = strtoul(q, &e, 16); if (*e != '=') break;
            unsigned long val = strtoul(e + 1, &e, 16);
            if (adr < sizeof p->ram) p->ram[adr] = (uint8_t)val;
            q = (*e == ',') ? e + 1 : e;
          } }
        StateHandler* sv = sh_init(true, NULL, 0); apu_handleState(o->apu, sv);
        StateHandler* ld = sh_init(false, sv->data, sv->offset); apu_handleState(p->apu, ld);
        sh_free(ld); sh_free(sv);
        p->apuCatchupCycles = o->apuCatchupCycles;
        p->cycles = o->cycles;               // the absolute count only differs above the mod-8 the seed pins
        p->frames = o->frames;               // ...and the frame counter is only a counter
        printf("xlatcmp: port hardware = CtXlatStageOpen (v=%u h=%u cyc%%8=%lld even=%d) vs oracle (v=%u h=%u cyc%%8=%lld even=%d)\n",
               p->vPos, p->hPos, (long long)(CT_XLAT_HANDOFF_CYC8), p->ppu->evenFrame, o->vPos, o->hPos,
               (long long)(o->cycles % 8), o->ppu->evenFrame);
      } else if (seed) {
        CtOracleDestroy(p); free(romP); romP = NULL;
        int len = 0; romP = CtReadFile(romPath, &len);
        p = CtOracleCreate(romP, len, NULL);
        memcpy(p->ram, o->ram, sizeof p->ram);
        Cpu* pc_ = p->cpu; const Cpu* oc = o->cpu;
        pc_->a = oc->a; pc_->x = oc->x; pc_->y = oc->y; pc_->sp = oc->sp; pc_->pc = oc->pc; pc_->dp = oc->dp;
        pc_->k = oc->k; pc_->db = oc->db; pc_->c = oc->c; pc_->z = oc->z; pc_->v = oc->v; pc_->n = oc->n;
        pc_->i = oc->i; pc_->d = oc->d; pc_->xf = oc->xf; pc_->mf = oc->mf; pc_->e = oc->e;
        pc_->waiting = oc->waiting; pc_->stopped = oc->stopped; pc_->irqWanted = oc->irqWanted;
        pc_->nmiWanted = oc->nmiWanted; pc_->intWanted = oc->intWanted; pc_->resetWanted = false;
        p->hPos = o->hPos; p->vPos = o->vPos; p->frames = o->frames; p->cycles = o->cycles; p->syncCycle = o->syncCycle;
        p->apuCatchupCycles = o->apuCatchupCycles;
        p->hIrqEnabled = o->hIrqEnabled; p->vIrqEnabled = o->vIrqEnabled; p->nmiEnabled = o->nmiEnabled;
        p->hTimer = o->hTimer; p->vTimer = o->vTimer; p->inNmi = o->inNmi; p->irqCondition = o->irqCondition;
        p->inIrq = o->inIrq; p->inVblank = o->inVblank; p->autoJoyRead = o->autoJoyRead; p->autoJoyTimer = o->autoJoyTimer;
        p->ppuLatch = o->ppuLatch; p->multiplyA = o->multiplyA; p->multiplyResult = o->multiplyResult;
        p->divideA = o->divideA; p->divideResult = o->divideResult; p->fastMem = o->fastMem; p->openBus = o->openBus;
        p->ramAdr = o->ramAdr;
        memcpy(p->portAutoRead, o->portAutoRead, sizeof p->portAutoRead);
        p->ppu->evenFrame = o->ppu->evenFrame;
        // XLATCMP_PERTURB=<list>: scramble the registers the handoff leaves as the host had them (y, d, c, v), on both
        // machines so the lockstep holds; XLATCMP_HASHOUT records the frames to diff against an unscrambled run.
        { const char* pt = getenv("XLATCMP_PERTURB");
          if (pt) { Cpu* cs[2] = { pc_, o->cpu };
                    for (int q = 0; q < 2; q++) {
                      if (strchr(pt, 'y')) cs[q]->y ^= 0x5A5A; if (strchr(pt, 'd')) cs[q]->dp ^= 0x0F00;
                      if (strchr(pt, 'c')) cs[q]->c = !cs[q]->c; if (strchr(pt, 'v')) cs[q]->v = !cs[q]->v; }
                    printf("xlatcmp: perturbed %s\n", pt); } }
        #define XLATCMP_COPY(part, fn) do {                                                        \
          StateHandler* sv = sh_init(true, NULL, 0); fn(o->part, sv);                             \
          StateHandler* ld = sh_init(false, sv->data, sv->offset); fn(p->part, ld);               \
          sh_free(ld); sh_free(sv);                                                              \
        } while (0)
        if (strstr(seed, "ppu")) XLATCMP_COPY(ppu, ppu_handleState);
        if (strstr(seed, "dma")) XLATCMP_COPY(dma, dma_handleState);
        if (strstr(seed, "apu")) XLATCMP_COPY(apu, apu_handleState);
        #undef XLATCMP_COPY
        printf("xlatcmp: port hardware = fresh + WRAM + CPU + clock%s%s%s\n", strstr(seed, "ppu") ? " + ppu" : "",
               strstr(seed, "dma") ? " + dma" : "", strstr(seed, "apu") ? " + apu" : "");
      } else {
        long g2 = 0;
        while ((((uint32_t)p->cpu->k << 16) | p->cpu->pc) != want && g2++ < 50000000) cpu_runOpcode(p->cpu);
      }
    } }
  XlatCmp k; memset(&k, 0, sizeof k);
  k.o = o; k.f0 = p->frames; k.frames = frames; k.lastFrame = p->frames; k.seeded = getenv("XLATCMP_SEED") != NULL;
  CtXlat x; memset(&x, 0, sizeof x);
  x.snes = p; x.cpu = p->cpu; x.hook = xlatCmpHook; x.user = &k;
  // XLATCMP_PROG=wipe: the field's window wipe C3/01E4 (src/xlat/wipe_c3.c) instead of the stage -- from XLATCMP_AT=C3000E
  // its RTL reaches C0:22FE, the translation's exit, after one call.
  const char* prog = getenv("XLATCMP_PROG");
  int r = (prog && !strcmp(prog, "wipe")) ? CtXlat_wipe_c3(&x) : (prog && !strcmp(prog, "owwin")) ? CtXlat_owwin_c6(&x)
        : (prog && !strcmp(prog, "gwarp")) ? CtXlat_gwarp_fd(&x) : CtXlat_seq_c3(&x);   // gwarp: from XLATCMP_AT=FDFFF1
  if (r == CT_XLAT_MISS) printf("xlatcmp: the translation has no instruction at %06X (after %ld instructions)\n", x.failPc, k.steps);
  else if (r == CT_XLAT_BADOP) printf("xlatcmp: opcode at %06X is %02X, translated %02X\n", x.failPc, x.failGot, x.failWant);
  else if (r == CT_XLAT_BADBYTES) printf("xlatcmp: operand at %06X is %02X, translated %02X\n", x.failPc, x.failGot, x.failWant);
  else if (r == CT_XLAT_EXIT) printf("xlatcmp: the program exited at %02X:%04X after %ld instructions, frame %u\n", p->cpu->k, p->cpu->pc, k.steps, p->frames - k.f0);
  int ok = r == 1 || r == CT_XLAT_EXIT;
  printf("xlatcmp: %d frame(s) from %s -> %s (%ld instructions lockstepped)\n", frames, statePath,
         !(ok && !k.bad) ? "DIFFERS"
         : k.seeded ? "IDENTICAL -- registers, flags, clock and beam every instruction; WRAM and the picture every frame"
                    : "IDENTICAL -- registers, flags, clock and beam every instruction; WRAM/VRAM/CGRAM/OAM and the picture every frame",
         k.steps);
  CtOracleDestroy(p); CtOracleDestroy(o); free(romO); free(romP);
  return ok && !k.bad ? 0 : 1;
}

// --xlatphase <state> <handoffPc hex> <extraCycles> <frames>: how much a stage depends on its entry clock phase. Runs the
// oracle to <handoffPc>, idles <extraCycles> master cycles there, then prints one signature line per frame: the race's
// RNG accumulator $0386, the handshake bytes $1402/$1410 and CRCs of VRAM, OAM and the picture. Diff two delays.
int runXlatPhase(const char* romPath, const char* statePath, uint32_t handoff, int extra, int frames) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  long guard = 0;
  while ((((uint32_t)s->cpu->k << 16) | s->cpu->pc) != handoff && guard++ < 20000000) cpu_runOpcode(s->cpu);
  printf("xlatphase: handoff %06X at v=%u h=%u cyc=%lld, delaying %d cycles\n", handoff, s->vPos, s->hPos,
         (long long)s->cycles, extra);
  if (extra > 0) snes_runCycles(s, extra);
  // XLATPHASE_APU=<n>: advance only the SPC by n of its cycles at the handoff.
  { const char* ap = getenv("XLATPHASE_APU"); if (ap) apu_runCycles(s->apu, atoi(ap)); }
  uint32_t f0 = s->frames;
  for (int k = 0; k < frames; k++) {
    uint32_t fr = s->frames;
    while (s->frames == fr) cpu_runOpcode(s->cpu);
    uint32_t pic = 0;
    for (int y = 0; y < 224; y++) pic ^= xlatCrc(&s->ppu->pixelBuffer[(y + (s->ppu->evenFrame ? 0 : 239)) * 2048], 2048) + (uint32_t)y;
    printf("f%03u rng=%02X hs=%02X/%02X vram=%08X oam=%08X pic=%08X\n", s->frames - f0, s->ram[FR_C3_SEED], s->ram[0x1402],
           s->ram[0x1410], xlatCrc((const uint8_t*)s->ppu->vram, sizeof s->ppu->vram), xlatCrc((const uint8_t*)s->ppu->oam, sizeof s->ppu->oam), pic);
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --xlatentries <state> <frames>: each entry into the $C3 sequence engine (C3:0000) and the gate warp: the frame, the
// beam, the master cycles mod 8 (what snes_syncCycles aligns on), the registers and the bytes a stage inherits ($0384 the
// entry, $0386 the C3/02DD accumulator), to tell whether two visits start from the same clock and history.
int runXlatEntries(const char* romPath, const char* statePath, int frames) {
  uint8_t* rom = NULL;
  Snes* s = NULL;
  if (!strcmp(statePath, "boot")) {                  // `boot`: from power-on, no savestate (the attract's own history)
    int len = 0; rom = CtReadFile(romPath, &len);
    s = rom ? CtOracleCreate(rom, len, NULL) : NULL;
  } else s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  uint32_t f0 = s->frames;
  int inside = 0;
  while ((int)(s->frames - f0) < frames) {
    const Cpu* c = s->cpu;
    uint32_t pc = ((uint32_t)c->k << 16) | c->pc;
    // The gate warp's four entries (C0/3FE8-3FFC `JML $FD:FFF1/FFEB/FFE8/FFE5`).
    int gwEntry = (pc == 0xFDFFF1 || pc == 0xFDFFEB || pc == 0xFDFFE8 || pc == 0xFDFFE5);
    if ((pc == 0xC30000 || gwEntry) && !inside) {
      inside = !gwEntry;
      printf("xlatentries: f%u %02X:%04X v=%u h=%u cyc%%8=%lld cyc%%1364=%lld A=%04X X=%04X Y=%04X S=%04X D=%04X B=%02X P=%d%d%d%d%d%d%d%d $0386=%02X\n",
             s->frames - f0, (unsigned)(pc >> 16), (unsigned)(pc & 0xFFFF), s->vPos, s->hPos, (long long)(s->cycles % 8), (long long)(s->cycles % 1364), c->a, c->x, c->y,
             c->sp, c->dp, c->db, c->n, c->v, c->mf, c->xf, c->d, c->i, c->z, c->c, s->ram[FR_C3_SEED]);
      printf("xlatentries:   evenFrame=%d inVblank=%d inNmi=%d nmiEn=%d autoJoy=%d/%u fastMem=%d openBus=%02X ramAdr=%05X apuCatch=%.4f\n",
             s->ppu->evenFrame, s->inVblank, s->inNmi, s->nmiEnabled, s->autoJoyRead, s->autoJoyTimer, s->fastMem,
             s->openBus, s->ramAdr, s->apuCatchupCycles);
      // CT_XLATENTRIES_WRAM=<prefix>: the 128 KB WRAM at this entry to <prefix>_f<N>.wram, the cartridge's side of the
      // port's CT_XLAT_HANDOFF_WRAM.
      { const char* wp = getenv("CT_XLATENTRIES_WRAM");
        if (wp && *wp && !gwEntry) { char fn[1024]; snprintf(fn, sizeof fn, "%s_f%u.wram", wp, s->frames - f0);
          FILE* wf = fopen(fn, "wb"); if (wf) { fwrite(s->ram, 1, 0x20000, wf); fclose(wf); } } }
    }
    if (pc == 0x7E3000) {
      printf("xlatentries: f%u 7E:3000 $0384=%02X v=%u h=%u $0386=%02X\n", s->frames - f0, s->ram[FR_SEQUENCE_ENTRY], s->vPos, s->hPos, s->ram[FR_C3_SEED]);
      inside = 0;
    }
    cpu_runOpcode(s->cpu);
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}

#ifndef CT_ORACLE_ONLY   // modes main() dispatches only outside the oracle build (see main)
// --hdmabuild <in.wram> <out.wram>: run the field's HDMA table builder FD/C2C1 (native, src/core/room/hdma_table.c) on a
// 128 KB WRAM image and write the result, graded against the cartridge's WRAM before and after one call
// (tools/hdma_build_cmp.py: --hookpc FDC2C1 / the RTL with CT_HOOK_DUMPWRAM). --hdmabuildxlat runs the reference
// translation (src/xlat/hdma_fd.c on the vendored core) instead.
int runHdmaBuild(int argc, char** argv) {
  long rl = 0; const uint8_t* rom = CtRomImage(&rl);
  static uint8_t w[0x20000];
  FILE* wf = fopen(argv[2], "rb"); if (!wf || fread(w, 1, sizeof w, wf) != sizeof w) { fprintf(stderr, "hdmabuild: bad WRAM\n"); return 1; }
  fclose(wf);
  int xl = !strcmp(argv[1], "--hdmabuildxlat");
  int r = xl ? CtXlatHdmaBuild(rom, rl, w) : CtHdmaBuildNative(w, rom, rl);
  FILE* of = fopen(argv[3], "wb"); if (of) { fwrite(w, 1, sizeof w, of); fclose(of); }
  printf("hdmabuild: FD/C2C1 (%s) -> %d ($0153 %02X)\n", xl ? "translation" : "native", r, w[FR_HDMA_BUILD_FLAGS]);
  return r == 0 ? 0 : 1;
}

// --hdmabuildcmp <prefix> <n>: grade the native builder against the cartridge's calls <prefix>_<k>_in.wram ->
// <prefix>_<k>_out.wram, k < n (ct.exe --hookpc FDC2C1 with CT_HOOK_DUMPCALLS; a missing pair, an interrupted call,
// is skipped). Exact: all 128 KB equal outside the stack page $0600-$06FF. Written: the entry's tables and data
// ($7F:0F80-$1E26) and DP $01D9-$01EF are poisoned with $5A and with $A5 and built again; a byte both builds agree
// on is one the builder wrote, and it must match the cartridge's. Prints `hdmabuildcmp: call <k> ...` for a
// failing call and one `hdmabuildcmp: key <k> <set> <mode> <n> <dfd> <df9> <tail> <b7> <odd>` census line a call.
int runHdmaBuildCmp(int argc, char** argv) {
  long rl = 0; const uint8_t* rom = CtRomImage(&rl);
  int n = atoi(argv[3]); long calls = 0, exact = 0, written = 0, bad = 0;
  static uint8_t ci[0x20000], co[0x20000], nw[0x20000], p0[0x20000], p1[0x20000];
  static const int pr[2][2] = { { 0x10F80, 0x11E27 }, { 0x01D9, 0x01F0 } };   // not $1DFB: the wave's step, read then stepped
  for (int k = 0; k < n; k++) {
    char fi[1024], fo[1024]; snprintf(fi, sizeof fi, "%s_%d_in.wram", argv[2], k); snprintf(fo, sizeof fo, "%s_%d_out.wram", argv[2], k);
    FILE* a = fopen(fi, "rb"); FILE* b = fopen(fo, "rb");
    int ok = a && b && fread(ci, 1, sizeof ci, a) == sizeof ci && fread(co, 1, sizeof co, b) == sizeof co;
    if (a) fclose(a); if (b) fclose(b);
    if (!ok) continue;
    calls++;
    memcpy(nw, ci, sizeof nw); memcpy(p0, ci, sizeof p0); memcpy(p1, ci, sizeof p1);
    for (int q = 0; q < 2; q++) { memset(p0 + pr[q][0], 0x5A, pr[q][1] - pr[q][0]); memset(p1 + pr[q][0], 0xA5, pr[q][1] - pr[q][0]); }
    if (CtHdmaBuildNative(nw, rom, rl) || CtHdmaBuildNative(p0, rom, rl) || CtHdmaBuildNative(p1, rom, rl)) {
      bad++; printf("hdmabuildcmp: call %d: the builder refused ($0126 %02X $0153 %02X)\n", k, ci[MR_FIELD_TEXTBOX_SIDE], ci[FR_HDMA_BUILD_FLAGS]); continue; }
    int d = -1, nd = 0;
    for (int i = 0; i < 0x20000; i++) if ((i < 0x0600 || i >= 0x0700) && nw[i] != co[i]) { if (d < 0) d = i; nd++; }
    int wd = -1, nwd = 0; long wr = 0;
    for (int q = 0; q < 2; q++) for (int i = pr[q][0]; i < pr[q][1]; i++)
      if (p0[i] == p1[i]) { wr++; if (p0[i] != co[i]) { if (wd < 0) wd = i; nwd++; } }
    written += wr;
    if (d < 0 && wd < 0) exact++;
    else { bad++;
      int at = d >= 0 ? d : wd; const uint8_t* got = d >= 0 ? nw : p0;
      printf("hdmabuildcmp: call %d ($0126 %02X $0127 %02X $0153 %02X): %d byte(s) differ, %d written byte(s) wrong; first %s:%04X cartridge %02X native %02X\n",
             k, ci[MR_FIELD_TEXTBOX_SIDE], ci[MR_FIELD_TEXTBOX_HEIGHT], ci[FR_HDMA_BUILD_FLAGS], nd, nwd, at < 0x10000 ? "7E" : "7F", at & 0xFFFF, co[at], got[at]); }
    int setB = !(ci[FR_HDMA_BUILD_FLAGS] & 1) || ci[MR_FIELD_TEXTBOX_SIDE] >= 3, md = ci[MR_FIELD_TEXTBOX_SIDE] % 3;
    if (md && !ci[MR_FIELD_TEXTBOX_HEIGHT]) md = 0;
    printf("hdmabuildcmp: key %d %c %d %02X %d %d %d %d %d\n", k, setB ? 'B' : 'A', md, ci[MR_FIELD_TEXTBOX_HEIGHT], ci[0x1DFD] != 0, ci[0x1DF9] != 0,
           (ci[0x1DF9] | ci[0x1DFA] | ci[0x1DFD] | ci[0x1DFE]) != 0, md == 0 && (ci[FR_HDMA_BUILD_FLAGS] & 0x80), ci[0x10351] & 1);
  }
  printf("hdmabuildcmp: %ld calls, %ld exact, %ld written bytes, %ld wrong\n", calls, exact, written, bad);
  return bad ? 1 : 0;
}

// --hdmafuzz <N> [seed] [base.wram]: N random WRAM images (every mode of both sets, every branch: `$0126` 0..5 under
// bit 0 set / 0..2 clear, `$0127` 0..FF, the wave's `$1DF9` / `$1DFD` / `$1DFB`, `$53` bit 7, `$7F:0351`'s parity,
// the rest random) through the native builder and the translation; prints the first differing byte and a census.
int runHdmaFuzz(int argc, char** argv) {
  long rl = 0; const uint8_t* rom = CtRomImage(&rl);
  long n = strtol(argv[2], NULL, 0);
  uint32_t rs = argc >= 4 ? (uint32_t)strtoul(argv[3], NULL, 0) : 1u;
  static uint8_t base[0x20000], a[0x20000], b[0x20000];
  int haveBase = 0;
  if (argc == 5) { FILE* bf = fopen(argv[4], "rb"); haveBase = bf && fread(base, 1, sizeof base, bf) == sizeof base; if (bf) fclose(bf);
                   if (!haveBase) { fprintf(stderr, "hdmafuzz: bad WRAM %s\n", argv[4]); return 1; } }
#define HF_RND() (rs ^= rs << 13, rs ^= rs >> 17, rs ^= rs << 5, rs)
  static long cen[2][3][128];   // [set B][the mode run][branch key: n = 0, n > $28, ch2 wave, ch3 wave, tail wave, $53 bit 7, $0351 odd]
  long bad = 0, xfail = 0, nfail = 0;
  for (long k = 0; k < n; k++) {
    if (haveBase && (k & 1)) memcpy(a, base, sizeof a);
    else for (int i = 0; i < 0x20000; i += 4) { uint32_t v = HF_RND(); memcpy(a + i, &v, 4); }
    int setA = HF_RND() & 1;
    a[FR_HDMA_BUILD_FLAGS] = (uint8_t)((a[FR_HDMA_BUILD_FLAGS] & 0xFE) | setA);
    if (HF_RND() & 1) a[FR_HDMA_BUILD_FLAGS] &= 0x7F;
    a[MR_FIELD_TEXTBOX_SIDE] = (uint8_t)(HF_RND() % (setA ? 6 : 3));
    unsigned r = HF_RND() & 7;
    a[MR_FIELD_TEXTBOX_HEIGHT] = (uint8_t)(r == 0 ? 0 : r < 5 ? HF_RND() % 0x29 : r == 5 ? 0x28 : HF_RND());
    for (int q = 0; q < 2; q++) { unsigned z = HF_RND() & 3;   // $1DF9 / $1DFD: off, low byte only, high byte only, both
      unsigned ad = q ? 0x1DFD : 0x1DF9; a[ad] = (z & 1) ? (uint8_t)(HF_RND() | 1) : 0; a[ad + 1] = (z & 2) ? (uint8_t)(HF_RND() | 1) : 0; }
    memcpy(b, a, sizeof b);
    int rx = CtXlatHdmaBuild(rom, rl, a);
    int rn = CtHdmaBuildNative(b, rom, rl);
    if (rx) { xfail++; continue; }
    if (rn) { nfail++; continue; }
    int d = -1; for (int i = 0; i < 0x20000; i++) if (a[i] != b[i]) { d = i; break; }
    unsigned md = a[MR_FIELD_TEXTBOX_SIDE] % 3, nn = a[MR_FIELD_TEXTBOX_HEIGHT];
    int setB = !setA || a[MR_FIELD_TEXTBOX_SIDE] >= 3;
    int key = (nn == 0) | (nn > 0x28) << 1 | (a[0x1DFD] != 0) << 2 | (a[0x1DF9] != 0) << 3 |
              ((a[0x1DF9] | a[0x1DFA] | a[0x1DFD] | a[0x1DFE]) != 0) << 4 | ((a[FR_HDMA_BUILD_FLAGS] >> 7) & 1) << 5 | (a[0x10351] & 1) << 6;
    cen[setB][md][key]++;
    if (d >= 0) { if (bad++ < 8) printf("hdmafuzz: image %ld ($0126 %02X $0127 %02X $0153 %02X) differs at %c:%04X: translation %02X native %02X\n",
                                       k, a[MR_FIELD_TEXTBOX_SIDE], nn, a[FR_HDMA_BUILD_FLAGS], d < 0x10000 ? 'E' : 'F', d & 0xFFFF, a[d], b[d]); }
  }
#undef HF_RND
  printf("hdmafuzz: %ld images, %ld differ, %ld translation stops, %ld native refusals\n", n, bad, xfail, nfail);
  for (int sb = 0; sb < 2; sb++) for (int md = 0; md < 3; md++) {
    int keys = 0; long imgs = 0;
    for (int q = 0; q < 128; q++) if (cen[sb][md][q]) { keys++; imgs += cen[sb][md][q]; }
    printf("hdmafuzz: set %c mode %d: %ld images, %d of the 128 branch keys\n", sb ? 'B' : 'A', md, imgs, keys);
  }
  return bad || xfail || nfail ? 1 : 0;
}

// --racestep <in.wram>: run the race's per-frame task $7E:485D (src/core/stages/seq_race.c, CtRaceStep485D) once over a 128 KB
// WRAM image and print every byte it changed, graded against `--callrom 7E485D --writes` from the same frame's
// state (tools/race_step_cmp.py). The sound callbacks print what the ROM would post.
int runRaceStep(int argc, char** argv) {
  static uint8_t w0[0x20000], w[0x20000];
  FILE* wf = fopen(argv[2], "rb"); if (!wf || fread(w0, 1, sizeof w0, wf) != sizeof w0) { fprintf(stderr, "racestep: bad WRAM\n"); return 1; }
  fclose(wf);
  memcpy(w, w0, sizeof w);
  CtRaceIo io; memset(&io, 0, sizeof io);
  io.apu = racestepApu; io.sfx = racestepSfx; io.post = racestepPost; io.ctx = w;
  static uint8_t rsRom[0x600000];
  { FILE* rf = fopen(DEFAULT_ROM, "rb"); if (rf) { io.romLen = (long)fread(rsRom, 1, sizeof rsRom, rf); fclose(rf); io.rom = rsRom; } }
  unsigned task = argc == 4 ? (unsigned)strtoul(argv[3], NULL, 16) : 0x485D, t = task;
  if (task == 0x485D) t = CtRaceStep485D(w, &io);
  else if (task == 0x4339) CtRaceTask4339(w);
  else if (task == 0x42BD) CtRaceTask42BD(w);
  else if (task == 0x3749 || task == 0x3754) { if (CtRaceScript(w, task == 0x3749 ? 0x0A00 : 0x0B00, &io) < 0) return 1; }
  else { fprintf(stderr, "racestep: task %04X is not ported\n", task); return 1; }
  printf("racestep: task -> %04X\n", t);
  for (int a = 0; a < 0x20000; a++) if (w[a] != w0[a]) printf("  w %06X = %02X\n", a < 0x10000 ? 0x7E0000 + a : 0x7F0000 + (a - 0x10000), w[a]);
  return 0;
}

// --racestage <in.wram> <operand> <frames> <btnscript> <ADDR:LEN,...>: the race's stage natively (src/core/stages/seq_race.c)
// from a field WRAM at the hand-off: CtRaceStageOpen, then one CtRaceStageFrame a frame with the btnscript's pad
// (`hexbtn:frames`, LakeSnes order, converted to the $4218 word), printing the regions on change in --monitor's
// format (`fN  7EAAAA=HH..`, frame 0 = the state after the setup). tools/race_stage_cmp.py grades it.
int runRaceStage(int argc, char** argv) {
  static uint8_t w[0x20000], rsRom2[0x600000];
  FILE* wf = fopen(argv[2], "rb"); if (!wf || fread(w, 1, sizeof w, wf) != sizeof w) { fprintf(stderr, "racestage: bad WRAM\n"); return 1; }
  fclose(wf);
  CtRaceIo io; memset(&io, 0, sizeof io);
  { FILE* rf = fopen(DEFAULT_ROM, "rb"); if (rf) { io.romLen = (long)fread(rsRom2, 1, sizeof rsRom2, rf); fclose(rf); io.rom = rsRom2; } }
  io.ctx = w; io.post = racestagePost;
  int frames = atoi(argv[4]);
  uint16_t* pads = (uint16_t*)calloc((size_t)frames + 2, sizeof *pads);
  { int f = 0; const char* p = argv[5];
    while (*p && f <= frames) { const char* p0 = p; unsigned m = (unsigned)strtoul(p, (char**)&p, 16);
      if (p == p0) break;                            // malformed token: stop, never spin (as ctBtnNext)
      if (*p == ':') p++;
      int n = (int)strtol(p, (char**)&p, 10); if (*p == ',') p++;
      static const uint16_t map[12] = { 0x8000, 0x4000, 0x2000, 0x1000, 0x0800, 0x0400, 0x0200, 0x0100, 0x0080, 0x0040, 0x0020, 0x0010 };
      uint16_t j = 0; for (int b = 0; b < 12; b++) if (m & (1u << b)) j |= map[b];
      for (int k = 0; k < n && f <= frames; k++) pads[f++] = j; } }
  unsigned ra[64], rl[64]; int nr = 0;
  { const char* p = argv[6]; while (*p && nr < 64) { const char* p0 = p; ra[nr] = (unsigned)strtoul(p, (char**)&p, 16);
      if (p == p0) break;                            // malformed region: stop, no zero-filled slots
      if (*p == ':') p++;
      rl[nr] = (unsigned)strtoul(p, (char**)&p, 10); nr++; if (*p == ',') p++; } }
  if (CtRaceStageOpen(w, (uint8_t)strtoul(argv[3], NULL, 16), &io) < 0) { printf("racestage: open failed\n"); return 1; }
  static uint8_t last[0x20000]; int first = 1;
  for (int f = 0; f <= frames; f++) {
    int st = f ? CtRaceStageFrame(w, pads[f], &io) : 0;
    int ch = first; for (int k = 0; k < nr && !ch; k++) for (unsigned b = 0; b < rl[k]; b++) { unsigned a = (ra[k] + b) & 0x1FFFF; if (w[a] != last[a]) { ch = 1; break; } }
    if (ch) {
      printf("  f%-6d", f);
      for (int k = 0; k < nr; k++) { printf("  7E%04X=", ra[k] & 0xFFFF); for (unsigned b = 0; b < rl[k]; b++) printf("%02X", w[(ra[k] + b) & 0x1FFFF]); }
      printf("\n");
      for (int k = 0; k < nr; k++) for (unsigned b = 0; b < rl[k]; b++) last[(ra[k] + b) & 0x1FFFF] = w[(ra[k] + b) & 0x1FFFF];
      first = 0;
    }
    if (st == 1) { printf("racestage: END at frame %d\n", f); CtRaceStageClose(w, &io); break; }
    if (st == 2) { printf("racestage: soft reset at frame %d\n", f); break; }
  }
  free(pads);
  return 0;
}

// --seqstage <state> <operand> <frames> <btnscript> <ADDR:LEN,...> [hold]: a $C3 stage natively (the race,
// src/core/stages/seq_race.c, or the ending, src/core/stages/seq_ending.c, by the operand) from an oracle state at the hand-off: its WRAM,
// and its sound processor seeded into the port's CtAudio (the stage's posts go to it; a script's `F5` reads its
// port 2). `hold` frames of SPC run before the first NMI (the setup's black frames); then one NMI and one frame of
// SPC a frame, the regions printed on change in --monitor's format. tools/ending_stage_cmp.py grades it.
int runSeqStage(int argc, char** argv) {
  static uint8_t w[0x20000];
  uint8_t* srom = NULL;
  Snes* ss = ctLoadStateOracle(DEFAULT_ROM, argv[2], &srom);
  if (!ss) { printf("seqstage: cannot load %s\n", argv[2]); return 1; }
  memcpy(w, ss->ram, sizeof w);
  int rlv = 0; uint8_t* rimg = CtReadFile(DEFAULT_ROM, &rlv);
  if (!rimg) { printf("seqstage: no ROM\n"); return 1; }
  CtAudio* sa = CtAudioInit(rimg, rlv);
  if (!sa) { printf("seqstage: CtAudioInit failed\n"); return 1; }
  CtAudioSeedFromApu(sa, ss->apu);
  CtRaceIo io; memset(&io, 0, sizeof io);
  io.ctx = sa; io.rom = rimg; io.romLen = rlv;
  io.post = seqstagePost; io.port = seqstagePort; io.field = seqstageField; io.postFrames = seqstagePostFrames; g_seqstageWram = w;
  int frames = atoi(argv[4]), hold = argc == 8 ? atoi(argv[7]) : 0;
  uint8_t op = (uint8_t)strtoul(argv[3], NULL, 16);
  uint16_t* pads = (uint16_t*)calloc((size_t)frames + 2, sizeof *pads);
  { int f = 0; const char* p = argv[5];
    while (*p && f <= frames) { const char* p0 = p; unsigned m = (unsigned)strtoul(p, (char**)&p, 16);
      if (p == p0) break;                            // malformed token: stop, never spin (as ctBtnNext)
      if (*p == ':') p++;
      int n = (int)strtol(p, (char**)&p, 10); if (*p == ',') p++;
      static const uint16_t map[12] = { 0x8000, 0x4000, 0x2000, 0x1000, 0x0800, 0x0400, 0x0200, 0x0100, 0x0080, 0x0040, 0x0020, 0x0010 };
      uint16_t j = 0; for (int b = 0; b < 12; b++) if (m & (1u << b)) j |= map[b];
      for (int k = 0; k < n && f <= frames; k++) pads[f++] = j; } }
  unsigned ra[64], rl[64]; int nr = 0;
  { const char* p = argv[6]; while (*p && nr < 64) { const char* p0 = p; ra[nr] = (unsigned)strtoul(p, (char**)&p, 16);
      if (p == p0) break;                            // malformed region: stop, no zero-filled slots
      if (*p == ':') p++;
      rl[nr] = (unsigned)strtoul(p, (char**)&p, 10); nr++; if (*p == ',') p++; } }
  int ending = CtEndingStageHas(op), e3 = CtEntry3StageHas(op), e4 = CtEntry4StageHas(op), e7 = CtEntry7StageHas(op), e6 = CtEntry6StageHas(op), e5 = CtEntry5StageHas(op);
  if ((ending ? CtEndingStageOpen(w, op, &io) : e3 ? CtEntry3StageOpen(w, op, &io) : e4 ? CtEntry4StageOpen(w, op, &io)
              : e7 ? CtEntry7StageOpen(w, op, &io) : e6 ? CtEntry6StageOpen(w, op, &io) : e5 ? CtEntry5StageOpen(w, op, &io)
              : CtRaceStageOpen(w, op, &io)) < 0) {
    printf("seqstage: open failed\n"); return 1; }
  for (int k = 0; k < hold; k++) CtAudioFrame(sa);
  g_seqstageField = (ss->ppu->evenFrame ? 1 : 0) ^ ((hold - 1) & 1);   // the frames started from the hand-off to frame 0
  static uint8_t last[0x20000]; int first = 1;
  for (int f = 0; f <= frames; f++) {
    int st = 0;
    if (f) { g_seqstageField ^= 1;
             st = ending ? CtEndingStageFrame(w, pads[f], &io) : e3 ? CtEntry3StageFrame(w, pads[f], &io)
                : e4 ? CtEntry4StageFrame(w, pads[f], &io)
                : e7 ? CtEntry7StageFrame(w, pads[f], &io) : e6 ? CtEntry6StageFrame(w, pads[f], &io)
                : e5 ? CtEntry5StageFrame(w, pads[f], &io) : CtRaceStageFrame(w, pads[f], &io);
             CtAudioFrame(sa); }
    int ch = first; for (int k = 0; k < nr && !ch; k++) for (unsigned b = 0; b < rl[k]; b++) { unsigned a = (ra[k] + b) & 0x1FFFF; if (w[a] != last[a]) { ch = 1; break; } }
    if (ch) {
      printf("  f%-6d", f);
      for (int k = 0; k < nr; k++) { printf("  7E%04X=", ra[k] & 0xFFFF); for (unsigned b = 0; b < rl[k]; b++) printf("%02X", w[(ra[k] + b) & 0x1FFFF]); }
      printf("\n");
      for (int k = 0; k < nr; k++) for (unsigned b = 0; b < rl[k]; b++) last[(ra[k] + b) & 0x1FFFF] = w[(ra[k] + b) & 0x1FFFF];
      first = 0;
    }
    if (st == 1) { printf("seqstage: END at frame %d\n", f);
                   if (ending) CtEndingStageClose(w, &io); else if (e3) CtEntry3StageClose(w, &io);
                   else if (e4) CtEntry4StageClose(w, &io); else if (e6) CtEntry6StageClose(w, &io);
                   else if (e5) CtEntry5StageClose(w, &io); else CtRaceStageClose(w, &io); break; }
    if (st == 2) { printf("seqstage: soft reset at frame %d\n", f); if (e7) CtEntry7StageClose(w, &io); break; }
  }
  free(pads);
  return 0;
}
#endif

// --seqbetweenfix: the frames between (a mod) with the fixed colour part of the way, on a picture of its own -- no stage the
// checks reach changes COLDATA from one frame to the next, so the drawer is proved here: the backdrop alone ($0000 + the
// colour math on it, CGADSUB bit 5), two frames whose fixed colour differs, CtSeqPicBetween at t = 256 (the frame), t = 0
// (the frame before) and t = 128 (each channel at its fraction of the way: a whole step drawn as the sum, half a step as the
// two sums' shades blended). Adding, then subtracting with the half; and g_seqPicBetweenFixStill (the measurement) keeps the
// frame's colour as before 2026-12-15. Prints `seqbetweenfix: <case> ... -> OK|MISMATCH`, then the count.
static int seqBetweenFixCase(const char* name, uint8_t cgadsub, const int fa[3], const int fb[3], uint16_t backdrop) {
  static CtSeqPic p; static CtSeqPicRec ra, rb; static CtSeqPicWalked walked;
  static uint8_t pa[256 * 224 * 3], pb[256 * 224 * 3], q[256 * 224 * 3];
  CtSeqPicReset(&p);
  p.cgram[0] = backdrop;
  CtSeqPicWrite(&p, 0x2C, 0x00, 0); CtSeqPicWrite(&p, 0x2D, 0x00, 0);   // TM / TS: no layer, the backdrop alone
  CtSeqPicWrite(&p, 0x30, 0x00, 0); CtSeqPicWrite(&p, 0x31, cgadsub, 0); // CGWSEL: the fixed colour; CGADSUB: on the backdrop
  CtSeqPicWrite(&p, 0x00, 0x0F, 0);                                      // INIDISP: full brightness
  CtSeqPicRec* const save = g_seqPicRec;
  CtSeqPicWrite(&p, 0x32, (uint8_t)(0x20 | fa[0]), 0); CtSeqPicWrite(&p, 0x32, (uint8_t)(0x40 | fa[1]), 0);
  CtSeqPicWrite(&p, 0x32, (uint8_t)(0x80 | fa[2]), 0);
  g_seqPicRec = &ra; CtSeqPicStep(&p, NULL, &walked); CtSeqPicDraw(&p, &walked, pa);
  CtSeqPicWrite(&p, 0x32, (uint8_t)(0x20 | fb[0]), 0); CtSeqPicWrite(&p, 0x32, (uint8_t)(0x40 | fb[1]), 0);
  CtSeqPicWrite(&p, 0x32, (uint8_t)(0x80 | fb[2]), 0);
  g_seqPicRec = &rb; CtSeqPicStep(&p, NULL, &walked); CtSeqPicDraw(&p, &walked, pb);
  g_seqPicRec = save;
  const size_t n = sizeof pa;
  int ok = 1;
  int at256 = CtSeqPicBetween(&p, &rb, &ra, 256, q) && !memcmp(q, pb, n);
  int at0 = CtSeqPicBetween(&p, &rb, &ra, 0, q) && !memcmp(q, pa, n);
  ok &= at256 && at0;
  // t = 128: each channel's sum at the two whole steps either side of the fixed colour half-way, its shade blended
  CtSeqPicBetween(&p, &rb, &ra, 128, q);
  const int sub = (cgadsub & 0x80) != 0, half = (cgadsub & 0x40) != 0;
  const int bd[3] = { backdrop & 0x1F, (backdrop >> 5) & 0x1F, (backdrop >> 10) & 0x1F };
  int want[3], mid = 1;
  for (int i = 0; i < 3; i++) {
    const int f256 = fb[i] * 256 - ((fb[i] - fa[i]) * 256 * 128 + (fb[i] >= fa[i] ? 128 : -128)) / 256, lo = f256 >> 8, fr = f256 & 0xFF;
    int v[2];
    for (int j = 0; j < 2; j++) {
      int f = lo + j > 31 ? 31 : lo + j, s = sub ? bd[i] - f : bd[i] + f;
      if (half) s >>= 1;
      s = s > 31 ? 31 : s < 0 ? 0 : s;
      v[j] = (s << 3) | (s >> 2);
    }
    want[i] = v[0] + (((v[1] - v[0]) * fr + 128) >> 8);
    for (size_t k = 0; k < 256 * 224; k++) if (q[k * 3 + i] != want[i]) { mid = 0; break; }
  }
  ok &= mid;
  const uint8_t m0 = q[0], m1 = q[1], m2 = q[2];
  g_seqPicBetweenFixStill = 1;
  int still = CtSeqPicBetween(&p, &rb, &ra, 128, q) && !memcmp(q, pb, n);
  g_seqPicBetweenFixStill = 0;
  ok &= still;
  printf("seqbetweenfix: %s: t=256 %s, t=0 %s, t=128 %d %d %d (frame %d %d %d, before %d %d %d) %s, still %s -> %s\n", name,
         at256 ? "the frame" : "NOT the frame", at0 ? "the frame before" : "NOT the frame before", m0, m1, m2,
         pb[0], pb[1], pb[2], pa[0], pa[1], pa[2], mid ? "part of the way" : "NOT part of the way",
         still ? "the frame" : "NOT the frame", ok ? "OK" : "MISMATCH");
  return ok;
}
int runSeqBetweenFix(void) {
  static const int a1[3] = { 4, 0, 12 }, b1[3] = { 20, 9, 12 };   // red a whole step half-way, green half a step, blue still
  static const int a2[3] = { 2, 31, 7 }, b2[3] = { 17, 6, 0 };
  int ok = 0;
  ok += seqBetweenFixCase("add", 0x20, a1, b1, 0x2108);              // backdrop 8 8 8, adding
  ok += seqBetweenFixCase("subtract half", 0xE0, a2, b2, 0x7EFF);    // backdrop 31 23 31, subtracting with the half
  printf("seqbetweenfix: %d/2 cases OK\n", ok);
  return ok == 2 ? 0 : 1;
}
