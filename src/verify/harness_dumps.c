// The oracle dumps and state modes, out of main.c (D8): --dumpcgram, --dumpfb, --dumpvram,
// --dumpflags, --playflags, --checkoam, --dumpoam, --findoam, --savestate, --loadstate, --portcheck,
// --bootcheck, the WRAM dump, the lead-slot finder and ctLoadStateOracle.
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
#include "main_args.h"
#include "boot.h"
#include "oam.h"
#include "audio.h"
#include "statehandler.h"
#include "harness_dumps.h"

static uint32_t fnv32(const uint8_t* p, size_t n) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
  return h;
}

void dumpWram(const Snes* s) {
  // under build/ (the tree's root stays clean, docs/ROADMAP.md T6); the current directory when there is no build/
  const char* path = "build/dump.bin";
  FILE* f = fopen(path, "wb");
  if (!f) { path = "dump.bin"; f = fopen(path, "wb"); }
  if (!f) { printf("    (could not open dump.bin)\n"); return; }
  fwrite(s->ram, CT_WRAM_SIZE, 1, f);
  fwrite(s->ppu->vram, CT_VRAM_SIZE, 1, f);
  fwrite(s->ppu->cgram, CT_CGRAM_SIZE, 1, f);
  fclose(f);
  printf("    wrote %s (WRAM+VRAM+CGRAM)\n", path);
}

// Capture buffer for the C port's register writes during --portcheck.
static CtWrite g_portLog[1024];
static int     g_portN = 0;
static void appendPortWrite(void* ctx, uint16_t reg, uint8_t val) {
  (void)ctx;
  if (g_portN < 1024) { g_portLog[g_portN].adr = reg; g_portLog[g_portN].val = val; g_portN++; }
}

#ifndef CT_ORACLE_ONLY   // (ct only: the slim oracle refuses these modes)
// Validate the C boot register-init against the original by comparing the exact
// sequence of hardware-register writes (oracle vs. CtBootHwInit).
int runPortCheck(const char* romPath) {
  printf("=== Port check: boot HW register init ($FD:C000..C0D3) ===\n");
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }

  // Record every CPU write from reset up to the init's exit ($C0:000E).
  CtOracleInstallWriteHook(s);
  CtWriteLogStart();
  int ops = CtOracleRunToPC(s, 0xC0, 0x000E, 1000000);
  CtWriteLogStop();
  if (ops < 0) { printf("FAIL: never reached $C0:000E\n"); CtOracleDestroy(s); free(rom); return 4; }

  // Keep only hardware-register writes ($2100-$21FF, $4200-$420F).
  static CtWrite ref[1024]; int refN = 0;
  const CtWrite* log = CtWriteLogData();
  int n = CtWriteLogCount();
  for (int i = 0; i < n && refN < 1024; i++) {
    uint16_t a = (uint16_t)(log[i].adr & 0xFFFF);
    if ((a >= 0x2100 && a <= 0x21FF) || (a >= 0x4200 && a <= 0x420F))
      { ref[refN].adr = a; ref[refN].val = log[i].val; refN++; }
  }

  // Run the C port and capture its intended writes.
  g_portN = 0;
  CtBootHwInit(appendPortWrite, NULL);

  printf("oracle: %d ops to $C0:000E, %d CPU writes (%d to registers)\n", ops, n, refN);
  printf("port  : %d register writes\n", g_portN);

  int mism = 0, maxN = refN > g_portN ? refN : g_portN;
  for (int i = 0; i < maxN; i++) {
    int re = i < refN, pe = i < g_portN;
    int bad = !re || !pe || ref[i].adr != g_portLog[i].adr || ref[i].val != g_portLog[i].val;
    if (bad) {
      if (mism < 16) {
        printf("  [%3d] oracle ", i);
        if (re) printf("$%04X=$%02X", ref[i].adr, ref[i].val); else printf("   --    ");
        printf("   port ");
        if (pe) printf("$%04X=$%02X", g_portLog[i].adr, g_portLog[i].val); else printf("   --    ");
        printf("\n");
      }
      mism++;
    }
  }
  int ok = (mism == 0 && refN == g_portN);
  printf("\n=== Port check %s === (%d mismatches)\n", ok ? "PASS" : "FAIL", mism);
  CtOracleDestroy(s);
  free(rom);
  return ok ? 0 : 1;
}
#endif

// Validate the C port of the $C0:000E WRAM init by diffing the oracle's WRAM at
// $C0:0053 against CtBootInitMain. The SNES stack region ($7E:0508-06FF) is
// expected to differ (JSR/RTS leave return-address detritus the C port doesn't
// model); everything else must match.
#define CT_STACK_LO 0x0508
#define CT_STACK_HI 0x06FF
#ifndef CT_ORACLE_ONLY   // (ct only: the slim oracle refuses these modes)
int runBootCheck(const char* romPath) {
  printf("=== Boot check: $C0:000E WRAM init (handlers + RAM clears) ===\n");
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  int ops = CtOracleRunToPC(s, 0xC0, 0x0053, 2000000);
  if (ops < 0) { printf("FAIL: never reached $C0:0053\n"); CtOracleDestroy(s); free(rom); return 4; }

  memset(g_ram, 0, CT_WRAM_SIZE);
  CtBootInitMain(g_ram);

  const uint8_t* o = s->ram;
  int total = 0, ranges = 0, stackOnly = 0, i = 0;
  printf("oracle reached $C0:0053 in %d ops. Diff ranges (port vs oracle):\n", ops);
  while (i < CT_WRAM_SIZE) {
    if (g_ram[i] != o[i]) {
      int start = i;
      while (i < CT_WRAM_SIZE && g_ram[i] != o[i]) { total++; i++; }
      int end = i - 1;
      int isStack = (start >> 16) == 0 && start >= CT_STACK_LO && end <= CT_STACK_HI;
      if (isStack) stackOnly += (end - start + 1);
      if (ranges < 24)
        printf("  $%02X:%04X-$%02X:%04X  (%d bytes)%s\n",
               (start >> 16) ? 0x7F : 0x7E, start & 0xFFFF,
               (end >> 16) ? 0x7F : 0x7E, end & 0xFFFF, end - start + 1,
               isStack ? "  [stack - expected]" : "");
      ranges++;
    } else i++;
  }
  int nonStack = total - stackOnly;
  printf("total diff bytes: %d (%d in stack region, %d elsewhere) in %d range(s)\n",
         total, stackOnly, nonStack, ranges);
  int ok = (nonStack == 0);
  printf("\n=== Boot check %s === (%d non-stack diffs)\n", ok ? "PASS" : "FAIL", nonStack);
  CtOracleDestroy(s);
  free(rom);
  return ok ? 0 : 1;
}
#endif

// Boot N frames in the oracle, then dump its CGRAM (512 bytes), the palette the game loaded, for
// assets/palettes.py to render.
int runDumpCgram(const char* romPath, int frames, const char* outPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < frames; f++) CtOracleRunFrame(s);
  FILE* fp = fopen(outPath, "wb");
  if (!fp) { printf("FAIL: cannot write '%s'\n", outPath); CtOracleDestroy(s); free(rom); return 5; }
  fwrite(s->ppu->cgram, CT_CGRAM_SIZE, 1, fp);
  fclose(fp);
  printf("wrote %d-byte CGRAM after %d frames -> %s\n", CT_CGRAM_SIZE, frames, outPath);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --aram [--from STATE] [--frames N] [--out FILE] [--at ADDR[+N]]: the audio observation surface. Prints
// the SPC700 core state, the four APU I/O ports (the command channel $2140-2143), an ARAM fingerprint and
// the DSP's live voice state (a correct upload with no key-ons is silence). Bank $C7 uploads the sound
// driver into ARAM over the IPL handshake (disasm/notes/apu_upload.md).
int runAramDump(const char* romPath, const char* statePath, int frames,
                       const char* outPath, const char* atSpec) {
  uint8_t* rom = NULL;
  Snes* s;
  if (statePath) {
    s = ctLoadStateOracle(romPath, statePath, &rom);
    if (!s) return 2;
  } else {
    int len = 0;
    rom = CtReadFile(romPath, &len);
    if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
    s = CtOracleCreate(rom, len, NULL);
    if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  }
  for (int f = 0; f < frames; f++) CtOracleRunFrame(s);

  Apu* apu = s->apu;
  const uint8_t* ar = apu->ram;
  int nz = 0; for (int i = 0; i < 0x10000; i++) if (ar[i]) nz++;
  printf("aram: src=%s frames=%d\n", statePath ? statePath : "(ROM boot)", frames);
  printf("aram: spc pc=%04X a=%02X x=%02X y=%02X sp=%02X %s  apuCycles=%u romReadable=%d\n",
         apu->spc->pc, apu->spc->a, apu->spc->x, apu->spc->y, apu->spc->sp,
         apu->spc->stopped ? "STOPPED" : "running", apu->cycles, (int)apu->romReadable);
  printf("aram: ports cpu->spc $2140-43 = %02X %02X %02X %02X | spc->cpu = %02X %02X %02X %02X\n",
         apu->inPorts[0], apu->inPorts[1], apu->inPorts[2], apu->inPorts[3],
         apu->outPorts[0], apu->outPorts[1], apu->outPorts[2], apu->outPorts[3]);
  printf("aram: fnv32=%08X nonzero=%d/65536 first16@0200=", fnv32(ar, 0x10000), nz);
  for (int i = 0; i < 16; i++) printf("%02X", ar[0x0200 + i]);
  printf("\n");

  Dsp* d = apu->dsp;
  int keyed = 0; for (int c = 0; c < 8; c++) if (d->channel[c].gain) keyed++;
  printf("aram: dsp mvol=%d/%d dir=$%04X evol=%d/%d flg=%02X voicesWithGain=%d\n",
         d->masterVolumeL, d->masterVolumeR, d->dirPage, d->echoVolumeL, d->echoVolumeR,
         d->ram[0x6C], keyed);
  for (int c = 0; c < 8; c++) {
    DspChannel* ch = &d->channel[c];
    printf("aram:  v%d srcn=%02X pitch=%04X gain=%04X adsrState=%d decodeOff=$%04X%s\n",
           c, ch->srcn, ch->pitch, ch->gain, ch->adsrState, ch->decodeOffset,
           ch->gain ? "  <-- SOUNDING" : "");
  }

  if (atSpec) {                                   // --at ADDR[+N]: hexdump an ARAM window
    unsigned a0 = 0, n = 16; const char* plus = strchr(atSpec, '+');
    a0 = (unsigned)strtoul(atSpec, NULL, 16);
    if (plus) n = (unsigned)strtoul(plus + 1, NULL, 0);
    if (n > 0x1000) n = 0x1000;
    for (unsigned i = 0; i < n; i += 16) {
      printf("aram: %04X ", (a0 + i) & 0xFFFF);
      for (unsigned k = 0; k < 16 && i + k < n; k++) printf("%02X", ar[(a0 + i + k) & 0xFFFF]);
      printf("\n");
    }
  }
  if (outPath) {
    FILE* fp = fopen(outPath, "wb");
    if (!fp) { printf("FAIL: cannot write '%s'\n", outPath); CtOracleDestroy(s); free(rom); return 5; }
    fwrite(ar, 0x10000, 1, fp);
    fclose(fp);
    printf("aram: wrote 65536-byte ARAM -> %s\n", outPath);
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}

// (--audiotest / --songdirs / --songload, the mixer and driver fuzzers, --sndassets / --sndtiming: harness_audio.c)

// Boot N frames, then dump the rendered framebuffer (512x480, 4 B/px, byte layout [pad,B,G,R]: R=+3, G=+2,
// B=+1) for assets/palettes.py to convert to PNG.
/* ROM-boot drive: HarnessDriveScript in harness_drive.c */
int runDumpFb(const char* romPath, int frames, int script, const char* outPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (script && HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  { const char* nav = getenv("DRIVE_NAV");   // post-script input drive "d:120,r:20,a:1,.." (u/d/l/r/a + frames)
    if (nav) { char buf[512]; size_t bn = strlen(nav); if (bn >= sizeof buf) bn = sizeof buf - 1;
      memcpy(buf, nav, bn); buf[bn] = 0;
      for (char* tok = strtok(buf, ","); tok; tok = strtok(NULL, ",")) {
        uint16_t btn = tok[0]=='u'?0x10:tok[0]=='d'?0x20:tok[0]=='l'?0x40:tok[0]=='r'?0x80:tok[0]=='a'?0x100:0;
        int fr = (tok[1]==':') ? atoi(tok+2) : 0;
        for (int f = 0; f < fr; f++) { s->input1->currentState = btn; CtOracleRunFrame(s); }
        s->input1->currentState = 0;
      } } }
  for (int f = 0; f < frames; f++) CtOracleRunFrame(s);
  size_t fbsize = 512 * 480 * 4;
  uint8_t* fb = (uint8_t*)malloc(fbsize);
  snes_setPixels(s, fb);
  FILE* fp = fopen(outPath, "wb");
  if (!fp) { printf("FAIL: cannot write '%s'\n", outPath); free(fb); CtOracleDestroy(s); free(rom); return 5; }
  fwrite(fb, fbsize, 1, fp);
  fclose(fp);
  { char wp[600]; snprintf(wp, sizeof wp, "%s.wram", outPath);
    FILE* wf = fopen(wp, "wb");
    if (wf) { fwrite(s->ram, 0x20000, 1, wf); fclose(wf); } }
  { const char* saveTo = getenv("PEEK_SAVE");
    if (saveTo) {
      StateHandler* sh = sh_init(true, NULL, 0);
      snes_handleState(s, sh);
      if (CtLakeStateSavePath(saveTo, sh->data, sh->offset) == 0)
        printf("fb: savestate (CTLS) -> %s (%d payload B)\n", saveTo, sh->offset);
      sh_free(sh);
    } }
  printf("wrote 512x480 [pad,B,G,R] framebuffer after %d frames -> %s\n", frames, outPath);
  free(fb); CtOracleDestroy(s); free(rom);
  return 0;
}

// Boot N frames, then dump the oracle's VRAM (64 KB), the loaded tile data.
int runDumpVram(const char* romPath, int frames, const char* outPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < frames; f++) CtOracleRunFrame(s);
  FILE* fp = fopen(outPath, "wb");
  if (!fp) { printf("FAIL: cannot write '%s'\n", outPath); CtOracleDestroy(s); free(rom); return 5; }
  fwrite(s->ppu->vram, CT_VRAM_SIZE, 1, fp);
  fclose(fp);
  printf("wrote %d-byte VRAM after %d frames -> %s\n", CT_VRAM_SIZE, frames, outPath);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// Boot N frames, then dump the oracle's global story flags ($7F0000-$7F0200, 0x200 bytes), the event bits
// the field scripts gate NPC placement on. The Python field engine seeds these (SceneEngine gmem) so a
// scene populates at a real game state.
int runDumpFlags(const char* romPath, int frames, const char* outPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < frames; f++) CtOracleRunFrame(s);
  const uint8_t* g = s->ram + 0x10000;          // WRAM bank $7F = $7F0000
  int nset = 0; for (int i = 0; i < 0x200; i++) if (g[i]) nset++;
  FILE* fp = fopen(outPath, "wb");
  if (!fp) { printf("FAIL: cannot write '%s'\n", outPath); CtOracleDestroy(s); free(rom); return 5; }
  fwrite(g, 0x200, 1, fp); fclose(fp);
  printf("wrote 0x200 global flags ($7F0000) after %d frames (%d non-zero bytes) -> %s\n", frames, nset, outPath);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// Drive the oracle with a button mash (Start to begin a new game, A to advance text, Down
// to walk) for N frames, then dump the global story flags ($7F0000). Self-contained way to
// reach a real in-game story state (vs. the boot/title state) without a user savestate.
int runPlayFlags(const char* romPath, int frames, const char* outPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < frames; f++) {
    int ph = (f / 8) % 4;                            // 8-frame phases: Start / A / Down / release
    // LakeSnes currentState is in serial order (bit0=B): Start=0x08, A=0x100, Down=0x20.
    uint16_t btn = ph == 0 ? 0x08 : ph == 1 ? 0x100 : ph == 2 ? 0x20 : 0x0000;
    s->input1->currentState = btn;
    CtOracleRunFrame(s);
  }
  const uint8_t* g = s->ram + 0x10000;
  int nset = 0; for (int i = 0; i < 0x200; i++) if (g[i]) nset++;
  if (outPath) { FILE* fp = fopen(outPath, "wb"); if (fp) { fwrite(g, 0x200, 1, fp); fclose(fp); } }
  printf("played %d frames (mashing): %d non-zero global flag bytes%s%s\n",
         frames, nset, outPath ? " -> " : "", outPath ? outPath : "");
  CtOracleDestroy(s); free(rom);
  return 0;
}

// (--checkstage1 / --checkprio / --checkstep / --porttick / --portrun / --verifyframe: harness_portrun.c)

#ifndef CT_ORACLE_ONLY   // (ct only: the slim oracle refuses these modes)
int runCheckOAM(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  int frames = 180, bad = 0, checked = 0, badframes = 0, shown = 0, totMy = 0, totOra = 0;
  for (int f = 0; f < frames; f++) {
    s->input1->currentState = (f & 8) ? 0x20 : 0;
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    uint8_t myMain[512] = { 0 }, myHigh[32] = { 0 }, wMain[512] = { 0 }, wHigh[32] = { 0 };
    CtBuildFieldOAM(r, myMain, myHigh, wMain, wHigh);   // the production port (src/render/oam.c)
    int fbad = 0;
    for (int b = 0; b < 512; b++) if (wMain[b]) { checked++; totMy++; if (myMain[b] != r[0x0700 + b]) { bad++; fbad++; } }
    for (int b = 0; b < 32; b++) if (wHigh[b]) { checked++; if (myHigh[b] != r[0x0900 + b]) { bad++; fbad++; } }
    for (int sp = 0; sp < 128; sp++) if (r[0x0700 + sp * 4 + 1] < 0xE0) totOra++;  // oracle visible OAM sprites
    if (fbad) badframes++;
    if (fbad && shown < 4) { shown++;
      for (int b = 0; b < 512; b++) if (wMain[b] && myMain[b] != r[0x0700 + b]) {
        printf("  frame %d main[$%03X]: mine=%02X oracle=%02X\n", f, 0x700 + b, myMain[b], r[0x0700 + b]); break; }
    }
  }
  printf("checkoam: %d bytes compared over %d frames -> %d mismatches in %d frames; coverage: built %d main OAM bytes vs %d oracle visible sprites\n",
         checked, frames, bad, badframes, totMy, totOra * 4);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}
#endif

#ifndef CT_ORACLE_ONLY   // (ct only: the slim oracle refuses these modes)
// --dumpoam: run N frames (optionally mashing), then dump the oracle's OAM in SNES layout (128 sprites x
// {X,Y,tile,attr} = 512 bytes, then the 32-byte high table) and the full WRAM to <out>.wram.
int runDumpOam(const char* romPath, int frames, int mash, int script, const char* outPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (script && HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }  // drive to gameplay
  for (int f = 0; f < frames; f++) {
    if (script) s->input1->currentState = (f & 8) ? 0x20 : 0;   // walk (Down) so the OAM rebuilds
    else if (mash) { int ph = (f / 8) % 4; s->input1->currentState = ph == 0 ? 0x08 : ph == 1 ? 0x100 : ph == 2 ? 0x20 : 0; }
    CtOracleRunFrame(s);
  }
  uint8_t oam[544];
  for (int w = 0; w < 256; w++) { oam[w * 2] = s->ppu->oam[w] & 0xff; oam[w * 2 + 1] = (uint8_t)(s->ppu->oam[w] >> 8); }
  memcpy(oam + 512, s->ppu->highOam, 32);
  int vis = 0; for (int i = 0; i < 128; i++) if (oam[i * 4 + 1] < 0xE0) vis++;   // Y on-screen-ish
  if (outPath) {
    FILE* fp = fopen(outPath, "wb"); if (fp) { fwrite(oam, 544, 1, fp); fclose(fp); }
    char wpath[600]; snprintf(wpath, sizeof wpath, "%s.wram", outPath);
    FILE* wf = fopen(wpath, "wb"); if (wf) { fwrite(s->ram, CT_WRAM_SIZE, 1, wf); fclose(wf); }
  }
  printf("dumpoam after %d frames%s: %d sprites with Y<0xE0 -> %s (+ .wram)\n",
         frames, mash ? " mashing" : "", vis, outPath ? outPath : "(none)");
  CtOracleDestroy(s); free(rom);
  return 0;
}
#endif

#ifndef CT_ORACLE_ONLY   // (ct only: the slim oracle refuses these modes)
// --findoam: mash to a field, log the CPU writes, and report which PCs write the watch region (default the
// shadow OAM buffer $7E0700-$7E091F), i.e. the OAM-build routines.
int runFindOam(const char* romPath, int frames, int mash, int script, uint32_t watchAddr, uint32_t watchLen) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (script && HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }  // drive to gameplay
  else for (int f = 0; f < frames; f++) {
    if (mash) { int ph = (f / 8) % 4; s->input1->currentState = ph == 0 ? 0x08 : ph == 1 ? 0x100 : ph == 2 ? 0x20 : 0; }
    CtOracleRunFrame(s);
  }
  CtOracleInstallWriteHook(s);
  CtWriteLogStart();
  for (int f = 0; f < 240; f++) {                   // log ~240 frames, walking all directions + A,
    int ph = (f / 16) % 6;                          // to force sprite motion / a scene transition
    s->input1->currentState = ph == 0 ? 0x20 : ph == 1 ? 0x80 : ph == 2 ? 0x10 : ph == 3 ? 0x40 : ph == 4 ? 0x100 : 0;
    CtOracleRunFrame(s);
  }
  CtWriteLogStop();
  const CtWrite* w = CtWriteLogData(); int n = CtWriteLogCount();
  struct { uint8_t bank; uint16_t pc; int count; } pcs[128]; int npc = 0, total = 0;
  for (int i = 0; i < n; i++) {
    // Map each write to its effective WRAM address: $7E/$7F direct, or the low-WRAM mirror
    // ($0000-$1FFF in banks $00-$3F / $80-$BF maps to $7E0000). Then filter to the watch range.
    uint32_t bk = w[i].adr >> 16, off = w[i].adr & 0xFFFF, wram = 0xFFFFFFFFu;
    if (bk == 0x7E) wram = 0x7E0000 + off;
    else if (bk == 0x7F) wram = 0x7F0000 + off;
    else if ((bk <= 0x3F || (bk >= 0x80 && bk <= 0xBF)) && off < 0x2000) wram = 0x7E0000 + off;
    if (wram < watchAddr || wram >= watchAddr + watchLen) continue;
    total++;
    int j = 0; for (; j < npc; j++) if (pcs[j].bank == w[i].bank && pcs[j].pc == w[i].pc) break;
    if (j < npc) pcs[j].count++;
    else if (npc < 128) { pcs[npc].bank = w[i].bank; pcs[npc].pc = w[i].pc; pcs[npc].count = 1; npc++; }
  }
  printf("findwrites $%06X+$%X (after %d frames%s): %d writes over 240 frames, %d to the region from %d PCs:\n",
         watchAddr, watchLen, frames, mash ? " mashing" : "", n, total, npc);
  for (int j = 0; j < npc; j++) printf("  writer PC %02X/%04X : %d writes\n", pcs[j].bank, pcs[j].pc, pcs[j].count);
  // OAM DMA source: track the DMA channel regs, and on each $420B (MDMAEN) trigger report any
  // enabled channel whose B-bus = $04 (OAMDATA). Catches the NMI's OAM DMA even when static.
  uint8_t bbad[8] = {0}, a1b[8] = {0}; uint16_t a1t[8] = {0};
  int rep = 0;
  for (int i = 0; i < n && rep < 8; i++) {
    uint32_t a = w[i].adr & 0xFFFF;
    if (a >= 0x4300 && a <= 0x437F) {
      int ch = (a >> 4) & 7, reg = a & 0xF;
      if (reg == 1) bbad[ch] = w[i].val;
      else if (reg == 2) a1t[ch] = (a1t[ch] & 0xFF00) | w[i].val;
      else if (reg == 3) a1t[ch] = (uint16_t)((a1t[ch] & 0x00FF) | (w[i].val << 8));
      else if (reg == 4) a1b[ch] = w[i].val;
    } else if (a == 0x420B && w[i].val) {
      for (int ch = 0; ch < 8; ch++)
        if ((w[i].val & (1 << ch)) && bbad[ch] == 0x04) {
          printf("  OAM DMA: ch%d B=$2104 source=$%02X%04X (set up at PC %02X/%04X)\n", ch, a1b[ch], a1t[ch], w[i].bank, w[i].pc);
          rep++;
        }
    }
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}
#endif

// --savestate: run N frames (optionally mashing to start and advance a new game), then save the oracle's full
// state (LakeSnes snes_handleState) to a resumable savestate file.
int runSaveState(const char* romPath, int frames, int mash, const char* outPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < frames; f++) {
    if (mash) { int ph = (f / 8) % 4; s->input1->currentState = ph == 0 ? 0x08 : ph == 1 ? 0x100 : ph == 2 ? 0x20 : 0; }  // Start/A/Down (serial-order bits)
    CtOracleRunFrame(s);
  }
  StateHandler* sh = sh_init(true, NULL, 0);
  snes_handleState(s, sh);
  if (CtLakeStateSavePath(outPath, sh->data, sh->offset) != 0) {
    printf("FAIL: cannot write savestate '%s'\n", outPath);
    sh_free(sh); CtOracleDestroy(s); free(rom);
    return 5;
  }
  const uint8_t* g = s->ram + 0x10000; int nset = 0; for (int i = 0; i < 0x200; i++) if (g[i]) nset++;
  printf("saved %d-byte CTLS savestate (payload %d) after %d frames%s (%d flag bytes set) -> %s\n",
         sh->offset + CT_LAKE_HDR_SIZE, sh->offset, frames, mash ? " mashing" : "", nset, outPath);
  sh_free(sh); CtOracleDestroy(s); free(rom);
  return 0;
}

// --loadstate: load a savestate into the oracle and dump its global story flags ($7F0000).
int runLoadState(const char* romPath, const char* statePath, const char* flagsOut) {
  int len = 0, slen = 0, fmt = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  uint8_t* sdata = NULL;
  if (CtLakeStateLoadPath(statePath, &sdata, &slen, &fmt) != 0) {
    printf("FAIL: cannot load savestate '%s'\n", statePath); free(rom); return 2;
  }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); free(sdata); return 3; }
  StateHandler* sh = sh_init(false, sdata, slen);
  snes_handleState(s, sh);                            // restore the saved state
  sh_free(sh);
  const uint8_t* g = s->ram + 0x10000; int nset = 0; for (int i = 0; i < 0x200; i++) if (g[i]) nset++;
  if (flagsOut) { FILE* fp = fopen(flagsOut, "wb"); if (fp) { fwrite(g, 0x200, 1, fp); fclose(fp); } }
  printf("loaded savestate '%s' (%s, payload %d B): %d flag bytes set%s%s\n",
         statePath, fmt == CT_LAKE_FMT_WRAPPED ? "CTLS" : "legacy", slen, nset,
         flagsOut ? " -> " : "", flagsOut ? flagsOut : "");
  CtOracleDestroy(s); free(rom); free(sdata);
  return 0;
}

// One pass of the lead-slot search: hold bPlus then bMinus and score each actor table offset ($1800/$1880 + off,
// even offsets, 64 objects) whose position on axis `tbl` follows the d-pad.
static int ctLeadPass(Snes* s, int tbl, uint16_t bPlus, uint16_t bMinus) {
  const uint8_t* r = s->ram;
  int v0[64], v1[64];
  for (int f = 0; f < 24; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }   // release + settle
  for (int i = 0; i < 64; i++) v0[i] = r[tbl + i * 2] | (r[tbl + 1 + i * 2] << 8);
  for (int f = 0; f < 40; f++) { s->input1->currentState = bPlus; CtOracleRunFrame(s); }
  for (int i = 0; i < 64; i++) v1[i] = r[tbl + i * 2] | (r[tbl + 1 + i * 2] << 8);
  for (int f = 0; f < 24; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }   // release + settle
  for (int f = 0; f < 40; f++) { s->input1->currentState = bMinus; CtOracleRunFrame(s); }
  // A wall can block either direction flush, so accept a slot that responds with the right sign in at least
  // one phase and never moves against the held button; score = total response.
  int best = -1, bestScore = 0;
  for (int i = 0; i < 64; i++) {
    int v2 = r[tbl + i * 2] | (r[tbl + 1 + i * 2] << 8);
    int dA = v1[i] - v0[i], dB = v2 - v1[i];
    int okA = dA > 64, okB = dB < -64;
    int badA = dA < -16, badB = dB > 16;          // moved against the held button: not the player
    if ((okA || okB) && !badA && !badB) {
      int score = (dA > 0 ? dA : -dA) + (dB > 0 ? dB : -dB);
      if (score > bestScore) { bestScore = score; best = i * 2; }
    }
  }
  return best;
}

// Find the input-driven lead actor slot: tries Down/Up on Y, then Right/Left on X (a wall can block one axis).
// Scene loads reassign slots, so this runs at start and after every scene change.
int ctFindLeadSlot(Snes* s) {
  int best = ctLeadPass(s, 0x1880, 0x20, 0x10);            // Y: Down then Up
  if (best < 0) best = ctLeadPass(s, 0x1800, 0x80, 0x40);  // X: Right then Left
  return best;   // byte offset into the actor tables, or -1
}

// Load a LakeSnes savestate into a fresh oracle. Returns NULL on failure.
// Accepts CTLS-wrapped (CRC-checked) or legacy raw handleState streams.
Snes* ctLoadStateOracle(const char* romPath, const char* statePath, uint8_t** romOut) {
  int len = 0, slen = 0, fmt = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return NULL; }
  // `boot` in place of a state: power-on (as --xlatentries boot), so every mode that loads a state (--peek,
  // --monitor, --hookpc, --cputrace) can follow a byte from the reset vector.
  if (!strcmp(statePath, "boot")) {
    Snes* sb = CtOracleCreate(rom, len, NULL);
    if (!sb) { printf("FAIL: oracle load failed\n"); free(rom); return NULL; }
    ctPokeWram(sb, getenv("PEEK_POKE"));
    *romOut = rom;
    return sb;
  }
  uint8_t* sdata = NULL;
  if (CtLakeStateLoadPath(statePath, &sdata, &slen, &fmt) != 0) {
    printf("FAIL: cannot load savestate '%s'\n", statePath); free(rom); return NULL;
  }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); free(sdata); return NULL; }
  StateHandler* sh = sh_init(false, sdata, slen);
  snes_handleState(s, sh);
  sh_free(sh); free(sdata);
  // PEEK_POKE="ADDR=HH,...": WRAM bytes set on the loaded state before any mode runs it (--pokewram's grammar),
  // e.g. a party on 1 HP for a defeat.
  ctPokeWram(s, getenv("PEEK_POKE"));
  CtOracleFrameCountReset();                                   // PEEK_POKE_AT counts from here
  *romOut = rom;
  return s;
}

// (--serve / --peek and PEEK_APUTRACE, --hdma: harness_serve.c)

// --cgramseq: boot `start` frames, then dump CGRAM once per frame for `count` frames (prefix0.bin, prefix1.bin,
// ...), to capture palette animation.
int runDumpCgramSeq(const char* romPath, int start, int count, const char* prefix) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < start; f++) CtOracleRunFrame(s);
  char path[512];
  for (int i = 0; i < count; i++) {
    snprintf(path, sizeof(path), "%s%d.bin", prefix, i);
    FILE* fp = fopen(path, "wb");
    if (fp) { fwrite(s->ppu->cgram, CT_CGRAM_SIZE, 1, fp); fclose(fp); }
    CtOracleRunFrame(s);
  }
  printf("wrote %d CGRAM snapshots (frames %d..%d) -> %s0..%d.bin\n",
         count, start, start + count - 1, prefix, count - 1);
  CtOracleDestroy(s); free(rom);
  return 0;
}


