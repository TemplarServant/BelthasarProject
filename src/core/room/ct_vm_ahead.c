// ct_vm_ahead.c - the next pass run ahead on a copy of the memory, for the line tables the picture already shows.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "ct_need.h"
#include "field_ram.h"
#include "collision.h"   // the solid test's counters
#include "bank7f_ram.h"
#include "ct_vm_priv.h"   // Mem, its accessors, struct CtScene: shared by the ct_vm*.c files
#include "lz.h"
#include "ct_vm_core_priv.h"

// THE PICTURE'S LIVE BYTES. Every HDMA set's channel 4 reads `$7F:1520-1523` and channel 0 `$7F:14F0-14F3`, the same
// bytes for both sets, and under the rule the next pass writes them before the picture's lines. So the picture takes
// them from the next pass itself: CtSceneTick on a copy of the WRAM and scene, head to the runner's end, without the
// host's pad, VRAM DMA or SPC. field_hdma_tables.md.
static Mem gAheadMem;                 // the copy the next pass ran on
static CtScene gAheadSc;              // (its scene: the pass writes C mirrors too, kept off the live one)
static const uint8_t* gAheadOf;       // the WRAM image gAheadMem was taken from this frame (NULL: none)
size_t CtVmMoveStatics(uint8_t* buf, int save);   // move.c
// This file's state outside the WRAM and the scene that a tick writes (the per-pass latches, the lead's step bookkeeping,
// the counters), saved before the copy's pass and put back after it.
static size_t ctAheadStatics(uint8_t* buf, int save) {
  struct { void* p; size_t n; } v[] = {
#define AV(x) { (void*)&(x), sizeof(x) }
    AV(gLoadPostMode), AV(gLoadPostOn), AV(gLoadPostN), AV(gLoadPostDone), AV(gLoadPost), AV(gLoadPostCyc),
    AV(gLoadPostObjsLeft), AV(g_ctVmItemOps), AV(g_ctVmAnimOps), AV(g_ctVmPartyOps), AV(gWmDropped), AV(gSlotSeen),
    AV(gSlotSeenN), AV(gE0CWait), AV(gHdmaBuilt), AV(gFfFadeBegan), AV(gIrqBeforeFlip), AV(g_initLastOp), AV(g_leadPlaceSeq), AV(gOpCostSum),
    AV(gOpCostN), AV(g_ranB0), AV(g_landedB0), AV(g_solidCalls), AV(g_solidGated), AV(g_solidHits), AV(gUnplMover), AV(g_leadTk),
    AV(g_folPushed), AV(g_folInl), AV(g_daRingPend), AV(g_daObj), AV(g_daPreAC), AV(g_daPreAD),
    AV(g_daSaveIdx), AV(g_daSave), AV(g_leadDefer), AV(g_leadDeferTick), AV(g_leadDeferX), AV(g_leadDeferY),
    AV(g_leadFromOk), AV(g_leadFromTick), AV(g_leadFromX), AV(g_leadFromY), AV(gVmTick), AV(g_leadInstalled),
    AV(g_leadFromLocked), AV(g_leadHeld), AV(g_leadHeldX), AV(g_leadHeldY), AV(g_leadAnimPend), AV(g_leadAnimPendTick), AV(g_vmBodyLeg), AV(g_leadAnimRanTick),
    AV(g_leadHostTick), AV(g_leadHostGateOff), AV(g_leadTakenTick), AV(g_carrySong), AV(g_loadSongPrice), AV(gDrawGraded),
    AV(gDrawTotal), AV(gTbResumeArmed), AV(gObjSlotCalls), AV(g_ctLzSpriteCycles)
#undef AV
  };
  size_t at = 0;
  for (size_t k = 0; k < sizeof v / sizeof v[0]; k++) {
    if (buf) { if (save) memcpy(buf + at, v[k].p, v[k].n); else memcpy(v[k].p, buf + at, v[k].n); }
    at += v[k].n;
  }
  return at;
}
static uint8_t gAheadKeep[4096], *gAheadKeepMv;
// CT_HDMAAHEADTRACE=1: one line per frame whose look-ahead handed a shared byte other than the live one, and one per frame
// whose real next tick left them other than the copy did (a host input the copy did not have, or a sound JSL it stopped at).
static int gAheadTr = -1, gAheadTrN;
// The copy's debug output. A trace switch (any environment name with TRACE in it) prints from inside CtSceneTick, and
// the copy is not the game: its lines would read as work the real pass never did (a wipe line twice, a sound post the
// copy never makes). While a trace is on, stdout and stderr go to the null device for the copy's pass.
#ifdef _WIN32
#include <io.h>
#define CT_DUP _dup
#define CT_DUP2 _dup2
#define CT_CLOSE _close
#define CT_NULLDEV "NUL"
#else
#include <unistd.h>
#define CT_DUP dup
#define CT_DUP2 dup2
#define CT_CLOSE close
#define CT_NULLDEV "/dev/null"
extern char** environ;                                  // (Windows: stdlib.h has it)
#endif
static int gAheadMuteOn = -1, gAheadMuteFd[2] = { -1, -1 };
static FILE* gAheadNull;
static void ctAheadMute(int on) {
  if (gAheadMuteOn < 0) {
    gAheadMuteOn = 0;
    for (char** e = environ; e && *e && !gAheadMuteOn; e++) {
      char name[96]; size_t n = 0;
      while ((*e)[n] && (*e)[n] != '=' && n < sizeof name - 1) { name[n] = (*e)[n]; n++; }
      name[n] = 0;
      if (strstr(name, "TRACE")) gAheadMuteOn = 1;
    }
    if (gAheadMuteOn && !(gAheadNull = fopen(CT_NULLDEV, "w"))) gAheadMuteOn = 0;
  }
  if (!gAheadMuteOn) return;
  fflush(stdout); fflush(stderr);
  if (on) {
    gAheadMuteFd[0] = CT_DUP(fileno(stdout)); gAheadMuteFd[1] = CT_DUP(fileno(stderr));
    CT_DUP2(fileno(gAheadNull), fileno(stdout)); CT_DUP2(fileno(gAheadNull), fileno(stderr));
  } else {
    if (gAheadMuteFd[0] >= 0) { CT_DUP2(gAheadMuteFd[0], fileno(stdout)); CT_CLOSE(gAheadMuteFd[0]); }
    if (gAheadMuteFd[1] >= 0) { CT_DUP2(gAheadMuteFd[1], fileno(stderr)); CT_CLOSE(gAheadMuteFd[1]); }
    gAheadMuteFd[0] = gAheadMuteFd[1] = -1;
  }
}
static uint8_t gAheadPred[8], gAheadPredOk;
static const uint16_t kAheadBytes[8] = { B7_FIELD_HDMA_TM, B7_FIELD_HDMA_TM + 1, B7_FIELD_HDMA_TM + 2, B7_FIELD_HDMA_TM + 3,
                                         B7_FIELD_HDMA_BGSC, B7_FIELD_HDMA_BGSC + 1, B7_FIELD_HDMA_BGSC + 2, B7_FIELD_HDMA_BGSC + 3 };
void CtSceneHdmaAheadFrame(CtScene* sc) {
  if (gAheadTr < 0) { const char* e = getenv("CT_HDMAAHEADTRACE"); gAheadTr = (e && *e && *e != '0'); }
  if (gAheadTr && gAheadPredOk && sc && sc->mem) {          // the real tick after the last look-ahead, against it
    char b[96]; int n = 0, d = 0;
    for (int k = 0; k < 8; k++) {
      uint8_t live = sc->mem->hi[B7_IMAGE(kAheadBytes[k]) - 0x10400];
      if (live != gAheadPred[k]) d = 1;
      n += snprintf(b + n, sizeof b - (size_t)n, " %02X/%02X", gAheadPred[k], live);
    }
    if (d) fprintf(stderr, "hdmaahead t%d MISS (pred/real TM TS TMW TSW SC0-3):%s\n", gAheadTrN, b);
  }
  gAheadPredOk = 0;
  gAheadOf = NULL;
  gAheadTrN++;
  if (!sc || !sc->mem || sc->rebootReq || sc->exitCommitted) return;   // no pass follows (CtSceneTick's own early outs)
  Mem* m = sc->mem;
  if (CtSceneXferFrame(sc) == CT_XF_STYLE) return;           // C0/179A's frame: C0/00DE and the NMI, no writer of them
  memcpy(&gAheadMem, m, sizeof gAheadMem);
  memcpy(&gAheadSc, sc, sizeof gAheadSc);
  gAheadSc.mem = &gAheadMem; gAheadSc.ownMem = 0;
  gAheadMem.s[MR_PAD_NEW] = 0; gAheadMem.s[MR_PAD_NEW + 1] = 0;   // C2/84EC with the held pad unchanged: no new press
  gAheadMem.s[FR_PAD_DECODED_NEW] = 0; gAheadMem.s[FR_PAD_DECODED_NEW + 1] = 0;   //   (and C2/8555's mapping of it)
  if (ctAheadStatics(NULL, 0) > sizeof gAheadKeep) return;
  ctAheadStatics(gAheadKeep, 1);
  if (!gAheadKeepMv) gAheadKeepMv = (uint8_t*)CtSpare(CtVmMoveStatics(NULL, 0), "ahead");
  if (!gAheadKeepMv) return;
  CtVmMoveStatics(gAheadKeepMv, 1);
  CtVramSinkFn vs = g_ctVramSink; g_ctVramSink = NULL;
  const int keepWm = gWm;
  // The copy shares the script heap `raw` with the live scene; the one store into it (vmTouchPush's `$7F:3781/3782`
  // mirror) is put back after the pass.
  uint8_t rawKeep[2] = { 0, 0 };
  if (sc->raw) { rawKeep[0] = sc->raw[SCRIPT_AT(FV_SHOVE_PROGRAM_TILE)]; rawKeep[1] = sc->raw[SCRIPT_AT(FV_SHOVE_PROGRAM_TILE) + 1]; }
  ctAheadMute(1);
  gWm = 0; gAheadSpec = 1; gAheadStop = 0;
  CtSceneTick(&gAheadSc);
  const int stopped = gAheadStop;
  gAheadSpec = 0; gAheadStop = 0; gWm = keepWm; g_ctVramSink = vs;
  ctAheadMute(0);
  if (sc->raw) { sc->raw[SCRIPT_AT(FV_SHOVE_PROGRAM_TILE)] = rawKeep[0]; sc->raw[SCRIPT_AT(FV_SHOVE_PROGRAM_TILE) + 1] = rawKeep[1]; }
  CtVmMoveStatics(gAheadKeepMv, 0);
  ctAheadStatics(gAheadKeep, 0);
  gAheadOf = m->s;
  if (gAheadTr) {
    char b[96]; int n = 0, d = 0;
    for (int k = 0; k < 8; k++) {
      uint8_t live = m->hi[B7_IMAGE(kAheadBytes[k]) - 0x10400], a = gAheadMem.hi[B7_IMAGE(kAheadBytes[k]) - 0x10400];
      gAheadPred[k] = a; if (a != live) d = 1;
      n += snprintf(b + n, sizeof b - (size_t)n, " %02X/%02X", live, a);
    }
    gAheadPredOk = 1;
    if (d || stopped) fprintf(stderr, "hdmaahead t%d%s (live/ahead TM TS TMW TSW SC0-3):%s\n", gAheadTrN,
                              stopped ? " STOP-SND" : "", b);
  }
}
// One shared indirect byte of bank $7F as this picture's lines read it.
int CtVmHdmaAhead(const uint8_t* w128, int off7f) {
  if (!w128) return 0;
  if (gAheadOf && w128 == gAheadOf) return ((const uint8_t*)&gAheadMem)[B7_IMAGE(off7f & 0xFFFF)];
  return w128[B7_IMAGE(off7f & 0xFFFF)];
}
// ...and the whole bank $7F so (the tables and their data, for a walk of a channel's lines).
const uint8_t* CtVmHdmaAheadBank(const uint8_t* w128) {
  if (gAheadOf && w128 == gAheadOf) return (const uint8_t*)&gAheadMem + B7_IMAGE(0);
  return w128 + B7_IMAGE(0);
}
