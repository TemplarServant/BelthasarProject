// The oracle server and HDMA probe: --serve / --peek (with PEEK_APUTRACE, the sound handshake from both processors'
// sides) and --hdma. Moved out of main.c (docs/ROADMAP.md D8), unchanged. ct and ct_oracle.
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
#include "main_args.h"
#include "audio.h"
#include "statehandler.h"
#include "harness_serve.h"

// PEEK_APUTRACE=<from>:<to> (--peek): the sound handshake from both processors' sides over that window of peek
// frames: every CPU store to $2140-$2143 with the beam; on the SPC every store to port 0 ($F4, the echo) and the
// first read of each new value on $2140, with the SPC's PC and cycle count; and the APU's cycle count at each
// frame's end (an SPC event's place in the frame is (cycles - previous end) / 17088 * 262).
static Snes* g_patSnes = NULL; static int g_patOn = 0, g_patFrame = 0; static uint8_t g_patLastSeen = 0xFF;
static long g_patReads = 0;
static CpuWriteHandler g_patCpuW = NULL; static SpcReadHandler g_patSpcR = NULL; static SpcWriteHandler g_patSpcW = NULL;
static void patCpuWrite(void* mem, uint32_t adr, uint8_t val) {
  Snes* s = (Snes*)mem; uint16_t a = adr & 0xFFFF; uint8_t b = adr >> 16;
  g_patCpuW(mem, adr, val);
  if (g_patOn && (b < 0x40 || (b >= 0x80 && b < 0xC0)) && a >= 0x2140 && a <= 0x2143)
    printf("  aputrace f%d CPU $%04X = %02X at %02X/%04X v=%d h=%d apuc=%u\n", g_patFrame, a, val, s->cpu->k, s->cpu->pc,
           s->vPos, s->hPos, s->apu->cycles);
}
static uint8_t patSpcRead(void* mem, uint16_t adr) {
  Apu* apu = (Apu*)mem; uint16_t pc = apu->spc->pc;
  uint8_t v = g_patSpcR(mem, adr);
  if (g_patOn && adr == 0xF4) { g_patReads++;
    if (v != g_patLastSeen) { g_patLastSeen = v; printf("  aputrace f%d SPC reads $F4 = %02X at pc %04X apuc=%u\n", g_patFrame, v, pc, apu->cycles); } }
  return v;
}
static void patSpcWrite(void* mem, uint16_t adr, uint8_t val) {
  Apu* apu = (Apu*)mem; uint16_t pc = apu->spc->pc;
  g_patSpcW(mem, adr, val);
  if (g_patOn && (adr == 0xF4 || adr == 0xF5))       // port 0 (the echo) and port 1 (CD/0432's `LDA $002141`)
    printf("  aputrace f%d SPC $%02X := %02X at pc %04X apuc=%u\n", g_patFrame, adr, val, pc, apu->cycles);
}

// --peek: load a savestate, run a button script ("hexbtn:frames,..." or N frames of `btn` + optional N2 of
// `btn2`), dump the framebuffer and key field/overworld vars. PEEK_* options: docs/DEBUG_SURFACE.md.
int ctWramOff(uint32_t addr);   // fwd (PEEK_WRITEWATCH; harness_util.h)
int runPeek(const char* romPath, const char* statePath, int frames, uint16_t btn,
                   int frames2, uint16_t btn2, const char* script, const char* outPath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  // The button script is streamed token by token (ctBtnNext), with no fixed phase cap.
  int f = 0, lastLoc = -1;
  CtBtnScript bs = { script };
  uint16_t phBtn = 0; int phN = 0, fbPhase = 0;
  const uint16_t fbBtn[2] = { btn, btn2 }; const int fbN[2] = { frames, frames2 };
  for (;;) {
    if (script) { if (!ctBtnNext(&bs, &phBtn, &phN)) break; }
    else        { if (fbPhase >= 2) break; phBtn = fbBtn[fbPhase]; phN = fbN[fbPhase]; fbPhase++; }
    for (int k = 0; k < phN; k++) {
      s->input1->currentState = phBtn;
      // PEEK_WRITEWATCH=<hexaddr>:<len>: every CPU write into that $7E range during the run, with frame and writer.
      static const char* pww = (const char*)1; static unsigned pwwA = 0, pwwN = 0;
      if (pww == (const char*)1) { pww = getenv("PEEK_WRITEWATCH"); if (pww) { char* e; pwwA = (unsigned)strtoul(pww, &e, 16); pwwN = (*e == ':') ? (unsigned)strtoul(e + 1, NULL, 16) : 1; CtOracleInstallWriteHook(s); } }
      if (pww) CtWriteLogStart();
      { static int patFrom = -2, patTo = -1;
        if (patFrom == -2) { const char* e = getenv("PEEK_APUTRACE"); patFrom = -1;
          if (e && sscanf(e, "%d:%d", &patFrom, &patTo) == 2) {
            g_patSnes = s; g_patCpuW = s->cpu->write; s->cpu->write = patCpuWrite;
            g_patSpcR = s->apu->spc->read; s->apu->spc->read = patSpcRead;
            g_patSpcW = s->apu->spc->write; s->apu->spc->write = patSpcWrite; } else patFrom = -1; }
        g_patFrame = f + 1; g_patOn = (patFrom >= 0 && f + 1 >= patFrom && f + 1 <= patTo); g_patReads = 0; }
      // PEEK_LINES=<file>: every frame's lines as the PPU drew them (tools/fight_lines_cmp.py): u32 frame, then 224 records of
      // eleven u16 -- BG1 h, v, BG2 h, v; the row the mosaic shows; the fixed colour; CGWSEL | CGADSUB << 8; TM | TS << 8; 0; BG3 h, v.
      static FILE* pln = (FILE*)1;
      if (pln == (FILE*)1) { const char* pp = getenv("PEEK_LINES"); pln = (pp && *pp) ? fopen(pp, "wb") : NULL; }
      { extern int g_ppuMainPixOn; if (pln) g_ppuMainPixOn = 1; }
      CtOracleRunFrame(s);
      if (pln) {
        extern uint8_t g_ppuLineCgwsel[240], g_ppuLineCgadsub[240], g_ppuLineTm[240], g_ppuLineTs[240];
        extern uint16_t g_ppuLineFix[240], g_ppuLineBg[240][6]; extern int16_t g_ppuLineMos[240];
        uint16_t rec[224][11]; const uint32_t n = (uint32_t)(f + 1);
        for (int l = 0; l < 224; l++) {
          memcpy(rec[l], g_ppuLineBg[l], 8); rec[l][4] = (uint16_t)g_ppuLineMos[l]; rec[l][5] = g_ppuLineFix[l];
          rec[l][6] = (uint16_t)(g_ppuLineCgwsel[l] | (g_ppuLineCgadsub[l] << 8)); rec[l][7] = (uint16_t)(g_ppuLineTm[l] | (g_ppuLineTs[l] << 8)); rec[l][8] = 0;
          rec[l][9] = g_ppuLineBg[l][4]; rec[l][10] = g_ppuLineBg[l][5];
        }
        fwrite(&n, 4, 1, pln); fwrite(rec, sizeof rec, 1, pln);
      }
      if (g_patOn) { static int ab = -2; if (ab == -2) { const char* e = getenv("PEEK_ARAMBYTE"); ab = (e && *e) ? (int)strtol(e, NULL, 16) & 0xFFFF : -1; }
        printf("  aputrace f%d END apuc=%u v=%d h=%d spcF4reads=%ld spcpc=%04X", f + 1, s->apu->cycles, s->vPos, s->hPos,
               g_patReads, s->apu->spc->pc);
        if (ab >= 0) printf(" aram[%04X]=%02X", ab, s->apu->ram[ab]);   // PEEK_ARAMBYTE=<hex>: one ARAM byte at the frame's end
        printf("\n"); }
      // PEEK_PCM=<path>: the S-DSP's output per frame, the 534 stereo samples (32040 Hz, int16 L,R) the LakeSnes
      // reference hands its audio device; Belthasar's CT_AUDIO_PCM is the same stream.
      { static FILE* pcm = (FILE*)1;
        if (pcm == (FILE*)1) { const char* pp = getenv("PEEK_PCM"); pcm = (pp && *pp) ? fopen(pp, "wb") : NULL; }
        if (pcm) { int16_t sb[534 * 2]; dsp_getSamples(s->apu->dsp, sb, 534); fwrite(sb, sizeof sb, 1, pcm); fflush(pcm); } }
      // PEEK_THUMBS=<path> (+ PEEK_THUMBS_EVERY=n, default 2): a 128x112 RGB thumbnail of every n-th frame, appended
      // as [u32 frame][u16 $0100][128*112*3]: the 224 visible scanlines (8 overscan lines skipped), each 4x4 block of
      // the 512x480 buffer averaged. Belthasar's CT_SHOTS_THUMBS writes the same records (tools/attract_survey.py).
      { static FILE* th = (FILE*)1; static int thn = 2; static uint8_t* thfb = NULL;
        if (th == (FILE*)1) { const char* tp = getenv("PEEK_THUMBS"); th = (tp && *tp) ? fopen(tp, "wb") : NULL;
                              if (getenv("PEEK_THUMBS_EVERY")) thn = atoi(getenv("PEEK_THUMBS_EVERY"));
                              if (thn < 1) thn = 1; if (th) thfb = (uint8_t*)malloc(512 * 480 * 4); }
        if (th && thfb && ((f + 1) % thn) == 0) {
          snes_setPixels(s, thfb);
          uint8_t rec[6 + 128 * 112 * 3]; uint32_t fr = (uint32_t)(f + 1); uint16_t lc = (uint16_t)(r[0x0100] | (r[0x0101] << 8));
          memcpy(rec, &fr, 4); memcpy(rec + 4, &lc, 2);
          for (int ty = 0; ty < 112; ty++) for (int tx = 0; tx < 128; tx++) {
            int sum[3] = { 0, 0, 0 };
            for (int dy = 0; dy < 4; dy++) for (int dx = 0; dx < 4; dx++) {
              const uint8_t* px = thfb + ((16 + ty * 4 + dy) * 512 + tx * 4 + dx) * 4;   // [pad,B,G,R]
              sum[0] += px[3]; sum[1] += px[2]; sum[2] += px[1];
            }
            uint8_t* o = rec + 6 + (ty * 128 + tx) * 3;
            o[0] = (uint8_t)(sum[0] / 16); o[1] = (uint8_t)(sum[1] / 16); o[2] = (uint8_t)(sum[2] / 16);
          }
          fwrite(rec, sizeof rec, 1, th);
        } }
      // PEEK_HASHES=<path>: every frame's whole picture as `f<n> 256x224 <FNV-1a> <$0100>`, the RGB of the 224 visible lines -- the
      // hash Belthasar's CT_UPSHOTS writes of its own at scale 1 (tools/demo_exact.py compares the two, picture by picture).
      { static FILE* hf = (FILE*)1; static uint8_t* hfb = NULL;
        if (hf == (FILE*)1) { const char* hp = getenv("PEEK_HASHES"); hf = (hp && *hp) ? fopen(hp, "w") : NULL;
                              if (hf) hfb = (uint8_t*)malloc(512 * 480 * 4); }
        if (hf && hfb) {
          snes_setPixels(s, hfb);
          uint32_t hash = 2166136261u;
          for (int y = 0; y < 224; y++) for (int x = 0; x < 256; x++) {
            const uint8_t* px = hfb + ((16 + y * 2) * 512 + x * 2) * 4;            // [pad,B,G,R]
            for (int c = 3; c >= 1; c--) hash = (hash ^ px[c]) * 16777619u;
          }
          fprintf(hf, "f%d 256x224 %08X %03X\n", f + 1, hash, (r[0x0100] | (r[0x0101] << 8)) & 0x1FF); fflush(hf);
        } }
      if (pww) { CtWriteLogStop(); const CtWrite* lg = CtWriteLogData(); int ln = CtWriteLogCount();
        for (int i = 0; i < ln; i++) { int wo = ctWramOff(lg[i].adr); if (wo < 0 || (unsigned)wo < pwwA || (unsigned)wo >= pwwA + pwwN) continue;
          printf("  writewatch f%d $%04X = %02X by %02X/%04X\n", f + 1, wo, lg[i].val, lg[i].bank, lg[i].pc); } }
      f++;
      // PEEK_SHOTS=<prefix> + PEEK_SHOTS_AT=<n,n,...>: after the n-th frame, the dump a `--peek` of n frames writes
      // (<prefix>_f<n>.raw, the 512x480 [pad,B,G,R] buffer; with PEEK_SHOTS_SIDECARS=1 also .wram/.vram/.oam), so one
      // run replaces a --peek per frame (tools/ctlib/peekshots.py).
      { static int shN = -1; static int* shAt = NULL; static const char* shPre = NULL; static int shSide = 0;
        if (shN < 0) { shN = 0; shPre = getenv("PEEK_SHOTS"); const char* at = getenv("PEEK_SHOTS_AT");
                       shSide = getenv("PEEK_SHOTS_SIDECARS") && atoi(getenv("PEEK_SHOTS_SIDECARS"));
          if (shPre && *shPre && at) { int cap = 1; for (const char* p = at; *p; p++) cap += (*p == ',');
            shAt = (int*)malloc(sizeof(int) * cap);
            for (const char* p = at; *p; ) { char* e; long v = strtol(p, &e, 10); if (e == p) break; shAt[shN++] = (int)v; p = (*e == ',') ? e + 1 : e; } } }
        for (int i = 0; i < shN; i++) {
          if (shAt[i] != f) continue;
          char sp[600]; uint8_t* sfb = (uint8_t*)malloc(512 * 480 * 4); snes_setPixels(s, sfb);
          snprintf(sp, sizeof sp, "%s_f%d.raw", shPre, f);
          FILE* sf = fopen(sp, "wb"); if (sf) { fwrite(sfb, 512 * 480 * 4, 1, sf); fclose(sf); } free(sfb);
          if (shSide) {
            snprintf(sp, sizeof sp, "%s_f%d.raw.wram", shPre, f);
            sf = fopen(sp, "wb"); if (sf) { fwrite(s->ram, 0x20000, 1, sf); fclose(sf); }
            snprintf(sp, sizeof sp, "%s_f%d.raw.vram", shPre, f);
            sf = fopen(sp, "wb"); if (sf) { fwrite(s->ppu->vram, CT_VRAM_SIZE, 1, sf); fclose(sf); }
            snprintf(sp, sizeof sp, "%s_f%d.raw.oam", shPre, f);
            sf = fopen(sp, "wb");
            if (sf) { fwrite(s->ppu->oam, 2, 512, sf); fwrite(s->ppu->highOam, 1, 32, sf); fwrite(s->ppu->cgram, 2, 256, sf); fclose(sf); }
          }
          break;
        } }
      int loc = r[0x0100] | (r[0x0101] << 8);
      if (f % 30 == 0 || loc != lastLoc)
        printf("  f%-4d loc=%03X owpos=(%d,%d) $0105=%03X $0107=%02X $0108=%02X $0282=%02X $1B32=%04X\n", f,
               loc, r[0x0D84] | (r[0x0D85] << 8), r[0x0D88] | (r[0x0D89] << 8),
               r[0x0105] | (r[0x0106] << 8), r[0x0107], r[0x0108], r[0x0282], r[0x1B32] | (r[0x1B33] << 8));
      if (loc != lastLoc && lastLoc >= 0) printf("  >>> location change %03X -> %03X at frame %d\n", lastLoc, loc, f);
      lastLoc = loc;
    }
  }
  // `f` is the number of frames driven, not the `--frames` argument.
  printf("peek f%d: loc=%03X $0138=%02X $0162=%02X $011F=%02X storyline=%02X\n", f,
         r[0x0100] | (r[0x0101] << 8), r[0x0138], r[0x0162], r[0x011F], r[0x10000]);
  for (int i = 0; i < 16; i++) {
    int x = (r[0x1800 + i * 2] | (r[0x1801 + i * 2] << 8)), y = (r[0x1880 + i * 2] | (r[0x1881 + i * 2] << 8));
    if (x != 0xFF00 && (x || y)) printf("  idx%02X raw=(%04X,%04X) px=(%d,%d)\n", i * 2, x, y, x >> 4, y >> 4);
  }
  const char* saveTo = getenv("PEEK_SAVE");
  if (saveTo) {
    StateHandler* sh = sh_init(true, NULL, 0);
    snes_handleState(s, sh);
    if (CtLakeStateSavePath(saveTo, sh->data, sh->offset) == 0)
      printf("peek: savestate (CTLS) -> %s (%d payload B)\n", saveTo, sh->offset);
    sh_free(sh);
  }
  // PEEK_ISOBG=N: render one more frame with only BG/OBJ layer N composited (its per-scanline gradient and
  // color math intact); e.g. PEEK_ISOBG=1 grabs the menu window background (BG2) with no content layer.
  { const char* iso = getenv("PEEK_ISOBG");
    if (iso) { extern int g_ppuIsoBg; g_ppuIsoBg = atoi(iso); CtOracleRunFrame(s); printf("peek: isolated BG%d\n", g_ppuIsoBg + 1); } }
  size_t fbsize = 512 * 480 * 4;
  uint8_t* fb = (uint8_t*)malloc(fbsize);
  snes_setPixels(s, fb);
  FILE* fp = fopen(outPath, "wb");
  if (fp) { fwrite(fb, fbsize, 1, fp); fclose(fp); printf("peek: fb -> %s\n", outPath); }
  free(fb);
  char path[600];
  snprintf(path, sizeof(path), "%s.wram", outPath);
  fp = fopen(path, "wb"); if (fp) { fwrite(s->ram, 0x20000, 1, fp); fclose(fp); }
  snprintf(path, sizeof(path), "%s.vram", outPath);
  fp = fopen(path, "wb"); if (fp) { fwrite(s->ppu->vram, CT_VRAM_SIZE, 1, fp); fclose(fp); }
  snprintf(path, sizeof(path), "%s.oam", outPath);
  fp = fopen(path, "wb");
  if (fp) { fwrite(s->ppu->oam, 2, 512, fp); fwrite(s->ppu->highOam, 1, 32, fp);
            fwrite(s->ppu->cgram, 2, 256, fp); fclose(fp); }
  { const char* ap = getenv("PEEK_ARAM");                    // PEEK_ARAM=<path>: the SPC's 64 KB RAM too
    if (ap && *ap) { fp = fopen(ap, "wb"); if (fp) { fwrite(s->apu->ram, 1, 0x10000, fp); fclose(fp); } }
    printf("peek: dsp mvol=%d,%d", s->apu->dsp->masterVolumeL, s->apu->dsp->masterVolumeR);
    for (int c = 0; c < 8; c++) printf(" ch%d g=%d v=%d,%d", c, s->apu->dsp->channel[c].gain, s->apu->dsp->channel[c].volumeL, s->apu->dsp->channel[c].volumeR);
    printf("\n"); }
  printf("peek: +.wram +.vram +.oam\n");
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --serve <state>: the oracle kept in one process, driven by lines on stdin -- the authoring tools' session
// (tools/ctlib/oracle_session.py). A state reloaded at a --peek end does not resume like the run that never stopped
// (the rule's statics are not in the savestate: snes.c snes_ruleStateSave), so a pad played in pieces of separate
// --peek runs parts from the one run `playthrough.py play` makes; here nothing is reloaded between pieces, and a
// snapshot keeps the rule's statics with the machine. Each command answers one line, `ok ...` or `err ...`:
//   run <btnscript>     the frames, as --peek plays them (the pad held for each token's frames) -> `ok <frames> <loc>`
//   wram <path>         the 128 KB WRAM (banks 7E-7F) into the file
//   fb <path>           the 512x480 [pad,B,G,R] framebuffer, and <path>.wram (as --peek's out)
//   save <path>         the machine as a CTLS state (as PEEK_SAVE; the rule's statics are not in it)
//   snap <name>         the machine and the rule's statics, kept in memory under that name
//   restore <name>      back to that snapshot      drop <name>    forget it      quit
#define CT_SERVE_SNAPS 64
int runServe(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) { printf("err cannot load %s\n", statePath); fflush(stdout); return 2; }
  struct { char name[64]; uint8_t* m; int mn; uint8_t* r; } snap[CT_SERVE_SNAPS];
  memset(snap, 0, sizeof snap);
  printf("ok serve %s\n", statePath); fflush(stdout);
  static char line[1 << 20];
  while (fgets(line, sizeof line, stdin)) {
    size_t n = strlen(line);
    while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
    char* arg = strchr(line, ' ');
    if (arg) *arg++ = 0; else arg = line + n;
    const uint8_t* r = s->ram;
    if (!strcmp(line, "run")) {
      CtBtnScript bs = { arg }; uint16_t b; int k, f = 0;
      while (ctBtnNext(&bs, &b, &k))
        for (int i = 0; i < k; i++, f++) { s->input1->currentState = b; CtOracleRunFrame(s); }
      printf("ok %d %03X\n", f, (r[0x0100] | (r[0x0101] << 8)) & 0x1FF);
    } else if (!strcmp(line, "wram") || !strcmp(line, "fb")) {
      char path[1100]; FILE* fp;
      if (!strcmp(line, "fb")) {
        uint8_t* fb = (uint8_t*) malloc(512 * 480 * 4); snes_setPixels(s, fb);
        fp = fopen(arg, "wb"); if (fp) { fwrite(fb, 512 * 480 * 4, 1, fp); fclose(fp); }
        free(fb); snprintf(path, sizeof path, "%s.wram", arg);
      } else snprintf(path, sizeof path, "%s", arg);
      fp = fopen(path, "wb");
      if (fp) { fwrite(s->ram, 0x20000, 1, fp); fclose(fp); printf("ok\n"); } else printf("err cannot write %s\n", path);
    } else if (!strcmp(line, "save")) {
      StateHandler* sh = sh_init(true, NULL, 0);
      snes_handleState(s, sh);
      printf(CtLakeStateSavePath(arg, sh->data, sh->offset) == 0 ? "ok\n" : "err cannot write\n");
      sh_free(sh);
    } else if (!strcmp(line, "snap") || !strcmp(line, "restore") || !strcmp(line, "drop")) {
      int i, fr = -1;
      for (i = 0; i < CT_SERVE_SNAPS; i++) {
        if (snap[i].m && !strcmp(snap[i].name, arg)) break;
        if (!snap[i].m && fr < 0) fr = i;
      }
      if (!strcmp(line, "snap")) {
        if (i == CT_SERVE_SNAPS) i = fr;
        if (i < 0) { printf("err no free snapshot\n"); fflush(stdout); continue; }
        free(snap[i].m); free(snap[i].r);
        snprintf(snap[i].name, sizeof snap[i].name, "%s", arg);
        snap[i].mn = snes_saveState(s, NULL); snap[i].m = (uint8_t*) malloc(snap[i].mn); snes_saveState(s, snap[i].m);
        snap[i].r = (uint8_t*) malloc(snes_ruleStateSize()); snes_ruleStateSave(snap[i].r);
        printf("ok\n");
      } else if (i == CT_SERVE_SNAPS) printf("err no snapshot %s\n", arg);
      else if (!strcmp(line, "restore")) {
        snes_loadState(s, snap[i].m, snap[i].mn);       // the machine, then the rule's statics over lfRestoredMarks'
        snes_ruleStateLoad(snap[i].r);
        printf("ok\n");
      } else { free(snap[i].m); free(snap[i].r); snap[i].m = snap[i].r = NULL; printf("ok\n"); }
    } else if (!strcmp(line, "quit")) { printf("ok\n"); fflush(stdout); break; }
    else printf("err unknown command %s\n", line);
    fflush(stdout);
  }
  for (int i = 0; i < CT_SERVE_SNAPS; i++) { free(snap[i].m); free(snap[i].r); }
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --hdma: dump the active HDMA channels of a loaded state and decode each table into its per-scanline writes
// (the overworld's COLDATA ocean gradient, window/brightness ramps). Per channel: the $21xx target, transfer
// mode, direct/indirect, the table address, then the decoded (lineCount, repeat, bytes) entries with a running
// scanline count. $2132 (COLDATA) channels also decode each byte's B/G/R enables and 5-bit intensity.
int runHdmaProbe(const char* romPath, const char* statePath, const char* btnScript) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  if (btnScript) {
    CtBtnScript bs = { btnScript }; uint16_t b; int n;
    while (ctBtnNext(&bs, &b, &n))
      for (int f = 0; f < n; f++) { s->input1->currentState = b; CtOracleRunFrame(s); }
  } else CtOracleRunFrame(s);
  static const int UNITS[8] = { 1, 2, 2, 4, 4, 4, 2, 4 };     // bytes per HDMA transfer, by mode
  // The colour-math state first: if no HDMA channel drives $2132, the fixed colour is a static register.
  printf("colormath: cgadsub=%02X (half=%d sub=%d | bg1=%d bg2=%d bg3=%d bg4=%d obj=%d bd=%d)"
         " cgwsel=%02X fixed=(%d,%d,%d)\n",
         (s->ppu->halfColor ? 0x40 : 0) | (s->ppu->subtractColor ? 0x80 : 0)
           | (s->ppu->mathEnabled[0] ? 1 : 0) | (s->ppu->mathEnabled[1] ? 2 : 0)
           | (s->ppu->mathEnabled[2] ? 4 : 0) | (s->ppu->mathEnabled[3] ? 8 : 0)
           | (s->ppu->mathEnabled[4] ? 0x10 : 0) | (s->ppu->mathEnabled[5] ? 0x20 : 0),
         s->ppu->halfColor, s->ppu->subtractColor,
         s->ppu->mathEnabled[0], s->ppu->mathEnabled[1], s->ppu->mathEnabled[2],
         s->ppu->mathEnabled[3], s->ppu->mathEnabled[4], s->ppu->mathEnabled[5],
         (s->ppu->addSubscreen ? 2 : 0) | (s->ppu->preventMathMode & 3),
         s->ppu->fixedColorR, s->ppu->fixedColorG, s->ppu->fixedColorB);
  for (int ch = 0; ch < 8; ch++) {
    DmaChannel* c = &s->dma->channel[ch];
    printf("  ch%d: hdmaActive=%d dmaActive=%d bAdr=$21%02X mode=%d ind=%d table=%02X:%04X\n",
           ch, c->hdmaActive, c->dmaActive, c->bAdr, c->mode, c->indirect, c->aBank, c->aAdr);
  }
  int any = 0;
  for (int ch = 0; ch < 8; ch++) {
    DmaChannel* c = &s->dma->channel[ch];
    if (!c->hdmaActive) continue;
    any = 1;
    printf("hdma ch%d: $21%02X mode=%d %s table=%02X:%04X indBank=%02X rep=%d term=%d\n",
           ch, c->bAdr, c->mode, c->indirect ? "INDIRECT" : "direct", c->aBank, c->tableAdr,
           c->indBank, c->repCount, c->terminated);
    // Walk the table from its programmed start ($43x2/3 = aAdr, which the per-frame HDMA init reloads into
    // tableAdr): a line-count byte (bit 7 = repeat, bits 0-6 = count), then the data, inline for direct or a
    // 16-bit pointer into indBank for indirect. 0x00 ends the table.
    uint32_t tp = ((uint32_t)c->aBank << 16) | c->aAdr;
    int line = 0, entries = 0;
    while (entries < 64) {
      uint8_t lc = snes_read(s, tp++); if (!lc) break;
      int rep = (lc & 0x80) ? 1 : 0, cnt = lc & 0x7F;
      uint32_t src;
      if (c->indirect) { uint16_t p = (uint16_t)(snes_read(s, tp) | (snes_read(s, tp + 1) << 8));
                         tp += 2; src = ((uint32_t)c->indBank << 16) | p; }
      else { src = tp; tp += (uint32_t)UNITS[c->mode] * (rep ? cnt : 1); }
      printf("    line %3d..%3d  %s x%-3d :", line, line + cnt - 1, rep ? "rep " : "hold", cnt);
      int show = rep ? cnt : 1;
      for (int k = 0; k < show && k < 8; k++)
        for (int u = 0; u < UNITS[c->mode]; u++) {
          uint8_t v = snes_read(s, src + (uint32_t)k * UNITS[c->mode] + u);
          if (c->bAdr == 0x32) printf(" %c%c%c%02d", (v & 0x20) ? 'R' : '-', (v & 0x40) ? 'G' : '-',
                                      (v & 0x80) ? 'B' : '-', v & 0x1F);
          else printf(" %02X", v);
        }
      if (show > 8) printf(" ...");
      printf("\n");
      line += cnt; entries++;
    }
  }
  if (!any) printf("hdma: no active channels AT THIS SAMPLE POINT (a frame boundary is inside\n"
                   "  vblank, where the ROM may legitimately hold HDMAEN clear) -- the per-scanline\n"
                   "  TRACE below is the authoritative measurement of what the registers actually do.\n");
  // Per-scanline register trace: step the CPU through one frame and sample, at every vPos change, the fixed
  // colour ($2132), the math enables ($2131) and the main/sub screens ($212C/$212D), collapsing identical lines
  // into bands. This measures the effect directly, independent of the HDMA tables.
  printf("scanline trace (one frame):\n");
  // The loaded state sits in vblank (vPos ~225+), so first run until the counter wraps to the next frame's top.
  { int prevV = s->vPos;
    for (int guard = 0; guard < 4000000; guard++) { CtOracleStep(s);
      if (s->vPos < prevV) break; prevV = s->vPos; } }
  int lastV = -1, bandFrom = -1;
  char prevSig[320] = "", curSig[320] = "";
  for (int guard = 0; guard < 4000000; guard++) {
    int v = s->vPos;
    if (v >= 225) break;                                     // visible region done
    CtOracleStep(s);
    if (v == lastV) continue;
    lastV = v;
    int tm = 0, ts = 0;
    for (int i = 0; i < 5; i++) { if (s->ppu->layer[i].mainScreenEnabled) tm |= 1 << i;
                                  if (s->ppu->layer[i].subScreenEnabled) ts |= 1 << i; }
    int math = 0;
    for (int i = 0; i < 6; i++) if (s->ppu->mathEnabled[i]) math |= 1 << i;
    int n = snprintf(curSig, sizeof curSig, "fixed=(%2d,%2d,%2d) math=%02X half=%d sub=%d TM=%02X TS=%02X",
             s->ppu->fixedColorR, s->ppu->fixedColorG, s->ppu->fixedColorB,
             math, s->ppu->halfColor, s->ppu->subtractColor, tm, ts);
    // HDMA_TRACE_BG=1: also the three BG scrolls and the window state, so a shape drawn by per-line scroll or
    // window positions shows as bands too. Unset, the output is unchanged.
    { static int bgTr = -1; if (bgTr < 0) { const char* e = getenv("HDMA_TRACE_BG"); bgTr = (e && *e) ? 1 : 0; }
      if (bgTr && n > 0 && n < (int)sizeof curSig) {
        int tmw = 0, tsw = 0, w1 = 0, w2 = 0;
        for (int i = 0; i < 5; i++) { if (s->ppu->layer[i].mainScreenWindowed) tmw |= 1 << i;
                                      if (s->ppu->layer[i].subScreenWindowed) tsw |= 1 << i; }
        for (int i = 0; i < 6; i++) { if (s->ppu->windowLayer[i].window1enabled) w1 |= 1 << i;
                                      if (s->ppu->windowLayer[i].window2enabled) w2 |= 1 << i; }
        snprintf(curSig + n, sizeof curSig - (size_t)n,
                 " bg1=(%d,%d) bg2=(%d,%d) bg3=(%d,%d) W1=%d..%d W2=%d..%d w1en=%02X w2en=%02X TMW=%02X TSW=%02X clip=%d"
                 " inv3=%d%d log3=%d inv5=%d%d log5=%d en5=%d%d prevent=%d mode=%d bg3prio=%d",
                 s->ppu->bgLayer[0].hScroll, s->ppu->bgLayer[0].vScroll, s->ppu->bgLayer[1].hScroll,
                 s->ppu->bgLayer[1].vScroll, s->ppu->bgLayer[2].hScroll, s->ppu->bgLayer[2].vScroll,
                 s->ppu->window1left, s->ppu->window1right, s->ppu->window2left, s->ppu->window2right,
                 w1, w2, tmw, tsw, s->ppu->clipMode,
                 s->ppu->windowLayer[2].window1inversed, s->ppu->windowLayer[2].window2inversed, s->ppu->windowLayer[2].maskLogic,
                 s->ppu->windowLayer[5].window1inversed, s->ppu->windowLayer[5].window2inversed, s->ppu->windowLayer[5].maskLogic,
                 s->ppu->windowLayer[5].window1enabled, s->ppu->windowLayer[5].window2enabled, s->ppu->preventMathMode,
                 s->ppu->mode, s->ppu->bg3priority);
      } }
    if (strcmp(curSig, prevSig)) {
      if (bandFrom >= 0) printf("  lines %3d..%3d  %s\n", bandFrom, v - 1, prevSig);
      snprintf(prevSig, sizeof prevSig, "%s", curSig);
      bandFrom = v;
    }
  }
  if (bandFrom >= 0) printf("  lines %3d..224  %s\n", bandFrom, prevSig);
  CtOracleDestroy(s); free(rom);
  return 0;
}
