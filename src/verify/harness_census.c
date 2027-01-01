// the location load's write census (--loadcensus) and the shadow check (--shadow), out of main.c (D8).
#ifndef CT_ORACLE_ONLY   // (ct only)
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include "ct_cpu_infra.h"
#include "dma.h"
#include "ct_lake_state.h"
#include "ct_shadow.h"
#include "harness_drive.h"
#include "harness_sweep_field.h"
#include "harness_sweep_battle.h"
#include "harness_util.h"
#include "harness_fieldcheck.h"
#include "harness_ow.h"
#include "harness_seq.h"
#include "harness_probe.h"
#include "harness_audio.h"
#include "harness_portrun.h"
#include "harness_serve.h"
#include "harness_assets.h"
#include "harness_dumps.h"
#include "main_args.h"
#include "battle.h"   // --sweepaitarget: C1/B8BB's resolvers (CtBattleAiResolveList)
#include "statehandler.h"
#include "harness_census.h"

// ---- (6) --loadcensus <state>: the per-CPU-step write census of a location load ----
// Logs every CPU write across the transition and reconciles it against before/after images of all 128 KB:
//   CPU    changed and written by a logged instruction (the writer PC is named);
//   DMA?   changed with no logged CPU write (DMA writes via snes_write(), snes/dma.c, not cpu->write: a
//          reported blind spot);
//   IDEM   written but unchanged, invisible to any before/after diff, yet a byte the load owns.
// Stores to $2180 (WMDATA) are charged to the address the $2181-83 latch holds.
// disasm/notes/wram_lifetime.md sec. 7 and disasm/notes/wram_load_census.md.
typedef struct { uint32_t writes; uint16_t firstPc, lastPc; uint8_t firstBank, lastBank; } CtCensusCell;
static CtCensusCell s_census[0x20000];
static uint8_t s_censusBefore[0x20000], s_censusAfter[0x20000];

// Resolve a logged CPU write to a WRAM offset (0..0x1FFFF), or -1 when it is not WRAM.
// Strict on purpose: ctWramOff() maps any bare address below 0x20000 to WRAM, which would bill a bank-$00 PPU
// register write like $002100 to WRAM offset $2100.
static int ctCensusOff(const CtWrite* w, int* viaPort) {
  uint8_t bank = (uint8_t)(w->adr >> 16);
  uint16_t a = (uint16_t)(w->adr & 0xFFFF);
  if (viaPort) *viaPort = 0;
  if (bank == 0x7E) return a;
  if (bank == 0x7F) return 0x10000 | (int)a;
  if (!(bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF))) return -1;
  if (a < 0x2000) return a;                                  // the $7E:0000-1FFF low-RAM mirror
  if (a == 0x2180) { if (viaPort) *viaPort = 1; return (int)(w->ramAdr & 0x1FFFF); }
  return -1;                                                  // hardware register, not WRAM
}

static const char* ctCensusName(int off, char* buf, size_t n) {
  snprintf(buf, n, "%s:%04X", off < 0x10000 ? "7E" : "7F", off & 0xFFFF);
  return buf;
}

// Expand a button script into one entry per frame so both passes drive the machine identically.
// Frames past the end of the script read 0 (no buttons held).
static int ctBtnExpand(const char* script, uint16_t* out, int maxN) {
  CtBtnScript bs = { script }; uint16_t b; int n, f = 0;
  while (f < maxN && ctBtnNext(&bs, &b, &n)) for (int k = 0; k < n && f < maxN; k++) out[f++] = b;
  return f;
}

#define CT_CENSUS_MAXF 4000
static uint16_t s_censusBtn[CT_CENSUS_MAXF];

int runLoadCensus(const char* romPath, const char* statePath, const char* script,
                         int teleScene, int teleX, int teleY, int teleFace,
                         int pre, int post, uint32_t atOff, int atOn, int spanCap,
                         int nullRun, const char* outPath) {
  if (!statePath) { printf("FAIL: --loadcensus needs a <state>\n"); return 2; }
  int useTele = teleScene >= 0;
  if (!useTele && !(script && *script)) {
    printf("FAIL: --loadcensus needs either --btnscript (natural door) or --censustele s,x,y,f\n");
    return 2;
  }
  int nbtn = useTele ? 0 : ctBtnExpand(script, s_censusBtn, CT_CENSUS_MAXF);
  uint8_t* rom = NULL;
  int T = 0, loc0 = 0, loc1 = 0;

  // ---- Pass 1: find the frame the location word flips (natural drive only). The load begins before that
  // frame (the door handler stages the request and the fade runs first), so the logging window opens `pre`
  // frames earlier; logging the whole drive would overflow the 1M-entry log.
  if (!useTele) {
    Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
    if (!s) return 2;
    for (int f = 0; f < 10; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
    loc0 = s->ram[0x0100] | (s->ram[0x0101] << 8);
    // A control run (--censusnull) must not transition; the scan below proves it over the same window the
    // measured run uses.
    int scanN = nullRun ? pre + post : CT_CENSUS_MAXF;
    for (int f = 0; f < scanN; f++) {
      s->input1->currentState = f < nbtn ? s_censusBtn[f] : 0;
      CtOracleRunFrame(s);
      int loc = s->ram[0x0100] | (s->ram[0x0101] << 8);
      if (loc != loc0) { T = f; loc1 = loc; break; }
    }
    CtOracleDestroy(s); free(rom); rom = NULL;
    // Control run (--censusnull): the same state over the same span with a script that never crosses a door.
    // Its census is the engine's ordinary per-frame churn, to subtract from the load's. A control that
    // transitions anyway is refused.
    if (nullRun) {
      if (loc1) { printf("loadcensus: --censusnull but loc %03X -> %03X TRANSITIONED at f%d -- NOT a control\n",
                         loc0, loc1, T); return 1; }
      T = pre;                                              // window = [0, pre+post) of the same drive
    } else if (!loc1) {
      printf("loadcensus: NO TRANSITION over %d driven frames -- nothing measured\n", nbtn); return 1;
    }
    if (T < pre) pre = T;                                   // cannot open the window before frame 0
  }

  // ---- Pass 2: same state, same input, with the snapshot and the log across the window.
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  uint8_t* r = s->ram;
  for (int f = 0; f < 10; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  if (useTele) loc0 = r[0x0100] | (r[0x0101] << 8);
  for (int f = 0; f < T - pre; f++) { s->input1->currentState = f < nbtn ? s_censusBtn[f] : 0; CtOracleRunFrame(s); }

  memcpy(s_censusBefore, r, 0x20000);
  CtOracleInstallWriteHook(s);
  CtWriteLogStart();
  if (useTele) {
    r[0x0100] = (uint8_t)teleScene; r[0x0101] = (uint8_t)(teleScene >> 8);
    r[0x0102] = (uint8_t)teleX;     r[0x0103] = (uint8_t)teleY;
    r[0x0104] = (uint8_t)(teleFace & 3);
    s->cpu->k = 0xC0; s->cpu->pc = 0x0066;                  // the game's own master dispatcher
    for (int f = 0; f < post; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  } else {
    for (int f = T - pre; f < T + post; f++) {
      s->input1->currentState = f < nbtn ? s_censusBtn[f] : 0;
      CtOracleRunFrame(s);
    }
  }
  CtWriteLogStop();
  memcpy(s_censusAfter, r, 0x20000);
  loc1 = r[0x0100] | (r[0x0101] << 8);

  // ---- Reconcile.
  memset(s_census, 0, sizeof(s_census));
  const CtWrite* log = CtWriteLogData();
  int nlog = CtWriteLogCount();
  int saturated = (nlog >= (1 << 20));
  long viaPortN = 0, nonWram = 0;
  for (int i = 0; i < nlog; i++) {
    int vp = 0, off = ctCensusOff(&log[i], &vp);
    if (off < 0) { nonWram++; continue; }
    if (vp) viaPortN++;
    CtCensusCell* c = &s_census[off];
    if (!c->writes) { c->firstPc = log[i].pc; c->firstBank = log[i].bank; }
    c->lastPc = log[i].pc; c->lastBank = log[i].bank;
    c->writes++;
  }

  long nChanged = 0, nWritten = 0, nCpu = 0, nDma = 0, nIdem = 0;
  for (int o = 0; o < 0x20000; o++) {
    int ch = s_censusBefore[o] != s_censusAfter[o], wr = s_census[o].writes > 0;
    if (ch) nChanged++;
    if (wr) nWritten++;
    if (ch && wr) nCpu++;
    else if (ch) nDma++;
    else if (wr) nIdem++;
  }

  printf("loadcensus: %s  %s  loc %03X -> %03X   window f%d..f%d (transition f%d)\n",
         statePath, useTele ? "method=teleport-jmp (SYNTHETIC entry at C0/0066)" : "method=NATURAL DOOR",
         loc0, loc1, useTele ? 0 : T - pre, useTele ? post : T + post, T);
  printf("loadcensus: %d CPU writes logged%s  (%ld resolved through the $2180 WRAM port, %ld non-WRAM)\n",
         nlog, saturated ? "  ** LOG SATURATED -- the window is TOO WIDE, results are TRUNCATED **" : "",
         viaPortN, nonWram);
  printf("loadcensus: bytes  changed=%ld  written=%ld  |  CPU=%ld  DMA?=%ld (changed, no logged CPU write)"
         "  IDEM=%ld (written, value unchanged -- INVISIBLE to a diff)\n",
         nChanged, nWritten, nCpu, nDma, nIdem);

  // ---- Spans. A byte is interesting if it changed or was written; contiguous runs are merged.
  int shown = 0, total = 0;
  printf("loadcensus: spans (chg = changed bytes, wr = logged writes, cls = CPU/DMA?/IDEM/mixed):\n");
  for (int o = 0; o < 0x20000; ) {
    int ch = s_censusBefore[o] != s_censusAfter[o], wr = s_census[o].writes > 0;
    if (!ch && !wr) { o++; continue; }
    int start = o, chN = 0; long wrN = 0; int hasCpu = 0, hasDma = 0, hasIdem = 0;
    uint32_t pcs[4]; int npc = 0;
    while (o < 0x20000) {
      int c2 = s_censusBefore[o] != s_censusAfter[o], w2 = s_census[o].writes > 0;
      if (!c2 && !w2) break;
      if (c2) chN++;
      wrN += s_census[o].writes;
      if (c2 && w2) hasCpu = 1; else if (c2) hasDma = 1; else hasIdem = 1;
      if (w2) {
        uint32_t k1 = ((uint32_t)s_census[o].firstBank << 16) | s_census[o].firstPc;
        uint32_t k2 = ((uint32_t)s_census[o].lastBank << 16) | s_census[o].lastPc;
        for (int q = 0; q < 2; q++) {
          uint32_t k = q ? k2 : k1; int seen = 0;
          for (int j = 0; j < npc; j++) if (pcs[j] == k) { seen = 1; break; }
          if (!seen && npc < 4) pcs[npc++] = k;
        }
      }
      o++;
    }
    total++;
    if (shown >= spanCap) continue;
    shown++;
    char n1[16], n2[16];
    const char* cls = (hasCpu + hasDma + hasIdem) > 1 ? "mixed" : (hasCpu ? "CPU" : (hasDma ? "DMA?" : "IDEM"));
    printf("  %s-%s  %5d B  chg %5d  wr %6ld  %-5s ", ctCensusName(start, n1, sizeof n1),
           ctCensusName(o - 1, n2, sizeof n2), o - start, chN, wrN, cls);
    for (int j = 0; j < npc; j++) printf(" %02X/%04X", pcs[j] >> 16, pcs[j] & 0xFFFF);
    printf("%s\n", npc == 4 ? " ..." : "");
  }
  // Say what was dropped, so the list does not read as complete.
  if (total > shown) printf("  ... %d further span(s) NOT PRINTED (--censusspans N raises the cap of %d)\n",
                            total - shown, spanCap);
  printf("loadcensus: %d span(s) total\n", total);

  // ---- The DMA leg. A DMA into WRAM goes through snes_writeBBus() (snes/dma.c), never cpu->write, so it
  // lands in the DMA? bucket with no writer. Its setup ($43x0-$43x6, then $420B) is CPU stores and is in the
  // log, so the initiating PC is recoverable; and since `ramAdr` is captured on every logged write, the
  // WRAM-port latch at the $420B is the destination base of any channel pointed at $2180 (WMDATA).
  {
    uint8_t dmaReg[8][8]; memset(dmaReg, 0, sizeof dmaReg);
    int nDma = 0, shownDma = 0;
    for (int i = 0; i < nlog; i++) {
      uint8_t bank = (uint8_t)(log[i].adr >> 16);
      if (!(bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF))) continue;
      uint16_t a = (uint16_t)(log[i].adr & 0xFFFF);
      if (a >= 0x4300 && a <= 0x437F) { int ch = (a >> 4) & 7, rg = a & 7; dmaReg[ch][rg] = log[i].val; continue; }
      if ((a != 0x420B && a != 0x420C) || !log[i].val) continue;
      for (int ch = 0; ch < 8; ch++) {
        if (!(log[i].val & (1 << ch))) continue;
        uint8_t dmap = dmaReg[ch][0], bbad = dmaReg[ch][1];
        uint8_t abank = dmaReg[ch][4];
        uint32_t asrc = ((uint32_t)abank << 16) | ((uint32_t)dmaReg[ch][3] << 8) | dmaReg[ch][2];
        int size = dmaReg[ch][5] | (dmaReg[ch][6] << 8); if (!size) size = 0x10000;
        // Two ways a transfer reaches WRAM (both bypass cpu->write, snes/dma.c):
        //   A->B into $2180 (WMDATA)  -- destination is the WRAM-port latch
        //   B->A with an A-bus bank of $7E/$7F -- destination is the A-bus address itself
        // The A-bus destination may be named through the low-RAM mirror as well as through $7E: C0/58B9
        // clears $7E:1900 by pointing A1B7 at bank $00.
        int aLowMirror = (abank <= 0x3F || (abank >= 0x80 && abank <= 0xBF)) && (asrc & 0xFFFF) < 0x2000;
        int aWram = (abank == 0x7E || abank == 0x7F) || aLowMirror;
        int aOff = abank == 0x7F ? (int)(0x10000 | (asrc & 0xFFFF)) : (int)(asrc & 0xFFFF);
        int toPort = (bbad == 0x80) && !(dmap & 0x80);
        int toAbus = (dmap & 0x80) && aWram;
        nDma++;
        if ((!toPort && !toAbus) || shownDma >= 24) continue;
        shownDma++;
        char nm[16];
        if (toPort)
          printf("  %s ch%d -> %s (WRAM port)  %5d B  from %06X  DMAP=%02X  by %02X/%04X\n",
                 a == 0x420C ? "HDMA" : "DMA ", ch,
                 ctCensusName((int)(log[i].ramAdr & 0x1FFFF), nm, sizeof nm), size, asrc, dmap,
                 log[i].bank, log[i].pc);
        else
          printf("  %s ch%d -> %s (A-bus, B->A from $21%02X%s)  %5d B  DMAP=%02X  by %02X/%04X\n",
                 a == 0x420C ? "HDMA" : "DMA ", ch, ctCensusName(aOff, nm, sizeof nm), bbad,
                 aLowMirror ? ", via the bank-00 low-RAM mirror" : "",
                 size, dmap, log[i].bank, log[i].pc);
      }
    }
    printf("loadcensus: %d DMA transfer(s) fired in the window, %d of them INTO WRAM (listed above)\n",
           nDma, shownDma);
  }

  // ---- Optional: a per-byte map, so a measured run can be subtracted from a control run offline.
  // 0x20000 bytes, one per WRAM offset: bit 0 = changed, bit 1 = written; then the two 128 KB images.
  if (outPath) {
    uint8_t* map = (uint8_t*)malloc(0x20000);
    if (map) {
      for (int o = 0; o < 0x20000; o++)
        map[o] = (uint8_t)((s_censusBefore[o] != s_censusAfter[o] ? 1 : 0) | (s_census[o].writes ? 2 : 0));
      FILE* fp = fopen(outPath, "wb");
      if (fp) {
        fwrite(map, 1, 0x20000, fp);
        fwrite(s_censusBefore, 1, 0x20000, fp);
        fwrite(s_censusAfter, 1, 0x20000, fp);
        fclose(fp);
        printf("loadcensus: per-byte map + before/after images -> %s (3 x 128 KB)\n", outPath);
      } else printf("loadcensus: FAIL writing '%s'\n", outPath);
      free(map);
    }
  }

  // ---- Optional: the ordered write history of one address (the general form of CT_OWWRITEWATCH).
  // `seq` is the write's index in the global ordered log. Two runs of the same state and script produce the
  // same log, so two --censusat histories are comparable on `seq`: that is how "which was written first"
  // is measured across addresses.
  if (atOn) {
    char nm[16];
    printf("loadcensus: write history of %s:\n", ctCensusName((int)atOff, nm, sizeof nm));
    int hits = 0;
    for (int i = 0; i < nlog && hits < 40; i++) {
      int vp = 0, off = ctCensusOff(&log[i], &vp);
      if (off != (int)atOff) continue;
      printf("    [%2d] seq=%-7d = %02X  by %02X/%04X%s\n", hits, i, log[i].val, log[i].bank, log[i].pc,
             vp ? "  (via the $2180 WRAM port)" : "");
      hits++;
    }
    if (!hits) {
      printf("    NO logged CPU write resolved to this offset (before=%02X after=%02X)\n",
             s_censusBefore[atOff], s_censusAfter[atOff]);
      // Near misses: any logged write whose low 16 bits match is reported with the bank it carried, so a
      // "no writer" result does not rest on ctCensusOff() alone.
      int nm2 = 0;
      for (int i = 0; i < nlog && nm2 < 12; i++) {
        if ((log[i].adr & 0xFFFF) != (atOff & 0xFFFF)) continue;
        int vp = 0, off = ctCensusOff(&log[i], &vp);
        if (off == (int)atOff) continue;
        printf("    NEAR MISS: raw adr %06X = %02X by %02X/%04X -> resolved %s\n", log[i].adr,
               log[i].val, log[i].bank, log[i].pc, off < 0 ? "NOT-WRAM" : "another offset");
        nm2++;
      }
      if (!nm2) printf("    (no logged write carries this low word under any bank either)\n");
    }
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --shadow [--frames N] [--loadstate S] [--btnscript B | --btnfile F] [--dump PREFIX] [--stateout S]: the
// routine-level shadow (src/verify/ct_shadow.c, docs/SHADOW_PROPOSAL.md). The oracle plays N frames (from power-on, with
// CT_ORACLE_SRAM for a battery save, or from a state) and every call it makes to a registered routine is graded
// against our C function on a copy of its WRAM. Exits 1 on any mismatch. `--stateout` writes the oracle's state
// (CTLS) at the end and the last line names where the run ended, so a route can be chained one leg at a time.
int runShadow(int argc, char** argv) {
  const char* romPath = DEFAULT_ROM; const char* statePath = NULL; const char* script = NULL; const char* dump = NULL;
  const char* stateOut = NULL; uint32_t dumpAddr = 0;
  int frames = 3000;
  for (int i = 2; i < argc; i++) {
    if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--loadstate") && i + 1 < argc) statePath = argv[++i];
    else if (!strcmp(argv[i], "--btnscript") && i + 1 < argc) script = argv[++i];
    else if (!strcmp(argv[i], "--dump") && i + 1 < argc) dump = argv[++i];
    else if (!strcmp(argv[i], "--stateout") && i + 1 < argc) stateOut = argv[++i];
    else if (!strcmp(argv[i], "--dumpaddr") && i + 1 < argc) dumpAddr = (uint32_t)strtoul(argv[++i], NULL, 16);
    else if (!strcmp(argv[i], "--census") && i + 1 < argc) CtShadowSetCensus(atoi(argv[++i]));
    else if (!strcmp(argv[i], "--dumpcall") && i + 1 < argc) CtShadowSetDumpCall(atol(argv[++i]));
    else if (!strcmp(argv[i], "--btnfile") && i + 1 < argc) {
      // A route file (tools/shadow_routes/): the --btnscript grammar over any number of lines; `#` starts a comment, and
      // `(tokens)*N` repeats a group N times (a pad pattern held through a fight or a dialogue).
      int n = 0; uint8_t* f = CtReadFile(argv[++i], &n);
      if (!f) { printf("shadow: cannot read the route '%s'\n", argv[i]); return 2; }
      static char flat[1 << 16], routeBuf[1 << 22]; int o = 0, comment = 0;
      for (int k = 0; k < n && o < (int)sizeof flat - 2; k++) {
        char ch = (char)f[k];
        if (ch == '#') comment = 1;
        if (ch == '\n' || ch == '\r') { comment = 0; if (o && flat[o - 1] != ',') flat[o++] = ','; continue; }
        if (!comment && ch != ' ' && ch != '\t') flat[o++] = ch;
      }
      flat[o] = 0; free(f);
      int r = 0;
      for (const char* p = flat; *p && r < (int)sizeof routeBuf - 2; ) {
        if (*p != '(') { routeBuf[r++] = *p++; continue; }
        const char* close = strchr(p, ')');
        if (!close || close[1] != '*') { printf("shadow: the route's group at '%.20s' is not `(...)*N`\n", p); return 2; }
        int len = (int)(close - p - 1), times = atoi(close + 2);
        for (int t = 0; t < times && r + len + 1 < (int)sizeof routeBuf - 2; t++) {
          memcpy(routeBuf + r, p + 1, (size_t)len); r += len; routeBuf[r++] = ',';
        }
        p = close + 2; while (*p >= '0' && *p <= '9') p++;
        if (*p == ',') p++;
      }
      routeBuf[r] = 0; script = routeBuf;
    }
    else if (!strcmp(argv[i], "--rom") && i + 1 < argc) romPath = argv[++i];
    else { printf("shadow: unknown argument '%s'\n", argv[i]); return 2; }
  }
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (statePath) {
    uint8_t* sdata = NULL; int slen = 0, fmt = 0;
    if (CtLakeStateLoadPath(statePath, &sdata, &slen, &fmt) != 0) {
      printf("FAIL: cannot load savestate '%s'\n", statePath); CtOracleDestroy(s); free(rom); return 2;
    }
    StateHandler* sh = sh_init(false, sdata, slen);
    snes_handleState(s, sh);
    sh_free(sh); free(sdata);
  }
  printf("shadow: %d frame(s) from %s%s%s\n", frames, statePath ? statePath : "power-on",
         getenv("CT_ORACLE_LOGICAL") ? ", logical frames" : "", script ? ", with a pad script" : "");
  if (!CtBattleLoadRom(romPath)) printf("shadow: the battle ROM did not load -- CD/16A6 is not graded\n");
  CtShadowInstall(s, dump, dumpAddr);
  CtBtnScript bs = { script }; uint16_t btn = 0; int left = 0;
  for (int f = 0; f < frames; f++) {
    while (left <= 0 && ctBtnNext(&bs, &btn, &left)) {}
    if (left <= 0) btn = 0; else left--;
    s->input1->currentState = btn;
    CtOracleRunFrame(s);
  }
  CtShadowUninstall();
  CtShadowReport(stdout);
  printf("shadow: ended at oracle frame %u, location %04X\n", s->frames, s->ram[0x0100] | (s->ram[0x0101] << 8));
  if (stateOut) {
    StateHandler* sh = sh_init(true, NULL, 0);
    snes_handleState(s, sh);
    if (CtLakeStateSavePath(stateOut, sh->data, sh->offset) == 0) printf("shadow: state (CTLS) -> %s\n", stateOut);
    else printf("shadow: FAILED to write the state to %s\n", stateOut);
    sh_free(sh);
  }
  long bad = CtShadowMismatches();
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

#endif // CT_ORACLE_ONLY
